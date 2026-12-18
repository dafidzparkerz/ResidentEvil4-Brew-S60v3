#ifndef EMU_H
#define EMU_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
typedef uint32_t u32; typedef int32_t s32; typedef uint8_t u8; typedef int8_t s8; typedef uint16_t u16; typedef int16_t s16;
#define GBASE 0x10000000u
#define GSIZE 0x10000000u
extern u8 *gm;
static inline void *G(u32 a) { if (a < GBASE || a >= GBASE + GSIZE) return 0; return gm + (a - GBASE); }
static inline u32 R32(u32 a) { u32 *p = G(a); if (!p) { fprintf(stderr, "bad read %08x\n", a); return 0; } return *p; }
static inline void W32(u32 a, u32 v) { u32 *p = G(a); if (!p) { fprintf(stderr, "bad write %08x\n", a); return; } *p = v; }
static inline float F(u32 v) { float f; memcpy(&f, &v, 4); return f; }
static inline u32 U(float f) { u32 v; memcpy(&v, &f, 4); return v; }
static inline float X(u32 v) { return (float)(s32)v / 65536.f; }
int gl_call(const char *name, u32 (*arg)(int), u32 *ret);
void gl_save(const char *fn);
void gl_clear_fb(void);
extern int scrw, scrh;
extern long st_draws, st_tris, st_pix, st_tex2, st_verts, st_tpix;
extern int gltrace;
#endif
