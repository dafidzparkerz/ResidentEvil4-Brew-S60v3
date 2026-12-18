/* Pure-integer IMA-ADPCM / PCM WAV software mixer (22050 Hz stereo) + MIDI BGM command bridge for Symbian S60v3 */
#include "rt.h"

#define MAX_VOICES 8
#define OUT_RATE   22050
#define MIDI_MAX   65536

static const s16 ima_step[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442,
    11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};
static const s8 ima_idx[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };

typedef struct {
    volatile int state; /* 0=free, 1=playing, 2=stopping */
    s16 *pcm;
    u32 nsamples;
    u32 pos_fp;   /* 20.12 fixed point sample position */
    u32 step_fp;  /* 20.12 fixed point increment per 22050 Hz output frame */
    int vol;      /* 0..256 */
    int loop;
    u32 age;
} Voice;

static Voice g_v[MAX_VOICES];
static u32 g_age;
static volatile int g_lock;

static u32 udiv32(u32 a, u32 b) {
    u32 q = 0, r = 0; int i;
    if (!b) return 0;
    for (i = 31; i >= 0; i--) {
        r = (r << 1) | ((a >> i) & 1u);
        if (r >= b) { r -= b; q |= (1u << i); }
    }
    return q;
}

static u16 rd16(const u8 *p) { return (u16)(p[0] | ((u16)p[1] << 8)); }
static u32 rd32(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }

static s16 ima_dec_nib(int nib, int *pred, int *idx) {
    int step = ima_step[*idx];
    int diff = step >> 3;
    if (nib & 1) diff += step >> 2;
    if (nib & 2) diff += step >> 1;
    if (nib & 4) diff += step;
    if (nib & 8) *pred -= diff; else *pred += diff;
    if (*pred > 32767) *pred = 32767;
    if (*pred < -32768) *pred = -32768;
    *idx += ima_idx[nib & 15];
    if (*idx < 0) *idx = 0;
    if (*idx > 88) *idx = 88;
    return (s16)*pred;
}

static s16 *decode_wav(const u8 *buf, u32 sz, u32 *out_n, u32 *out_sr) {
    u32 off = 12, fmt = 0, ch = 1, sr = 22050, ba = 256, bps = 4;
    const u8 *data = 0; u32 dsz = 0;
    if (!buf || sz < 44 || buf[0] != 'R' || buf[1] != 'I' || buf[2] != 'F' || buf[3] != 'F') return 0;
    while (off + 8 <= sz) {
        u32 cid = rd32(buf + off), csz = rd32(buf + off + 4);
        off += 8;
        if (off + csz > sz) csz = sz - off;
        if (cid == 0x20746d66u && csz >= 16) { /* "fmt " */
            fmt = rd16(buf + off);
            ch = rd16(buf + off + 2);
            sr = rd32(buf + off + 4);
            ba = rd16(buf + off + 12);
            bps = rd16(buf + off + 14);
        } else if (cid == 0x61746164u) { /* "data" */
            data = buf + off; dsz = csz;
        }
        off += (csz + 1) & ~1u;
    }
    if (!data || !dsz || sr < 4000 || sr > 48000) return 0;
    *out_sr = sr;

    if (fmt == 17 && ch == 1 && ba >= 8) { /* Mono IMA-ADPCM */
        u32 nblk = udiv32(dsz, ba);
        u32 spb = 1 + (ba - 4) * 2;
        u32 tot = nblk * spb;
        u32 rem = dsz - nblk * ba;
        if (rem >= 4) tot += 1 + (rem - 4) * 2;
        if (!tot || tot > 1024 * 512) return 0;
        s16 *out = (s16 *)rt_malloc(tot * 2);
        if (!out) return 0;
        u32 w = 0, b;
        for (b = 0; b <= nblk; b++) {
            u32 boff = b * ba;
            if (boff + 4 > dsz) break;
            u32 bsz = (boff + ba <= dsz) ? ba : (dsz - boff);
            const u8 *p = data + boff;
            int pred = (s16)rd16(p);
            int idx = p[2]; if (idx > 88) idx = 88;
            out[w++] = (s16)pred;
            u32 i;
            for (i = 4; i < bsz && w + 1 < tot; i++) {
                u8 byte = p[i];
                out[w++] = ima_dec_nib(byte & 15, &pred, &idx);
                out[w++] = ima_dec_nib(byte >> 4, &pred, &idx);
            }
        }
        *out_n = w;
        return out;
    } else if (fmt == 1 && (bps == 16 || bps == 8)) { /* Uncompressed PCM */
        u32 step = (bps == 16 ? 2 : 1) * (ch ? ch : 1);
        u32 tot = udiv32(dsz, step);
        if (!tot || tot > 1024 * 512) return 0;
        s16 *out = (s16 *)rt_malloc(tot * 2);
        if (!out) return 0;
        u32 i;
        for (i = 0; i < tot; i++) {
            const u8 *p = data + i * step;
            out[i] = (bps == 16) ? (s16)rd16(p) : (s16)(((int)p[0] - 128) << 8);
        }
        *out_n = tot;
        return out;
    }
    return 0;
}

