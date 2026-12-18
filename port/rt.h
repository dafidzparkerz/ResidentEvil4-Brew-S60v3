/* Resident Evil 4 Zeebo (BREW) native ARM loader for Symbian S60v3. No libc, no Open C. */
#ifndef RT_H
#define RT_H
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed char s8;
typedef short s16;
typedef int s32;

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Platform hooks (Symbian main.cpp) ---- */
void *p_open(const char *path, int mode); /* 0=read, 1=rw existing, 2=create/truncate */
int p_read(void *h, int pos, void *d, int n);
int p_write(void *h, int pos, const void *d, int n);
int p_size(void *h);
void p_close(void *h);
void p_remove(const char *path);
void p_mkdir(const char *path);
void p_log(const char *s);
void p_fatal(const char *s);
u32 p_us(void);
void *p_code(u32 size);
void p_sync(void *a, u32 n);
void *p_core(u32 n);
void *memcpy(void *d, const void *s, u32 n);
void *memmove(void *d, const void *s, u32 n);
void *memset(void *d, int c, u32 n);

/* ---- Runtime ---- */
int rt_init(const char *dir, u16 *fb, int w, int h); /* 0 = ok */
int rt_frame(void);                                  /* runs one 45ms game tick; returns 1 if SwapBuffers happened */
void rt_set_keys(u32 mask);                          /* Zeebo HID button bitmask (K_*) */
void rt_pause(void);
void rt_resume(void);
void rt_stats(char *o);
void *rt_malloc(u32 n);
void *rt_realloc(void *p, u32 n);
void rt_free(void *p);
int rt_fmt(char *o, const char *f, ...);
int rt_streq(const char *a, const char *b);
extern u32 rt_glus;
extern int rt_swapped, rt_vfp, rt_exit, rt_cheats;

/* Cheat bitmask (set from launcher, applied per frame in rt_frame) */
enum {
    CH_AMMO   = 1 << 0, /* Infinite Ammo (99 clip / 999 reserve) */
    CH_MONEY  = 1 << 1  /* Max Pesetas (999,999 PTAS) */
};

/* Logical button mask (maps to Zeebo HID buttons) */
enum {
    K_UP    = 1 << 0,  /* D-Pad Up */
    K_DOWN  = 1 << 1,  /* D-Pad Down */
    K_LEFT  = 1 << 2,  /* D-Pad Left */
    K_RIGHT = 1 << 3,  /* D-Pad Right */
    K_OK    = 1 << 4,  /* Zeebo Btn 2 (Confirm / Shoot / Action) */
    K_BACK  = 1 << 5,  /* Zeebo Btn 1 (Cancel / Run / Reload) */
    K_AIM   = 1 << 6,  /* Zeebo Btn 6 (Aim Gun) */
    K_KNIFE = 1 << 7,  /* Zeebo Btn 5 (Aim Knife) */
    K_INV   = 1 << 8,  /* Zeebo Btn 4 (Inventory / Case) */
    K_MAP   = 1 << 9,  /* Zeebo Btn 3 (Map / Sub-action) */
    K_PAUSE = 1 << 10, /* Zeebo HOME (Pause / Skip Cutscene) */
    K_INFO  = 1 << 20, /* Toggle FPS HUD */
    K_SKIP  = 1 << 21, /* Toggle Frame Skip */
    K_LIGHT = 1 << 22  /* Toggle Light Mode (half-res 3D) */
};

/* ---- Software OpenGL ES 1.1 (gl.c) ---- */
void gl_init(u16 *fb, int w, int h);
void gl_end(void);
void *gl_igl11_slot(int slot); /* returns direct function pointer for IGL11 vtable */
void gl_init_vfp(u16 *fb, int w, int h);
void gl_end_vfp(void);
void *gl_igl11_slot_vfp(int slot);
void gl_init_soft(u16 *fb, int w, int h);
void gl_end_soft(void);
void *gl_igl11_slot_soft(int slot);
extern u32 gl_draws, gl_tris, gl_pix;
extern int gl_skip, gl_low, gl_switches;

/* ---- Audio (snd.c): IMA-ADPCM WAV SFX + MIDI BGM queue ---- */
int snd_play_wav(const u8 *data, u32 size, int vol, int loop); /* returns voice id >= 0 or -1 */
void snd_stop_voice(int vid);
void snd_set_voice_vol(int vid, int vol);
int snd_voice_active(int vid);
void snd_mix(s16 *out, int frames); /* stereo 22050 Hz output */
void snd_midi_play(const u8 *data, u32 size, int loop);
void snd_midi_stop(void);
void snd_midi_vol(int vol); /* 0..100 */
/* Polled on UI thread for CMidiClientUtility */
int snd_midi_poll(const u8 **out_data, u32 *out_size, int *out_loop, int *out_vol); /* 0=none, 1=play, 2=stop, 3=vol */
void snd_shutdown(void);

#ifdef __cplusplus
}
#endif
#endif
