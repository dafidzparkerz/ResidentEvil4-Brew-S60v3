/* OpenGL ES 1.x in software, only what Resident Evil 4 uses: textured triangles with a constant colour, a light map, linear fog,
   alpha test and two kinds of blending. 16 bit colour and depth. Textures are 8 bit with a palette and stay that way. */
#include "rt.h"
#ifdef GL_SOFT
#define GL_FN(x) x##_soft
#else
#define GL_FN(x) x##_vfp
u32 gl_draws, gl_tris, gl_pix; int gl_skip;                /* gl_skip: the game goes on, but nothing is drawn */
int gl_low, gl_switches;
#endif
#define INL static __inline __attribute__((always_inline))
#define EMASK 0x07E0F81Fu                                   /* a 565 colour spread out, so that one multiplication does all three channels */
#define EXP(c) (((c) | (c) << 16) & EMASK)
#define PACK(e) ((u16)((e) | (e) >> 16))
#define RGB(r, g, b) ((u32)((r) >> 3 << 11 | (g) >> 2 << 5 | (b) >> 3))
typedef struct { int w, h, lw, lh, nl, grey, alpha, tinted; u8 *px[8]; u16 *px16[8]; u8 *pa[8]; u8 *lpx; u32 *rgba; u8 (*pal)[4]; u32 *e; u32 *lm; u8 *lmg; int tint[3]; u32 *pc; u32 pkey; u8 *al; } Tex;      /* px16: mipmapped RGB565 ATC textures */
#define NTEX 1024
static Tex g_tex[NTEX]; static int g_ntex = 1;
static u16 *g_fb; static u16 *g_z; static int g_w, g_h, g_bw;
#ifdef GL_SOFT
static s32 Mx[3][16], T1x[16], g_mvpx[16];
static int g_col_i[4] = { 256, 256, 256, 256 }, g_cc_rgb, g_fogc_i[3], g_aref_i;
static s32 g_fogs_x, g_foge_x = 65536;
#else
static float M[3][16], T1[16], g_mvp[16];
static float g_aref, g_col[4] = { 1, 1, 1, 1 }, g_cc[4], g_fogc[4], g_fogs, g_foge = 1;
#endif
static int g_mm, g_mvpok;
static int au, cau, g_bound[2], g_texon[2], g_env[2] = { 0x2100, 0x2100 }, g_vp[4], g_sc[4], g_bs = 1, g_bd, g_ff = 0x901, g_cull = 0x405, g_dm = 1, g_fogm;
static int e_alpha, e_blend, e_depth, e_cull, e_fog, e_sc;
typedef struct { int on, n, type, stride; const u8 *p; } Arr; static Arr g_va, g_ta[2];
/* ---- transformed vertices, kept per draw call ---- */
#ifdef GL_SOFT
typedef struct { s32 sx, sy, w; int zi; u16 oc, stamp; s32 u, v; } Vtx;             /* 28 bytes, pure 16.16 fixed-point */
typedef struct { s32 x, y, z; } Vc;                                                 /* 16.16 clip-space coords */
typedef struct { s32 x, y, w, u, v, u2, v2; int zi; } P;                            /* 16.16 screen & texel coords */
typedef struct { s32 x, y, z, w, s, t, s2, t2; } C;                                 /* 16.16 clip polygon vertex */
#else
typedef struct { float sx, sy, iw, w; int zi; u16 oc, stamp; float u, v; } Vtx;     /* 32 bytes: one ARM11 cache line */
typedef struct { float x, y, z; } Vc;                                               /* clip-space coords, read only when clipping */
typedef struct { float x, y, iw, w, u, v, u2, v2; int zi; } P;                      /* a corner ready to draw; u, v in texels */
typedef struct { float x, y, z, w, s, t, s2, t2; } C;                              /* a corner in clip space */
#endif
static Vtx *g_v; static Vc *g_vc; static void *g_vraw; static int g_vn; static u16 g_stamp = 1;
static void newstamp(void) { if (++g_stamp == 0) { int i; for (i = 0; i < g_vn; i++) g_v[i].stamp = 0; g_stamp = 1; } }
static int cx0, cy0, cx1, cy1;
/* light mode: 1=HALF (320x120 3D), 2=ULTRA (160x120 3D -> 2x2 upscale), while 2D HUD/menus stay crisp 320x240 */
extern int gl_switches; static int g_half, g_flat, g_xo, g_yo, g_cleared, g_zfull = 1; static u16 *g_full, *g_lowb; static u32 g_clear_k;
static void fill(u16 *d, u32 v, int n);
#ifdef GL_SOFT
static s32 g_vpx_i, g_vpy_i, g_vpsx_i, g_vpsy_i, d_fo_i, d_fk_i;
static s32 g_tmx[2][6];
static void vpupd(void) {
    if (g_half == 2) {
        g_vpsx_i = g_vp[2] << 14; g_vpx_i = ((g_vp[0] - g_xo) << 15) + g_vpsx_i;
        g_vpsy_i = g_vp[3] << 14; g_vpy_i = ((g_h - g_vp[1] - g_yo) << 15) - g_vpsy_i;
    } else if (g_half == 1) {
        g_vpsx_i = g_vp[2] << 15; g_vpx_i = (g_vp[0] << 16) + g_vpsx_i;
        g_vpsy_i = g_vp[3] << 14; g_vpy_i = ((g_h - g_vp[1] - g_yo) << 15) - g_vpsy_i;
    } else {
        g_vpsx_i = g_vp[2] << 15; g_vpx_i = (g_vp[0] << 16) + g_vpsx_i;
        g_vpsy_i = g_vp[3] << 15; g_vpy_i = ((g_h - g_vp[1]) << 16) - g_vpsy_i;
    }
}
#else
static float g_xs = 1.f, g_ys = 1.f, g_vpx, g_vpy, g_vpsx, g_vpsy;
static void vpupd(void) {
    g_vpsx = .5f * g_vp[2] * g_xs; g_vpx = (g_vp[0] - (float)g_xo) * g_xs + g_vpsx;
    g_vpsy = .5f * g_vp[3] * g_ys; g_vpy = (g_h - g_vp[1] - (float)g_yo) * g_ys - g_vpsy;
}
#endif
static void half(int mode)
{
    static int top, bot, lft, rgt; int y;
    if (mode > 2) mode = 2;
    if (mode == g_half) return;
    if (mode && !g_lowb) g_lowb = (u16 *)rt_malloc((u32)(g_w * ((g_h >> 1) + 1) * 2));
    if (g_half && mode) half(0);
    g_half = mode; gl_switches++;
    if (mode == 1) {
        int n = g_w * 2;
        top = g_h - g_vp[1] - g_vp[3]; bot = g_h - g_vp[1];
        if (top < 0) top = 0; if (bot > g_h) bot = g_h;
        g_xo = 0; g_yo = top & 1; g_bw = g_w;
        if (g_cleared) {
            fill(g_lowb, g_clear_k, g_w * ((bot - g_yo + 1) >> 1));
            g_cleared = 0;
        } else {
            for (y = top; y < bot; y += 2) memcpy(g_lowb + ((y - g_yo) >> 1) * g_w, g_full + y * g_w, n);
        }
        g_fb = g_lowb;
#ifndef GL_SOFT
        g_xs = 1.f; g_ys = .5f;
#endif
    } else if (mode == 2) {
        int bw = g_w >> 1;
        lft = g_vp[0] & ~1; rgt = (g_vp[0] + g_vp[2] + 1) & ~1;
        top = g_h - g_vp[1] - g_vp[3]; bot = g_h - g_vp[1];
        if (lft < 0) lft = 0; if (rgt > g_w) rgt = g_w;
        if (top < 0) top = 0; if (bot > g_h) bot = g_h;
        g_xo = 0; g_yo = top & 1; g_bw = bw;
        if (g_cleared) {
            fill(g_lowb, g_clear_k, bw * ((g_h >> 1) + 1));
            g_cleared = 0;
        } else {
            int hw = (rgt - lft) >> 1, lx = lft >> 1, x;
            for (y = top; y < bot; y += 2) {
                const u16 *s = g_full + y * g_w + lft;
                u16 *d = g_lowb + ((y - g_yo) >> 1) * bw + lx;
                for (x = 0; x < hw; x++) d[x] = s[x * 2];
            }
        }
        g_fb = g_lowb;
#ifndef GL_SOFT
        g_xs = .5f; g_ys = .5f;
#endif
    } else {
        if (g_bw == (g_w >> 1)) {
            int bw = g_w >> 1, hw = (rgt - lft) >> 1, lx = lft >> 1, x;
            for (y = top; y < bot; y += 2) {
                const u16 *s = g_lowb + ((y - g_yo) >> 1) * bw + lx;
                u32 *d0 = (u32 *)(g_full + y * g_w + lft);
                u32 *d1 = (y + 1 < bot) ? (u32 *)(g_full + (y + 1) * g_w + lft) : 0;
                if (d1) {
                    for (x = 0; x < hw; x++) { u32 c = s[x]; c |= c << 16; d0[x] = c; d1[x] = c; }
                } else {
                    for (x = 0; x < hw; x++) { u32 c = s[x]; c |= c << 16; d0[x] = c; }
                }
            }
        } else {
            int n = g_w * 2;
            for (y = top; y < bot; y++) memcpy(g_full + y * g_w, g_lowb + ((y - g_yo) >> 1) * g_w, n);
        }
        g_fb = g_full; g_bw = g_w; g_xo = 0; g_yo = 0;
#ifndef GL_SOFT
        g_xs = 1.f; g_ys = 1.f;
#endif
    }
    vpupd();
}
void GL_FN(gl_end)(void) { half(0); g_flat = 0; g_cleared = 0; }

/* ---- state of the current draw ---- */
#ifdef __arm__
INL u32 uadd16(u32 a, u32 b) { u32 r; __asm__("uadd16 %0, %1, %2" : "=r"(r) : "r"(a), "r"(b)); return r; }
#else
INL u32 uadd16(u32 a, u32 b) { return ((a + b) & 0xffffu) | (((a & 0xffff0000u) + (b & 0xffff0000u)) & 0xffff0000u); }
#endif
INL u32 packuv(u32 u, u32 v) { return ((u + 0x8000u) & 0xffff0000u) | ((v + 0x8000u) >> 16); }
static const u8 *d_px, *d_px2, *d_lpx, *d_al, *d_pa; static const u16 *d_px16; static const u32 *d_pal, *d_rgba, *d_lm; static u32 d_fe[33], d_fog, d_flat;
static int d_lw, d_lh, d_um, d_vm, d_us, d_vs, d_ush0, d_vsh0, d_lw2, d_lh2, d_us2, d_vs2, d_ush20, d_vsh20, d_rawuv, d_aref, d_zt, d_zw, d_blend, d_fa, d_grey;
static int d_tr = 256, d_tg = 256, d_tb = 256, d_twhite = 1;
static int g_cmask = 15;
#ifndef GL_SOFT
static float d_fk, d_fo;
#endif
static u8 d_albuf[256]; static Tex *d_t, *d_t2; static int d_ff, d_cullon;
enum { F_TEX = 1, F_LM = 2, F_ATEST = 4, F_BLEND = 8, F_ADD = 16, F_Z = 32, F_FOG = 64, F_GREY = 128 };
#define IDX_GEN(u, lw, us, vs) ((((u) << 16) >> (vs)) << (lw) | ((u) >> (us)))
#define IDX_AA(u) ((((u) << 16) >> 22) << 10 | ((u) >> 22))
#define IDX_99(u) ((((u) << 16) >> 23) << 9 | ((u) >> 23))
#define IDX_88(u) (((u) & 0xff00u) | ((u) >> 24))
#define IDX_77(u) ((((u) & 0xfe00u) >> 2) | ((u) >> 25))
#define IDX_66(u) ((((u) & 0xfc00u) >> 4) | ((u) >> 26))
#define IDX_K(k, u, lw, us, vs) ((k) == 0 ? IDX_99(u) : (k) == 1 ? IDX_88(u) : (k) == 2 ? IDX_77(u) : (k) == 3 ? IDX_66(u) : (k) == 4 ? IDX_AA(u) : IDX_GEN(u, lw, us, vs))
#define LOCALS const u8 *px = d_px, *al = d_al, *px2 = d_px2, *lpx = d_lpx; const u32 *pal = d_pal, *lm = d_lm; int lw = d_lw, us = d_us, vs = d_vs, lw2 = d_lw2, us2 = d_us2, vs2 = d_vs2; u32 fe = d_fe[fa], flat = d_flat;
INL void spanx(int fl, int k1, int k2, u16 *o, u16 *zb, int n, int z, int dz, u32 uv, u32 duv, u32 ab, u32 dab, u32 fa, const u8 *px, const u8 *al, const u8 *px2, const u32 *pal, const u32 *lm, const u8 *lpx, int lw, int us, int vs, int lw2, int us2, int vs2, u32 fe, u32 flat)
{
    do {
        if (!(fl & F_Z) || ((u32)z >> 14) <= *zb) {
            u32 e, i = 0;
            if (fl & F_TEX) { i = px[IDX_K(k1, uv, lw, us, vs)]; if ((fl & F_ATEST) && al[i] < d_aref) goto next; e = pal[i]; } else e = flat;
            if ((fl & (F_LM | F_GREY | F_FOG)) == (F_LM | F_GREY | F_FOG)) {
                u32 l = lpx[IDX_K(k2, ab, lw2, us2, vs2)];
                u32 k = (l * fa + 16) >> 5;
                e = (e * k + fe) >> 5 & EMASK;
            } else {
                if (fl & F_LM) {
                    u32 idx2 = IDX_K(k2, ab, lw2, us2, vs2);
                    if (fl & F_GREY) e = (e * lpx[idx2] >> 5) & EMASK;
                    else { u32 l = lm[px2[idx2]]; e = ((e & 0x1f) * (l & 63) >> 5) | (((e & 0xf800) * (l >> 8 & 63) >> 5) & 0xf800) | (((e >> 5 & 0x3f0000) * (l >> 16)) & 0x07e00000); }
                }
                if (fl & F_FOG) e = (e * fa + fe) >> 5 & EMASK;
            }
            if (fl & (F_BLEND | F_ADD)) {
                u32 s = (fl & F_TEX) ? al[i] : (u32)d_fa, d; s = (s + 4) >> 3; if (!s) goto next;
                if (fl & F_ADD) { u32 t; d = EXP((u32)*o); d += (e * s >> 5) & EMASK; t = d & 0x08010020u; d = (d | (t - (t >> 5))) & EMASK; if (t & 0x08000000u) d |= 0x07E00000u; e = d; }
                else if (s < 32) { d = EXP((u32)*o); e = (e * s + d * (32 - s)) >> 5 & EMASK; }
            }
            *o = PACK(e); if (fl & F_Z) if (!(fl & (F_BLEND | F_ADD)) || d_zw) *zb = (u16)((u32)z >> 14);
        }
next:   o++; if (fl & F_Z) { zb++; z += dz; } if (fl & F_TEX) uv = uadd16(uv, duv); if (fl & F_LM) ab = uadd16(ab, dab);
    } while (--n);
}
INL void span(int fl, int k1, int k2, u16 *o, u16 *zb, int n, int z, int dz, u32 uv, u32 duv, u32 ab, u32 dab, u32 fa) { LOCALS spanx(fl, k1, k2, o, zb, n, z, dz, uv, duv, ab, dab, fa, px, al, px2, pal, lm, lpx, lw, us, vs, lw2, us2, vs2, fe, flat); }
/* all lines y..y1 (split at ym) of a triangle without perspective, in one call */
typedef void (*SpanF)(u16 *, u16 *, int, int, int, u32, u32, u32, u32, u32);
typedef struct { int y, ym, y1, xl, sl, xr1, sr1, xr2, sr2, right, zx, zy, ux, uy, vx, vy, ax, ay, bx, by; u32 z0, u0, v0, a0, b0, fa; SpanF f; } Scan;
INL void scan(int fl, int k1, int k2, const Scan *s)
{
    int y = s->y, ym = s->ym, y1 = s->y1, xl = s->xl, sl = s->sl, right = s->right, np = 0, w = g_bw;
    u16 *ro = g_fb + y * w, *rz = (fl & F_Z) ? g_z + y * w : 0;
    u32 fa = s->fa;
    u32 z0 = (fl & F_Z) ? s->z0 + (u32)(y * s->zy) : 0;
    u32 u0 = (fl & F_TEX) ? s->u0 + (u32)(y * s->uy) : 0, v0 = (fl & F_TEX) ? s->v0 + (u32)(y * s->vy) : 0;
    u32 a0 = (fl & F_LM) ? s->a0 + (u32)(y * s->ay) : 0, b0 = (fl & F_LM) ? s->b0 + (u32)(y * s->by) : 0;
    u32 duv = (fl & F_TEX) ? packuv((u32)s->ux, (u32)s->vx) : 0;
    u32 dab = (fl & F_LM) ? packuv((u32)s->ax, (u32)s->bx) : 0;
    int half_i;
    LOCALS
    for (half_i = 0; half_i < 2; half_i++) {
        int ye = half_i ? y1 : ym, xr = half_i ? s->xr2 : s->xr1, sr = half_i ? s->sr2 : s->sr1;
        for (; y < ye; y++, xl += sl, xr += sr, ro += w) {
            int x0 = (right ? xl : xr) >> 16, x1 = (right ? xr : xl) >> 16, n, z = 0;
            if (x0 < cx0) x0 = cx0; if (x1 > cx1) x1 = cx1; n = x1 - x0;
            if (n > 0) {
                np += n;
                if (fl & F_Z) { z = (int)(z0 + (u32)(x0 * s->zx)); if (z < 0) z = 0; }
                spanx(fl, k1, k2, ro + x0, (fl & F_Z) ? rz + x0 : 0, n, z, s->zx,
                    (fl & F_TEX) ? packuv(u0 + (u32)(x0 * s->ux), v0 + (u32)(x0 * s->vx)) : 0, duv,
                    (fl & F_LM) ? packuv(a0 + (u32)(x0 * s->ax), b0 + (u32)(x0 * s->bx)) : 0, dab,
                    fa, px, al, px2, pal, lm, lpx, lw, us, vs, lw2, us2, vs2, fe, flat);
            }
            if (fl & F_Z) { rz += w; z0 += s->zy; }
            if (fl & F_TEX) { u0 += s->uy; v0 += s->vy; }
            if (fl & F_LM) { a0 += s->ay; b0 += s->by; }
        }
    }
    gl_pix += np;
}
static void scan_any(const Scan *s)
{
    int y = s->y, ym = s->ym, y1 = s->y1, xl = s->xl, sl = s->sl, right = s->right, np = 0, w = g_bw, half_i;
    u16 *ro = g_fb + y * w, *rz = g_z + y * w;
    u32 fa = s->fa, z0 = s->z0 + (u32)(y * s->zy), u0 = s->u0 + (u32)(y * s->uy), v0 = s->v0 + (u32)(y * s->vy);
    for (half_i = 0; half_i < 2; half_i++) {
        int ye = half_i ? y1 : ym, xr = half_i ? s->xr2 : s->xr1, sr = half_i ? s->sr2 : s->sr1;
        for (; y < ye; y++, xl += sl, xr += sr, ro += w, rz += w, z0 += s->zy, u0 += s->uy, v0 += s->vy) {
            int x0 = (right ? xl : xr) >> 16, x1 = (right ? xr : xl) >> 16, n, z;
            if (x0 < cx0) x0 = cx0; if (x1 > cx1) x1 = cx1; n = x1 - x0; if (n <= 0) continue;
            np += n; z = (int)(z0 + (u32)(x0 * s->zx)); if (z < 0) z = 0;
            s->f(ro + x0, rz + x0, n, z, s->zx, u0 + (u32)(x0 * s->ux), v0 + (u32)(x0 * s->vx), (u32)s->ux, (u32)s->vx, fa);
        }
    }
    gl_pix += np;
}
typedef void (*ScanF)(const Scan *);
#define SPANK(name, fl, k1, k2) static void name##c(const Scan *s) { scan(fl, k1, k2, s); } static void name(u16 *o, u16 *zb, int n, int z, int dz, u32 uv, u32 duv, u32 ab, u32 dab, u32 fa) { span(fl, k1, k2, o, zb, n, z, dz, uv, duv, ab, dab, fa); }
#define SPAN(name, fl) SPANK(name, fl, -1, -1)
SPAN(s_t, F_TEX | F_Z) SPAN(s_tf, F_TEX | F_Z | F_FOG) SPAN(s_ta, F_TEX | F_Z | F_ATEST) SPAN(s_taf, F_TEX | F_Z | F_ATEST | F_FOG)
SPAN(s_l, F_TEX | F_LM | F_Z) SPAN(s_lf, F_TEX | F_LM | F_Z | F_FOG) SPAN(s_lg, F_TEX | F_LM | F_GREY | F_Z) SPAN(s_lgf, F_TEX | F_LM | F_GREY | F_Z | F_FOG)
SPAN(s_b, F_TEX | F_Z | F_BLEND) SPAN(s_bf, F_TEX | F_Z | F_BLEND | F_FOG) SPAN(s_a, F_TEX | F_Z | F_ADD) SPAN(s_lb, F_TEX | F_LM | F_Z | F_BLEND) SPAN(s_lbf, F_TEX | F_LM | F_Z | F_BLEND | F_FOG) SPAN(s_lgb, F_TEX | F_LM | F_GREY | F_Z | F_BLEND) SPAN(s_lgbf, F_TEX | F_LM | F_GREY | F_Z | F_BLEND | F_FOG)
SPAN(s_2, F_TEX) SPAN(s_2b, F_TEX | F_BLEND) SPAN(s_2a, F_TEX | F_ADD) SPAN(s_2f, 0) SPAN(s_2fb, F_BLEND) SPAN(s_fz, F_Z) SPAN(s_fzb, F_Z | F_BLEND)
/* specialized zero-shift-spill loops for RE4's dominant square texture sizes:
   k1: 0=512, 1=256, 2=128, 3=64;  k2: 0=1024 (IDX_AA=4), 1=256 (IDX_88=1), 2=512 (IDX_99=0) */
