/* Resident Evil 4 Zeebo Edition on S60 3rd Edition:
   DirectScreenAccess 320x240 landscape, native ARM BREW execution in worker thread,
   CMdaAudioOutputStream (22050 Hz WAV IMA-ADPCM SFX) + CMidiClientUtility (MIDI BGM). */
#include <eikstart.h>
#include <aknapp.h>
#include <akndoc.h>
#include <aknappui.h>
#include <aknutils.h>
#include <coecntrl.h>
#include <coemain.h>
#include <fbs.h>
#include <w32std.h>
#include <e32keys.h>
#include <e32std.h>
#include <hal.h>
#include <hal_data.h>
#include <f32file.h>
#include <mdaaudiooutputstream.h>
#include <mda/common/audio.h>
#include <midiclientutility.h>
#include "rt.h"

const TUid KUidRe4Z = { 0xE0A7B007 };
enum { FBW = 320, FBH = 240 };
#ifdef E6_VGA
enum { DISPW = 640, DISPH = 480 };
#else
enum { DISPW = 320, DISPH = 240 };
#endif
static u16 gFb[FBW * FBH];

/* Shared between UI thread and game thread */
static volatile TInt gKeys, gTap, gPause, gQuit, gDone, gFailed, gShowHud = 1, gSkip = 0, gFps, gMs;
static char gMsg[512];
static TRequestStatus *volatile gWait;
static TThreadId gUiId;

/* ---- Persistent Launcher Config & Key Remapping ---- */
enum { NUM_BIND = 11, NUM_CHEAT = 2, CFG_MAGIC = 0x52345A31 };
struct SConfig {
    TUint32 magic;
    TInt ver;
    TInt lightMode;
    TInt showHud;
    TInt frameSkip;
    TInt musicOn;
    TInt cheats;
    TInt key[NUM_BIND];
};
static SConfig gCfg;
static const TInt KCheatBits[NUM_CHEAT] = {
    CH_AMMO, CH_MONEY
};
static const char *const KCheatNames[NUM_CHEAT] = {
    "Infinite Ammo (99/999)",
    "Max Pesetas (999,999)"
};
static const TInt KDefKeys[NUM_BIND] = {
    EStdKeyUpArrow, EStdKeyDownArrow, EStdKeyLeftArrow, EStdKeyRightArrow,
    EStdKeyDevice3, EStdKeyDevice1, EStdKeyDevice0, EStdKeyHash,
    '7', '9', '1'
};
static const TInt KBindBits[NUM_BIND] = {
    K_UP, K_DOWN, K_LEFT, K_RIGHT,
    K_OK, K_BACK, K_AIM, K_KNIFE,
    K_INV, K_MAP, K_PAUSE
};
static const char *const KBindNames[NUM_BIND] = {
    "Move Up", "Move Down", "Move Left", "Move Right",
    "Action / Shoot", "Run / Back / Reload", "Aim Gun", "Aim Knife",
    "Inventory", "Map", "Pause / Skip"
};

static TBool HasVfp()
{
    static TInt cached = -1;
    if (cached < 0) cached = (User::SetFloatingPointMode(EFpModeRunFast) == KErrNone) ? 1 : 0;
    return cached != 0;
}
static void ResetKeys()
{
    for (TInt i = 0; i < NUM_BIND; i++) gCfg.key[i] = KDefKeys[i];
}
static void ResetConfig()
{
    TBool vfp = HasVfp();
    gCfg.magic = CFG_MAGIC;
    gCfg.ver = 4;
    gCfg.lightMode = vfp ? 0 : 2; /* Non-VFP (E63 369MHz): default ULTRA 160x120 3D */
    gCfg.showHud = 1;
    gCfg.frameSkip = vfp ? 0 : 1; /* Non-VFP: default adaptive frame skip ON */
    gCfg.musicOn = 1;
    gCfg.cheats = 0;
    ResetKeys();
}
static void FindCfgPath(RFs &aFs, TDes &aPath)
{
    static const TText *const dirs[3] = {
        (const TText *)L"E:\\data\\re4z\\",
        (const TText *)L"C:\\data\\re4z\\",
        (const TText *)L"F:\\data\\re4z\\"
    };
    RFile f;
    for (TInt i = 0; i < 3; i++) {
        TBuf<64> p; p.Copy(TPtrC(dirs[i])); p.Append(_L("bio4_brew.mod"));
        if (f.Open(aFs, p, EFileRead | EFileShareReadersOnly) == KErrNone) {
            f.Close();
            aPath.Copy(TPtrC(dirs[i])); aPath.Append(_L("config.dat"));
            return;
        }
    }
    aPath.Copy(_L("C:\\Data\\re4z_cfg.dat"));
}
static void LoadConfig(RFs &aFs)
{
    ResetConfig();
    TBuf<64> p; FindCfgPath(aFs, p);
    RFile f;
    if (f.Open(aFs, p, EFileRead | EFileShareReadersOnly) == KErrNone) {
        SConfig tmp;
        TPtr8 des((TUint8 *)&tmp, sizeof(tmp));
        if (f.Read(des) == KErrNone && des.Length() == (TInt)sizeof(tmp) && tmp.magic == CFG_MAGIC && (tmp.ver == 3 || tmp.ver == 4)) {
            TBool upgradeV3 = (tmp.ver == 3);
            gCfg = tmp;
            gCfg.ver = 4;
            if (upgradeV3 && !HasVfp()) {
                gCfg.lightMode = 2;
                gCfg.frameSkip = 1;
            }
        }
        f.Close();
    }
    if (gCfg.lightMode < 0 || gCfg.lightMode > 2) gCfg.lightMode = 0;
    gShowHud = gCfg.showHud ? 1 : 0;
    gSkip = gCfg.frameSkip ? 1 : 0;
    gl_low = gCfg.lightMode;
    gCfg.cheats &= (CH_AMMO | CH_MONEY);
    rt_cheats = gCfg.cheats;
}
static void SaveConfig(RFs &aFs)
{
    TBuf<64> p; FindCfgPath(aFs, p);
    RFile f;
    if (f.Replace(aFs, p, EFileWrite) == KErrNone) {
        TPtrC8 des((const TUint8 *)&gCfg, sizeof(gCfg));
        f.Write(des);
        f.Close();
    }
    gShowHud = gCfg.showHud ? 1 : 0;
    gSkip = gCfg.frameSkip ? 1 : 0;
    gl_low = gCfg.lightMode;
    rt_cheats = gCfg.cheats;
}
static void KeyName(TInt sc, TDes &aOut)
{
    switch (sc) {
        case EStdKeyUpArrow:     aOut.Copy(_L("D-Pad Up")); return;
        case EStdKeyDownArrow:   aOut.Copy(_L("D-Pad Down")); return;
        case EStdKeyLeftArrow:   aOut.Copy(_L("D-Pad Left")); return;
        case EStdKeyRightArrow:  aOut.Copy(_L("D-Pad Right")); return;
        case EStdKeyDevice3:     aOut.Copy(_L("OK / Center")); return;
        case EStdKeyDevice0:     aOut.Copy(_L("Left Soft")); return;
        case EStdKeyDevice1:     aOut.Copy(_L("Right Soft")); return;
        case EStdKeyYes:         aOut.Copy(_L("Call (Green)")); return;
        case EStdKeyBackspace:   aOut.Copy(_L("C / Back")); return;
        case EStdKeyEnter:       aOut.Copy(_L("Enter")); return;
        case EStdKeySpace:       aOut.Copy(_L("Space")); return;
        case EStdKeyHash:        aOut.Copy(_L("#")); return;
        case EStdKeyNkpAsterisk: aOut.Copy(_L("*")); return;
        case EStdKeyLeftShift:   aOut.Copy(_L("L-Shift")); return;
        case EStdKeyRightShift:  aOut.Copy(_L("R-Shift")); return;
        case EStdKeyLeftFunc:    aOut.Copy(_L("Fn")); return;
        case EStdKeyIncVolume:   aOut.Copy(_L("Vol +")); return;
        case EStdKeyDecVolume:   aOut.Copy(_L("Vol -")); return;
        default: break;
    }
    if ((sc >= '0' && sc <= '9') || (sc >= 'A' && sc <= 'Z') || sc == '*' || sc == '#') {
        aOut.Zero(); aOut.Append((TChar)sc);
        return;
    }
    aOut.Format(_L("Key %d"), sc);
}

