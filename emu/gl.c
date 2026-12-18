/* Software OpenGL ES 1.1 (float + fixed-point) for PC emulator verification */
#include "emu.h"

int scrw = 320, scrh = 240, gltrace = 0;
long st_draws, st_tris, st_pix, st_verts, st_tpix, st_tex2;
static u8 cb[1024 * 1024 * 4];
static float zb[1024 * 1024];

typedef struct { int w, h, fmt, rs, rt; u8 *p; } Tex;
static Tex tex[4096];
static int ntex = 1;

static float MStack[3][32][16];
static int MTop[3] = {0, 0, 0};
static float M[3][16] = {
    {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1},
    {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1},
    {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}
};
static float T1[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
static int mm = 0, au = 0, cau = 0, bound[4], vp[4] = {0,0,320,240}, sc[4];
static int en[16], bs = 1, bd = 0, af = 0x207, df = 0x201, dm = 1, cull = 0x405, ff = 0x901, smooth = 1;
static int texenv[4] = { 0x2100, 0x2100, 0x2100, 0x2100 };
static float ar = 0, cc[4] = {0,0,0,1}, col[4] = {1,1,1,1}, fogc[4] = {0,0,0,1}, fogs = 0, foge = 1, fogd = 1, cscale = 1;
static int fogm = 0x800, texon[4];
static u32 cmask = 15;
static int pack_align = 4, unpack_align = 4;

typedef struct { int on, n, type, stride; u32 p; } Arr;
static Arr va, ca, na, ta[4];

#define EN_ALPHA 0
#define EN_BLEND 1
#define EN_DEPTH 2
#define EN_CULL 3
#define EN_FOG 4
#define EN_LIGHT 5
#define EN_SCISSOR 6

static int cap(u32 c) {
    switch (c) {
        case 0xBC0: return 0; case 0xBE2: return 1; case 0xB71: return 2;
        case 0xB44: return 3; case 0xB60: return 4; case 0xB50: return 5;
        case 0xC11: return 6; case 0xB90: return 7; case 0x8037: return 8;
        default: return 15;
    }
}

static float *curM(void) { return (mm == 2 && au) ? T1 : M[mm]; }
static void loadI(float *m) {
    memset(m, 0, 64); m[0] = m[5] = m[10] = m[15] = 1.0f;
}
static void mul(float *o, const float *a, const float *b) {
    float t[16];
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++)
            t[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
    memcpy(o, t, 64);
}
static void m_translate(float x, float y, float z) {
    float t[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, x,y,z,1};
    mul(curM(), curM(), t);
}
static void m_scale(float x, float y, float z) {
    float t[16] = {x,0,0,0, 0,y,0,0, 0,0,z,0, 0,0,0,1};
    mul(curM(), curM(), t);
}
static void m_rotate(float deg, float x, float y, float z) {
    float len = sqrtf(x*x + y*y + z*z);
    if (len < 1e-8f) return;
    x /= len; y /= len; z /= len;
    float r = deg * 3.1415926535f / 180.0f, c = cosf(r), s = sinf(r), ic = 1.0f - c;
    float m[16] = {
        x*x*ic + c,   y*x*ic + z*s, x*z*ic - y*s, 0,
        x*y*ic - z*s, y*y*ic + c,   y*z*ic + x*s, 0,
        x*z*ic + y*s, y*z*ic - x*s, z*z*ic + c,   0,
        0,            0,            0,            1
    };
    mul(curM(), curM(), m);
}
static void m_ortho(float l, float r, float b, float t, float n, float f) {
    float m[16] = {0};
    m[0] = 2.0f / (r - l);
    m[5] = 2.0f / (t - b);
    m[10] = -2.0f / (f - n);
    m[12] = -(r + l) / (r - l);
    m[13] = -(t + b) / (t - b);
    m[14] = -(f + n) / (f - n);
    m[15] = 1.0f;
    mul(curM(), curM(), m);
}
static void m_frustum(float l, float r, float b, float t, float n, float f) {
    float m[16] = {0};
    m[0] = 2.0f * n / (r - l);
    m[5] = 2.0f * n / (t - b);
    m[8] = (r + l) / (r - l);
    m[9] = (t + b) / (t - b);
    m[10] = -(f + n) / (f - n);
    m[11] = -1.0f;
    m[14] = -2.0f * f * n / (f - n);
    mul(curM(), curM(), m);
}

static float comp(const Arr *a, int i, int k) {
    int sz = a->type == 0x1406 || a->type == 0x140C ? 4 : a->type == 0x1402 || a->type == 0x1403 ? 2 : 1;
    u8 *p = G(a->p + i * (a->stride ? a->stride : a->n * sz) + k * sz);
    if (!p) return 0;
    switch (a->type) {
        case 0x1406: return *(float *)p;
        case 0x140C: return *(s32 *)p / 65536.f;
        case 0x1402: return *(s16 *)p;
        case 0x1400: return *(s8 *)p;
        default: return *p;
    }
}

static void expand(u8 *o, const u8 *p, u32 f, u32 t) {
    if (t == 0x8363) {
        int c = *(const u16 *)p;
        o[0] = (c >> 11) * 255 / 31; o[1] = (c >> 5 & 63) * 255 / 63; o[2] = (c & 31) * 255 / 31; o[3] = 255;
    } else if (t == 0x8033) {
        int c = *(const u16 *)p;
        o[0] = (c >> 12) * 17; o[1] = (c >> 8 & 15) * 17; o[2] = (c >> 4 & 15) * 17; o[3] = (c & 15) * 17;
    } else if (t == 0x8034) {
        int c = *(const u16 *)p;
        o[0] = (c >> 11) * 255 / 31; o[1] = (c >> 6 & 31) * 255 / 31; o[2] = (c >> 1 & 31) * 255 / 31; o[3] = c & 1 ? 255 : 0;
    } else {
        switch (f) {
            case 0x1908: memcpy(o, p, 4); break;
            case 0x1907: memcpy(o, p, 3); o[3] = 255; break;
            case 0x1906: o[0] = o[1] = o[2] = 255; o[3] = *p; break;
            case 0x1909: o[0] = o[1] = o[2] = *p; o[3] = 255; break;
            case 0x190A: o[0] = o[1] = o[2] = p[0]; o[3] = p[1]; break;
            default: o[0] = o[1] = o[2] = o[3] = 255; break;
        }
    }
}

static int bpp(u32 f, u32 t) { return t != 0x1401 ? 2 : f == 0x1908 ? 4 : f == 0x1907 ? 3 : f == 0x190A ? 2 : 1; }

typedef struct { float p[4], c[4], t[2], t2[2], eye; } V;

static void vert(int i, V *v) {
    float q[4] = {0, 0, 0, 1}, e[4];
    for (int k = 0; k < va.n; k++) q[k] = comp(&va, i, k);
    for (int r = 0; r < 4; r++)
        e[r] = M[0][r]*q[0] + M[0][4+r]*q[1] + M[0][8+r]*q[2] + M[0][12+r]*q[3];
    for (int r = 0; r < 4; r++)
        v->p[r] = M[1][r]*e[0] + M[1][4+r]*e[1] + M[1][8+r]*e[2] + M[1][12+r]*e[3];
    v->eye = fabsf(e[2]);
    if (ca.on) {
        for (int k = 0; k < 4; k++)
            v->c[k] = k < ca.n ? comp(&ca, i, k) / (ca.type == 0x1401 ? 255.f : 1.f) : 1.f;
    } else memcpy(v->c, col, 16);
    if (ta[0].on) {
        float s = comp(&ta[0], i, 0), t = comp(&ta[0], i, 1);
        v->t[0] = M[2][0]*s + M[2][4]*t + M[2][12];
        v->t[1] = M[2][1]*s + M[2][5]*t + M[2][13];
    } else v->t[0] = v->t[1] = 0;
    if (ta[1].on) {
        float s = comp(&ta[1], i, 0), t = comp(&ta[1], i, 1);
        v->t2[0] = T1[0]*s + T1[4]*t + T1[12];
        v->t2[1] = T1[1]*s + T1[5]*t + T1[13];
    } else v->t2[0] = v->t2[1] = 0;
    st_verts++;
}

static int wrap(int v, int n, int rep) {
    if (rep == 0x2901) { v %= n; return v < 0 ? v + n : v; }
    return v < 0 ? 0 : v >= n ? n - 1 : v;
}
static float bf(int f, const float *s, const float *d, int k) {
    switch (f) {
        case 0: return 0; case 1: return 1;
        case 0x300: return s[k]; case 0x301: return 1 - s[k];
        case 0x302: return s[3]; case 0x303: return 1 - s[3];
        case 0x304: return d[3]; case 0x305: return 1 - d[3];
        case 0x306: return d[k]; case 0x307: return 1 - d[k];
    }
    return 1;
}
static int cmp(int f, float a, float b) {
    switch (f) {
        case 0x200: return 0; case 0x201: return a < b; case 0x202: return a == b;
        case 0x203: return a <= b; case 0x204: return a > b; case 0x205: return a != b;
        case 0x206: return a >= b;
    }
    return 1;
}

static void rtri(const V *a, const V *b, const V *c) {
    float Xv[3], Yv[3], Zv[3], Wv[3], ar2;
    const V *v[3] = {a, b, c};
    Tex *t = texon[0] && bound[0] && tex[bound[0]].p ? &tex[bound[0]] : 0;
    Tex *t2 = texon[1] && bound[1] && tex[bound[1]].p ? &tex[bound[1]] : 0;
    for (int i = 0; i < 3; i++) {
        Wv[i] = 1.0f / v[i]->p[3];
        Xv[i] = vp[0] + (v[i]->p[0] * Wv[i] + 1.0f) * 0.5f * vp[2];
        Yv[i] = vp[1] + (v[i]->p[1] * Wv[i] + 1.0f) * 0.5f * vp[3];
        Zv[i] = (v[i]->p[2] * Wv[i] + 1.0f) * 0.5f;
    }
    ar2 = (Xv[1] - Xv[0]) * (Yv[2] - Yv[0]) - (Xv[2] - Xv[0]) * (Yv[1] - Yv[0]);
    if (ar2 == 0) return;
    if (en[EN_CULL]) {
        int front = (ar2 > 0) == (ff == 0x901);
        if (cull == 0x408 || (cull == 0x405 && !front) || (cull == 0x404 && front)) return;
    }
    st_tris++;
    int x0 = floorf(fminf(Xv[0], fminf(Xv[1], Xv[2]))), x1 = ceilf(fmaxf(Xv[0], fmaxf(Xv[1], Xv[2])));
    int y0 = floorf(fminf(Yv[0], fminf(Yv[1], Yv[2]))), y1 = ceilf(fmaxf(Yv[0], fmaxf(Yv[1], Yv[2])));
    int cx0 = 0, cy0 = 0, cx1 = scrw, cy1 = scrh;
    if (en[EN_SCISSOR]) { cx0 = sc[0]; cy0 = sc[1]; cx1 = sc[0] + sc[2]; cy1 = sc[1] + sc[3]; }
    if (cx0 < 0) cx0 = 0; if (cy0 < 0) cy0 = 0; if (cx1 > scrw) cx1 = scrw; if (cy1 > scrh) cy1 = scrh;
    if (x0 < cx0) x0 = cx0; if (y0 < cy0) y0 = cy0; if (x1 > cx1) x1 = cx1; if (y1 > cy1) y1 = cy1;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
        float px = x + 0.5f, py = y + 0.5f;
        float w0 = ((Xv[1] - px)*(Yv[2] - py) - (Xv[2] - px)*(Yv[1] - py)) / ar2;
        float w1 = ((Xv[2] - px)*(Yv[0] - py) - (Xv[0] - px)*(Yv[2] - py)) / ar2;
        float w2 = 1.0f - w0 - w1;
        if (w0 < 0 || w1 < 0 || w2 < 0) continue;
        int o = (scrh - 1 - y) * scrw + x;
        float z = w0 * Zv[0] + w1 * Zv[1] + w2 * Zv[2];
        if (en[EN_DEPTH] && !cmp(df, z, zb[o])) continue;
        float q0 = w0 * Wv[0], q1 = w1 * Wv[1], q2 = w2 * Wv[2], iq = 1.0f / (q0 + q1 + q2), s[4], d[4];
        q0 *= iq; q1 *= iq; q2 *= iq;
        for (int k = 0; k < 4; k++) {
            s[k] = smooth ? q0 * a->c[k] + q1 * b->c[k] + q2 * c->c[k] : c->c[k];
            s[k] = s[k] < 0 ? 0 : s[k] > 1 ? 1 : s[k];
        }
        st_tpix++;
        if (t) {
            int u = floorf((q0 * a->t[0] + q1 * b->t[0] + q2 * c->t[0]) * t->w);
            int w = floorf((q0 * a->t[1] + q1 * b->t[1] + q2 * c->t[1]) * t->h);
            u8 *p = t->p + (wrap(w, t->h, t->rt) * t->w + wrap(u, t->w, t->rs)) * 4;
            if (texenv[0] == 0x1E01) { for (int k = 0; k < 4; k++) s[k] = p[k] / 255.f; }
            else if (texenv[0] == 0x0104) { for (int k = 0; k < 3; k++) s[k] = fminf(1, s[k] + p[k] / 255.f); s[3] *= p[3] / 255.f; }
            else for (int k = 0; k < 4; k++) s[k] *= p[k] / 255.f;
        }
        if (t2) {
            st_tex2++;
            int u = floorf((q0 * a->t2[0] + q1 * b->t2[0] + q2 * c->t2[0]) * t2->w);
            int w = floorf((q0 * a->t2[1] + q1 * b->t2[1] + q2 * c->t2[1]) * t2->h);
            u8 *p = t2->p + (wrap(w, t2->h, t2->rt) * t2->w + wrap(u, t2->w, t2->rs)) * 4;
            float m = texenv[1] == 0x8570 ? cscale : 1;
            if (texenv[1] == 0x1E01) { for (int k = 0; k < 4; k++) s[k] = p[k] / 255.f; }
            else if (texenv[1] == 0x0104) { for (int k = 0; k < 3; k++) s[k] = fminf(1, s[k] + p[k] / 255.f); s[3] *= p[3] / 255.f; }
            else { for (int k = 0; k < 4; k++) s[k] = fminf(1, s[k] * p[k] / 255.f * (k < 3 ? m : 1)); }
        }
        if (en[EN_ALPHA] && !cmp(af, s[3], ar)) continue;
        if (en[EN_FOG]) {
            float e = q0 * a->eye + q1 * b->eye + q2 * c->eye;
            float f = fogm == 0x2601 ? (foge - e) / (foge - fogs) : fogm == 0x800 ? expf(-fogd * e) : expf(-fogd * e * fogd * e);
            f = f < 0 ? 0 : f > 1 ? 1 : f;
            for (int k = 0; k < 3; k++) s[k] = s[k] * f + fogc[k] * (1 - f);
        }
        u8 *p = cb + o * 4;
        if (en[EN_BLEND]) {
            for (int k = 0; k < 4; k++) d[k] = p[k] / 255.f;
            float n[4];
            for (int k = 0; k < 4; k++) n[k] = fminf(1, s[k] * bf(bs, s, d, k) + d[k] * bf(bd, s, d, k));
            memcpy(s, n, 16);
        }
        for (int k = 0; k < 4; k++) if (cmask >> k & 1) p[k] = (u8)(s[k] * 255 + 0.5f);
        if (dm && en[EN_DEPTH]) zb[o] = z;
        st_pix++;
    }
}

