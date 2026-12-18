/* PC Unicorn ARM emulator for Resident Evil 4 Mobile (Zeebo BREW) */
#include <unicorn/unicorn.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <unistd.h>
#include "emu.h"

u8 *gm;
static uc_engine *uc;

#define MOD_BASE   0x10100000u
#define OBJ_BASE   0x11000000u
#define HEAP_BASE  0x12000000u
#define HEAP_END   0x1F000000u
#define STACK_TOP  0x1FB00000u
#define STOP_ADDR  0x1FEFFF00u
#define TRAMP_BASE 0x1FF00000u

static u32 reg(int r) {
    u32 v = 0;
    uc_reg_read(uc, r <= 12 ? UC_ARM_REG_R0 + r : r == 13 ? UC_ARM_REG_SP : r == 14 ? UC_ARM_REG_LR : UC_ARM_REG_PC, &v);
    return v;
}
static void wreg(int r, u32 v) {
    uc_reg_write(uc, r <= 12 ? UC_ARM_REG_R0 + r : r == 13 ? UC_ARM_REG_SP : r == 14 ? UC_ARM_REG_LR : UC_ARM_REG_PC, &v);
}
static u32 arg(int i) { return i < 4 ? reg(i) : R32(reg(13) + (i - 4) * 4); }

/* ---- Guest Heap ---- */
static u32 heap = HEAP_BASE, inuse = 0, peak = 0;
static u32 fl[32];
static u32 gmalloc(u32 n) {
    if (n == 0) n = 4;
    int c = 4; u32 a;
    while ((1u << c) < n + 8) c++;
    if (n > 65536) {
        u32 sz = (n + 8 + 4095) & ~4095u;
        for (u32 *p = &fl[31]; *p; p = G(*p + 8)) {
            if (R32(*p) >= sz && R32(*p) <= sz * 2) { a = *p; *p = R32(a + 8); goto ok; }
        }
        a = heap; heap += sz; W32(a, sz);
        goto ok;
    }
    if (fl[c]) { a = fl[c]; fl[c] = R32(a + 8); }
    else { a = heap; heap += 1u << c; W32(a, 1u << c); }
ok:
    if (heap > HEAP_END) { fprintf(stderr, "guest heap full!\n"); exit(1); }
    W32(a + 4, n);
    inuse += R32(a);
    if (inuse > peak) peak = inuse;
    memset(G(a + 8), 0, n); /* BREW MALLOC always zero-initializes! */
    return a + 8;
}
static void gfree(u32 p) {
    if (!p) return;
    u32 a = p - 8, s = R32(a);
    inuse -= s;
    if (s > 131072 || (s & (s - 1))) { W32(a + 8, fl[31]); fl[31] = a; return; }
    int c = 4; while ((1u << c) < s) c++;
    W32(a + 8, fl[c]); fl[c] = a;
}
static u32 grealloc(u32 p, u32 n) {
    if (!p) return gmalloc(n);
    if (!n) { gfree(p); return 0; }
    u32 oldn = R32(p - 4);
    u32 np = gmalloc(n);
    memcpy(G(np), G(p), oldn < n ? oldn : n);
    gfree(p);
    return np;
}

/* ---- Guest printf helper ---- */
static void gfmt(char *o, const char *f, u32 (*nx)(void)) {
    for (; *f; f++) {
        if (*f != '%') { *o++ = *f; continue; }
        char sp[32]; int n = 0; sp[n++] = *f++;
        while (*f && strchr("0123456789.-+ #lhz*", *f)) {
            if (*f == '*') { n += sprintf(sp + n, "%d", (int)nx()); f++; continue; }
            if (*f != 'l' && *f != 'h' && *f != 'z') sp[n++] = *f;
            f++;
        }
        if (!*f) break;
        sp[n++] = *f; sp[n] = 0;
        if (*f == '%') *o++ = '%';
        else if (*f == 's') { u32 a = nx(); o += sprintf(o, sp, a && G(a) ? (char *)G(a) : "(null)"); }
        else if (strchr("fgeE", *f)) {
            u32 a = nx(), b = nx(); uint64_t q = a | (uint64_t)b << 32;
            double v; memcpy(&v, &q, 8); o += sprintf(o, sp, v);
        } else o += sprintf(o, sp, nx());
    }
    *o = 0;
}
static int va_i; static u32 va_p;
static u32 nx_reg(void) { return arg(va_i++); }
static u32 nx_mem(void) { u32 v = R32(va_p); va_p += 4; return v; }

/* ---- Generic BREW Interface Table ----
 * Each interface type gets an iface_id (0..63) and 256 vtable slots.
 * SVC number = (iface_id << 8) | slot.
 * Trampoline address = TRAMP_BASE + svc_num * 8.
 */
enum {
    IF_HELPER = 0,
    IF_SHELL = 1,
    IF_DISPLAY = 2,
    IF_FILEMGR = 3,
    IF_FILE = 4,
    IF_EGL = 5,
    IF_GL = 6,
    IF_BITMAP = 7,
    IF_HEAP = 8,
    IF_EGL11 = 9,
    IF_GL11 = 10,
    IF_HID = 11,
    IF_HIDDEV = 12,
    IF_SIGFACT = 13,
    IF_SIG = 14,
    IF_BASE_DYN = 15
};

typedef struct {
    u32 clsid;
    char name[48];
    u32 vtbl;
} IfaceType;
static IfaceType ifaces[64];
static int nifaces = IF_BASE_DYN;
static u32 obj_next = OBJ_BASE;