#define FL_LGF (F_TEX | F_LM | F_GREY | F_Z | F_FOG)
#define FL_LGBF (F_TEX | F_LM | F_GREY | F_Z | F_BLEND | F_FOG)
SPANK(s_lgf_00, FL_LGF, 0, 4) SPANK(s_lgf_10, FL_LGF, 1, 4) SPANK(s_lgf_20, FL_LGF, 2, 4) SPANK(s_lgf_30, FL_LGF, 3, 4)
SPANK(s_lgf_01, FL_LGF, 0, 1) SPANK(s_lgf_11, FL_LGF, 1, 1) SPANK(s_lgf_21, FL_LGF, 2, 1) SPANK(s_lgf_31, FL_LGF, 3, 1)
SPANK(s_lgf_02, FL_LGF, 0, 0) SPANK(s_lgf_12, FL_LGF, 1, 0) SPANK(s_lgf_22, FL_LGF, 2, 0) SPANK(s_lgf_32, FL_LGF, 3, 0)
static const SpanF g_lgf_s[3][4] = { { s_lgf_00, s_lgf_10, s_lgf_20, s_lgf_30 }, { s_lgf_01, s_lgf_11, s_lgf_21, s_lgf_31 }, { s_lgf_02, s_lgf_12, s_lgf_22, s_lgf_32 } };
static const ScanF g_lgf_c[3][4] = { { s_lgf_00c, s_lgf_10c, s_lgf_20c, s_lgf_30c }, { s_lgf_01c, s_lgf_11c, s_lgf_21c, s_lgf_31c }, { s_lgf_02c, s_lgf_12c, s_lgf_22c, s_lgf_32c } };
SPANK(s_lgbf_00, FL_LGBF, 0, 4) SPANK(s_lgbf_10, FL_LGBF, 1, 4) SPANK(s_lgbf_20, FL_LGBF, 2, 4) SPANK(s_lgbf_01, FL_LGBF, 0, 1) SPANK(s_lgbf_11, FL_LGBF, 1, 1) SPANK(s_lgbf_21, FL_LGBF, 2, 1)
static const SpanF g_lgbf_s[2][3] = { { s_lgbf_00, s_lgbf_10, s_lgbf_20 }, { s_lgbf_01, s_lgbf_11, s_lgbf_21 } };
static const ScanF g_lgbf_c[2][3] = { { s_lgbf_00c, s_lgbf_10c, s_lgbf_20c }, { s_lgbf_01c, s_lgbf_11c, s_lgbf_21c } };
SPANK(s_t_0, F_TEX | F_Z, 0, -1) SPANK(s_t_1, F_TEX | F_Z, 1, -1) SPANK(s_t_2, F_TEX | F_Z, 2, -1)
static const SpanF g_t_s[3] = { s_t_0, s_t_1, s_t_2 };
static const ScanF g_t_c[3] = { s_t_0c, s_t_1c, s_t_2c };
INL int sq_k1(int lw, int lh) { return (lw == lh && lw >= 6 && lw <= 9) ? (9 - lw) : -1; }
INL int sq_k2(int lw, int lh) { return lw == lh ? (lw == 10 ? 0 : lw == 8 ? 1 : lw == 9 ? 2 : -1) : -1; }
static void s_fogz(u16 *o, u16 *zb, int n, int z, int dz, u32 uv, u32 duv, u32 ab, u32 dab, u32 fa) { u16 c = PACK(d_fog); (void)uv; (void)duv; (void)ab; (void)dab; (void)fa; do { if (((u32)z >> 14) <= *zb) { *zb = (u16)((u32)z >> 14); *o = c; } o++; zb++; z += dz; } while (--n); }
/* ---- Fast mipmapped RGB565 (+ optional 8-bit alpha) spans for Zeebo ATC textures ---- */
enum { F16_Z = 1, F16_FOG = 2, F16_ATEST = 4, F16_BLEND = 8, F16_ADD = 16, F16_ALPHA = 32 };
INL void span16x(int fl, int k1, u16 *o, u16 *zb, int n, int z, int dz, u32 uv, u32 duv, u32 fa, const u16 *px16, const u8 *pa, int lw, int us, int vs, u32 fe, int zw, int aref, int df_a)
{
    if (!(fl & (F16_FOG | F16_ATEST | F16_BLEND | F16_ADD))) {
        if (!(fl & F16_Z)) {
            while (n >= 2) {
                o[0] = px16[IDX_K(k1, uv, lw, us, vs)]; uv = uadd16(uv, duv);
                o[1] = px16[IDX_K(k1, uv, lw, us, vs)]; uv = uadd16(uv, duv);
                o += 2; n -= 2;
            }
            if (n) *o = px16[IDX_K(k1, uv, lw, us, vs)];
            return;
        }
        if (zw) {
            do {
                u32 zv = (u32)z >> 14;
                if (zv <= *zb) { *o = px16[IDX_K(k1, uv, lw, us, vs)]; *zb = (u16)zv; }
                o++; zb++; z += dz; uv = uadd16(uv, duv);
            } while (--n);
            return;
        }
        do {
            if (((u32)z >> 14) <= *zb) *o = px16[IDX_K(k1, uv, lw, us, vs)];
            o++; zb++; z += dz; uv = uadd16(uv, duv);
        } while (--n);
        return;
    }
    if ((fl & F16_ATEST) && !(fl & (F16_FOG | F16_BLEND | F16_ADD))) {
        do {
            if (!(fl & F16_Z) || ((u32)z >> 14) <= *zb) {
                u32 idx = IDX_K(k1, uv, lw, us, vs);
                u32 s = (fl & F16_ALPHA) ? (u32)pa[idx] : 255u;
                if (df_a < 255) s = (s * (u32)(df_a + (df_a >> 7))) >> 8;
                if (s >= (u32)aref) {
                    *o = px16[idx];
                    if ((fl & F16_Z) && zw) *zb = (u16)((u32)z >> 14);
                }
            }
            o++; if (fl & F16_Z) { zb++; z += dz; } uv = uadd16(uv, duv);
        } while (--n);
        return;
    }
    do {
        if (!(fl & F16_Z) || ((u32)z >> 14) <= *zb) {
            u32 idx = IDX_K(k1, uv, lw, us, vs);
            u32 s = (fl & F16_ALPHA) ? (u32)pa[idx] : 255u;
            if (df_a < 255) s = (s * (u32)(df_a + (df_a >> 7))) >> 8;
            if ((fl & F16_ATEST) && s < (u32)aref) goto next16;
            if (fl & (F16_BLEND | F16_ADD)) {
                s = (s + 4) >> 3; if (!s) goto next16;
                if (!(fl & F16_FOG) && !(fl & F16_ADD) && s >= 32) {
                    *o = px16[idx];
                    if ((fl & F16_Z) && zw) *zb = (u16)((u32)z >> 14);
                    goto next16;
                }
            }
            u32 e = EXP((u32)px16[idx]);
            if (fl & F16_FOG) e = (e * fa + fe) >> 5 & EMASK;
            if (fl & (F16_BLEND | F16_ADD)) {
                if (fl & F16_ADD) { u32 t, d = EXP((u32)*o); d += (e * s >> 5) & EMASK; t = d & 0x08010020u; d = (d | (t - (t >> 5))) & EMASK; if (t & 0x08000000u) d |= 0x07E00000u; e = d; }
                else if (s < 32) { u32 d = EXP((u32)*o); e = (e * s + d * (32 - s)) >> 5 & EMASK; }
            }
            *o = PACK(e);
            if (fl & F16_Z) if (!(fl & (F16_BLEND | F16_ADD)) || zw) *zb = (u16)((u32)z >> 14);
        }
next16: o++; if (fl & F16_Z) { zb++; z += dz; } uv = uadd16(uv, duv);
    } while (--n);
}
INL void scan16(int fl, int k1, const Scan *s)
{
    int y = s->y, ym = s->ym, y1 = s->y1, xl = s->xl, sl = s->sl, right = s->right, np = 0, w = g_bw, half_i;
    u16 *ro = g_fb + y * w, *rz = (fl & F16_Z) ? g_z + y * w : 0;
    u32 fa = s->fa, fe = d_fe[fa];
    u32 z0 = (fl & F16_Z) ? s->z0 + (u32)(y * s->zy) : 0;
    u32 u0 = s->u0 + (u32)(y * s->uy), v0 = s->v0 + (u32)(y * s->vy);
    u32 duv = packuv((u32)s->ux, (u32)s->vx);
    const u16 *px16 = d_px16; const u8 *pa = d_pa;
    int lw = d_lw, us = d_us, vs = d_vs, zw = d_zw, aref = d_aref, df_a = d_fa;
    for (half_i = 0; half_i < 2; half_i++) {
        int ye = half_i ? y1 : ym, xr = half_i ? s->xr2 : s->xr1, sr = half_i ? s->sr2 : s->sr1;
        for (; y < ye; y++, xl += sl, xr += sr, ro += w) {
            int x0 = (right ? xl : xr) >> 16, x1 = (right ? xr : xl) >> 16, n, z = 0;
            if (x0 < cx0) x0 = cx0; if (x1 > cx1) x1 = cx1; n = x1 - x0;
            if (n > 0) {
                np += n;
                if (fl & F16_Z) { z = (int)(z0 + (u32)(x0 * s->zx)); if (z < 0) z = 0; }
                span16x(fl, k1, ro + x0, (fl & F16_Z) ? rz + x0 : 0, n, z, s->zx,
                    packuv(u0 + (u32)(x0 * s->ux), v0 + (u32)(x0 * s->vx)), duv,
                    fa, px16, pa, lw, us, vs, fe, zw, aref, df_a);
            }
            if (fl & F16_Z) { rz += w; z0 += s->zy; }
            u0 += s->uy; v0 += s->vy;
        }
    }
    gl_pix += np;
}
#define SP16K(name, fl, k1) static void name##c(const Scan *s) { scan16(fl, k1, s); } static void name(u16 *o, u16 *zb, int n, int z, int dz, u32 uv, u32 duv, u32 ab, u32 dab, u32 fa) { (void)ab; (void)dab; span16x(fl, k1, o, zb, n, z, dz, uv, duv, fa, d_px16, d_pa, d_lw, d_us, d_vs, d_fe[fa], d_zw, d_aref, d_fa); }
#define SP16(name, fl) SP16K(name, fl, -1)
SP16(s16_z, F16_Z) SP16(s16_zf, F16_Z | F16_FOG)
SP16(s16_az, F16_Z | F16_ATEST | F16_ALPHA) SP16(s16_azf, F16_Z | F16_ATEST | F16_ALPHA | F16_FOG)
SP16(s16_zb, F16_Z | F16_BLEND | F16_ALPHA) SP16(s16_zbf, F16_Z | F16_BLEND | F16_ALPHA | F16_FOG)
SP16(s16_zb0, F16_Z | F16_BLEND) SP16(s16_zb0f, F16_Z | F16_BLEND | F16_FOG)
SP16(s16_za, F16_Z | F16_ADD | F16_ALPHA) SP16(s16_za0, F16_Z | F16_ADD)
SP16(s16_2, 0) SP16(s16_2at, F16_ATEST | F16_ALPHA) SP16(s16_2b, F16_BLEND | F16_ALPHA) SP16(s16_2b0, F16_BLEND) SP16(s16_2a, F16_ADD | F16_ALPHA) SP16(s16_2a0, F16_ADD)
SP16K(s16_zf_0, F16_Z | F16_FOG, 0) SP16K(s16_zf_1, F16_Z | F16_FOG, 1) SP16K(s16_zf_2, F16_Z | F16_FOG, 2) SP16K(s16_zf_3, F16_Z | F16_FOG, 3)
static const SpanF g_s16zf_s[4] = { s16_zf_0, s16_zf_1, s16_zf_2, s16_zf_3 };
static const ScanF g_s16zf_c[4] = { s16_zf_0c, s16_zf_1c, s16_zf_2c, s16_zf_3c };
SP16K(s16_z_0, F16_Z, 0) SP16K(s16_z_1, F16_Z, 1) SP16K(s16_z_2, F16_Z, 2) SP16K(s16_z_3, F16_Z, 3)
static const SpanF g_s16z_s[4] = { s16_z_0, s16_z_1, s16_z_2, s16_z_3 };
static const ScanF g_s16z_c[4] = { s16_z_0c, s16_z_1c, s16_z_2c, s16_z_3c };
/* General px16 fallback for RGB tint or colorMask==0 */
static void s16_gen(u16 *o, u16 *zb, int n, int z, int dz, u32 u, u32 v, u32 du, u32 dv, u32 fa)
{
    const u16 *px16 = d_px16; const u8 *pa = d_pa; int lw = d_lw, um = d_um, vm = d_vm;
    do {
        if (!d_zt || ((u32)z >> 14) <= *zb) {
            u32 idx = ((v >> 16 & vm) << lw) + (u >> 16 & um);
            u32 c = px16[idx];
            u32 s = pa ? (u32)pa[idx] : 255u;
            if (d_fa < 255) s = (s * (u32)(d_fa + (d_fa >> 7))) >> 8;
            if (d_aref && s < (u32)d_aref) goto next16g;
            u32 r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
            if (!d_twhite) { r = (r * (u32)d_tr) >> 8; g = (g * (u32)d_tg) >> 8; b = (b * (u32)d_tb) >> 8; }
            u32 e = EXP(RGB(r, g, b));
            if (fa < 32) e = (e * fa + d_fe[fa]) >> 5 & EMASK;
            if (d_blend == 2) {
                u32 t, d = EXP((u32)*o); s = (s + 4) >> 3;
                d += (e * s >> 5) & EMASK; t = d & 0x08010020u; d = (d | (t - (t >> 5))) & EMASK; if (t & 0x08000000u) d |= 0x07E00000u; e = d;
            } else if (d_blend) {
                u32 d = EXP((u32)*o); s = (s + 4) >> 3; e = (e * s + d * (32 - s)) >> 5 & EMASK;
            }
            if (g_cmask) *o = PACK(e);
            if (d_zt && d_zw) *zb = (u16)((u32)z >> 14);
        }
next16g: o++; zb++; z += dz; u += du; v += dv;
    } while (--n);
}
/* RGBA/ATC textures: fast opaque path + full tint/fog/alpha-test/blend/add path */
static void s_rgba(u16 *o, u16 *zb, int n, int z, int dz, u32 u, u32 v, u32 du, u32 dv, u32 fa)
{
    const u32 *rg = d_rgba; int lw = d_lw, um = d_um, vm = d_vm;
    if (!d_blend && !d_aref && d_twhite && fa >= 32 && g_cmask) {
        if (!d_zt) {
            do { u32 c = rg[((v >> 16 & vm) << lw) + (u >> 16 & um)]; *o++ = (u16)RGB(c & 255, c >> 8 & 255, c >> 16 & 255); u += du; v += dv; } while (--n);
            return;
        }
        do {
            if (((u32)z >> 14) <= *zb) {
                u32 c = rg[((v >> 16 & vm) << lw) + (u >> 16 & um)];
                *o = (u16)RGB(c & 255, c >> 8 & 255, c >> 16 & 255);
                if (d_zw) *zb = (u16)((u32)z >> 14);
            }
            o++; zb++; z += dz; u += du; v += dv;
        } while (--n);
        return;
    }
    do {
        if (!d_zt || ((u32)z >> 14) <= *zb) {
            u32 c = rg[((v >> 16 & vm) << lw) + (u >> 16 & um)];
            u32 s = ((c >> 24) * (u32)(d_fa + (d_fa >> 7)) >> 8);
            u32 r = c & 255, g = (c >> 8) & 255, b = (c >> 16) & 255;
            if (!d_twhite) { r = (r * (u32)d_tr) >> 8; g = (g * (u32)d_tg) >> 8; b = (b * (u32)d_tb) >> 8; }
            if (d_aref && s < (u32)d_aref) goto next;
            u32 e = EXP(RGB(r, g, b));
            if (fa < 32) e = (e * fa + d_fe[fa]) >> 5 & EMASK;
            if (d_blend == 2) {
                u32 t, d = EXP((u32)*o); s = (s + 4) >> 3;
                d += (e * s >> 5) & EMASK;
                t = d & 0x08010020u;
                d = (d | (t - (t >> 5))) & EMASK;
                if (t & 0x08000000u) d |= 0x07E00000u;
                e = d;
            } else if (d_blend) {
                u32 d = EXP((u32)*o); s = (s + 4) >> 3; e = (e * s + d * (32 - s)) >> 5 & EMASK;
            }
            if (g_cmask) *o = PACK(e);
            if (d_zt && d_zw) *zb = (u16)((u32)z >> 14);
        }
next:   o++; zb++; z += dz; u += du; v += dv;
    } while (--n);
}
/* menus and text, smoothed: they are made for 480x320 and unreadable when pixels are simply dropped */
static void s_2bil(u16 *o, u16 *zb, int n, int z, int dz, u32 u, u32 v, u32 du, u32 dv, u32 fa)
{
    const u8 *px = d_px, *al = d_al; const u32 *pal = d_pal; int lw = d_lw, um = d_um, vm = d_vm; (void)zb; (void)z; (void)dz; (void)fa; u -= 0x8000; v -= 0x8000;
    if (!dv) {
        int y = v >> 16, y1 = ((y + 1) & vm) << lw; const u8 *r0 = px + ((y & vm) << lw), *r1 = px + y1; u32 fy = v >> 13 & 7, fy8 = 8 - fy;
        do {
            int x = (u >> 16) & um, x1 = (x + 1) & um; u32 i0 = r0[x], i1 = r0[x1], i2 = r1[x], i3 = r1[x1], s, e;
            if (i0 == i1 && i0 == i2 && i0 == i3) { s = (al[i0] + 4) >> 3; if (!s) goto next0; e = pal[i0]; }
            else {
                u32 a0 = al[i0], a1 = al[i1], a2 = al[i2], a3 = al[i3];
                if (!(a0 | a1 | a2 | a3)) goto next0;
                { u32 fx = u >> 13 & 7, w3 = fx * fy, w2 = (8 - fx) * fy, w1 = fx * fy8, w0 = 64 - w1 - w2 - w3;
                  s = ((a0 * w0 + a1 * w1 + a2 * w2 + a3 * w3) >> 6) + 4 >> 3; if (!s) goto next0;
                  w3 >>= 1; w2 >>= 1; w1 >>= 1; w0 = 32 - w1 - w2 - w3;
                  e = (pal[i0] * w0 + pal[i1] * w1 + pal[i2] * w2 + pal[i3] * w3) >> 5 & EMASK; }
            }
            if (s < 32) { u32 d = EXP((u32)*o); e = (e * s + d * (32 - s)) >> 5 & EMASK; }
            *o = PACK(e);
next0:      o++; u += du;
        } while (--n);
        return;
    }
    do {
        int x = u >> 16, y = v >> 16, x1 = (x + 1) & um, y1 = ((y + 1) & vm) << lw; u32 fx = u >> 13 & 7, fy = v >> 13 & 7, i0, i1, i2, i3, w0, w1, w2, w3, s, e; x &= um; y = (y & vm) << lw; i0 = px[y + x]; i1 = px[y + x1]; i2 = px[y1 + x]; i3 = px[y1 + x1];
        if (i0 == i1 && i0 == i2 && i0 == i3) { s = (al[i0] + 4) >> 3; if (!s) goto next1; e = pal[i0]; } else { w3 = fx * fy; w2 = (8 - fx) * fy; w1 = fx * (8 - fy); w0 = 64 - w1 - w2 - w3; s = ((al[i0] * w0 + al[i1] * w1 + al[i2] * w2 + al[i3] * w3) >> 6) + 4 >> 3; if (!s) goto next1; w3 >>= 1; w2 >>= 1; w1 >>= 1; w0 = 32 - w1 - w2 - w3; e = (pal[i0] * w0 + pal[i1] * w1 + pal[i2] * w2 + pal[i3] * w3) >> 5 & EMASK; }
        if (s < 32) { u32 d = EXP((u32)*o); e = (e * s + d * (32 - s)) >> 5 & EMASK; } *o = PACK(e);
next1:  o++; u += du; v += dv;
    } while (--n);
}
static SpanF d_s, d_sf; static ScanF d_c, d_cf; static int d_opaque, d_k2, d_mode;
#ifdef GL_SOFT
/* ---- Pure-integer 16.16 fixed-point geometry & triangle setup for non-VFP ARM11 (Nokia E63, E71, etc.) ---- */
static const u32 g_rcp_lut[256] = {
    0x3fe00ff8u,0x3fa08f29u,0x3f618c22u,0x3f23056du,0x3ee4f99du,0x3ea76748u,0x3e6a4d0bu,0x3e2da989u,
    0x3df17b67u,0x3db5c153u,0x3d7a79ffu,0x3d3fa421u,0x3d053e73u,0x3ccb47b8u,0x3c91beb3u,0x3c58a22eu,
    0x3c1ff0f8u,0x3be7a9e3u,0x3bafcbc6u,0x3b78557du,0x3b4145e7u,0x3b0a9be8u,0x3ad45668u,0x3a9e7452u,
    0x3a68f498u,0x3a33d62bu,0x39ff1804u,0x39cab91du,0x3996b877u,0x39631512u,0x392fcdf6u,0x38fce22cu,
    0x38ca50c0u,0x389818c3u,0x38663948u,0x3834b166u,0x38038038u,0x37d2a4dau,0x37a21e6du,0x3771ec13u,
    0x37420cf3u,0x37128037u,0x36e3450au,0x36b45a9bu,0x3685c01bu,0x365774c0u,0x362977c0u,0x35fbc854u,
    0x35ce65bau,0x35a14f30u,0x357483f8u,0x35480355u,0x351bcc8du,0x34efdeeau,0x34c439b7u,0x3498dc40u,
    0x346dc5d6u,0x3442f5cbu,0x34186b72u,0x33ee2623u,0x33c42535u,0x339a6803u,0x3370edeau,0x3347b649u,
    0x331ec080u,0x32f60bf2u,0x32cd9803u,0x32a5641bu,0x327d6fa1u,0x3255ba01u,0x322e42a5u,0x320708fdu,
    0x31e00c78u,0x31b94c87u,0x3192c89eu,0x316c8031u,0x314672b8u,0x31209faau,0x30fb0681u,0x30d5a6b9u,
    0x30b07fcfu,0x308b9142u,0x3066da90u,0x30425b3du,0x301e12ccu,0x2ffa00c0u,0x2fd624a0u,0x2fb27df3u,
    0x2f8f0c43u,0x2f6bcf19u,0x2f48c601u,0x2f25f088u,0x2f034e3cu,0x2ee0deacu,0x2ebea16au,0x2e9c9608u,
    0x2e7abc19u,0x2e591331u,0x2e379ae6u,0x2e1652d0u,0x2df53a86u,0x2dd451a2u,0x2db397beu,0x2d930c76u,
    0x2d72af67u,0x2d52802du,0x2d327e69u,0x2d12a9bau,0x2cf301c1u,0x2cd38621u,0x2cb4367cu,0x2c951276u,
    0x2c7619b4u,0x2c574bddu,0x2c38a898u,0x2c1a2f8cu,0x2bfbe063u,0x2bddbac6u,0x2bbfbe60u,0x2ba1eadeu,
    0x2b843feau,0x2b66bd34u,0x2b496269u,0x2b2c2f38u,0x2b0f2352u,0x2af23e68u,0x2ad5802bu,0x2ab8e84du,
    0x2a9c7683u,0x2a802a80u,0x2a6403f9u,0x2a4802a5u,0x2a2c2638u,0x2a106e6bu,0x29f4daf6u,0x29d96b91u,
    0x29be1ff6u,0x29a2f7deu,0x2987f306u,0x296d1127u,0x295251ffu,0x2937b54bu,0x291d3ac8u,0x2902e234u,
    0x28e8ab4eu,0x28ce95d7u,0x28b4a18du,0x289ace32u,0x28811b88u,0x28678950u,0x284e174du,0x2834c543u,
    0x281b92f5u,0x28028028u,0x27e98ca1u,0x27d0b825u,0x27b8027cu,0x279f6b6au,0x2786f2b9u,0x276e982fu,
    0x27565b95u,0x273e3cb4u,0x27263b56u,0x270e5744u,0x26f69049u,0x26dee630u,0x26c758c4u,0x26afe7d2u,
    0x26989326u,0x26815a8cu,0x266a3dd3u,0x26533cc8u,0x263c573au,0x26258cf7u,0x260eddcfu,0x25f84991u,
    0x25e1d00eu,0x25cb7117u,0x25b52c7cu,0x259f020fu,0x2588f1a2u,0x2572fb07u,0x255d1e11u,0x25475a93u,
    0x2531b062u,0x251c1f50u,0x2506a732u,0x24f147ddu,0x24dc0127u,0x24c6d2e4u,0x24b1bcebu,0x249cbf12u,
    0x2487d930u,0x24730b1bu,0x245e54acu,0x2449b5b9u,0x24352e1cu,0x2420bdacu,0x240c6442u,0x23f821b9u,
    0x23e3f5e8u,0x23cfe0aau,0x23bbe1d9u,0x23a7f951u,0x239426eau,0x23806a81u,0x236cc3f2u,0x23593317u,
    0x2345b7cdu,0x233251f1u,0x231f015fu,0x230bc5f5u,0x22f89f8eu,0x22e58e0au,0x22d29146u,0x22bfa921u,
    0x22acd578u,0x229a162bu,0x22876b18u,0x2274d41fu,0x22625120u,0x224fe1fau,0x223d868eu,0x222b3ebbu,
    0x22190a64u,0x2206e967u,0x21f4dba8u,0x21e2e107u,0x21d0f965u,0x21bf24a6u,0x21ad62aau,0x219bb355u,
    0x218a1689u,0x21788c29u,0x21671418u,0x2155ae3au,0x21445a72u,0x213318a4u,0x2121e8b4u,0x2110ca87u,
    0x20ffbe01u,0x20eec306u,0x20ddd97cu,0x20cd0148u,0x20bc3a4fu,0x20ab8477u,0x209adfa6u,0x208a4bc2u,
    0x2079c8b1u,0x20695659u,0x2058f4a1u,0x2048a370u,0x203862adu,0x2028323fu,0x2018120eu,0x20080201u,
};
INL u32 rcp_q30(u32 v, int *lz_out)
{
    int lz = __builtin_clz(v);
    u32 n = v << lz;
    u32 r = g_rcp_lut[(n >> 23) & 255];
    r = (u32)(((unsigned long long)r * (0x80000000ULL - (((unsigned long long)n * r) >> 31))) >> 30);
    *lz_out = lz;
    return r;
}
INL s32 mul_rcp_q16_sh(s32 a, u32 r, int lz, int ash, int neg)
{
    long long p = (long long)a * (long long)r;
    int sh = 45 - lz + ash;
    s32 res = (sh >= 0) ? (sh < 63 ? (s32)(p >> sh) : 0) : (s32)(p << (-sh));
    return neg ? -res : res;
}
INL s32 mul_rcp_q16(s32 a, u32 r, int lz, int neg) { return mul_rcp_q16_sh(a, r, lz, 0, neg); }
INL s32 div_q16(s32 num, s32 den)
{
    int neg = 0, lz;
    if (den == 0) return 0;
    u32 ad = (den < 0) ? (neg = 1, (u32)(-den)) : (u32)den;
    u32 r = rcp_q30(ad, &lz);
    return mul_rcp_q16(num, r, lz, neg);
}
static void flat_i(const P *a, const P *b, const P *c, long long ar64, int y, int y1, int small)
{
    int neg = ar64 < 0, lz, ash = 0, ym, right = ar64 > 0, ml = 0, k1 = -1;
    unsigned long long aa64 = neg ? (unsigned long long)(-ar64) : (unsigned long long)ar64;
    while (aa64 > 0x7fffffffULL) { aa64 >>= 1; ash++; }
    u32 aa = (u32)aa64;
    if (!aa) return;
    u32 ir = rcp_q30(aa, &lz);
    s32 e1x = mul_rcp_q16_sh(b->x - a->x, ir, lz, ash, neg), e1y = mul_rcp_q16_sh(b->y - a->y, ir, lz, ash, neg);
    s32 e2x = mul_rcp_q16_sh(c->x - a->x, ir, lz, ash, neg), e2y = mul_rcp_q16_sh(c->y - a->y, ir, lz, ash, neg);
    s32 ox = 0x8000 - a->x, oy = 0x8000 - a->y;
    int ux = 0, uy = 0, vx = 0, vy = 0, ax = 0, ay = 0, bx = 0, by = 0, zx = 0, zy = 0;
    u32 u0 = 0, v0 = 0, a0 = 0, b0 = 0, z0 = 0, fa = 32;
    SpanF f; ScanF cf; Scan q;
#define GRI(fld, gx, gy, g0) { s32 qa = a->fld, q1 = b->fld - qa, q2 = c->fld - qa; \
    gx = (s32)(((long long)q1 * e2y - (long long)q2 * e1y) >> 16); \
    gy = (s32)(((long long)q2 * e1x - (long long)q1 * e2x) >> 16); \
    g0 = (u32)(qa + (s32)(((long long)ox * gx + (long long)oy * gy) >> 16)); }
    if (d_t) {
        Tex *t = d_t;
        if (t->nl > 1 && d_zt) {
            if (small && gl_low >= 2) { ml = t->nl > 2 ? 2 : t->nl - 1; }
            else {
                long long at = (long long)(b->u - a->u) * (c->v - a->v) - (long long)(c->u - a->u) * (b->v - a->v);
                if (at < 0) at = -at;
                long long ap = ((long long)aa64 * 5) << (15 + ash);
                while (at > ap && ml < t->nl - 1) { ml++; ap <<= 2; }
            }
        }
        if (t->px[0]) d_px = t->px[ml];
        if (t->px16[0]) { d_px16 = t->px16[ml]; d_pa = t->pa[ml]; }
        d_lw = t->lw - ml; d_lh = t->lh - ml; d_um = (t->w >> ml) - 1; d_vm = (t->h >> ml) - 1;
        d_us = 32 - d_lw; d_vs = 32 - d_lh; k1 = sq_k1(d_lw, d_lh);
        GRI(u, ux, uy, u0) GRI(v, vx, vy, v0)
        if (d_rawuv) { if (ml) { ux >>= ml; uy >>= ml; u0 = (u32)((s32)u0 >> ml); vx >>= ml; vy >>= ml; v0 = (u32)((s32)v0 >> ml); } }
        else { ux <<= d_ush0; uy <<= d_ush0; u0 <<= d_ush0; vx <<= d_vsh0; vy <<= d_vsh0; v0 <<= d_vsh0; }
    }
    if (d_t2) { GRI(u2, ax, ay, a0) GRI(v2, bx, by, b0) ax <<= d_ush20; ay <<= d_ush20; a0 <<= d_ush20; bx <<= d_vsh20; by <<= d_vsh20; b0 <<= d_vsh20; }
    if (d_zt) {
        if (small && gl_low >= 2) {
            zx = zy = 0; z0 = (u32)a->zi;
        } else {
            s32 qa = a->zi, q1 = b->zi - qa, q2 = c->zi - qa;
            zx = (int)(((long long)q1 * e2y - (long long)q2 * e1y) >> 16);
            zy = (int)(((long long)q2 * e1x - (long long)q1 * e2x) >> 16);
            z0 = (u32)qa + (u32)(int)(((long long)ox * zx + (long long)oy * zy) >> 16);
            if (small && (zx > 0x8000000 || zx < -0x8000000 || zy > 0x8000000 || zy < -0x8000000)) { zx = zy = 0; z0 = (u32)qa; }
        }
    }
    f = d_s; cf = d_c;
    if (d_ff) {
        s32 wf = d_fo_i - (s32)(((long long)(b->w << 1) * d_fk_i) >> 16);
        int fi = wf >> 16;
        fa = fi <= 0 ? 0 : fi >= 32 ? 32 : (u32)fi;
        if (gl_low >= 2 && fa >= 28) fa = 32;
        if (fa < 32) { if (!fa && d_opaque) { f = s_fogz; cf = scan_any; } else { f = d_sf; cf = d_cf; } }
    }
    if (k1 >= 0) {
        if (cf == s_lgfc && d_k2 >= 0 && d_k2 < 3) cf = g_lgf_c[d_k2][k1];
        else if (cf == s_lgbfc && k1 < 3 && d_k2 >= 0 && d_k2 < 2) cf = g_lgbf_c[d_k2][k1];
        else if (cf == s_tc && k1 < 3) cf = g_t_c[k1];
        else if (cf == s16_zfc && k1 < 4) cf = g_s16zf_c[k1];
        else if (cf == s16_zc && k1 < 4) cf = g_s16z_c[k1];
    }
    { s32 sl = div_q16(c->x - a->x, c->y - a->y); q.sl = sl; q.xl = a->x + (s32)(((long long)((y << 16) + 0x8000 - a->y) * sl) >> 16) + 0x8000; }
    ym = (b->y + 0x8000) >> 16; if (ym < y) ym = y; if (ym > y1) ym = y1;
    q.y = y; q.ym = ym; q.y1 = y1; q.right = right; q.zx = zx; q.zy = zy; q.ux = ux; q.uy = uy; q.vx = vx; q.vy = vy; q.ax = ax; q.ay = ay; q.bx = bx; q.by = by; q.z0 = z0; q.u0 = u0; q.v0 = v0; q.a0 = a0; q.b0 = b0; q.fa = fa; q.f = f;
    if (y < ym) { s32 h = b->y - a->y, sr = h > 64 ? div_q16(b->x - a->x, h) : 0; q.sr1 = sr; q.xr1 = a->x + (s32)(((long long)((y << 16) + 0x8000 - a->y) * sr) >> 16) + 0x8000; }
    if (ym < y1) { s32 h = c->y - b->y, sr = h > 64 ? div_q16(c->x - b->x, h) : 0; q.sr2 = sr; q.xr2 = b->x + (s32)(((long long)((ym << 16) + 0x8000 - b->y) * sr) >> 16) + 0x8000; }
    cf(&q);
}
static void tri_a(const P *a, const P *b, const P *c, long long ar64)
{
    const P *t; int y, y1, small;
    if (gl_low >= 2 && ar64 > -0x8000LL && ar64 < 0x8000LL) return;
    if (b->y < a->y) { t = a; a = b; b = t; ar64 = -ar64; }
    if (c->y < a->y) { t = a; a = c; c = t; ar64 = -ar64; }
    if (c->y < b->y) { t = b; b = c; c = t; ar64 = -ar64; }
    y = (a->y + 0x8000) >> 16; y1 = (c->y + 0x8000) >> 16;
    if (y < cy0) y = cy0; if (y1 > cy1) y1 = cy1; if (y >= y1) return;
    { s32 lo = a->x < b->x ? a->x : b->x, hi = a->x > b->x ? a->x : b->x;
      if (c->x < lo) lo = c->x; if (c->x > hi) hi = c->x;
      if (hi <= (cx0 << 16) || lo >= (cx1 << 16) || ((lo + 0x8000) >> 16) == ((hi + 0x8000) >> 16)) return;
      small = (hi - lo) < (14 << 16) && (c->y - a->y) < (14 << 16); }
    gl_tris++;
    flat_i(a, b, c, ar64, y, y1, small);
}
static void tri(const P *a, const P *b, const P *c)
{
    long long ar64 = ((long long)(b->x - a->x) * (c->y - a->y) - (long long)(c->x - a->x) * (b->y - a->y)) >> 16;
    if (ar64 == 0) return;
    if (d_cullon && (ar64 > 0) == (d_cullon > 0)) return;
    tri_a(a, b, c, ar64);
}
static void project(const C *c, P *p)
{
    int lz; u32 w = c->w > 8 ? (u32)c->w : 8u;
    u32 r = rcp_q30(w, &lz);
    s32 nx = mul_rcp_q16(c->x, r, lz, 0), ny = mul_rcp_q16(c->y, r, lz, 0), nz = mul_rcp_q16(c->z, r, lz, 0);
    p->w = c->w;
    p->x = g_vpx_i + (s32)(((long long)nx * g_vpsx_i) >> 16);
    p->y = g_vpy_i - (s32)(((long long)ny * g_vpsy_i) >> 16);
    p->zi = (int)(((nz + 65536) >> 2) * 32000) + 262144;
    p->u = c->s; p->v = c->t; p->u2 = c->s2; p->v2 = c->t2;
}
static s32 plane(const C *c, int k)
{
    switch (k) { case 0: return c->z + c->w; case 1: return c->w - 16; case 2: return c->w * 3 + c->x; case 3: return c->w * 3 - c->x; case 4: return c->w * 3 + c->y; default: return c->w * 3 - c->y; }
}
static void clipped(const C *in)
{
    C b[2][12]; P p[12]; int n = 3, s = 0, k, i; b[0][0] = in[0]; b[0][1] = in[1]; b[0][2] = in[2];
    for (k = 0; k < 6; k++) {
        int m = 0;
        for (i = 0; i < n; i++) {
            const C *c = &b[s][i], *d = &b[s][i + 1 < n ? i + 1 : 0];
            s32 dc = plane(c, k), dd = plane(d, k);
            if (dc >= 0) b[!s][m++] = *c;
            if ((dc >= 0) != (dd >= 0)) {
                s32 t = div_q16(dc, dc - dd);
                C *o = &b[!s][m++];
                const s32 *cf = &c->x, *df = &d->x; s32 *of = &o->x; int j;
                for (j = 0; j < 8; j++) of[j] = cf[j] + (s32)(((long long)(df[j] - cf[j]) * t) >> 16);
            }
        }
        n = m; s = !s; if (n < 3) return;
    }
    for (i = 0; i < n; i++) project(&b[s][i], &p[i]);
    for (i = 1; i + 1 < n; i++) tri(&p[0], &p[i], &p[i + 1]);
}
static int g_tm_d[2];
INL void texco(int un, int i, s32 *s, s32 *t)
{
    const Arr *a = &g_ta[un]; const u8 *p = a->p + i * a->stride; const s32 *m = g_tmx[un]; s32 x, y;
    if (a->type == 0x140C) { x = ((const s32 *)p)[0]; y = ((const s32 *)p)[1]; }
    else if (a->type == 0x1402) { x = (s32)((const s16 *)p)[0] << 16; y = (s32)((const s16 *)p)[1] << 16; }
    else if (a->type == 0x1400) { x = (s32)((const s8 *)p)[0] << 16; y = (s32)((const s8 *)p)[1] << 16; }
    else { x = (s32)p[0] << 16; y = (s32)p[1] << 16; }
    if (g_tm_d[un]) { *s = (s32)(((long long)m[0] * x) >> 16) + m[2]; *t = (s32)(((long long)m[4] * y) >> 16) + m[5]; }
    else { *s = (s32)(((long long)m[0] * x + (long long)m[1] * y) >> 16) + m[2]; *t = (s32)(((long long)m[3] * x + (long long)m[4] * y) >> 16) + m[5]; }
}
static void vertex(int i, Vtx *v)
{
    s32 ix, iy, iz = 0, vx, vy, vz, vw, nw; const u8 *p = g_va.p + i * g_va.stride; const s32 *mx = g_mvpx; u16 oc;
    if (g_va.type == 0x140C) { const s32 *f = (const s32 *)p; ix = f[0]; iy = f[1]; if (g_va.n > 2) iz = f[2]; }
    else if (g_va.type == 0x1402) { const s16 *f = (const s16 *)p; ix = (s32)f[0] << 16; iy = (s32)f[1] << 16; if (g_va.n > 2) iz = (s32)f[2] << 16; }
    else { const s8 *f = (const s8 *)p; ix = (s32)f[0] << 16; iy = (s32)f[1] << 16; if (g_va.n > 2) iz = (s32)f[2] << 16; }
    long long vx64 = (((long long)mx[0] * ix + (long long)mx[4] * iy + (long long)mx[8] * iz) >> 16) + mx[12];
    long long vy64 = (((long long)mx[1] * ix + (long long)mx[5] * iy + (long long)mx[9] * iz) >> 16) + mx[13];
    long long vz64 = (((long long)mx[2] * ix + (long long)mx[6] * iy + (long long)mx[10] * iz) >> 16) + mx[14];
    long long vw64 = (((long long)mx[3] * ix + (long long)mx[7] * iy + (long long)mx[11] * iz) >> 16) + mx[15];
    long long am = (vx64 < 0 ? -vx64 : vx64) | (vy64 < 0 ? -vy64 : vy64) | (vz64 < 0 ? -vz64 : vz64) | (vw64 < 0 ? -vw64 : vw64);
    while (am > 0x0fffffffLL) { vx64 >>= 1; vy64 >>= 1; vz64 >>= 1; vw64 >>= 1; am >>= 1; }
    vx = (s32)vx64; vy = (s32)vy64; vz = (s32)vz64; vw = (s32)vw64;
    g_vc[i].x = vx; g_vc[i].y = vy; g_vc[i].z = vz; v->w = vw; v->stamp = g_stamp; nw = -vw;
    oc = (vx < nw ? 1 : 0) | (vx > vw ? 2 : 0) | (vy < nw ? 4 : 0) | (vy > vw ? 8 : 0) | (vz < nw ? 16 : 0) | (vz > vw ? 32 : 0);
    if (vw < 16 || (oc & 16)) oc |= 64;
    else if (oc & 15) { s32 lx = vw << 2; if (vx > lx || vx < -lx || vy > lx || vy < -lx) oc |= 64; }
    v->oc = oc;
    if (!(oc & 64)) {
        int lz; u32 r = rcp_q30((u32)vw, &lz);
        s32 nx = mul_rcp_q16(vx, r, lz, 0), ny = mul_rcp_q16(vy, r, lz, 0), nz = mul_rcp_q16(vz, r, lz, 0);
        v->sx = g_vpx_i + (s32)(((long long)nx * g_vpsx_i) >> 16);
        v->sy = g_vpy_i - (s32)(((long long)ny * g_vpsy_i) >> 16);
        v->zi = (int)(((nz + 65536) >> 2) * 32000) + 262144;
    }
    if (d_t) texco(0, i, &v->u, &v->v);
}
#else
/* triangles without visible perspective (small or facing us): texture runs straight, whole numbers along the lines, one fog value */
static void flat(const P *a, const P *b, const P *c, float area, int y, int y1, int small)
{
    float ia = 1 / area, e1x = (b->x - a->x) * ia, e1y = (b->y - a->y) * ia, e2x = (c->x - a->x) * ia, e2y = (c->y - a->y) * ia, ox = .5f - a->x, oy = .5f - a->y; int ux = 0, uy = 0, vx = 0, vy = 0, ax = 0, ay = 0, bx = 0, by = 0, zx = 0, zy = 0; u32 u0 = 0, v0 = 0, a0 = 0, b0 = 0, z0 = 0, fa = 32; int ym, right = area > 0, ml = 0, k1 = -1; SpanF f; ScanF cf; Scan q;
#define GR(fld, kk, gx, gy, g0) { float qa = a->fld, q1 = b->fld - qa, q2 = c->fld - qa, fx = (q1 * e2y - q2 * e1y) * kk, fy = (q2 * e1x - q1 * e2x) * kk; gx = (int)fx; gy = (int)fy; g0 = (u32)(int)(qa * kk + ox * fx + oy * fy); }
    if (d_t) {
        Tex *t = d_t;
        if (t->nl > 1 && d_zt) { float at = (b->u - a->u) * (c->v - a->v) - (c->u - a->u) * (b->v - a->v), ap = (area < 0 ? -area : area) * 2.5f; if (at < 0) at = -at; while (at > ap && ml < t->nl - 1) { ml++; ap *= 4; } }
        if (t->px[0]) d_px = t->px[ml];
        if (t->px16[0]) { d_px16 = t->px16[ml]; d_pa = t->pa[ml]; }
        d_lw = t->lw - ml; d_lh = t->lh - ml; d_um = (t->w >> ml) - 1; d_vm = (t->h >> ml) - 1;
        d_us = 32 - d_lw; d_vs = 32 - d_lh; k1 = sq_k1(d_lw, d_lh);
        if (d_rawuv) { float k = 65536.f / (float)(1 << ml); GR(u, k, ux, uy, u0) GR(v, k, vx, vy, v0) }
        else { GR(u, 65536.f, ux, uy, u0) GR(v, 65536.f, vx, vy, v0) ux <<= d_ush0; uy <<= d_ush0; u0 <<= d_ush0; vx <<= d_vsh0; vy <<= d_vsh0; v0 <<= d_vsh0; }
    }
    if (d_t2) { GR(u2, 65536.f, ax, ay, a0) GR(v2, 65536.f, bx, by, b0) ax <<= d_ush20; ay <<= d_ush20; a0 <<= d_ush20; bx <<= d_vsh20; by <<= d_vsh20; b0 <<= d_vsh20; }
    if (d_zt) { float qa = (float)a->zi, q1 = (float)b->zi - qa, q2 = (float)c->zi - qa, fx = q1 * e2y - q2 * e1y, fy = q2 * e1x - q1 * e2x; zx = (int)fx; zy = (int)fy; z0 = (u32)a->zi + (u32)(int)(ox * fx + oy * fy); if (small && (zx > 0x8000000 || zx < -0x8000000 || zy > 0x8000000 || zy < -0x8000000)) { zx = zy = 0; z0 = (u32)a->zi; } }
    f = d_s; cf = d_c;
    if (d_ff) { float w = d_fo - (2.f * b->w) * d_fk; fa = w <= 0 ? 0 : w >= 32 ? 32 : (u32)(int)w; if (fa < 32) { if (!fa && d_opaque) { f = s_fogz; cf = scan_any; } else { f = d_sf; cf = d_cf; } } }
    if (k1 >= 0) {
        if (cf == s_lgfc && d_k2 >= 0 && d_k2 < 3) cf = g_lgf_c[d_k2][k1];
        else if (cf == s_lgbfc && k1 < 3 && d_k2 >= 0 && d_k2 < 2) cf = g_lgbf_c[d_k2][k1];
        else if (cf == s_tc && k1 < 3) cf = g_t_c[k1];
        else if (cf == s16_zfc && k1 < 4) cf = g_s16zf_c[k1];
        else if (cf == s16_zc && k1 < 4) cf = g_s16z_c[k1];
    }
    { float s = (c->x - a->x) / (c->y - a->y); q.xl = (int)((a->x + ((float)y + .5f - a->y) * s + .5f) * 65536.f); q.sl = (int)(s * 65536.f); }
    ym = (int)(b->y + .5f); if (ym < y) ym = y; if (ym > y1) ym = y1;
    q.y = y; q.ym = ym; q.y1 = y1; q.right = right; q.zx = zx; q.zy = zy; q.ux = ux; q.uy = uy; q.vx = vx; q.vy = vy; q.ax = ax; q.ay = ay; q.bx = bx; q.by = by; q.z0 = z0; q.u0 = u0; q.v0 = v0; q.a0 = a0; q.b0 = b0; q.fa = fa; q.f = f;
    if (y < ym) { float h = b->y - a->y, s = h > 1e-3f ? (b->x - a->x) / h : 0; q.xr1 = (int)((a->x + ((float)y + .5f - a->y) * s + .5f) * 65536.f); q.sr1 = (int)(s * 65536.f); }
    if (ym < y1) { float h = c->y - b->y, s = h > 1e-3f ? (c->x - b->x) / h : 0; q.xr2 = (int)((b->x + ((float)ym + .5f - b->y) * s + .5f) * 65536.f); q.sr2 = (int)(s * 65536.f); }
    cf(&q);
}
static __attribute__((noinline)) void tri_persp(const P *a, const P *b, const P *c, float area, int y, int y1, int persp)
{
    float ia = 1 / area, e1x = (b->x - a->x) * ia, e1y = (b->y - a->y) * ia, e2x = (c->x - a->x) * ia, e2y = (c->y - a->y) * ia, wx, wy, w0, ux = 0, uy = 0, u0 = 0, vx = 0, vy = 0, v0 = 0, ax = 0, ay = 0, a0 = 0, bx = 0, by = 0, b0 = 0, zx, zy, z0;
    int ym, dz, right, ml = 0, xl, xr, sl, sr, k1 = -1; float k = 65536.f; SpanF fs = d_s, fsf = d_sf;
#define GRAD(f, gx, gy, g0) { float q1 = (float)(b->f) - (float)(a->f), q2 = (float)(c->f) - (float)(a->f); gx = q1 * e2y - q2 * e1y; gy = q2 * e1x - q1 * e2x; g0 = (float)(a->f) + (.5f - a->x) * gx + (.5f - a->y) * gy; }
#define GRADW(f, kk, gx, gy, g0) { float qa = a->f * a->iw, q1 = b->f * b->iw - qa, q2 = c->f * c->iw - qa; gx = (q1 * e2y - q2 * e1y) * kk; gy = (q2 * e1x - q1 * e2x) * kk; g0 = qa * kk + (.5f - a->x) * gx + (.5f - a->y) * gy; }
    GRAD(zi, zx, zy, z0) GRAD(iw, wx, wy, w0)
    if (d_t && (d_px || d_px16)) {                                      /* smaller versions of the texture for small triangles: the cache of the phone is tiny */
        if (d_t->nl > 1 && d_zt) { float at = (b->u - a->u) * (c->v - a->v) - (c->u - a->u) * (b->v - a->v), ap = area < 0 ? -area : area; if (at < 0) at = -at; ap *= 2.5f; while (at > ap && ml < d_t->nl - 1) { ml++; ap *= 4; } }
        if (d_t->px[0]) d_px = d_t->px[ml];
        if (d_t->px16[0]) { d_px16 = d_t->px16[ml]; d_pa = d_t->pa[ml]; }
        d_lw = d_t->lw - ml; d_lh = d_t->lh - ml; d_um = (d_t->w >> ml) - 1; d_vm = (d_t->h >> ml) - 1;
        d_us = 32 - d_lw; d_vs = 32 - d_lh; k1 = sq_k1(d_lw, d_lh);
        if (d_rawuv) k = 65536.f / (float)(1 << ml);
    }
    if (k1 >= 0) {
        if (fsf == s_lgf && d_k2 >= 0 && d_k2 < 3) fsf = g_lgf_s[d_k2][k1];
        else if (fsf == s_lgbf && k1 < 3 && d_k2 >= 0 && d_k2 < 2) fsf = g_lgbf_s[d_k2][k1];
        if (fs == s_t && k1 < 3) fs = g_t_s[k1];
        if (fsf == s16_zf && k1 < 4) fsf = g_s16zf_s[k1];
        if (fs == s16_z && k1 < 4) fs = g_s16z_s[k1];
    }
    if (d_t) { GRADW(u, k, ux, uy, u0) GRADW(v, k, vx, vy, v0) } if (d_t2) { GRADW(u2, 65536.f, ax, ay, a0) GRADW(v2, 65536.f, bx, by, b0) }
    dz = (int)zx; right = area > 0;                         /* the middle corner is on the right */
    { float s = (c->x - a->x) / (c->y - a->y); xl = (int)((a->x + ((float)y + .5f - a->y) * s + .5f) * 65536.f); sl = (int)(s * 65536.f); }
    ym = (int)(b->y + .5f); if (ym > y1) ym = y1;
    {
        float fy = (float)y, ry_z = z0 + fy * zy, ry_w = w0 + fy * wy, ry_u = u0 + fy * uy, ry_v = v0 + fy * vy, ry_a = a0 + fy * ay, ry_b = b0 + fy * by;
        u16 *ro = g_fb + y * g_bw, *rz = g_z + y * g_bw; int ush0 = d_ush0, vsh0 = d_vsh0, ush20 = d_ush20, vsh20 = d_vsh20, raw = d_rawuv, has2 = d_t2 != 0;
        static const u32 rcp16[33] = { 0, 65536, 32768, 21845, 16384, 13107, 10923, 9362, 8192, 7282, 6554, 5958, 5461, 5041, 4681, 4369, 4096, 3855, 3641, 3449, 3277, 3121, 2979, 2849, 2731, 2621, 2521, 2427, 2341, 2260, 2185, 2114, 2048 };
        while (y < y1) {
            float ss; int ye; const P *q0, *q1; if (y < ym) { q0 = a; q1 = b; ye = ym; } else { q0 = b; q1 = c; ye = y1; }
            ss = q1->y - q0->y; ss = ss > 1e-6f ? (q1->x - q0->x) / ss : 0; sr = (int)(ss * 65536.f); xr = (int)((q0->x + ((float)y + .5f - q0->y) * ss + .5f) * 65536.f);
            for (; y < ye; y++, xl += sl, xr += sr, ro += g_bw, rz += g_bw, ry_z += zy, ry_w += wy, ry_u += uy, ry_v += vy) {
                int x0 = (right ? xl : xr) >> 16, x1 = (right ? xr : xl) >> 16, n, z; float X, w; u16 *o, *zb; u32 cu = 0, cv = 0, ca = 0, cb = 0;
                if (x0 < cx0) x0 = cx0; if (x1 > cx1) x1 = cx1; n = x1 - x0;
                if (n > 0) {
                    X = (float)x0; gl_pix += n; z = (int)(ry_z + X * zx); if (z < 0) z = 0; o = ro + x0; zb = rz + x0; w = ry_w + X * wx;
                    { float iw = 1 / w, pu = ry_u + X * ux, pv = ry_v + X * vx, pa = has2 ? ry_a + X * ax : 0, pb = has2 ? ry_b + X * bx : 0;
                    if (d_t) { cu = (u32)(int)(pu * iw); cv = (u32)(int)(pv * iw); } if (has2) { ca = (u32)(int)(pa * iw); cb = (u32)(int)(pb * iw); }
                    for (;;) {
                        int l = n, du = 0, dv = 0, da = 0, db = 0; u32 fa = 32, nu = cu, nv = cv, na = ca, nb = cb; float ow = iw, fn;
                        if (persp && l > 32) l = 32; fn = (float)l; w += wx * fn; if (l > 1) {
                            if (persp) { u32 rc = rcp16[l]; iw = 1 / w;
                                if (d_t) { pu += ux * fn; pv += vx * fn; nu = (u32)(int)(pu * iw); nv = (u32)(int)(pv * iw); if (l == 32) { du = (int)(nu - cu) >> 5; dv = (int)(nv - cv) >> 5; } else { du = (int)(((long long)(int)(nu - cu) * rc) >> 16); dv = (int)(((long long)(int)(nv - cv) * rc) >> 16); } }
                                if (has2) { pa += ax * fn; pb += bx * fn; na = (u32)(int)(pa * iw); nb = (u32)(int)(pb * iw); if (l == 32) { da = (int)(na - ca) >> 5; db = (int)(nb - cb) >> 5; } else { da = (int)(((long long)(int)(na - ca) * rc) >> 16); db = (int)(((long long)(int)(nb - cb) * rc) >> 16); } }
                            } else { du = (int)((ux - pu * iw * wx) * iw); dv = (int)((vx - pv * iw * wx) * iw); if (has2) { da = (int)((ax - pa * iw * wx) * iw); db = (int)((bx - pb * iw * wx) * iw); } }
                        }
                        if (d_ff) { float f = d_fo - (ow + iw) * d_fk; fa = f <= 0 ? 0 : f >= 32 ? 32 : (u32)(int)f; }
                        if (fa == 32) {
                            if (raw) fs(o, zb, l, z, dz, cu, cv, (u32)du, (u32)dv, 32);
                            else fs(o, zb, l, z, dz, packuv(cu << ush0, cv << vsh0), packuv((u32)du << ush0, (u32)dv << vsh0), has2 ? packuv(ca << ush20, cb << vsh20) : 0, has2 ? packuv((u32)da << ush20, (u32)db << vsh20) : 0, 32);
                        } else if (!fa && d_opaque) s_fogz(o, zb, l, z, dz, 0, 0, 0, 0, 0);
                        else {
                            if (raw) fsf(o, zb, l, z, dz, cu, cv, (u32)du, (u32)dv, fa);
                            else fsf(o, zb, l, z, dz, packuv(cu << ush0, cv << vsh0), packuv((u32)du << ush0, (u32)dv << vsh0), has2 ? packuv(ca << ush20, cb << vsh20) : 0, has2 ? packuv((u32)da << ush20, (u32)db << vsh20) : 0, fa);
                        }
                        n -= l; if (n <= 0) break; o += l; zb += l; z += dz * l; cu = nu; cv = nv; ca = na; cb = nb;
                    } }
                }
                if (has2) { ry_a += ay; ry_b += by; }
            }
        }
    }
}
static void tri_a(const P *a, const P *b, const P *c, float area)
{
    const P *t; int y, y1, persp, small;
    if (b->y < a->y) { t = a; a = b; b = t; area = -area; } if (c->y < a->y) { t = a; a = c; c = t; area = -area; } if (c->y < b->y) { t = b; b = c; c = t; area = -area; }
    y = (int)(a->y + .5f); y1 = (int)(c->y + .5f); if (y < cy0) y = cy0; if (y1 > cy1) y1 = cy1; if (y >= y1) return;
    { float lo = a->x < b->x ? a->x : b->x, hi = a->x > b->x ? a->x : b->x; if (c->x < lo) lo = c->x; if (c->x > hi) hi = c->x; if (hi <= cx0 || lo >= cx1 || (int)(lo + .5f) == (int)(hi + .5f)) return; small = hi - lo < 14 && c->y - a->y < 14; if (lo < -2000 || hi > 2000) small = 2; }
    gl_tris++;
#ifdef GL_SOFT
    { float lo = a->iw < b->iw ? a->iw : b->iw, hi = a->iw > b->iw ? a->iw : b->iw; if (c->iw < lo) lo = c->iw; if (c->iw > hi) hi = c->iw; persp = hi > lo * 3.5f; }
#else
    { float lo = a->iw < b->iw ? a->iw : b->iw, hi = a->iw > b->iw ? a->iw : b->iw; if (c->iw < lo) lo = c->iw; if (c->iw > hi) hi = c->iw; persp = hi > lo * (small == 1 ? 1.7f : 1.22f); }
#endif
    if (!persp && small < 2) flat(a, b, c, area, y, y1, small);
    else tri_persp(a, b, c, area, y, y1, persp);
}
static void tri(const P *a, const P *b, const P *c)
{
    float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    if (area == 0 || area != area) return; if (d_cullon && (area > 0) == (d_cullon > 0)) return;
    tri_a(a, b, c, area);
}
static void project(const C *c, P *p) { float iw = 1 / c->w; p->iw = iw; p->w = c->w; p->x = g_vpx + c->x * iw * g_vpsx; p->y = g_vpy - c->y * iw * g_vpsy; p->zi = (int)((c->z * iw + 1) * (32000.f * 16384.f)) + 262144; p->u = c->s; p->v = c->t; p->u2 = c->s2; p->v2 = c->t2; }
static float plane(const C *c, int k) { switch (k) { case 0: return c->z + c->w; case 1: return c->w - 1e-4f; case 2: return c->w * 3 + c->x; case 3: return c->w * 3 - c->x; case 4: return c->w * 3 + c->y; default: return c->w * 3 - c->y; } }
static void clipped(const C *in)
{
    C b[2][12]; P p[12]; int n = 3, s = 0, k, i; b[0][0] = in[0]; b[0][1] = in[1]; b[0][2] = in[2];
    for (k = 0; k < 6; k++) { int m = 0; for (i = 0; i < n; i++) { const C *c = &b[s][i], *d = &b[s][i + 1 < n ? i + 1 : 0]; float dc = plane(c, k), dd = plane(d, k); if (dc >= 0) b[!s][m++] = *c; if ((dc >= 0) != (dd >= 0)) { float t = dc / (dc - dd); C *o = &b[!s][m++]; const float *cf = &c->x, *df = &d->x; float *of = &o->x; int j; for (j = 0; j < 8; j++) of[j] = cf[j] + (df[j] - cf[j]) * t; } } n = m; s = !s; if (n < 3) return; }
    for (i = 0; i < n; i++) project(&b[s][i], &p[i]); for (i = 1; i + 1 < n; i++) tri(&p[0], &p[i], &p[i + 1]);
}
static float g_tm[2][6]; static int g_tm_d[2];
#ifdef GL_SOFT
static s32 g_mvpx[16]; static int g_mvpx_ok;
#endif
INL void texco(int un, int i, float *s, float *t)
{
    const Arr *a = &g_ta[un]; const u8 *p = a->p + i * a->stride; const float *m = g_tm[un]; float x, y;
    if (a->type == 0x1402) { x = ((const s16 *)p)[0]; y = ((const s16 *)p)[1]; }
    else if (a->type == 0x140C) { x = ((const s32 *)p)[0] * (1.f / 65536.f); y = ((const s32 *)p)[1] * (1.f / 65536.f); }
    else if (a->type == 0x1400) { x = ((const s8 *)p)[0]; y = ((const s8 *)p)[1]; }
    else if (a->type == 0x1401) { x = p[0]; y = p[1]; }
    else { x = ((const float *)p)[0]; y = ((const float *)p)[1]; }
    if (g_tm_d[un]) { *s = m[0] * x + m[2]; *t = m[4] * y + m[5]; } else { *s = m[0] * x + m[1] * y + m[2]; *t = m[3] * x + m[4] * y + m[5]; }
}
static void vertex(int i, Vtx *v)
{
    float x, y, z = 0, vx, vy, vz, vw, nw; const u8 *p = g_va.p + i * g_va.stride; const float *m = g_mvp; u16 oc;
#ifdef GL_SOFT
    if (g_mvpx_ok && (g_va.type == 0x140C || g_va.type == 0x1402)) {
        s32 ix, iy, iz = 0;
        if (g_va.type == 0x140C) { const s32 *f = (const s32 *)p; ix = f[0]; iy = f[1]; if (g_va.n > 2) iz = f[2]; }
        else { const s16 *f = (const s16 *)p; ix = (s32)f[0] << 16; iy = (s32)f[1] << 16; if (g_va.n > 2) iz = (s32)f[2] << 16; }
        const s32 *mx = g_mvpx;
        s32 rx = (s32)(((long long)mx[0] * ix + (long long)mx[4] * iy + (long long)mx[8] * iz) >> 16) + mx[12];
        s32 ry = (s32)(((long long)mx[1] * ix + (long long)mx[5] * iy + (long long)mx[9] * iz) >> 16) + mx[13];
        s32 rz = (s32)(((long long)mx[2] * ix + (long long)mx[6] * iy + (long long)mx[10] * iz) >> 16) + mx[14];
        s32 rw = (s32)(((long long)mx[3] * ix + (long long)mx[7] * iy + (long long)mx[11] * iz) >> 16) + mx[15];
        vx = rx * (1.f / 65536.f); vy = ry * (1.f / 65536.f); vz = rz * (1.f / 65536.f); vw = rw * (1.f / 65536.f);
    } else
#endif
    {
        if (g_va.type == 0x1406) { const float *f = (const float *)p; x = f[0]; y = f[1]; if (g_va.n > 2) z = f[2]; }
        else if (g_va.type == 0x140C) { const s32 *f = (const s32 *)p; x = f[0] * (1.f / 65536.f); y = f[1] * (1.f / 65536.f); if (g_va.n > 2) z = f[2] * (1.f / 65536.f); }
        else if (g_va.type == 0x1400) { const s8 *f = (const s8 *)p; x = f[0]; y = f[1]; if (g_va.n > 2) z = f[2]; }
        else { const s16 *f = (const s16 *)p; x = f[0]; y = f[1]; if (g_va.n > 2) z = f[2]; }
        vx = m[0] * x + m[4] * y + m[8] * z + m[12]; vy = m[1] * x + m[5] * y + m[9] * z + m[13]; vz = m[2] * x + m[6] * y + m[10] * z + m[14]; vw = m[3] * x + m[7] * y + m[11] * z + m[15];
    }
    g_vc[i].x = vx; g_vc[i].y = vy; g_vc[i].z = vz; v->w = vw; v->stamp = g_stamp; nw = -vw;
    oc = (vx < nw ? 1 : 0) | (vx > vw ? 2 : 0) | (vy < nw ? 4 : 0) | (vy > vw ? 8 : 0) | (vz < nw ? 16 : 0) | (vz > vw ? 32 : 0);
    if (vw < 1e-4f || (oc & 16)) oc |= 64;
    else if (oc & 15) { float lx = vw * 4.f; if (vx > lx || vx < -lx || vy > lx || vy < -lx) oc |= 64; }
    v->oc = oc;
    if (!(oc & 64)) { float iw = 1 / vw; v->iw = iw; v->sx = g_vpx + vx * iw * g_vpsx; v->sy = g_vpy - vy * iw * g_vpsy; v->zi = (int)(vz * iw * (32000.f * 16384.f) + (32000.f * 16384.f + 262144.f)); }
    if (d_t) texco(0, i, &v->u, &v->v);
}
#endif
static void tint(Tex *t);
static void setup(void)
{
    Tex *t = g_texon[0] && g_ta[0].on ? &g_tex[g_bound[0]] : 0, *t2 = g_texon[1] && g_ta[1].on ? &g_tex[g_bound[1]] : 0; int i, r, g, b, a, white, zon = e_depth;
    if (t && !t->px[0] && !t->px16[0] && !t->rgba) t = 0; if (t2 && !t2->px[0]) t2 = 0; if (t2 && !t) t2 = 0; d_t = t; d_t2 = t2;
    if (t2 && !t2->tinted) { t2->tinted = 1; tint(t2); }
#ifdef GL_SOFT
    r = g_col_i[0]; g = g_col_i[1]; b = g_col_i[2]; a = g_col_i[3];
#else
    r = (int)(g_col[0] * 256.f); g = (int)(g_col[1] * 256.f); b = (int)(g_col[2] * 256.f); a = (int)(g_col[3] * 256.f); if (r > 256) r = 256; if (g > 256) g = 256; if (b > 256) b = 256; if (a > 256) a = 256; if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0; if (a < 0) a = 0;
#endif
    if (t && g_env[0] == 0x1E01) r = g = b = a = 256; white = r == 256 && g == 256 && b == 256; d_px = 0; d_px16 = 0; d_pa = 0; d_rgba = 0;
    d_tr = r; d_tg = g; d_tb = b; d_twhite = white;
#ifdef GL_SOFT
    d_fa = a > 255 ? 255 : a; d_flat = EXP(RGB((r > 255 ? 255 : r), (g > 255 ? 255 : g), (b > 255 ? 255 : b))); d_blend = e_blend ? (g_bd == 1 ? 2 : 1) : 0; d_zt = zon; d_zw = zon && g_dm; d_aref = e_alpha ? g_aref_i : 0; d_grey = 0;
    d_rawuv = (t && t->rgba) || (t && t->px16[0] && (!white || !g_cmask)) || (!zon && d_blend == 1 && gl_low < 2 && t && t->px[0] && t->alpha) || (t && (t->lw < 1 || t->lh < 1));
#else
    d_fa = a > 255 ? 255 : a; d_flat = EXP(RGB((r > 255 ? 255 : r), (g > 255 ? 255 : g), (b > 255 ? 255 : b))); d_blend = e_blend ? (g_bd == 1 ? 2 : 1) : 0; d_zt = zon; d_zw = zon && g_dm; d_aref = e_alpha ? (int)(g_aref * 255.f) : 0; d_grey = 0;
    d_rawuv = (t && t->rgba) || (t && t->px16[0] && (!white || !g_cmask)) || (!zon && d_blend == 1 && t && t->px[0] && t->alpha) || (t && (t->lw < 1 || t->lh < 1));
#endif
    d_ush0 = d_vsh0 = d_ush20 = d_vsh20 = 0;
    if (t) {
        d_lw = t->lw; d_um = t->w - 1; d_vm = t->h - 1; d_rgba = t->rgba; d_px16 = t->px16[0]; d_pa = t->pa[0];
        d_us = 32 - t->lw; d_vs = 32 - t->lh;
        if (!d_rawuv) { d_ush0 = 16 - t->lw; d_vsh0 = 16 - t->lh; }
        if (t->px[0]) {
            d_px = t->px[0]; if (t2 && t2->grey && (t2->tint[0] & t2->tint[1] & t2->tint[2]) != 256) { r = r * t2->tint[0] >> 8; g = g * t2->tint[1] >> 8; b = b * t2->tint[2] >> 8; white = 0; }
            if (white) d_pal = t->e; else { u32 key = (u32)(r >> 1) << 16 | (u32)(g >> 1) << 8 | (u32)(b >> 1) | 1u << 31; if (!t->pc) t->pc = (u32 *)rt_malloc(1024); if (t->pkey != key) { t->pkey = key; for (i = 0; i < 256; i++) { const u8 *p = t->pal[i]; u32 c = RGB((u32)(p[0] * r) >> 8, (u32)(p[1] * g) >> 8, (u32)(p[2] * b) >> 8); t->pc[i] = EXP(c); } } d_pal = t->pc; }
            d_al = t->al; if (a != 256 && (e_blend || e_alpha)) { for (i = 0; i < 256; i++) d_albuf[i] = (u8)((t->al[i] * a) >> 8); d_al = d_albuf; }
        }
#ifdef GL_SOFT
        g_tmx[0][0] = Mx[2][0] << t->lw; g_tmx[0][1] = Mx[2][4] << t->lw; g_tmx[0][2] = Mx[2][12] << t->lw;
        g_tmx[0][3] = Mx[2][1] << t->lh; g_tmx[0][4] = Mx[2][5] << t->lh; g_tmx[0][5] = Mx[2][13] << t->lh;
        g_tm_d[0] = (g_tmx[0][1] | g_tmx[0][3]) == 0;
#else
        g_tm[0][0] = M[2][0] * t->w; g_tm[0][1] = M[2][4] * t->w; g_tm[0][2] = M[2][12] * t->w; g_tm[0][3] = M[2][1] * t->h; g_tm[0][4] = M[2][5] * t->h; g_tm[0][5] = M[2][13] * t->h;
        g_tm_d[0] = g_tm[0][1] == 0.f && g_tm[0][3] == 0.f;
#endif
    }
    d_k2 = -1;
    if (t2) {
        d_px2 = t2->px[0]; d_lw2 = t2->lw; d_lh2 = t2->lh; d_us2 = 32 - t2->lw; d_vs2 = 32 - t2->lh; d_ush20 = 16 - t2->lw; d_vsh20 = 16 - t2->lh; d_k2 = sq_k2(d_lw2, d_lh2);
        d_lm = t2->lm; d_grey = t2->grey;
        if (t2->grey && !t2->lpx) {
            int n = t2->w * t2->h; u8 *lp = t2->px[0]; const u8 *g = t2->lmg;
            for (i = 0; i < n; i++) lp[i] = g[lp[i]];
            for (i = 0; i <= 32; i++) { u32 c = i >= 32 ? 255 : (u32)(i * 8); t2->pal[i][0] = t2->pal[i][1] = t2->pal[i][2] = (u8)c; t2->pal[i][3] = 255; t2->e[i] = EXP(RGB(c, c, c)); t2->lmg[i] = (u8)i; t2->lm[i] = (u32)i; }
            t2->pkey = 0; t2->lpx = lp;
        }
        d_lpx = t2->lpx;
#ifdef GL_SOFT
        g_tmx[1][0] = T1x[0] << t2->lw; g_tmx[1][1] = T1x[4] << t2->lw; g_tmx[1][2] = T1x[12] << t2->lw;
        g_tmx[1][3] = T1x[1] << t2->lh; g_tmx[1][4] = T1x[5] << t2->lh; g_tmx[1][5] = T1x[13] << t2->lh;
        g_tm_d[1] = (g_tmx[1][1] | g_tmx[1][3]) == 0;
#else
        g_tm[1][0] = T1[0] * t2->w; g_tm[1][1] = T1[4] * t2->w; g_tm[1][2] = T1[12] * t2->w; g_tm[1][3] = T1[1] * t2->h; g_tm[1][4] = T1[5] * t2->h; g_tm[1][5] = T1[13] * t2->h;
        g_tm_d[1] = g_tm[1][1] == 0.f && g_tm[1][3] == 0.f;
#endif
    }
    d_ff = e_fog;
    if (e_fog) {
#ifdef GL_SOFT
        s32 den = g_foge_x - g_fogs_x;
        s32 kx = den ? div_q16(32 << 16, den) : (32 << 16);
        d_fo_i = (s32)(((long long)g_foge_x * kx) >> 16) + 0x8000;
        d_fk_i = kx >> 1;
        d_fog = EXP(RGB(g_fogc_i[0], g_fogc_i[1], g_fogc_i[2]));
#else
        float k = 32.f / (g_foge - g_fogs); d_fo = g_foge * k + .5f; d_fk = k * .5f;
        d_fog = EXP(RGB((int)(g_fogc[0] * 255.f), (int)(g_fogc[1] * 255.f), (int)(g_fogc[2] * 255.f)));
#endif
        for (i = 0; i <= 32; i++) d_fe[i] = d_fog * (32 - i);
    }
    d_cullon = e_cull ? (g_cull == 0x405) == (g_ff == 0x901) ? 1 : -1 : 0;               /* 1: drop what turns clockwise; y points down here */
    d_opaque = !e_blend && !e_alpha && zon;
#define PICK(A, B) { d_s = A; d_c = A##c; d_sf = B; d_cf = B##c; }
    if (t && t->rgba) { d_s = d_sf = s_rgba; d_c = d_cf = scan_any; }
    else if (t && t->px16[0]) {
        if (!white || !g_cmask) { d_s = d_sf = s16_gen; d_c = d_cf = scan_any; }
        else if (!zon) {
            if (d_blend == 2) { if (t->pa[0]) PICK(s16_2a, s16_2a) else PICK(s16_2a0, s16_2a0) }
            else if (d_blend) { if (t->pa[0]) PICK(s16_2b, s16_2b) else PICK(s16_2b0, s16_2b0) }
            else if (e_alpha && t->pa[0]) PICK(s16_2at, s16_2at)
            else PICK(s16_2, s16_2)
        } else if (d_blend == 2) { if (t->pa[0]) PICK(s16_za, s16_za) else PICK(s16_za0, s16_za0) }
        else if (d_blend) { if (t->pa[0]) PICK(s16_zb, s16_zbf) else PICK(s16_zb0, s16_zb0f) }
        else if (e_alpha && t->pa[0]) PICK(s16_az, s16_azf)
        else PICK(s16_z, s16_zf)
    }
    else if (!t) { if (zon) { if (d_blend) PICK(s_fzb, s_fzb) else PICK(s_fz, s_fz) } else if (d_blend) PICK(s_2fb, s_2fb) else PICK(s_2f, s_2f) }
    else if (!zon) { if (d_blend == 2) PICK(s_2a, s_2a) else if (d_blend && t->alpha && gl_low < 2) { d_s = d_sf = s_2bil; d_c = d_cf = scan_any; } else if (d_blend) PICK(s_2b, s_2b) else PICK(s_2, s_2) }
    else if (d_blend == 2) PICK(s_a, s_a)
    else if (t2) { if (d_blend && d_grey) PICK(s_lgb, s_lgbf) else if (d_blend) PICK(s_lb, s_lbf) else if (d_grey) PICK(s_lg, s_lgf) else PICK(s_l, s_lf) }
    else if (d_blend) PICK(s_b, s_bf) else if (e_alpha) PICK(s_ta, s_taf) else PICK(s_t, s_tf)
    cx0 = 0; cy0 = 0; cx1 = g_w; cy1 = g_h;
    if (e_sc) { cx0 = g_sc[0]; cx1 = g_sc[0] + g_sc[2]; cy0 = g_h - g_sc[1] - g_sc[3]; cy1 = g_h - g_sc[1]; if (cx0 < 0) cx0 = 0; if (cy0 < 0) cy0 = 0; if (cx1 > g_w) cx1 = g_w; if (cy1 > g_h) cy1 = g_h; }
    if (g_half) { cy0 = (cy0 - g_yo + 1) >> 1; cy1 = (cy1 - g_yo + 1) >> 1; if (cy1 > g_h >> 1) cy1 = g_h >> 1; }
    if (g_half == 2) { cx0 = (cx0 - g_xo + 1) >> 1; cx1 = (cx1 - g_xo + 1) >> 1; if (cx1 > g_w >> 1) cx1 = g_w >> 1; }
}
#ifdef GL_SOFT
static void mulm_x(s32 *o, const s32 *a, const s32 *b)
{
    int c, r;
    for (c = 0; c < 4; c++) {
        s32 b0 = b[c * 4], b1 = b[c * 4 + 1], b2 = b[c * 4 + 2], b3 = b[c * 4 + 3];
        for (r = 0; r < 4; r++) {
            long long s = (long long)a[r] * b0 + (long long)a[4 + r] * b1 + (long long)a[8 + r] * b2 + (long long)a[12 + r] * b3;
            o[c * 4 + r] = (s32)(s >> 16);
        }
    }
}
#else
static void mulm(float *o, const float *a, const float *b) { int c, r; for (c = 0; c < 4; c++) for (r = 0; r < 4; r++) o[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3]; }
#endif
INL void emit(int a, int b, int c, const Vtx *va, const Vtx *vb, const Vtx *vc)
{
    if (va->oc & vb->oc & vc->oc & 63) return;
    if ((va->oc | vb->oc | vc->oc) & 64) {
        C q[3]; int j;
        for (j = 0; j < 3; j++) { const Vtx *v = j ? j == 1 ? vb : vc : va; int x = j ? j == 1 ? b : c : a; q[j].x = g_vc[x].x; q[j].y = g_vc[x].y; q[j].z = g_vc[x].z; q[j].w = v->w; q[j].s = v->u; q[j].t = v->v; q[j].s2 = q[j].t2 = 0; if (d_t2) texco(1, x, &q[j].s2, &q[j].t2); }
        clipped(q);
    } else {
        P p[3];
#ifdef GL_SOFT
        long long ar64 = ((long long)(vb->sx - va->sx) * (vc->sy - va->sy) - (long long)(vc->sx - va->sx) * (vb->sy - va->sy)) >> 16;
        if (d_cullon > 0) { if (!(ar64 < 0)) return; } else if (d_cullon < 0) { if (!(ar64 > 0)) return; } else if (ar64 == 0) return;
#define PP(Q, V_, I) Q.x = V_->sx; Q.y = V_->sy; Q.w = V_->w; Q.zi = V_->zi; Q.u = V_->u; Q.v = V_->v; if (d_t2) texco(1, I, &Q.u2, &Q.v2);
        PP(p[0], va, a) PP(p[1], vb, b) PP(p[2], vc, c) tri_a(&p[0], &p[1], &p[2], ar64);
#else
        float ar = (vb->sx - va->sx) * (vc->sy - va->sy) - (vc->sx - va->sx) * (vb->sy - va->sy);
        if (d_cullon > 0) { if (!(ar < 0.f)) return; } else if (d_cullon < 0) { if (!(ar > 0.f)) return; } else if (ar == 0.f || ar != ar) return;
#define PP(Q, V_, I) Q.x = V_->sx; Q.y = V_->sy; Q.iw = V_->iw; Q.w = V_->w; Q.zi = V_->zi; Q.u = V_->u; Q.v = V_->v; if (d_t2) texco(1, I, &Q.u2, &Q.v2);
        PP(p[0], va, a) PP(p[1], vb, b) PP(p[2], vc, c) tri_a(&p[0], &p[1], &p[2], ar);
#endif
    }
}
static void draw(int mode, int n, int first, const void *idx, int it)
{
    const u16 *i16 = (const u16 *)idx; const u8 *i8 = (const u8 *)idx; int i, hi = 0, k; u32 t0 = p_us(); if (gl_skip) return; gl_draws++; if (!g_va.on || n < 3) return;
    if (!g_mvpok) {
#ifdef GL_SOFT
        mulm_x(g_mvpx, Mx[1], Mx[0]);
#else
        mulm(g_mvp, M[1], M[0]);
#endif
        g_mvpok = 1;
    }
    {
#ifdef GL_SOFT
        int p = (g_mvpx[3] | g_mvpx[7] | g_mvpx[11]) != 0;
#else
        int p = g_mvp[3] != 0 || g_mvp[7] != 0 || g_mvp[11] != 0;
#endif
        if (!p) g_flat = 1;
        half((gl_low && p && (g_half || !g_flat)) ? gl_low : 0);
        if (!g_half && e_depth && !g_zfull) { fill(g_z, 0xffff, g_w * g_h); g_zfull = 1; }
    }
    setup(); newstamp();
    if (!idx) hi = first + n - 1; else if (it == 0x1403) { for (i = 0; i < n; i++) if (i16[i] > hi) hi = i16[i]; } else for (i = 0; i < n; i++) if (i8[i] > hi) hi = i8[i];
    if (hi >= g_vn) { int m = (hi + 1 + 1023) & ~1023; rt_free(g_vraw); rt_free(g_vc); g_vraw = rt_malloc(m * sizeof(Vtx) + 32); g_v = (Vtx *)(((unsigned long)g_vraw + 31ul) & ~31ul); g_vc = (Vc *)rt_malloc(m * sizeof(Vc)); g_vn = m; memset(g_v, 0, m * sizeof(Vtx)); g_stamp = 1; }
    if (idx && it == 0x1403 && mode == 5) {
        int a = i16[0], b = i16[1]; Vtx *va = g_v + a, *vb = g_v + b;
        if (va->stamp != g_stamp) vertex(a, va); if (vb->stamp != g_stamp) vertex(b, vb);
        for (i = 2, k = 0; i < n; i++, k ^= 1) {
            int c = i16[i]; Vtx *vc = g_v + c;
            if (a != b && b != c && a != c) {
                if (vc->stamp != g_stamp) vertex(c, vc);
                if (k) emit(b, a, c, vb, va, vc); else emit(a, b, c, va, vb, vc);
            } else if (vc->stamp != g_stamp) vertex(c, vc);
            a = b; va = vb; b = c; vb = vc;
        }
    } else if (idx && it == 0x1403 && mode == 4) {
        for (i = 0; i + 2 < n; i += 3) {
            int a = i16[i], b = i16[i + 1], c = i16[i + 2]; Vtx *va = g_v + a, *vb = g_v + b, *vc = g_v + c;
            if (va->stamp != g_stamp) vertex(a, va); if (vb->stamp != g_stamp) vertex(b, vb); if (vc->stamp != g_stamp) vertex(c, vc);
            emit(a, b, c, va, vb, vc);
        }
    } else {
#define IX(k) (!idx ? first + (k) : it == 0x1403 ? i16[k] : i8[k])
        for (i = 0, k = 0; i + 2 < n; i += mode == 4 ? 3 : 1, k ^= 1) {
            int a, b, c; Vtx *va, *vb, *vc; if (mode == 4) { a = IX(i); b = IX(i + 1); c = IX(i + 2); } else if (mode == 5) { a = IX(i + k); b = IX(i + 1 - k); c = IX(i + 2); } else { a = IX(0); b = IX(i + 1); c = IX(i + 2); }
            va = g_v + a; vb = g_v + b; vc = g_v + c; if (va->stamp != g_stamp) vertex(a, va); if (vb->stamp != g_stamp) vertex(b, vb); if (vc->stamp != g_stamp) vertex(c, vc);
            emit(a, b, c, va, vb, vc);
        }
    }
    rt_glus += p_us() - t0;
}
/* ---- textures ---- */
static int lg(int v) { int l = 0; while ((1 << l) < v) l++; return l; }
static void texfree(Tex *t) { int i; for (i = 0; i < 8; i++) { rt_free(t->px[i]); rt_free(t->px16[i]); rt_free(t->pa[i]); } rt_free(t->rgba); rt_free(t->pal); rt_free(t->e); rt_free(t->lm); rt_free(t->lmg); rt_free(t->pc); rt_free(t->al); memset(t, 0, sizeof(*t)); }
static void palette(Tex *t, const u8 *p, int n, int bytes)
{
    int i; t->pal = (u8 (*)[4])rt_malloc(1024); t->e = (u32 *)rt_malloc(1024); t->lm = (u32 *)rt_malloc(1024); t->lmg = (u8 *)rt_malloc(256); t->al = (u8 *)rt_malloc(256); memset(t->pal, 0, 1024); t->tint[0] = t->tint[1] = t->tint[2] = 256; t->grey = 1; t->alpha = 0;
    for (i = 0; i < n; i++, p += bytes) {
        u8 *q = t->pal[i]; int lo, hi; if (bytes >= 3) { q[0] = p[0]; q[1] = p[1]; q[2] = p[2]; q[3] = bytes == 4 ? p[3] : 255; } else { u32 c = *(const u16 *)p; q[0] = (u8)(c >> 11 << 3); q[1] = (u8)((c >> 5 & 63) << 2); q[2] = (u8)((c & 31) << 3); q[3] = 255; }
        lo = q[0] < q[1] ? q[0] : q[1]; if (q[2] < lo) lo = q[2]; hi = q[0] > q[1] ? q[0] : q[1]; if (q[2] > hi) hi = q[2]; if (hi - lo > 14) t->grey = 0; if (q[3] < 255) t->alpha = 1;
    }
    for (i = 0; i < 256; i++) { const u8 *q = t->pal[i]; u32 r = (q[0] + 4) >> 3, g = (q[1] + 4) >> 3, b = (q[2] + 4) >> 3; u32 gr = (r + g * 2 + b + 2) >> 2; t->al[i] = q[3]; t->e[i] = EXP(RGB(q[0], q[1], q[2])); t->lmg[i] = (u8)gr; t->lm[i] = t->grey ? gr : g << 16 | r << 8 | b; }
}
/* Light maps are one hue in different brightness. That hue goes into the colours of the base texture, which leaves one multiplication per pixel. */
static void tint(Tex *t)
{
#ifdef GL_SOFT
    (void)t;
#else
    u32 *h, i, n = (u32)(t->w * t->h), err = 0; float s[3] = { 0, 0, 0 }, m, im; t->tint[0] = t->tint[1] = t->tint[2] = 256; if (t->grey || !t->px[0]) return;
    h = (u32 *)rt_malloc(1024); memset(h, 0, 1024); for (i = 0; i < n; i++) h[t->px[0][i]]++; for (i = 0; i < 256; i++) { s[0] += (float)(h[i] * t->pal[i][0]); s[1] += (float)(h[i] * t->pal[i][1]); s[2] += (float)(h[i] * t->pal[i][2]); }
    m = s[0] > s[1] ? s[0] : s[1]; if (s[2] > m) m = s[2]; if (m < 1) { rt_free(h); return; } for (i = 0; i < 3; i++) t->tint[i] = (int)(s[i] * 256.f / m);
    im = 256.f / (float)(t->tint[0] + 2 * t->tint[1] + t->tint[2]);
    for (i = 0; i < 256; i++) if (h[i]) { const u8 *q = t->pal[i]; int k, l = (int)((float)(q[0] + 2 * q[1] + q[2]) * im); if (l > 255) l = 255; for (k = 0; k < 3; k++) { int e = q[k] - (l * t->tint[k] >> 8); err += h[i] * (u32)(e < 0 ? -e : e); } }
    if (err < n * 3 * 14) { t->grey = 1; for (i = 0; i < 256; i++) { const u8 *q = t->pal[i]; int l = (int)((float)(q[0] + 2 * q[1] + q[2]) * im); if (l > 255) l = 255; u32 v = (u32)(l + 4) >> 3; t->lm[i] = v; t->lmg[i] = (u8)v; } } else t->tint[0] = t->tint[1] = t->tint[2] = 256;
    rt_free(h);
#endif
}
static void decode_atc_color(const u8 *blk, u8 rgb[16][3])
{
    u16 c0 = (u16)(blk[0] | (blk[1] << 8)), c1 = (u16)(blk[2] | (blk[3] << 8));
    u32 idx = (u32)blk[4] | ((u32)blk[5] << 8) | ((u32)blk[6] << 16) | ((u32)blk[7] << 24);
    int col[4][3], i;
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
    for (i = 0; i < 16; i++) {
        int s = (int)((idx >> (i * 2)) & 3);
        rgb[i][0] = (u8)col[s][0]; rgb[i][1] = (u8)col[s][1]; rgb[i][2] = (u8)col[s][2];
    }
}
INL u16 avg565(u16 a, u16 b) { return (u16)(((a & 0xF7DEu) >> 1) + ((b & 0xF7DEu) >> 1) + (a & b & 0x0821u)); }
static void decode_atc(Tex *t, int w, int h, u32 fmt, const u8 *src)
{
    int bx = (w + 3) >> 2, by = (h + 3) >> 2, has_a = fmt != 0x8C92, interp_a = fmt == 0x87EE, bsz = has_a ? 16 : 8, ty, tx, py, px, i, any_trans = 0;
    int pot = (w >= 4 && h >= 4 && (w & (w - 1)) == 0 && (h & (h - 1)) == 0);
    texfree(t);
    t->w = w; t->h = h; t->lw = lg(w); t->lh = lg(h); t->nl = 1; t->alpha = has_a;
    if (pot) {
        t->px16[0] = (u16 *)rt_malloc((u32)(w * h) * 2);
        if (!t->px16[0]) return;
        if (has_a) { t->pa[0] = (u8 *)rt_malloc((u32)(w * h)); if (!t->pa[0]) { texfree(t); return; } }
    } else {
        t->rgba = (u32 *)rt_malloc((u32)(w * h) * 4);
        if (!t->rgba) return;
    }
    for (ty = 0; ty < by; ty++) {
        for (tx = 0; tx < bx; tx++) {
            const u8 *b = src + (ty * bx + tx) * bsz;
            u8 rgb[16][3], a[16];
            if (!has_a) { decode_atc_color(b, rgb); memset(a, 255, 16); }
            else if (!interp_a) {
                for (i = 0; i < 8; i++) { a[i * 2] = (u8)((b[i] & 15) * 17); a[i * 2 + 1] = (u8)((b[i] >> 4) * 17); if (b[i] != 0xff) any_trans = 1; }
                decode_atc_color(b + 8, rgb);
            } else {
                u8 a0 = b[0], a1 = b[1], at[8]; int k;
                at[0] = a0; at[1] = a1;
                if (a0 > a1) { for (k = 1; k <= 6; k++) at[k + 1] = (u8)(((7 - k) * a0 + k * a1) / 7); }
                else { for (k = 1; k <= 4; k++) at[k + 1] = (u8)(((5 - k) * a0 + k * a1) / 5); at[6] = 0; at[7] = 255; }
                u32 lo = (u32)b[2] | ((u32)b[3] << 8) | ((u32)b[4] << 16) | ((u32)b[5] << 24);
                u32 hi = (u32)b[6] | ((u32)b[7] << 8);
                for (i = 0; i < 16; i++) {
                    int bit = i * 3, v;
                    if (bit + 3 <= 32) v = (int)((lo >> bit) & 7);
                    else if (bit >= 32) v = (int)((hi >> (bit - 32)) & 7);
                    else v = (int)(((lo >> bit) | (hi << (32 - bit))) & 7);
                    a[i] = at[v];
                    if (a[i] < 255) any_trans = 1;
                }
                decode_atc_color(b + 8, rgb);
            }
            for (py = 0; py < 4; py++) {
                int y = ty * 4 + py; if (y >= h) continue;
                for (px = 0; px < 4; px++) {
                    int x = tx * 4 + px; if (x >= w) continue;
                    int idx = py * 4 + px;
                    if (pot) {
                        t->px16[0][y * w + x] = (u16)RGB(rgb[idx][0], rgb[idx][1], rgb[idx][2]);
                        if (has_a) t->pa[0][y * w + x] = a[idx];
                    } else {
                        t->rgba[y * w + x] = (u32)rgb[idx][0] | ((u32)rgb[idx][1] << 8) | ((u32)rgb[idx][2] << 16) | ((u32)a[idx] << 24);
                    }
                }
            }
        }
    }
    if (pot && has_a && !any_trans) {
        rt_free(t->pa[0]); t->pa[0] = 0; has_a = 0; t->alpha = 0;
    }
    if (pot) {
        for (t->nl = 1; t->nl < 6 && (w >> t->nl) >= 8 && (h >> t->nl) >= 8; t->nl++) {
            int mw = w >> t->nl, mh = h >> t->nl, sw = mw * 2, x, y;
            const u16 *sc = t->px16[t->nl - 1];
            u16 *dc = t->px16[t->nl] = (u16 *)rt_malloc((u32)(mw * mh) * 2);
            const u8 *sa = has_a ? t->pa[t->nl - 1] : 0;
            u8 *da = has_a ? (t->pa[t->nl] = (u8 *)rt_malloc((u32)(mw * mh))) : 0;
            if (!dc || (has_a && !da)) break;
            for (y = 0; y < mh; y++) {
                const u16 *r0 = sc + (y * 2) * sw, *r1 = r0 + sw;
                for (x = 0; x < mw; x++) dc[y * mw + x] = avg565(avg565(r0[x * 2], r0[x * 2 + 1]), avg565(r1[x * 2], r1[x * 2 + 1]));
                if (has_a) {
                    const u8 *a0 = sa + (y * 2) * sw, *a1 = a0 + sw;
                    for (x = 0; x < mw; x++) da[y * mw + x] = (u8)((a0[x * 2] + a0[x * 2 + 1] + a1[x * 2] + a1[x * 2 + 1] + 2) >> 2);
                }
            }
        }
    }
}
static void g_glCompressedTexImage2D(u32 tg, int lev, u32 f, int w, int h, int bd, int sz, const u8 *p)
{
    Tex *t = &g_tex[g_bound[au]]; int k = (int)f - 0x8B90, e, n, nb, i; static const u8 by[5] = { 3, 4, 2, 2, 2 }; const u8 *q; (void)tg; (void)bd; (void)sz;
    if (!p) return;
    if (f == 0x8C92 || f == 0x8C93 || f == 0x87EE) { if (lev == 0) decode_atc(t, w, h, f, p); return; }
    if (lev > 0 || k < 0 || k > 9) return; texfree(t);
    e = k % 5; n = k >= 5 ? 256 : 16; nb = by[e]; q = p + n * nb; t->w = w; t->h = h; t->lw = lg(w); t->lh = lg(h); t->px[0] = (u8 *)rt_malloc((u32)(w * h));
    if (n == 256) memcpy(t->px[0], q, (u32)(w * h)); else for (i = 0; i < w * h; i++) t->px[0][i] = (u8)(q[i >> 1] >> (i & 1 ? 0 : 4) & 15); palette(t, p, n, nb);
    for (t->nl = 1; t->nl < 6 && (w >> t->nl) >= 8 && (h >> t->nl) >= 8; t->nl++) { int mw = w >> t->nl, mh = h >> t->nl, x, y; const u8 *s = t->px[t->nl - 1]; u8 *d = t->px[t->nl] = (u8 *)rt_malloc((u32)(mw * mh)); for (y = 0; y < mh; y++) { const u8 *r = s + y * 2 * mw * 2; for (x = 0; x < mw; x++) *d++ = r[x * 2 + (y & 1)]; } }
}
static void g_glTexImage2D(u32 tg, int lev, int in, int w, int h, int bd, u32 f, u32 ty, const u8 *p)
{
    Tex *t = &g_tex[g_bound[au]]; int i, n = w * h, nb = f == 0x1908 ? 4 : f == 0x1907 ? 3 : f == 0x190A ? 2 : 1; u8 *o; (void)tg; (void)in; (void)bd; if (lev) return; texfree(t); t->w = w; t->h = h; t->lw = lg(w); t->lh = lg(h); t->nl = 1; t->rgba = (u32 *)rt_malloc(n * 4); o = (u8 *)t->rgba; memset(o, 0, n * 4);
    if (ty != 0x1401) { char m[64]; rt_fmt(m, "gl: texture format %x %x", f, ty); p_log(m); return; } if (p) for (i = 0; i < n; i++, o += 4, p += nb) { if (nb >= 3) { o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; o[3] = nb == 4 ? p[3] : 255; } else { o[0] = o[1] = o[2] = f == 0x1906 ? 255 : p[0]; o[3] = f == 0x1906 ? p[0] : nb == 2 ? p[1] : 255; } }
}
static void g_glTexSubImage2D(u32 tg, int lev, int x, int y, int w, int h, u32 f, u32 ty, const u8 *p) { static int w_; (void)tg; (void)lev; (void)x; (void)y; (void)w; (void)h; (void)f; (void)ty; (void)p; if (!w_++) p_log("gl: glTexSubImage2D used"); }
static void g_glGenTextures(int n, u32 *o) { while (n--) { int i, k; for (k = 0; k < NTEX; k++) { i = g_ntex++; if (g_ntex == NTEX) g_ntex = 1; if (!g_tex[i].nl && !g_tex[i].lh) break; } g_tex[i].lh = -1; *o++ = i; } }
static void g_glDeleteTextures(int n, const u32 *p) { while (n--) { if (*p && *p < NTEX) texfree(&g_tex[*p]); p++; } }
static void g_glBindTexture(u32 t, u32 n) { (void)t; g_bound[au] = n < NTEX ? (int)n : 0; }
/* ---- plain state ---- */
static void g_glMatrixMode(u32 m) { g_mm = (int)m - 0x1700; }
#ifndef GL_SOFT
static void g_glLoadMatrixf(const float *m) { memcpy(g_mm == 2 && au ? T1 : M[g_mm], m, 64); if (g_mm < 2) g_mvpok = 0; }
static void g_glMultMatrixf(const float *m) { float t[16], *d = g_mm == 2 && au ? T1 : M[g_mm]; mulm(t, d, m); memcpy(d, t, 64); if (g_mm < 2) g_mvpok = 0; }
#endif
static void cap(u32 c, int v) { switch (c) { case 0xDE1: g_texon[au] = v; break; case 0xBC0: e_alpha = v; break; case 0xBE2: e_blend = v; break; case 0xB71: e_depth = v; break; case 0xB44: e_cull = v; break; case 0xB60: e_fog = v; break; case 0xC11: e_sc = v; break; } }
static void g_glEnable(u32 c) { cap(c, 1); } static void g_glDisable(u32 c) { cap(c, 0); }
static void client(u32 c, int v) { if (c == 0x8074) g_va.on = v; else if (c == 0x8078) g_ta[cau].on = v; } static void g_glEnableClientState(u32 c) { client(c, 1); } static void g_glDisableClientState(u32 c) { client(c, 0); }
static void arr(Arr *a, int n, u32 t, int s, const void *p) { a->n = n; a->type = (int)t; a->stride = s ? s : n * (t == 0x1406 || t == 0x140C ? 4 : t == 0x1402 ? 2 : 1); a->p = (const u8 *)p; }
static void g_glVertexPointer(int n, u32 t, int s, const void *p) { arr(&g_va, n, t, s, p); } static void g_glTexCoordPointer(int n, u32 t, int s, const void *p) { arr(&g_ta[cau], n, t, s, p); }
static void g_glColorPointer(int n, u32 t, int s, const void *p) { (void)n; (void)t; (void)s; (void)p; } static void g_glNormalPointer(u32 t, int s, const void *p) { (void)t; (void)s; (void)p; }
static void g_glDrawArrays(u32 m, int first, int n) { draw((int)m, n, first, 0, 0); } static void g_glDrawElements(u32 m, int n, u32 t, const void *p) { draw((int)m, n, 0, p, (int)t); }
static void g_glActiveTexture(u32 t) { au = (int)(t - 0x84C0) & 1; } static void g_glClientActiveTexture(u32 t) { cau = (int)(t - 0x84C0) & 1; }
static void g_glBlendFunc(u32 s, u32 d) { g_bs = (int)s; g_bd = (int)d; } static void g_glDepthMask(u32 v) { g_dm = v & 1; }
static void g_glCullFace(u32 v) { g_cull = (int)v; } static void g_glFrontFace(u32 v) { g_ff = (int)v; }
#ifndef GL_SOFT
static void g_glTexEnvf(u32 t, u32 n, float v) { (void)t; if (n == 0x2200) g_env[au] = (int)v; }
static void g_glAlphaFunc(u32 f, float v) { (void)f; g_aref = v; }
static void g_glColor4f(float r, float g, float b, float a) { g_col[0] = r; g_col[1] = g; g_col[2] = b; g_col[3] = a; }
static void g_glFogf(u32 n, float v) { if (n == 0xB63) g_fogs = v; else if (n == 0xB64) g_foge = v; else if (n == 0xB65) g_fogm = (int)v; } static void g_glFogfv(u32 n, const float *v) { if (n == 0xB66) memcpy(g_fogc, v, 16); }
static void g_glClearColor(float r, float g, float b, float a) { g_cc[0] = r; g_cc[1] = g; g_cc[2] = b; g_cc[3] = a; }
#endif
static void g_glViewport(int x, int y, int w, int h) { g_vp[0] = x; g_vp[1] = y; g_vp[2] = w; g_vp[3] = h; vpupd(); } static void g_glScissor(int x, int y, int w, int h) { g_sc[0] = x; g_sc[1] = y; g_sc[2] = w; g_sc[3] = h; }
static void fill(u16 *d, u32 v, int n) { u32 *q; if (((unsigned long)d & 2) && n) { *d++ = (u16)v; n--; } q = (u32 *)d; v = (v & 0xffff) | v << 16; for (; n >= 8; n -= 8, q += 4) { q[0] = v; q[1] = v; q[2] = v; q[3] = v; } d = (u16 *)q; while (n-- > 0) *d++ = (u16)v; }
static void g_glClear(u32 m) {
    if (gl_skip) return;
    if (m & 0x4000) { half(0); g_flat = 0; }
    {
        int y, a = 0, b = 0, c = g_w, d = g_h;
        u32 t0 = p_us();
#ifdef GL_SOFT
        u32 k = (u32)g_cc_rgb;
#else
        u32 k = RGB((int)(g_cc[0] * 255.f), (int)(g_cc[1] * 255.f), (int)(g_cc[2] * 255.f));
#endif
        if (e_sc) { a = g_sc[0]; c = a + g_sc[2]; b = g_h - g_sc[1] - g_sc[3]; d = g_h - g_sc[1]; if (a < 0) a = 0; if (b < 0) b = 0; if (c > g_w) c = g_w; if (d > g_h) d = g_h; }
        if (!e_sc && a == 0 && b == 0 && c == g_w && d == g_h) {
            if (m & 0x4000) {
                g_clear_k = k; g_cleared = 1;
                fill(g_fb, k, g_w * g_h);
            }
            if (m & 0x100) {
                if (gl_low == 2 && !g_half) { fill(g_z, 0xffff, (g_w >> 1) * ((g_h >> 1) + 1)); g_zfull = 0; }
                else if (g_half == 2) { fill(g_z, 0xffff, (g_w >> 1) * ((g_h >> 1) + 1)); g_zfull = 0; }
                else if (g_half == 1) { fill(g_z, 0xffff, g_w * ((g_h >> 1) + 1)); g_zfull = 0; }
                else { fill(g_z, 0xffff, g_w * g_h); g_zfull = 1; }
            }
        } else if (c > a) {
            if (m & 0x4000) g_cleared = 0;
            if (m & 0x100) g_zfull = 1;
            for (y = b; y < d; y++) {
                if (m & 0x4000) fill(g_fb + y * g_w + a, k, c - a);
                if (m & 0x100) fill(g_z + y * g_w + a, 0xffff, c - a);
            }
        }
        rt_glus += p_us() - t0;
    }
}
static void g_glGetIntegerv(u32 n, int *o) { if (n == 0xBA2) memcpy(o, g_vp, 16); else *o = n == 0xD33 ? 1024 : n == 0x84E2 ? 2 : 0; }
static const char *g_glGetString(u32 n) { (void)n; return "OpenGL ES-CM 1.1 GL_OES_compressed_paletted_texture GL_AMD_compressed_ATC_texture "; }
#ifdef GL_SOFT
static void g_glLoadIdentity(void) { s32 *d = (g_mm == 2 && au) ? T1x : Mx[g_mm]; int i; for (i = 0; i < 16; i++) d[i] = (i % 5) ? 0 : 65536; if (g_mm < 2) g_mvpok = 0; }
static void g_glLoadMatrixx(const s32 *m) { s32 *d = (g_mm == 2 && au) ? T1x : Mx[g_mm]; memcpy(d, m, 64); if (g_mm < 2) g_mvpok = 0; }
static void g_glMultMatrixx(const s32 *m) { s32 t[16], *d = (g_mm == 2 && au) ? T1x : Mx[g_mm]; mulm_x(t, d, m); memcpy(d, t, 64); if (g_mm < 2) g_mvpok = 0; }
#else
static void g_glLoadIdentity(void) { float *d = (g_mm == 2 && au) ? T1 : M[g_mm]; int i; for (i = 0; i < 16; i++) d[i] = (i % 5) ? 0.f : 1.f; if (g_mm < 2) g_mvpok = 0; }
static void g_glLoadMatrixx(const s32 *m) { float *d = (g_mm == 2 && au) ? T1 : M[g_mm]; int i; for (i = 0; i < 16; i++) d[i] = m[i] * (1.f / 65536.f); if (g_mm < 2) g_mvpok = 0; }
static void g_glMultMatrixx(const s32 *m) { float b[16], t[16], *d = (g_mm == 2 && au) ? T1 : M[g_mm]; int i; for (i = 0; i < 16; i++) b[i] = m[i] * (1.f / 65536.f); mulm(t, d, b); memcpy(d, t, 64); if (g_mm < 2) g_mvpok = 0; }
#endif

