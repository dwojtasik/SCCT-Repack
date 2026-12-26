// ------------------------------------------------------------------------------------------------
// dialog.inc - [Localization] DisplayDialogs overlay. Spoken lines from P_*.<lang> loc files.
// CNV/INT/SPC section = EchelonPattern bytecode Play_* stem (dialog_cues.inc).
// Line = Dare 01..N mapped through loc file order. Pattern class disambiguates
// colliding stems. COM from Magma Localize. Colour identity uses the Play_*
// speaker code (Ner vs Emi) so duplicate display names still get different colours.
// NPC barks: Magma event -> Dare resource tree (type-3 select / type-4 random) -> type-1 leaf.
// Overlay the leaf only, from SND_fn_vPlaySnd's type-1 case (every container path ends there),
// and only once a voice really started; a voice released right away takes its line down again.
// Dare event ids (Magma Play_* names) and resource ids (leaf samples) are separate namespaces
// that overlap numerically; P_Barks text is keyed by the leaf *resource* id label from
// dialog_hids.inc, so a bark is never looked up by its Magma event name.
// Loc text: UTF-8 P_Barks.<lang> from System\\Localization\\Barks (DLL in System\\).
// ------------------------------------------------------------------------------------------------
#include <vector>
#include <algorithm>
#include <string>

static const DWORD SITE_NOTIFY_CONV     = 0x10A82CA0;   // AActor::execNotifyAudioEndConversation
static const DWORD SITE_ACTOR_PLAYSOUND = 0x10A7BCB0;   // AActor::PlaySound (thiscall, ret 18h)
static const DWORD SITE_EPATTERN_TALK   = 0x10B98800;   // EPattern Talk iNative 0x580
static const DWORD SITE_EPATTERN_SPEECH = 0x10B98CA0;   // EPattern Speech iNative 0x57F
static const DWORD SITE_GNATIVES        = 0x113127B8;   // GNatives[4096]
static const DWORD SITE_SPEECH_PLAY     = 0x10B91750;   // EPattern plays stored Speech USound via vtable+0x80
static const DWORD SITE_LOCALIZE        = 0x10CCC4B0;   // Localize(section, key, package, lang, optional, pathFlag) cdecl
static const DWORD SITE_MAGMA_TICK      = 0x10B252D0;   // Magma C++ init/tick (saves this)
static const DWORD SITE_LOADING_UI      = 0x10B64B40;   // Magma loading HUD show/hide (arg0=1 shows LoadingMsg)
static const DWORD SITE_LOADING_DONE    = 0x10B64BF0;   // Magma LoadingMsg <-> LoadingDone (arg0=1 is done)
static const DWORD SITE_LOADING_HUD_VT  = 0x110E5F40;   // loading HUD C++ vtable
static const DWORD MAGMA_LOADING_HUD    = 0x120;        // Magma+0x120 -> loading HUD
static const DWORD LOADING_DONE         = 0x5D;         // HUD+0x5D: 0=LoadingMsg, 1=LoadingDone
static const DWORD SITE_PAUSE_CTRL_VT   = 0x110E0DC0;   // pause menu controller vtable
static const DWORD SITE_DARE_PLAY_T1    = 0x1104F520;   // SND_fn_vPlaySnd type-1 case: arg0 = leaf resource,
                                                        // arg1 = play parameters (see LeafHearing),
                                                        // returns the voice instance or -1 (not started)
static const DWORD SITE_DARE_PLAYSOUND  = 0x10D18170;   // UDareAudioSubsystem::PlaySound: audio vtable +7Ch,
                                                        // thiscall (actor, sound, 5 more), ret 1Ch
static const DWORD SITE_DARE_INST_FREE  = 0x11059BC0;   // releases a voice instance (arg0 = &instance):
                                                        // natural end, stop, steal, failed start
static const DWORD MAGMA_PAUSE_CTRL     = 0xC50;        // Magma+0xC50 -> pause controller
static const DWORD PAUSE_SHOWN          = 0x58;         // controller+0x58: 1 while pause_PC is up

typedef void (__attribute__((thiscall)) *NativeFn)(void* self, void* stack, void* result);

static NativeFn o_Talk;
static NativeFn o_Speech;
static NativeFn o_NotifyConv;
static NativeFn o_SpeechPlay;
static NativeFn o_ObjectConst;
static int      g_inDlgNative;
extern "C" {
    DWORD g_notifyCont;
    DWORD g_talkCont;
    DWORD g_speechCont;
    DWORD g_speechPlayCont;
    DWORD g_actorPlayCont;
    DWORD o_AudioPlay;
    DWORD g_localizeCont;
    DWORD g_magmaTickCont;
    DWORD g_loadingUiCont;
    DWORD g_loadingDoneCont;
    DWORD g_dareLeafCont;
    DWORD g_dareFreeCont;
    void* g_magmaCpp;
    void* g_loadingHud;
}

static void* g_pendingDlg[32];
static int   g_pendingDlgN;

struct LocLine {
    char     section[96];
    int      id;
    wchar_t  text[768];
    wchar_t  speaker[64];
};

struct CueBind {
    char play[80];
    char section[96];
    int  id;
};

struct BarkLine {
    char     play[80];
    wchar_t  text[768];
};

static std::vector<LocLine> g_loc;
static std::vector<CueBind> g_cues;
static std::vector<BarkLine> g_barks;
static int      g_cueMapReady;
static char     g_locLang[16];
static char     g_locDir[MAX_PATH];
static CRITICAL_SECTION g_dlgLock;
static bool     g_dlgLockInit;
static wchar_t  g_dlgText[768];
static wchar_t  g_dlgSpeaker[64];
static int      g_dlgSpeakerIdx;
static char     g_lastCueCode[12];
static DWORD    g_lastCueCodeAt;
static char     g_colorSec[96];
static char     g_colorExtra[12][12];
static int      g_colorExtraN;
static DWORD    g_dlgHideAt;
static DWORD    g_dlgShownAt;   // when the line on screen was put up
static void*    g_dlgSoundObj;  // the sound the line on screen was shown for (0: from Localize / a leaf)
static int      g_dlgNativeUnheard;   // the Talk / Speech native running played its line out of hearing
static char     g_patternSection[96];
static char     g_localizeSec[96];
static int      g_dlgFromLocalize;
static IDirect3DTexture9* g_dlgTex;
static UINT     g_dlgTexW, g_dlgTexH;         // content size inside the texture
static UINT     g_dlgTexCapW, g_dlgTexCapH;   // allocated texture size (grows, power of two)
static int      g_dlgTexOwner;                // 1 = dialog line, 2 = video transcript, 3 = the settings' preview, 0 = none
static unsigned* g_dlgScratch;                // BuildDialogBitmap tmp + out buffers (reused)
static size_t   g_dlgScratchN;
static IDirect3DDevice9*  g_dlgDev;
static std::vector<unsigned> g_dlgPix;   // the last line's pixels (ARGB), its size, a count of builds
static int      g_dlgPixW, g_dlgPixH;
static unsigned g_dlgPixVer;
static int      g_dlgOverlayShown;      // this frame's line shown in split screen's window
static HFONT    g_dlgFont, g_vidFont;
static int      g_dlgFontSize, g_dlgFontBold;
static int      g_vidFontSize, g_vidFontBold;
static DWORD    g_dlgDirty;
static int      g_locLoading;
static int      g_locInited;
static int      g_pauseTrustShown = 1;
static int      g_loadStarted;
static int      g_missionLocLoaded[12];
static char     g_lastBarkKey[80];
static DWORD    g_lastBarkAt;

extern "C" void __attribute__((thiscall)) SpeechPlay_Trampoline();
extern "C" void __attribute__((thiscall)) NotifyConv_Trampoline();
extern "C" void __attribute__((thiscall)) Talk_Trampoline();
extern "C" void __attribute__((thiscall)) Speech_Trampoline();
extern "C" void MagmaTick_Hook();
extern "C" void LoadingUi_Hook();
extern "C" void LoadingDone_Hook();
extern "C" void OnGameLoad();
extern "C" void OnLoadingUi(int show);
extern "C" void OnLoadingDone(int done);
extern "C" void ShowIfDialogSound(void* obj);
extern "C" void QueueDialogSound(void* obj);
extern "C" void EnqueuePlayedSound(void* obj);
extern "C" void EnqueuePlayedSoundEx(void* actor, void* obj);
extern "C" void ActorPlaySound_Hook();
extern "C" void AudioPlay_Hook();
extern "C" void DareLeaf_Hook();
extern "C" void OnDareLeafPlay(void* res, void* inst, void* params);
extern "C" void OnDareLeafPre(void* res, void* params);
extern "C" void OnAudioPlayBegin(void* actor, void* obj);
extern "C" void OnAudioPlayEnd(void* actor, void* obj);
extern "C" void DareFree_Hook();
extern "C" void OnDareInstFree(void** pinst);
extern "C" const wchar_t* __cdecl Localize_Trampoline(const wchar_t*, const wchar_t*,
    const wchar_t*, const wchar_t*, int, int);

asm(
    ".text\n"
    ".globl _SpeechPlay_Trampoline\n"
    "_SpeechPlay_Trampoline:\n"
    "    pushl %esi\n"
    "    movl %ecx, %esi\n"
    "    movl 0x7C(%esi), %eax\n"
    "    movl _g_speechPlayCont, %edx\n"
    "    jmpl *%edx\n"
    ".globl _ActorPlaySound_Hook\n"
    "_ActorPlaySound_Hook:\n"
    "    pushal\n"
    "    movl 36(%esp), %eax\n"
    "    pushl %eax\n"
    "    movl 28(%esp), %eax\n"
    "    pushl %eax\n"
    "    call _EnqueuePlayedSoundEx\n"
    "    addl $8, %esp\n"
    "    popal\n"
    "    movl 0x7C(%ecx), %eax\n"
    "    movl 0x38(%eax), %edx\n"
    "    movl _g_actorPlayCont, %eax\n"
    "    jmpl *%eax\n"
    // UDareAudioSubsystem::PlaySound (thiscall, 7 args): run it between OnAudioPlayBegin / End
    // so the leaves Dare starts for this sound are known when its subtitle is decided.
    ".globl _AudioPlay_Hook\n"
    "_AudioPlay_Hook:\n"
    "    pushal\n"
    "    pushl 40(%esp)\n"
    "    pushl 40(%esp)\n"
    "    call _OnAudioPlayBegin\n"
    "    addl $8, %esp\n"
    "    popal\n"
    "    pushl 28(%esp)\n"
    "    pushl 28(%esp)\n"
    "    pushl 28(%esp)\n"
    "    pushl 28(%esp)\n"
    "    pushl 28(%esp)\n"
    "    pushl 28(%esp)\n"
    "    pushl 28(%esp)\n"
    "    movl _o_AudioPlay, %eax\n"
    "    call *%eax\n"
    "    pushl %eax\n"
    "    pushal\n"
    "    pushl 44(%esp)\n"
    "    pushl 44(%esp)\n"
    "    call _OnAudioPlayEnd\n"
    "    addl $8, %esp\n"
    "    popal\n"
    "    popl %eax\n"
    "    ret $0x1C\n"
    // Type-1 play: run the original (cdecl, 4 args) and only subtitle the leaf if a voice
    // instance was actually created (-1 = not started: no voice, not audible, not loaded).
    "_DareLeaf_Orig:\n"
    "    movl 0x10(%esp), %eax\n"
    "    movl 0xC(%esp), %ecx\n"
    "    jmp *_g_dareLeafCont\n"
    ".globl _DareLeaf_Hook\n"
    "_DareLeaf_Hook:\n"
    "    pushal\n"
    "    pushl 40(%esp)\n"
    "    pushl 40(%esp)\n"
    "    call _OnDareLeafPre\n"
    "    addl $8, %esp\n"
    "    popal\n"
    "    pushl 16(%esp)\n"
    "    pushl 16(%esp)\n"
    "    pushl 16(%esp)\n"
    "    pushl 16(%esp)\n"
    "    call _DareLeaf_Orig\n"
    "    addl $16, %esp\n"
    "    pushl %eax\n"
    "    pushal\n"
    "    pushl 44(%esp)\n"
    "    pushl 36(%esp)\n"
    "    pushl 48(%esp)\n"
    "    call _OnDareLeafPlay\n"
    "    addl $12, %esp\n"
    "    popal\n"
    "    popl %eax\n"
    "    ret\n"
    ".globl _DareFree_Hook\n"
    "_DareFree_Hook:\n"
    "    pushal\n"
    "    pushl 36(%esp)\n"
    "    call _OnDareInstFree\n"
    "    addl $4, %esp\n"
    "    popal\n"
    "    movl 4(%esp), %eax\n"
    "    pushl %esi\n"
    "    jmp *_g_dareFreeCont\n"
    ".globl _Talk_Trampoline\n"
    "_Talk_Trampoline:\n"
    "    subl $0x20, %esp\n"
    "    pushl %ebx\n"
    "    pushl %esi\n"
    "    movl _g_talkCont, %eax\n"
    "    jmpl *%eax\n"
    ".globl _Speech_Trampoline\n"
    "_Speech_Trampoline:\n"
    "    subl $0x20, %esp\n"
    "    pushl %ebx\n"
    "    pushl %esi\n"
    "    movl _g_speechCont, %eax\n"
    "    jmpl *%eax\n"
    ".globl _NotifyConv_Trampoline\n"
    "_NotifyConv_Trampoline:\n"
    "    movl 4(%esp), %eax\n"
    "    pushl %esi\n"
    "    movl _g_notifyCont, %edx\n"
    "    jmpl *%edx\n"
    ".globl _Localize_Trampoline\n"
    "_Localize_Trampoline:\n"
    "    subl $0x204, %esp\n"
    "    movl _g_localizeCont, %eax\n"
    "    jmpl *%eax\n"
    ".globl _MagmaTick_Hook\n"
    "_MagmaTick_Hook:\n"
    "    movl %ecx, _g_magmaCpp\n"
    "    subl $0xC, %esp\n"
    "    pushl %ebx\n"
    "    pushl %ebp\n"
    "    pushl %esi\n"
    "    movl _g_magmaTickCont, %eax\n"
    "    jmpl *%eax\n"
    ".globl _LoadingUi_Hook\n"
    "_LoadingUi_Hook:\n"
    "    movl %ecx, _g_loadingHud\n"
    "    pushal\n"
    "    movzbl 36(%esp), %eax\n"
    "    pushl %eax\n"
    "    call _OnLoadingUi\n"
    "    addl $4, %esp\n"
    "    popal\n"
    "    movb 4(%esp), %al\n"
    "    testb %al, %al\n"
    "    movl _g_loadingUiCont, %edx\n"
    "    jmpl *%edx\n"
    ".globl _LoadingDone_Hook\n"
    "_LoadingDone_Hook:\n"
    "    movl %ecx, _g_loadingHud\n"
    "    pushal\n"
    "    movzbl 36(%esp), %eax\n"
    "    pushl %eax\n"
    "    call _OnLoadingDone\n"
    "    addl $4, %esp\n"
    "    popal\n"
    "    pushl %ebx\n"
    "    movb 8(%esp), %bl\n"
    "    movl _g_loadingDoneCont, %edx\n"
    "    jmpl *%edx\n"
);

static DWORD ParseHexColor(const char* s, DWORD def) {
    while (*s == ' ' || *s == '\t' || *s == '#') s++;
    if (!*s) return def;
    unsigned v = 0;
    for (int i = 0; i < 6 && s[i]; i++) {
        char c = s[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else { v >>= 4; break; }
    }
    return v & 0xFFFFFFu;
}

enum { MAX_DLG_SPEAKERS = 12 };

static void ParseSpeakerColors(const char* s) {
    static const DWORD kDef[MAX_DLG_SPEAKERS] = {
        0xFFFF00, 0x00FFFF, 0xFF7F00, 0x7FFF00, 0xFF77FF, 0x7F7FFF,
        0xFF4444, 0x44FFAA, 0xAACCFF, 0xFFAA44, 0xDD88FF, 0x88FF88
    };
    for (int i = 0; i < MAX_DLG_SPEAKERS; i++) g_cfg.dialogSpeakerColor[i] = kDef[i];
    int n = 0;
    const char* p = s;
    while (*p && n < MAX_DLG_SPEAKERS) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (!*p) break;
        g_cfg.dialogSpeakerColor[n] = ParseHexColor(p, kDef[n]);
        n++;
        while (*p && *p != ',') p++;
    }
    g_cfg.dialogSpeakerColorN = n > 0 ? n : MAX_DLG_SPEAKERS;
}

static int ParseLangToken(const char* s, char* out, int n) {
    if (!out || n < 4) return 0;
    out[0] = 0;
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    char tmp[16] = {};
    int i = 0;
    while (s[i] && s[i] != ' ' && s[i] != '\t' && i < 15) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        tmp[i++] = c;
    }
    tmp[i] = 0;
    static const char* kLang[] = { "cze", "deu", "esp", "fra", "hun", "int", "ita", "pol", "prt", "rus", "svk" };
    for (int k = 0; k < (int)(sizeof kLang / sizeof kLang[0]); k++) {
        if (_stricmp(tmp, kLang[k])) continue;
        snprintf(out, n, "%s", kLang[k]);
        return 1;
    }
    return 0;
}

static void LoadLangOverride(const char* ini, const char* sec, const char* key, char* out, int n) {
    char ov[16] = {};
    GetPrivateProfileStringA(sec, key, "", ov, sizeof ov, ini);
    ParseLangToken(ov, out, n);
}

static int IniHas(const char* sec, const char* key, const char* ini) {
    char buf[8] = {};
    GetPrivateProfileStringA(sec, key, "\x01", buf, sizeof buf, ini);
    return !(buf[0] == 1 && buf[1] == 0);
}

static int IniILoc(const char* key, int def, const char* ini) {
    if (IniHas("Localization", key, ini)) return IniI("Localization", key, def, ini);
    return IniI("UI", key, def, ini);
}

static float IniFLoc(const char* key, float def, const char* ini) {
    if (IniHas("Localization", key, ini)) return IniF("Localization", key, def, ini);
    return IniF("UI", key, def, ini);
}

static void IniStrLoc(const char* key, const char* def, char* out, int n, const char* ini) {
    if (IniHas("Localization", key, ini))
        GetPrivateProfileStringA("Localization", key, def, out, n, ini);
    else
        GetPrivateProfileStringA("UI", key, def, out, n, ini);
}

