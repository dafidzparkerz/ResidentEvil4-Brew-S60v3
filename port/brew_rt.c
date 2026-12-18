/* Native ARM BREW runtime for Resident Evil 4 Mobile (Zeebo Edition) on Symbian S60v3.
 * Executes bio4_brew.mod natively in ARM mode with zero emulation overhead. */
#include "rt.h"
#include <stdarg.h>

u32 rt_glus;
int rt_swapped;
int rt_vfp = 1;
int rt_exit = 0;
int rt_cheats = 0;

void gl_init(u16 *fb, int w, int h) { if (rt_vfp) gl_init_vfp(fb, w, h); else gl_init_soft(fb, w, h); }
void gl_end(void) { if (rt_vfp) gl_end_vfp(); else gl_end_soft(); }
void *gl_igl11_slot(int slot) { return rt_vfp ? gl_igl11_slot_vfp(slot) : gl_igl11_slot_soft(slot); }

/* ---- Standard memory helpers (no libc) ---- */
void *memcpy(void *d, const void *s, u32 n) {
    u8 *dd = (u8 *)d; const u8 *ss = (const u8 *)s;
    if (!(((u32)dd | (u32)ss) & 3)) {
        u32 *d4 = (u32 *)dd; const u32 *s4 = (const u32 *)ss;
        while (n >= 16) { d4[0] = s4[0]; d4[1] = s4[1]; d4[2] = s4[2]; d4[3] = s4[3]; d4 += 4; s4 += 4; n -= 16; }
        while (n >= 4) { *d4++ = *s4++; n -= 4; }
        dd = (u8 *)d4; ss = (const u8 *)s4;
    }
    while (n--) *dd++ = *ss++;
    return d;
}
void *memmove(void *d, const void *s, u32 n) {
    u8 *dd = (u8 *)d; const u8 *ss = (const u8 *)s;
    if (dd == ss || !n) return d;
    if (dd < ss) return memcpy(d, s, n);
    dd += n; ss += n;
    while (n--) *--dd = *--ss;
    return d;
}
void *memset(void *d, int c, u32 n) {
    u8 *dd = (u8 *)d, v = (u8)c;
    u32 w = (u32)v | ((u32)v << 8) | ((u32)v << 16) | ((u32)v << 24);
    while (n && ((u32)dd & 3)) { *dd++ = v; n--; }
    u32 *d4 = (u32 *)dd;
    while (n >= 16) { d4[0] = w; d4[1] = w; d4[2] = w; d4[3] = w; d4 += 4; n -= 16; }
    while (n >= 4) { *d4++ = w; n -= 4; }
    dd = (u8 *)d4;
    while (n--) *dd++ = v;
    return d;
}
static int rt_memcmp(const void *a, const void *b, u32 n) {
    const u8 *p = (const u8 *)a, *q = (const u8 *)b;
    while (n--) { if (*p != *q) return (int)*p - (int)*q; p++; q++; }
    return 0;
}
static u32 rt_strlen(const char *s) { const char *p = s; if (!s) return 0; while (*p) p++; return (u32)(p - s); }
static char *rt_strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) ; return r; }
static char *rt_strcat(char *d, const char *s) { char *r = d; while (*d) d++; while ((*d++ = *s++)) ; return r; }
static int rt_strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (int)(u8)*a - (int)(u8)*b; }
static int rt_strncmp(const char *a, const char *b, u32 n) { while (n && *a && *a == *b) { a++; b++; n--; } return n ? (int)(u8)*a - (int)(u8)*b : 0; }
int rt_streq(const char *a, const char *b) { return rt_strcmp(a, b) == 0; }