/* ---- BREW IGL_1_1 (0x0103d8ea) vtable wrappers (r0 = this, returns 0 = SUCCESS) ---- */
static u32 i11_addref(void *s) { (void)s; return 2; }
static u32 i11_release(void *s) { (void)s; return 1; }
static int i11_nop(void *s) { (void)s; return 0; }
static int i11_ActiveTexture(void *s, u32 t) { (void)s; g_glActiveTexture(t); return 0; }
#ifdef GL_SOFT
INL int fx_c256(s32 v) { int x = v >> 8; return x < 0 ? 0 : x > 256 ? 256 : x; }
INL int fx_c255(s32 v) { int x = (v * 255) >> 16; return x < 0 ? 0 : x > 255 ? 255 : x; }
static int i11_AlphaFuncx(void *s, u32 f, s32 v) { (void)s; (void)f; g_aref_i = fx_c255(v); return 0; }
static int i11_ClearColorx(void *s, s32 r, s32 g, s32 b, s32 a) { (void)s; (void)a; g_cc_rgb = (int)RGB(fx_c255(r), fx_c255(g), fx_c255(b)); return 0; }
static int i11_Color4x(void *s, s32 r, s32 g, s32 b, s32 a) { (void)s; g_col_i[0] = fx_c256(r); g_col_i[1] = fx_c256(g); g_col_i[2] = fx_c256(b); g_col_i[3] = fx_c256(a); return 0; }
static int i11_Fogx(void *s, u32 n, s32 v) { (void)s; if (n == 0xB65) g_fogm = (int)v; else if (n == 0xB63) g_fogs_x = v; else if (n == 0xB64) g_foge_x = v; return 0; }
static int i11_Fogxv(void *s, u32 n, const s32 *v) { (void)s; if (n == 0xB66 && v) { g_fogc_i[0] = fx_c255(v[0]); g_fogc_i[1] = fx_c255(v[1]); g_fogc_i[2] = fx_c255(v[2]); } return 0; }
#else
static int i11_AlphaFuncx(void *s, u32 f, s32 v) { (void)s; g_glAlphaFunc(f, v * (1.f / 65536.f)); return 0; }
static int i11_ClearColorx(void *s, s32 r, s32 g, s32 b, s32 a) { (void)s; g_glClearColor(r * (1.f / 65536.f), g * (1.f / 65536.f), b * (1.f / 65536.f), a * (1.f / 65536.f)); return 0; }
static int i11_Color4x(void *s, s32 r, s32 g, s32 b, s32 a) { (void)s; g_glColor4f(r * (1.f / 65536.f), g * (1.f / 65536.f), b * (1.f / 65536.f), a * (1.f / 65536.f)); return 0; }
static int i11_Fogx(void *s, u32 n, s32 v) { (void)s; if (n == 0xB65) g_fogm = (int)v; else g_glFogf(n, v * (1.f / 65536.f)); return 0; }
static int i11_Fogxv(void *s, u32 n, const s32 *v) { (void)s; if (n == 0xB66 && v) { int i; for (i = 0; i < 4; i++) g_fogc[i] = v[i] * (1.f / 65536.f); } return 0; }
#endif
static int i11_BindTexture(void *s, u32 t, u32 n) { (void)s; g_glBindTexture(t, n); return 0; }
static int i11_BlendFunc(void *s, u32 a, u32 b) { (void)s; g_glBlendFunc(a, b); return 0; }
static int i11_Clear(void *s, u32 m) { (void)s; g_glClear(m); return 0; }
static int i11_ClientActiveTexture(void *s, u32 t) { (void)s; g_glClientActiveTexture(t); return 0; }
static int i11_ColorMask(void *s, u32 r, u32 g, u32 b, u32 a) { (void)s; g_cmask = (r & 1) | (g & 1) << 1 | (b & 1) << 2 | (a & 1) << 3; return 0; }
static int i11_ColorPointer(void *s, int n, u32 t, int st, const void *p) { (void)s; g_glColorPointer(n, t, st, p); return 0; }
static int i11_CompressedTexImage2D(void *s, u32 tg, int lev, u32 f, int w, int h, int bd, int sz, const u8 *p) { (void)s; g_glCompressedTexImage2D(tg, lev, f, w, h, bd, sz, p); return 0; }
static int i11_CullFace(void *s, u32 v) { (void)s; g_glCullFace(v); return 0; }
static int i11_DeleteTextures(void *s, int n, const u32 *p) { (void)s; g_glDeleteTextures(n, p); return 0; }
static int i11_DepthMask(void *s, u32 v) { (void)s; g_glDepthMask(v); return 0; }
static int i11_Disable(void *s, u32 c) { (void)s; g_glDisable(c); return 0; }
static int i11_DisableClientState(void *s, u32 c) { (void)s; g_glDisableClientState(c); return 0; }
static int i11_DrawArrays(void *s, u32 m, int f, int n) { (void)s; g_glDrawArrays(m, f, n); return 0; }
static int i11_DrawElements(void *s, u32 m, int n, u32 t, const void *p) { (void)s; g_glDrawElements(m, n, t, p); return 0; }
static int i11_Enable(void *s, u32 c) { (void)s; g_glEnable(c); return 0; }
static int i11_EnableClientState(void *s, u32 c) { (void)s; g_glEnableClientState(c); return 0; }
static int i11_FrontFace(void *s, u32 v) { (void)s; g_glFrontFace(v); return 0; }
static int i11_GenTextures(void *s, int n, u32 *o) { (void)s; g_glGenTextures(n, o); return 0; }
static int i11_GetError(void *s, u32 *ret) { (void)s; if (ret) *ret = 0; return 0; }
static int i11_GetIntegerv(void *s, u32 n, int *o) { (void)s; g_glGetIntegerv(n, o); return 0; }
static int i11_GetString(void *s, u32 n, const char **ret) { (void)s; if (ret) *ret = g_glGetString(n); return 0; }
static int i11_LoadIdentity(void *s) { (void)s; g_glLoadIdentity(); return 0; }
static int i11_LoadMatrixx(void *s, const s32 *m) { (void)s; g_glLoadMatrixx(m); return 0; }
static int i11_MatrixMode(void *s, u32 m) { (void)s; g_glMatrixMode(m); return 0; }
static int i11_MultMatrixx(void *s, const s32 *m) { (void)s; g_glMultMatrixx(m); return 0; }
static int i11_NormalPointer(void *s, u32 t, int st, const void *p) { (void)s; g_glNormalPointer(t, st, p); return 0; }
static int i11_Scissor(void *s, int x, int y, int w, int h) { (void)s; g_glScissor(x, y, w, h); return 0; }
static int i11_TexCoordPointer(void *s, int n, u32 t, int st, const void *p) { (void)s; g_glTexCoordPointer(n, t, st, p); return 0; }
static int i11_TexEnvx(void *s, u32 tg, u32 n, s32 v) { (void)s; (void)tg; if (n == 0x2200) g_env[au] = (int)v; return 0; }
static int i11_TexImage2D(void *s, u32 tg, int lev, int in, int w, int h, int bd, u32 f, u32 ty, const u8 *p) { (void)s; g_glTexImage2D(tg, lev, in, w, h, bd, f, ty, p); return 0; }
static int i11_TexSubImage2D(void *s, u32 tg, int lev, int x, int y, int w, int h, u32 f, u32 ty, const u8 *p) { (void)s; g_glTexSubImage2D(tg, lev, x, y, w, h, f, ty, p); return 0; }
static int i11_VertexPointer(void *s, int n, u32 t, int st, const void *p) { (void)s; g_glVertexPointer(n, t, st, p); return 0; }
static int i11_Viewport(void *s, int x, int y, int w, int h) { (void)s; g_glViewport(x, y, w, h); return 0; }