static int ClampI(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void LoadDialogConfig(const char* ini) {
    int display = -1;
    if (IniHas("Localization", "DisplayDialogs", ini))
        display = IniI("Localization", "DisplayDialogs", 1, ini);
    else {
        display = GetPrivateProfileIntA("UI", "DisplayDialogs", -1, ini);
        if (display < 0) display = GetPrivateProfileIntA("UI", "ShowAllDialogs", -1, ini);
        if (display < 0) display = 1;
    }
    g_cfg.displayDialogs = display ? 1 : 0;
    LoadLangOverride(ini, "Localization", "OverrideTextLanguage", g_cfg.textLangOverride, sizeof g_cfg.textLangOverride);
    LoadLangOverride(ini, "Localization", "OverrideAudioLanguage", g_cfg.audioLangOverride, sizeof g_cfg.audioLangOverride);
    LoadLangOverride(ini, "Localization", "OverrideDialogsLanguage", g_cfg.dialogLangOverride, sizeof g_cfg.dialogLangOverride);
    if (!g_cfg.dialogLangOverride[0])
        LoadLangOverride(ini, "UI", "OverrideDialogsLanguage", g_cfg.dialogLangOverride, sizeof g_cfg.dialogLangOverride);
    g_cfg.hideSpeakerName  = IniILoc("HideSpeakerName", 0, ini);
    g_cfg.dialogSpeakerTrim = IniILoc("DialogSpeakerTrim", 1, ini) ? 1 : 0;
    int cueGuess = -1;
    if (IniHas("Localization", "DisplaySpeakerCueGuess", ini))
        cueGuess = IniI("Localization", "DisplaySpeakerCueGuess", 1, ini);
    else {
        cueGuess = GetPrivateProfileIntA("UI", "DisplaySpeakerCueGuess", -1, ini);
        if (cueGuess < 0) cueGuess = GetPrivateProfileIntA("UI", "DisplaySpeakerQueGuess", 1, ini);
    }
    g_cfg.displaySpeakerCueGuess = cueGuess ? 1 : 0;
    g_cfg.dialogShowEchelonComms = IniILoc("DialogShowEchelonComms", 0, ini) ? 1 : 0;
    g_cfg.dialogShowInterrogations = IniILoc("DialogShowInterrogations", 1, ini) ? 1 : 0;
    g_cfg.dialogShowVideos = IniILoc("DialogShowVideos", 1, ini) ? 1 : 0;
    g_cfg.dialogShowBarks = IniILoc("DialogShowBarks", 1, ini) ? 1 : 0;
    g_cfg.dialogOnlyNative = IniILoc("DisplayOnlyNativeDialogs", 0, ini) ? 1 : 0;
    if (g_cfg.dialogOnlyNative)
        g_cfg.dialogShowEchelonComms = g_cfg.dialogShowInterrogations = g_cfg.dialogShowBarks = 0;
    g_cfg.dialogOnMinimalHud = IniILoc("AllowInGameSubtitlesOnMinimalHud", 0, ini) ? 1 : 0;
    g_cfg.dialogPadPct     = IniFLoc("DialogBottomPaddingPercent", 5.0f, ini);
    g_cfg.dialogMaxWidthPct = IniILoc("DialogMaxWidthSizePercent", 50, ini);
    g_cfg.dialogFontSize   = IniILoc("DialogFontSize", 38, ini);
    g_cfg.dialogBold       = IniILoc("DialogBold", 1, ini) ? 1 : 0;
    g_cfg.dialogAlpha      = IniILoc("DialogAlpha", 255, ini);
    char col[64];
    IniStrLoc("DialogColor", "FFFFFF", col, sizeof col, ini);
    g_cfg.dialogColor = ParseHexColor(col, 0xFFFFFF);
    g_cfg.dialogOutlinePx = IniILoc("DialogOutlinePixels", 1, ini);
    IniStrLoc("DialogOutlineColor", "000000", col, sizeof col, ini);
    g_cfg.dialogOutlineColor = ParseHexColor(col, 0x000000);
    g_cfg.dialogOutlineAlpha = IniILoc("DialogOutlineAlpha", 255, ini);
    IniStrLoc("DialogBackgroundColor", "000000", col, sizeof col, ini);
    g_cfg.dialogBgColor = ParseHexColor(col, 0x000000);
    g_cfg.dialogBgAlpha = IniILoc("DialogBackgroundAlpha", 0, ini);
    g_cfg.dialogVideoFontSize = IniILoc("DialogVideoFontSize", g_cfg.dialogFontSize, ini);
    g_cfg.dialogVideoBold = IniILoc("DialogVideoBold", g_cfg.dialogBold, ini) ? 1 : 0;
    g_cfg.dialogVideoAlpha = IniILoc("DialogVideoAlpha", g_cfg.dialogAlpha, ini);
    IniStrLoc("DialogVideoColor", "FFFFFF", col, sizeof col, ini);
    g_cfg.dialogVideoColor = ParseHexColor(col, g_cfg.dialogColor);
    g_cfg.dialogVideoOutlinePx = IniILoc("DialogVideoOutlinePixels", g_cfg.dialogOutlinePx, ini);
    IniStrLoc("DialogVideoOutlineColor", "000000", col, sizeof col, ini);
    g_cfg.dialogVideoOutlineColor = ParseHexColor(col, g_cfg.dialogOutlineColor);
    g_cfg.dialogVideoOutlineAlpha = IniILoc("DialogVideoOutlineAlpha", 255, ini);
    IniStrLoc("DialogVideoBackgroundColor", "000000", col, sizeof col, ini);
    g_cfg.dialogVideoBgColor = ParseHexColor(col, g_cfg.dialogBgColor);
    g_cfg.dialogVideoBgAlpha = IniILoc("DialogVideoBackgroundAlpha", 128, ini);
    char sp[256];
    IniStrLoc("DialogSpeakerColors",
        "FFFF00,00FFFF,FF7F00,7FFF00,FF77FF,7F7FFF,FF4444,44FFAA,AACCFF,FFAA44,DD88FF,88FF88",
        sp, sizeof sp, ini);
    ParseSpeakerColors(sp);
    g_cfg.dialogSpeakerColorsEnabled = IniILoc("DialogSpeakerColorsEnabled", 1, ini) ? 1 : 0;
    g_cfg.dialogSpeakerColors = IniILoc("DialogSpeakerUseDifferentColors", 1, ini) ? 1 : 0;
    g_cfg.dialogMatchLineColor = IniILoc("DialogMatchEntireLineColorWithSpeaker", 0, ini) ? 1 : 0;
    g_cfg.dialogFontSize = ClampI(g_cfg.dialogFontSize, 8, 96);
    g_cfg.dialogVideoFontSize = ClampI(g_cfg.dialogVideoFontSize, 8, 96);
    if (g_cfg.dialogPadPct < 0) g_cfg.dialogPadPct = 0;
    if (g_cfg.dialogPadPct > 40) g_cfg.dialogPadPct = 40;
    g_cfg.dialogMaxWidthPct = ClampI(g_cfg.dialogMaxWidthPct, 10, 100);
    g_cfg.dialogBgAlpha = ClampI(g_cfg.dialogBgAlpha, 0, 255);
    g_cfg.dialogAlpha = ClampI(g_cfg.dialogAlpha, 0, 255);
    g_cfg.dialogVideoBgAlpha = ClampI(g_cfg.dialogVideoBgAlpha, 0, 255);
    g_cfg.dialogVideoAlpha = ClampI(g_cfg.dialogVideoAlpha, 0, 255);
    g_cfg.dialogOutlineAlpha = ClampI(g_cfg.dialogOutlineAlpha, 0, 255);
    g_cfg.dialogVideoOutlineAlpha = ClampI(g_cfg.dialogVideoOutlineAlpha, 0, 255);
    g_cfg.dialogOutlinePx = ClampI(g_cfg.dialogOutlinePx, 0, 8);
    g_cfg.dialogVideoOutlinePx = ClampI(g_cfg.dialogVideoOutlinePx, 0, 8);
}

static int Video_OnPresent(IDirect3DDevice9* d);
static int VideoIsActive();

static void EnsureDlgLock() {
    if (g_dlgLockInit) return;
    InitializeCriticalSection(&g_dlgLock);
    g_dlgLockInit = true;
}

static void ReadSettingsLanguage(char* out, int n);
static void ReadTextLanguage(char* out, int n);
static void ReadGameLanguage(char* out, int n);
static int LocLangExists(const char* lang);
static void FallbackLocLang(const char* want, char* out, int n);
static void EffectiveTextLanguage(char* out, int n);
static void EffectiveGameLanguage(char* out, int n);

// Magma Localize converts loc with MultiByteToWideChar(CP_ACP). Western ACP is 1252, which
// misreads CP1250/1251/... loc. Pick the ANSI code page from the text language (extend this
// table for new langs) or from bytes when Polish was packed into .int.
static UINT g_detectedLocCp;

static UINT CodePageForLangToken(const char* lang) {
    return OverlayCpForLang(lang);
}

static int LooksLikeCp1250A(const char* s, int n) {
    if (!s) return 0;
    if (n < 0) n = (int)strlen(s);
    for (int i = 0; i < n; i++) {
        unsigned char b = (unsigned char)s[i];
        // Unique vs CP1252/French: Ą ą ł Ź Ż
        if (b == 0xA5 || b == 0xB9 || b == 0xB3 || b == 0x8F || b == 0xAF)
            return 1;
    }
    return 0;
}

static int LooksLikeCp1251A(const char* s, int n) {
    if (!s) return 0;
    if (n < 0) n = (int)strlen(s);
    for (int i = 0; i < n; i++) {
        unsigned char b = (unsigned char)s[i];
        if (b == 0xA8 || b == 0xB8 || b == 0xAA || b == 0xBA)
            return 1;
    }
    return 0;
}

static UINT DetectLocCodePage(const char* s, int n) {
    if (LooksLikeCp1250A(s, n)) return 1250;
    if (LooksLikeCp1251A(s, n)) return 1251;
    return 0;
}

static UINT CodePageForAnsi(const char* s, int n) {
    char lang[16];
    EffectiveTextLanguage(lang, 16);
    UINT langCp = CodePageForLangToken(lang);
    if (langCp) return langCp;
    UINT det = DetectLocCodePage(s, n);
    if (det) {
        g_detectedLocCp = det;
        return det;
    }
    return g_detectedLocCp;
}

static UINT LocCodePage() {
    char lang[16];
    EffectiveTextLanguage(lang, 16);
    UINT cp = CodePageForLangToken(lang);
    if (cp) return cp;
    if (g_detectedLocCp) return g_detectedLocCp;
    return CP_ACP;
}

static UINT CodePageForBytes(const char* s, int n, UINT hint) {
    UINT cp = CodePageForAnsi(s, n);
    if (cp) return cp;
    return hint ? hint : CP_ACP;
}

static void FixOverlayWide(wchar_t* s, int n) {
    char lang[16];
    EffectiveGameLanguage(lang, 16);
    OverlayFixWide(s, n, lang);
}

static void ToWide(const char* src, wchar_t* dst, int n) {
    dst[0] = 0;
    if (!src || n < 2) return;
    UINT cp = CodePageForBytes(src, -1, LocCodePage());
    int m = MultiByteToWideChar(cp, 0, src, -1, dst, n);
    if (m <= 0) dst[0] = 0;
    dst[n - 1] = 0;
    char lang[16];
    EffectiveTextLanguage(lang, 16);
    OverlayFixWide(dst, n, lang);
}

static void ToWideUtf8(const char* src, wchar_t* dst, int n) {
    dst[0] = 0;
    if (!src || n < 2) return;
    int m = MultiByteToWideChar(CP_UTF8, 0, src, -1, dst, n);
    if (m <= 0) {
        ToWide(src, dst, n);
        return;
    }
    dst[n - 1] = 0;
}

static void StripTrailing(char* s) {
    int n = (int)strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r')) s[--n] = 0;
}

static int ContainsI(const char* hay, const char* needle) {
    if (!hay || !needle || !*needle) return 0;
    size_t n = strlen(needle);
    for (const char* p = hay; *p; p++) {
        size_t i = 0;
        while (i < n) {
            char a = p[i], b = needle[i];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (!a || a != b) break;
            i++;
        }
        if (i == n) return 1;
    }
    return 0;
}

enum { DLG_NORMAL = 0, DLG_INTERRO = 1, DLG_ECHELON = 2, DLG_SKIP = 3, DLG_PROP = 4 };

static int ContainsAny(const char* s, const char* const* pats, int n) {
    for (int i = 0; i < n; i++)
        if (ContainsI(s, pats[i])) return 1;
    return 0;
}

static int LocKind(const char* s) {
    if (!s || !*s) return DLG_NORMAL;
    static const char* kInterro[] = {
        "_Int", "P_01_Panama_VPOffice", "_backalleyinterro", "_interro",
        "_Jonginterro", "_NDTinterog"
    };
    static const char* kEchelon[] = {
        "_Communications", "_LambertComms", "_GCS_Timer",
        "_Penthouse_AlarmState", "_Penthouse_CamerasRestantes",
        "_Penthouse_Gnome_killed", "_Penthouse_Gnome_Lambert",
        "_Penthouse_Gnome_stunned", "_Lambert_Comm", "_Penthouse_SamIsAKiller",
        "_Displace01_AlarmCheck", "_Displace01_DHackSequence",
        "_Displace01_DHackSuccess", "_Displace01_Lambert", "_Displace01_NoKill",
        "_Displace01_Objectives", "_LambertConv", "_NuclearPlant_OBJ",
        "_Hokkaido_AlarmComms", "_Hokkaido_CommSummaries", "_Hokkaido_Helico",
        "_UNhq_BloodMessage", "_UNhq_Objectives", "_UNhq_Startingmessage",
        "_UNhq_Ventilationroomsg", "_HQcom", "_SeoulTwo_Laser", "_ComSummaries"
    };
    static const char* kSkip[] = {
        "_Popup", "_Objectives", "_Master", "_AlarmSystem", "_AlarmManager",
        "_AlarmCheck", "_Briefings"
    };
    static const char* kProp[] = {
        "_Propaganda", "_NK_Snippets", "_RadioPlay", "_RadioTV"
    };
    static const char* kInterroExclude[] = {
        "InteractiveObjects", "InteriorGardenChat", "Gnome_IntheDvorak"
    };
    if (ContainsAny(s, kInterro, (int)(sizeof kInterro / sizeof kInterro[0])) &&
        !ContainsAny(s, kInterroExclude, (int)(sizeof kInterroExclude / sizeof kInterroExclude[0])))
        return DLG_INTERRO;
    if (ContainsAny(s, kEchelon, (int)(sizeof kEchelon / sizeof kEchelon[0]))) return DLG_ECHELON;
    if (ContainsAny(s, kSkip, (int)(sizeof kSkip / sizeof kSkip[0]))) return DLG_SKIP;
    if (ContainsAny(s, kProp, (int)(sizeof kProp / sizeof kProp[0]))) return DLG_PROP;
    return DLG_NORMAL;
}

static int SkipDialogSection(const char* s) {
    if (!s || !*s) return 0;
    int k = LocKind(s);
    if (k == DLG_SKIP) return 1;
    if (k == DLG_ECHELON && !g_cfg.dialogShowEchelonComms) return 1;
    if (k == DLG_INTERRO && !g_cfg.dialogShowInterrogations) return 1;
    return 0;
}

static int ParseSpeechId(const char* key) {
    if (_strnicmp(key, "Speech_", 7) != 0) return -1;
    const char* p = key + 7;
    if (*p == '-') return -1;
    int v = 0;
    if (*p < '0' || *p > '9') return -1;
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; }
    if (*p == 'L' || *p == 'l') p++;
    if (*p && *p != ' ' && *p != '\t') return -1;
    return v;
}

static int SkipJunkValue(const char* v) {
    while (*v == ' ' || *v == '\t') v++;
    if (!*v) return 1;
    if (!_stricmp(v, "(null)")) return 1;
    if (!_strnicmp(v, "POPUP", 5)) return 1;
    return 0;
}

// A loc / bark file read whole. UTF-16 files (BOM FF FE or FE FF; some of the game's own, such as
// P_05_NuclearPlant.int) are turned into UTF-8 here; returns 1 when the text is UTF-8 that way.
static int LocTextUtf16ToUtf8(std::string& raw) {
    if (raw.size() < 2) return 0;
    const unsigned char b0 = (unsigned char)raw[0], b1 = (unsigned char)raw[1];
    const bool le = b0 == 0xFF && b1 == 0xFE, be = b0 == 0xFE && b1 == 0xFF;
    if (!le && !be) return 0;
    const size_t wn = (raw.size() - 2) / 2;
    std::wstring w(wn, L'\0');
    for (size_t i = 0; i < wn; i++) {
        const unsigned char lo = (unsigned char)raw[2 + i * 2 + (be ? 1 : 0)];
        const unsigned char hi = (unsigned char)raw[2 + i * 2 + (be ? 0 : 1)];
        w[i] = (wchar_t)(lo | (hi << 8));
    }
    std::string out;
    if (wn) {
        const int cb = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)wn, 0, 0, 0, 0);
        if (cb > 0) {
            out.resize((size_t)cb);
            WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)wn, &out[0], cb, 0, 0);
        }
    }
    raw.swap(out);
    return 1;
}

// One line of a text buffer: [p, *lineEnd) up to a line break or NUL; returns where the next line
// starts (past the breaks and NULs, so a stray NUL never stalls the scan).
static const char* NextTextLine(const char* p, const char* end, const char** lineEnd) {
    const char* e = p;
    while (e < end && *e && *e != '\n' && *e != '\r') e++;
    *lineEnd = e;
    while (e < end && (!*e || *e == '\n' || *e == '\r')) e++;
    return e;
}

static void LoadLocBuffer(const char* data, size_t sz, int utf8 = 0) {
    if (!data || !sz) return;
    const char* p = data;
    const char* end = data + sz;
    if (sz >= 3 && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
    char section[96] = {};
    while (p < end) {
        const char* e;
        const char* next = NextTextLine(p, end, &e);
        char line[1024];
        int n = (int)(e - p);
        if (n > (int)sizeof(line) - 1) n = (int)sizeof(line) - 1;
        memcpy(line, p, n); line[n] = 0;
        p = next;
        StripTrailing(line);
        if (line[0] == ';' || line[0] == '#' || !line[0]) continue;
        if (line[0] == '[') {
            char* rb = strchr(line, ']');
            if (!rb) continue;
            *rb = 0;
            snprintf(section, sizeof section, "%s", line + 1);
            continue;
        }
        if (!section[0] || SkipDialogSection(section)) continue;
        if (!_strnicmp(line, "POPUP", 5)) continue;
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        StripTrailing(line);
        int id = ParseSpeechId(line);
        if (id < 0) continue;
        const char* val = eq + 1;
        while (*val == ' ' || *val == '\t') val++;
        if (SkipJunkValue(val)) continue;
        LocLine L = {};
        snprintf(L.section, sizeof L.section, "%s", section);
        L.id = id;
        if (utf8) {
            ToWideUtf8(val, L.text, 768);
            char lang[16];
            EffectiveTextLanguage(lang, 16);
            OverlayFixWide(L.text, 768, lang);   // as ToWide does
        } else {
            ToWide(val, L.text, 768);
        }
        if (!L.text[0]) continue;
        g_loc.push_back(L);
    }
}

static void LoadLocFile(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return;
    std::string raw;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        raw.append(buf, n);
        if (raw.size() > 8 * 1024 * 1024) break;
    }
    fclose(f);
    if (raw.empty()) return;
    const int utf8 = LocTextUtf16ToUtf8(raw);
    LoadLocBuffer(raw.c_str(), raw.size(), utf8);
}

static void ExeDir(char* out, int n);
static void DllDir(char* out, int n);

static void LowerPlayKey(char* s) {
    for (; *s; s++)
        if (*s >= 'A' && *s <= 'Z') *s = (char)(*s - 'A' + 'a');
}

static void LoadBarkBuffer(const char* data, size_t sz) {
    if (!data || !sz) return;
    const char* p = data;
    const char* end = data + sz;
    if (sz >= 3 && (unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF)
        p += 3;
    char section[96] = {};
    while (p < end) {
        const char* e;
        const char* next = NextTextLine(p, end, &e);
        char line[1024];
        int n = (int)(e - p);
        if (n > (int)sizeof(line) - 1) n = (int)sizeof(line) - 1;
        memcpy(line, p, n); line[n] = 0;
        p = next;
        StripTrailing(line);
        if (line[0] == ';' || line[0] == '#' || !line[0]) continue;
        if (line[0] == '[') {
            char* rb = strchr(line, ']');
            if (!rb) continue;
            *rb = 0;
            snprintf(section, sizeof section, "%s", line + 1);
            continue;
        }
        if (section[0] && _stricmp(section, "P_Barks") != 0) continue;
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        StripTrailing(line);
        if (_strnicmp(line, "Play_", 5) != 0) continue;
        const char* val = eq + 1;
        while (*val == ' ' || *val == '\t') val++;
        if (SkipJunkValue(val)) continue;
        BarkLine L = {};
        snprintf(L.play, sizeof L.play, "%s", line);
        LowerPlayKey(L.play);
        ToWideUtf8(val, L.text, 768);
        if (!L.text[0] || !wcscmp(L.text, L"(null)")) continue;
        g_barks.push_back(L);
    }
}

#include "dialog_hids.inc"

static int HidIdCmp(const void* a, const void* b) {
    DWORD ha = *(const DWORD*)a;
    DWORD hb = *(const DWORD*)b;
    return (ha > hb) - (ha < hb);
}

static const char* HidToPlay(DWORD hid) {
    if (!hid || kBarkHidN < 1) return 0;
    const DWORD* hit = (const DWORD*)bsearch(&hid, kBarkHid, (size_t)kBarkHidN,
                                             sizeof(DWORD), HidIdCmp);
    if (!hit) return 0;
    int i = (int)(hit - kBarkHid);
    return kBarkHidStr + kBarkHidOff[i];
}

static int LoadBarkPath(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    std::string raw;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        raw.append(buf, n);
        if (raw.size() > 8 * 1024 * 1024) break;
    }
    fclose(f);
    if (raw.empty()) return 0;
    LocTextUtf16ToUtf8(raw);   // barks are read as UTF-8
    size_t before = g_barks.size();
    LoadBarkBuffer(raw.c_str(), raw.size());
    return g_barks.size() > before ? 1 : 0;
}

static void LoadBarkFiles(const char* lang) {
    g_barks.clear();
    const char* use = (lang && lang[0]) ? lang : "int";
    char base[MAX_PATH] = {}, path[MAX_PATH] = {};
    SystemDir(base, MAX_PATH);
    if (!base[0]) {
        DllDir(base, MAX_PATH);
        if (!base[0]) ExeDir(base, MAX_PATH);
    }
    snprintf(path, sizeof path, "%sLocalization\\Barks\\P_Barks.%s", base, use);
    if (!LoadBarkPath(path) && _stricmp(use, "int") != 0) {
        snprintf(path, sizeof path, "%sLocalization\\Barks\\P_Barks.int", base);
        LoadBarkPath(path);
    }
}

static void ReadSettingsLanguage(char* out, int n) {
    snprintf(out, n, "int");
    char exe[MAX_PATH];
    GetModuleFileNameA(NULL, exe, MAX_PATH);
    char* slash = strrchr(exe, '\\');
    if (slash) slash[1] = 0;
    const char* files[] = {"Settings.ini", "SplinterCell3User.ini", "SplinterCell3.ini", "Default.ini"};
    for (int i = 0; i < 4; i++) {
        char path[MAX_PATH];
        snprintf(path, sizeof path, "%s%s", exe, files[i]);
        char buf[32] = {};
        GetPrivateProfileStringA("Localization", "Language", "", buf, sizeof buf, path);
        if (!buf[0] || !_stricmp(buf, "None"))
            GetPrivateProfileStringA("Engine.Engine", "Language", "", buf, sizeof buf, path);
        if (!buf[0] || !_stricmp(buf, "None"))
            GetPrivateProfileStringA("Core.System", "Language", "", buf, sizeof buf, path);
        if (buf[0] && _stricmp(buf, "None")) {
            snprintf(out, n, "%s", buf);
            break;
        }
    }
    for (char* q = out; *q; q++) {
        if (*q >= 'A' && *q <= 'Z') *q = (char)(*q - 'A' + 'a');
    }
}

static void ReadTextLanguage(char* out, int n) {
    if (g_cfg.textLangOverride[0]) {
        snprintf(out, n, "%s", g_cfg.textLangOverride);
        return;
    }
    ReadSettingsLanguage(out, n);
}

static void ReadAudioLanguage(char* out, int n) {
    if (g_cfg.audioLangOverride[0]) {
        snprintf(out, n, "%s", g_cfg.audioLangOverride);
        return;
    }
    ReadSettingsLanguage(out, n);
}

static void ReadGameLanguage(char* out, int n) {
    if (g_cfg.dialogLangOverride[0]) {
        snprintf(out, n, "%s", g_cfg.dialogLangOverride);
        return;
    }
    ReadTextLanguage(out, n);
}

static void ExeDir(char* out, int n) {
    GetModuleFileNameA(NULL, out, n);
    char* slash = strrchr(out, '\\');
    if (slash) slash[1] = 0;
    else out[0] = 0;
}

static void DllDir(char* out, int n) {
    HMODULE mods[3] = {
        GetModuleHandleA("AVIFIL32.dll"),
        GetModuleHandleA("Remaster.dll"),
        GetModuleHandleA(NULL)
    };
    for (int i = 0; i < 3; i++) {
        if (!mods[i]) continue;
        GetModuleFileNameA(mods[i], out, n);
        char* slash = strrchr(out, '\\');
        if (slash) {
            slash[1] = 0;
            return;
        }
    }
    out[0] = 0;
}

static int LocFileReadable(const char* path) {
    DWORD attr = GetFileAttributesA(path);
    if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) return 1;
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static int ProbeLocDir(const char* dir, const char* lang) {
    char test[MAX_PATH];
    snprintf(test, sizeof test, "%sP_01_Lighthouse.%s", dir, lang);
    if (LocFileReadable(test)) return 1;
    snprintf(test, sizeof test, "%sP_01_Lighthouse.int", dir);
    if (LocFileReadable(test)) return 1;
    snprintf(test, sizeof test, "%sP_00_Training.int", dir);
    return LocFileReadable(test);
}

static int FindLocDir(char* out, int n, const char* lang) {
    // Prefer System\Localization\ (exe dir), then legacy UMD-mirrored paths.
    const char* rel[] = {
        "Localization\\",
        "..\\Data\\System\\Localization\\",
        "Data\\System\\Localization\\",
        "..\\Localization\\",
    };
    char cur[MAX_PATH];
    SystemDir(cur, MAX_PATH);
    if (!cur[0]) ExeDir(cur, MAX_PATH);
    for (int up = 0; up < 4 && cur[0]; up++) {
        for (int i = 0; i < 4; i++) {
            char cand[MAX_PATH];
            snprintf(cand, sizeof cand, "%s%s", cur, rel[i]);
            if (ProbeLocDir(cand, lang)) {
                snprintf(out, n, "%s", cand);
                return 1;
            }
        }
        if (up == 0) {
            // Also try relative to CWD / bare rel for tools.
            for (int i = 0; i < 4; i++) {
                if (ProbeLocDir(rel[i], lang)) {
                    snprintf(out, n, "%s", rel[i]);
                    return 1;
                }
            }
        }
        char* slash = strrchr(cur, '\\');
        if (!slash) break;
        *slash = 0;
        slash = strrchr(cur, '\\');
        if (!slash) break;
        slash[1] = 0;
    }
    return 0;
}