int snd_play_wav(const u8 *data, u32 size, int vol, int loop) {
    u32 n = 0, sr = 22050;
    s16 *pcm = decode_wav(data, size, &n, &sr);
    if (!pcm) return -1;

    int best = -1, i;
    u32 oldest = 0xffffffffu;
    for (i = 0; i < MAX_VOICES; i++) {
        if (g_v[i].state != 1) { best = i; break; }
        if (g_v[i].age < oldest) { oldest = g_v[i].age; best = i; }
    }
    if (best < 0) { rt_free(pcm); return -1; }

    g_lock = 1;
    g_v[best].state = 0;
    s16 *old_pcm = g_v[best].pcm;
    g_v[best].pcm = pcm;
    g_v[best].nsamples = n;
    g_v[best].pos_fp = 0;
    g_v[best].step_fp = udiv32(sr << 12, OUT_RATE);
    g_v[best].vol = vol < 0 ? 0 : (vol > 256 ? 256 : vol);
    g_v[best].loop = loop;
    g_v[best].age = ++g_age;
    g_v[best].state = 1;
    g_lock = 0;
    if (old_pcm) rt_free(old_pcm);
    return best;
}

void snd_stop_voice(int vid) {
    if (vid >= 0 && vid < MAX_VOICES) g_v[vid].state = 2;
}

void snd_set_voice_vol(int vid, int vol) {
    if (vid >= 0 && vid < MAX_VOICES)
        g_v[vid].vol = vol < 0 ? 0 : (vol > 256 ? 256 : vol);
}

int snd_voice_active(int vid) {
    if (vid < 0 || vid >= MAX_VOICES) return 0;
    return g_v[vid].state == 1;
}

void snd_mix(s16 *out, int frames) {
    int i, f;
    memset(out, 0, (u32)frames * 4);
    if (g_lock) return;
    for (i = 0; i < MAX_VOICES; i++) {
        Voice *v = &g_v[i];
        if (v->state != 1 || !v->pcm) continue;
        u32 pos = v->pos_fp, step = v->step_fp, lim = v->nsamples << 12;
        int vol = v->vol;
        const s16 *pcm = v->pcm;
        for (f = 0; f < frames; f++) {
            if (pos >= lim) {
                if (v->loop && lim > 0) { while (pos >= lim) pos -= lim; }
                else { v->state = 2; break; }
            }
            int s = ((int)pcm[pos >> 12] * vol) >> 8;
            int l = (int)out[f * 2] + s;
            if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
            out[f * 2] = (s16)l;
            out[f * 2 + 1] = (s16)l;
            pos += step;
        }
        v->pos_fp = pos;
    }
}

/* ---- MIDI BGM command mailbox (Game thread -> UI thread CMidiClientUtility) ---- */
static u8 g_midi_buf[MIDI_MAX];
static volatile u32 g_midi_sz;
static volatile int g_midi_loop, g_midi_vol = 80, g_midi_cmd; /* 0=none, 1=play, 2=stop, 3=vol */

void snd_midi_play(const u8 *data, u32 size, int loop) {
    if (!data || !size || size > MIDI_MAX) return;
    g_midi_cmd = 0;
    memcpy(g_midi_buf, data, size);
    g_midi_sz = size;
    g_midi_loop = loop;
    g_midi_cmd = 1;
}

void snd_midi_stop(void) { g_midi_cmd = 2; }
void snd_midi_vol(int vol) {
    g_midi_vol = vol < 0 ? 0 : (vol > 100 ? 100 : vol);
    if (g_midi_cmd == 0) g_midi_cmd = 3;
}

int snd_midi_poll(const u8 **out_data, u32 *out_size, int *out_loop, int *out_vol) {
    int c = g_midi_cmd;
    if (!c) return 0;
    g_midi_cmd = 0;
    if (out_data) *out_data = g_midi_buf;
    if (out_size) *out_size = g_midi_sz;
    if (out_loop) *out_loop = g_midi_loop;
    if (out_vol) *out_vol = g_midi_vol;
    return c;
}

void snd_shutdown(void) {
    int i;
    g_lock = 1;
    for (i = 0; i < MAX_VOICES; i++) {
        g_v[i].state = 0;
        if (g_v[i].pcm) { rt_free(g_v[i].pcm); g_v[i].pcm = 0; }
    }
    g_lock = 0;
    g_midi_cmd = 2;
}