/* ---- Game thread platform implementation ---- */
static RFs gFs;
static RFile gLog;
static TBool gLogOpen;
static TInt gLogErr;
static char gDir[48];
static RChunk gCode, gCore;
static TInt gCoreUsed;
static TUint8 *gStackTop;

extern "C" void p_log(const char *s)
{
    if (!gLogOpen) return;
    TPtrC8 p((const TUint8 *)s);
    gLog.Write(p);
    gLog.Write(_L8("\r\n"));
    gLog.Flush();
}

static void Notify()
{
    TRequestStatus *s = gWait;
    if (!s) return;
    gWait = 0;
    RThread t;
    if (t.Open(gUiId) == KErrNone) { t.RequestComplete(s, KErrNone); t.Close(); }
}

extern "C" void p_fatal(const char *s)
{
    p_log(s);
    TInt i;
    for (i = 0; s[i] && i < 500; i++) gMsg[i] = s[i];
    gMsg[i] = 0;
    gFailed = 1;
    Notify();
    gDone = 1;
    for (;;) User::After(1000000);
}

static void Exc(TExcType aType)
{
    static TInt again;
    if (again++) User::Exit(1);
    TUint32 here[1];
    TUint32 *p = here;
    TUint32 base = gCode.Handle() ? (TUint32)gCode.Base() : 0;
    TUint32 size = gCode.Handle() ? (TUint32)gCode.Size() : 0;
    char b[120];
    rt_fmt(b, "EXCEPTION %d, mod base %x, stack %x", (int)aType, base ? base + 0x1000 : 0, (u32)p);
    p_log(b);
    if (base && size) {
        for (TInt n = 0; n < 32 && (TUint8 *)p < gStackTop; p++) {
            if (*p - base < size) { rt_fmt(b, "  +%x", *p - base - 0x1000); p_log(b); n++; }
        }
    }
    rt_fmt(b, "RE4 Zeebo crashed (exc %d). Check log.txt", (int)aType);
    p_fatal(b);
}

static TInt Name(const char *path, TDes &aOut)
{
    TInt i;
    for (i = 0; path[i]; i++) {
        if (i >= aOut.MaxLength()) return KErrBadName;
        aOut.SetLength(i + 1);
        aOut[i] = path[i] == '/' ? '\\' : path[i];
    }
    return KErrNone;
}

extern "C" void *p_open(const char *path, int mode)
{
    TBuf<256> n;
    if (Name(path, n)) return 0;
    RFile *f = new RFile;
    if (!f) return 0;
    TInt r = mode == 2 ? f->Replace(gFs, n, EFileWrite)
           : f->Open(gFs, n, mode ? EFileWrite : EFileRead | EFileShareReadersOnly);
    if (r) { delete f; return 0; }
    return f;
}
extern "C" int p_read(void *h, int pos, void *d, int n) { TPtr8 p((TUint8 *)d, n); return ((RFile *)h)->Read(pos, p, n) ? -1 : p.Length(); }
extern "C" int p_write(void *h, int pos, const void *d, int n) { TPtrC8 p((const TUint8 *)d, n); return ((RFile *)h)->Write(pos, p, n) ? -1 : n; }
extern "C" int p_size(void *h) { TInt n = 0; ((RFile *)h)->Size(n); return n; }
extern "C" void p_close(void *h) { ((RFile *)h)->Close(); delete (RFile *)h; }
extern "C" void p_remove(const char *path) { TBuf<256> n; if (!Name(path, n)) gFs.Delete(n); }
extern "C" void p_mkdir(const char *path)
{
    TBuf<256> n;
    if (!Name(path, n)) {
        if (n.Length() > 0 && n[n.Length() - 1] != '\\' && n.Length() < 255) n.Append('\\');
        gFs.MkDirAll(n);
    }
}

extern "C" u32 p_us(void)
{
    static TInt freq = 0;
    static TUint32 last;
    static TUint64 acc;
    TUint32 now = User::FastCounter();
    if (!freq) {
        if (HAL::Get(HALData::EFastCounterFrequency, freq) || freq <= 0) freq = 1000;
        last = now;
    }
    acc += now - last;
    last = now;
    return (u32)(acc * 1000000 / (TUint)freq);
}

extern "C" void *p_code(u32 size)
{
    TInt r = gCode.CreateLocalCode((TInt)size, (TInt)size, EOwnerProcess);
    if (r) { char b[64]; rt_fmt(b, "CreateLocalCode: err %d", (int)r); p_log(b); return 0; }
    return gCode.Base();
}
extern "C" void p_sync(void *a, u32 n) { User::IMB_Range(a, (TUint8 *)a + n); }

extern "C" void *p_core(u32 n)
{
    if (!gCore.Handle()) {
        TInt m, e = KErrNoMemory;
        for (m = 0x4000000; m >= 0x1000000; m -= 0x800000) {
            e = gCore.CreateLocal(0x1000, m, EOwnerProcess);
            if (!e) break;
        }
        char b[64]; rt_fmt(b, "data chunk: max %u KB, err %d", (u32)m >> 10, (int)e); p_log(b);
        if (e) return 0;
    }
    TInt r = gCore.Adjust(gCoreUsed + (TInt)n);
    if (r) { char b[64]; rt_fmt(b, "chunk adjust %u KB: err %d", (gCoreUsed + n) >> 10, (int)r); p_log(b); return 0; }
    void *p = gCore.Base() + gCoreUsed;
    gCoreUsed += (TInt)n;
    return p;
}

/* ---- Tiny FPS/ms HUD overlay ---- */
static void NumBmp(TUint8 *d, TInt pitch, TInt x, TInt y, TUint v)
{
    static const u16 f[10] = { 0x7b6f, 0x2492, 0x73e7, 0x79e7, 0x49ed, 0x79cf, 0x7bcf, 0x4927, 0x7bef, 0x79ef };
    TUint d3[3]; d3[0] = v / 100 % 10; d3[1] = v / 10 % 10; d3[2] = v % 10;
    for (TInt j = 0; j < 7; j++) { u16 *r = (u16 *)(d + (y + j) * pitch) + x; for (TInt i = 0; i < 14; i++) r[i] = 0; }
    for (TInt k = v >= 100 ? 0 : 1; k < 3; k++)
        for (TInt j = 0; j < 5; j++) {
            u16 *r = (u16 *)(d + (y + 1 + j) * pitch) + x + 1 + k * 4;
            for (TInt i = 0; i < 3; i++) if (f[d3[k]] >> (j * 3 + i) & 1) r[i] = 0x07e0;
        }
}

static void Info(const char *what, HALData::TAttribute a)
{
    TInt v = -1; char b[80]; HAL::Get(a, v); rt_fmt(b, "%s %d", what, (int)v); p_log(b);
}

