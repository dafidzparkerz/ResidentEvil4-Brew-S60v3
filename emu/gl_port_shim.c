/* Direct test harness for rezeebo port/gl.c (GL_SOFT / VFP) inside PC brew_emu */
#include "emu.h"
#include <stdarg.h>
#include <time.h>

int scrw = 320, scrh = 240, gltrace = 0;
long st_draws, st_tris, st_pix, st_verts, st_tpix, st_tex2;

#define RT_H
typedef signed char s8;
typedef signed short s16;
typedef signed int s32;
u32 rt_glus;
u32 p_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u32)(ts.tv_sec * 1000000ULL + ts.tv_nsec / 1000ULL);
}
void p_log(const char *s) { printf("[PORTGL] %s\n", s); }
void *rt_malloc(u32 n) { return malloc(n ? n : 1); }
void rt_free(void *p) { free(p); }
void rt_fmt(char *o, const char *f, ...) { va_list ap; va_start(ap, f); vsprintf(o, f, ap); va_end(ap); }
void gl_init_vfp(u16 *fb, int w, int h);
void gl_end_vfp(void);
void *gl_igl11_slot_vfp(int slot);
void gl_init_soft(u16 *fb, int w, int h);
void gl_end_soft(void);
void *gl_igl11_slot_soft(int slot);

#ifdef GL_SOFT
u32 gl_draws, gl_tris, gl_pix; int gl_skip; int gl_low, gl_switches;
#endif

#include "../port/gl.c"

static u16 g_fb_host[320 * 240];
static int g_inited = 0;

static void ensure_init(void) {
    if (!g_inited) {
        g_inited = 1;
        const char *lm = getenv("RE4_LOW");
        gl_low = lm ? atoi(lm) : 0;
        GL_FN(gl_init)(g_fb_host, scrw, scrh);
    }
}

void gl_clear_fb(void) { ensure_init(); memset(g_fb_host, 0, sizeof g_fb_host); }