void *GL_FN(gl_igl11_slot)(int slot)
{
    switch (slot) {
        case 0: return (void *)i11_addref;
        case 1: return (void *)i11_release;
        case 31: return (void *)i11_ActiveTexture;
        case 32: return (void *)i11_AlphaFuncx;
        case 33: return (void *)i11_BindTexture;
        case 34: return (void *)i11_BlendFunc;
        case 35: return (void *)i11_Clear;
        case 36: return (void *)i11_ClearColorx;
        case 39: return (void *)i11_ClientActiveTexture;
        case 40: return (void *)i11_Color4x;
        case 41: return (void *)i11_ColorMask;
        case 42: return (void *)i11_ColorPointer;
        case 43: return (void *)i11_CompressedTexImage2D;
        case 47: return (void *)i11_CullFace;
        case 48: return (void *)i11_DeleteTextures;
        case 50: return (void *)i11_DepthMask;
        case 52: return (void *)i11_Disable;
        case 53: return (void *)i11_DisableClientState;
        case 54: return (void *)i11_DrawArrays;
        case 55: return (void *)i11_DrawElements;
        case 56: return (void *)i11_Enable;
        case 57: return (void *)i11_EnableClientState;
        case 60: return (void *)i11_Fogx;
        case 61: return (void *)i11_Fogxv;
        case 62: return (void *)i11_FrontFace;
        case 64: return (void *)i11_GenTextures;
        case 65: return (void *)i11_GetError;
        case 66: return (void *)i11_GetIntegerv;
        case 67: return (void *)i11_GetString;
        case 74: return (void *)i11_LoadIdentity;
        case 75: return (void *)i11_LoadMatrixx;
        case 79: return (void *)i11_MatrixMode;
        case 80: return (void *)i11_MultMatrixx;
        case 83: return (void *)i11_NormalPointer;
        case 95: return (void *)i11_Scissor;
        case 100: return (void *)i11_TexCoordPointer;
        case 101: return (void *)i11_TexEnvx;
        case 103: return (void *)i11_TexImage2D;
        case 105: return (void *)i11_TexSubImage2D;
        case 107: return (void *)i11_VertexPointer;
        case 108: return (void *)i11_Viewport;
        default: return (void *)i11_nop;
    }
}
void GL_FN(gl_init)(u16 *fb, int w, int h)
{
    int i, j;
    g_fb = g_full = fb; g_w = g_bw = w; g_h = h;
    g_z = (u16 *)rt_malloc((u32)(w * h * 2));
#ifdef GL_SOFT
    for (i = 0; i < 3; i++) for (j = 0; j < 16; j++) Mx[i][j] = T1x[j] = (j % 5) ? 0 : 65536;
#else
    for (i = 0; i < 3; i++) for (j = 0; j < 16; j++) M[i][j] = T1[j] = (j % 5) ? 0.f : 1.f;
#endif
    g_vp[2] = w; g_vp[3] = h; g_sc[2] = w; g_sc[3] = h; vpupd();
}