static void Run()
{
    static const char *dirs[5] = { "e:/data/re4z", "c:/data/re4z", "f:/data/re4z", "e:/re4z", "e:/data/rezeebo" };
    TInt i, r; char b[320]; TBuf<80> n; RFile f;
    if (gFs.Connect()) return;
    for (i = 0; i < 5; i++) {
        rt_fmt(b, "%s/bio4_brew.mod", dirs[i]); Name(b, n);
        if (f.Open(gFs, n, EFileRead | EFileShareReadersOnly) == KErrNone) { f.Close(); break; }
    }
    if (i == 5) { p_fatal("Game data not found. Copy folder re4z (bio4_brew.mod + *.h2z) to E:\\data\\re4z"); return; }
    rt_fmt(gDir, "%s", dirs[i]);
    rt_fmt(b, "%s/log.txt", gDir); Name(b, n);
    r = gLog.Replace(gFs, n, EFileWrite | EFileShareAny);
    if (r) r = gLog.Replace(gFs, _L("C:\\Data\\re4z_log.txt"), EFileWrite | EFileShareAny);
    gLogOpen = r == KErrNone; gLogErr = r;
    p_log("RE4 Zeebo S60v3 port v1.0");
    Info("machine", HALData::EMachineUid);
    Info("cpu khz", HALData::ECPUSpeed);
    Info("ram free", HALData::EMemoryRAMFree);
    Info("counter", HALData::EFastCounterFrequency);
    User::SetExceptionHandler(Exc, KExceptionAbort | KExceptionKill | KExceptionUserInterrupt | KExceptionFpe | KExceptionFault | KExceptionInteger | KExceptionDebug);
    r = User::SetFloatingPointMode(EFpModeRunFast);
    rt_vfp = (r == KErrNone) ? 1 : 0;
    rt_fmt(b, "float unit: %d (%s)", (int)r, rt_vfp ? "VFP2" : "soft-float"); p_log(b);

    r = rt_init(gDir, gFb, FBW, FBH);
    if (r) { rt_fmt(b, "rt_init failed (%d), see log.txt", (int)r); p_fatal(b); return; }

    u32 t0 = p_us(), tl = t0, g0 = 0, worst = 0, wait = 0;
    TInt frames = 0, shown = 0, fps = 0, ms = 0, total = 0, skip = gSkip, run = 0, late = 0;
    gl_low = gCfg.lightMode;
    gShowHud = gCfg.showHud ? 1 : 0;
    TInt tick = 1000; HAL::Get(HALData::ENanoTickPeriod, tick);
    TUint next = User::NTickCount();

    while (!gQuit) {
        if (gPause) {
            while (gPause && !gQuit) User::After(100000);
            if (gQuit) break;
            tl = p_us(); g0 = rt_glus; frames = shown = 0; worst = wait = 0; next = User::NTickCount();
        }
        if (gTap & K_INFO)  { gTap &= ~K_INFO;  gShowHud = !gShowHud; }
        if (gTap & K_SKIP)  { gTap &= ~K_SKIP;  skip = !skip; p_log(skip ? "frame skip on" : "frame skip off"); }
        if (gTap & K_LIGHT) { gTap &= ~K_LIGHT; gl_low = (gl_low + 1) % 3; p_log(gl_low == 2 ? "light mode ultra" : gl_low ? "light mode half" : "light mode off"); }

        gl_skip = skip && late && run < (rt_vfp ? 1 : 2);
        run = gl_skip ? run + 1 : 0;

        u32 a = p_us();
        rt_set_keys((u32)(gKeys & 0xFFFF));
        int swapped = rt_frame();
        if (rt_exit) { p_log("in-game exit requested"); gQuit = 1; Notify(); break; }
        total++;
        if (swapped && !gl_skip) { Notify(); shown++; }
        u32 d = p_us() - a;
        if (d > worst) worst = d;
        frames++;
        if (d > 1000000 || total <= 3) { rt_fmt(b, "frame %d took %u ms (swap=%d)", (int)total, d / 1000, swapped); p_log(b); }

        next += 45000 / tick;
        TInt w = (TInt)(next - User::NTickCount());
        late = 0;
        if (w > 0) { u32 q = p_us(); User::AfterHighRes(w * tick); wait += p_us() - q; }
        else { if (w * tick < -25000) late = 1; if (w * tick < -150000) next = User::NTickCount(); }

        u32 now = p_us();
        if (frames == 64) {
            u32 e = now - tl; char s[160];
            fps = (TInt)((u32)shown * 1000000u / (e ? e : 1));
            ms = (TInt)((e - wait) / 64000);
            gFps = fps; gMs = ms;
            rt_stats(s);
            rt_fmt(b, "t=%u shown %d fps, game %u fps, busy %d ms (3D %u) worst %u; %s",
                (now - t0) / 1000000, fps, 64000000u / (e ? e : 1), ms, (rt_glus - g0) / 64000, worst / 1000, s);
            p_log(b);
            tl = p_us(); g0 = rt_glus; frames = shown = 0; worst = wait = 0;
        }
    }
    p_log("end");
}

static TInt Game(TAny *)
{
    CTrapCleanup *c = CTrapCleanup::New();
    TThreadStackInfo si;
    if (RThread().StackInfo(si) == KErrNone) gStackTop = (TUint8 *)si.iBase;
    Run();
    if (gLogOpen) gLog.Close();
    gFs.Close();
    delete c;
    gDone = 1;
    return 0;
}

/* ---- Audio on UI thread: WAV SFX (CMdaAudioOutputStream) + MIDI BGM (CMidiClientUtility) ---- */
static TUint8 gMidiCopy[65536];
class CReAudio : public CBase, public MMdaAudioOutputStreamCallback, public MMidiClientUtilityObserver
{
public:
    enum { KBufs = 3, KFrames = 512 };
    CReAudio() : iStream(0), iMidi(0), iState(EIdle), iRetry(0), iVolPct(80), iMidiVol(80), iMidiLoop(1), iMidiWantPlay(EFalse), iMidiOpening(EFalse), iWantResume(EFalse) {}
    ~CReAudio()
    {
        Stop();
        delete iStream;
        CloseMidi();
        snd_shutdown();
    }
    void Start()
    {
        if (iState == EIdle) {
            if (!iStream) { TRAPD(e, iStream = CMdaAudioOutputStream::NewL(*this, EMdaPriorityNormal, EMdaPriorityPreferenceTime)); if (e) return; }
            iSettings.Query();
            iSettings.iSampleRate = TMdaAudioDataSettings::ESampleRate22050Hz;
            iSettings.iChannels = TMdaAudioDataSettings::EChannelsStereo;
            iSettings.iFlags = TMdaAudioDataSettings::ENoNetworkRouting;
            iState = EOpening;
            iStream->Open(&iSettings);
        }
    }
    void Stop()
    {
        if (iStream && iState != EIdle) { iState = EStopping; iStream->Stop(); }
        CloseMidi();
    }
    void Poll()
    {
        if (iState == EIdle && iRetry > 0 && --iRetry == 0) Start();
        const u8 *md = 0; u32 msz = 0; int mloop = 1, mvol = 80;
        int cmd = snd_midi_poll(&md, &msz, &mloop, &mvol);
        if (cmd) {
            if (cmd == 1 && md && msz > 0 && msz <= sizeof(gMidiCopy)) {
                if (!gCfg.musicOn) { CloseMidi(); return; }
                CloseMidi();
                Mem::Copy(gMidiCopy, md, (TInt)msz);
                iMidiDes.Set(gMidiCopy, (TInt)msz);
                iMidiLoop = mloop;
                iMidiVol = mvol;
                TRAPD(e, iMidi = CMidiClientUtility::NewL(*this, EMdaPriorityNormal, EMdaPriorityPreferenceQuality));
                if (!e && iMidi) {
                    iMidiWantPlay = ETrue;
                    iMidiOpening = ETrue;
                    iMidi->OpenDes(iMidiDes);
                }
            } else if (cmd == 2) {
                CloseMidi();
            } else if (cmd == 3) {
                iMidiVol = mvol;
                ApplyMidiVol();
            }
        }
    }
    void Resume() { iWantResume = ETrue; iRetry = 5; if (iState == EIdle) Poll(); }
    void AdjVol(TInt d)
    {
        iVolPct += d; if (iVolPct < 0) iVolPct = 0; if (iVolPct > 100) iVolPct = 100;
        if (iStream && iState == EPlaying) iStream->SetVolume(iStream->MaxVolume() * iVolPct / 100);
        ApplyMidiVol();
    }
    /* MMdaAudioOutputStreamCallback */
    void MaoscOpenComplete(TInt aError)
    {
        if (aError) { iState = EIdle; iRetry = 60; return; }
        TRAP_IGNORE(iStream->SetAudioPropertiesL(TMdaAudioDataSettings::ESampleRate22050Hz, TMdaAudioDataSettings::EChannelsStereo));
        iStream->SetVolume(iStream->MaxVolume() * iVolPct / 100);
        iState = EPlaying;
        for (TInt i = 0; i < KBufs; i++) Feed(i);
    }
    void MaoscBufferCopied(TInt aError, const TDesC8 &aBuffer)
    {
        if (aError || iState != EPlaying) return;
        for (TInt i = 0; i < KBufs; i++) if (aBuffer.Ptr() == (const TUint8 *)iBuf[i]) { Feed(i); return; }
    }
    void MaoscPlayComplete(TInt aError) { (void)aError; if (iState == EPlaying || iWantResume) iRetry = 15; iWantResume = EFalse; iState = EIdle; }
    /* MMidiClientUtilityObserver */
    void MmcuoStateChanged(TMidiState aOldState, TMidiState aNewState, const TTimeIntervalMicroSeconds &, TInt aError)
    {
        if (aError) { iMidiWantPlay = EFalse; iMidiOpening = EFalse; return; }
        if (iMidiOpening && (aNewState == EOpenDisengaged || aNewState == EOpenEngaged) && iMidiWantPlay && iMidi) {
            iMidiOpening = EFalse;
            iMidiWantPlay = EFalse;
            ApplyMidiVol();
            iMidi->Play();
        } else if (!iMidiOpening && aOldState == EOpenPlaying && (aNewState == EOpenEngaged || aNewState == EOpenDisengaged) && iMidiLoop && iMidi) {
            iMidi->Play();
        }
    }
    void MmcuoTempoChanged(TInt) {}
    void MmcuoVolumeChanged(TInt, TReal32) {}
    void MmcuoMuteChanged(TInt, TBool) {}
    void MmcuoSyncUpdate(const TTimeIntervalMicroSeconds &, TInt64) {}
    void MmcuoMetaDataEntryFound(const TInt, const TTimeIntervalMicroSeconds &) {}
    void MmcuoMipMessageReceived(const RArray<TMipMessageEntry> &) {}
    void MmcuoPolyphonyChanged(TInt) {}
    void MmcuoInstrumentChanged(TInt, TInt, TInt) {}
private:
    void CloseMidi()
    {
        iMidiWantPlay = EFalse;
        iMidiOpening = EFalse;
        if (iMidi) {
            TMidiState st = iMidi->State();
            if (st == EOpenPlaying) iMidi->Stop(TTimeIntervalMicroSeconds(0));
            if (st != EClosedDisengaged) iMidi->Close();
            delete iMidi;
            iMidi = 0;
        }
    }
    void ApplyMidiVol()
    {
        if (!iMidi || iMidiOpening) return;
        TMidiState st = iMidi->State();
        if (st != EOpenDisengaged && st != EOpenEngaged && st != EOpenPlaying) return;
        TInt mv = 0;
        TRAP_IGNORE(mv = iMidi->MaxVolumeL());
        if (mv > 0) {
            TInt v = mv * iVolPct / 100 * iMidiVol / 100;
            TRAP_IGNORE(iMidi->SetVolumeL(v));
        }
    }
    void Feed(TInt i)
    {
        snd_mix(iBuf[i], KFrames);
        iDes[i].Set((const TUint8 *)iBuf[i], KFrames * 4);
        TRAP_IGNORE(iStream->WriteL(iDes[i]));
    }
    enum { EIdle, EOpening, EPlaying, EStopping };
    CMdaAudioOutputStream *iStream;
    CMidiClientUtility *iMidi;
    TMdaAudioDataSettings iSettings;
    TInt16 iBuf[KBufs][KFrames * 2];
    TPtrC8 iDes[KBufs];
    TPtrC8 iMidiDes;
    TInt iState, iRetry, iVolPct, iMidiVol, iMidiLoop;
    TBool iMidiWantPlay, iMidiOpening, iWantResume;
};