static u32 make_vtbl(int id, const char *name, u32 clsid) {
    ifaces[id].clsid = clsid;
    snprintf(ifaces[id].name, sizeof ifaces[id].name, "%s", name);
    u32 vt = obj_next; obj_next += 256 * 4;
    ifaces[id].vtbl = vt;
    for (int s = 0; s < 256; s++) {
        u32 svc_id = (u32)((id << 8) | s);
        u32 taddr = TRAMP_BASE + svc_id * 8;
        W32(taddr, 0xEF000000u | svc_id);
        W32(taddr + 4, 0xE12FFF1Eu); /* bx lr */
        W32(vt + s * 4, taddr);
    }
    return vt;
}

static u32 alloc_obj(int id, u32 extra_words) {
    u32 p = obj_next;
    obj_next += (4 + extra_words) * 4;
    W32(p, ifaces[id].vtbl);
    W32(p + 4, 1); /* refcount */
    W32(p + 8, id);
    return p;
}

static int find_or_add_iface(u32 clsid) {
    for (int i = 1; i < nifaces; i++)
        if (ifaces[i].clsid == clsid) return i;
    int id = nifaces++;
    char nm[48]; snprintf(nm, sizeof nm, "CLSID_%08x", clsid);
    make_vtbl(id, nm, clsid);
    return id;
}

/* ---- Timers ---- */
typedef struct { int active; u32 fire_ms; u32 cb; u32 user; } Timer;
static Timer timers[32];
static u32 now_ms = 1000;

static void set_timer(u32 ms, u32 cb, u32 user) {
    for (int i = 0; i < 32; i++) {
        if (timers[i].active && timers[i].cb == cb && timers[i].user == user) {
            timers[i].fire_ms = now_ms + ms; return;
        }
    }
    for (int i = 0; i < 32; i++) {
        if (!timers[i].active) {
            timers[i] = (Timer){1, now_ms + ms, cb, user};
            return;
        }
    }
}
static void cancel_timer(u32 cb, u32 user) {
    for (int i = 0; i < 32; i++) {
        if (timers[i].active && (!cb || timers[i].cb == cb) && (!user || timers[i].user == user))
            timers[i].active = 0;
    }
}

/* ---- Files ---- */
static const char *data_dir = "../raw/Re4 Mobile";
typedef struct { FILE *fp; char path[512]; u32 size; } GFile;
static GFile gfiles[64];

static void map_path(char *out, size_t osz, const char *in) {
    char tmp[256];
    int j = 0;
    for (int i = 0; in[i] && j < 250; i++) {
        char c = in[i];
        if (c == '\\') c = '/';
        tmp[j++] = c;
    }
    tmp[j] = 0;
    const char *p = tmp;
    if (p[0] == '.' && p[1] == '/') p += 2;
    if (p[0] == '/') p++;
    snprintf(out, osz, "%s/%s", data_dir, p);
}

static u32 open_file(const char *path, u32 mode) {
    char real[512];
    map_path(real, sizeof real, path);
    const char *fm = "rb";
    if (mode == 2 || mode == 3) fm = "r+b"; /* _OFM_READWRITE / _OFM_CREATE */
    else if (mode == 4) fm = "ab";
    FILE *fp = fopen(real, fm);
    if (!fp && (mode == 2 || mode == 3)) {
        /* ensure parent dir exists */
        char dir[512]; strcpy(dir, real);
        char *sl = strrchr(dir, '/');
        if (sl) { *sl = 0; mkdir(dir, 0755); }
        fp = fopen(real, "w+b");
    }
    printf("[IFileMgr OpenFile '%s' mode=%u -> '%s' %s]\n", path, mode, real, fp ? "OK" : "FAIL");
    if (!fp) return 0;
    fseek(fp, 0, SEEK_END); long sz = ftell(fp); rewind(fp);
    for (int i = 1; i < 64; i++) {
        if (!gfiles[i].fp) {
            gfiles[i].fp = fp;
            snprintf(gfiles[i].path, sizeof gfiles[i].path, "%s", real);
            gfiles[i].size = (u32)sz;
            u32 obj = alloc_obj(IF_FILE, 2);
            W32(obj + 12, i);
            return obj;
        }
    }
    fclose(fp);
    return 0;
}

/* ---- Call guest ARM function ---- */
static u32 call_guest(u32 fn, int n, ...) {
    va_list ap;
    u32 sp = reg(13);
    if (sp < HEAP_END || sp > STACK_TOP) sp = STACK_TOP;
    sp = (sp - 64) & ~7u;
    u32 saved_r[16];
    for (int i = 0; i < 16; i++) saved_r[i] = reg(i);
    va_start(ap, n);
    for (int i = 0; i < n; i++) {
        u32 x = va_arg(ap, u32);
        if (i < 4) wreg(i, x);
        else W32(sp + (i - 4) * 4, x);
    }
    va_end(ap);
    wreg(13, sp);
    wreg(14, STOP_ADDR);
    uc_err e = uc_emu_start(uc, fn, STOP_ADDR, 0, 0);
    if (e) {
        fprintf(stderr, "EMU ERROR: %s at pc=%08x (off=%x) lr=%08x (off=%x) r0=%08x r1=%08x r2=%08x r3=%08x\n",
            uc_strerror(e), reg(15), reg(15) - MOD_BASE, reg(14), reg(14) - MOD_BASE, reg(0), reg(1), reg(2), reg(3));
        exit(2);
    }
    u32 r = reg(0);
    for (int i = 0; i < 16; i++) wreg(i, saved_r[i]);
    return r;
}

static u32 pIShell, pIDisplay, pIFileMgr, pIEGL, pIGL, pIHeap, pIBitmap, pIEGL11, pIGL11, pIHID, pIHIDDev, pISigFact;
static u32 g_pApp = 0, g_ppApp = 0;

/* ---- HID Gamepad Event Queue ---- */
static u32 hid_sig_pfn = 0, hid_sig_user = 0;
typedef struct { u32 btn_id; u32 pressed; } HidEv;
static HidEv hid_q[64];
static int hid_qh = 0, hid_qt = 0;
static void hid_push(u32 btn_id, u32 pressed) {
    hid_q[hid_qt & 63] = (HidEv){ btn_id, pressed };
    hid_qt++;
    if (hid_sig_pfn) call_guest(hid_sig_pfn, 1, hid_sig_user);
}