static const char* kLocStem[] = {
    "P_00_Training", "P_00_Training_COOP", "P_01_Lighthouse", "P_01_Panama",
    "P_02_CargoShip", "P_02_seoulthree", "P_03_Bank", "P_03_ChemBunker",
    "P_04_GCS", "P_04_Penthouse", "P_05_Displace01", "P_05_NuclearPlant",
    "P_06_Hokkaido", "P_07_Battery", "P_07_UNhq", "P_08_SeoulOne",
    "P_09_SeoulTwo", "P_10_Bathhouse", "P_10_BathHouse", "P_11_KokuboSosho",
};

#include "dialog_sections.inc"
#include "dialog_speakers.inc"
#include "dialog_cues.inc"
#include "dialog_native.inc"

static int LocSectionIndex(const char* section) {
    if (!section || !section[0]) return -1;
    int nsec = (int)(sizeof kLocSection / sizeof kLocSection[0]);
    for (int i = 0; i < nsec; i++)
        if (!_stricmp(kLocSection[i], section)) return i;
    return -1;
}

static int SectionHasSpeech(const char* section) {
    int idx = LocSectionIndex(section);
    if (idx < 0) return 0;
    return kLocFileOrder[kLocFileOrderOff[idx]] != 0;
}

static int IntSpeakerLookup(const char* section, int id, wchar_t* out, int n) {
    out[0] = 0;
    if (!section || id < 0 || n < 2) return 0;
    int sec = LocSectionIndex(section);
    if (sec < 0) return 0;
    int lo = 0, hi = kIntSpkN - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        int c = (int)kIntSpkSec[mid] - sec;
        if (!c) c = (int)kIntSpkId[mid] - id;
        if (c < 0) lo = mid + 1;
        else if (c > 0) hi = mid - 1;
        else {
            ToWide(kIntSpkPool[kIntSpkName[mid]], out, n);
            return 1;
        }
    }
    return 0;
}

static int LocalizeReady();
static void FillLocSpeakersFromInt();
static int GameIsPaused();
static void TrimSpeakerName(wchar_t* name, int n);
static void BuildCueMap();
static const CueBind* FindCue(const wchar_t* soundName);
static void SpeakerFromIntLine(const wchar_t* intText, wchar_t* speaker, int sn);
static void BodyFromLocLine(const wchar_t* locText, wchar_t* body, int bn);

static void LoadLocLanguage(const char* lang) {
    g_loc.clear();
    g_cues.clear();
    g_barks.clear();
    g_cueMapReady = 0;
    memset(g_missionLocLoaded, 0, sizeof g_missionLocLoaded);
    g_locLang[0] = 0;
    g_locDir[0] = 0;
    FindLocDir(g_locDir, MAX_PATH, lang);
    snprintf(g_locLang, sizeof g_locLang, "%s", lang);
    LoadBarkFiles(lang);
}

static void EnsureLoc() {
    if (g_locInited) return;
    char lang[16];
    EffectiveGameLanguage(lang, 16);
    if (!lang[0]) snprintf(lang, sizeof lang, "int");
    LoadLocLanguage(lang);
    g_locInited = 1;
}

static void EnsureBarks() {
    EnsureLoc();
    if (!g_barks.empty()) return;
    char lang[16];
    EffectiveGameLanguage(lang, 16);
    if (!lang[0]) snprintf(lang, sizeof lang, "int");
    LoadBarkFiles(lang);
}

static void SplitSpeaker(const wchar_t* in, wchar_t* speaker, int sn, wchar_t* body, int bn);

static int SoundMission(const wchar_t* name) {
    const wchar_t* leaf = NameLeaf(name);
    static const wchar_t* tags[] = { L"CNV_", L"INT_", L"SPC_", L"COM_", L"SRC_" };
    for (int t = 0; t < 5; t++) {
        const wchar_t* p = wcsstr(leaf, tags[t]);
        if (!p) continue;
        p += 4;
        if (p[0] >= L'0' && p[0] <= L'9' && p[1] >= L'0' && p[1] <= L'9')
            return (p[0] - L'0') * 10 + (p[1] - L'0');
    }
    return -1;
}

static int SoundCueStem(const wchar_t* name, char* out, int n) {
    out[0] = 0;
    if (!name || n < 8) return 0;
    const wchar_t* leaf = NameLeaf(name);
    static const wchar_t* tags[] = { L"CNV_", L"INT_", L"SPC_", L"COM_", L"SRC_" };
    const wchar_t* p = 0;
    for (int t = 0; t < 5; t++) {
        p = wcsstr(leaf, tags[t]);
        if (p) break;
    }
    if (!p) return 0;
    int i = 0;
    while (p[i] && i < n - 1) {
        wchar_t c = p[i];
        if (c == L'_') {
            int und = 0;
            for (int k = 0; k < i; k++) if (out[k] == '_') und++;
            if (und >= 2) break;
        }
        if ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
            (c >= L'0' && c <= L'9') || c == L'_')
            out[i++] = (char)c;
        else break;
    }
    out[i] = 0;
    return out[0] && strchr(out, '_') ? 1 : 0;
}

static const char* LookupCueSection(const char* stem, const char* hint) {
    if (!stem || !stem[0]) return 0;
    int n = (int)(sizeof kCueStem / sizeof kCueStem[0]);
    const char* hit = 0;
    int nhit = 0;
    int hintOk = 0;
    for (int i = 0; i < n; i++) {
        if (_stricmp(kCueStem[i], stem) != 0) continue;
        nhit++;
        hit = kCueSection[i];
        if (hint && hint[0] && !_stricmp(kCueSection[i], hint)) hintOk = 1;
    }
    if (nhit == 1) return hit;
    if (nhit > 1 && hintOk) return hint;
    return 0;
}

static int FileOrderSpeechId(const char* section, int line1) {
    if (!section || line1 < 1) return -1;
    int idx = LocSectionIndex(section);
    if (idx < 0) return -1;
    const unsigned short* p = kLocFileOrder + kLocFileOrderOff[idx];
    int n = 0;
    while (p[n]) n++;
    if (n < 1) return -1;
    if (line1 > n) return -1;
    return p[line1 - 1];
}

static int  g_dlgPri;
// Overlay priority. Idle reads as PRI_WT, so walkie-talkie chatter (quiet radio) only shows
// when nothing else is on screen and never replaces another line.
enum { PRI_WT = 0, PRI_BARK = 1, PRI_COM = 2, PRI_PROP = 3, PRI_CNV = 4, PRI_INT = 5 };
enum { BARK_LEAF_WT = 1, BARK_LEAF_NATIVE = 2 };   // ShowDialogLine barkFlags

// A bark may cut an NPC conversation line: in game the conversation is stopped by the
// alert (guard sees Fisher, hears a noise). Echelon comms, interrogations and props always
// play in full, so barks never cover those.
static int PriBlocked(int pri, int cur) {
    if (pri >= cur) return 0;
    if (pri == PRI_BARK && cur == PRI_CNV) return 0;
    return 1;
}

static int OverlayPriNow() {
    EnsureDlgLock();
    DWORD now = GetTickCount();
    EnterCriticalSection(&g_dlgLock);
    int pri = (now < g_dlgHideAt) ? g_dlgPri : PRI_WT;
    LeaveCriticalSection(&g_dlgLock);
    return pri;
}

static const wchar_t* WcsFindPlay(const wchar_t* name) {
    if (!name) return 0;
    for (const wchar_t* s = name; *s; s++) {
        if ((s[0] == L'P' || s[0] == L'p') && (s[1] == L'l' || s[1] == L'L') &&
            (s[2] == L'a' || s[2] == L'A') && (s[3] == L'y' || s[3] == L'Y') && s[4] == L'_')
            return s;
    }
    return 0;
}

static int IsBarkPlayName(const wchar_t* name) {
    if (!name) return 0;
    if (wcsstr(name, L"Stop_") || wcsstr(name, L"Org_")) return 0;
    if (wcsstr(name, L"CNV_") || wcsstr(name, L"INT_") || wcsstr(name, L"SPC_") ||
        wcsstr(name, L"SRC_") || wcsstr(name, L"COM_") || wcsstr(name, L"BRF_"))
        return 0;
    return WcsFindPlay(name) != 0;
}

static int BarkNatLetter(wchar_t c) {
    return c == L'U' || c == L'u' || c == L'J' || c == L'j' ||
           c == L'K' || c == L'k' || c == L'S' || c == L's';
}

static int IsNpcBarkName(const wchar_t* name) {
    if (!name || wcsstr(name, L"Stop_") || wcsstr(name, L"Org_")) return 0;
    if (wcsstr(name, L"SCX_Barks") || wcsstr(name, L"Coop_Npc_Barks")) return 1;
    const wchar_t* p = WcsFindPlay(name);
    if (!p) return 0;
    if (!_wcsnicmp(p, L"Play_random_", 12)) p += 12;
    else p += 5;
    int ex = (p[0] == L'E' || p[0] == L'e') && (p[1] == L'X' || p[1] == L'x');
    int in = (p[0] == L'I' || p[0] == L'i') && (p[1] == L'N' || p[1] == L'n');
    return (ex || in) && BarkNatLetter(p[2]) && p[3] == L'_';
}

static int DialogPri(const wchar_t* sname, const char* section) {
    int k = LocKind(section);
    if (k == DLG_INTERRO || (sname && wcsstr(sname, L"INT_"))) return PRI_INT;
    if (k == DLG_ECHELON || (sname && wcsstr(sname, L"COM_"))) return PRI_COM;
    if (k == DLG_PROP) return PRI_PROP;
    if (sname && (wcsstr(sname, L"CNV_") || wcsstr(sname, L"SPC_") || wcsstr(sname, L"SRC_")))
        return PRI_CNV;
    if (sname && IsBarkPlayName(sname)) return PRI_BARK;
    return PRI_CNV;
}

static int SectionMission(const char* section) {
    if (!section) return -1;
    if ((section[0] == 'P' || section[0] == 'p') && section[1] == '_' &&
        section[2] >= '0' && section[2] <= '9' && section[3] >= '0' && section[3] <= '9' &&
        section[4] == '_')
        return (section[2] - '0') * 10 + (section[3] - '0');
    return -1;
}

static int SoundLineId(const wchar_t* name);
static void ResolveLocSection(char* section, int n);

// g_loc holds thousands of 1.7 KB rows and grows as mission files load; SpeakerColorIndex
// alone asks for up to 160 ids per shown line. Keep an id-sorted index (rebuilt when g_loc
// changes) instead of scanning the whole table each time.
struct LocIdx { int id; int idx; };
static std::vector<LocIdx> g_locIdx;
static const LocLine* g_locIdxBase;
static size_t g_locIdxN;

static void EnsureLocIndex() {
    if (g_locIdxN == g_loc.size() && g_locIdxBase == (g_loc.empty() ? 0 : &g_loc[0])) return;
    EnsureDlgLock();   // sound thread (leaf hook) and game thread can both get here first
    EnterCriticalSection(&g_dlgLock);
    if (g_locIdxN == g_loc.size() && g_locIdxBase == (g_loc.empty() ? 0 : &g_loc[0])) {
        LeaveCriticalSection(&g_dlgLock);
        return;
    }
    g_locIdx.resize(g_loc.size());
    for (size_t i = 0; i < g_loc.size(); i++) { g_locIdx[i].id = g_loc[i].id; g_locIdx[i].idx = (int)i; }
    std::stable_sort(g_locIdx.begin(), g_locIdx.end(),
                     [](const LocIdx& a, const LocIdx& b) { return a.id < b.id; });
    g_locIdxN = g_loc.size();
    g_locIdxBase = g_loc.empty() ? 0 : &g_loc[0];
    LeaveCriticalSection(&g_dlgLock);
}

static const LocLine* FindLocBySectionId(const char* section, int id) {
    if (!section || !section[0] || id < 0 || g_loc.empty()) return 0;
    EnsureLocIndex();
    size_t lo = 0, hi = g_locIdx.size();
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (g_locIdx[mid].id < id) lo = mid + 1; else hi = mid;
    }
    for (; lo < g_locIdx.size() && g_locIdx[lo].id == id; lo++) {   // same order as the old scan
        const LocLine* L = &g_loc[g_locIdx[lo].idx];
        if (!_stricmp(L->section, section)) return L;
    }
    return 0;
}

static int CueSpeakerCode(const char* play, char* out, int n) {
    out[0] = 0;
    if (!play || n < 3) return 0;
    const char* us = 0;
    for (const char* p = play; *p; p++)
        if (*p == '_') us = p;
    if (!us || !us[1]) return 0;
    const char* p = us + 1;
    while (*p >= '0' && *p <= '9') p++;
    int i = 0;
    while (p[i] && i < n - 1) {
        char c = p[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) i++;
        else if ((c >= '0' && c <= '9') && i > 0) i++;
        else break;
    }
    if (i < 2 || i > 8) return 0;
    memcpy(out, p, (size_t)i);
    out[i] = 0;
    return 1;
}

// The speaker for a cue code: its first letters name him (Fis, FisB, Fis2: FISHER; Lam: LAMBERT).
static int GuessCueSpeaker(const char* code, wchar_t* out, int n) {
    out[0] = 0;
    if (!code || !code[0] || n < 2) return 0;
    static const struct { const char* code; const wchar_t* name; } kMap[] = {
        { "Fis", L"FISHER" },
        { "Lam", L"LAMBERT" },
        { "Gri", L"GRIMSDOTTIR" },
        { "Red", L"REDDING" },
        { "Tur", L"TURTLE" },
        { "Par", L"PARTRIDGE" },
        { "Pil", L"PILOT" },
        { "She", L"SHETLAND" },
        { "Oto", L"OTOMO" },
    };
    for (int i = 0; i < (int)(sizeof kMap / sizeof kMap[0]); i++) {
        if (_strnicmp(kMap[i].code, code, strlen(kMap[i].code)) != 0) continue;
        wcsncpy(out, kMap[i].name, n - 1);
        out[n - 1] = 0;
        return 1;
    }
    return 0;
}

static int SpeakerColorIndex(const char* section, const wchar_t* name, const char* cueCode) {
    int n = g_cfg.dialogSpeakerColorN;
    if (n < 1) n = MAX_DLG_SPEAKERS;
    if (n > MAX_DLG_SPEAKERS) n = MAX_DLG_SPEAKERS;
    if (cueCode && cueCode[0]) {
        char codes[MAX_DLG_SPEAKERS][12];
        int nc = 0;
        if (section && section[0]) {
            int nplay = (int)(sizeof kPlayName / sizeof kPlayName[0]);
            for (int i = 0; i < nplay && nc < MAX_DLG_SPEAKERS; i++) {
                if (_stricmp(kPlaySection[i], section) != 0) continue;
                char code[12];
                if (!CueSpeakerCode(kPlayName[i], code, 12)) continue;
                int seen = 0;
                for (int k = 0; k < nc; k++)
                    if (!_stricmp(codes[k], code)) { seen = 1; break; }
                if (seen) continue;
                snprintf(codes[nc], 12, "%s", code);
                nc++;
            }
        }
        for (int i = 0; i < nc; i++)
            if (!_stricmp(codes[i], cueCode)) return i % n;
        const char* sec = section && section[0] ? section : "";
        if (_stricmp(g_colorSec, sec) != 0) {
            snprintf(g_colorSec, sizeof g_colorSec, "%s", sec);
            g_colorExtraN = 0;
        }
        for (int i = 0; i < g_colorExtraN; i++)
            if (!_stricmp(g_colorExtra[i], cueCode))
                return (nc + i) % n;
        if (g_colorExtraN < MAX_DLG_SPEAKERS) {
            snprintf(g_colorExtra[g_colorExtraN], 12, "%s", cueCode);
            int idx = (nc + g_colorExtraN) % n;
            g_colorExtraN++;
            return idx;
        }
        return nc % n;
    }
    if (!name || !name[0]) return 0;
    wchar_t want[64];
    wcsncpy(want, name, 63);
    want[63] = 0;
    TrimSpeakerName(want, 64);
    if (!want[0]) return 0;
    wchar_t names[MAX_DLG_SPEAKERS][64];
    int nnames = 0;
    // The speaker list only depends on the section and the loaded loc rows: cache it.
    static char cacheSec[96];
    static size_t cacheLocN = (size_t)-1;
    static const LocLine* cacheLocBase;
    static wchar_t cacheNames[MAX_DLG_SPEAKERS][64];
    static int cacheN;
    const LocLine* locBase = g_loc.empty() ? 0 : &g_loc[0];
    int cached = section && section[0] && cacheLocN == g_loc.size() && cacheLocBase == locBase &&
                 !_stricmp(cacheSec, section);
    if (cached) {
        nnames = cacheN;
        memcpy(names, cacheNames, sizeof names);
    }
    if (!cached && section && section[0]) {
        for (int line = 1; line <= 160 && nnames < MAX_DLG_SPEAKERS; line++) {
            int sid = FileOrderSpeechId(section, line);
            if (sid < 0) break;
            const LocLine* L = FindLocBySectionId(section, sid);
            wchar_t sp[64], body[8];
            const wchar_t* spn = 0;
            wchar_t locSp[64] = {};
            if (L && L->speaker[0]) {
                wcsncpy(locSp, L->speaker, 63);
                locSp[63] = 0;
                TrimSpeakerName(locSp, 64);
                spn = locSp;
            }
            if ((!spn || !spn[0]) && L && L->text[0]) {
                SplitSpeaker(L->text, sp, 64, body, 8);
                if (sp[0]) spn = sp;
            }
            if (!spn || !spn[0]) {
                IntSpeakerLookup(section, sid, sp, 64);
                if (sp[0]) spn = sp;
            }
            if (!spn || !spn[0]) continue;
            wchar_t got[64];
            wcsncpy(got, spn, 63);
            got[63] = 0;
            TrimSpeakerName(got, 64);
            if (!got[0]) continue;
            int seen = 0;
            for (int i = 0; i < nnames; i++)
                if (!_wcsicmp(names[i], got)) { seen = 1; break; }
            if (seen) continue;
            wcsncpy(names[nnames], got, 63);
            names[nnames][63] = 0;
            nnames++;
        }
        if (!nnames) {
            for (size_t i = 0; i < g_loc.size() && nnames < MAX_DLG_SPEAKERS; i++) {
                if (_stricmp(g_loc[i].section, section) != 0) continue;
                wchar_t sp[64], body[8];
                const wchar_t* spn = g_loc[i].speaker;
                if (!spn[0]) {
                    SplitSpeaker(g_loc[i].text, sp, 64, body, 8);
                    if (sp[0]) spn = sp;
                }
                if (!spn[0]) {
                    IntSpeakerLookup(section, g_loc[i].id, sp, 64);
                    if (sp[0]) spn = sp;
                }
                if (!spn[0]) continue;
                wchar_t got[64];
                wcsncpy(got, spn, 63);
                got[63] = 0;
                TrimSpeakerName(got, 64);
                if (!got[0]) continue;
                int seen = 0;
                for (int k = 0; k < nnames; k++)
                    if (!_wcsicmp(names[k], got)) { seen = 1; break; }
                if (seen) continue;
                wcsncpy(names[nnames], got, 63);
                names[nnames][63] = 0;
                nnames++;
            }
        }
        snprintf(cacheSec, sizeof cacheSec, "%s", section);
        cacheLocN = g_loc.size();
        cacheLocBase = locBase;
        cacheN = nnames;
        memcpy(cacheNames, names, sizeof names);
    }
    for (int i = 0; i < nnames; i++)
        if (!_wcsicmp(names[i], want)) return i % n;
    return nnames % n;
}

static int EndsWithI(const char* s, const char* suf) {
    if (!s || !suf || !*suf) return 0;
    int ns = (int)strlen(s), n = (int)strlen(suf);
    if (n < 1 || ns < n) return 0;
    return !_stricmp(s + ns - n, suf);
}

static int UniqueSectionByNeedle(int mission, const char* needle, char* out, int n) {
    if (!needle || !needle[0] || !out || n < 8) return 0;
    int nlen = (int)strlen(needle);
    if (nlen < 5) return 0;
    int nsec = (int)(sizeof kLocSection / sizeof kLocSection[0]);
    int found = -1, nfound = 0;
    for (int i = 0; i < nsec; i++) {
        if (mission >= 0 && SectionMission(kLocSection[i]) != mission) continue;
        if (!SectionHasSpeech(kLocSection[i])) continue;
        if (LocKind(kLocSection[i]) == DLG_SKIP) continue;
        if (!ContainsI(kLocSection[i], needle) && !EndsWithI(kLocSection[i], needle))
            continue;
        found = i;
        nfound++;
    }
    if (nfound != 1) return 0;
    snprintf(out, n, "%s", kLocSection[found]);
    return 1;
}

static int PickCnvSection(char* sec, int n, const char* hint, const wchar_t* soundName) {
    if (!sec || n < 8 || !soundName) return 0;
    sec[0] = 0;
    char stem[32] = {};
    char hintSec[96] = {};
    if (hint && hint[0]) {
        snprintf(hintSec, sizeof hintSec, "%s", hint);
        ResolveLocSection(hintSec, 96);
    }
    if (!SoundCueStem(soundName, stem, 32)) return 0;
    const char* byCue = LookupCueSection(stem, hintSec[0] ? hintSec : 0);
    if (!byCue) return 0;
    if (SkipDialogSection(byCue)) return 0;
    snprintf(sec, n, "%s", byCue);
    return 1;
}

static void TrimSpeakerName(wchar_t* name, int n) {
    if (!g_cfg.dialogSpeakerTrim || !name || !name[0] || n < 2) return;
    wchar_t* last = 0;
    for (wchar_t* p = name; *p; p++)
        if (*p == L'_') last = p;
    if (!last || !last[1]) return;
    wchar_t tmp[64];
    wcsncpy(tmp, last + 1, 63);
    tmp[63] = 0;
    wcsncpy(name, tmp, n - 1);
    name[n - 1] = 0;
}

static int SpeakerNameChar(wchar_t c) {
    if ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
        (c >= L'0' && c <= L'9') || c == L'_' || c == L' ' || c == L'.')
        return 1;
    // ASCII / typographic apostrophes (e.g. O'DELL)
    return c == 0x27 || c == 0x2019 || c == 0x2018 || c == 0x02BC;
}

static void SplitSpeaker(const wchar_t* in, wchar_t* speaker, int sn, wchar_t* body, int bn) {
    speaker[0] = 0; body[0] = 0;
    if (!in || !in[0] || sn < 2 || bn < 2) return;
    if (in[0] == L'-') {
        const wchar_t* end = 0;
        int ok = 1;
        for (const wchar_t* p = in + 1; *p && (p - in) < 64; p++) {
            if (*p == L'-') { end = p; break; }
            if (!SpeakerNameChar(*p)) { ok = 0; break; }
        }
        if (ok && end && end > in + 1) {
            int n = (int)(end - (in + 1));
            if (n < sn - 1) {
                wcsncpy(speaker, in + 1, n);
                speaker[n] = 0;
                const wchar_t* rest = end + 1;
                while (*rest == L' ' || *rest == L'\t') rest++;
                wcsncpy(body, rest, bn - 1);
                body[bn - 1] = 0;
                return;
            }
        }
    }
    const wchar_t* colon = 0;
    for (const wchar_t* p = in; *p && (p - in) < 48; p++) {
        if (*p == L':') { colon = p; break; }
        if (*p == L'-' && p > in && p[1] == L' ') { colon = p; break; }
    }
    if (!colon) { wcsncpy(body, in, bn - 1); body[bn - 1] = 0; return; }
    int n = (int)(colon - in);
    while (n > 0 && (in[n - 1] == L' ' || in[n - 1] == L'\t')) n--;
    int ok = n > 0 && n < sn - 1;
    for (int i = 0; ok && i < n; i++)
        if (!SpeakerNameChar(in[i])) ok = 0;
    if (!ok) { wcsncpy(body, in, bn - 1); body[bn - 1] = 0; return; }
    wcsncpy(speaker, in, n); speaker[n] = 0;
    const wchar_t* rest = colon + 1;
    while (*rest == L' ' || *rest == L'\t') rest++;
    wcsncpy(body, rest, bn - 1); body[bn - 1] = 0;
}