/* ---- Display, Launcher & Key Handling ---- */
class CReView : public CCoeControl, public MDirectScreenAccess
{
    class CDone : public CActive {
    public:
        CDone(CReView &v) : CActive(EPriorityStandard), iV(v) { CActiveScheduler::Add(this); }
        ~CDone() { Cancel(); }
        void Arm() { iStatus = KRequestPending; SetActive(); gWait = &iStatus; }
        void RunL() {
            if (rt_exit) { iV.ExitNowL(); return; }
            Arm();
            iV.Show();
        }
        void DoCancel() { TRequestStatus *s = &iStatus; if (gWait) { gWait = 0; User::RequestComplete(s, KErrCancel); } }
        CReView &iV;
    };
public:
    enum TScreen { EMenu, EKeys, ECheats, EGame };
    void ConstructL(const TRect &)
    {
        CreateWindowL();
        SetExtentToWholeScreen();
        iBitmap = new (ELeave) CFbsBitmap;
        User::LeaveIfError(iBitmap->Create(TSize(DISPW, DISPH), EColor64K));
        iScreen = EMenu;
        iSel = 0; iKeySel = 0; iKeyScroll = 0; iCheatSel = 0; iCapture = EFalse;
        LoadConfig(iCoeEnv->FsSession());
        ActivateL();
    }
    void StartGameL()
    {
        if (iScreen == EGame) return;
        SaveConfig(iCoeEnv->FsSession());
        iScreen = EGame;
        TRAPD(e, iDsa = CDirectScreenAccess::NewL(iCoeEnv->WsSession(), *iCoeEnv->ScreenDevice(), Window(), *this));
        if (!e) StartDsa(); else iDsa = 0;
        iAudio = new (ELeave) CReAudio;
        iAudio->Start();
        gUiId = RThread().Id();
        iDone = new (ELeave) CDone(*this);
        iDone->Arm();
        TInt r = KErrNone;
        for (TInt k = 0x10000; k >= 0x8000; k -= 0x4000) {
            r = iThread.Create(_L("re4zgame"), Game, k, NULL, NULL);
            if (r != KErrTooBig) break;
        }
        if (r) { rt_fmt(gMsg, "Cannot start game thread: err %d", (int)r); gFailed = 1; DrawNow(); return; }
        iThread.SetPriority(EPriorityLess);
        iThread.Resume();
        iOn = ETrue;
        DrawNow();
    }
    ~CReView()
    {
        gQuit = 1; gPause = 0;
        if (iAudio) iAudio->Stop();
        for (TInt i = 0; iOn && i < 100 && !gDone; i++) User::After(20000);
        if (iOn) { if (!gDone) iThread.Kill(0); iThread.Close(); }
        delete iAudio; delete iDone;
        if (iDsa) { iDsa->Cancel(); delete iDsa; }
        delete iBitmap;
    }
    TBool InGame() const { return iScreen == EGame; }
    void PauseAudio() { if (iAudio) iAudio->Stop(); }
    void ResumeAudio() { if (iAudio) iAudio->Resume(); }
    void StartDsa() { if (!iDsa) return; TRAPD(e, iDsa->StartL()); iDsaOn = e == KErrNone; }
    void AbortNow(RDirectScreenAccess::TTerminationReasons) { iDsaOn = EFalse; }
    void Restart(RDirectScreenAccess::TTerminationReasons) { StartDsa(); }
    void ExitNowL()
    {
        gQuit = 1; gPause = 0;
        if (iAudio) iAudio->Stop();
        static_cast<CEikAppUi *>(iCoeEnv->AppUi())->HandleCommandL(EEikCmdExit);
    }
    void Show()
    {
        if (iScreen != EGame) return;
        if (rt_exit) { ExitNowL(); return; }
        if (iAudio) iAudio->Poll();
        if (gFailed) { DrawNow(); return; }
        iBitmap->LockHeap();
        TUint8 *d = (TUint8 *)iBitmap->DataAddress();
        TInt p = CFbsBitmap::ScanLineLength(DISPW, EColor64K);
#ifdef E6_VGA
        /* Fast 2x RGB565 upscale: 320x240 -> 640x480 fullscreen for Nokia E6 */
        if (gShowHud) {
            NumBmp((TUint8 *)gFb, FBW * 2, 2, 2, (TUint)gFps);
            NumBmp((TUint8 *)gFb, FBW * 2, 20, 2, (TUint)gMs);
            if (!gLogOpen && gLogErr) NumBmp((TUint8 *)gFb, FBW * 2, 38, 2, (TUint)(-gLogErr));
        }
        for (TInt y = 0; y < FBH; y++) {
            const u16 *src = gFb + y * FBW;
            TUint32 *r0 = (TUint32 *)(d + (y * 2) * p);
            TUint32 *r1 = (TUint32 *)(d + (y * 2 + 1) * p);
            for (TInt x = 0; x < FBW; x++) {
                TUint32 c = src[x];
                c |= c << 16;
                r0[x] = c;
                r1[x] = c;
            }
        }
#else
        /* Native 1:1 320x240 RGB565 copy */
        if (p == FBW * 2) Mem::Copy(d, gFb, FBW * FBH * 2);
        else for (TInt y = 0; y < FBH; y++) Mem::Copy(d + y * p, gFb + y * FBW, FBW * 2);
        if (gShowHud) {
            NumBmp(d, p, 2, 2, (TUint)gFps);
            NumBmp(d, p, 20, 2, (TUint)gMs);
            if (!gLogOpen && gLogErr) NumBmp(d, p, 38, 2, (TUint)(-gLogErr));
        }
#endif
        iBitmap->UnlockHeap();
        TRect r = Rect();
        TPoint o = PositionRelativeToScreen(), at(o.iX + (r.Width() - DISPW) / 2, o.iY + (r.Height() - DISPH) / 2);
        RRegion *g = iDsaOn ? iDsa->DrawingRegion() : 0;
        if (g && g->Count() == 1 && g->RectangleList()[0].Contains(at) && g->RectangleList()[0].Contains(at + TPoint(DISPW - 1, DISPH - 1))) {
            iDsa->Gc()->BitBlt(at, iBitmap);
            iDsa->ScreenDevice()->Update();
        } else if (!gPause) DrawNow();
        User::ResetInactivityTime();
    }
    void DrawGradientBar(CWindowGc &gc, TInt w, TInt h) const
    {
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        for (TInt y = 0; y < h; y += 2) {
            TInt r = 104 - (y * 78) / h;
            TInt g = 10 + (y * 2) / h;
            TInt b = 14 + (y * 6) / h;
            gc.SetBrushColor(TRgb(r, g, b));
            gc.DrawRect(TRect(0, y, w, y + 2));
        }
        gc.SetBrushColor(TRgb(200, 34, 38));
        gc.DrawRect(TRect(0, h - 2, w, h));
    }
    static TInt Baseline(const TRect &box, const CFont *f)
    {
        return (box.Height() + f->AscentInPixels() - f->DescentInPixels()) / 2;
    }
    void DrawPill(CWindowGc &gc, const CFont *f, TInt x, TInt pw, const TRect &row, TBool on) const
    {
        TRect box(x, row.iTl.iY + 2, x + pw, row.iBr.iY - 2);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetBrushColor(on ? TRgb(20, 96, 48) : TRgb(38, 38, 46));
        gc.SetPenColor(on ? TRgb(72, 210, 118) : TRgb(85, 85, 98));
        gc.DrawRoundRect(box, TSize(5, 5));
        gc.UseFont(f);
        gc.SetPenColor(on ? TRgb(185, 255, 205) : TRgb(165, 165, 178));
        gc.SetBrushStyle(CGraphicsContext::ENullBrush);
        gc.DrawText(on ? _L("ON") : _L("OFF"), box, Baseline(box, f), CGraphicsContext::ECenter);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    }
    void DrawModePill(CWindowGc &gc, const CFont *f, TInt x, TInt pw, const TRect &row, TInt mode) const
    {
        TRect box(x, row.iTl.iY + 2, x + pw, row.iBr.iY - 2);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        if (mode == 2)      { gc.SetBrushColor(TRgb(20, 96, 48)); gc.SetPenColor(TRgb(72, 225, 128)); }
        else if (mode == 1) { gc.SetBrushColor(TRgb(105, 70, 18)); gc.SetPenColor(TRgb(235, 175, 60)); }
        else                { gc.SetBrushColor(TRgb(38, 38, 46)); gc.SetPenColor(TRgb(85, 85, 98)); }
        gc.DrawRoundRect(box, TSize(5, 5));
        gc.UseFont(f);
        gc.SetPenColor(mode == 2 ? TRgb(185, 255, 205) : mode == 1 ? TRgb(255, 232, 165) : TRgb(165, 165, 178));
        gc.SetBrushStyle(CGraphicsContext::ENullBrush);
        gc.DrawText(mode == 2 ? _L("ULTRA") : mode == 1 ? _L("HALF") : _L("OFF"), box, Baseline(box, f), CGraphicsContext::ECenter);
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    }
    void DrawMenu(CWindowGc &gc, const TRect &r) const
    {
        const CFont *fTitle = AknLayoutUtils::FontFromId(EAknLogicalFontTitleFont, iCoeEnv->NormalFont());
        const CFont *fItem  = AknLayoutUtils::FontFromId(EAknLogicalFontPrimarySmallFont, iCoeEnv->NormalFont());
        const CFont *fSmall = AknLayoutUtils::FontFromId(EAknLogicalFontSecondaryFont, iCoeEnv->NormalFont());
        TInt w = r.Width(), h = r.Height();
        TBool vga = (w >= 600);
        TInt hdrH = vga ? 64 : 46, ftrH = vga ? 26 : 19, pw = vga ? 64 : 44;

        /* Background */
        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(TRgb(10, 10, 14));
        gc.Clear(r);

        /* Header with smooth crimson gradient & drop-shadow title */
        DrawGradientBar(gc, w, hdrH);
        gc.UseFont(fTitle);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenColor(TRgb(20, 4, 6));
        gc.DrawText(_L("RESIDENT EVIL 4"), TPoint(15, vga ? 32 : 23));
        gc.SetPenColor(TRgb(250, 245, 245));
        gc.DrawText(_L("RESIDENT EVIL 4"), TPoint(14, vga ? 31 : 22));
        gc.UseFont(fSmall);
        gc.SetPenColor(TRgb(235, 185, 165));
        gc.DrawText(_L("ZEEBO EDITION  -  Port by Dafidz ID"), TPoint(14, vga ? 53 : 39));

        /* Framed dark card */
        TRect card(vga ? 20 : 12, hdrH + 5, w - (vga ? 20 : 12), h - ftrH - 3);
        gc.SetBrushColor(TRgb(18, 18, 24));
        gc.SetPenColor(TRgb(56, 36, 40));
        gc.DrawRoundRect(card, TSize(6, 6));

        static const TInt KMenuCount = 8;
        TInt rowH = (card.Height() - 6) / KMenuCount;
        TInt y0 = card.iTl.iY + 3;
        TInt chOn = 0;
        for (TInt c = 0; c < NUM_CHEAT; c++) if (gCfg.cheats & KCheatBits[c]) chOn++;
        for (TInt i = 0; i < KMenuCount; i++) {
            TBool sel = (i == iSel);
            TRect row(card.iTl.iX + 4, y0 + i * rowH, card.iBr.iX - 4, y0 + (i + 1) * rowH - 1);
            if (sel) {
                gc.SetPenStyle(CGraphicsContext::ESolidPen);
                gc.SetPenColor(TRgb(155, 34, 38));
                gc.SetBrushColor(TRgb(68, 16, 20));
                gc.DrawRoundRect(row, TSize(4, 4));
                gc.SetPenStyle(CGraphicsContext::ENullPen);
                gc.SetBrushColor(TRgb(235, 48, 48));
                gc.DrawRect(TRect(row.iTl.iX + 1, row.iTl.iY + 2, row.iTl.iX + 5, row.iBr.iY - 2));
            }
            TInt ty  = row.iTl.iY + Baseline(row, fItem);
            TInt tys = row.iTl.iY + Baseline(row, fSmall);
            gc.UseFont(fItem);
            gc.SetPenStyle(CGraphicsContext::ESolidPen);
            if (i == 0) {
                gc.SetPenColor(sel ? TRgb(255, 232, 130) : TRgb(245, 210, 140));
                gc.DrawText(_L("PLAY GAME"), TPoint(row.iTl.iX + 14, ty));
                gc.UseFont(fSmall);
                gc.SetPenColor(sel ? TRgb(255, 220, 140) : TRgb(140, 135, 145));
                gc.DrawText(_L("Start >>"), TPoint(row.iBr.iX - (vga ? 80 : 58), tys));
            } else if (i == 1) {
                TInt pw2 = vga ? 78 : 54;
                gc.SetPenColor(sel ? KRgbWhite : TRgb(212, 212, 222));
                gc.DrawText(_L("Light Mode (3D)"), TPoint(row.iTl.iX + 14, ty));
                DrawModePill(gc, fSmall, row.iBr.iX - pw2 - 6, pw2, row, gCfg.lightMode);
            } else if (i == 2) {
                gc.SetPenColor(sel ? KRgbWhite : TRgb(212, 212, 222));
                gc.DrawText(_L("FPS Meter"), TPoint(row.iTl.iX + 14, ty));
                DrawPill(gc, fSmall, row.iBr.iX - pw - 6, pw, row, gCfg.showHud != 0);
            } else if (i == 3) {
                gc.SetPenColor(sel ? KRgbWhite : TRgb(212, 212, 222));
                gc.DrawText(_L("Frame Skip"), TPoint(row.iTl.iX + 14, ty));
                DrawPill(gc, fSmall, row.iBr.iX - pw - 6, pw, row, gCfg.frameSkip != 0);
            } else if (i == 4) {
                gc.SetPenColor(sel ? KRgbWhite : TRgb(212, 212, 222));
                gc.DrawText(_L("Music (BGM)"), TPoint(row.iTl.iX + 14, ty));
                DrawPill(gc, fSmall, row.iBr.iX - pw - 6, pw, row, gCfg.musicOn != 0);
            } else if (i == 5) {
                gc.SetPenColor(sel ? TRgb(180, 255, 200) : (chOn ? TRgb(120, 230, 155) : TRgb(212, 212, 222)));
                gc.DrawText(_L("Cheat Menu"), TPoint(row.iTl.iX + 14, ty));
                TBuf<24> cb;
                if (chOn) cb.Format(_L("%d ON >"), chOn); else cb.Copy(_L("OFF >"));
                gc.UseFont(fSmall);
                gc.SetPenColor(chOn ? TRgb(120, 245, 160) : (sel ? TRgb(255, 225, 150) : TRgb(140, 140, 155)));
                gc.DrawText(cb, TPoint(row.iBr.iX - (vga ? 82 : 58), tys));
            } else if (i == 6) {
                gc.SetPenColor(sel ? KRgbWhite : TRgb(212, 212, 222));
                gc.DrawText(_L("Key Settings"), TPoint(row.iTl.iX + 14, ty));
                gc.UseFont(fSmall);
                gc.SetPenColor(sel ? TRgb(255, 225, 150) : TRgb(140, 140, 155));
                gc.DrawText(_L("Customize >"), TPoint(row.iBr.iX - (vga ? 105 : 78), tys));
            } else {
                gc.SetPenColor(sel ? TRgb(255, 180, 180) : TRgb(180, 165, 170));
                gc.DrawText(_L("Exit"), TPoint(row.iTl.iX + 14, ty));
            }
        }

        /* Footer bar */
        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushColor(TRgb(18, 18, 24));
        gc.DrawRect(TRect(0, h - ftrH, w, h));
        gc.SetBrushColor(TRgb(50, 32, 36));
        gc.DrawRect(TRect(0, h - ftrH, w, h - ftrH + 1));
        gc.UseFont(fSmall);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenColor(TRgb(168, 168, 182));
        gc.DrawText(_L("Up/Dn: Move   OK/5: Select   C: Exit"), TPoint(14, h - (vga ? 7 : 4)));
        gc.DiscardFont();
    }
    void DrawKeys(CWindowGc &gc, const TRect &r) const
    {
        const CFont *fTitle = AknLayoutUtils::FontFromId(EAknLogicalFontTitleFont, iCoeEnv->NormalFont());
        const CFont *fItem  = AknLayoutUtils::FontFromId(EAknLogicalFontPrimarySmallFont, iCoeEnv->NormalFont());
        const CFont *fSmall = AknLayoutUtils::FontFromId(EAknLogicalFontSecondaryFont, iCoeEnv->NormalFont());
        TInt w = r.Width(), h = r.Height();

        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(TRgb(10, 10, 14));
        gc.Clear(r);
        DrawGradientBar(gc, w, 34);

        gc.UseFont(fTitle);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenColor(KRgbWhite);
        gc.DrawText(_L("KEY SETTINGS"), TPoint(12, 23));

        const TInt total = NUM_BIND + 2;
        const TInt vis = 7;
        TBuf<16> pg; pg.Format(_L("%d/%d"), iKeySel + 1, total);
        gc.UseFont(fSmall);
        gc.SetPenColor(TRgb(235, 195, 180));
        gc.DrawText(pg, TPoint(w - 42, 22));

        TRect card(10, 40, w - 10, h - 24);
        gc.SetBrushColor(TRgb(18, 18, 24));
        gc.SetPenColor(TRgb(56, 36, 40));
        gc.DrawRoundRect(card, TSize(6, 6));

        TInt rowH = (card.Height() - 8) / vis;
        TInt y0 = card.iTl.iY + 4;
        for (TInt row = 0; row < vis; row++) {
            TInt idx = iKeyScroll + row;
            if (idx >= total) break;
            TBool sel = (idx == iKeySel);
            TRect rr(card.iTl.iX + 4, y0 + row * rowH, card.iBr.iX - 4, y0 + (row + 1) * rowH - 2);
            if (sel) {
                gc.SetPenStyle(CGraphicsContext::ESolidPen);
                gc.SetPenColor(TRgb(155, 34, 38));
                gc.SetBrushColor(TRgb(68, 16, 20));
                gc.DrawRoundRect(rr, TSize(4, 4));
                gc.SetPenStyle(CGraphicsContext::ENullPen);
                gc.SetBrushColor(TRgb(235, 48, 48));
                gc.DrawRect(TRect(rr.iTl.iX + 1, rr.iTl.iY + 2, rr.iTl.iX + 5, rr.iBr.iY - 2));
            }
            TInt ty = rr.iTl.iY + Baseline(rr, fItem);
            gc.UseFont(fItem);
            gc.SetPenStyle(CGraphicsContext::ESolidPen);
            if (idx < NUM_BIND) {
                TBuf<32> act, kn;
                act.Copy(TPtrC8((const TUint8 *)KBindNames[idx]));
                KeyName(gCfg.key[idx], kn);
                gc.SetPenColor(sel ? KRgbWhite : TRgb(212, 212, 222));
                gc.DrawText(act, TPoint(rr.iTl.iX + 12, ty));
                /* Keycap badge */
                TInt cw = (w >= 600) ? 140 : 96;
                TRect cap(rr.iBr.iX - cw, rr.iTl.iY + 2, rr.iBr.iX - 4, rr.iBr.iY - 2);
                gc.SetBrushColor(sel ? TRgb(95, 26, 30) : TRgb(32, 32, 42));
                gc.SetPenColor(sel ? TRgb(240, 190, 120) : TRgb(72, 74, 90));
                gc.DrawRoundRect(cap, TSize(4, 4));
                gc.UseFont(fSmall);
                gc.SetPenColor(sel ? TRgb(255, 240, 160) : TRgb(155, 225, 170));
                gc.SetBrushStyle(CGraphicsContext::ENullBrush);
                gc.DrawText(kn, cap, Baseline(cap, fSmall), CGraphicsContext::ECenter);
                gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
            } else if (idx == NUM_BIND) {
                gc.SetPenColor(sel ? TRgb(255, 210, 140) : TRgb(200, 175, 145));
                gc.DrawText(_L("Reset Default Keys"), TPoint(rr.iTl.iX + 12, ty));
            } else {
                gc.SetPenColor(sel ? TRgb(170, 255, 190) : TRgb(150, 210, 165));
                gc.DrawText(_L("Save & Back"), TPoint(rr.iTl.iX + 12, ty));
            }
        }

        if (iCapture && iKeySel < NUM_BIND) {
            TRect box(28, 78, w - 28, 162);
            gc.SetBrushColor(TRgb(24, 8, 10));
            gc.SetPenStyle(CGraphicsContext::ESolidPen);
            gc.SetPenColor(TRgb(235, 50, 52));
            gc.DrawRoundRect(box, TSize(8, 8));
            gc.UseFont(fSmall);
            gc.SetPenColor(TRgb(245, 210, 125));
            gc.DrawText(_L("PRESS ANY KEY FOR:"), box, 26, CGraphicsContext::ECenter);
            TBuf<32> act; act.Copy(TPtrC8((const TUint8 *)KBindNames[iKeySel]));
            gc.UseFont(fTitle);
            gc.SetPenColor(KRgbWhite);
            gc.DrawText(act, box, 54, CGraphicsContext::ECenter);
            gc.UseFont(fSmall);
            gc.SetPenColor(TRgb(165, 160, 170));
            gc.DrawText(_L("(Red/End key to cancel)"), box, 74, CGraphicsContext::ECenter);
        }

        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushColor(TRgb(18, 18, 24));
        gc.DrawRect(TRect(0, h - 20, w, h));
        gc.SetBrushColor(TRgb(50, 32, 36));
        gc.DrawRect(TRect(0, h - 20, w, h - 19));
        gc.UseFont(fSmall);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenColor(TRgb(168, 168, 182));
        gc.DrawText(_L("Up/Dn: Scroll   OK: Rebind   R-Soft: Back"), TPoint(10, h - 5));
        gc.DiscardFont();
    }
    void DrawCheats(CWindowGc &gc, const TRect &r) const
    {
        const CFont *fTitle = AknLayoutUtils::FontFromId(EAknLogicalFontTitleFont, iCoeEnv->NormalFont());
        const CFont *fItem  = AknLayoutUtils::FontFromId(EAknLogicalFontPrimarySmallFont, iCoeEnv->NormalFont());
        const CFont *fSmall = AknLayoutUtils::FontFromId(EAknLogicalFontSecondaryFont, iCoeEnv->NormalFont());
        TInt w = r.Width(), h = r.Height();
        TBool vga = (w >= 600);
        TInt hdrH = vga ? 48 : 34, ftrH = vga ? 26 : 20, pw = vga ? 64 : 44;

        gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
        gc.SetBrushColor(TRgb(10, 10, 14));
        gc.Clear(r);
        DrawGradientBar(gc, w, hdrH);

        gc.UseFont(fTitle);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenColor(KRgbWhite);
        gc.DrawText(_L("CHEAT MENU"), TPoint(12, vga ? 32 : 23));

        TInt chOn = 0;
        for (TInt c = 0; c < NUM_CHEAT; c++) if (gCfg.cheats & KCheatBits[c]) chOn++;
        TBuf<16> pg; pg.Format(_L("%d/%d ON"), chOn, NUM_CHEAT);
        gc.UseFont(fSmall);
        gc.SetPenColor(chOn ? TRgb(135, 250, 170) : TRgb(235, 195, 180));
        gc.DrawText(pg, TPoint(w - (vga ? 84 : 58), vga ? 31 : 22));

        TRect card(vga ? 18 : 10, hdrH + 5, w - (vga ? 18 : 10), h - ftrH - 3);
        gc.SetBrushColor(TRgb(18, 18, 24));
        gc.SetPenColor(TRgb(56, 36, 40));
        gc.DrawRoundRect(card, TSize(6, 6));

        const TInt total = NUM_CHEAT + 2;
        TInt rowH = vga ? 44 : 28;
        TInt y0 = card.iTl.iY + 8;
        for (TInt i = 0; i < total; i++) {
            TBool sel = (i == iCheatSel);
            TRect rr(card.iTl.iX + 4, y0 + i * rowH, card.iBr.iX - 4, y0 + (i + 1) * rowH - 1);
            if (sel) {
                gc.SetPenStyle(CGraphicsContext::ESolidPen);
                gc.SetPenColor(TRgb(155, 34, 38));
                gc.SetBrushColor(TRgb(68, 16, 20));
                gc.DrawRoundRect(rr, TSize(4, 4));
                gc.SetPenStyle(CGraphicsContext::ENullPen);
                gc.SetBrushColor(TRgb(235, 48, 48));
                gc.DrawRect(TRect(rr.iTl.iX + 1, rr.iTl.iY + 2, rr.iTl.iX + 5, rr.iBr.iY - 2));
            }
            TInt ty = rr.iTl.iY + Baseline(rr, fItem);
            gc.UseFont(fItem);
            gc.SetPenStyle(CGraphicsContext::ESolidPen);
            if (i < NUM_CHEAT) {
                TBool on = (gCfg.cheats & KCheatBits[i]) != 0;
                TBuf<40> nm;
                nm.Copy(TPtrC8((const TUint8 *)KCheatNames[i]));
                gc.SetPenColor(sel ? KRgbWhite : (on ? TRgb(185, 255, 205) : TRgb(212, 212, 222)));
                gc.DrawText(nm, TPoint(rr.iTl.iX + 12, ty));
                DrawPill(gc, fSmall, rr.iBr.iX - pw - 6, pw, rr, on);
            } else if (i == NUM_CHEAT) {
                gc.SetPenColor(sel ? TRgb(255, 210, 140) : TRgb(200, 175, 145));
                gc.DrawText(_L("Disable All Cheats"), TPoint(rr.iTl.iX + 12, ty));
            } else {
                gc.SetPenColor(sel ? TRgb(170, 255, 190) : TRgb(150, 210, 165));
                gc.DrawText(_L("Save & Back"), TPoint(rr.iTl.iX + 12, ty));
            }
        }

        gc.SetPenStyle(CGraphicsContext::ENullPen);
        gc.SetBrushColor(TRgb(18, 18, 24));
        gc.DrawRect(TRect(0, h - ftrH, w, h));
        gc.SetBrushColor(TRgb(50, 32, 36));
        gc.DrawRect(TRect(0, h - ftrH, w, h - ftrH + 1));
        gc.UseFont(fSmall);
        gc.SetPenStyle(CGraphicsContext::ESolidPen);
        gc.SetPenColor(TRgb(168, 168, 182));
        gc.DrawText(_L("Up/Dn: Move   OK: Toggle   R-Soft: Back"), TPoint(10, h - (vga ? 7 : 5)));
        gc.DiscardFont();
    }
    void Draw(const TRect &r) const
    {
        CWindowGc &gc = SystemGc();
        if (iScreen == EMenu) { DrawMenu(gc, Rect()); return; }
        if (iScreen == EKeys) { DrawKeys(gc, Rect()); return; }
        if (iScreen == ECheats) { DrawCheats(gc, Rect()); return; }
        gc.SetBrushColor(KRgbBlack);
        if (!gFailed) {
            TRect rc = Rect();
            TPoint at((rc.Width() - DISPW) / 2, (rc.Height() - DISPH) / 2);
            if (at.iX > 0 || at.iY > 0) gc.Clear();
            gc.BitBlt(at, iBitmap);
            return;
        }
        (void)r;
        gc.Clear(); gc.UseFont(iCoeEnv->NormalFont()); gc.SetPenColor(KRgbWhite);
        TPtrC8 m((const TUint8 *)gMsg); TBuf<40> t; TInt y = 40, i = 0;
        while (i < m.Length()) {
            TInt n = Min(34, m.Length() - i);
            if (i + n < m.Length()) { TInt k = n; while (k > 0 && m[i + k] != ' ') k--; if (k) n = k + 1; }
            t.Copy(m.Mid(i, n)); gc.DrawText(t, TPoint(8, y)); y += 22; i += n;
        }
        gc.DiscardFont();
    }
    TKeyResponse OfferKeyEventL(const TKeyEvent &k, TEventCode t)
    {
        if (iScreen == EMenu) {
            if (t != EEventKeyDown) return EKeyWasConsumed;
            switch (k.iScanCode) {
                case EStdKeyUpArrow: case '2':
                    iSel = (iSel + 7) % 8; DrawNow(); return EKeyWasConsumed;
                case EStdKeyDownArrow: case '8':
                    iSel = (iSel + 1) % 8; DrawNow(); return EKeyWasConsumed;
                case EStdKeyLeftArrow:
                    if (iSel == 1) { gCfg.lightMode = (gCfg.lightMode + 2) % 3; DrawNow(); }
                    else if (iSel == 2) { gCfg.showHud = !gCfg.showHud; DrawNow(); }
                    else if (iSel == 3) { gCfg.frameSkip = !gCfg.frameSkip; DrawNow(); }
                    else if (iSel == 4) { gCfg.musicOn = !gCfg.musicOn; DrawNow(); }
                    return EKeyWasConsumed;
                case EStdKeyRightArrow:
                    if (iSel == 1) { gCfg.lightMode = (gCfg.lightMode + 1) % 3; DrawNow(); }
                    else if (iSel == 2) { gCfg.showHud = !gCfg.showHud; DrawNow(); }
                    else if (iSel == 3) { gCfg.frameSkip = !gCfg.frameSkip; DrawNow(); }
                    else if (iSel == 4) { gCfg.musicOn = !gCfg.musicOn; DrawNow(); }
                    return EKeyWasConsumed;
                case EStdKeyDevice3: case EStdKeyEnter: case '5': case EStdKeyDevice0:
                    if (iSel == 0) { StartGameL(); }
                    else if (iSel == 1) { gCfg.lightMode = (gCfg.lightMode + 1) % 3; DrawNow(); }
                    else if (iSel == 2) { gCfg.showHud = !gCfg.showHud; DrawNow(); }
                    else if (iSel == 3) { gCfg.frameSkip = !gCfg.frameSkip; DrawNow(); }
                    else if (iSel == 4) { gCfg.musicOn = !gCfg.musicOn; DrawNow(); }
                    else if (iSel == 5) { iScreen = ECheats; iCheatSel = 0; DrawNow(); }
                    else if (iSel == 6) { iScreen = EKeys; iKeySel = 0; iKeyScroll = 0; iCapture = EFalse; DrawNow(); }
                    else if (iSel == 7) { SaveConfig(iCoeEnv->FsSession()); static_cast<CEikAppUi *>(iCoeEnv->AppUi())->HandleCommandL(EEikCmdExit); }
                    return EKeyWasConsumed;
                case EStdKeyDevice1: case EStdKeyBackspace:
                    SaveConfig(iCoeEnv->FsSession());
                    static_cast<CEikAppUi *>(iCoeEnv->AppUi())->HandleCommandL(EEikCmdExit);
                    return EKeyWasConsumed;
                default: break;
            }
            return EKeyWasNotConsumed;
        }
        if (iScreen == ECheats) {
            if (t != EEventKeyDown) return EKeyWasConsumed;
            const TInt total = NUM_CHEAT + 2;
            switch (k.iScanCode) {
                case EStdKeyUpArrow: case '2':
                    iCheatSel = (iCheatSel + total - 1) % total; DrawNow(); return EKeyWasConsumed;
                case EStdKeyDownArrow: case '8':
                    iCheatSel = (iCheatSel + 1) % total; DrawNow(); return EKeyWasConsumed;
                case EStdKeyLeftArrow: case EStdKeyRightArrow:
                    if (iCheatSel < NUM_CHEAT) { gCfg.cheats ^= KCheatBits[iCheatSel]; DrawNow(); }
                    return EKeyWasConsumed;
                case EStdKeyDevice3: case EStdKeyEnter: case '5': case EStdKeyDevice0:
                    if (iCheatSel < NUM_CHEAT) { gCfg.cheats ^= KCheatBits[iCheatSel]; DrawNow(); }
                    else if (iCheatSel == NUM_CHEAT) { gCfg.cheats = 0; DrawNow(); }
                    else { SaveConfig(iCoeEnv->FsSession()); iScreen = EMenu; DrawNow(); }
                    return EKeyWasConsumed;
                case EStdKeyDevice1: case EStdKeyBackspace:
                    SaveConfig(iCoeEnv->FsSession());
                    iScreen = EMenu;
                    DrawNow();
                    return EKeyWasConsumed;
                default: break;
            }
            return EKeyWasNotConsumed;
        }
        if (iScreen == EKeys) {
            if (t != EEventKeyDown) return EKeyWasConsumed;
            if (iCapture) {
                if (k.iScanCode == EStdKeyNo) { iCapture = EFalse; DrawNow(); return EKeyWasConsumed; }
                gCfg.key[iKeySel] = k.iScanCode;
                iCapture = EFalse;
                DrawNow();
                return EKeyWasConsumed;
            }
            const TInt total = NUM_BIND + 2, vis = 7;
            switch (k.iScanCode) {
                case EStdKeyUpArrow:
                    iKeySel = (iKeySel + total - 1) % total;
                    if (iKeySel < iKeyScroll) iKeyScroll = iKeySel;
                    if (iKeySel >= iKeyScroll + vis) iKeyScroll = iKeySel - vis + 1;
                    DrawNow(); return EKeyWasConsumed;
                case EStdKeyDownArrow:
                    iKeySel = (iKeySel + 1) % total;
                    if (iKeySel < iKeyScroll) iKeyScroll = iKeySel;
                    if (iKeySel >= iKeyScroll + vis) iKeyScroll = iKeySel - vis + 1;
                    DrawNow(); return EKeyWasConsumed;
                case EStdKeyDevice3: case EStdKeyEnter: case EStdKeyDevice0:
                    if (iKeySel < NUM_BIND) { iCapture = ETrue; DrawNow(); }
                    else if (iKeySel == NUM_BIND) { ResetKeys(); DrawNow(); }
                    else { SaveConfig(iCoeEnv->FsSession()); iScreen = EMenu; DrawNow(); }
                    return EKeyWasConsumed;
                case EStdKeyDevice1: case EStdKeyBackspace:
                    SaveConfig(iCoeEnv->FsSession());
                    iScreen = EMenu;
                    DrawNow();
                    return EKeyWasConsumed;
                default: break;
            }
            return EKeyWasNotConsumed;
        }

        /* ---- In-Game Key Handling ---- */
        if (t == EEventKeyDown && iAudio) {
            if (k.iScanCode == EStdKeyIncVolume) { iAudio->AdjVol(10); return EKeyWasConsumed; }
            if (k.iScanCode == EStdKeyDecVolume) { iAudio->AdjVol(-10); return EKeyWasConsumed; }
        }
        TInt b = 0;
        /* 1. Check user-customized bindings first */
        for (TInt i = 0; i < NUM_BIND; i++) {
            if (k.iScanCode == gCfg.key[i]) { b |= KBindBits[i]; }
        }
        /* 2. Convenient secondary / hotkey fallbacks (only if not rebound by user) */
        if (!b) {
            switch (k.iScanCode) {
                case EStdKeyEnter: case '5': case 'A': b = K_OK; break;
                case EStdKeyBackspace: case '0': case 'S': b = K_BACK; break;
                case EStdKeySpace: case EStdKeyNkpAsterisk: case '*': case 'Q': b = K_AIM; break;
                case '#': case 'K': case 'W': b = K_KNIFE; break;
                case 'E': case 'I': b = K_INV; break;
                case 'M': case 'Z': b = K_MAP; break;
                case 'P': case EStdKeyYes: b = K_PAUSE; break;
                case '2': case 'H': b = K_INFO; break;
                case '3': case 'F': b = K_SKIP; break;
                case '4': case 'L': b = K_LIGHT; break;
                default: break;
            }
        }
        if (!b) return EKeyWasNotConsumed;
        if (t == EEventKeyDown) { gKeys |= b; gTap |= b; }
        else if (t == EEventKeyUp) gKeys &= ~b;
        return EKeyWasConsumed;
    }
private:
    CFbsBitmap *iBitmap;
    CDirectScreenAccess *iDsa;
    TBool iDsaOn, iOn, iCapture;
    TScreen iScreen;
    TInt iSel, iKeySel, iKeyScroll, iCheatSel;
    CDone *iDone;
    RThread iThread;
    CReAudio *iAudio;
};