void gl_save(const char *path) {
    ensure_init();
    GL_FN(gl_end)();
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", scrw, scrh);
    for (int i = 0; i < scrw * scrh; i++) {
        u16 c = g_fb_host[i];
        u8 rgb[3] = { (u8)((c >> 11) << 3), (u8)(((c >> 5) & 63) << 2), (u8)((c & 31) << 3) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    printf("  [STATS low=%d draws=%u tris=%u pix=%u gl_ms=%u]\n", gl_low, gl_draws, gl_tris, gl_pix, rt_glus / 1000);
}

int gl_call(const char *fn, u32 (*a)(int), u32 *ret) {
    ensure_init();
    *ret = 0;
    if (!strcmp(fn, "glGetString")) {
        static u32 gstr = 0;
        if (!gstr) { gstr = 0x1FC08200u; strcpy(G(gstr), g_glGetString(a(0))); }
        *ret = gstr; return 1;
    }
    if (!strcmp(fn, "glGetIntegerv")) { int tmp[4] = {0}; g_glGetIntegerv(a(0), tmp); if (a(1) && G(a(1))) memcpy(G(a(1)), tmp, a(0) == 0xBA2 ? 16 : 4); return 1; }
    if (!strcmp(fn, "glViewport")) { g_glViewport((int)a(0), (int)a(1), (int)a(2), (int)a(3)); return 1; }
    if (!strcmp(fn, "glScissor")) { g_glScissor((int)a(0), (int)a(1), (int)a(2), (int)a(3)); return 1; }
    if (!strcmp(fn, "glMatrixMode")) { g_glMatrixMode(a(0)); return 1; }
    if (!strcmp(fn, "glLoadIdentity")) { g_glLoadIdentity(); return 1; }
    if (!strcmp(fn, "glLoadMatrixx")) { g_glLoadMatrixx((const s32 *)G(a(0))); return 1; }
    if (!strcmp(fn, "glMultMatrixx")) { g_glMultMatrixx((const s32 *)G(a(0))); return 1; }
    if (!strcmp(fn, "glEnable")) { g_glEnable(a(0)); return 1; }
    if (!strcmp(fn, "glDisable")) { g_glDisable(a(0)); return 1; }
    if (!strcmp(fn, "glEnableClientState")) { g_glEnableClientState(a(0)); return 1; }
    if (!strcmp(fn, "glDisableClientState")) { g_glDisableClientState(a(0)); return 1; }
    if (!strcmp(fn, "glCullFace")) { g_glCullFace(a(0)); return 1; }
    if (!strcmp(fn, "glFrontFace")) { g_glFrontFace(a(0)); return 1; }
    if (!strcmp(fn, "glDepthMask")) { g_glDepthMask(a(0)); return 1; }
    if (!strcmp(fn, "glColorMask")) { i11_ColorMask(0, a(0), a(1), a(2), a(3)); return 1; }
    if (!strcmp(fn, "glClearColorx")) { i11_ClearColorx(0, (s32)a(0), (s32)a(1), (s32)a(2), (s32)a(3)); return 1; }
    if (!strcmp(fn, "glClear")) { g_glClear(a(0)); return 1; }
    if (!strcmp(fn, "glColor4x")) { i11_Color4x(0, (s32)a(0), (s32)a(1), (s32)a(2), (s32)a(3)); return 1; }
    if (!strcmp(fn, "glBlendFunc")) { g_glBlendFunc(a(0), a(1)); return 1; }
    if (!strcmp(fn, "glAlphaFuncx")) { i11_AlphaFuncx(0, a(0), (s32)a(1)); return 1; }
    if (!strcmp(fn, "glFogx")) { i11_Fogx(0, a(0), (s32)a(1)); return 1; }
    if (!strcmp(fn, "glFogxv")) { i11_Fogxv(0, a(0), (const s32 *)G(a(1))); return 1; }
    if (!strcmp(fn, "glActiveTexture")) { g_glActiveTexture(a(0)); return 1; }
    if (!strcmp(fn, "glClientActiveTexture")) { g_glClientActiveTexture(a(0)); return 1; }
    if (!strcmp(fn, "glGenTextures")) { u32 ids[64] = {0}; int n = (int)a(0); g_glGenTextures(n, ids); if (a(1) && G(a(1))) memcpy(G(a(1)), ids, n * 4); return 1; }
    if (!strcmp(fn, "glDeleteTextures")) { g_glDeleteTextures((int)a(0), (const u32 *)G(a(1))); return 1; }
    if (!strcmp(fn, "glBindTexture")) { g_glBindTexture(a(0), a(1)); return 1; }
    if (!strcmp(fn, "glTexEnvx")) { i11_TexEnvx(0, a(0), a(1), (s32)a(2)); return 1; }
    if (!strcmp(fn, "glCompressedTexImage2D")) { g_glCompressedTexImage2D(a(0), (int)a(1), a(2), (int)a(3), (int)a(4), (int)a(5), (int)a(6), (const u8 *)G(a(7))); return 1; }
    if (!strcmp(fn, "glTexImage2D")) { g_glTexImage2D(a(0), (int)a(1), (int)a(2), (int)a(3), (int)a(4), (int)a(5), a(6), a(7), (const u8 *)G(a(8))); return 1; }
    if (!strcmp(fn, "glVertexPointer")) { g_glVertexPointer((int)a(0), a(1), (int)a(2), G(a(3))); return 1; }
    if (!strcmp(fn, "glTexCoordPointer")) { g_glTexCoordPointer((int)a(0), a(1), (int)a(2), G(a(3))); return 1; }
    if (!strcmp(fn, "glColorPointer")) { g_glColorPointer((int)a(0), a(1), (int)a(2), G(a(3))); return 1; }
    if (!strcmp(fn, "glNormalPointer")) { g_glNormalPointer(a(0), (int)a(1), G(a(2))); return 1; }
    if (!strcmp(fn, "glDrawArrays")) { g_glDrawArrays(a(0), (int)a(1), (int)a(2)); st_draws = gl_draws; st_tris = gl_tris; st_pix = gl_pix; return 1; }
    if (!strcmp(fn, "glDrawElements")) { g_glDrawElements(a(0), (int)a(1), a(2), G(a(3))); st_draws = gl_draws; st_tris = gl_tris; st_pix = gl_pix; return 1; }
    return 1;
}