static int SoundLineId(const wchar_t* name) {
    const wchar_t* leaf = NameLeaf(name);
    if (!leaf || !leaf[0]) return -1;
    const wchar_t* us = 0;
    for (const wchar_t* p = leaf; *p; p++)
        if (*p == L'_') us = p;
    if (!us || !us[1] || us[1] < L'0' || us[1] > L'9') return -1;
    int v = 0;
    for (const wchar_t* p = us + 1; *p >= L'0' && *p <= L'9'; p++)
        v = v * 10 + (*p - L'0');
    return v > 0 ? v : -1;
}

static int IsDialogSoundName(const wchar_t* name) {
    if (!name) return 0;
    if (wcsstr(name, L"Stop_") || wcsstr(name, L"BRF_")) return 0;
    if (wcsstr(name, L"COM_")) return g_cfg.dialogShowEchelonComms;
    if (wcsstr(name, L"INT_")) return g_cfg.dialogShowInterrogations;
    if (wcsstr(name, L"CNV_") || wcsstr(name, L"SPC_") || wcsstr(name, L"SRC_")) return 1;
    return wcsstr(name, L"SCX_Voice") != 0;
}

static void SectionFromPattern(void* obj, char* out, int n) {
    out[0] = 0;
    if (!obj) return;
    wchar_t buf[256];
    if (!ObjName(obj, buf, 256) || !buf[0]) return;
    const wchar_t* sp = wcschr(buf, L' ');
    if (sp && sp > buf) {
        char cls[96] = {};
        int cn = (int)(sp - buf);
        if (cn > 95) cn = 95;
        WideCharToMultiByte(CP_ACP, 0, buf, cn, cls, 96, 0, 0);
        cls[cn] = 0;
        if (LocSectionIndex(cls) >= 0) {
            snprintf(out, n, "%s", cls);
            return;
        }
    }
    const wchar_t* path = buf;
    if (sp) path = sp + 1;
    wchar_t pkg[80] = {}, inst[80] = {};
    const wchar_t* dot = wcschr(path, L'.');
    if (dot) {
        int pn = (int)(dot - path);
        if (pn > 79) pn = 79;
        wcsncpy(pkg, path, pn); pkg[pn] = 0;
        wcsncpy(inst, dot + 1, 79); inst[79] = 0;
        wchar_t* d2 = wcschr(inst, L'.');
        if (d2) wcsncpy(inst, d2 + 1, 79);
    } else {
        wcsncpy(inst, path, 79); inst[79] = 0;
    }
    int il = (int)wcslen(inst);
    while (il > 0 && inst[il - 1] >= L'0' && inst[il - 1] <= L'9') inst[--il] = 0;
    char ap[80], ai[80];
    *ap = 0; *ai = 0;
    WideCharToMultiByte(CP_ACP, 0, pkg, -1, ap, 80, 0, 0);
    WideCharToMultiByte(CP_ACP, 0, inst, -1, ai, 80, 0, 0);
    if (ap[0] && ai[0]) snprintf(out, n, "%s_%s", ap, ai);
    else if (ai[0]) snprintf(out, n, "%s", ai);
}

static int StartsI(const char* s, const char* pfx) {
    if (!s || !pfx || !*pfx) return 0;
    for (; *pfx; s++, pfx++) {
        char a = *s, b = *pfx;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (!a || a != b) return 0;
    }
    return 1;
}

static const char* NameTail(const char* s) {
    const char* leaf = s ? s : "";
    for (const char* p = leaf; *p; p++)
        if (*p == '_' || *p == '.') leaf = p + 1;
    return leaf;
}

static void StripTrailingDigitsA(char* s) {
    int n = (int)strlen(s);
    while (n > 0 && s[n - 1] >= '0' && s[n - 1] <= '9') s[--n] = 0;
}

static int SectionHintMission(const char* hint) {
    if (!hint) return -1;
    const char* p = hint;
    if ((p[0] == 'P' || p[0] == 'p') && p[1] == '_') p += 2;
    if (p[0] >= '0' && p[0] <= '9' && p[1] >= '0' && p[1] <= '9' &&
        (p[2] == '_' || p[2] == 0))
        return (p[0] - '0') * 10 + (p[1] - '0');
    return -1;
}

static void ResolveLocSection(char* section, int n) {
    if (!section || n < 2 || !section[0]) return;
    if (LocSectionIndex(section) >= 0) return;
    char tmp[96];
    if ((section[0] != 'P' && section[0] != 'p') || section[1] != '_') {
        snprintf(tmp, sizeof tmp, "P_%s", section);
        if (LocSectionIndex(tmp) >= 0) {
            snprintf(section, n, "%s", tmp);
            return;
        }
    }
    int hintMis = SectionHintMission(section);
    int nsec = (int)(sizeof kLocSection / sizeof kLocSection[0]);
    int found = -1, nfound = 0;
    int hintLen = (int)strlen(section);
    if (hintLen >= 8) {
        for (int i = 0; i < nsec; i++) {
            if (hintMis >= 0 && SectionMission(kLocSection[i]) != hintMis) continue;
            if (!SectionHasSpeech(kLocSection[i])) continue;
            if (!ContainsI(kLocSection[i], section)) continue;
            found = i;
            nfound++;
        }
        if (nfound == 1) {
            snprintf(section, n, "%s", kLocSection[found]);
            return;
        }
    }
    const char* leaf = NameTail(section);
    char leafA[80];
    snprintf(leafA, sizeof leafA, "%s", leaf);
    StripTrailingDigitsA(leafA);
    int leafLen = (int)strlen(leafA);
    if (leafLen >= 5) {
        found = -1;
        nfound = 0;
        for (int i = 0; i < nsec; i++) {
            if (hintMis >= 0 && SectionMission(kLocSection[i]) != hintMis) continue;
            if (!SectionHasSpeech(kLocSection[i])) continue;
            if (LocKind(kLocSection[i]) == DLG_SKIP) continue;
            const char* sl = NameTail(kLocSection[i]);
            if (StartsI(sl, leafA) || StartsI(leafA, sl)) {
                found = i;
                nfound++;
            }
        }
        if (nfound == 1 && found >= 0) {
            snprintf(section, n, "%s", kLocSection[found]);
            return;
        }
    }
    const char* p = section;
    if ((p[0] == 'P' || p[0] == 'p') && p[1] == '_') p += 2;
    if (p[0] >= '0' && p[0] <= '9' && p[1] >= '0' && p[1] <= '9' && p[2] == '_')
        p += 3;
    const char* us = strchr(p, '_');
    if (us && us[1] && UniqueSectionByNeedle(hintMis, us + 1, tmp, sizeof tmp)) {
        snprintf(section, n, "%s", tmp);
        return;
    }
    for (const char* q = section; *q; q++) {
        int skip = 0;
        if (!_strnicmp(q, "_Conv", 5) || !_strnicmp(q, "_Cnv", 4)) skip = 1;
        else if (!_strnicmp(q, "_Interro", 8) || !_strnicmp(q, "_Interog", 8)) skip = 1;
        else if (!_strnicmp(q, "_Int", 4) && q[4] >= 'A' && q[4] <= 'Z') skip = 1;
        if (!skip) continue;
        if (UniqueSectionByNeedle(hintMis, q + 1, tmp, sizeof tmp)) {
            snprintf(section, n, "%s", tmp);
            return;
        }
    }
}

static void RememberPattern(void* obj) {
    if (!obj) return;
    char sec[96] = {};
    SectionFromPattern(obj, sec, 96);
    if (!sec[0]) return;
    char raw[96];
    snprintf(raw, sizeof raw, "%s", sec);
    ResolveLocSection(sec, 96);
    if (LocSectionIndex(sec) < 0)
        snprintf(sec, sizeof sec, "%s", raw);
    if (SkipDialogSection(sec) && LocKind(sec) == DLG_SKIP) return;
    EnterCriticalSection(&g_dlgLock);
    snprintf(g_patternSection, sizeof g_patternSection, "%s", sec);
    LeaveCriticalSection(&g_dlgLock);
}

typedef const wchar_t* (__cdecl *GameLocalizeFn)(const wchar_t* section, const wchar_t* key,
    const wchar_t* package, const wchar_t* lang, int optional, int pathFlag);
static GameLocalizeFn o_Localize;

static void SectionStem(const char* section, char* out, int n) {
    out[0] = 0;
    if (!section || n < 2) return;
    int best = 0;
    const char* stem = 0;
    int nstem = (int)(sizeof kLocStem / sizeof kLocStem[0]);
    for (int i = 0; i < nstem; i++) {
        int L = (int)strlen(kLocStem[i]);
        if (L <= best || _strnicmp(section, kLocStem[i], L) != 0) continue;
        char next = section[L];
        if (next && next != '_') continue;
        best = L;
        stem = kLocStem[i];
    }
    if (stem) {
        snprintf(out, n, "%s", stem);
        return;
    }
    snprintf(out, n, "%s", section);
    for (char* q = out; *q; q++) {
        if (!_strnicmp(q, "_Cnv", 4) || !_strnicmp(q, "_Communication", 14) ||
            !_strnicmp(q, "_Briefing", 9) || !_strnicmp(q, "_Interro", 8) ||
            !_strnicmp(q, "_Interog", 8) ||
            (!_strnicmp(q, "_Int", 4) && q[4] >= 'A' && q[4] <= 'Z')) {
            *q = 0;
            break;
        }
    }
}

static int LocalizeReady() {
    if (o_Localize) return 1;
    const BYTE p[6] = {0x81, 0xEC, 0x04, 0x02, 0x00, 0x00};
    return Check(SITE_LOCALIZE, p, 6) ? 1 : 0;
}

static int TryGameLocalizeLang(const char* section, int id, const wchar_t* lang, wchar_t* out, int n) {
    if (!section || !section[0] || id < 0 || n < 2) return 0;
    if (!LocalizeReady()) return 0;
    char keyA[32], stem[80], pkgPath[96];
    snprintf(keyA, sizeof keyA, "Speech_%04dL", id);
    SectionStem(section, stem, 80);
    if (!stem[0]) return 0;
    wchar_t sec[96], key[32], pkg[96];
    ToWide(section, sec, 96);
    ToWide(keyA, key, 32);
    // Magma pathFlag=1 formats "..\%sSystem\%s.%s"; package must include Localization\.
    snprintf(pkgPath, sizeof pkgPath, "Localization\\%s", stem);
    ToWide(pkgPath, pkg, 96);
    GameLocalizeFn fn = o_Localize ? o_Localize : (GameLocalizeFn)VA(SITE_LOCALIZE);
    const wchar_t* s = fn(sec, key, pkg, lang, 1, 1);
    if (!s || !s[0] || s[0] == L'<' || !wcscmp(s, L"(null)")) return 0;
    wcsncpy(out, s, n - 1);
    out[n - 1] = 0;
    FixOverlayWide(out, n);
    return 1;
}

static int TryDialogLocalize(const char* section, int id, wchar_t* out, int n) {
    wchar_t lw[8] = {};
    char langA[16] = {};
    EffectiveGameLanguage(langA, 16);
    ToWide(langA, lw, 8);
    return TryGameLocalizeLang(section, id, lw, out, n);
}

static int PlayLeaf(const wchar_t* name, char* out, int n) {
    out[0] = 0;
    if (!name || n < 8) return 0;
    const wchar_t* p = WcsFindPlay(name);
    if (!p) return 0;
    int i = 0;
    while (p[i] && p[i] != L' ' && p[i] != L'.' && i < n - 1) {
        wchar_t c = p[i];
        out[i] = (c < 128) ? (char)c : '_';
        i++;
    }
    out[i] = 0;
    return out[0] != 0;
}

// ~2400 rows of 1.6 KB each: a linear strcmp scan touched ~4 MB per lookup, and lookups run
// for every Play_* sound the game starts. Sorted index, rebuilt when g_barks changes.
static std::vector<int> g_barkIdx;
static const BarkLine* g_barkIdxBase;
static size_t g_barkIdxN;

static void EnsureBarkIndex() {
    if (g_barkIdxN == g_barks.size() && g_barkIdxBase == (g_barks.empty() ? 0 : &g_barks[0])) return;
    EnsureDlgLock();   // sound thread (leaf hook) and game thread can both get here first
    EnterCriticalSection(&g_dlgLock);
    if (g_barkIdxN == g_barks.size() && g_barkIdxBase == (g_barks.empty() ? 0 : &g_barks[0])) {
        LeaveCriticalSection(&g_dlgLock);
        return;
    }
    g_barkIdx.resize(g_barks.size());
    for (size_t i = 0; i < g_barks.size(); i++) g_barkIdx[i] = (int)i;
    std::stable_sort(g_barkIdx.begin(), g_barkIdx.end(),
                     [](int a, int b) { return strcmp(g_barks[a].play, g_barks[b].play) < 0; });
    g_barkIdxN = g_barks.size();
    g_barkIdxBase = g_barks.empty() ? 0 : &g_barks[0];
    LeaveCriticalSection(&g_dlgLock);
}

static const BarkLine* FindBarkExact(const char* key) {
    if (!key || !key[0] || g_barks.empty()) return 0;
    EnsureBarkIndex();
    size_t lo = 0, hi = g_barkIdx.size();
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (strcmp(g_barks[g_barkIdx[mid]].play, key) < 0) lo = mid + 1; else hi = mid;
    }
    if (lo < g_barkIdx.size() && !strcmp(g_barks[g_barkIdx[lo]].play, key))
        return &g_barks[g_barkIdx[lo]];   // first in file order, like the old scan
    return 0;
}

static int IsRandomPlayKey(const char* play) {
    if (!play) return 0;
    return !_strnicmp(play, "play_random_", 12);
}

static int IsSeqPlayKey(const char* play) {
    if (!play) return 0;
    return !_strnicmp(play, "play_seq_", 9);
}

static int IsRandomPlayName(const wchar_t* name) {
    const wchar_t* p = WcsFindPlay(name);
    return p && !_wcsnicmp(p, L"Play_random_", 12);
}

static int IsSeqPlayName(const wchar_t* name) {
    const wchar_t* p = WcsFindPlay(name);
    return p && !_wcsnicmp(p, L"Play_seq_", 9);
}

static const BarkLine* FindBark(const char* play) {
    if (!play || !play[0] || g_barks.empty()) return 0;
    char key[80];
    snprintf(key, sizeof key, "%s", play);
    LowerPlayKey(key);
    if (IsSeqPlayKey(key) || IsRandomPlayKey(key)) return 0;
    return FindBarkExact(key);
}

static const BarkLine* FindBarkName(const wchar_t* name) {
    char play[80];
    if (!PlayLeaf(name, play, 80)) return 0;
    return FindBark(play);
}

static int SoundSpeakerCode(const wchar_t* name, char* out, int n) {
    out[0] = 0;
    char play[80];
    if (!PlayLeaf(name, play, 80)) return 0;
    return CueSpeakerCode(play, out, n);
}

static void RememberCueCode(const wchar_t* name) {
    char code[12];
    if (!SoundSpeakerCode(name, code, 12)) return;
    snprintf(g_lastCueCode, sizeof g_lastCueCode, "%s", code);
    g_lastCueCodeAt = GetTickCount();
}

static std::vector<int> g_cueIdx;
static const CueBind* g_cueIdxBase;
static size_t g_cueIdxN;

static void EnsureCueIndex() {
    if (g_cueIdxN == g_cues.size() && g_cueIdxBase == (g_cues.empty() ? 0 : &g_cues[0])) return;
    EnsureDlgLock();   // sound thread (leaf hook) and game thread can both get here first
    EnterCriticalSection(&g_dlgLock);
    if (g_cueIdxN == g_cues.size() && g_cueIdxBase == (g_cues.empty() ? 0 : &g_cues[0])) {
        LeaveCriticalSection(&g_dlgLock);
        return;
    }
    g_cueIdx.resize(g_cues.size());
    for (size_t i = 0; i < g_cues.size(); i++) g_cueIdx[i] = (int)i;
    std::stable_sort(g_cueIdx.begin(), g_cueIdx.end(),
                     [](int a, int b) { return _stricmp(g_cues[a].play, g_cues[b].play) < 0; });
    g_cueIdxN = g_cues.size();
    g_cueIdxBase = g_cues.empty() ? 0 : &g_cues[0];
    LeaveCriticalSection(&g_dlgLock);
}

static const CueBind* FindCue(const wchar_t* soundName) {
    if (!soundName || !soundName[0] || g_cues.empty()) return 0;
    char play[80] = {};
    if (!PlayLeaf(soundName, play, 80)) return 0;
    char hint[96] = {};
    EnterCriticalSection(&g_dlgLock);
    snprintf(hint, sizeof hint, "%s", g_patternSection);
    LeaveCriticalSection(&g_dlgLock);
    EnsureCueIndex();
    const CueBind* hit = 0;
    const CueBind* hinted = 0;
    size_t lo = 0, hi = g_cueIdx.size();
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (_stricmp(g_cues[g_cueIdx[mid]].play, play) < 0) lo = mid + 1; else hi = mid;
    }
    for (; lo < g_cueIdx.size() && !_stricmp(g_cues[g_cueIdx[lo]].play, play); lo++) {
        const CueBind* c = &g_cues[g_cueIdx[lo]];   // file order kept: last hit / last hinted win
        hit = c;
        if (hint[0] && !_stricmp(c->section, hint)) hinted = c;
    }
    if (hinted) return hinted;
    return hit;
}

static void BuildCueMap() {
    if (g_cueMapReady) return;
    g_cueMapReady = 1;
    g_cues.clear();
    int nplay = (int)(sizeof kPlayName / sizeof kPlayName[0]);
    g_cues.reserve((size_t)nplay);
    for (int i = 0; i < nplay; i++) {
        const char* sec = kPlaySection[i];
        if (SkipDialogSection(sec) && LocKind(sec) == DLG_SKIP) continue;
        // Line 0: the sound has no line in its section; keep it so it shows nothing
        // instead of the suffix fallback's (wrong) line.
        int sid = kPlayLine[i] ? FileOrderSpeechId(sec, kPlayLine[i]) : -1;
        if (sid < 0 && kPlayLine[i]) continue;
        CueBind b = {};
        snprintf(b.play, sizeof b.play, "%s", kPlayName[i]);
        snprintf(b.section, sizeof b.section, "%s", sec);
        b.id = sid;
        g_cues.push_back(b);
    }
}

static void SpeakerFromIntLine(const wchar_t* intText, wchar_t* speaker, int sn) {
    speaker[0] = 0;
    if (!intText || !intText[0]) return;
    wchar_t body[8];
    SplitSpeaker(intText, speaker, sn, body, 8);
}

static void BodyFromLocLine(const wchar_t* locText, wchar_t* body, int bn) {
    body[0] = 0;
    if (!locText || !locText[0]) return;
    wchar_t sp[64];
    SplitSpeaker(locText, sp, 64, body, bn);
    if (!body[0]) wcsncpy(body, locText, bn - 1);
    body[bn - 1] = 0;
}

static void FillLocSpeakersFromInt() {
    wchar_t dummy[8];
    for (size_t i = 0; i < g_loc.size(); i++) {
        if (g_loc[i].speaker[0]) continue;
        SplitSpeaker(g_loc[i].text, g_loc[i].speaker, 64, dummy, 8);
        if (g_loc[i].speaker[0]) continue;
        IntSpeakerLookup(g_loc[i].section, g_loc[i].id, g_loc[i].speaker, 64);
    }
}

static const LocLine* GetOrLoadLoc(const char* section, int id) {
    if (!section || !section[0] || id < 0) return 0;
    const LocLine* L = FindLocBySectionId(section, id);
    if (L) return L;
    wchar_t buf[768] = {};
    g_locLoading++;
    int ok = TryDialogLocalize(section, id, buf, 768);
    g_locLoading--;
    if (!ok || !buf[0]) return 0;
    LocLine row = {};
    snprintf(row.section, sizeof row.section, "%s", section);
    row.id = id;
    IntSpeakerLookup(section, id, row.speaker, 64);
    if (!row.speaker[0]) {
        wchar_t dummy[8];
        SplitSpeaker(buf, row.speaker, 64, dummy, 8);
    }
    BodyFromLocLine(buf, row.text, 768);
    if (!row.text[0]) wcsncpy(row.text, buf, 767);
    row.text[767] = 0;
    g_loc.push_back(row);
    return &g_loc.back();
}

static void LoadMissionLoc(int mission) {
    if (mission < 0 || mission > 11) return;
    if (g_missionLocLoaded[mission]) return;
    EnsureLoc();
    if (!g_locDir[0]) return;
    g_missionLocLoaded[mission] = 1;
    const char* lang = g_locLang[0] ? g_locLang : "int";
    char pattern[MAX_PATH];
    snprintf(pattern, sizeof pattern, "%sP_%02d_*.%s", g_locDir, mission, lang);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            char path[MAX_PATH];
            if (!EnhancedLocFileA(fd.cFileName, path, MAX_PATH))   // Enhanced SCCT's copy first
                snprintf(path, sizeof path, "%s%s", g_locDir, fd.cFileName);
            LoadLocFile(path);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    FillLocSpeakersFromInt();
}

static void* g_dlgLastSound;
static DWORD g_dlgLastSoundAt;

static int DialogSoundSeen(void* sound) {
    if (!sound) return 0;
    DWORD now = GetTickCount();
    if (sound == g_dlgLastSound && now - g_dlgLastSoundAt < 400)
        return 1;
    g_dlgLastSound = sound;
    g_dlgLastSoundAt = now;
    return 0;
}

extern "C" void OnGameLoad() {
    EnsureDlgLock();
    EnterCriticalSection(&g_dlgLock);
    g_dlgText[0] = 0;
    g_dlgSpeaker[0] = 0;
    g_dlgHideAt = 0;
    g_patternSection[0] = 0;
    g_localizeSec[0] = 0;
    g_dlgFromLocalize = 0;
    g_dlgLastSound = 0;
    g_dlgLastSoundAt = 0;
    g_pendingDlgN = 0;
    g_dlgDirty++;
    LeaveCriticalSection(&g_dlgLock);
}

static void SetLoading(int on) {
    if (on) Loadout_OnLoading();
    g_loadStarted = on ? 1 : 0;
    OnGameLoad();
    g_pauseTrustShown = 0;
}