static void tri(const V *a, const V *b, const V *c) {
    const V *v[3] = {a, b, c};
    V o[4]; int n = 0;
    for (int i = 0; i < 3; i++) {
        const V *p = v[i], *q = v[(i + 1) % 3];
        float dp = p->p[2] + p->p[3], dq = q->p[2] + q->p[3];
        if (dp > 1e-5f) o[n++] = *p;
        if ((dp > 1e-5f) != (dq > 1e-5f)) {
            float t = (dp - 1e-5f) / (dp - dq);
            const float *pp = (const float *)p, *qq = (const float *)q;
            float *r = (float *)&o[n++];
            for (int k = 0; k < (int)(sizeof(V) / 4); k++) r[k] = pp[k] + (qq[k] - pp[k]) * t;
        }
    }
    if (n >= 3) rtri(&o[0], &o[1], &o[2]);
    if (n == 4) rtri(&o[0], &o[2], &o[3]);
}

static void draw(int mode, int n, int first, u32 idx, int it) {
    st_draws++;
    if (!va.on || n <= 0) return;
    V *v = malloc(sizeof(V) * (n + 1));
    for (int i = 0; i < n; i++)
        vert(idx ? (it == 0x1403 ? ((u16 *)G(idx))[i] : ((u8 *)G(idx))[i]) : first + i, &v[i]);
    if (mode == 4) {
        for (int i = 0; i + 2 < n; i += 3) tri(&v[i], &v[i+1], &v[i+2]);
    } else if (mode == 5) {
        for (int i = 0; i + 2 < n; i++) {
            if (i & 1) tri(&v[i+1], &v[i], &v[i+2]);
            else tri(&v[i], &v[i+1], &v[i+2]);
        }
    } else if (mode == 6) {
        for (int i = 1; i + 1 < n; i++) tri(&v[0], &v[i], &v[i+1]);
    }
    free(v);
}