class CReUi : public CAknAppUi
{
public:
    void ConstructL()
    {
        BaseConstructL(EAknEnableSkin);
        SetOrientationL(EAppUiOrientationLandscape);
        iView = new (ELeave) CReView;
        iView->ConstructL(ApplicationRect());
        AddToStackL(iView);
    }
    ~CReUi() { if (iView) { RemoveFromStack(iView); delete iView; } }
    void HandleCommandL(TInt c) { if (c == EEikCmdExit || c == EAknSoftkeyExit) Exit(); }
    TKeyResponse HandleKeyEventL(const TKeyEvent &k, TEventCode t)
    {
        if (t == EEventKey && k.iCode == EKeyNo) { Exit(); return EKeyWasConsumed; }
        return EKeyWasNotConsumed;
    }
    void HandleForegroundEventL(TBool f)
    {
        CAknAppUi::HandleForegroundEventL(f);
        gKeys = gTap = 0; gPause = !f;
        if (iView) { if (f) iView->ResumeAudio(); else iView->PauseAudio(); }
    }
private:
    CReView *iView;
};

class CReDoc : public CAknDocument { public: CReDoc(CEikApplication &a) : CAknDocument(a) {} CEikAppUi *CreateAppUiL() { return new (ELeave) CReUi; } };
class CReApp : public CAknApplication { TUid AppDllUid() const { return KUidRe4Z; } CApaDocument *CreateDocumentL() { return new (ELeave) CReDoc(*this); } };
LOCAL_C CApaApplication *NewApplication() { return new CReApp; }
GLDEF_C TInt E32Main() { return EikStart::RunApplication(NewApplication); }