extern "C" void OnLoadingUi(int show) { SetLoading(show); }
extern "C" void OnLoadingDone(int done) { SetLoading(!done); }

static int ReadableMem(const void* p, size_t n);
static void* LoadingHud() {
    // (the Magma object goes away when a co-op game goes back to the lobby: its memory may be gone)
    void* m = g_magmaCpp;
    if (m && !((DWORD)m & 3) && ReadableMem((BYTE*)m + MAGMA_LOADING_HUD, 4)) {
        void* h = *(void**)((BYTE*)m + MAGMA_LOADING_HUD);
        if (h && !((DWORD)h & 3) && ReadableMem(h, 4) && *(DWORD*)h == VA(SITE_LOADING_HUD_VT))
            return h;
    }
    void* h = g_loadingHud;
    if (h && !((DWORD)h & 3) && ReadableMem(h, 4) && *(DWORD*)h == VA(SITE_LOADING_HUD_VT))
        return h;
    return 0;
}

static int GameIsLoading() {
    if (!g_loadStarted) return 0;
    void* h = LoadingHud();
    if (h && *((BYTE*)h + LOADING_DONE)) {
        g_loadStarted = 0;
        return 0;
    }
    return 1;
}

static int CueLineOwned(const char* section, int line1, const wchar_t* soundName) {
    if (!section || !section[0] || line1 < 1) return 0;
    char play[80] = {};
    if (!PlayLeaf(soundName, play, 80)) return 0;
    int nplay = (int)(sizeof kPlayName / sizeof kPlayName[0]);
    for (int i = 0; i < nplay; i++)
        if (kPlayLine[i] == line1 && !strcmp(kPlaySection[i], section) && _stricmp(kPlayName[i], play))
            return 1;
    return 0;
}

// DisplayOnlyNativeDialogs: a conversation sound spoken in a native language (USE NATIVE
// LANGUAGES in the game's options: the org voices are loaded).
static void LoadedAudioLanguage(char* out, int n);
static int NativeDialogSound(const wchar_t* name) {
    char lang[16] = {};
    LoadedAudioLanguage(lang, sizeof lang);
    if (_strnicmp(lang, "org", 3) || !name) return 0;
    const wchar_t* leaf = NameLeaf(name);
    const wchar_t* p = 0;
    static const wchar_t* tags[] = { L"CNV_", L"SPC_", L"SRC_" };
    for (int t = 0; t < 3 && !p; t++) p = wcsstr(leaf, tags[t]);
    if (!p) return 0;
    char key[40];
    int i = 0;
    for (; p[i] && i < 39; i++) {
        const wchar_t c = p[i];
        if (c >= L'A' && c <= L'Z') key[i] = (char)(c - L'A' + 'a');
        else if ((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'_') key[i] = (char)c;
        else break;
    }
    key[i] = 0;
    int lo = 0, hi = (int)(sizeof kNativeDialog / sizeof kNativeDialog[0]) - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2, c = strcmp(key, kNativeDialog[mid]);
        if (!c) return 1;
        if (c < 0) hi = mid - 1; else lo = mid + 1;
    }
    return 0;
}

// ... an NPC bark leaf spoken in a native language (OnDareLeafPlay)
static int NativeBarkLeaf(DWORD hid) {
    char lang[16] = {};
    LoadedAudioLanguage(lang, sizeof lang);
    if (_strnicmp(lang, "org", 3)) return 0;
    for (DWORD b : kNativeBarkBank) if (hid >> 16 == b) return 1;
    int lo = 0, hi = (int)(sizeof kNativeLeaf / sizeof kNativeLeaf[0]) - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (kNativeLeaf[mid] == hid) return 1;
        if (hid < kNativeLeaf[mid]) hi = mid - 1; else lo = mid + 1;
    }
    return 0;
}

// The line on screen as it was asked for, to put it up again in another text language.
struct DlgAsked { bool valid; void* sound; std::wstring script, name, soundName; int locId; char locSec[96]; char bark[80]; int barkFlags; };
static DlgAsked g_dlgAsked;
static int g_dlgRedo;   // ShowDialogLine putting the line on screen up again (DialogRelocalize)

static void ShowDialogLine(void* sound, const wchar_t* scriptText, int locId = -1,
                           const wchar_t* nameOver = 0, const BarkLine* barkOver = 0,
                           int barkFlags = 0) {
    EnsureDlgLock();
    EnsureLoc();
    EnsureBarks();
    int id = -1;
    wchar_t sname[256] = {};
    if (nameOver && nameOver[0]) wcsncpy(sname, nameOver, 255);
    else if (sound && ObjName(sound, sname, 256)) {
        id = SoundLineId(sname);
        int mission = SoundMission(sname);
        if (mission >= 0 && mission <= 11) LoadMissionLoc(mission);
    }
    // A leaf resource may carry a Play_random_* label (id shared with a random event); its
    // text is still that leaf's line, so only reject random/seq names for event lookups.
    if (!barkOver && (IsSeqPlayName(sname) || IsRandomPlayName(sname))) return;
    // only native-language lines: shown by their sound (a line put up from its text alone has none)
    if (g_cfg.dialogOnlyNative && !(barkFlags & BARK_LEAF_NATIVE) && !NativeDialogSound(sname)) return;
    if (!g_dlgRedo && (GameIsLoading() || GameIsPaused())) return;
    if (!g_dlgRedo && sound && !scriptText && !IsNpcBarkName(sname) && DialogSoundSeen(sound)) return;
    char section[96] = {};
    int fromSound = sname[0] && !(scriptText && scriptText[0]);
    int soundCom = sname[0] && wcsstr(sname, L"COM_") != 0;
    int soundCnv = sname[0] && (wcsstr(sname, L"CNV_") || wcsstr(sname, L"SPC_") || wcsstr(sname, L"SRC_"));
    int soundInt = sname[0] && wcsstr(sname, L"INT_") != 0;
    // COM_* is not in pattern kPlayName; show from P_Barks / Localize when enabled.
    if (fromSound && soundCom && !g_cfg.dialogShowEchelonComms) return;
    if (fromSound && (soundCnv || soundInt)) {
        const CueBind* cue = FindCue(sname);
        if (cue && cue->id < 0) {
            id = -1;   // no line in its section: only a P_Barks transcript (by name) can show
        } else if (cue) {
            snprintf(section, sizeof section, "%s", cue->section);
            id = cue->id;
        } else if (FindBarkName(sname)) {
            id = -1;   // P_Barks holds this sound's own audio transcript: better than a guess
        } else {
            char hint[96] = {};
            EnterCriticalSection(&g_dlgLock);
            snprintf(hint, sizeof hint, "%s", g_patternSection);
            LeaveCriticalSection(&g_dlgLock);
            if (PickCnvSection(section, sizeof section, hint, sname)) {
                int ln = SoundLineId(sname);
                // The suffix only guesses the line; a line the cue table gives to another
                // sound of this section is that sound's, not this one's.
                if (CueLineOwned(section, ln, sname)) { section[0] = 0; id = -1; }
                else id = FileOrderSpeechId(section, ln);
            }
        }
    } else if (locId >= 0 && g_localizeSec[0]) {
        snprintf(section, sizeof section, "%s", g_localizeSec);
        id = locId;
    }
    if (section[0] && SkipDialogSection(section)) {
        if (LocKind(section) == DLG_SKIP) return;
        if (!sname[0] || (!soundInt && !soundCnv && !soundCom))
            return;
        section[0] = 0;
    }
    if (fromSound && g_dlgFromLocalize && !g_dlgRedo) {
        int cur = OverlayPriNow();
        int want = (barkFlags & BARK_LEAF_WT) ? PRI_WT : DialogPri(sname, section[0] ? section : 0);
        if (cur > PRI_BARK && want <= cur && !(want == PRI_BARK && cur == PRI_CNV)) return;
    }
    const LocLine* line = 0;
    if (section[0] && id >= 0) line = GetOrLoadLoc(section, id);
    if (line) {
        snprintf(section, sizeof section, "%s", line->section);
        id = line->id;
    }
    const wchar_t* src = 0;
    if (line && line->text[0] && wcscmp(line->text, L"(null)") != 0)
        src = line->text;
    else if (scriptText && scriptText[0] && wcscmp(scriptText, L"(null)") != 0 &&
             wcsncmp(scriptText, L"POPUP", 5) != 0)
        src = scriptText;
    else {
        const BarkLine* bark = barkOver ? barkOver : (sname[0] ? FindBarkName(sname) : 0);
        if (bark && bark->text[0]) {
            src = bark->text;
            if (!section[0]) snprintf(section, sizeof section, "P_Barks");
        }
    }
    if (!src) return;
    const char* locsec = line ? line->section : section;
    int pri = (barkFlags & BARK_LEAF_WT) ? PRI_WT : DialogPri(sname, locsec);
    if (!g_dlgRedo && PriBlocked(pri, OverlayPriNow())) {
        return;
    }

    wchar_t speaker[64] = {}, body[768] = {};
    if (line && line->speaker[0]) wcsncpy(speaker, line->speaker, 63);
    BodyFromLocLine(src, body, 768);
    if (!speaker[0]) {
        wchar_t sp[64], dummy[8];
        SplitSpeaker(src, sp, 64, dummy, 8);
        if (sp[0]) wcsncpy(speaker, sp, 63);
    }
    if (!speaker[0] && locsec && locsec[0]) {
        int sid = line ? line->id : id;
        if (sid >= 0) IntSpeakerLookup(locsec, sid, speaker, 64);
        if (!speaker[0]) {
            wchar_t intBuf[768];
            if (sid >= 0 && TryGameLocalizeLang(locsec, sid, L"int", intBuf, 768))
                SpeakerFromIntLine(intBuf, speaker, 64);
        }
    }
    if (!body[0]) wcsncpy(body, src, 767);
    body[767] = 0;
    speaker[63] = 0;
    TrimSpeakerName(speaker, 64);

    char cueCode[12] = {};
    if (sname[0]) SoundSpeakerCode(sname, cueCode, 12);
    // a line put up from its text (Talk / Speech native): the speaker of the sound just queued.
    // Not for barks: an Echelon comm a moment before made a guard's bark LAMBERT's.
    if (!cueCode[0] && !sname[0] && g_lastCueCode[0] &&
        GetTickCount() - g_lastCueCodeAt < 3000)
        snprintf(cueCode, sizeof cueCode, "%s", g_lastCueCode);
    if (cueCode[0]) {
        snprintf(g_lastCueCode, sizeof g_lastCueCode, "%s", cueCode);
        g_lastCueCodeAt = GetTickCount();
    }
    int kind = LocKind(locsec);
    int comms = soundCom || kind == DLG_ECHELON;
    int interro = soundInt || kind == DLG_INTERRO;
    if (cueCode[0] && interro && !_strnicmp(cueCode, "Fis", 3)) {
        wcsncpy(speaker, L"FISHER", 63);
        speaker[63] = 0;
    } else if (cueCode[0] && !speaker[0] && (comms || g_cfg.displaySpeakerCueGuess)) {
        GuessCueSpeaker(cueCode, speaker, 64);   // a known speaker's full name
    }
    if (!speaker[0] && g_cfg.displaySpeakerCueGuess && cueCode[0] && pri > PRI_BARK) {
        ToWide(cueCode, speaker, 64);
        for (wchar_t* p = speaker; *p; p++)
            if (*p >= L'a' && *p <= L'z') *p = (wchar_t)(*p - L'a' + L'A');
    }

    wchar_t shown[768];
    if (g_cfg.hideSpeakerName || !speaker[0])
        wcsncpy(shown, body, 767);
    else {
        int n = (int)wcslen(speaker);
        if (n > 700) n = 700;
        memcpy(shown, speaker, (size_t)n * sizeof(wchar_t));
        shown[n++] = L':';
        shown[n++] = L' ';
        shown[n] = 0;
        wcsncat(shown, body, 767 - n);
    }
    shown[767] = 0;
    FixOverlayWide(shown, 768);
    FixOverlayWide(body, 768);
    FixOverlayWide(speaker, 64);
    if (!shown[0]) return;
    if (!wcscmp(shown, L"(null)")) return;

    int dur = (int)wcslen(shown) * 70 + 1500;
    if (dur < 2500) dur = 2500;
    if (dur > 30000) dur = 30000;
    EnterCriticalSection(&g_dlgLock);
    wcsncpy(g_dlgText, shown, 767); g_dlgText[767] = 0;
    wcsncpy(g_dlgSpeaker, speaker, 63); g_dlgSpeaker[63] = 0;
    int colorSpeaker = g_cfg.dialogSpeakerColorsEnabled &&
        (cueCode[0] || (speaker[0] && (!g_cfg.hideSpeakerName || g_cfg.dialogMatchLineColor)));
    g_dlgSpeakerIdx = (colorSpeaker && g_cfg.dialogSpeakerColors)
        ? SpeakerColorIndex(locsec, speaker, cueCode) : 0;
    g_dlgPri = pri;
    g_dlgSoundObj = sound;
    if (!g_dlgRedo) {                                    // (put up again: its time stays)
        g_dlgShownAt = GetTickCount();
        g_dlgHideAt = g_dlgShownAt + (DWORD)dur;
    }
    g_dlgFromLocalize = !fromSound;
    g_dlgDirty++;
    LeaveCriticalSection(&g_dlgLock);
    if (!g_dlgRedo) {
        g_dlgAsked.valid = true;
        g_dlgAsked.sound = sound;
        g_dlgAsked.script = scriptText ? scriptText : L"";
        g_dlgAsked.name = nameOver ? nameOver : L"";
        g_dlgAsked.soundName = sname;
        g_dlgAsked.locId = locId;
        snprintf(g_dlgAsked.locSec, sizeof g_dlgAsked.locSec, "%s", g_localizeSec);
        snprintf(g_dlgAsked.bark, sizeof g_dlgAsked.bark, "%s", barkOver ? barkOver->play : "");
        g_dlgAsked.barkFlags = barkFlags;
    }
}

// The text language changed (settings page): the line on screen put up again in it (its lines
// are read again on the way: g_locInited was cleared).
static int IsSafeUObject(void* obj);

// Not gated on the time it hides at: while the options are up that time has not been moved on
// yet (Dialog_OnPresent does it once the game runs again), so the line looks gone when it is not.
// A line long gone is only rewritten and stays hidden.
static void DialogRelocalize() {
    if (!g_dlgLockInit || !g_dlgAsked.valid || !g_dlgText[0]) return;
    const DlgAsked a = g_dlgAsked;
    void* sound = a.sound;
    std::wstring name = a.name;
    if (sound && !IsSafeUObject(sound)) {          // the sound is gone: its name stands in
        sound = 0;
        if (name.empty()) name = a.soundName;
    }
    EnsureLoc();
    EnsureBarks();
    if (!sound && !name.empty()) {
        int mission = SoundMission(name.c_str());
        if (mission >= 0 && mission <= 11) LoadMissionLoc(mission);
    }
    const BarkLine* bark = a.bark[0] ? FindBark(a.bark) : 0;
    char sec[96];
    snprintf(sec, sizeof sec, "%s", g_localizeSec);
    snprintf(g_localizeSec, sizeof g_localizeSec, "%s", a.locSec);
    g_dlgRedo = 1;
    ShowDialogLine(sound, a.script.empty() ? 0 : a.script.c_str(), a.locId, name.empty() ? 0 : name.c_str(),
                   bark, a.barkFlags);
    g_dlgRedo = 0;
    snprintf(g_localizeSec, sizeof g_localizeSec, "%s", sec);
}

static int BarkShownRecently(const char* key) {
    DWORD now = GetTickCount();
    if (key && g_lastBarkKey[0] && !strcmp(g_lastBarkKey, key) && now - g_lastBarkAt < 350)
        return 1;
    if (key) snprintf(g_lastBarkKey, sizeof g_lastBarkKey, "%s", key);
    g_lastBarkAt = now;
    return 0;
}

// ---- Leaf (resource id) bark lookup -------------------------------------------------------
// Guard banks of one family share a resource layout by low word (checked against MAPS.LM0:
// EE/F2/F4/F7, 119/118/11A/11B, F3/EF/F1/F6, 11F/11C/11D/11E have the same event->leaf trees).
// dialog_hids.inc only labels leaves of one bank per family (INS today; EXU once transcribed),
// so fall back to that bank's label for the other nationalities.
static DWORD BarkBankAlias(DWORD bank) {
    switch (bank) {
    case 0xF2: case 0xF4: case 0xF7: return 0xEE;      // INK / INU / INJ -> INS
    case 0x118: case 0x11A: case 0x11B: return 0x119;  // IN* fight barks -> INS fight
    case 0xEF: case 0xF1: case 0xF6: return 0xF3;      // EXS / EXK / EXJ -> EXU
    case 0x11C: case 0x11D: case 0x11E: return 0x11F;  // EX* fight barks -> EXU fight
    default: return 0;
    }
}

static const BarkLine* BarkForLabel(const char* play) {
    if (!play || !play[0] || IsSeqPlayKey(play)) return 0;
    wchar_t w[96] = {};
    ToWide(play, w, 96);
    if (!IsNpcBarkName(w)) return 0;
    return FindBarkExact(play);   // labels are already lower case; random labels allowed
}

static const BarkLine* FindLeafBarkUncached(DWORD hid) {
    const BarkLine* b = BarkForLabel(HidToPlay(hid));
    if (b) return b;
    DWORD alias = BarkBankAlias(hid >> 16);
    if (alias) b = BarkForLabel(HidToPlay((alias << 16) | (hid & 0xFFFF)));
    return b;
}

// SND_fn_vPlaySnd runs for every sample (SFX too): cache hid -> bark so the hot path is a probe.
enum { LEAF_CACHE_N = 16384 };
static DWORD  g_leafCacheHid[LEAF_CACHE_N];
static int    g_leafCacheIdx[LEAF_CACHE_N];   // g_barks index + 1, or -1 for "no text"
static const BarkLine* g_leafCacheBase;
static size_t g_leafCacheCount;

static const BarkLine* FindLeafBark(DWORD hid) {
    if (!hid || g_barks.empty()) return 0;
    if (g_leafCacheBase != &g_barks[0] || g_leafCacheCount != g_barks.size()) {
        memset(g_leafCacheHid, 0, sizeof g_leafCacheHid);
        g_leafCacheBase = &g_barks[0];
        g_leafCacheCount = g_barks.size();
    }
    unsigned h = (hid * 2654435761u) >> 18;
    for (int probe = 0; probe < 8; probe++) {
        unsigned i = (h + probe) & (LEAF_CACHE_N - 1);
        if (g_leafCacheHid[i] == hid)
            return g_leafCacheIdx[i] > 0 ? &g_barks[g_leafCacheIdx[i] - 1] : 0;
        if (!g_leafCacheHid[i]) {
            const BarkLine* b = FindLeafBarkUncached(hid);
            g_leafCacheHid[i] = hid;
            g_leafCacheIdx[i] = b ? (int)(b - &g_barks[0]) + 1 : -1;
            return b;
        }
    }
    return FindLeafBarkUncached(hid);
}

// ---- Can the player hear it? --------------------------------------------------------------
// Dare starts a voice for every line an NPC speaks, wherever he is in the level: a voice too far
// away is attenuated to silence but still started (a voice instance exists), so its subtitle went
// up as well. Each 3D sound carries its emitter's sound radii (Actor.SoundRadiusSaturation /
// Background / TransitLinear / Inaudible, or Dare's defaults): full volume up to TransitLinear,
// fading linearly to silence at Inaudible. A line is heard when Dare plays it without a position
// (radio, Echelon, Sam: 2D) or its source is near enough the view (g_viewLoc, first_person.inc):
// within DLG_FADE_HEARD of that fade.
static const float DLG_UNITS_PER_M = 100.f;   // 1 unit = 1 cm; Dare positions are units * 0.01
static const float DLG_FADE_HEARD  = 0.8f;    // heard up to this far through the fade to Inaudible

// Meters from the view to p; -1 when the view is not known (no frame drawn lately).
static float ViewDistM(const float* p) {
    DWORD at = g_viewLocAt;
    if (!at || (int)(GetTickCount() - at) > 2000) return -1.f;   // (at may be 1 ms ahead: | 1)
    const float dx = p[0] - g_viewLoc[0], dy = p[1] - g_viewLoc[1], dz = p[2] - g_viewLoc[2];
    return sqrtf(dx * dx + dy * dy + dz * dz) / DLG_UNITS_PER_M;
}