static u32 gl_arg1(int i) { return arg(i + 1); }

static const char *igl11_name(int slot) {
    static const char *tbl[112] = {
        [31] = "glActiveTexture",
        [32] = "glAlphaFuncx",
        [33] = "glBindTexture",
        [34] = "glBlendFunc",
        [35] = "glClear",
        [36] = "glClearColorx",
        [37] = "glClearDepthx",
        [38] = "glClearStencil",
        [39] = "glClientActiveTexture",
        [40] = "glColor4x",
        [41] = "glColorMask",
        [42] = "glColorPointer",
        [43] = "glCompressedTexImage2D",
        [44] = "glCompressedTexSubImage2D",
        [45] = "glCopyTexImage2D",
        [46] = "glCopyTexSubImage2D",
        [47] = "glCullFace",
        [48] = "glDeleteTextures",
        [49] = "glDepthFunc",
        [50] = "glDepthMask",
        [51] = "glDepthRangex",
        [52] = "glDisable",
        [53] = "glDisableClientState",
        [54] = "glDrawArrays",
        [55] = "glDrawElements",
        [56] = "glEnable",
        [57] = "glEnableClientState",
        [58] = "glFinish",
        [59] = "glFlush",
        [60] = "glFogx",
        [61] = "glFogxv",
        [62] = "glFrontFace",
        [63] = "glFrustumx",
        [64] = "glGenTextures",
        [65] = "glGetError",
        [66] = "glGetIntegerv",
        [67] = "glGetString",
        [68] = "glHint",
        [69] = "glLightModelx",
        [70] = "glLightModelxv",
        [71] = "glLightx",
        [72] = "glLightxv",
        [73] = "glLineWidthx",
        [74] = "glLoadIdentity",
        [75] = "glLoadMatrixx",
        [76] = "glLogicOp",
        [77] = "glMaterialx",
        [78] = "glMaterialxv",
        [79] = "glMatrixMode",
        [80] = "glMultMatrixx",
        [81] = "glMultiTexCoord4x",
        [82] = "glNormal3x",
        [83] = "glNormalPointer",
        [84] = "glOrthox",
        [85] = "glPixelStorei",
        [86] = "glPointSizex",
        [87] = "glPolygonOffsetx",
        [88] = "glPopMatrix",
        [89] = "glPushMatrix",
        [95] = "glScissor",
        [96] = "glShadeModel",
        [97] = "glStencilFunc",
        [98] = "glStencilMask",
        [99] = "glStencilOp",
        [100] = "glTexCoordPointer",
        [101] = "glTexEnvx",
        [102] = "glTexEnvxv",
        [103] = "glTexImage2D",
        [104] = "glTexParameterx",
        [105] = "glTexSubImage2D",
        [106] = "glTranslatex",
        [107] = "glVertexPointer",
        [108] = "glViewport",
    };
    return (slot >= 0 && slot < 112) ? tbl[slot] : NULL;
}

static int swap_count = 0;