/* ---- Formatter (supports %d %i %u %x %X %s %c, width, 0-pad, +, -) ---- */
static int fmt_core(char *o, const char *f, u32 (*nx)(void *), void *ctx) {
    char *start = o;
    for (; *f; f++) {
        if (*f != '%') { *o++ = *f; continue; }
        f++;
        int zpad = 0, plus = 0, left = 0, w = 0;
        for (;;) {
            if (*f == '0') zpad = 1;
            else if (*f == '+') plus = 1;
            else if (*f == '-') left = 1;
            else if (*f == ' ') ;
            else break;
            f++;
        }
        while (*f >= '0' && *f <= '9') { w = w * 10 + (*f - '0'); f++; }
        if (*f == '*') { w = (int)nx(ctx); f++; }
        if (*f == '.') { f++; while (*f >= '0' && *f <= '9') f++; }
        while (*f == 'l' || *f == 'h' || *f == 'z') f++;
        if (!*f) break;
        if (*f == '%') { *o++ = '%'; continue; }
        if (*f == 'c') { *o++ = (char)nx(ctx); continue; }
        if (*f == 's') {
            const char *s = (const char *)nx(ctx);
            if (!s) s = "(null)";
            int len = (int)rt_strlen(s), pad = w > len ? w - len : 0;
            if (!left) while (pad-- > 0) *o++ = ' ';
            while (*s) *o++ = *s++;
            if (left) while (pad-- > 0) *o++ = ' ';
            continue;
        }
        if (*f == 'd' || *f == 'i' || *f == 'u' || *f == 'x' || *f == 'X' || *f == 'p') {
            u32 v = nx(ctx);
            int neg = 0, base = (*f == 'x' || *f == 'X' || *f == 'p') ? 16 : 10;
            const char *dig = (*f == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
            if ((*f == 'd' || *f == 'i') && (s32)v < 0) { neg = 1; v = (u32)(-(s32)v); }
            char tmp[16]; int n = 0;
            if (v == 0) tmp[n++] = '0';
            else while (v) { tmp[n++] = dig[v % (u32)base]; v /= (u32)base; }
            int sign = neg ? '-' : (plus && base == 10 ? '+' : 0);
            int tot = n + (sign ? 1 : 0), pad = w > tot ? w - tot : 0;
            if (!left && !zpad) while (pad-- > 0) *o++ = ' ';
            if (sign) *o++ = (char)sign;
            if (!left && zpad) while (pad-- > 0) *o++ = '0';
            while (n--) *o++ = tmp[n];
            if (left) while (pad-- > 0) *o++ = ' ';
            continue;
        }
    }
    *o = 0;
    return (int)(o - start);
}
typedef struct { va_list ap; } VaBox;
static u32 nx_va(void *c) { return va_arg(((VaBox *)c)->ap, u32); }
static u32 nx_ptr(void *c) { u32 **p = (u32 **)c; u32 v = **p; (*p)++; return v; }
int rt_fmt(char *o, const char *f, ...) {
    VaBox vb; va_start(vb.ap, f);
    int r = fmt_core(o, f, nx_va, &vb);
    va_end(vb.ap); return r;
}

/* ---- Heap (size-class allocator over p_core) ---- */
static void *g_fl[32];
static u8 *g_bump;
static u32 g_bump_left, g_inuse, g_peak;
static u32 g_heap_lo = 0xffffffffu, g_heap_hi = 0;

static void *core_alloc(u32 n) {
    n = (n + 7u) & ~7u;
    if (n > g_bump_left) {
        u32 chunk = n > 0x40000u ? ((n + 0xfffu) & ~0xfffu) : 0x40000u;
        u8 *p = (u8 *)p_core(chunk);
        if (!p) return 0;
        if ((u32)p < g_heap_lo) g_heap_lo = (u32)p;
        if ((u32)p + chunk > g_heap_hi) g_heap_hi = (u32)p + chunk;
        g_bump = p; g_bump_left = chunk;
    }
    void *r = g_bump; g_bump += n; g_bump_left -= n;
    return r;
}
void *rt_malloc(u32 n) {
    if (!n) n = 4;
    u32 *blk = 0, bsz = 0;
    if (n > 65536) {
        u32 need = (n + 16u + 4095u) & ~4095u;
        void **pp;
        for (pp = &g_fl[31]; *pp; pp = (void **)((u8 *)(*pp) + 8)) {
            u32 sz = *(u32 *)(*pp);
            if (sz >= need && sz <= need * 2u) { blk = (u32 *)(*pp); *pp = *(void **)((u8 *)blk + 8); bsz = sz; break; }
        }
        if (!blk) { blk = (u32 *)core_alloc(need); if (!blk) return 0; bsz = need; blk[0] = bsz; }
    } else {
        int c = 4; while ((1u << c) < n + 8u) c++;
        bsz = 1u << c;
        if (g_fl[c]) { blk = (u32 *)g_fl[c]; g_fl[c] = *(void **)((u8 *)blk + 8); }
        else { blk = (u32 *)core_alloc(bsz); if (!blk) return 0; blk[0] = bsz; }
    }
    blk[1] = n;
    g_inuse += bsz;
    if (g_inuse > g_peak) g_peak = g_inuse;
    return blk + 2;
}
void rt_free(void *p) {
    if (!p) return;
    u32 *blk = (u32 *)p - 2;
    u32 bsz = blk[0];
    g_inuse -= bsz;
    if (bsz > 131072u || (bsz & (bsz - 1u))) {
        *(void **)(blk + 2) = g_fl[31]; g_fl[31] = blk; return;
    }
    int c = 4; while ((1u << c) < bsz) c++;
    *(void **)(blk + 2) = g_fl[c]; g_fl[c] = blk;
}
void *rt_realloc(void *p, u32 n) {
    if (!p) return rt_malloc(n);
    if (!n) { rt_free(p); return 0; }
    u32 oldn = ((u32 *)p)[-1];
    void *np = rt_malloc(n);
    if (!np) return 0;
    memcpy(np, p, oldn < n ? oldn : n);
    rt_free(p);
    return np;
}

/* ---- Globals & Timing ---- */
static char g_dir[64];
static int g_scrw = 320, g_scrh = 240;
static u8 *g_mod_base;
static void *volatile g_pApp;
static u32 g_now_ms = 1000;
static u32 g_rng = 0x12345678u;

typedef struct { int active; u32 fire_ms; void (*cb)(void *); void *user; } BTimer;
static BTimer g_timers[16];

static void timer_set(u32 ms, void (*cb)(void *), void *user) {
    int i;
    if (!cb) return;
    for (i = 0; i < 16; i++) {
        if (g_timers[i].active && g_timers[i].cb == cb && g_timers[i].user == user) {
            g_timers[i].fire_ms = g_now_ms + ms; return;
        }
    }
    for (i = 0; i < 16; i++) {
        if (!g_timers[i].active) { g_timers[i].active = 1; g_timers[i].fire_ms = g_now_ms + ms; g_timers[i].cb = cb; g_timers[i].user = user; return; }
    }
}
static void timer_cancel(void (*cb)(void *), void *user) {
    int i;
    for (i = 0; i < 16; i++) {
        if (g_timers[i].active && (!cb || g_timers[i].cb == cb) && (!user || g_timers[i].user == user))
            g_timers[i].active = 0;
    }
}

/* ---- BREW AEEHelperFuncs ---- */
static void *b_malloc(u32 n) { void *p = rt_malloc(n); if (p) memset(p, 0, n); return p; }
static void b_free(void *p) { rt_free(p); }
static void *b_realloc(void *p, u32 n) { return rt_realloc(p, n); }
static int b_sprintf(char *o, const char *f, ...) { VaBox vb; va_start(vb.ap, f); int r = fmt_core(o, f, nx_va, &vb); va_end(vb.ap); return r; }
static int b_vsprintf(char *o, const char *f, u32 **ap) { u32 *p = ap ? *ap : 0; return fmt_core(o, f, nx_ptr, &p); }
static void b_dbgprintf(const char *f, ...) {
    static int dbg_n;
    if (dbg_n++ < 16) { char b[256]; VaBox vb; va_start(vb.ap, f); fmt_core(b, f, nx_va, &vb); va_end(vb.ap); p_log(b); }
}
static void b_getrand(u8 *dst, int n) {
    int i; for (i = 0; i < n; i++) { g_rng = g_rng * 1103515245u + 12345u; dst[i] = (u8)(g_rng >> 16); }
}
static u32 b_getuptimems(void) { return g_now_ms; }
static void *b_getappinst(void) { return g_pApp; }
static u16 *b_strtowstr(const char *s, u16 *d, int dbytes) {
    int i = 0, mx = dbytes / 2 - 1;
    if (!d || mx < 0) return d;
    if (s) while (s[i] && i < mx) { d[i] = (u16)(u8)s[i]; i++; }
    d[i] = 0; return d;
}
static int b_utf8towstr(const u8 *s, int slen, u16 *d, int dbytes) {
    int i = 0, o = 0, mx = dbytes / 2 - 1;
    if (!d || mx < 0) return 0;
    if (s) {
        while (i < slen && s[i] && o < mx) {
            u8 c = s[i++];
            if (c < 0x80) d[o++] = (u16)c;
            else if ((c & 0xE0) == 0xC0 && i < slen) { d[o++] = (u16)(((c & 0x1F) << 6) | (s[i++] & 0x3F)); }
            else if ((c & 0xF0) == 0xE0 && i + 1 < slen) { u8 c2 = s[i++], c3 = s[i++]; d[o++] = (u16)(((c & 0x0F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F)); }
            else d[o++] = (u16)c;
        }
    }
    d[o] = 0; return 1;
}
static u32 b_nop0(void) { return 0; }
static void *g_helper_vtbl[96];

/* ---- Common Refcount ---- */
static u32 com_addref(void *s) { (void)s; return 2; }
static u32 com_release(void *s) { (void)s; return 1; }
static u32 com_nop(void *s) { (void)s; return 0; }

/* ---- IHeap (0x01001002) ---- */
static u32 heap_check(void *s, u32 sz) { (void)s; (void)sz; return 1; }
static void *g_heap_vtbl[16];
static void *g_heap_obj = g_heap_vtbl;

/* ---- IDisplay (0x01001001) & IBitmap/IDIB ---- */
static void *g_bmp_vtbl[16];
static void *g_bmp_obj = g_bmp_vtbl;
static u32 bmp_qi(void *s, u32 iid, void **pp) { (void)s; (void)iid; if (pp) *pp = &g_bmp_obj; return 0; }
static u32 disp_getbmp(void *s, void **pp) { (void)s; if (pp) *pp = &g_bmp_obj; return 0; }
static void *g_disp_vtbl[24];
static void *g_disp_obj = g_disp_vtbl;

/* ---- IFileMgr (0x01001003) & IFile ---- */
typedef struct {
    void **vtbl;
    void *fh;
    int pos;
    int size;
    int used;
} BFile;
static void *g_file_vtbl[16];
static BFile g_files[32];

static u32 file_release(BFile *f) {
    if (f && f->used) {
        if (f->fh) { p_close(f->fh); f->fh = 0; }
        f->used = 0;
    }
    return 0;
}
static s32 file_read(BFile *f, void *buf, u32 n) {
    if (!f || !f->fh || !buf) return 0;
    int r = p_read(f->fh, f->pos, buf, (int)n);
    if (r > 0) f->pos += r;
    return r > 0 ? r : 0;
}
static u32 file_write(BFile *f, const void *buf, u32 n) {
    if (!f || !f->fh || !buf) return 0;
    int r = p_write(f->fh, f->pos, buf, (int)n);
    if (r > 0) { f->pos += r; if (f->pos > f->size) f->size = f->pos; }
    return r > 0 ? (u32)r : 0;
}
static u32 file_getinfo(BFile *f, u8 *info) {
    if (!f || !info) return 1;
    memset(info, 0, 76);
    *(u32 *)(info + 8) = (u32)f->size;
    return 0;
}
static u32 file_seek(BFile *f, u32 type, s32 off) {
    if (!f || !f->fh) return 1;
    if (type == 2 && off == 0) return (u32)f->pos; /* BREW _SEEK_CURRENT,0 returns file offset! */
    int np = f->pos;
    if (type == 0) np = off;
    else if (type == 1) np = f->size + off;
    else if (type == 2) np = f->pos + off;
    if (np < 0) np = 0;
    f->pos = np;
    return 0;
}

static void map_path(char *out, const char *in) {
    char clean[160]; int i, j = 0;
    for (i = 0; in && in[i] && j < 150; i++) clean[j++] = (in[i] == '\\') ? '/' : in[i];
    clean[j] = 0;
    const char *p = clean;
    if (p[0] == '.' && p[1] == '/') p += 2;
    if (p[0] == '/') p++;
    rt_fmt(out, "%s/%s", g_dir, p);
}

static void *fmgr_open(void *s, const char *path, u32 mode) {
    (void)s;
    char full[220]; map_path(full, path);
    void *fh = 0;
    if (mode == 1) fh = p_open(full, 0);
    else {
        fh = p_open(full, 1);
        if (!fh) {
            /* create parent dir if needed (e.g. udata/save.dat) */
            char d[220]; rt_strcpy(d, full);
            int k = (int)rt_strlen(d) - 1;
            while (k > 0 && d[k] != '/') k--;
            if (k > 0) { d[k] = 0; p_mkdir(d); }
            fh = p_open(full, 2);
        }
    }
    if (!fh) return 0;
    int i;
    for (i = 0; i < 32; i++) {
        if (!g_files[i].used) {
            g_files[i].vtbl = g_file_vtbl;
            g_files[i].fh = fh;
            g_files[i].pos = 0;
            g_files[i].size = p_size(fh);
            g_files[i].used = 1;
            return &g_files[i];
        }
    }
    p_close(fh);
    return 0;
}
static u32 fmgr_remove(void *s, const char *path) { (void)s; char full[220]; map_path(full, path); p_remove(full); return 0; }
static void *g_fmgr_vtbl[24];
static void *g_fmgr_obj = g_fmgr_vtbl;

/* ---- IEGL_1_1 (0x0103d8ec) & IGL_1_1 (0x0103d8ea) ---- */
static void *g_igl11_vtbl[128];
static void *g_igl11_obj = g_igl11_vtbl;
static void *g_egl11_vtbl[32];
static void *g_egl11_obj = g_egl11_vtbl;

static u32 egl11_qi(void *s, u32 iid, void **pp) {
    (void)s;
    if (pp) *pp = (iid == 0x0103d8ea || iid == 0x0103d8dd) ? (void *)&g_igl11_obj : (void *)&g_egl11_obj;
    return 0;
}
static u32 egl11_geterr(void *s, u32 *ret) { (void)s; if (ret) *ret = 0x3000; return 0; }
static u32 egl11_getdpy(void *s, void *nat, u32 *ret) { (void)s; (void)nat; if (ret) *ret = 1; return 0; }
static u32 egl11_init(void *s, u32 dpy, u32 *maj, u32 *min, u32 *ret) { (void)s; (void)dpy; if (maj) *maj = 1; if (min) *min = 1; if (ret) *ret = 1; return 0; }
static u32 egl11_term(void *s, u32 dpy, u32 *ret) { (void)s; (void)dpy; if (ret) *ret = 1; return 0; }
static u32 egl11_choose(void *s, u32 dpy, const int *a, u32 *cfgs, int sz, int *num, u32 *ret) {
    (void)s; (void)dpy; (void)a; (void)sz; if (cfgs) *cfgs = 1; if (num) *num = 1; if (ret) *ret = 1; return 0;
}
static u32 egl11_mkwin(void *s, u32 dpy, u32 cfg, void *win, const int *a, u32 *ret) { (void)s; (void)dpy; (void)cfg; (void)win; (void)a; if (ret) *ret = 1; return 0; }
static u32 egl11_mkpb(void *s, u32 dpy, u32 cfg, const int *a, u32 *ret) { (void)s; (void)dpy; (void)cfg; (void)a; if (ret) *ret = 1; return 0; }
static u32 egl11_dsts(void *s, u32 dpy, u32 surf, u32 *ret) { (void)s; (void)dpy; (void)surf; if (ret) *ret = 1; return 0; }
static u32 egl11_mkctx(void *s, u32 dpy, u32 cfg, u32 sh, const int *a, u32 *ret) { (void)s; (void)dpy; (void)cfg; (void)sh; (void)a; if (ret) *ret = 1; return 0; }
static u32 egl11_mkcur(void *s, u32 dpy, u32 dr, u32 rd, u32 ctx, u32 *ret) { (void)s; (void)dpy; (void)dr; (void)rd; (void)ctx; if (ret) *ret = 1; return 0; }
static u32 egl11_swap(void *s, u32 dpy, u32 surf, u32 *ret) {
    (void)s; (void)dpy; (void)surf;
    gl_end();
    rt_swapped = 1;
    if (ret) *ret = 1;
    return 0;
}

/* ---- Zeebo IHID (0x0106c411) + IHIDDevice + ISignalCBFactory (0x01041207) ---- */
typedef struct { void **vtbl; void (*pfn)(void *); void *user; } BSig;
static void *g_sig_vtbl[8];
static BSig g_sigs[8];
static int g_nsigs;
static void (*g_hid_pfn)(void *);
static void *g_hid_user;

typedef struct { u32 btn_id; u32 pressed; } HidEv;
static HidEv g_hq[64];
static int g_hqh, g_hqt;
static u32 g_prev_keys;

static u32 sigf_create(void *s, void (*pfn)(void *), void *user, void *ctl, void **ppSig) {
    (void)s; (void)ctl;
    if (g_nsigs >= 8) return 1;
    BSig *sg = &g_sigs[g_nsigs++];
    sg->vtbl = g_sig_vtbl; sg->pfn = pfn; sg->user = user;
    if (ppSig) *ppSig = sg;
    return 0;
}
static void *g_sigf_vtbl[8];
static void *g_sigf_obj = g_sigf_vtbl;

static void *g_hiddev_vtbl[20];
static void *g_hiddev_obj = g_hiddev_vtbl;
static u32 hiddev_reg_in(void *s, BSig *sig) {
    (void)s;
    if (sig) { g_hid_pfn = sig->pfn; g_hid_user = sig->user; }
    return 0;
}
static u32 hiddev_next(void *s, u32 *ev) {
    (void)s;
    if (g_hqh < g_hqt) {
        HidEv e = g_hq[g_hqh++ & 63];
        if (ev) { ev[0] = 0; ev[1] = e.pressed; ev[2] = e.btn_id; }
        return 0;
    }
    return 1;
}

static void *g_hid_vtbl[16];
static void *g_hid_obj = g_hid_vtbl;
static u32 hid_open(void *s, u32 id, void **pp) { (void)s; (void)id; if (pp) *pp = &g_hiddev_obj; return 0; }
static u32 hid_enum(void *s, u32 type, u32 *ids, int maxc, int *cnt) { (void)s; (void)type; (void)maxc; if (ids) *ids = 1; if (cnt) *cnt = 1; return 0; }

void rt_set_keys(u32 mask) {
    static const struct { u32 kbit; u32 hid; } map[] = {
        { K_UP,    0x0106C3FEu },
        { K_LEFT,  0x0106C3FFu },
        { K_DOWN,  0x0106C400u },
        { K_RIGHT, 0x0106C401u },
        { K_PAUSE, 0x0106C403u },
        { K_KNIFE, 0x0106C406u },
        { K_AIM,   0x0106C408u },
        { K_BACK,  0x0106C40Au },
        { K_OK,    0x0106C40Bu },
        { K_MAP,   0x0106C40Cu },
        { K_INV,   0x0106C40Du }
    };
    u32 diff = mask ^ g_prev_keys;
    if (!diff) return;
    g_prev_keys = mask;
    int i, pushed = 0;
    for (i = 0; i < (int)(sizeof(map) / sizeof(*map)); i++) {
        if (diff & map[i].kbit) {
            g_hq[g_hqt++ & 63] = (HidEv){ map[i].hid, (mask & map[i].kbit) ? 1u : 0u };
            pushed = 1;
        }
    }
    if (pushed && g_hid_pfn) g_hid_pfn(g_hid_user);
}

/* ---- IMedia (0x0100550a WAV IMA-ADPCM SE, 0x01005501 MIDI BGM) ---- */
typedef struct {
    void **vtbl;
    u32 clsid;
    int used;
    const u8 *data;
    u32 size;
    int vol;
    int vid;       /* WAV voice id or -1 */
    int playing;
    void (*pfn)(void *, void *);
    void *puser;
} BMedia;
static void *g_media_vtbl[16];
static BMedia g_media[24];

static void media_notify(BMedia *m, u32 status) {
    if (!m || !m->pfn) return;
    u32 ev[8]; memset(ev, 0, sizeof ev);
    ev[1] = (u32)m; /* pIMedia */
    ev[2] = 4;      /* MM_CMD_PLAY */
    ev[4] = status; /* 1=START, 2=DONE, 3=ABORT */
    m->pfn(m->puser, ev);
}
static u32 media_release(BMedia *m) {
    if (m && m->used) {
        if (m->clsid == 0x01005501u && m->playing) snd_midi_stop();
        else if (m->vid >= 0) { snd_stop_voice(m->vid); m->vid = -1; }
        m->playing = 0; m->used = 0;
    }
    return 0;
}
static u32 media_regnotify(BMedia *m, void (*pfn)(void *, void *), void *puser) {
    if (m) { m->pfn = pfn; m->puser = puser; }
    return 0;
}
static u32 media_setparm(BMedia *m, u32 parm, u32 p1, u32 p2) {
    (void)p2;
    if (!m) return 1;
    if (parm == 1 && p1) { /* MM_PARM_MEDIA_DATA */
        const u32 *md = (const u32 *)p1;
        m->data = (const u8 *)md[1];
        m->size = md[2];
    } else if (parm == 3) { /* MM_PARM_VOLUME */
        m->vol = (int)p1;
        if (m->clsid == 0x01005501u) snd_midi_vol(m->vol);
        else if (m->vid >= 0) snd_set_voice_vol(m->vid, m->vol * 256 / 100);
    }
    return 0;
}
static u32 media_getparm(BMedia *m, u32 parm, u32 *p1, u32 *p2) {
    (void)p2;
    if (parm == 3 && p1) *p1 = (u32)(m ? m->vol : 80);
    return 0;
}
static u32 media_play(BMedia *m) {
    if (!m || !m->data || !m->size) return 1;
    if (m->clsid == 0x01005501u) {
        snd_midi_play(m->data, m->size, 1);
        m->playing = 1;
        media_notify(m, 1);
    } else {
        m->vid = snd_play_wav(m->data, m->size, m->vol * 256 / 100, 0);
        m->playing = (m->vid >= 0);
        media_notify(m, 1);
    }
    return 0;
}
static u32 media_stop(BMedia *m) {
    if (!m) return 0;
    if (m->clsid == 0x01005501u) snd_midi_stop();
    else if (m->vid >= 0) { snd_stop_voice(m->vid); m->vid = -1; }
    m->playing = 0;
    return 0;
}

static void *media_alloc(u32 clsid) {
    int i;
    for (i = 0; i < 24; i++) {
        if (!g_media[i].used) {
            memset(&g_media[i], 0, sizeof(BMedia));
            g_media[i].vtbl = g_media_vtbl;
            g_media[i].clsid = clsid;
            g_media[i].vol = 85;
            g_media[i].vid = -1;
            g_media[i].used = 1;
            return &g_media[i];
        }
    }
    return 0;
}

/* ---- IShell ---- */
static void *g_shell_vtbl[64];
static void *g_shell_obj = g_shell_vtbl;

static u32 shell_closeapplet(void *s, int ret_idle) { (void)s; (void)ret_idle; rt_exit = 1; return 0; }
static u32 shell_resume(void *s, u32 *pcb) {
    (void)s;
    if (!rt_exit && pcb && pcb[4]) timer_set(0, (void (*)(void *))pcb[4], (void *)pcb[5]);
    return 0;
}

static u32 shell_create(void *s, u32 clsid, void **pp) {
    (void)s;
    void *o = 0;
    switch (clsid) {
        case 0x01001001u: o = &g_disp_obj; break;
        case 0x01001002u: o = &g_heap_obj; break;
        case 0x01001003u: o = &g_fmgr_obj; break;
        case 0x0103d8ecu:
        case 0x0102f681u:
        case 0x01014bc4u: o = &g_egl11_obj; break;
        case 0x010127d4u:
        case 0x01014bc3u: o = &g_igl11_obj; break;
        case 0x0106c411u: o = &g_hid_obj; break;
        case 0x01041207u: o = &g_sigf_obj; break;
        case 0x0100550au:
        case 0x01005501u: o = media_alloc(clsid); break;
        default: o = 0; break;
    }
    if (pp) *pp = o;
    return o ? 0 : 1;
}
static void shell_getdevinfo(void *s, u8 *di) {
    (void)s;
    if (!di) return;
    u16 sz = *(u16 *)(di + 44);
    if (sz < 48 || sz > 128) sz = 64;
    memset(di, 0, sz);
    *(u16 *)(di + 0)  = (u16)g_scrw;
    *(u16 *)(di + 2)  = (u16)g_scrh;
    *(u16 *)(di + 8)  = 16;
    *(u32 *)(di + 20) = 0x70746272u;
    *(u16 *)(di + 36) = (u16)g_scrw;
    *(u16 *)(di + 38) = (u16)g_scrh;
    *(u16 *)(di + 40) = 256;
    *(u16 *)(di + 44) = sz;
}
static u32 shell_settimerex(void *s, u32 ms, u32 *pcb) {
    (void)s;
    if (pcb && pcb[4]) timer_set(ms, (void (*)(void *))pcb[4], (void *)pcb[5]);
    return 0;
}
static u32 shell_canceltimer(void *s, void (*cb)(void *), void *user) {
    (void)s; timer_cancel(cb, user); return 0;
}

static void init_vtables(void) {
    int i;
    for (i = 0; i < 96; i++) g_helper_vtbl[i] = (void *)b_nop0;
    g_helper_vtbl[0]  = (void *)memmove;
    g_helper_vtbl[1]  = (void *)memset;
    g_helper_vtbl[2]  = (void *)rt_strcpy;
    g_helper_vtbl[3]  = (void *)rt_strcat;
    g_helper_vtbl[4]  = (void *)rt_strcmp;
    g_helper_vtbl[5]  = (void *)rt_strlen;
    g_helper_vtbl[8]  = (void *)b_sprintf;
    g_helper_vtbl[20] = (void *)b_nop0;
    g_helper_vtbl[26] = (void *)b_malloc;
    g_helper_vtbl[27] = (void *)b_free;
    g_helper_vtbl[29] = (void *)b_realloc;
    g_helper_vtbl[39] = (void *)b_dbgprintf;
    g_helper_vtbl[42] = (void *)b_getrand;
    g_helper_vtbl[44] = (void *)b_getuptimems;
    g_helper_vtbl[48] = (void *)b_getappinst;
    g_helper_vtbl[51] = (void *)rt_strncmp;
    g_helper_vtbl[55] = (void *)rt_memcmp;
    g_helper_vtbl[57] = (void *)b_utf8towstr;
    g_helper_vtbl[79] = (void *)b_vsprintf;

    for (i = 0; i < 64; i++) g_shell_vtbl[i] = (void *)com_nop;
    g_shell_vtbl[0]  = (void *)com_addref;
    g_shell_vtbl[1]  = (void *)com_release;
    g_shell_vtbl[2]  = (void *)shell_create;
    g_shell_vtbl[4]  = (void *)shell_getdevinfo;
    g_shell_vtbl[6]  = (void *)shell_closeapplet;
    g_shell_vtbl[11] = (void *)shell_settimerex;
    g_shell_vtbl[12] = (void *)shell_canceltimer;
    g_shell_vtbl[36] = (void *)shell_resume;

    for (i = 0; i < 16; i++) g_heap_vtbl[i] = (void *)com_nop;
    g_heap_vtbl[0] = (void *)com_addref; g_heap_vtbl[1] = (void *)com_release; g_heap_vtbl[6] = (void *)heap_check;

    for (i = 0; i < 24; i++) g_disp_vtbl[i] = (void *)com_nop;
    g_disp_vtbl[0] = (void *)com_addref; g_disp_vtbl[1] = (void *)com_release; g_disp_vtbl[16] = (void *)disp_getbmp;

    for (i = 0; i < 16; i++) g_bmp_vtbl[i] = (void *)com_nop;
    g_bmp_vtbl[0] = (void *)com_addref; g_bmp_vtbl[1] = (void *)com_release; g_bmp_vtbl[2] = (void *)bmp_qi;

    for (i = 0; i < 24; i++) g_fmgr_vtbl[i] = (void *)com_nop;
    g_fmgr_vtbl[0] = (void *)com_addref; g_fmgr_vtbl[1] = (void *)com_release; g_fmgr_vtbl[2] = (void *)fmgr_open; g_fmgr_vtbl[7] = (void *)fmgr_remove;

    for (i = 0; i < 16; i++) g_file_vtbl[i] = (void *)com_nop;
    g_file_vtbl[0] = (void *)com_addref; g_file_vtbl[1] = (void *)file_release;
    g_file_vtbl[3] = (void *)file_read;  g_file_vtbl[5] = (void *)file_write;
    g_file_vtbl[6] = (void *)file_getinfo; g_file_vtbl[7] = (void *)file_seek;

    for (i = 0; i < 32; i++) g_egl11_vtbl[i] = (void *)com_nop;
    g_egl11_vtbl[0]  = (void *)com_addref; g_egl11_vtbl[1]  = (void *)com_release; g_egl11_vtbl[2]  = (void *)egl11_qi;
    g_egl11_vtbl[3]  = (void *)egl11_geterr; g_egl11_vtbl[4] = (void *)egl11_getdpy; g_egl11_vtbl[5] = (void *)egl11_init;
    g_egl11_vtbl[6]  = (void *)egl11_term; g_egl11_vtbl[9] = (void *)egl11_choose; g_egl11_vtbl[11] = (void *)egl11_mkwin;
    g_egl11_vtbl[13] = (void *)egl11_mkpb; g_egl11_vtbl[14] = (void *)egl11_dsts; g_egl11_vtbl[16] = (void *)egl11_mkctx;
    g_egl11_vtbl[17] = (void *)egl11_dsts; g_egl11_vtbl[18] = (void *)egl11_mkcur; g_egl11_vtbl[25] = (void *)egl11_swap;

    for (i = 0; i < 128; i++) g_igl11_vtbl[i] = gl_igl11_slot(i);

    for (i = 0; i < 16; i++) g_hid_vtbl[i] = (void *)com_nop;
    g_hid_vtbl[0] = (void *)com_addref; g_hid_vtbl[1] = (void *)com_release; g_hid_vtbl[3] = (void *)hid_open; g_hid_vtbl[7] = (void *)hid_enum;

    for (i = 0; i < 20; i++) g_hiddev_vtbl[i] = (void *)com_nop;
    g_hiddev_vtbl[0] = (void *)com_addref; g_hiddev_vtbl[1] = (void *)com_release;
    g_hiddev_vtbl[8] = (void *)hiddev_reg_in; g_hiddev_vtbl[9] = (void *)hiddev_next;

    for (i = 0; i < 8; i++) { g_sigf_vtbl[i] = (void *)com_nop; g_sig_vtbl[i] = (void *)com_nop; }
    g_sigf_vtbl[0] = (void *)com_addref; g_sigf_vtbl[1] = (void *)com_release; g_sigf_vtbl[3] = (void *)sigf_create;
    g_sig_vtbl[0] = (void *)com_addref; g_sig_vtbl[1] = (void *)com_release;

    for (i = 0; i < 16; i++) g_media_vtbl[i] = (void *)com_nop;
    g_media_vtbl[0] = (void *)com_addref; g_media_vtbl[1] = (void *)media_release;
    g_media_vtbl[3] = (void *)media_regnotify; g_media_vtbl[4] = (void *)media_setparm;
    g_media_vtbl[5] = (void *)media_getparm; g_media_vtbl[6] = (void *)media_play;
    g_media_vtbl[8] = (void *)media_stop;
}

/* ---- Public Runtime Lifecycle ---- */
typedef u32 (*FnModLoad)(void *pIShell, void *ph, void **ppMod);
typedef u32 (*FnModCreate)(void *pMod, void *pIShell, u32 clsid, void **ppObj);
typedef u32 (*FnAppEvent)(void *pApp, u32 evt, u32 wp, u32 dw);

int rt_init(const char *dir, u16 *fb, int w, int h) {
    char path[128], msg[128];
    rt_strcpy(g_dir, dir);
    g_scrw = w; g_scrh = h;
    gl_init(fb, w, h);
    init_vtables();

    rt_fmt(path, "%s/bio4_brew.mod", g_dir);
    void *fh = p_open(path, 0);
    if (!fh) { p_log("cannot open bio4_brew.mod"); return 1; }
    int sz = p_size(fh);
    if (sz <= 0x200 || sz > 0x88000) { p_close(fh); p_log("bad bio4_brew.mod size"); return 2; }

    u8 *chunk = (u8 *)p_code(0x90000u);
    if (!chunk) { p_close(fh); p_log("p_code failed"); return 3; }
    memset(chunk, 0, 0x90000u);
    g_mod_base = chunk + 0x1000;
    int got = p_read(fh, 0, g_mod_base, sz);
    p_close(fh);
    if (got != sz) { p_log("short read bio4_brew.mod"); return 4; }

    /* BREW ABI: helper vtable pointer at mod_base - 4 */
    *(void **)(g_mod_base - 8) = 0;
    *(void **)(g_mod_base - 4) = g_helper_vtbl;
    p_sync(chunk, 0x90000u);

    rt_fmt(msg, "loaded bio4_brew.mod (%d bytes) at %x", sz, (u32)g_mod_base);
    p_log(msg);

    void *pMod = 0;
    u32 r = ((FnModLoad)g_mod_base)(&g_shell_obj, 0, &pMod);
    p_sync(chunk, 0x90000u); /* flush self-relocated code/data */
    if (r != 0 || !pMod) { rt_fmt(msg, "AEEMod_Load failed: %u", r); p_log(msg); return 5; }

    void *app = 0;
    void **mod_vtbl = *(void ***)pMod;
    FnModCreate fn_create = (FnModCreate)mod_vtbl[2];
    r = fn_create(pMod, &g_shell_obj, 0x0108af6cu, (void **)&g_pApp);
    app = g_pApp;
    if (r != 0 || !app) { rt_fmt(msg, "CreateInstance failed: %u", r); p_log(msg); return 6; }

    void **app_vtbl = *(void ***)app;
    FnAppEvent fn_evt = (FnAppEvent)app_vtbl[2];
    fn_evt(app, 0 /* EVT_APP_START */, 0, 0);
    p_log("EVT_APP_START ok");
    return 0;
}

static int valid_heap(u32 p) {
    return p && !(p & 3u) && p >= g_heap_lo && p + 32u <= g_heap_hi;
}

static void apply_cheats(void) {
    int ch = rt_cheats;
    if (!ch || !g_mod_base) return;
    u8 *m = g_mod_base;
    /* Inventory singleton initialized flag at mod+0x77a70 (obj at mod+0x77a74) */
    if (*(u32 *)(m + 0x77a70u) == 1u) {
        if (ch & CH_MONEY) {
            u32 *ptas = (u32 *)(m + 0x77ba0u);
            if (*ptas < 999999u) *ptas = 999999u;
        }
        if (ch & CH_AMMO) {
            u32 gun = *(u32 *)(m + 0x77a90u);
            if (valid_heap(gun)) {
                u16 *clip = (u16 *)(gun + 12u);
                if (*clip < 99u) *clip = 99u;
            }
            u32 n = *(u32 *)(m + 0x77a84u);
            int cnt = 0;
            while (valid_heap(n) && cnt < 48) {
                u32 def = *(u32 *)(n + 8u);
                if (valid_heap(def)) {
                    u32 tp = *(u32 *)(def + 8u) & 0xffu;
                    u16 *q = (u16 *)(n + 12u);
                    if (tp == 1u && *q < 999u) *q = 999u;
                }
                n = *(u32 *)(n + 4u);
                cnt++;
            }
        }
    }
}

int rt_frame(void) {
    int i;
    rt_swapped = 0;
    g_now_ms += 45;
    apply_cheats();
    /* Notify finished WAV SE voices so the game recycles its channels */
    for (i = 0; i < 24; i++) {
        if (g_media[i].used && g_media[i].clsid == 0x0100550au && g_media[i].playing) {
            if (!snd_voice_active(g_media[i].vid)) {
                g_media[i].playing = 0;
                g_media[i].vid = -1;
                media_notify(&g_media[i], 2); /* MM_STATUS_DONE */
            }
        }
    }
    for (i = 0; i < 16 && !rt_exit; i++) {
        if (g_timers[i].active && g_now_ms >= g_timers[i].fire_ms) {
            void (*cb)(void *) = g_timers[i].cb;
            void *usr = g_timers[i].user;
            g_timers[i].active = 0;
            cb(usr);
        }
    }
    return rt_swapped;
}

void rt_pause(void) {
    if (g_pApp) {
        void **vt = *(void ***)g_pApp;
        ((FnAppEvent)vt[2])(g_pApp, 2 /* EVT_APP_SUSPEND */, 0, 0);
    }
}
void rt_resume(void) {
    if (g_pApp) {
        void **vt = *(void ***)g_pApp;
        ((FnAppEvent)vt[2])(g_pApp, 3 /* EVT_APP_RESUME */, 0, 0);
    }
}
void rt_stats(char *o) {
    rt_fmt(o, "mem %u/%uK, %u draws %u tris %uK px",
        g_inuse >> 10, g_peak >> 10, gl_draws >> 6, gl_tris >> 6, gl_pix >> 16);
    gl_draws = gl_tris = gl_pix = 0;
}