static int ReadableMem(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION mbi = {};
    if (!p || !VirtualQuery(p, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
    return (const BYTE*)p + n <= (const BYTE*)mbi.BaseAddress + mbi.RegionSize;
}

// Dare play parameters (SND_fn_vPlaySnd arg 2, DCh bytes, built by 0x1103FA00 from the emitter),
// distances in Dare fixed point (meters * 65536):
//   +0Ch  the source position (units * 0.01)        +24h  bit 0: no position (2D)
//   +9Ch  saturation radius    +A0h  background radius
//   +A4h  linear transition radius    +A8h  inaudible radius (-1: none)
// (0x1103F620: the emitter type's radii callback, else Dare's defaults)
// Returns 0 when the source is out of hearing (unknown: heard).
// Split screen (player 1's game, which shows the subtitles for both): heard by either player (player
// 2's view: Ss_OtherView). otherOnly: only player 2's.
static int LeafHearing(const void* params, int otherOnly = 0) {
    if (!params || ((DWORD)params & 3) || !ReadableMem(params, 0xAC)) return 1;
    const int* q = (const int*)params;
    if (q[0x24 / 4] & 1) return 1;
    if (!q[3] && !q[4] && !q[5]) return 1;
    float p[3];
    for (int i = 0; i < 3; i++) p[i] = (float)q[3 + i] * (DLG_UNITS_PER_M / 65536.f);
    float limit = -1.f;
    const int lin = q[0xA4 / 4], inaud = q[0xA8 / 4];
    if (inaud > 0) {
        const float a = lin > 0 && lin < inaud ? (float)lin / 65536.f : 0.f;
        limit = a + ((float)inaud / 65536.f - a) * DLG_FADE_HEARD;
    }
    if (limit < 0.f) return 1;
    float o[3];
    if (Ss_OtherView(o)) {
        const float dx = p[0] - o[0], dy = p[1] - o[1], dz = p[2] - o[2];
        if (sqrtf(dx * dx + dy * dy + dz * dz) / DLG_UNITS_PER_M <= limit) return 1;
    }
    if (otherOnly) return 0;
    const float dist = ViewDistM(p);
    return dist < 0.f || dist <= limit;
}

// The sound UDareAudioSubsystem::PlaySound is playing (AudioPlay_Hook) and the leaves Dare started
// for it on this thread; nested plays (the subsystem replays on another slot) add to their parent.
struct AudioFrame { void* obj; int leaves; int heard; int rel; int voice; };   // rel: a subtitle could go up for it;
                                                                              // voice: a spoken line (split_screen.inc)
enum { AUDIO_FRAME_N = 8 };
static AudioFrame g_apFrame[AUDIO_FRAME_N];
static int   g_apDepth;
static DWORD g_apThread;
static int   g_audioWrapped;   // 1 = sounds are queued for subtitles after their play (OnAudioPlayEnd)

// A conversation's sound (Talk) is decided when it plays, a moment later (OnAudioPlayEnd), and
// then by its voice once Dare starts it (DialogVoiceTick). One never seen playing goes up after
// DLG_AWAIT_MS anyway.
enum { DLG_AWAIT_N = 8, DLG_AWAIT_MS = 1000 };
static void* g_awaitObj[DLG_AWAIT_N];
static DWORD g_awaitAt[DLG_AWAIT_N];

static void AwaitPlay(void* obj) {   // (g_dlgLock held)
    int slot = 0;
    for (int i = 0; i < DLG_AWAIT_N; i++) {
        if (g_awaitObj[i] == obj) { slot = i; break; }
        if (!g_awaitObj[i] || g_awaitAt[i] < g_awaitAt[slot]) slot = i;
    }
    g_awaitObj[slot] = obj;
    g_awaitAt[slot] = GetTickCount() | 1;
}

static int AwaitDone(void* obj) {    // (g_dlgLock held) 1 = it was waiting for its play
    for (int i = 0; i < DLG_AWAIT_N; i++)
        if (obj && g_awaitObj[i] == obj) { g_awaitObj[i] = 0; return 1; }
    return 0;
}

// Recently played out of hearing: a later queue of the same sound (Speech's stored sound) is
// not shown either.
enum { UNHEARD_N = 8, UNHEARD_MS = 5000 };
static void* g_unheardObj[UNHEARD_N];
static DWORD g_unheardAt[UNHEARD_N];

// ---- The line's own voice: how loud Dare plays it -------------------------------------------
// Dare's low-level voice (the leaf instance's first field, 114h bytes) keeps the sound's distance
// attenuation for the listeners at +0Ch (dB, 16.16 fixed point; -96 = silent, 0 for a sound with
// no position), recomputed as the source or the listener moves (0x1105DB50 -> 0x1105C800); +100h
// its state (3: stopped); its play parameters (+20h) +4h the sound's own volume (dB, 16.16; the
// same -12 for every conversation line). Dare plays it at that volume plus the attenuation
// (0x11051150: DirectSound volume), and the occlusion as EAX occlusion (VoiceOcclDb). A
// conversation line goes up only once its voice has started with a gain (volume + attenuation +
// occlusion) of at least DLG_HEAR_DB; once up it stays to its end, wherever the player goes.
// The voice is found by its bank (the sound's Dare id high word) among the leaves Dare starts
// right after the sound is played (it queues them); a line whose voice is not found goes up
// anyway.
// The gain Dare applies to the voice (its volume + distance attenuation + occlusion) a line must
// start with to be heard: the bank's garden (volume -12) is still heard from the roof at -43.
static const float DLG_HEAR_DB = -44.f;
enum { DLG_VOICE_WAIT_MS = 700 };
// Lines waiting for their voice (conversations can overlap: one slot each).
struct LineVoice {
    void* obj;          // the sound whose line waits for its voice (0: free)
    DWORD bank;         // its Dare bank (0: any)
    DWORD at;           // when it was played
    void* inst;         // its leaf instance (0: not started yet)
};
enum { DLG_LINE_VOICE_N = 4 };
static LineVoice     g_lv[DLG_LINE_VOICE_N];   // (g_dlgLock)
static volatile LONG g_lvCount;                 // slots in use (no lock on the hot path when 0)

// The voice's attenuation in dB, or 1 when it cannot be read (gone, stopped).
static float VoiceAttDb(void* inst) {
    if (!inst || ((DWORD)inst & 3) || !ReadableMem(inst, 4)) return 1.f;
    BYTE* ll = *(BYTE**)inst;
    if (!ll || ((DWORD)ll & 3) || !ReadableMem(ll, 0x114)) return 1.f;
    const int state = *(int*)(ll + 0x100);
    if (state < 0 || state > 2) return 1.f;
    return (float)*(int*)(ll + 0x0C) / 65536.f;
}

// Dare's occluders (walls, doors between the source and the listener; set by the game per zone /
// portal): a table of 18h-byte entries, +0 id, +4 occlusion (mB, EAX) (0x11048B50).
static const DWORD DARE_OCCLUDERS   = 0x1132C740;   // entries
static const DWORD DARE_OCCLUDER_N  = 0x1132C744;   // count

// The voice's occlusion in dB (<= 0), as Dare works it out for its EAX occlusion (0x1105E540):
// its play parameters +2Ch: listener count, then per listener (30h bytes) a factor (float), an
// occluder count and up to 5 (occluder id, weight float) pairs; per listener the weighted sum of
// the occluders' occlusion (clamped to -10000..0 mB) times the factor, summed and clamped.
static float VoiceOcclDb(void* inst) {
    if (!inst || ((DWORD)inst & 3) || !ReadableMem(inst, 4)) return 0.f;
    BYTE* ll = *(BYTE**)inst;
    if (!ll || ((DWORD)ll & 3) || !ReadableMem(ll, 0x114)) return 0.f;
    const BYTE* b = ll + 0x20 + 0x2C;
    const int n = *(const int*)b;
    if (n <= 0 || n > 2) return 0.f;   // (fits before the radii at +9Ch)
    const BYTE* tab = *(BYTE**)VA(DARE_OCCLUDERS);
    const int tabN = *(int*)VA(DARE_OCCLUDER_N);
    if (!tab || tabN <= 0 || tabN > 4096 || !ReadableMem(tab, (size_t)tabN * 0x18)) return 0.f;
    int total = 0;
    for (int k = 0; k < n; k++) {
        const BYTE* m = b + 4 + k * 0x30;
        const float f = *(const float*)m;
        const int cnt = *(const int*)(m + 4);
        if (cnt <= 0 || cnt > 5 || !(f > 0.f && f <= 4.f)) continue;
        int sum = 0;
        for (int j = 0; j < cnt; j++) {
            const int id = *(const int*)(m + 8 + j * 8);
            const float w = *(const float*)(m + 12 + j * 8);
            if (!id || !(w > 0.f && w <= 4.f)) continue;
            for (int t = 0; t < tabN; t++)
                if (*(const int*)(tab + t * 0x18) == id) { sum += (int)((float)*(const int*)(tab + t * 0x18 + 4) * w); break; }
        }
        if (sum < -10000) sum = -10000;
        if (sum > 0) sum = 0;
        total += (int)((float)sum * f);
    }
    if (total < -10000) total = -10000;
    if (total > 0) total = 0;
    return (float)total / 100.f;
}

// The voice's own volume in dB (its play parameters +4h, 16.16): Dare sets the sound's DirectSound
// volume from it plus the distance attenuation (0x11051150). 0 when it cannot be read.
static float VoiceVolDb(void* inst) {
    if (!inst || ((DWORD)inst & 3) || !ReadableMem(inst, 4)) return 0.f;
    BYTE* ll = *(BYTE**)inst;
    if (!ll || ((DWORD)ll & 3) || !ReadableMem(ll, 0x114)) return 0.f;
    int raw = *(int*)(ll + 0x20 + 4);
    int before;
    if (Ss_MutedVol(inst, &before)) raw = before;   // (split screen: muted here, the other game plays it)
    const float v = (float)raw / 65536.f;
    return v > -100.f && v < 30.f ? v : 0.f;
}

static DWORD SoundDareBank(void* obj) {   // USound + 2Ch: its Dare event id
    if (!obj || !ReadableMem((BYTE*)obj + 0x2C, 4)) return 0;
    return *(DWORD*)((BYTE*)obj + 0x2C) >> 16;
}

static void SetUnheard(void* obj, int on) {
    int slot = -1;
    for (int i = 0; i < UNHEARD_N; i++)
        if (g_unheardObj[i] == obj) { slot = i; break; }
    if (!on) { if (slot >= 0) g_unheardObj[slot] = 0; return; }
    if (slot < 0) {
        slot = 0;
        for (int i = 1; i < UNHEARD_N; i++)
            if (!g_unheardObj[i] || g_unheardAt[i] < g_unheardAt[slot]) slot = i;
    }
    g_unheardObj[slot] = obj;
    g_unheardAt[slot] = GetTickCount();
}

static int WasUnheard(void* obj) {
    for (int i = 0; i < UNHEARD_N; i++)
        if (obj && g_unheardObj[i] == obj) return GetTickCount() - g_unheardAt[i] < UNHEARD_MS;
    return 0;
}

// NPC barks wait this long before they go up: a voice released sooner never became audible
// (stolen, culled, its speaker killed): its subtitle flashed up for a frame and was taken down.
enum { LEAF_PEND_N = 8, LEAF_SHOW_DELAY_MS = 200 };
struct LeafPending { void* inst; const BarkLine* bark; DWORD at; int flags; };
static LeafPending g_leafPend[LEAF_PEND_N];
static volatile LONG g_leafPendUsed;

static void QueueLeafBark(void* inst, const BarkLine* b, int flags) {
    EnterCriticalSection(&g_dlgLock);
    int slot = 0;
    for (int i = 0; i < LEAF_PEND_N; i++) {
        if (!g_leafPend[i].inst) { slot = i; break; }
        if ((int)(g_leafPend[i].at - g_leafPend[slot].at) < 0) slot = i;   // else the oldest
    }
    g_leafPend[slot].inst = inst;
    g_leafPend[slot].bark = b;
    g_leafPend[slot].at = GetTickCount();
    g_leafPend[slot].flags = flags;
    g_leafPendUsed = 1;
    LeaveCriticalSection(&g_dlgLock);
}

// Each frame: the barks whose voice is still playing go up.
static void LeafBarkTick() {
    if (!g_leafPendUsed || !g_dlgLockInit) return;
    LeafPending show[LEAF_PEND_N];
    int nShow = 0, any = 0;
    const DWORD now = GetTickCount();
    EnterCriticalSection(&g_dlgLock);
    for (int i = 0; i < LEAF_PEND_N; i++) {
        LeafPending* p = &g_leafPend[i];
        if (!p->inst) continue;
        if ((int)(now - p->at) < LEAF_SHOW_DELAY_MS) { any = 1; continue; }
        show[nShow++] = *p;
        p->inst = 0;
    }
    g_leafPendUsed = any;
    LeaveCriticalSection(&g_dlgLock);
    for (int i = 0; i < nShow; i++) {
        const BarkLine* b = show[i].bark;
        if (BarkShownRecently(b->play)) continue;
        wchar_t name[96] = {};
        ToWide(b->play, name, 96);
        ShowDialogLine(0, 0, -1, name, b, show[i].flags);
    }
}

extern "C" void OnDareInstFree(void** pinst) {
    if (pinst && *pinst && Ss_AudioOn()) Ss_OnInstFree(*pinst);
    if (g_lvCount && pinst && *pinst && g_dlgLockInit) {
        EnterCriticalSection(&g_dlgLock);
        for (int i = 0; i < DLG_LINE_VOICE_N; i++)
            if (g_lv[i].obj && g_lv[i].inst == *pinst) g_lv[i].inst = 0;
        LeaveCriticalSection(&g_dlgLock);
    }
    if (!g_leafPendUsed || !pinst) return;   // hot path: every voice in the game ends here
    void* inst = *pinst;
    if (!inst) return;
    EnterCriticalSection(&g_dlgLock);
    for (int i = 0; i < LEAF_PEND_N; i++)
        if (g_leafPend[i].inst == inst) g_leafPend[i].inst = 0;   // ended before it went up
    LeaveCriticalSection(&g_dlgLock);
}

// Before Dare plays the leaf: split screen (split_screen.inc) may mute it (its volume, before the
// voice is made from it). The sound this leaf plays for a spoken line?
extern "C" void OnDareLeafPre(void* res, void* params) {
    if (!Ss_AudioOn()) return;
    int voice = 0;
    if (g_apDepth > 0 && GetCurrentThreadId() == g_apThread)
        for (int i = 0; i < g_apDepth && i < AUDIO_FRAME_N; i++) voice |= g_apFrame[i].voice;
    Ss_PreLeaf(res, params, voice);
}

extern "C" void OnDareLeafPlay(void* res, void* inst, void* params) {
    if (Ss_AudioOn()) Ss_OnLeaf(res, inst, params);   // (split screen: its volume back in the caller's parameters)
    if (!inst || inst == (void*)-1) return;   // picked but never played: no subtitle
    if (g_lvCount && g_dlgLockInit && res && !((DWORD)res & 3)) {   // a waiting line's voice?
        const DWORD hid = *(DWORD*)res, now = GetTickCount();
        EnterCriticalSection(&g_dlgLock);
        LineVoice* best = 0;   // the oldest waiting line of its bank
        for (int i = 0; i < DLG_LINE_VOICE_N; i++) {
            LineVoice* l = &g_lv[i];
            if (!l->obj || l->inst || (int)(now - l->at) >= 1500) continue;
            if (l->bank && (hid >> 16) != l->bank) continue;
            if (!best || (int)(l->at - best->at) < 0) best = l;
        }
        if (best) best->inst = inst;
        LeaveCriticalSection(&g_dlgLock);
    }
    const int heard = LeafHearing(params);
    if (g_apDepth > 0 && GetCurrentThreadId() == g_apThread && g_apDepth <= AUDIO_FRAME_N) {
        AudioFrame* f = &g_apFrame[g_apDepth - 1];
        f->leaves++;
        if (heard) f->heard = 1;
    }
    // (DisplayOnlyNativeDialogs: the barks spoken in a native language, whatever DialogShowBarks)
    if (!g_cfg.displayDialogs || (!g_cfg.dialogShowBarks && !g_cfg.dialogOnlyNative) || !res || ((DWORD)res & 3)) return;
    // SND_fn_vPlaySnd has already read res+4 / res+0xC, so the header is live.
    DWORD hid = *(DWORD*)res;
    if (*((DWORD*)res + 1) != 1 || !hid) return;
    DWORD bank = hid >> 16;
    if (bank < 0xEE || bank > 0x130) return;   // NPC bark banks only (dialog has its own path)
    if (g_cfg.dialogOnlyNative && !NativeBarkLeaf(hid)) return;
    EnsureBarks();
    const BarkLine* b = FindLeafBark(hid);
    if (!b) return;
    if (!heard) return;
    // Bank 0x130 holds only Play_seq_WT_* radio chatter leaves (checked in MAPS.LM0: 306 leaves,
    // none shared with other events).
    QueueLeafBark(inst, b, (bank == 0x130 ? BARK_LEAF_WT : 0) | (g_cfg.dialogOnlyNative ? BARK_LEAF_NATIVE : 0));
}

static void UrNoteLocalized(const wchar_t* sec, const wchar_t* key, const wchar_t* pkg, int optional, int path,
                            const wchar_t* text);   // ui_reload.inc

static const wchar_t* __cdecl H_Localize(const wchar_t* section, const wchar_t* key,
    const wchar_t* package, const wchar_t* lang, int optional, int pathFlag) {
    GameLocalizeFn fn = o_Localize ? o_Localize : (GameLocalizeFn)VA(SITE_LOCALIZE);
    // Settings.ini / OverrideTextLanguage — ignore Magma's pre-fallback lang.
    wchar_t forced[8] = {};
    char eff[16] = {};
    EffectiveTextLanguage(eff, 16);
    ToWide(eff, forced, 8);
    lang = forced;
    const wchar_t* s = fn(section, key, package, lang, optional, pathFlag);
    UrNoteLocalized(section, key, package, optional, pathFlag, s);   // (ui_reload.inc)
    // Load (and other loc scans) call Localize for every Speech_ key. That is not a spoken
    // line — only Talk/Speech natives mean the line is actually playing.
    if (!g_inDlgNative || g_locLoading || !g_cfg.displayDialogs || !s || !s[0] || s[0] == L'<')
        return s;
    if (g_dlgNativeUnheard) return s;   // this native's line was played out of hearing
    if (!key) return s;
    char keyA[40] = {}, secA[96] = {};
    WideCharToMultiByte(CP_ACP, 0, key, -1, keyA, 40, 0, 0);
    int speechId = ParseSpeechId(keyA);
    if (speechId < 0) return s;
    if (section) WideCharToMultiByte(CP_ACP, 0, section, -1, secA, 96, 0, 0);
    if (secA[0] && SkipDialogSection(secA)) return s;
    if (OverlayPriNow() > PRI_COM) return s;
    wchar_t tmp[768];
    wcsncpy(tmp, s, 767); tmp[767] = 0;
    FixOverlayWide(tmp, 768);
    char tmpA[160] = {};
    WideCharToMultiByte(CP_ACP, 0, tmp, -1, tmpA, 160, 0, 0);
    if (SkipJunkValue(tmpA)) return s;
    EnterCriticalSection(&g_dlgLock);
    snprintf(g_localizeSec, sizeof g_localizeSec, "%s", secA);
    LeaveCriticalSection(&g_dlgLock);
    ShowDialogLine(0, tmp, speechId);
    return s;
}

static int IsSafeUObject(void* obj) {
    if (!obj || ((DWORD)obj & 3)) return 0;
    MEMORY_BASIC_INFORMATION mbi = {};
    if (!VirtualQuery(obj, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return 0;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return 0;
    DWORD vt = *(DWORD*)obj;
    if (!vt || (vt & 3)) return 0;
    if (!VirtualQuery((void*)vt, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT) return 0;
    return 1;
}

static void EnqueueSound(void* obj) {
    if (!g_cfg.displayDialogs || !g_dlgLockInit || GameIsLoading()) return;
    if (!obj || ((DWORD)obj & 3)) return;
    EnterCriticalSection(&g_dlgLock);
    for (int i = 0; i < g_pendingDlgN; i++)
        if (g_pendingDlg[i] == obj) { LeaveCriticalSection(&g_dlgLock); return; }
    if (g_pendingDlgN >= 0 && g_pendingDlgN < 32)
        g_pendingDlg[g_pendingDlgN++] = obj;
    LeaveCriticalSection(&g_dlgLock);
}

static void PeekPatternSound(void* self) {
    if (!self || !IsSafeUObject(self)) return;
    BYTE* slot = (BYTE*)self + 0x4DC;
    if (ObjPtrOk(slot)) EnqueueSound(*(void**)slot);
}

static void __attribute__((thiscall)) H_ObjectConst(void* self, void* stack, void* result) {
    o_ObjectConst(self, stack, result);
    if (!g_inDlgNative || !result || ((DWORD)result & 3) || !ObjPtrOk(result)) return;
    QueueDialogSound(*(void**)result);
}

static void __attribute__((thiscall)) H_Talk(void* self, void* stack, void* result) {
    if (g_cfg.displayDialogs && self && IsSafeUObject(self))
        RememberPattern(self);
    if (!g_inDlgNative) g_dlgNativeUnheard = 0;
    g_inDlgNative++;
    o_Talk(self, stack, result);
    g_inDlgNative--;
}

static void __attribute__((thiscall)) H_Speech(void* self, void* stack, void* result) {
    if (g_cfg.displayDialogs && self && IsSafeUObject(self))
        RememberPattern(self);
    // Match Talk: Localize during Speech may drive COM_* / Communications overlays.
    if (!g_inDlgNative) g_dlgNativeUnheard = 0;
    g_inDlgNative++;
    o_Speech(self, stack, result);
    g_inDlgNative--;
    if (g_cfg.displayDialogs) PeekPatternSound(self);
}

static void HookAudioFromActor(void* actor) {
    static int hooked;
    if (hooked || !actor || !ObjPtrOk(actor)) return;
    DWORD level = *(DWORD*)((BYTE*)actor + 0x7C);
    if (!level || (level & 3) || !ObjPtrOk((void*)level)) return;
    DWORD eng = *(DWORD*)((BYTE*)level + 0x38);
    if (!eng || (eng & 3) || !ObjPtrOk((void*)eng)) return;
    DWORD audio = *(DWORD*)((BYTE*)eng + 0x48);
    if (!audio || (audio & 3) || !ObjPtrOk((void*)audio)) return;
    DWORD* vt = *(DWORD**)audio;
    if (!vt || ((DWORD)vt & 3) || !ObjPtrOk(vt) || !ObjPtrOk(vt + 32)) return;
    DWORD fn = vt[0x7C / 4];
    hooked = 1;
    if (fn != VA(SITE_DARE_PLAYSOUND)) {   // another audio subsystem: subtitles queued before the play
        RLog("subtitles: audio PlaySound not matching (hearing distance off)");
        return;
    }
    o_AudioPlay = fn;
    g_audioWrapped = 1;
    DWORD hook = (DWORD)(void*)AudioPlay_Hook;
    WriteMem((DWORD)&vt[0x7C / 4], &hook, 4);
}

extern "C" void EnqueuePlayedSoundEx(void* actor, void* obj) {
    HookAudioFromActor(actor);
    if (!g_audioWrapped) EnqueuePlayedSound(obj);   // else after the play: OnAudioPlayEnd
}

extern "C" void OnAudioPlayBegin(void* actor, void* obj) {
    (void)actor;
    if (!g_apDepth) g_apThread = GetCurrentThreadId();
    else if (GetCurrentThreadId() != g_apThread) return;
    if (g_apDepth < AUDIO_FRAME_N) {
        AudioFrame* f = &g_apFrame[g_apDepth];
        f->obj = obj; f->leaves = 0; f->heard = 0; f->rel = 0;
        f->voice = Ss_AudioOn() ? Ss_VoiceObj(obj) : 0;   // (split screen: a line heard by both players once)
        wchar_t nb[256] = {};
        if (g_cfg.displayDialogs && obj && IsSafeUObject(obj) && ObjName(obj, nb, 256) && nb[0]) {
            int rel = IsDialogSoundName(nb);
            if (!rel && g_cfg.dialogShowBarks && !IsNpcBarkName(nb) && !IsSeqPlayName(nb) && !IsRandomPlayName(nb)) {
                EnsureBarks();
                rel = FindBarkName(nb) != 0;
            }
            f->rel = rel;   // (NPC barks: decided per leaf, OnDareLeafPlay)
        }
    }
    g_apDepth++;
}

// A dialog sound whose every leaf is out of hearing: no subtitle, and a line already put up for
// it (by its sound, or by its Talk / Speech native through Localize just before) is taken down.
static void DialogNotHeard(void* obj) {
    if (!g_cfg.displayDialogs || !obj || !IsSafeUObject(obj)) return;
    wchar_t buf[256] = {};
    if (!ObjName(obj, buf, 256) || !buf[0]) return;
    // Echelon comms and interrogations always play in full (2D, or at Sam)
    if (wcsstr(buf, L"COM_") || wcsstr(buf, L"INT_")) { EnqueuePlayedSound(obj); return; }
    // only sounds that would get a subtitle (EnqueuePlayedSound); NPC barks: OnDareLeafPlay
    if (!IsDialogSoundName(buf)) {
        if (!g_cfg.dialogShowBarks || IsNpcBarkName(buf) || IsSeqPlayName(buf) || IsRandomPlayName(buf))
            return;
        EnsureBarks();
        if (!FindBarkName(buf)) return;
    }
    const CueBind* cue = IsDialogSoundName(buf) ? FindCue(buf) : 0;
    EnterCriticalSection(&g_dlgLock);
    SetUnheard(obj, 1);
    for (int i = 0; i < g_pendingDlgN; i++)
        if (g_pendingDlg[i] == obj) { g_pendingDlg[i] = g_pendingDlg[--g_pendingDlgN]; i--; }
    if (g_inDlgNative) g_dlgNativeUnheard = 1;
    DWORD now = GetTickCount();
    if (g_dlgHideAt > now) {
        int same = g_dlgSoundObj == obj;
        if (!same && !g_dlgSoundObj && g_dlgFromLocalize && g_dlgPri == PRI_CNV && now - g_dlgShownAt < 1500)
            same = !cue || !cue->section[0] || !g_localizeSec[0] || !_stricmp(cue->section, g_localizeSec);
        if (same) g_dlgHideAt = now;
    }
    LeaveCriticalSection(&g_dlgLock);
}

extern "C" void OnAudioPlayEnd(void* actor, void* obj) {
    (void)actor;
    if (g_apDepth <= 0 || GetCurrentThreadId() != g_apThread) { EnqueuePlayedSound(obj); return; }
    g_apDepth--;
    if (g_apDepth >= AUDIO_FRAME_N) { EnqueuePlayedSound(obj); return; }
    AudioFrame f = g_apFrame[g_apDepth];
    if (g_apDepth > 0 && g_apDepth <= AUDIO_FRAME_N) {
        AudioFrame* up = &g_apFrame[g_apDepth - 1];
        if (f.leaves) {
            up->leaves += f.leaves;
            if (f.heard) up->heard = 1;
        }
        if (up->obj == obj) return;   // the same sound replayed inside its own play: decided there
    }
    if (g_dlgLockInit && f.rel) {
        EnterCriticalSection(&g_dlgLock);
        AwaitDone(obj);
        LeaveCriticalSection(&g_dlgLock);
    }
    if (f.leaves && !f.heard) { DialogNotHeard(obj); return; }
    // a conversation line: up once its voice has started loud enough (DialogVoiceTick); one
    // whose voice is not found goes up anyway
    if (f.rel && g_dlgLockInit && obj && IsSafeUObject(obj)) {
        wchar_t nb[256] = {};
        if (ObjName(obj, nb, 256) && IsDialogSoundName(nb) && !wcsstr(nb, L"COM_") && !wcsstr(nb, L"INT_")) {
            EnterCriticalSection(&g_dlgLock);
            SetUnheard(obj, 0);
            LineVoice* l = 0;
            for (int i = 0; i < DLG_LINE_VOICE_N && !l; i++)
                if (g_lv[i].obj == obj) l = &g_lv[i];   // replayed: wait anew
            for (int i = 0; i < DLG_LINE_VOICE_N && !l; i++)
                if (!g_lv[i].obj) l = &g_lv[i];
            if (l) {
                if (!l->obj) InterlockedIncrement(&g_lvCount);
                l->bank = SoundDareBank(obj);
                l->at = GetTickCount();
                l->inst = 0;
                l->obj = obj;
            }
            LeaveCriticalSection(&g_dlgLock);
            if (!l) EnqueuePlayedSound(obj);   // (all slots busy: as before)
            return;
        }
    }
    if (f.leaves && g_dlgLockInit) {
        EnterCriticalSection(&g_dlgLock);
        SetUnheard(obj, 0);
        LeaveCriticalSection(&g_dlgLock);
    }
    EnqueuePlayedSound(obj);
}

extern "C" void QueueDialogSound(void* obj) {
    if (!g_inDlgNative) return;
    wchar_t buf[256] = {};
    if (obj && IsSafeUObject(obj) && ObjName(obj, buf, 256) && buf[0])
        RememberCueCode(buf);
    if (g_audioWrapped && g_dlgLockInit && obj && IsSafeUObject(obj)) {   // shown as it plays
        EnterCriticalSection(&g_dlgLock);
        AwaitPlay(obj);
        LeaveCriticalSection(&g_dlgLock);
        return;
    }
    EnqueueSound(obj);
}

extern "C" void EnqueuePlayedSound(void* obj) {
    if (!g_cfg.displayDialogs || !g_dlgLockInit) return;
    if (!obj || !IsSafeUObject(obj)) return;
    wchar_t buf[256] = {};
    if (!ObjName(obj, buf, 256) || !buf[0]) return;
    if (IsDialogSoundName(buf)) {
        EnqueueSound(obj);
        return;
    }
    // NPC barks are shown by the Dare leaf hook. Magma names are Dare *event* ids while
    // P_Barks text belongs to leaf *resource* ids, so a name lookup would show another line.
    if (!g_cfg.dialogShowBarks || IsNpcBarkName(buf)) return;
    if (IsSeqPlayName(buf) || IsRandomPlayName(buf)) return;
    EnsureBarks();
    if (!FindBarkName(buf)) return;
    if (GameIsLoading()) EnqueueSound(obj);
    else ShowIfDialogSound(obj);
}

// Each frame: the waiting line goes up once its voice has started loud enough (no voice found:
// by its speaker's distance).
static void DialogVoiceTick() {
    if (!g_lvCount || !g_dlgLockInit) return;
    void* show[DLG_LINE_VOICE_N];
    int nShow = 0;
    const DWORD now = GetTickCount();
    EnterCriticalSection(&g_dlgLock);
    for (int i = 0; i < DLG_LINE_VOICE_N; i++) {
        LineVoice* l = &g_lv[i];
        if (!l->obj || (!l->inst && (int)(now - l->at) < DLG_VOICE_WAIT_MS)) continue;
        const float att = l->inst ? VoiceAttDb(l->inst) : 1.f;
        const float vol = l->inst ? VoiceVolDb(l->inst) : 0.f;
        const float occ = l->inst ? VoiceOcclDb(l->inst) : 0.f;
        const int voiced = att <= 0.f;
        int heard = !voiced || vol + att + occ >= DLG_HEAR_DB;
        if (!heard && l->inst && ReadableMem(l->inst, 4)) {   // split screen: near player 2
            BYTE* ll = *(BYTE**)l->inst;
            if (ll && !((DWORD)ll & 3) && ReadableMem(ll, 0x114) && LeafHearing(ll + 0x20, 1)) heard = 1;
        }
        if (heard) show[nShow++] = l->obj;
        else SetUnheard(l->obj, 1);
        l->obj = 0;
        InterlockedDecrement(&g_lvCount);
    }
    LeaveCriticalSection(&g_dlgLock);
    for (int i = 0; i < nShow; i++) EnqueueSound(show[i]);
}

static void DrainDialogSounds() {
    void* pending[32];
    int n = 0;
    DialogVoiceTick();
    LeafBarkTick();
    if (g_dlgLockInit) {   // a conversation sound never seen playing: shown anyway
        DWORD now = GetTickCount();
        for (int i = 0; i < DLG_AWAIT_N; i++) {
            if (!g_awaitObj[i] || (int)(now - g_awaitAt[i]) < DLG_AWAIT_MS) continue;
            EnterCriticalSection(&g_dlgLock);
            void* o = g_awaitObj[i];
            g_awaitObj[i] = 0;
            LeaveCriticalSection(&g_dlgLock);
            if (o) EnqueueSound(o);
        }
    }
    if (!g_dlgLockInit || !g_pendingDlgN) return;   // usual frame: nothing queued, no lock
    EnterCriticalSection(&g_dlgLock);
    n = g_pendingDlgN;
    if (n > 32) n = 32;
    if (n > 0) memcpy(pending, g_pendingDlg, (size_t)n * sizeof(void*));
    g_pendingDlgN = 0;
    LeaveCriticalSection(&g_dlgLock);
    for (int i = 0; i < n; i++)
        ShowIfDialogSound(pending[i]);
}

extern "C" void ShowIfDialogSound(void* obj) {
    if (!g_cfg.displayDialogs || !obj || ((DWORD)obj & 3)) return;
    if (!IsSafeUObject(obj)) return;
    if (g_dlgLockInit) {
        EnterCriticalSection(&g_dlgLock);
        int unheard = WasUnheard(obj);
        LeaveCriticalSection(&g_dlgLock);
        if (unheard) return;
    }
    wchar_t buf[256] = {};
    if (!ObjName(obj, buf, 256) || !buf[0]) return;
    RememberCueCode(buf);
    if (!IsDialogSoundName(buf)) {   // non-NPC P_Barks lines (GEN_* etc.); NPC barks: leaf hook
        if (!g_cfg.dialogShowBarks || IsNpcBarkName(buf)) return;
        EnsureBarks();
        if (!FindBarkName(buf)) return;
        char play[80] = {};
        if (PlayLeaf(buf, play, 80)) {
            LowerPlayKey(play);
            if (BarkShownRecently(play)) return;
        }
    }
    int mission = SoundMission(buf);
    if (mission >= 0 && mission <= 11) LoadMissionLoc(mission);
    if (wcsstr(buf, L"COM_") && !g_cfg.dialogShowEchelonComms) return;
    ShowDialogLine(obj, 0);
}

static void __attribute__((thiscall)) H_SpeechPlay(void* self, void* a, void* b) {
    if (g_cfg.displayDialogs && self && IsSafeUObject(self)) {
        RememberPattern(self);
        BYTE* slot = (BYTE*)self + 0x4DC;
        if (ObjPtrOk(slot)) PeekPatternSound(self);
    }
    o_SpeechPlay(self, a, b);
}

static void __attribute__((thiscall)) H_NotifyConv(void* self, void* stack, void* result) {
    if (g_cfg.displayDialogs) {
        EnterCriticalSection(&g_dlgLock);
        DWORD now = GetTickCount();
        // The end of the previous line's audio can be reported just after the next line went
        // up (same tick); only a line that has been on screen a while is the one that ended.
        if (now - g_dlgShownAt >= 1000 && g_dlgHideAt > now + 1500) g_dlgHideAt = now + 1500;
        LeaveCriticalSection(&g_dlgLock);
    }
    o_NotifyConv(self, stack, result);
}

static void Dialog_Release() {
    if (g_dlgTex) { g_dlgTex->Release(); g_dlgTex = 0; }
    g_dlgTexW = g_dlgTexH = 0;
    g_dlgTexCapW = g_dlgTexCapH = 0;
    g_dlgTexOwner = 0;
    g_dlgDev = 0;
    free(g_dlgScratch); g_dlgScratch = 0; g_dlgScratchN = 0;
    if (g_dlgFont) { DeleteObject(g_dlgFont); g_dlgFont = 0; }
    if (g_vidFont) { DeleteObject(g_vidFont); g_vidFont = 0; }
}

static HFONT MakeOverlayFont(int size, int bold, HFONT* slot, int* haveSize, int* haveBold) {
    if (*slot && *haveSize == size && *haveBold == bold) return *slot;
    if (*slot) DeleteObject(*slot);
    *haveSize = size;
    *haveBold = bold;
    int h = size;
    if (h < 8) h = 8;
    if (h > 96) h = 96;
    *slot = CreateFontA(-h, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL,
                        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                        CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                        "Tahoma");
    return *slot;
}

static HFONT DlgFont() {
    return MakeOverlayFont(g_cfg.dialogFontSize, g_cfg.dialogBold, &g_dlgFont, &g_dlgFontSize, &g_dlgFontBold);
}

static HFONT VidFont() {
    return MakeOverlayFont(g_cfg.dialogVideoFontSize, g_cfg.dialogVideoBold, &g_vidFont, &g_vidFontSize, &g_vidFontBold);
}

// Glyph coverage from white-on-black AA (avoids magenta chroma fringing).
static unsigned PixCov(unsigned v) {
    unsigned r = (v >> 16) & 255, g = (v >> 8) & 255, b = v & 255;
    unsigned m = r > g ? r : g;
    return m > b ? m : b;
}

static void DrawWhiteText(HDC hdc, RECT* r, const wchar_t* s, int fmt) {
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    DrawTextW(hdc, s, -1, r, fmt);
}

static void DrawWhiteOutline(HDC hdc, RECT* r, const wchar_t* s, int fmt, int outlinePx) {
    if (outlinePx <= 0) return;
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    for (int dy = -outlinePx; dy <= outlinePx; dy++) {
        for (int dx = -outlinePx; dx <= outlinePx; dx++) {
            if (!dx && !dy) continue;
            RECT o = *r;
            OffsetRect(&o, dx, dy);
            DrawTextW(hdc, s, -1, &o, fmt);
        }
    }
}

static void BlendCovOnto(unsigned* dst, const unsigned* src, int count, DWORD rgb, unsigned masterA) {
    unsigned sr = (rgb >> 16) & 255, sg = (rgb >> 8) & 255, sb = rgb & 255;
    for (int i = 0; i < count; i++) {
        unsigned cov = PixCov(src[i]);
        if (!cov) continue;
        unsigned sa = (cov * masterA) / 255;
        if (!sa) continue;
        unsigned d = dst[i];
        unsigned da = d >> 24;
        if (sa == 255 || !da) {   // opaque source or empty destination: plain store
            dst[i] = (sa << 24) | (sr << 16) | (sg << 8) | sb;
            continue;
        }
        unsigned dr = (d >> 16) & 255, dg = (d >> 8) & 255, db = d & 255;
        unsigned oa = sa + (da * (255 - sa)) / 255;
        if (!oa) { dst[i] = 0; continue; }
        unsigned orr = (sr * sa + dr * da * (255 - sa) / 255) / oa;
        unsigned org = (sg * sa + dg * da * (255 - sa) / 255) / oa;
        unsigned orb = (sb * sa + db * da * (255 - sa) / 255) / oa;
        dst[i] = (oa << 24) | (orr << 16) | (org << 8) | orb;
    }
}

static void PaintGlyph(HDC hdc, unsigned* bits, unsigned* tmp, unsigned* out, int count,
                       RECT* r, const wchar_t* s, int fmt, int outlinePx,
                       DWORD outlineRgb, DWORD fillRgb, unsigned masterA, unsigned outlineA) {
    if (outlinePx > 0) {
        memset(bits, 0, (size_t)count * 4);
        DrawWhiteOutline(hdc, r, s, fmt, outlinePx);
        memcpy(tmp, bits, (size_t)count * 4);
        memset(bits, 0, (size_t)count * 4);
        DrawWhiteText(hdc, r, s, fmt);
        BlendCovOnto(out, tmp, count, outlineRgb, masterA * outlineA / 255);
        BlendCovOnto(out, bits, count, fillRgb, masterA);
    } else {
        memset(bits, 0, (size_t)count * 4);
        DrawWhiteText(hdc, r, s, fmt);
        BlendCovOnto(out, bits, count, fillRgb, masterA);
    }
}

static int BuildDialogBitmap(IDirect3DDevice9* d, const wchar_t* full, const wchar_t* speaker,
                             int speakerIdx, UINT sw, UINT sh, int video) {
    HFONT font = video ? VidFont() : DlgFont();
    int fontSize = video ? g_cfg.dialogVideoFontSize : g_cfg.dialogFontSize;
    DWORD textColor = video ? g_cfg.dialogVideoColor : g_cfg.dialogColor;
    DWORD bgColor = video ? g_cfg.dialogVideoBgColor : g_cfg.dialogBgColor;
    int textAlpha = video ? g_cfg.dialogVideoAlpha : g_cfg.dialogAlpha;
    int bgAlpha = video ? g_cfg.dialogVideoBgAlpha : g_cfg.dialogBgAlpha;
    int outlinePx = video ? g_cfg.dialogVideoOutlinePx : g_cfg.dialogOutlinePx;
    DWORD outlineColor = video ? g_cfg.dialogVideoOutlineColor : g_cfg.dialogOutlineColor;
    const unsigned outlineA = (unsigned)(video ? g_cfg.dialogVideoOutlineAlpha : g_cfg.dialogOutlineAlpha);
    if (!font) return 0;
    if (!full) return 0;
    int maxW = (int)(sw * g_cfg.dialogMaxWidthPct / 100);
    if (maxW < 200) maxW = (int)sw;
    if (maxW < 32) return 0;
    if ((int)sw > 0 && maxW > (int)sw) maxW = (int)sw;
    const int padX = 12 + outlinePx, padY = 8 + outlinePx;

    wchar_t name[64] = {}, body[768] = {}, draw[768] = {};
    int showName = !video && !g_cfg.hideSpeakerName && speaker && speaker[0];
    if (showName) {
        wcsncpy(name, speaker, 63);
        SplitSpeaker(full, name, 64, body, 768);
        if (!name[0]) wcsncpy(name, speaker, 63);
        if (!body[0]) wcsncpy(body, full, 767);
        wcsncpy(draw, full, 767);
    } else {
        wcsncpy(draw, full, 767);
        wcsncpy(body, full, 767);
        if (!video && g_cfg.hideSpeakerName) {      // a name the line itself starts with goes too
            wchar_t lead[64] = {}, rest[768] = {};
            SplitSpeaker(full, lead, 64, rest, 768);
            if (lead[0] && rest[0]) { wcsncpy(draw, rest, 767); wcsncpy(body, rest, 767); }
        }
    }
    name[63] = 0; body[767] = 0; draw[767] = 0;

    HDC screen = GetDC(0);
    HDC hdc = screen ? CreateCompatibleDC(screen) : 0;
    if (!hdc) {
        if (screen) ReleaseDC(0, screen);
        return 0;
    }
    HGDIOBJ oldFont = SelectObject(hdc, font);

    int split = showName;
    wchar_t head[96] = {};
    SIZE hs = {}, bs = {};
    int wrap = 0;
    int textW = 8, textH = fontSize;
    const wchar_t* bodyStr = body[0] ? body : full;
    if (split) {
        const wchar_t* sep = L": ";
        int nl = (int)wcslen(name);
        if (nl > 88) nl = 88;
        memcpy(head, name, (size_t)nl * sizeof(wchar_t));
        head[nl] = 0;
        wcsncat(head, sep, 95 - nl);
        GetTextExtentPoint32W(hdc, head, (int)wcslen(head), &hs);
        GetTextExtentPoint32W(hdc, bodyStr, (int)wcslen(bodyStr), &bs);
        wrap = (hs.cx + bs.cx) > (maxW - padX * 2);
        if (!wrap) {
            textW = hs.cx + bs.cx;
            textH = hs.cy > bs.cy ? hs.cy : bs.cy;
        } else {
            RECT br = {0, 0, maxW - padX * 2, 0};
            DrawTextW(hdc, bodyStr, -1, &br, DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
            int bw = br.right - br.left;
            int bh = br.bottom - br.top;
            textW = hs.cx > bw ? hs.cx : bw;
            textH = hs.cy + 4 + bh;
        }
    } else {
        GetTextExtentPoint32W(hdc, draw, (int)wcslen(draw), &bs);
        if (bs.cx <= maxW - padX * 2) {
            textW = bs.cx;
            textH = bs.cy > 0 ? bs.cy : fontSize;
        } else {
            RECT mr = {0, 0, maxW - padX * 2, 0};
            DrawTextW(hdc, draw, -1, &mr, DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
            textW = mr.right - mr.left;
            textH = mr.bottom - mr.top;
        }
    }
    if (textW < 8) textW = 8;
    if (textH < fontSize) textH = fontSize;
    int boxW = textW + padX * 2;
    int boxH = textH + padY * 2;
    if (boxW > (int)sw) boxW = (int)sw;
    if (boxH > (int)sh / 3) boxH = (int)sh / 3;
    if (boxW < 16) boxW = 16;
    if (boxH < 16) boxH = 16;
    if (boxW > 2047) boxW = 2047;   // +1 edge texel stays within a 2048 texture
    if (boxH > 1023) boxH = 1023;

    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = boxW;
    bi.bmiHeader.biHeight = -boxH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = 0;
    HBITMAP bmp = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, 0, 0);
    if (!bmp || !bits) {
        SelectObject(hdc, oldFont); DeleteDC(hdc); ReleaseDC(0, screen);
        return 0;
    }
    HGDIOBJ oldBmp = SelectObject(hdc, bmp);
    int count = boxW * boxH;
    unsigned* px = (unsigned*)bits;
    if (g_dlgScratchN < (size_t)count * 2) {
        free(g_dlgScratch);
        g_dlgScratch = (unsigned*)malloc((size_t)count * 2 * 4);
        g_dlgScratchN = g_dlgScratch ? (size_t)count * 2 : 0;
    }
    if (!g_dlgScratch) {
        SelectObject(hdc, oldFont); SelectObject(hdc, oldBmp);
        DeleteObject(bmp); DeleteDC(hdc); ReleaseDC(0, screen);
        return 0;
    }
    unsigned* tmp = g_dlgScratch;
    unsigned* out = g_dlgScratch + count;
    memset(out, 0, (size_t)count * 4);

    DWORD bodyRgb = textColor;
    DWORD nameRgb = bodyRgb;
    int colorSpeaker = !video && (showName || (speaker && speaker[0] && g_cfg.dialogMatchLineColor));
    if (colorSpeaker && g_cfg.dialogSpeakerColorsEnabled) {
        int n = g_cfg.dialogSpeakerColorN;
        if (n < 1) n = MAX_DLG_SPEAKERS;
        int si = g_cfg.dialogSpeakerColors ? speakerIdx : 0;
        if (si < 0 || si >= n) si = 0;
        nameRgb = g_cfg.dialogSpeakerColor[si];
        if (g_cfg.dialogMatchLineColor) bodyRgb = nameRgb;
    }

    unsigned textA = (unsigned)textAlpha;
    if (!split) {
        RECT rc = {padX, padY, boxW - padX, boxH - padY};
        PaintGlyph(hdc, px, tmp, out, count, &rc, draw, DT_WORDBREAK | DT_CENTER | DT_NOPREFIX,
                   outlinePx, outlineColor, bodyRgb, textA, outlineA);
    } else if (!wrap) {
        int x = (boxW - (hs.cx + bs.cx)) / 2;
        if (x < padX) x = padX;
        RECT nr = {x, padY, x + hs.cx + 2, boxH - padY};
        RECT brc = {x + hs.cx, padY, boxW - padX, boxH - padY};
        PaintGlyph(hdc, px, tmp, out, count, &nr, head, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX,
                   outlinePx, outlineColor, nameRgb, textA, outlineA);
        PaintGlyph(hdc, px, tmp, out, count, &brc, bodyStr, DT_WORDBREAK | DT_LEFT | DT_NOPREFIX,
                   outlinePx, outlineColor, bodyRgb, textA, outlineA);
    } else {
        RECT nr = {padX, padY, boxW - padX, padY + hs.cy + 2};
        RECT brc = {padX, padY + hs.cy + 4, boxW - padX, boxH - padY};
        PaintGlyph(hdc, px, tmp, out, count, &nr, head, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX,
                   outlinePx, outlineColor, nameRgb, textA, outlineA);
        PaintGlyph(hdc, px, tmp, out, count, &brc, bodyStr, DT_WORDBREAK | DT_CENTER | DT_NOPREFIX,
                   outlinePx, outlineColor, bodyRgb, textA, outlineA);
    }

    unsigned bgA = (unsigned)bgAlpha;
    unsigned bg = (bgA << 24) | (bgColor & 0x00FFFFFFu);
    for (int i = 0; i < count; i++)
        px[i] = (out[i] >> 24) ? out[i] : (bgA ? bg : 0);
    // (split screen: player 1's game shows it in a window over the whole screen, from these pixels)
    g_dlgPix.assign(px, px + count);
    g_dlgPixW = boxW;
    g_dlgPixH = boxH;
    g_dlgPixVer++;

    // Every new line used to re-create the texture (size changes per line). Keep one texture
    // that only grows and upload just the used rectangle.
    UINT needW = (UINT)boxW + 1, needH = (UINT)boxH + 1;
    if (!g_dlgTex || g_dlgDev != d || g_dlgTexCapW < needW || g_dlgTexCapH < needH) {
        UINT capW = 256, capH = 64;
        while (capW < needW) capW <<= 1;
        while (capH < needH) capH <<= 1;
        if (g_dlgTex && g_dlgDev == d) {   // grow only
            if (capW < g_dlgTexCapW) capW = g_dlgTexCapW;
            if (capH < g_dlgTexCapH) capH = g_dlgTexCapH;
        }
        if (g_dlgTex) { g_dlgTex->Release(); g_dlgTex = 0; }
        g_dlgTexCapW = g_dlgTexCapH = 0;
        g_internal = true;
        if (FAILED(d->CreateTexture(capW, capH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_dlgTex, 0))) {
            g_dlgTex = 0;
            g_internal = false;
            g_dlgTexOwner = 0;
            SelectObject(hdc, oldFont); SelectObject(hdc, oldBmp);
            DeleteObject(bmp); DeleteDC(hdc); ReleaseDC(0, screen);
            return 0;
        }
        g_internal = false;
        g_dlgTexCapW = capW; g_dlgTexCapH = capH; g_dlgDev = d;
    }
    g_dlgTexW = boxW; g_dlgTexH = boxH;
    g_dlgTexOwner = video ? 2 : 1;
    D3DLOCKED_RECT lr;
    RECT up = {0, 0, (LONG)needW, (LONG)needH};
    if (SUCCEEDED(g_dlgTex->LockRect(0, &lr, &up, 0))) {
        unsigned* srcp = (unsigned*)bits;
        unsigned char* dstp = (unsigned char*)lr.pBits;
        for (int y = 0; y < (int)needH; y++) {
            const unsigned* sr = srcp + (y < boxH ? y : boxH - 1) * boxW;   // edge row repeated
            unsigned* dr = (unsigned*)(dstp + y * lr.Pitch);
            memcpy(dr, sr, (size_t)boxW * 4);
            dr[boxW] = sr[boxW - 1];   // edge column repeated: no stale texels when filtering
        }
        g_dlgTex->UnlockRect(0);
    }

    SelectObject(hdc, oldFont);
    SelectObject(hdc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(hdc);
    ReleaseDC(0, screen);
    return 1;
}

struct DlgVtx { float x, y, z, rhw; DWORD color; float u, v; };

static int GameIsPaused() {
    void* m = g_magmaCpp;
    if (!m || ((DWORD)m & 3) || !ReadableMem((BYTE*)m + MAGMA_PAUSE_CTRL, 4)) return 0;
    void* ctrl = *(void**)((BYTE*)m + MAGMA_PAUSE_CTRL);
    if (!ctrl || ((DWORD)ctrl & 3) || !ReadableMem(ctrl, PAUSE_SHOWN + 1)) return 0;
    if (*(DWORD*)ctrl != VA(SITE_PAUSE_CTRL_VT)) return 0;
    BYTE shown = *((BYTE*)ctrl + PAUSE_SHOWN);
    if (!g_pauseTrustShown) {
        if (shown) return 0;
        g_pauseTrustShown = 1;
    }
    return shown != 0;
}

// The back buffer's size, asked every time: a device reset may change it (a resolution change)
// and keep the device.
static int DlgBackSize(IDirect3DDevice9* d, UINT* sw, UINT* sh) {
    IDirect3DSurface9* bb = 0;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return 0;
    D3DSURFACE_DESC bd;
    const bool got = SUCCEEDED(bb->GetDesc(&bd));
    bb->Release();
    if (!got || !bd.Width || !bd.Height) return 0;
    *sw = bd.Width;
    *sh = bd.Height;
    return 1;
}

// atX >= 0: centred on x = atX, its top at atY (settings_page.inc's preview); else at the bottom.
static void DrawDialogQuad(IDirect3DDevice9* d, UINT sw, UINT sh, int atX = -1, int atY = 0) {
    if (!g_dlgTex || !g_dlgTexCapW || !g_dlgTexCapH) return;   // before any Get* AddRef
    DWORD zEn, zWr, ab, src, dst, at, cull, lit, fog, sten, scis, cwe, srgb;
    DWORD cop, ca1, ca2, aop, aa1, aa2, smin, smag, smip, fvf;
    D3DVIEWPORT9 vp = {};
    IDirect3DVertexShader9* vs = 0;
    IDirect3DPixelShader9* ps = 0;
    IDirect3DBaseTexture9* tex = 0;
    IDirect3DVertexDeclaration9* decl = 0;
    IDirect3DVertexBuffer9* vb = 0;
    IDirect3DIndexBuffer9* ib = 0;
    UINT vbOff = 0, vbStride = 0;
    d->GetRenderState(D3DRS_ZENABLE, &zEn);
    d->GetRenderState(D3DRS_ZWRITEENABLE, &zWr);
    d->GetRenderState(D3DRS_ALPHABLENDENABLE, &ab);
    d->GetRenderState(D3DRS_SRCBLEND, &src);
    d->GetRenderState(D3DRS_DESTBLEND, &dst);
    d->GetRenderState(D3DRS_ALPHATESTENABLE, &at);
    d->GetRenderState(D3DRS_CULLMODE, &cull);
    d->GetRenderState(D3DRS_LIGHTING, &lit);
    d->GetRenderState(D3DRS_FOGENABLE, &fog);
    d->GetRenderState(D3DRS_STENCILENABLE, &sten);
    d->GetRenderState(D3DRS_SCISSORTESTENABLE, &scis);
    d->GetRenderState(D3DRS_COLORWRITEENABLE, &cwe);
    d->GetRenderState(D3DRS_SRGBWRITEENABLE, &srgb);
    d->GetViewport(&vp);
    d->GetTextureStageState(0, D3DTSS_COLOROP, &cop);
    d->GetTextureStageState(0, D3DTSS_COLORARG1, &ca1);
    d->GetTextureStageState(0, D3DTSS_COLORARG2, &ca2);
    d->GetTextureStageState(0, D3DTSS_ALPHAOP, &aop);
    d->GetTextureStageState(0, D3DTSS_ALPHAARG1, &aa1);
    d->GetTextureStageState(0, D3DTSS_ALPHAARG2, &aa2);
    d->GetSamplerState(0, D3DSAMP_MINFILTER, &smin);
    d->GetSamplerState(0, D3DSAMP_MAGFILTER, &smag);
    d->GetSamplerState(0, D3DSAMP_MIPFILTER, &smip);
    d->GetVertexShader(&vs);
    d->GetPixelShader(&ps);
    d->GetTexture(0, &tex);
    d->GetFVF(&fvf);
    d->GetVertexDeclaration(&decl);
    d->GetStreamSource(0, &vb, &vbOff, &vbStride);
    d->GetIndices(&ib);

    int pad = (int)(sh * (g_cfg.dialogPadPct / 100.0f));
    // Whole-pixel position and the D3D9 -0.5 texel offset: 1:1 texels, no bilinear blur.
    float x0 = (float)(((int)sw - (int)g_dlgTexW) / 2) - 0.5f;
    float y1 = (float)((int)sh - pad) - 0.5f;
    if (atX >= 0) {
        x0 = (float)(atX - (int)g_dlgTexW / 2) - 0.5f;
        y1 = (float)(atY + (int)g_dlgTexH) - 0.5f;
    }
    float y0 = y1 - (float)g_dlgTexH;
    float x1 = x0 + (float)g_dlgTexW;
    float u1 = (float)g_dlgTexW / (float)g_dlgTexCapW;
    float v1 = (float)g_dlgTexH / (float)g_dlgTexCapH;
    DlgVtx v[4] = {
        {x0, y0, 0, 1, 0xFFFFFFFF, 0, 0},
        {x1, y0, 0, 1, 0xFFFFFFFF, u1, 0},
        {x0, y1, 0, 1, 0xFFFFFFFF, 0, v1},
        {x1, y1, 0, 1, 0xFFFFFFFF, u1, v1},
    };

    bool wasInternal = g_internal;
    g_internal = true;
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetRenderState(D3DRS_FOGENABLE, FALSE);
    d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    d->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    D3DVIEWPORT9 nvp = { 0, 0, sw, sh, 0.0f, 1.0f };
    d->SetViewport(&nvp);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetVertexShader(0);
    d->SetPixelShader(0);
    d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    d->SetTexture(0, g_dlgTex);
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(DlgVtx));

    d->SetRenderState(D3DRS_ZENABLE, zEn);
    d->SetRenderState(D3DRS_ZWRITEENABLE, zWr);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, ab);
    d->SetRenderState(D3DRS_SRCBLEND, src);
    d->SetRenderState(D3DRS_DESTBLEND, dst);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, at);
    d->SetRenderState(D3DRS_CULLMODE, cull);
    d->SetRenderState(D3DRS_LIGHTING, lit);
    d->SetRenderState(D3DRS_FOGENABLE, fog);
    d->SetRenderState(D3DRS_STENCILENABLE, sten);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE, scis);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, cwe);
    d->SetRenderState(D3DRS_SRGBWRITEENABLE, srgb);
    d->SetViewport(&vp);
    d->SetTextureStageState(0, D3DTSS_COLOROP, cop);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, ca1);
    d->SetTextureStageState(0, D3DTSS_COLORARG2, ca2);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, aop);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, aa1);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG2, aa2);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, smin);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, smag);
    d->SetSamplerState(0, D3DSAMP_MIPFILTER, smip);
    d->SetVertexShader(vs);
    d->SetPixelShader(ps);
    d->SetTexture(0, tex);
    if (decl) d->SetVertexDeclaration(decl);
    else d->SetFVF(fvf);
    d->SetStreamSource(0, vb, vbOff, vbStride);
    d->SetIndices(ib);
    if (vs) vs->Release();
    if (ps) ps->Release();
    if (tex) tex->Release();
    if (decl) decl->Release();
    if (vb) vb->Release();
    if (ib) ib->Release();
    g_internal = wasInternal;
}