/* ---- SVC Dispatcher ---- */
static void on_svc(uc_engine *u, uint32_t no, void *ud) {
    (void)u; (void)ud;
    u32 pc = reg(15);
    u32 lr = reg(14);
    u32 instr = R32(pc - 4);
    u32 svc_id = instr & 0xffffffu;
    int if_id = (int)(svc_id >> 8);
    int slot = (int)(svc_id & 0xff);
    u32 r = 0;

    if (no != 2) { fprintf(stderr, "Unexpected intr %u at %08x\n", no, pc); exit(2); }

#define A(k) arg(k)

    if (if_id == IF_HELPER) {
        switch (slot) {
            case 0: /* memmove */ memmove(G(A(0)), G(A(1)), A(2)); r = A(0); break;
            case 1: /* memset */ memset(G(A(0)), A(1), A(2)); r = A(0); break;
            case 2: /* strcpy */ strcpy(G(A(0)), G(A(1))); r = A(0); break;
            case 3: /* strcat */ strcat(G(A(0)), G(A(1))); r = A(0); break;
            case 4: /* strcmp */ r = (u32)strcmp(G(A(0)), G(A(1))); break;
            case 5: /* strlen */ r = (u32)strlen(G(A(0))); break;
            case 8: /* sprintf */ { char b[2048]; va_i = 2; gfmt(b, G(A(1)), nx_reg); strcpy(G(A(0)), b); r = strlen(b); break; }
            case 20: /* +0x50 */
                printf("[HELPER +0x50 (slot 20) lr=%06x r0=%08x r1=%08x r2=%08x r3=%08x]\n", lr - MOD_BASE, A(0), A(1), A(2), A(3));
                r = 0; break;
            case 26: /* +0x68 malloc */ r = gmalloc(A(0)); break;
            case 27: /* +0x6c free */ gfree(A(0)); r = 0; break;
            case 29: /* +0x74 realloc */ r = grealloc(A(0), A(1)); break;
            case 39: /* +0x9c dbgprintf */ {
                char b[2048]; va_i = 1; gfmt(b, G(A(0)), nx_reg);
                printf("[DBG] %s\n", b);
                break;
            }
            case 42: /* +0xa8 GetRand */ {
                static u32 rng = 0x12345678u;
                u8 *p = G(A(0));
                for (u32 i = 0; i < A(1); i++) { rng = rng * 1103515245u + 12345u; p[i] = (u8)(rng >> 16); }
                break;
            }
            case 44: /* +0xb0 GetUpTimeMS */ r = now_ms; break;
            case 48: /* +0xc0 GETAPPINSTANCE */
                if (!g_pApp && g_ppApp) g_pApp = R32(g_ppApp);
                r = g_pApp; break;
            case 51: /* +0xcc strncmp */ r = (u32)strncmp(G(A(0)), G(A(1)), A(2)); break;
            case 55: /* +0xdc memcmp */ r = (u32)memcmp(G(A(0)), G(A(1)), A(2)); break;
            case 57: /* +0xe4 */
                printf("[HELPER +0xe4 (slot 57) lr=%06x r0=%08x r1=%08x r2=%08x r3=%08x]\n", lr - MOD_BASE, A(0), A(1), A(2), A(3));
                r = 0; break;
            case 79: /* +0x13c vsprintf(dst, fmt, va_list *ap) */ {
                char b[2048];
                va_p = R32(A(2));
                gfmt(b, G(A(1)), nx_mem);
                strcpy(G(A(0)), b);
                r = (u32)strlen(b);
                break;
            }
            default:
                printf("[UNIMPL HELPER slot=%d (+0x%x) lr=%06x r0=%08x r1=%08x r2=%08x r3=%08x]\n",
                    slot, slot * 4, lr - MOD_BASE, A(0), A(1), A(2), A(3));
                break;
        }
    } else if (if_id == IF_SHELL) {
        switch (slot) {
            case 0: /* AddRef */ r = 2; break;
            case 1: /* Release */ r = 1; break;
            case 2: /* CreateInstance(this, clsid, ppObj) */ {
                u32 clsid = A(1), pp = A(2), obj = 0;
                if (clsid == 0x01001001) obj = pIDisplay;
                else if (clsid == 0x01001002) obj = pIHeap;
                else if (clsid == 0x01001003) obj = pIFileMgr;
                else if (clsid == 0x0103d8ec) obj = pIEGL11;
                else if (clsid == 0x0106c411) obj = pIHID;
                else if (clsid == 0x01041207) obj = pISigFact;
                else if (clsid == 0x0102f681 || clsid == 0x01014bc4) obj = pIEGL;
                else if (clsid == 0x010127d4 || clsid == 0x01014bc3) obj = pIGL;
                else {
                    int id = find_or_add_iface(clsid);
                    obj = alloc_obj(id, 4);
                }
                printf("[IShell::CreateInstance clsid=0x%08x -> obj=%08x (lr=%06x)]\n", clsid, obj, lr - MOD_BASE);
                if (pp && G(pp)) W32(pp, obj);
                r = obj ? 0 : 1; /* SUCCESS = 0 */
                break;
            }
            case 4: /* GetDeviceInfo(this, AEEDeviceInfo *pi) */ {
                u8 *di = G(A(1));
                if (di) {
                    u16 sz = *(u16 *)(di + 44);
                    if (sz < 48 || sz > 128) sz = 64;
                    memset(di, 0, sz);
                    *(u16 *)(di + 0) = (u16)scrw;   /* cxScreen */
                    *(u16 *)(di + 2) = (u16)scrh;   /* cyScreen */
                    *(u16 *)(di + 8) = 16;          /* nColorDepth */
                    *(u32 *)(di + 20) = 0x70746272; /* dwLang */
                    *(u16 *)(di + 36) = (u16)scrw;  /* cxAltScreen */
                    *(u16 *)(di + 38) = (u16)scrh;  /* cyAltScreen */
                    *(u16 *)(di + 40) = 256;        /* wMaxPath */
                    *(u16 *)(di + 44) = sz;         /* wStructSize */
                }
                printf("[IShell::GetDeviceInfo -> %dx%d (lr=%06x)]\n", scrw, scrh, lr - MOD_BASE);
                break;
            }
            case 11: /* SetTimerEx(this, dwMSecs, AEECallback *pcb) */ {
                u32 ms = A(1), pcb = A(2);
                u32 pfn = pcb ? R32(pcb + 16) : 0;
                u32 puser = pcb ? R32(pcb + 20) : 0;
                printf("[IShell::SetTimerEx ms=%u pcb=%08x pfn=%06x user=%08x (lr=%06x)]\n",
                    ms, pcb, pfn - MOD_BASE, puser, lr - MOD_BASE);
                if (pfn) set_timer(ms, pfn, puser);
                r = 0;
                break;
            }
            case 12: /* CancelTimer */
                cancel_timer(A(1), A(2));
                r = 0; break;
            default:
                printf("[UNIMPL IShell slot=%d (+0x%x) lr=%06x r0=%08x r1=%08x r2=%08x r3=%08x]\n",
                    slot, slot * 4, lr - MOD_BASE, A(0), A(1), A(2), A(3));
                break;
        }
    } else if (if_id == IF_FILEMGR) {
        switch (slot) {
            case 0: r = 2; break;
            case 1: r = 1; break;
            case 2: /* OpenFile(this, pszFile, mode) */
                r = open_file(G(A(1)), A(2));
                break;
            default:
                printf("[UNIMPL IFileMgr slot=%d (+0x%x) lr=%06x r0=%08x r1=%08x r2=%08x r3=%08x]\n",
                    slot, slot * 4, lr - MOD_BASE, A(0), A(1), A(2), A(3));
                break;
        }
    } else if (if_id == IF_FILE) {
        int fid = (int)R32(A(0) + 12);
        GFile *gf = (fid > 0 && fid < 64) ? &gfiles[fid] : 0;
        switch (slot) {
            case 0: r = 2; break;
            case 1: /* Release */
                if (gf && gf->fp) { fclose(gf->fp); gf->fp = 0; }
                r = 0; break;
            case 3: /* Read(this, pBuffer, dwCount) */
                r = (gf && gf->fp) ? (u32)fread(G(A(1)), 1, A(2), gf->fp) : 0;
                break;
            case 5: /* Write(this, pBuffer, dwCount) */
                r = (gf && gf->fp) ? (u32)fwrite(G(A(1)), 1, A(2), gf->fp) : 0;
                break;
            case 6: /* GetInfo(this, FileInfo *pInfo) */
                if (gf && A(1)) {
                    u8 *fi = G(A(1));
                    memset(fi, 0, 76);
                    *(u32 *)(fi + 8) = gf->size;
                    r = 0;
                } else r = 1;
                break;
            case 7: /* Seek(this, FileSeekType seek, int32 position) */
                if (gf && gf->fp) {
                    if (A(1) == 2 && (s32)A(2) == 0) {
                        r = (u32)ftell(gf->fp);
                    } else {
                        int w = A(1) == 0 ? SEEK_SET : A(1) == 1 ? SEEK_END : SEEK_CUR;
                        r = fseek(gf->fp, (s32)A(2), w) == 0 ? 0 : 1;
                    }
                } else r = 1;
                break;
            default:
                printf("[UNIMPL IFile slot=%d (+0x%x) lr=%06x r0=%08x r1=%08x r2=%08x r3=%08x]\n",
                    slot, slot * 4, lr - MOD_BASE, A(0), A(1), A(2), A(3));
                break;
        }
    } else if (if_id == IF_DISPLAY) {
        switch (slot) {
            case 0: r = 2; break;
            case 1: r = 1; break;
            case 16: /* GetDeviceBitmap(this, IBitmap **ppIBitmap) */
                if (A(1) && G(A(1))) W32(A(1), pIBitmap);
                r = 0; break;
            default:
                r = 0; break;
        }
    } else if (if_id == IF_BITMAP) {
        switch (slot) {
            case 0: r = 2; break;
            case 1: r = 1; break;
            case 2: /* QueryInterface(this, iid, pp) */
                if (A(2) && G(A(2))) W32(A(2), pIBitmap);
                r = 0; break;
            default:
                printf("[UNIMPL IBitmap slot=%d (+0x%x) lr=%06x]\n", slot, slot * 4, lr - MOD_BASE);
                r = 0; break;
        }
    } else if (if_id == IF_EGL11) {
        switch (slot) {
            case 0: r = 2; break;
            case 1: r = 1; break;
            case 2: /* QueryInterface(this, iid, pp) */ {
                u32 iid = A(1), pp = A(2);
                u32 obj = (iid == 0x0103d8ee) ? pIEGL11 : (iid == 0x0103d8dd) ? pIGL : (iid == 0x0103d8ea) ? pIGL11 : pIEGL11;
                if (pp && G(pp)) W32(pp, obj);
                printf("[IEGL11::QI iid=0x%08x -> %08x]\n", iid, obj);
                r = 0; break;
            }
            case 3: /* eglGetError(this, *ret) */ if (A(1) && G(A(1))) W32(A(1), 0x3000); r = 0; break;
            case 4: /* eglGetDisplay(this, native, *ret) */ if (A(2) && G(A(2))) W32(A(2), 1); r = 0; break;
            case 5: /* eglInitialize(this, dpy, maj, min, *ret) */
                if (A(2) && G(A(2))) W32(A(2), 1);
                if (A(3) && G(A(3))) W32(A(3), 1);
                if (A(4) && G(A(4))) W32(A(4), 1);
                r = 0; break;
            case 6: /* eglTerminate(this, dpy, *ret) */ if (A(2) && G(A(2))) W32(A(2), 1); r = 0; break;
            case 9: /* eglChooseConfig(this, dpy, attr, cfgs, sz, num, *ret) */
                if (A(3) && G(A(3))) W32(A(3), 1);
                if (A(5) && G(A(5))) W32(A(5), 1);
                if (A(6) && G(A(6))) W32(A(6), 1);
                r = 0; break;
            case 11: /* eglCreateWindowSurface(this, dpy, cfg, win, attr, *ret) */
            case 13: /* eglCreatePbufferSurface(this, dpy, cfg, attr, *ret) */
                if (slot == 11 && A(5) && G(A(5))) W32(A(5), 1);
                if (slot == 13 && A(4) && G(A(4))) W32(A(4), 1);
                r = 0; break;
            case 14: /* eglDestroySurface(this, dpy, surf, *ret) */
                if (A(3) && G(A(3))) W32(A(3), 1); r = 0; break;
            case 16: /* eglCreateContext(this, dpy, cfg, share, attr, *ret) */
                if (A(5) && G(A(5))) W32(A(5), 1); r = 0; break;
            case 17: /* eglDestroyContext(this, dpy, ctx, *ret) */
                if (A(3) && G(A(3))) W32(A(3), 1); r = 0; break;
            case 18: /* eglMakeCurrent(this, dpy, draw, read, ctx, *ret) */
                if (A(5) && G(A(5))) W32(A(5), 1); r = 0; break;
            case 25: /* eglSwapBuffers(this, dpy, surf, *ret) */
                if (A(3) && G(A(3))) W32(A(3), 1);
                swap_count++;
                printf("[EGL11::SwapBuffers #%d draws=%ld tris=%ld pix=%ld]\n", swap_count, st_draws, st_tris, st_pix);
                if (swap_count == 1 || swap_count == 5 || swap_count == 15 || swap_count == 35 || swap_count == 60) {
                    char fn[64]; snprintf(fn, sizeof fn, "frame_%03d.ppm", swap_count);
                    gl_save(fn);
                    printf("  -> saved %s\n", fn);
                }
                st_draws = st_tris = st_pix = 0;
                r = 0; break;
            default:
                printf("[UNIMPL IEGL11 slot=%d (+0x%x) lr=%06x r1=%08x r2=%08x r3=%08x]\n",
                    slot, slot * 4, lr - MOD_BASE, A(1), A(2), A(3));
                r = 0; break;
        }
    } else if (if_id == IF_HID) {
        switch (slot) {
            case 0: r = 2; break;
            case 1: r = 1; break;
            case 3: /* OpenDevice(this, devId, ppDev) */
                if (A(2) && G(A(2))) W32(A(2), pIHIDDev);
                r = 0; break;
            case 6: /* RegisterForDeviceChange */ r = 0; break;
            case 7: /* EnumDevices(this, devType, pDevIDs, maxCount, pnCount) */
                if (A(2) && G(A(2))) W32(A(2), 1);
                if (A(4) && G(A(4))) W32(A(4), 1);
                r = 0; break;
            default:
                printf("[UNIMPL IHID slot=%d (+0x%x) lr=%06x]\n", slot, slot * 4, lr - MOD_BASE);
                r = 0; break;
        }
    } else if (if_id == IF_SIGFACT) {
        switch (slot) {
            case 0: r = 2; break;
            case 1: r = 1; break;
            case 3: /* CreateSignal(this, pfn, pUser, pSigCtl, ppSig) */ {
                u32 sig = alloc_obj(IF_SIG, 4);
                W32(sig + 12, A(1)); /* pfn */
                W32(sig + 16, A(2)); /* pUser */
                if (A(4) && G(A(4))) W32(A(4), sig);
                r = 0; break;
            }
            default: r = 0; break;
        }
    } else if (if_id == IF_SIG) {
        r = (slot == 0) ? 2 : (slot == 1) ? 1 : 0;
    } else if (if_id == IF_HIDDEV) {
        switch (slot) {
            case 0: r = 2; break;
            case 1: r = 1; break;
            case 8: /* RegisterForInputReport(this, pSig) */
                if (A(1) && G(A(1))) {
                    hid_sig_pfn = R32(A(1) + 12);
                    hid_sig_user = R32(A(1) + 16);
                    printf("[IHIDDevice::RegInputReport pfn=%06x user=%08x]\n", hid_sig_pfn - MOD_BASE, hid_sig_user);
                }
                r = 0; break;
            case 9: /* GetNextButtonEvent(this, ev) */
                if (hid_qh < hid_qt) {
                    HidEv e = hid_q[hid_qh++ & 63];
                    u32 ev = A(1);
                    if (ev && G(ev)) {
                        W32(ev + 0, 0);
                        W32(ev + 4, e.pressed);
                        W32(ev + 8, e.btn_id);
                    }
                    r = 0;
                } else {
                    r = 1; /* no more events */
                }
                break;
            case 11: /* GetDeviceInfo */
            case 12: /* GetCapabilities */
            case 14: /* RegisterForDeviceStatus */
                r = 0; break;
            default:
                printf("[UNIMPL IHIDDev slot=%d (+0x%x) lr=%06x]\n", slot, slot * 4, lr - MOD_BASE);
                r = 0; break;
        }
    } else if (if_id == IF_GL11) {
        if (slot == 0) r = 2;
        else if (slot == 1) r = 1;
        else if (slot == 65) { /* glGetError(this, *ret) */
            if (A(1) && G(A(1))) W32(A(1), 0);
            r = 0;
        } else if (slot == 67) { /* glGetString(this, name, *ret) */
            u32 ret = 0;
            gl_call("glGetString", gl_arg1, &ret);
            if (A(2) && G(A(2))) W32(A(2), ret);
            r = 0;
        } else {
            const char *gn = igl11_name(slot);
            if (gn) {
                static int dbg_gl = 0;
                if (swap_count == 0 && dbg_gl < 60 && (!strcmp(gn,"glDrawArrays") || !strcmp(gn,"glDrawElements") || !strcmp(gn,"glViewport") || !strcmp(gn,"glScissor") || !strcmp(gn,"glLoadMatrixx") || !strcmp(gn,"glMatrixMode") || !strcmp(gn,"glVertexPointer") || !strcmp(gn,"glTexImage2D") || !strcmp(gn,"glCompressedTexImage2D") || !strcmp(gn,"glEnableClientState"))) {
                    dbg_gl++;
                    printf("  [GL %s(%x, %x, %x, %x, %x)]\n", gn, gl_arg1(0), gl_arg1(1), gl_arg1(2), gl_arg1(3), gl_arg1(4));
                }
                u32 ret = 0;
                if (!gl_call(gn, gl_arg1, &ret))
                    printf("[GL UNHANDLED %s slot=%d]\n", gn, slot);
                r = 0;
            } else {
                printf("[UNIMPL IGL11 slot=%d (+0x%x) lr=%06x r1=%08x r2=%08x r3=%08x]\n",
                    slot, slot * 4, lr - MOD_BASE, A(1), A(2), A(3));
                r = 0;
            }
        }
    } else if (if_id == IF_EGL) {
        switch (slot) {
            case 0: r = 2; break;
            case 1: r = 1; break;
            case 3: /* eglGetError */ r = 0x3000; break;
            case 4: /* eglGetDisplay */ r = 1; break;
            case 5: /* eglInitialize(dpy, maj, min) */
                if (A(1) && G(A(1))) W32(A(1), 1);
                if (A(2) && G(A(2))) W32(A(2), 1);
                r = 1; break;
            case 6: /* eglTerminate */ r = 1; break;
            case 7: case 8: /* eglQueryString */ {
                static u32 es; if (!es) { es = 0x1FC08400u; strcpy(G(es), "1.1"); }
                r = es; break;
            }
            case 9: /* eglGetConfigs */
            case 10: /* eglChooseConfig(dpy, attr, configs, cfg_size, num_cfg) */
                if (A(2) && G(A(2))) W32(A(2), 1);
                if (A(4) && G(A(4))) W32(A(4), 1);
                r = 1; break;
            case 11: /* eglGetConfigAttrib */
                if (A(3) && G(A(3))) W32(A(3), 16);
                r = 1; break;
            case 12: /* eglCreateWindowSurface */
            case 13: /* eglCreatePixmapSurface */
            case 14: /* eglCreatePbufferSurface */
                r = 1; break;
            case 15: /* eglDestroySurface */ r = 1; break;
            case 16: /* eglQuerySurface(dpy, surf, attr, val) */
                if (A(3) && G(A(3))) W32(A(3), A(2) == 0x3057 ? (u32)scrw : A(2) == 0x3056 ? (u32)scrh : 0);
                r = 1; break;
            case 17: /* eglCreateContext */ r = 1; break;
            case 18: /* eglDestroyContext */ r = 1; break;
            case 19: /* eglMakeCurrent */ r = 1; break;
            case 20: case 21: case 22: case 24: case 25: r = 1; break;
            case 26: /* eglSwapBuffers */
                printf("[EGL::SwapBuffers draws=%ld tris=%ld pix=%ld]\n", st_draws, st_tris, st_pix);
                r = 1; break;
            default:
                printf("[UNIMPL IEGL slot=%d (+0x%x) lr=%06x r0=%08x r1=%08x r2=%08x]\n",
                    slot, slot * 4, lr - MOD_BASE, A(0), A(1), A(2));
                r = 1; break;
        }
        printf("[IEGL slot=%d lr=%06x -> %x]\n", slot, lr - MOD_BASE, r);
    } else if (if_id == IF_HEAP) {
        switch (slot) {
            case 0: r = 2; break;
            case 1: r = 1; break;
            case 6: /* CheckMemAvail(this, dwSize) */ r = 1; break;
            default:
                printf("[UNIMPL IHeap slot=%d (+0x%x) lr=%06x r0=%08x r1=%08x r2=%08x]\n",
                    slot, slot * 4, lr - MOD_BASE, A(0), A(1), A(2));
                break;
        }
    } else {
        const char *nm = (if_id < nifaces) ? ifaces[if_id].name : "?";
        if ((ifaces[if_id].clsid == 0x0100550a || ifaces[if_id].clsid == 0x01005501) && slot == 4 && A(1) == 1 && A(2) && G(A(2))) {
            u32 clsData = R32(A(2)), pData = R32(A(2) + 4), dwSize = R32(A(2) + 8);
            u8 *p = pData ? G(pData) : 0;
            if (p && dwSize >= 44 && p[0]=='R' && p[1]=='I' && p[2]=='F' && p[3]=='F') {
                u16 fmt = p[20]|(p[21]<<8), ch = p[22]|(p[23]<<8), ba = p[32]|(p[33]<<8), bps = p[34]|(p[35]<<8);
                u32 sr = p[24]|(p[25]<<8)|(p[26]<<16)|(p[27]<<24);
                (void)clsData;
                printf("[WAV sz=%u fmt=%u ch=%u sr=%u ba=%u bps=%u]\n", dwSize, fmt, ch, sr, ba, bps);
            } else {
                printf("[AUDIO clsid=%08x sz=%u hdr=%02x%02x%02x%02x]\n", ifaces[if_id].clsid, dwSize, p?p[0]:0, p?p[1]:0, p?p[2]:0, p?p[3]:0);
            }
        } else {
            printf("[UNIMPL %s slot=%d (+0x%x) lr=%06x r0=%08x r1=%08x r2=%08x r3=%08x]\n",
                nm, slot, slot * 4, lr - MOD_BASE, A(0), A(1), A(2), A(3));
        }
        if (slot == 0) r = 2;
        else if (slot == 1) r = 1;
    }

    wreg(0, r);
}