static void teximg(int w, int h, u32 f, u32 t, u32 p) {
    Tex *x = &tex[bound[au]];
    free(x->p);
    x->w = w; x->h = h; x->fmt = f;
    x->p = calloc((size_t)w * h, 4);
    if (p && G(p)) {
        int b = bpp(f, t);
        int st = (w * b + unpack_align - 1) & ~(unpack_align - 1);
        for (int j = 0; j < h; j++)
            for (int i = 0; i < w; i++)
                expand(x->p + (j * w + i) * 4, (u8 *)G(p) + j * st + i * b, f, t);
    }
}

void gl_clear_fb(void) { memset(cb, 0, sizeof cb); for (int i = 0; i < scrw * scrh; i++) zb[i] = 1.0f; }

void gl_save(const char *fn) {
    FILE *f = fopen(fn, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", scrw, scrh);
    for (int i = 0; i < scrw * scrh; i++) fwrite(cb + i * 4, 1, 3, f);
    fclose(f);
}

static void decode_atc_color(const u8 *blk, u8 rgb[16][3]) {
    u16 c0 = blk[0] | (blk[1] << 8);
    u16 c1 = blk[2] | (blk[3] << 8);
    u32 idx = blk[4] | ((u32)blk[5] << 8) | ((u32)blk[6] << 16) | ((u32)blk[7] << 24);
    int col[4][3];
    int r0 = (c0 >> 10) & 31, g0 = (c0 >> 5) & 31, b0 = c0 & 31;
    int r1 = (c1 >> 11) & 31, g1 = (c1 >> 5) & 63, b1 = c1 & 31;
    r0 = (r0 << 3) | (r0 >> 2); g0 = (g0 << 3) | (g0 >> 2); b0 = (b0 << 3) | (b0 >> 2);
    r1 = (r1 << 3) | (r1 >> 2); g1 = (g1 << 2) | (g1 >> 4); b1 = (b1 << 3) | (b1 >> 2);
    if ((c0 & 0x8000) == 0) {
        col[0][0] = r0; col[0][1] = g0; col[0][2] = b0;
        col[3][0] = r1; col[3][1] = g1; col[3][2] = b1;
        col[1][0] = (5 * r0 + 3 * r1) >> 3; col[1][1] = (5 * g0 + 3 * g1) >> 3; col[1][2] = (5 * b0 + 3 * b1) >> 3;
        col[2][0] = (3 * r0 + 5 * r1) >> 3; col[2][1] = (3 * g0 + 5 * g1) >> 3; col[2][2] = (3 * b0 + 5 * b1) >> 3;
    } else {
        col[0][0] = 0; col[0][1] = 0; col[0][2] = 0;
        col[1][0] = r0 - (r1 >> 2); if (col[1][0] < 0) col[1][0] = 0;
        col[1][1] = g0 - (g1 >> 2); if (col[1][1] < 0) col[1][1] = 0;
        col[1][2] = b0 - (b1 >> 2); if (col[1][2] < 0) col[1][2] = 0;
        col[2][0] = r0; col[2][1] = g0; col[2][2] = b0;
        col[3][0] = r1; col[3][1] = g1; col[3][2] = b1;
    }
    for (int i = 0; i < 16; i++) {
        int s = (idx >> (i * 2)) & 3;
        rgb[i][0] = (u8)col[s][0]; rgb[i][1] = (u8)col[s][1]; rgb[i][2] = (u8)col[s][2];
    }
}

static void decode_atc(Tex *x, int w, int h, u32 fmt, const u8 *src) {
    free(x->p);
    x->w = w; x->h = h; x->fmt = fmt;
    x->p = calloc((size_t)w * h, 4);
    int bx = (w + 3) >> 2, by = (h + 3) >> 2;
    int has_a = (fmt != 0x8C92);
    int interp_a = (fmt == 0x87EE);
    int bsz = has_a ? 16 : 8;
    for (int ty = 0; ty < by; ty++) {
        for (int tx = 0; tx < bx; tx++) {
            const u8 *b = src + (ty * bx + tx) * bsz;
            u8 rgb[16][3], a[16];
            if (!has_a) {
                decode_atc_color(b, rgb);
                memset(a, 255, 16);
            } else if (!interp_a) {
                for (int i = 0; i < 8; i++) {
                    a[i * 2]     = (b[i] & 0xf) * 17;
                    a[i * 2 + 1] = (b[i] >> 4) * 17;
                }
                decode_atc_color(b + 8, rgb);
            } else {
                u8 a0 = b[0], a1 = b[1], at[8];
                at[0] = a0; at[1] = a1;
                if (a0 > a1) {
                    for (int k = 1; k <= 6; k++) at[k + 1] = (u8)(((7 - k) * a0 + k * a1) / 7);
                } else {
                    for (int k = 1; k <= 4; k++) at[k + 1] = (u8)(((5 - k) * a0 + k * a1) / 5);
                    at[6] = 0; at[7] = 255;
                }
                uint64_t bits = 0;
                for (int k = 0; k < 6; k++) bits |= (uint64_t)b[2 + k] << (k * 8);
                for (int i = 0; i < 16; i++) a[i] = at[(bits >> (i * 3)) & 7];
                decode_atc_color(b + 8, rgb);
            }
            for (int py = 0; py < 4; py++) {
                int y = ty * 4 + py; if (y >= h) continue;
                for (int px = 0; px < 4; px++) {
                    int px2 = tx * 4 + px; if (px2 >= w) continue;
                    int idx = py * 4 + px;
                    u8 *dst = x->p + (y * w + px2) * 4;
                    dst[0] = rgb[idx][0]; dst[1] = rgb[idx][1]; dst[2] = rgb[idx][2]; dst[3] = a[idx];
                }
            }
        }
    }
}

int gl_call(const char *n, u32 (*arg)(int), u32 *ret) {
#define A(k) arg(k)
#define FA(k) F(arg(k))
#define XA(k) X(arg(k))
#define E(s) (!strcmp(n, s))
    static char seen[256][48]; static int ns;
    int i;
    for (i = 0; i < ns; i++) if (!strcmp(seen[i], n)) break;
    if (i == ns && ns < 256) { strcpy(seen[ns++], n); if (gltrace) printf("gl first: %s\n", n); }
    if (gltrace > 1) printf("GL %s(%x,%x,%x,%x)\n", n, A(0), A(1), A(2), A(3));

    if (E("glGetError")) *ret = 0;
    else if (E("glGetString")) {
        static u32 s_ver, s_ext, s_ren, s_ven;
        if (!s_ver) {
            s_ver = 0x1FC08000u; strcpy(G(s_ver), "OpenGL ES-CM 1.1");
            s_ext = 0x1FC08100u; strcpy(G(s_ext), "GL_OES_compressed_paletted_texture GL_OES_byte_coordinates GL_OES_fixed_point GL_OES_single_precision ");
            s_ren = 0x1FC08300u; strcpy(G(s_ren), "SymbianSW");
            s_ven = 0x1FC08340u; strcpy(G(s_ven), "SymbianPort");
        }
        *ret = A(0) == 0x1F02 ? s_ver : A(0) == 0x1F03 ? s_ext : A(0) == 0x1F01 ? s_ren : s_ven;
    } else if (E("glGetIntegerv")) {
        int *p = G(A(1));
        if (!p) return 1;
        switch (A(0)) {
            case 0xD33: *p = 1024; break; /* MAX_TEXTURE_SIZE */
            case 0x84E2: *p = 2; break; /* MAX_TEXTURE_UNITS */
            case 0x86A2: *p = 10; break; /* NUM_COMPRESSED_TEXTURE_FORMATS */
            case 0x86A3: for (int k = 0; k < 10; k++) p[k] = 0x8B90 + k; break;
            case 0xBA2: memcpy(p, vp, 16); break;
            case 0xD31: *p = 8; break; /* MAX_LIGHTS */
            case 0xD36: case 0xD38: case 0xD39: *p = 32; break;
            case 0xD52: *p = 5; break; case 0xD53: *p = 6; break; case 0xD54: *p = 5; break;
            case 0xD55: *p = 0; break; case 0xD56: *p = 16; break; case 0xD57: *p = 0; break;
            default: *p = 0; break;
        }
    }
    else if (E("glMatrixMode")) mm = (A(0) >= 0x1700 && A(0) <= 0x1702) ? A(0) - 0x1700 : 0;
    else if (E("glLoadIdentity")) loadI(curM());
    else if (E("glPushMatrix")) { if (MTop[mm] < 31) memcpy(MStack[mm][MTop[mm]++], curM(), 64); }
    else if (E("glPopMatrix")) { if (MTop[mm] > 0) memcpy(curM(), MStack[mm][--MTop[mm]], 64); }
    else if (E("glLoadMatrixf")) memcpy(curM(), G(A(0)), 64);
    else if (E("glLoadMatrixx")) { s32 *q = G(A(0)); float *m = curM(); for (i = 0; i < 16; i++) m[i] = q[i] / 65536.f; }
    else if (E("glMultMatrixf")) mul(curM(), curM(), G(A(0)));
    else if (E("glMultMatrixx")) { s32 *q = G(A(0)); float t[16]; for (i = 0; i < 16; i++) t[i] = q[i] / 65536.f; mul(curM(), curM(), t); }
    else if (E("glTranslatef")) m_translate(FA(0), FA(1), FA(2));
    else if (E("glTranslatex")) m_translate(XA(0), XA(1), XA(2));
    else if (E("glScalef")) m_scale(FA(0), FA(1), FA(2));
    else if (E("glScalex")) m_scale(XA(0), XA(1), XA(2));
    else if (E("glRotatef")) m_rotate(FA(0), FA(1), FA(2), FA(3));
    else if (E("glRotatex")) m_rotate(XA(0), XA(1), XA(2), XA(3));
    else if (E("glOrthof")) m_ortho(FA(0), FA(1), FA(2), FA(3), FA(4), FA(5));
    else if (E("glOrthox")) m_ortho(XA(0), XA(1), XA(2), XA(3), XA(4), XA(5));
    else if (E("glFrustumf")) m_frustum(FA(0), FA(1), FA(2), FA(3), FA(4), FA(5));
    else if (E("glFrustumx")) m_frustum(XA(0), XA(1), XA(2), XA(3), XA(4), XA(5));
    else if (E("glEnable") || E("glDisable")) {
        int v = n[2] == 'E';
        if (A(0) == 0xDE1) texon[au] = v;
        else en[cap(A(0))] = v;
    }
    else if (E("glEnableClientState") || E("glDisableClientState")) {
        int v = n[2] == 'E';
        switch (A(0)) {
            case 0x8074: va.on = v; break; case 0x8075: na.on = v; break;
            case 0x8076: ca.on = v; break; case 0x8078: ta[cau].on = v; break;
        }
    }
    else if (E("glVertexPointer")) va = (Arr){ va.on, A(0), A(1), A(2), A(3) };
    else if (E("glColorPointer")) ca = (Arr){ ca.on, A(0), A(1), A(2), A(3) };
    else if (E("glNormalPointer")) na = (Arr){ na.on, 3, A(0), A(1), A(2) };
    else if (E("glTexCoordPointer")) ta[cau] = (Arr){ ta[cau].on, A(0), A(1), A(2), A(3) };
    else if (E("glDrawArrays")) draw(A(0), A(2), A(1), 0, 0);
    else if (E("glDrawElements")) draw(A(0), A(1), 0, A(3), A(2));
    else if (E("glActiveTexture")) au = (A(0) >= 0x84C0 && A(0) < 0x84C4) ? A(0) - 0x84C0 : 0;
    else if (E("glClientActiveTexture")) cau = (A(0) >= 0x84C0 && A(0) < 0x84C4) ? A(0) - 0x84C0 : 0;
    else if (E("glBindTexture")) bound[au] = A(1) < 4096 ? A(1) : 0;
    else if (E("glGenTextures")) { u32 *p = G(A(1)); for (i = 0; i < (int)A(0); i++) { tex[ntex].rs = tex[ntex].rt = 0x2901; p[i] = ntex++; } }
    else if (E("glDeleteTextures")) { u32 *p = G(A(1)); for (i = 0; i < (int)A(0); i++) if (p[i] < 4096) { free(tex[p[i]].p); tex[p[i]].p = 0; } }
    else if (E("glTexImage2D")) { if (A(1) == 0) teximg(A(3), A(4), A(6), A(7), A(8)); }
    else if (E("glCompressedTexImage2D")) {
        u32 f = A(2); int w = A(3), h = A(4), k = f - 0x8B90; u8 *p = G(A(7));
        if (f == 0x8C92 || f == 0x8C93 || f == 0x87EE) {
            if ((s32)A(1) == 0 && p) decode_atc(&tex[bound[au]], w, h, f, p);
        } else if (k >= 0 && k < 10 && (s32)A(1) <= 0 && p) {
            static const u32 ff_[5] = {0x1907, 0x1908, 0x1907, 0x1908, 0x1908};
            static const u32 tt[5] = {0x1401, 0x1401, 0x8363, 0x8033, 0x8034};
            int p8 = k >= 5, e = k % 5, nb = bpp(ff_[e], tt[e]), np = p8 ? 256 : 16;
            Tex *x = &tex[bound[au]]; free(x->p); x->w = w; x->h = h; x->p = malloc((size_t)w * h * 4);
            u8 *q = p + np * nb;
            for (i = 0; i < w * h; i++) {
                int v = p8 ? q[i] : (q[i >> 1] >> (i & 1 ? 0 : 4)) & 15;
                expand(x->p + i * 4, p + v * nb, ff_[e], tt[e]);
            }
        } else printf("gl: unknown compressed fmt %x\n", f);
    }
    else if (E("glTexSubImage2D")) {
        Tex *x = &tex[bound[au]];
        int b = bpp(A(6), A(7)), w = A(4), h = A(5);
        int st = (w * b + unpack_align - 1) & ~(unpack_align - 1);
        u8 *p = G(A(8));
        if (x->p && p && !A(1))
            for (int j = 0; j < h; j++)
                for (i = 0; i < w; i++)
                    expand(x->p + ((j + (int)A(3)) * x->w + i + (int)A(2)) * 4, p + j * st + i * b, A(6), A(7));
    }
    else if (E("glTexParameterf")) { Tex *x = &tex[bound[au]]; if (A(1) == 0x2802) x->rs = (int)FA(2); if (A(1) == 0x2803) x->rt = (int)FA(2); }
    else if (E("glTexParameterx") || E("glTexParameteri")) { Tex *x = &tex[bound[au]]; if (A(1) == 0x2802) x->rs = (int)A(2); if (A(1) == 0x2803) x->rt = (int)A(2); }
    else if (E("glTexEnvf")) { if (A(1) == 0x2200) texenv[au] = (int)FA(2); else if (A(1) == 0x8573) cscale = FA(2); }
    else if (E("glTexEnvx") || E("glTexEnvi")) { if (A(1) == 0x2200) texenv[au] = (int)A(2); else if (A(1) == 0x8573) cscale = E("glTexEnvx") ? XA(2) : (float)A(2); }
    else if (E("glTexEnvfv") || E("glTexEnvxv") || E("glTexEnviv") || E("glTexParameterfv") || E("glTexParameterxv") || E("glTexParameteriv")) ;
    else if (E("glBlendFunc")) { bs = A(0); bd = A(1); }
    else if (E("glAlphaFunc")) { af = A(0); ar = FA(1); }
    else if (E("glAlphaFuncx")) { af = A(0); ar = XA(1); }
    else if (E("glDepthFunc")) df = A(0);
    else if (E("glDepthMask")) dm = A(0) & 1;
    else if (E("glCullFace")) cull = A(0);
    else if (E("glFrontFace")) ff = A(0);
    else if (E("glShadeModel")) smooth = A(0) == 0x1D01;
    else if (E("glColor4f")) for (i = 0; i < 4; i++) col[i] = FA(i);
    else if (E("glColor4x")) for (i = 0; i < 4; i++) col[i] = XA(i);
    else if (E("glColor4ub")) for (i = 0; i < 4; i++) col[i] = (A(i) & 0xff) / 255.f;
    else if (E("glColorMask")) cmask = (A(0)&1) | (A(1)&1)<<1 | (A(2)&1)<<2 | (A(3)&1)<<3;
    else if (E("glFogf")) { if (A(0) == 0xB65) fogm = (int)FA(1); if (A(0) == 0xB62) fogd = FA(1); if (A(0) == 0xB63) fogs = FA(1); if (A(0) == 0xB64) foge = FA(1); }
    else if (E("glFogx")) { if (A(0) == 0xB65) fogm = (int)A(1); if (A(0) == 0xB62) fogd = XA(1); if (A(0) == 0xB63) fogs = XA(1); if (A(0) == 0xB64) foge = XA(1); }
    else if (E("glFogfv")) memcpy(fogc, G(A(1)), 16);
    else if (E("glFogxv")) { s32 *q = G(A(1)); for (i = 0; i < 4; i++) fogc[i] = q[i] / 65536.f; }
    else if (E("glViewport")) { for (i = 0; i < 4; i++) vp[i] = (s32)A(i); }
    else if (E("glScissor")) { for (i = 0; i < 4; i++) sc[i] = (s32)A(i); }
    else if (E("glClearColor")) for (i = 0; i < 4; i++) cc[i] = FA(i);
    else if (E("glClearColorx")) for (i = 0; i < 4; i++) cc[i] = XA(i);
    else if (E("glClearDepthf") || E("glClearDepthx") || E("glDepthRangef") || E("glDepthRangex")) ;
    else if (E("glClear")) {
        int x0 = 0, y0 = 0, x1 = scrw, y1 = scrh;
        if (en[EN_SCISSOR]) { x0 = sc[0]; y0 = sc[1]; x1 = x0 + sc[2]; y1 = y0 + sc[3]; }
        if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > scrw) x1 = scrw; if (y1 > scrh) y1 = scrh;
        for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
            int o = (scrh - 1 - y) * scrw + x;
            if (A(0) & 0x4000) for (i = 0; i < 4; i++) cb[o * 4 + i] = (u8)(cc[i] * 255);
            if (A(0) & 0x100) zb[o] = 1.0f;
        }
    }
    else if (E("glPixelStorei")) { if (A(0) == 0xCF5) unpack_align = A(1); else if (A(0) == 0xD05) pack_align = A(1); }
    else if (E("glFlush") || E("glFinish") || E("glHint") || E("glPolygonOffset") || E("glPolygonOffsetx")
          || E("glClearStencil") || E("glLineWidth") || E("glLineWidthx") || E("glPointSize") || E("glPointSizex")
          || E("glNormal3f") || E("glNormal3x") || E("glMultiTexCoord4f") || E("glMultiTexCoord4x")
          || E("glLogicOp") || E("glSampleCoverage") || E("glSampleCoveragex")
          || !strncmp(n, "glStencil", 9) || !strncmp(n, "glLight", 7) || !strncmp(n, "glMaterial", 10)) ;
    else return 0;
    return 1;
}