// Where a line goes: 1 the back buffer (sw x sh); 2 split screen (player 1's game): a window over the
// whole screen (area; sw x sh its size, the line laid out for it), so one line for both halves.
static int DlgTarget(IDirect3DDevice9* d, UINT* sw, UINT* sh, RECT* area) {
    if (Ss_SubtitleArea(area)) {
        *sw = (UINT)(area->right - area->left);
        *sh = (UINT)(area->bottom - area->top);
        return 2;
    }
    return DlgBackSize(d, sw, sh) ? 1 : 0;
}

static void DlgShow(IDirect3DDevice9* d, int target, UINT sw, UINT sh, const RECT& area) {
    if (Ss_IsChild()) return;   // split screen: player 2's game shows none (player 1's: over both halves)
    if (target == 2) {
        Ss_SubtitleShow(area, g_dlgPix.empty() ? 0 : g_dlgPix.data(), g_dlgPixW, g_dlgPixH, g_dlgPixVer,
                        (int)(sh * (g_cfg.dialogPadPct / 100.0f)));
        g_dlgOverlayShown = 1;
    } else {
        DrawDialogQuad(d, sw, sh);
    }
}

static void Dialog_Draw(IDirect3DDevice9* d);
static void Dialog_OnPresent(IDirect3DDevice9* d) {
    g_dlgOverlayShown = 0;
    Dialog_Draw(d);
    if (!g_dlgOverlayShown) Ss_SubtitleHide();
}