static bool on_badmem(uc_engine *u, uc_mem_type t, uint64_t a, int sz, int64_t v, void *d) {
    (void)u; (void)v; (void)d;
    fprintf(stderr, "BADMEM type=%d addr=%08lx sz=%d pc=%08x (off=%x) lr=%08x (off=%x)\n",
        t, (unsigned long)a, sz, reg(15), reg(15) - MOD_BASE, reg(14), reg(14) - MOD_BASE);
    return false;
}

static void on_errset(uc_engine *u, uint64_t addr, uint32_t sz, void *ud) {
    (void)u; (void)sz; (void)ud;
    u32 off = (u32)addr - MOD_BASE;
    printf("[TRACE pc=%06x r0=%08x r1=%08x r2=%08x lr=%06x]\n",
        off, reg(0), reg(1), reg(2), reg(14) - MOD_BASE);
    if (off == 0x65ca0 && G(reg(13) + 4)) {
        u32 buf = R32(reg(13) + 4);
        if (buf && G(buf)) {
            u8 *p = G(buf);
            printf("  buf=%08x bytes: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
                buf, p[0],p[1],p[2],p[3],p[4],p[5],p[6],p[7],p[8],p[9],p[10],p[11]);
        }
    }
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    setvbuf(stdout, NULL, _IONBF, 0);
    gm = calloc(1, GSIZE);
    if (!gm) { perror("calloc"); return 1; }

    if (uc_open(UC_ARCH_ARM, UC_MODE_ARM, &uc) != UC_ERR_OK) { fprintf(stderr, "uc_open failed\n"); return 1; }
    uc_mem_map_ptr(uc, GBASE, GSIZE, UC_PROT_ALL, gm);

    uc_hook h_svc, h_mem;
    uc_hook_add(uc, &h_svc, UC_HOOK_INTR, on_svc, NULL, 1, 0);
    uc_hook_add(uc, &h_mem, UC_HOOK_MEM_UNMAPPED | UC_HOOK_MEM_PROT, on_badmem, NULL, 1, 0);

    /* Setup BREW Helper & Core Interfaces */
    u32 helper_vtbl = make_vtbl(IF_HELPER, "AEEHelperFuncs", 0);
    make_vtbl(IF_SHELL, "IShell", 0);
    make_vtbl(IF_DISPLAY, "IDisplay", 0x01001001);
    make_vtbl(IF_FILEMGR, "IFileMgr", 0x01001003);
    make_vtbl(IF_FILE, "IFile", 0);
    make_vtbl(IF_EGL, "IEGL", 0x0102f681);
    make_vtbl(IF_GL, "IGL", 0x010127d4);
    make_vtbl(IF_BITMAP, "IBitmap", 0);
    make_vtbl(IF_HEAP, "IHeap", 0x01001002);
    make_vtbl(IF_EGL11, "IEGL11", 0x0103d8ec);
    make_vtbl(IF_GL11, "IGL11", 0x0103d8ea);
    make_vtbl(IF_HID, "IHID", 0x0106c411);
    make_vtbl(IF_HIDDEV, "IHIDDevice", 0);
    make_vtbl(IF_SIGFACT, "ISignalCBFactory", 0x01041207);
    make_vtbl(IF_SIG, "ISignal", 0);

    pIShell = alloc_obj(IF_SHELL, 4);
    pIDisplay = alloc_obj(IF_DISPLAY, 4);
    pIFileMgr = alloc_obj(IF_FILEMGR, 4);
    pIEGL = alloc_obj(IF_EGL, 4);
    pIGL = alloc_obj(IF_GL, 4);
    pIHeap = alloc_obj(IF_HEAP, 4);
    pIBitmap = alloc_obj(IF_BITMAP, 4);
    pIEGL11 = alloc_obj(IF_EGL11, 4);
    pIGL11 = alloc_obj(IF_GL11, 4);
    pIHID = alloc_obj(IF_HID, 4);
    pIHIDDev = alloc_obj(IF_HIDDEV, 4);
    pISigFact = alloc_obj(IF_SIGFACT, 4);

    /* Load bio4_brew.mod at MOD_BASE */
    char modpath[512];
    snprintf(modpath, sizeof modpath, "%s/bio4_brew.mod", data_dir);
    FILE *f = fopen(modpath, "rb");
    if (!f) { perror(modpath); return 1; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); rewind(f);
    if (fread(G(MOD_BASE), 1, sz, f) != (size_t)sz) { perror("fread"); return 1; }
    fclose(f);
    printf("Loaded bio4_brew.mod (%ld bytes) at %08x\n", sz, MOD_BASE);

    /* BREW puts helper pointer at MOD_BASE - 4 and MOD_BASE - 8! */
    W32(MOD_BASE - 8, 0);
    W32(MOD_BASE - 4, helper_vtbl);

    /* 1. Call AEEMod_Load(pIShell, ph, &pMod) */
    u32 ppMod = gmalloc(16);
    u32 res = call_guest(MOD_BASE, 3, pIShell, 0, ppMod);
    u32 pMod = R32(ppMod);
    printf("AEEMod_Load -> res=%u pMod=%08x\n", res, pMod);
    if (res != 0 || !pMod) return 1;

    /* 2. Call IModule::CreateInstance(pMod, pIShell, 0x0108af6c, &pApplet) */
    u32 mod_vtbl = R32(pMod);
    u32 fn_create = R32(mod_vtbl + 8);
    u32 ppApp = gmalloc(16);
    g_ppApp = ppApp;
    res = call_guest(fn_create, 4, pMod, pIShell, 0x0108af6cu, ppApp);
    u32 pApp = R32(ppApp);
    g_pApp = pApp;
    printf("IModule::CreateInstance -> res=%u pApp=%08x\n", res, pApp);
    if (res != 0 || !pApp) return 1;

    /* 3. Call IApplet::HandleEvent(pApp, EVT_APP_START=0, 0, 0) */
    u32 app_vtbl = R32(pApp);
    u32 fn_event = R32(app_vtbl + 8);
    printf("Calling EVT_APP_START (fn=%08x off=%x)...\n", fn_event, fn_event - MOD_BASE);
    res = call_guest(fn_event, 4, pApp, 0, 0, 0);
    printf("EVT_APP_START -> %u\n", res);
    {
        u32 tbl = R32(MOD_BASE + 0x2b9cc);
        printf("Button table at %08x (off=%x):\n", tbl, tbl - MOD_BASE);
        for (int i = 0; i < 40; i++) {
            u32 g = R32(tbl + i * 8), s = R32(tbl + i * 8 + 4);
            if (g || s != 0xffffffffu)
                printf("  [%2d] game=0x%08x  hid=0x%08x\n", i, g, s);
        }
    }

    /* 4. Run timer ticks + scripted Zeebo HID button presses to reach 3D gameplay! */
    u32 hid_held = 0;
    for (int f = 0; f < 460; f++) {
        u32 want_btn = 0;
        if (f == 180 || f == 205 || f == 235 || f == 265 || f == 295) want_btn = 0x0106C40Bu; /* Confirm */
        else if (f == 345 || f == 365 || f == 385) want_btn = 0x0106C403u; /* Start/Skip cutscene */
        else if (f == 410) want_btn = 0x0106C40Bu;
        if (want_btn) {
            hid_push(want_btn, 1);
            hid_held = want_btn;
        } else if (hid_held) {
            hid_push(hid_held, 0);
            hid_held = 0;
        }

        now_ms += 45;
        int fired = 0;
        for (int i = 0; i < 32; i++) {
            if (timers[i].active && now_ms >= timers[i].fire_ms) {
                u32 cb = timers[i].cb, usr = timers[i].user;
                timers[i].active = 0;
                call_guest(cb, 1, usr);
                fired++;
            }
        }
        if (swap_count == 360 || swap_count == 400 || swap_count == 440) {
            char fn[64]; snprintf(fn, sizeof fn, "live3d_%03d.ppm", swap_count);
            gl_save(fn);
            printf("  -> saved %s (f=%d)\n", fn, f);
        }
        if (!fired) { printf("No timers active at frame %d\n", f); break; }
    }

    return 0;
}