static void Dialog_Draw(IDirect3DDevice9* d) {
    if (!d) return;
    int vid = Video_OnPresent(d);
    if (vid || VideoIsActive()) return;
    if (!g_cfg.displayDialogs) return;
    // Reset once when loading starts and once when it ends (was every loading frame).
    static int wasLoading;
    int loading = GameIsLoading();
    if (loading) {
        if (!wasLoading) OnGameLoad();
        wasLoading = 1;
        return;
    }
    if (wasLoading) {
        OnGameLoad();
        wasLoading = 0;
    }
    DrainDialogSounds();
    if (g_cfg.dialogAlpha <= 0) return;
    // The minimal HUD (MinimalHUD, or REALISTIC / I AM A SPLINTER CELL) has no in-game subtitles
    // unless AllowInGameSubtitlesOnMinimalHud (video transcripts are drawn above, either way).
    if (MhOn() && !g_cfg.dialogOnMinimalHud) return;

    DWORD now = GetTickCount();
    // The line's time on screen is taken from frame to frame while it is up, and only the time the
    // game ran counts: the time it hides at moves on by the rest. Stood still: the pause menu up
    // (GameIsPaused), or the level's time (LevelInfo.TimeSeconds) not moving (the menus' option
    // pages, a resolution change or alt-tab resetting the device, a stall: frames not drawn).
    static DWORD s_prevNow;
    static float s_prevT;
    static int   s_taken;                   // the last frame was taken (a line up then)
    // Idle fast path (most frames): nothing on screen and nothing taken.
    // g_dlgHideAt is a single aligned DWORD; a stale read only delays the line by one frame.
    if (!s_taken && (!g_dlgHideAt || now >= g_dlgHideAt)) return;
    const int paused = GameIsPaused();
    float t = 0.0f;
    const bool gameTime = LoLevelTime(LoLevelInfo(), &t) != 0;
    if (s_taken) {
        const DWORD wall = now - s_prevNow;
        DWORD frozen = 0;
        if (paused) {
            frozen = wall;
        } else if (gameTime && s_prevT >= 0.0f && t >= s_prevT) {
            const float game = (t - s_prevT) * 1000.0f;
            if (game <= 0.0f) frozen = wall;                                              // stood still
            else if ((float)wall > game + 100.0f) frozen = (DWORD)((float)wall - game);   // a stall
        }
        if (frozen) {
            EnterCriticalSection(&g_dlgLock);
            if (g_dlgHideAt) g_dlgHideAt += frozen;
            LeaveCriticalSection(&g_dlgLock);
        }
    }
    s_taken = g_dlgHideAt && now < g_dlgHideAt;
    s_prevNow = now;
    s_prevT = gameTime ? t : -1.0f;
    if (paused || !s_taken) return;

    UINT sw = 0, sh = 0;
    RECT area = {};
    const int target = DlgTarget(d, &sw, &sh, &area);
    if (!target) return;

    // Rebuild only when the picture changes: the same bark repeated by another guard, or a
    // re-shown line, keeps the texture. A video transcript may have reused the texture.
    static DWORD lastDirty;
    static wchar_t lastText[768], lastSpeaker[64];
    static int lastSpk = -1;
    static UINT lastSw, lastSh;
    wchar_t text[768], speaker[64];
    int spk = 0;
    DWORD hideAt, dirty;
    EnterCriticalSection(&g_dlgLock);
    hideAt = g_dlgHideAt;
    dirty = g_dlgDirty;
    if (!g_dlgText[0] || now >= hideAt) {
        LeaveCriticalSection(&g_dlgLock);
        return;
    }
    int needBuild = !g_dlgTex || g_dlgDev != d || g_dlgTexOwner != 1 || lastDirty != dirty ||
                    lastSw != sw || lastSh != sh;
    if (needBuild) {   // copy the strings only when the line changed, not every frame
        wcsncpy(text, g_dlgText, 767); text[767] = 0;
        wcsncpy(speaker, g_dlgSpeaker, 63); speaker[63] = 0;
        spk = g_dlgSpeakerIdx;
    }
    LeaveCriticalSection(&g_dlgLock);

    if (needBuild) {
        int same = g_dlgTex && g_dlgDev == d && g_dlgTexOwner == 1 && lastSpk == spk &&
                   lastSw == sw && lastSh == sh &&
                   !wcscmp(lastText, text) && !wcscmp(lastSpeaker, speaker);
        if (!same) {
            if (!BuildDialogBitmap(d, text, speaker, spk, sw, sh, 0)) return;
            wcscpy(lastText, text);
            wcscpy(lastSpeaker, speaker);
            lastSpk = spk;
            lastSw = sw; lastSh = sh;
        }
        lastDirty = dirty;
    }
    if (!g_dlgTex) return;
    DlgShow(d, target, sw, sh, area);
}

static void Dialog_OnRelease() { Dialog_Release(); }

// The sound hooks (AActor::PlaySound, UDareAudioSubsystem::PlaySound, Dare's leaf play and voice
// release): for the subtitles, and for split screen (split_screen.inc) also without them. Each
// site only while it still has the game's bytes.
static void Dialog_InstallAudioWatch() {
    const BYTE aplay[6] = {0x8B, 0x41, 0x7C, 0x8B, 0x50, 0x38};
    if (Check(SITE_ACTOR_PLAYSOUND, aplay, 6)) {
        g_actorPlayCont = VA(SITE_ACTOR_PLAYSOUND + 6);
        BYTE b[6] = {0xE9, 0, 0, 0, 0, 0x90};
        *(DWORD*)(b + 1) = (DWORD)(void*)ActorPlaySound_Hook - (VA(SITE_ACTOR_PLAYSOUND) + 5);
        WriteMem(VA(SITE_ACTOR_PLAYSOUND), b, 6);
    }
    // One hook on SND_fn_vPlaySnd's type-1 case sees the leaf for direct, type-3 and type-4
    // (and nested) resources; the voice-release hook drops lines whose audio never played.
    // (Also without barks: it tells whether a dialog line is within hearing.)
    const BYTE dleaf[8] = {0x8B, 0x44, 0x24, 0x10, 0x8B, 0x4C, 0x24, 0x0C};
    if (Check(SITE_DARE_PLAY_T1, dleaf, 8)) {
        g_dareLeafCont = VA(SITE_DARE_PLAY_T1 + 8);
        BYTE b[8] = {0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90};
        *(DWORD*)(b + 1) = (DWORD)(void*)DareLeaf_Hook - (VA(SITE_DARE_PLAY_T1) + 5);
        WriteMem(VA(SITE_DARE_PLAY_T1), b, 8);
        const BYTE dfree[5] = {0x8B, 0x44, 0x24, 0x04, 0x56};
        if (Check(SITE_DARE_INST_FREE, dfree, 5)) {
            g_dareFreeCont = VA(SITE_DARE_INST_FREE + 5);
            PatchRel32(SITE_DARE_INST_FREE, 0xE9, (void*)DareFree_Hook);
        }
    }
}

static bool ApplyDialogHooks() {
    if (!g_cfg.displayDialogs) return true;
    EnsureDlgLock();
    EnsureLoc();
    BuildCueMap();
    const BYTE gfn[7] = {0x56, 0x8B, 0x74, 0x24, 0x08, 0x85, 0xF6};
    if (!g_getFullName && Check(SITE_GETFULLNAME, gfn, 7))
        g_getFullName = (GetFullNameFn)VA(SITE_GETFULLNAME);
    const BYTE talkp[5] = {0x83, 0xEC, 0x20, 0x53, 0x56};
    const BYTE nv[5] = {0x8B, 0x44, 0x24, 0x04, 0x56};
    if (Check(SITE_EPATTERN_TALK, talkp, 5)) {
        g_talkCont = VA(SITE_EPATTERN_TALK + 5);
        o_Talk = (NativeFn)Talk_Trampoline;
        PatchRel32(SITE_EPATTERN_TALK, 0xE9, (void*)H_Talk);
    }
    NativeFn* gn = (NativeFn*)VA(SITE_GNATIVES);
    if (gn && gn[0x20]) {
        o_ObjectConst = gn[0x20];
        NativeFn hook = H_ObjectConst;
        WriteMem((DWORD)&gn[0x20], &hook, 4);
    }
    if (Check(SITE_EPATTERN_SPEECH, talkp, 5)) {
        g_speechCont = VA(SITE_EPATTERN_SPEECH + 5);
        o_Speech = (NativeFn)Speech_Trampoline;
        PatchRel32(SITE_EPATTERN_SPEECH, 0xE9, (void*)H_Speech);
    }
    const BYTE splay[6] = {0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x7C};
    if (Check(SITE_SPEECH_PLAY, splay, 6)) {
        g_speechPlayCont = VA(SITE_SPEECH_PLAY + 6);
        o_SpeechPlay = (NativeFn)SpeechPlay_Trampoline;
        BYTE b[6] = {0xE9, 0, 0, 0, 0, 0x90};
        *(DWORD*)(b + 1) = (DWORD)(void*)H_SpeechPlay - (VA(SITE_SPEECH_PLAY) + 5);
        WriteMem(VA(SITE_SPEECH_PLAY), b, 6);
    }
    Dialog_InstallAudioWatch();
    if (Check(SITE_NOTIFY_CONV, nv, 5)) {
        g_notifyCont = VA(SITE_NOTIFY_CONV + 5);
        o_NotifyConv = (NativeFn)NotifyConv_Trampoline;
        PatchRel32(SITE_NOTIFY_CONV, 0xE9, (void*)H_NotifyConv);
    }
    const BYTE locp[6] = {0x81, 0xEC, 0x04, 0x02, 0x00, 0x00};
    if (Check(SITE_LOCALIZE, locp, 6)) {
        g_localizeCont = VA(SITE_LOCALIZE + 6);
        o_Localize = Localize_Trampoline;
        BYTE b[6] = {0xE9, 0, 0, 0, 0, 0x90};
        *(DWORD*)(b + 1) = (DWORD)(void*)H_Localize - (VA(SITE_LOCALIZE) + 5);
        WriteMem(VA(SITE_LOCALIZE), b, 6);
    }
    const BYTE mtick[6] = {0x83, 0xEC, 0x0C, 0x53, 0x55, 0x56};
    if (Check(SITE_MAGMA_TICK, mtick, 6)) {
        g_magmaTickCont = VA(SITE_MAGMA_TICK + 6);
        BYTE b[6] = {0xE9, 0, 0, 0, 0, 0x90};
        *(DWORD*)(b + 1) = (DWORD)(void*)MagmaTick_Hook - (VA(SITE_MAGMA_TICK) + 5);
        WriteMem(VA(SITE_MAGMA_TICK), b, 6);
    }
    const BYTE lui[6] = {0x8A, 0x44, 0x24, 0x04, 0x84, 0xC0};
    if (Check(SITE_LOADING_UI, lui, 6)) {
        g_loadingUiCont = VA(SITE_LOADING_UI + 6);
        BYTE b[6] = {0xE9, 0, 0, 0, 0, 0x90};
        *(DWORD*)(b + 1) = (DWORD)(void*)LoadingUi_Hook - (VA(SITE_LOADING_UI) + 5);
        WriteMem(VA(SITE_LOADING_UI), b, 6);
    }
    const BYTE ldone[5] = {0x53, 0x8A, 0x5C, 0x24, 0x08};
    if (Check(SITE_LOADING_DONE, ldone, 5)) {
        g_loadingDoneCont = VA(SITE_LOADING_DONE + 5);
        PatchRel32(SITE_LOADING_DONE, 0xE9, (void*)LoadingDone_Hook);
    }
    return true;
}
