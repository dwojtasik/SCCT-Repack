// ------------------------------------------------------------------------------------------------
// settings_page.inc - the REMASTERED tab of the settings menu (with Enhanced SCCT installed).
//
// The menu: Enhanced SCCT loads options_PC.mgm (Magma's XML menu source) from its Data folder in
// place of the game's options_PC.mgb. When the game opens that file (CreateFile, lang_fallback.inc
// RsMenuRedirect*), it gets a copy with the second tab row and P_RemasteredSettings
// (settings_menu.h), written once per run to %TEMP%\SCCT-Remaster\options_PC.mgm.
//
// The page: as Enhanced SCCT's own page (its EnhancedSettings), a settings handler of the game's
// (the base class of the stock pages, 0x10B64560) with our slots: Bind finds our page; OnEvent
// takes the clicks on our rows (checkboxes, sliders, dropdown buttons and lists); Refresh / Apply /
// Defaults show, save and reset them. The options controller walks its stock handlers only: its
// load, unload, refresh, save and "anything modified" calls are wrapped at their call sites (Enhanced
// SCCT's hooks on the functions themselves stay in place) so our handler goes with them. SAVE writes
// Remaster.ini and applies every changed row at once.
// ------------------------------------------------------------------------------------------------
#include "settings_menu.h"
#include <map>

static const DWORD RS_FUNC_LOAD_OPTIONS   = 0x10B65F80;   // options controller: thiscall bool load
static const DWORD RS_SITE_LOAD_OPTIONS[2]   = {0x10B25523, 0x10B26EDD};
static const DWORD RS_FUNC_UNLOAD_OPTIONS = 0x10B65FF0;   // thiscall bool unload
static const DWORD RS_SITE_UNLOAD_OPTIONS[2] = {0x10B21D7C, 0x10B270C0};
static const DWORD RS_FUNC_REFRESH_ALL    = 0x10B66170;   // thiscall: every handler's Refresh
static const DWORD RS_SITE_REFRESH_ALL[2]    = {0x10B21842, 0x10B26BC2};
static const DWORD RS_FUNC_SAVE_ALL       = 0x10B661D0;   // thiscall: every modified handler's Apply
static const DWORD RS_SITE_SAVE_ALL[2]       = {0x10B21869, 0x10B26BE9};
static const DWORD RS_FUNC_ANY_MODIFIED   = 0x10B662D0;   // thiscall bool (tail jumps to it)
static const DWORD RS_SITE_ANY_MODIFIED[2]   = {0x10B21886, 0x10B26C16};
static const DWORD RS_FUNC_SETTINGS_CTOR  = 0x10B64560;   // thiscall(menus): settings handler base
static const DWORD RS_FUNC_PURECALL       = 0x10F30CCE;
static const DWORD RS_FUNC_FIND_AREA      = 0x10D21780;   // package: thiscall(id) -> page
static const DWORD RS_FUNC_FIND_CHILD     = 0x10D30670;   // page: thiscall(id) -> child
static const DWORD RS_FUNC_SET_TEXT       = 0x10AD8C90;   // text element: thiscall(wchar*)
static const DWORD RS_FUNC_SET_LABEL      = 0x10AD8CC0;   // button element: thiscall(wchar*)
static const DWORD RS_FUNC_LOCALIZE       = 0x10CCC4B0;   // cdecl(section, key, package, lang, 0, optional)
static const DWORD RS_FUNC_SET_FOCUS      = 0x10D31350;   // page: thiscall(child)
static const DWORD RS_FUNC_LIST_SELECT    = 0x10D2A830;   // list element: thiscall(index, 0, 0)
static const DWORD RS_FUNC_LIST_ADD       = 0x10D2FC80;   // list element: thiscall(wchar*, 0)
static const DWORD RS_FUNC_LIST_LAYOUT    = 0x10D298A0;   // list element: thiscall (its rows set out again)
static const DWORD RS_FUNC_WSTR_ASSIGN    = 0x10AD8220;   // std::wstring: thiscall(wchar*, length)
static const DWORD RS_FUNC_SLIDER_SET     = 0x10D5F720;   // slider element: thiscall(int)
static const DWORD RS_GMALLOC             = 0x111C88A0;   // FMalloc**
static const DWORD RS_FUNC_TOP_PAGE       = 0x10D23AA0;   // menus' input context: thiscall(withFocus) -> page on top
static const DWORD RS_SITE_DRAW_ELEMENT   = 0x10D30856;   // a container's draw loop: call DrawElement
static const DWORD RS_FUNC_DRAW_ELEMENT   = 0x10D36CD0;
static const DWORD RS_SITE_KEY_CONVERT    = 0x10A0EA22;   // menus' key press: call ConvertKey
static const DWORD RS_FUNC_KEY_CONVERT    = 0x10A0E5E0;
static const int   RS_IK_WHEEL_UP = 0xEC, RS_IK_WHEEL_DOWN = 0xED;
static const DWORD RS_GENGINE             = 0x11232828;   // UGameEngine*
static const DWORD RS_FUNC_MENUS_AUDIO    = 0x10AD4200;   // menus: thiscall -> the audio subsystem
static const DWORD RS_FUNC_ORIGINAL_VOICES = 0x10D0FA00;  // audio: thiscall(original, 0), its vtable +1A0h
static const int   RS_AUDIO_ORIGINAL      = 0x1A8;        // audio: the original voices in use

// settings handler (0x80 bytes)
static const int RS_H_MENUS = 0x14, RS_H_PACKAGE = 0x34, RS_H_PAGE = 0x38, RS_H_INIT = 0x3C, RS_H_MODIFIED = 0x40;
static const int RS_SLOTS = 24, RS_SLOT_ONEVENT = 3, RS_SLOT_INITIALISE = 13, RS_SLOT_UNINITIALISE = 14,
                 RS_SLOT_BIND = 17, RS_SLOT_LOCALIZE = 18, RS_SLOT_APPLY = 20, RS_SLOT_REFRESH = 21,
                 RS_SLOT_DEFAULTS = 22;
// options controller: +0 menus (vtable +34h: GetPackage(name)), +18h loaded
// menus: +14h the event was handled; event: +4 the element's id
// page child: +8 element, +18h bit 0 shown, +50h checkbox checked (vtable slot 7: set it)
// slider element: +8Ch value; list element: +6Ch / +70h items (3Ch each), +A8h selected (short), +B6h
static const int RS_C_ELEMENT = 0x08, RS_C_FLAGS = 0x18, RS_C_CHECKED = 0x50, RS_C_SETCHECKED = 7;
static const int RS_SLIDER_VALUE = 0x8C, RS_LIST_BEGIN = 0x6C, RS_LIST_END = 0x70, RS_LIST_ITEM = 0x3C,
                 RS_LIST_SELECTED = 0xA8, RS_LIST_B6 = 0xB6;

typedef bool (__attribute__((thiscall)) *RsCtrlFn)(void*);
typedef void (__attribute__((thiscall)) *RsCtrlVoidFn)(void*);
typedef void* (__attribute__((thiscall)) *RsCtorFn)(void*, void*);
typedef bool (__attribute__((thiscall)) *RsInitFn)(void*, void*);
typedef bool (__attribute__((thiscall)) *RsEventFn)(void*, void*);
typedef void* (__attribute__((thiscall)) *RsGetPackageFn)(void*, const char*);
typedef void* (__attribute__((thiscall)) *RsFindFn)(void*, DWORD);
typedef void (__attribute__((thiscall)) *RsTextFn)(void*, const wchar_t*);
typedef void (__attribute__((thiscall)) *RsSetCheckedFn)(void*, bool);
typedef void (__attribute__((thiscall)) *RsFocusFn)(void*, void*);
typedef bool (__attribute__((thiscall)) *RsListSelectFn)(void*, int, int, int);
typedef void (__attribute__((thiscall)) *RsListAddFn)(void*, const wchar_t*, int);
typedef void (__attribute__((thiscall)) *RsSliderSetFn)(void*, int);
typedef void* (__attribute__((thiscall)) *RsMallocFn)(void*, DWORD, const wchar_t*);
typedef const wchar_t* (__cdecl *RsLocalizeFn)(const wchar_t*, const wchar_t*, const wchar_t*, const wchar_t*, int, int);

static void RsDofRecheck();
static void ResetTextLanguage();        // lang_fallback.inc
static void ApplyLocFontsLive();        // fonts.inc
static void UiReloadLanguage(void* menus, const char* oldLang);   // ui_reload.inc
static void LoadedAudioLanguage(char* out, int n);
static void RsSetFishEye(int off);

// ---------------------------------------------------------------------------- the menu file
static int  g_rsReady;                    // the page's hooks are in (ApplySettingsPage)
static char g_rsMenuPath[MAX_PATH];   // the generated options_PC.mgm ("": not made, "-": could not be)
static wchar_t g_rsMenuPathW[MAX_PATH];

static bool RsMakeMenu() {
    if (g_rsMenuPath[0]) return g_rsMenuPath[0] != '-';
    strcpy(g_rsMenuPath, "-");
    if (!g_rsReady) return false;                // (no handler for the page)
    char src[MAX_PATH];
    ExeDir(src, MAX_PATH);
    strncat(src, "Enhanced\\Data\\Magma\\DataPC\\options_PC.mgm", MAX_PATH - strlen(src) - 1);
    FILE* f = fopen(src, "rb");
    if (!f) { RLog("settings page: %s not found, no REMASTERED tab", src); return false; }
    std::string in;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) in.append(buf, n);
    fclose(f);
    std::string out, why;
    if (!RsBuildOptionsMenu(in, out, why)) {
        RLog("settings page: Enhanced SCCT's options menu not as expected (%s), no REMASTERED tab", why.c_str());
        return false;
    }
    char dir[MAX_PATH];
    const DWORD tn = GetTempPathA(MAX_PATH, dir);
    if (!tn || tn > MAX_PATH - 40) return false;
    strcat(dir, "SCCT-Remaster");
    CreateDirectoryA(dir, 0);
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\options_PC.mgm", dir);
    f = fopen(path, "wb");
    if (!f || fwrite(out.data(), 1, out.size(), f) != out.size()) {
        if (f) fclose(f);
        RLog("settings page: %s not written, no REMASTERED tab", path);
        return false;
    }
    fclose(f);
    strcpy(g_rsMenuPath, path);
    MultiByteToWideChar(CP_ACP, 0, path, -1, g_rsMenuPathW, MAX_PATH);
    RLog("settings page: options menu with the REMASTERED tab (%s)", why.c_str());
    return true;
}

static bool RsIsMenuFile(const char* p) {
    const size_t n = p ? strlen(p) : 0;
    static const char tail[] = "magma\\datapc\\options_pc.mgm";
    return n >= sizeof tail - 1 && !_stricmp(p + n - (sizeof tail - 1), tail);
}

// lang_fallback.inc H_CreateFileA / W: Enhanced SCCT's options menu opened -> ours.
static const char* RsMenuRedirectA(const char* name) {
    if (!RsIsMenuFile(name) || !RsMakeMenu()) return 0;
    static int s_logged;
    if (!s_logged++) RLog("settings page: options menu opened from %s", name);
    return g_rsMenuPath;
}

static const wchar_t* RsMenuRedirectW(const wchar_t* name) {
    if (!name) return 0;
    char a[MAX_PATH];
    if (!WideCharToMultiByte(CP_ACP, 0, name, -1, a, MAX_PATH, 0, 0)) return 0;
    return RsMenuRedirectA(a) ? g_rsMenuPathW : 0;
}

// ---------------------------------------------------------------------------- settings
enum {   // RS_ROWS' order (settings_menu.h)
    RS_TEXT_LANG, RS_AUDIO_LANG, RS_DIALOGS, RS_DIALOG_FONT, RS_VIDEO_DIALOGS, RS_VIDEO_FONT, RS_HIDE_SPEAKER,
    RS_PYRAMID, RS_FOV, RS_DOF_STRENGTH, RS_DOF_FP, RS_DOF_AIM, RS_DOF_CAM, RS_SHOULDER, RS_FISHEYE, RS_CARGO
};
static const char* const RS_LANG_CODES[12] = {"", "int", "fra", "deu", "esp", "ita", "pol", "rus", "cze", "hun", "prt", "svk"};
// Each language by its own name in plain letters (the menu font holds one language's letters).
static const wchar_t* const RS_LANG_PLAIN[12] = {L"", L"ENGLISH", L"FRANCAIS", L"DEUTSCH", L"ESPANOL", L"ITALIANO",
    L"POLSKI", L"RUSSKIJ", L"CESTINA", L"MAGYAR", L"PORTUGUES", L"SLOVENCINA"};
static const int RS_PYRAMID_SIZES[5] = {256, 512, 1024, 2048, 4096};
static const int RS_FONT_MIN = 16;   // font size sliders: RS_FONT_MIN + 0..80

static int RsLangIndex(const char* code) {
    for (int i = 1; i < 12; i++)
        if (!_stricmp(code, RS_LANG_CODES[i])) return i;
    return 0;
}

static int RsItemCount(int row) {
    return row == RS_PYRAMID ? 5 : (row == RS_TEXT_LANG || row == RS_AUDIO_LANG) ? 12 : 0;
}

// The value in effect, as the row shows it (list index, 0 / 1, slider position).
static int RsCurrent(int row) {
    switch (row) {
        case RS_TEXT_LANG:     return RsLangIndex(g_cfg.textLangOverride);
        case RS_AUDIO_LANG:    return RsLangIndex(g_cfg.audioLangOverride);
        case RS_PYRAMID: {                          // (Enhanced SCCT's glow in use: 256 in g_cfg; the INI's value)
            const int size = GetPrivateProfileIntA("Pyramid", "Size", 512, g_iniPath);
            for (int i = 0; i < 5; i++)
                if (size == RS_PYRAMID_SIZES[i]) return i;
            return 1;
        }
        case RS_DIALOGS:       return g_cfg.displayDialogs ? 1 : 0;
        case RS_VIDEO_DIALOGS: return g_cfg.dialogShowVideos ? 1 : 0;
        case RS_HIDE_SPEAKER:  return g_cfg.hideSpeakerName ? 1 : 0;
        case RS_SHOULDER:      return g_cfg.reactiveShoulderLight ? 1 : 0;
        case RS_DIALOG_FONT:   return ClampI(g_cfg.dialogFontSize - RS_FONT_MIN, 0, 80);
        case RS_VIDEO_FONT:    return ClampI(g_cfg.dialogVideoFontSize - RS_FONT_MIN, 0, 80);
        case RS_FOV:           return ClampI(g_cfg.fieldOfView, 70, 120);
        case RS_DOF_STRENGTH:  return ClampI((int)(g_cfg.aimingDofStrength * 10.0f + 0.5f), 1, 40);
        case RS_DOF_FP:        return g_cfg.dofFirstPerson ? 1 : 0;
        case RS_DOF_AIM:       return g_cfg.aimingDof ? 1 : 0;
        case RS_DOF_CAM:       return g_cfg.dofCameras ? 1 : 0;
        case RS_CARGO:         return g_cfg.disableCargoSway ? 1 : 0;
        case RS_FISHEYE:       return g_cfg.disableFishEye ? 1 : 0;
    }
    return 0;
}

// Defaults: Remaster.ini's (remaster_patch.py).
static int RsDefault(int row) {
    switch (row) {
        case RS_TEXT_LANG: case RS_AUDIO_LANG: return 0;
        case RS_PYRAMID:      return 1;
        case RS_DIALOGS: case RS_VIDEO_DIALOGS: case RS_SHOULDER: return 1;
        case RS_HIDE_SPEAKER: return 0;
        case RS_DIALOG_FONT: case RS_VIDEO_FONT: return 38 - RS_FONT_MIN;
        case RS_FOV:          return 91;
        case RS_DOF_STRENGTH: return 10;
        case RS_DOF_FP: case RS_DOF_AIM: case RS_DOF_CAM: return 1;
        case RS_CARGO: case RS_FISHEYE: return 0;
    }
    return 0;
}

static void RsWriteInt(const char* sec, const char* key, int v) {
    char b[16];
    snprintf(b, sizeof b, "%d", v);
    WritePrivateProfileStringA(sec, key, b, g_iniPath);
}

// The audio language: the bank loaded again, as the Sounds page's USE ORIGINAL VOICES does
// (DARE's SetCurrentLanguage takes the language from lang_fallback.inc's FilterLang).
static BYTE* g_rsApplyH;   // the handler saving (its menus)

static void RsReloadAudio() {
    BYTE* menus = g_rsApplyH ? *(BYTE**)(g_rsApplyH + RS_H_MENUS) : 0;
    typedef BYTE* (__attribute__((thiscall)) *AudioFn)(void*);
    BYTE* audio = menus ? ((AudioFn)VA(RS_FUNC_MENUS_AUDIO))(menus) : 0;
    if (!audio || (*(DWORD**)audio)[0x1A0 / 4] != VA(RS_FUNC_ORIGINAL_VOICES)) {
        RLog("settings page: no audio subsystem to load the voices again, on the next start");
        return;
    }
    typedef void (__attribute__((thiscall)) *OriginalFn)(void*, int, int);
    const int original = *(int*)(audio + RS_AUDIO_ORIGINAL);
    *(int*)(audio + RS_AUDIO_ORIGINAL) = !original;          // (it loads only on a change)
    ((OriginalFn)VA(RS_FUNC_ORIGINAL_VOICES))(audio, original, 0);
    char lang[16];
    LoadedAudioLanguage(lang, sizeof lang);
    RLog("settings page: voices loaded again (%s)", lang);
}

// The text language: what is read from now on follows it (Localize, fonts, subtitles), and the
// menus already set up take it at once (ui_reload.inc).
static void RsTextLanguageLive() {
    char was[16];
    EffectiveTextLanguage(was, sizeof was);
    ResetTextLanguage();
    g_locInited = 0;                                          // (dialog.inc: its lines read again)
    DialogRelocalize();                                       // the subtitle on screen in it
    StRelabelRow();                                           // the OPSAT STATISTICS row
    ApplyLocFontsLive();
    char lang[16];
    EffectiveTextLanguage(lang, sizeof lang);
    RLog("settings page: text language %s", lang);
    UiReloadLanguage(g_rsApplyH ? *(BYTE**)(g_rsApplyH + RS_H_MENUS) : 0, was);   // the menus' fonts and texts
}

// The glow pyramid: its sites at the new size, then the device set up again at the same mode
// (as a resolution change), which makes the glow targets anew.
static void RsPyramidLive(int size) {
    if (!g_pyrReady) { RLog("settings page: glow pyramid not ours, size on the next start"); return; }
    g_cfg.pyramidSize = size;
    ApplyPyramidSize(size);
    ApplyThermalSumHook();
    BYTE* engine = *(BYTE**)VA(RS_GENGINE);
    BYTE* client = engine ? *(BYTE**)(engine + 0x44) : 0;
    BYTE** vps = client ? *(BYTE***)(client + 0x2C) : 0;
    BYTE* vp = vps && *(int*)(client + 0x30) > 0 ? vps[0] : 0;
    BYTE* rd = vp ? *(BYTE**)(vp + 0x60) : 0;
    if (!rd) { RLog("settings page: no render device, glow pyramid size on the next start"); return; }
    const int x = *(int*)(vp + 0x8C), y = *(int*)(vp + 0x90), full = vp[0x204] & 1;
    typedef int (__attribute__((thiscall)) *SetResFn)(void*, void*, int, int, int, int);
    const int ok = ((SetResFn)(*(DWORD**)rd)[0x68 / 4])(rd, vp, x, y, full, 0);
    RLog("settings page: glow pyramid %d, device set up again at %dx%d %s%s", size, x, y,
         full ? "fullscreen" : "windowed", ok ? "" : " - FAILED");
}

// A changed row put in effect and written to Remaster.ini.
static void RsApplyRow(int row, int v) {
    switch (row) {
        case RS_TEXT_LANG:
            snprintf(g_cfg.textLangOverride, sizeof g_cfg.textLangOverride, "%s", RS_LANG_CODES[v]);
            WritePrivateProfileStringA("Localization", "OverrideTextLanguage", RS_LANG_CODES[v], g_iniPath);
            RsTextLanguageLive();
            break;
        case RS_AUDIO_LANG:
            snprintf(g_cfg.audioLangOverride, sizeof g_cfg.audioLangOverride, "%s", RS_LANG_CODES[v]);
            WritePrivateProfileStringA("Localization", "OverrideAudioLanguage", RS_LANG_CODES[v], g_iniPath);
            RsReloadAudio();
            break;
        case RS_PYRAMID:
            RsWriteInt("Pyramid", "Size", RS_PYRAMID_SIZES[v]);
            RsPyramidLive(RS_PYRAMID_SIZES[v]);
            break;
        case RS_DIALOGS:
            g_cfg.displayDialogs = v;
            RsWriteInt("Localization", "DisplayDialogs", v);
            break;
        case RS_VIDEO_DIALOGS:
            g_cfg.dialogShowVideos = v;
            RsWriteInt("Localization", "DialogShowVideos", v);
            break;
        case RS_HIDE_SPEAKER:
            g_cfg.hideSpeakerName = v;
            RsWriteInt("Localization", "HideSpeakerName", v);
            Dialog_Release();                        // (the line on screen drawn again)
            break;
        case RS_SHOULDER:
            g_cfg.reactiveShoulderLight = v;
            RsWriteInt("Gameplay", "EnableReactiveShoulderLight", v);
            if (v) { ApplyShoulderLightHooks(); ApplyGameExecHook(); }
            else Shoulder_Off();
            break;
        case RS_DIALOG_FONT:
            g_cfg.dialogFontSize = RS_FONT_MIN + v;
            RsWriteInt("Localization", "DialogFontSize", g_cfg.dialogFontSize);
            Dialog_Release();
            break;
        case RS_VIDEO_FONT:
            g_cfg.dialogVideoFontSize = RS_FONT_MIN + v;
            RsWriteInt("Localization", "DialogVideoFontSize", g_cfg.dialogVideoFontSize);
            Dialog_Release();
            break;
        case RS_FOV:                                 // (gameplay.inc Fov_Scale: from the next drawn frame)
            g_cfg.fieldOfView = v;
            RsWriteInt("Camera", "FieldOfView", v);
            break;
        case RS_DOF_STRENGTH: {
            g_cfg.aimingDofStrength = v / 10.0f;
            char b[16];
            snprintf(b, sizeof b, "%.1f", g_cfg.aimingDofStrength);
            WritePrivateProfileStringA("Effects", "DepthOfFieldStrength", b, g_iniPath);
            RsDofRecheck();
            break;
        }
        case RS_DOF_FP:
            g_cfg.dofFirstPerson = v;
            RsWriteInt("Effects", "ApplyDoFToFirstPersonMode", v);
            RsDofRecheck();
            break;
        case RS_DOF_AIM:
            g_cfg.aimingDof = v;
            RsWriteInt("Effects", "ApplyDoFToAiming", v);
            RsDofRecheck();
            break;
        case RS_DOF_CAM:
            g_cfg.dofCameras = v;
            RsWriteInt("Effects", "ApplyDoFToCameras", v);
            RsDofRecheck();
            break;
        case RS_CARGO:
            g_cfg.disableCargoSway = v;
            RsWriteInt("Camera", "DisableCargoShipSway", v);
            if (!v) RestoreCameraRocking();
            break;
        case RS_FISHEYE:
            RsWriteInt("Camera", "DisableFishEyeVision", v);
            RsSetFishEye(v);
            break;
    }
}

// Depth of field on or off as the rows now say; its hooks put in the first time it is on.
static void RsDofRecheck() {
    g_cfg.dofOn = (g_cfg.aimingDof || g_cfg.dofCameras || g_cfg.dofFirstPerson) && g_cfg.aimingDofStrength > 0.0f;
    if (g_cfg.dofOn) ApplyDofHooks();
}

// The goggles' warp: dof.inc's hook at the warp's draw (when in) decides by its fishOff; else the
// site is gameplay.inc's plain blit or the game's own.
static void RsSetFishEye(int off) {
    g_cfg.disableFishEye = off;
    const BYTE jmp[1] = {0xE9};
    if (Check(SITE_FISHEYE_DIP, jmp, 1) && Rel32Target(SITE_FISHEYE_DIP) == (DWORD)DofWarpDip_Hook) {
        g_dof.fishOff = off;
        return;
    }
    if (off) ApplyFishEyeDisable();
    else RestoreFishEye();
}

// ---------------------------------------------------------------------------- page labels
// English (RS_ROWS).
// Text in the menu font: Remastered.<lang>'s <key>, else the English one; in the font's cells.
static void RsMenuText(const char* key, const char* english, wchar_t* out, int n) {
    const wchar_t* t = LoKeyText(key);
    if (t) _snwprintf(out, n, L"%ls", t);
    else MultiByteToWideChar(CP_UTF8, 0, english, -1, out, n);
    out[n - 1] = 0;
    CharUpperBuffW(out, (DWORD)wcslen(out));
    LoToMagmaCells(out, n);
}

static const wchar_t* RsLabel(int row) {
    static wchar_t label[RS_ROW_N][64];
    RsMenuText(RS_ROWS[row].key + 2, RS_ROWS[row].label, label[row], 64);
    return label[row];
}

static void RsLangName(int i, wchar_t* out, int n) {
    if (!i) { RsMenuText("Default", "DEFAULT", out, n); return; }
    _snwprintf(out, n, L"%ls", RS_LANG_PLAIN[i]);
    out[n - 1] = 0;
}

// ---------------------------------------------------------------------------- the handler
struct RsHandler { void* menus; BYTE* obj; };
static std::map<void*, RsHandler> g_rsHandlers;   // per options controller
static DWORD g_rsVtbl[RS_SLOTS];
static DWORD g_rsBase[RS_SLOTS];
static int   g_rsPending[RS_ROW_N];
static DWORD g_rsCatchAll;

template <class T> static T& RsField(void* o, int off) { return *(T*)((BYTE*)o + off); }

static BYTE* RsChild(BYTE* h, const std::string& name) {
    void* page = RsField<void*>(h, RS_H_PAGE);
    return page ? (BYTE*)((RsFindFn)VA(RS_FUNC_FIND_CHILD))(page, MgCrc(name.c_str())) : 0;
}

static BYTE* RsElement(BYTE* child) { return child ? RsField<BYTE*>(child, RS_C_ELEMENT) : 0; }

static bool RsShown(BYTE* child) { return child && (child[RS_C_FLAGS] & 1); }

static void RsShow(BYTE* child, bool on) {
    if (child) child[RS_C_FLAGS] = (BYTE)((child[RS_C_FLAGS] & ~1) | (on ? 1 : 0));
}

static void RsText(BYTE* child, const wchar_t* t) {
    if (BYTE* e = RsElement(child)) ((RsTextFn)VA(RS_FUNC_SET_TEXT))(e, t);
}

static const wchar_t* RsGameText(const wchar_t* key) {
    const wchar_t* t = ((RsLocalizeFn)VA(RS_FUNC_LOCALIZE))(L"MenuSettings", key, L"Localization\\PreGame_PC", 0, 0, 1);
    return t ? t : key;
}

// A checkbox's value: Remastered.<lang>'s On / Off where the game's own is too long for the row
// (no English fallback: the game's then).
static const wchar_t* RsOnOff(bool on) {
    static wchar_t t[2][32];
    char lang[8] = {};
    EffectiveTextLanguage(lang, sizeof lang);
    char key[16];
    snprintf(key, sizeof key, "%s.%s", on ? "On" : "Off", lang);
    for (int i = 0; i < g_loKeyN; i++)
        if (!_stricmp(g_loKeys[i].key, key)) {
            _snwprintf(t[on], 31, L"%ls", g_loKeys[i].text);
            t[on][31] = 0;
            CharUpperBuffW(t[on], (DWORD)wcslen(t[on]));
            LoToMagmaCells(t[on], 32);
            return t[on];
        }
    return RsGameText(on ? L"ON" : L"OFF");
}

static void RsItemText(int row, int i, wchar_t* out, int n) {
    if (row == RS_PYRAMID) { _snwprintf(out, n, L"%d", RS_PYRAMID_SIZES[i]); out[n - 1] = 0; return; }
    RsLangName(i, out, n);
}

static void RsSliderText(int row, int v, wchar_t* out, int n) {
    if (row == RS_DOF_STRENGTH) _snwprintf(out, n, L"%d.%d", v / 10, v % 10);
    else if (row == RS_FOV) _snwprintf(out, n, L"%d", v);
    else _snwprintf(out, n, L"%d", RS_FONT_MIN + v);
    out[n - 1] = 0;
}

// The row as g_rsPending says.
static void RsShowRow(BYTE* h, int row) {
    const RsRowDef& r = RS_ROWS[row];
    const int v = g_rsPending[row];
    if (r.kind == RS_CHECK) {
        if (BYTE* c = RsChild(h, RsName("B_", r.key)))
            if ((c[RS_C_CHECKED] != 0) != (v != 0)) ((RsSetCheckedFn)(*(DWORD**)c)[RS_C_SETCHECKED])(c, v != 0);
        RsText(RsChild(h, RsName("L_", r.key, "Value")), RsOnOff(v != 0));
        return;
    }
    if (r.kind == RS_SLIDER) {
        if (BYTE* e = RsElement(RsChild(h, RsName("S_", r.key)))) ((RsSliderSetFn)VA(RS_FUNC_SLIDER_SET))(e, v);
        wchar_t t[16];
        RsSliderText(row, v, t, 16);
        RsText(RsChild(h, RsName("L_", r.key, "Value")), t);
        return;
    }
    wchar_t t[64];
    RsItemText(row, v, t, 64);
    if (BYTE* b = RsElement(RsChild(h, RsName("B_", r.key)))) ((RsTextFn)VA(RS_FUNC_SET_LABEL))(b, t);
    if (BYTE* l = RsElement(RsChild(h, RsName("Lst_", r.key)))) ((RsListSelectFn)VA(RS_FUNC_LIST_SELECT))(l, v, 0, 0);
}

static void RsShowAll(BYTE* h) {
    for (int i = 0; i < RS_ROW_N; i++) RsShowRow(h, i);
}

static bool RsPendingDiffers() {
    for (int i = 0; i < RS_ROW_N; i++)
        if (g_rsPending[i] != RsCurrent(i)) return true;
    return false;
}

static void RsCloseLists(BYTE* h) {
    for (const RsRowDef& r : RS_ROWS)
        if (r.kind == RS_LIST) {
            RsShow(RsChild(h, RsName("Lst_", r.key)), false);
            RsShow(RsChild(h, RsName("Slider_", r.key)), false);
        }
    RsShow(RsChild(h, "B_EmptyCatchAllButton"), false);
}

static void RsHandled(BYTE* h, bool handled) {
    if (BYTE* m = RsField<BYTE*>(h, RS_H_MENUS)) m[0x14] = handled ? 1 : 0;
}

static void RsFocus(BYTE* h, BYTE* child) {
    if (child) ((RsFocusFn)VA(RS_FUNC_SET_FOCUS))(RsField<void*>(h, RS_H_PAGE), child);
}

// ---------------------------------------------------------------------------- scrolling
// The rows stand in one column taller than the view (settings_menu.h). Scrolling moves each row
// element's current frame (the element's type object +4: frame; +8: int16 x, y or left, right,
// top, bottom) by the rows above the first one shown, and hides the rows not wholly in the view.
// An element sets its current frame from its keyframes as it is drawn, before its type draws it;
// so the frame is moved in the type's draw (vtable slot 2, wrapped for the types of our rows),
// where it stays until the next draw (what the mouse is tested against). Each element's frame
// is checked against the layout the first time: not as expected, the page stays unscrolled.
struct RsScrollEl {
    BYTE* child; BYTE* type; int row; bool rect, popup, checked; short v[4], wrote; char name[32];
};
static RsScrollEl g_rsEls[RS_ROW_N * 4];
static int   g_rsElN;
static BYTE* g_rsScrollH;                  // our handler, while its page is bound
static BYTE* g_rsScrollPage;
static int   g_rsFirst;                    // the first row shown
static int   g_rsScrollOk;                 // 1: scrolls; 0: a frame was not as expected
static BYTE* g_rsLastFocus;
static DWORD g_rsScrollId;                 // S_RsScroll
struct RsDrawSlot { DWORD* vtbl; DWORD orig; };
static RsDrawSlot g_rsDraws[8];            // the row types' draws, wrapped
static int g_rsDrawN;

static const int RS_PAGE_FOCUS = 0x24;     // page: the child with the focus
static const int RS_TYPE_FRAME = 0x04, RS_FRAME_PLACE = 0x08, RS_TYPE_DRAW = 2;

static short* RsPlace(BYTE* type) {
    if (!type || IsBadReadPtr(type, 8)) return 0;
    BYTE* frame = RsField<BYTE*>(type, RS_TYPE_FRAME);
    if (!frame || IsBadWritePtr(frame + RS_FRAME_PLACE, 8)) return 0;
    return (short*)(frame + RS_FRAME_PLACE);
}

static int RsScrollOffset() { return RsRowTop(g_rsFirst) - RsRowTop(0); }

static bool RsRowInView(int row) {
    const int top = RsRowTop(row) - RsScrollOffset();
    return top >= RS_VIEW_TOP && top + RsRowHeight(row) <= RS_VIEW_BOTTOM + 1;
}

// A row element's type draws it: its frame moved first.
static void RsBeforeTypeDraw(BYTE* type) {
    for (int i = 0; i < g_rsElN; i++) {
        RsScrollEl& x = g_rsEls[i];
        if (x.type != type) continue;
        short* p = RsPlace(type);
        if (!p) return;
        const int at = x.rect ? 2 : 1;
        if (!x.checked) {                                   // as the keyframes have it, or as we left it
            if (p[0] != x.v[0] || (p[at] != x.v[1] && (x.wrote < 0 || p[at] != x.v[1] - x.wrote))) {
                if (g_rsScrollOk)
                    RLog("settings page: %s frame %d %d %d %d, expected %d %d: the page does not scroll", x.name,
                         p[0], p[1], p[2], p[3], x.v[0], x.v[1]);
                g_rsScrollOk = 0;
                g_rsFirst = 0;
                return;
            }
            x.checked = true;
        }
        const short off = (short)RsScrollOffset();
        if (x.rect) { p[2] = x.v[1] - off; p[3] = x.v[3] - off; }
        else p[1] = x.v[1] - off;
        x.wrote = off;
        return;
    }
}

static void __fastcall RsTypeDraw(BYTE* type, void*) {
    if (g_rsElN) RsBeforeTypeDraw(type);
    const DWORD* vt = *(const DWORD**)type;
    for (int i = 0; i < g_rsDrawN; i++)
        if (g_rsDraws[i].vtbl == vt) { ((RsCtrlVoidFn)g_rsDraws[i].orig)(type); return; }
}

static void RsWrapDraw(BYTE* type) {
    DWORD* vt = type ? *(DWORD**)type : 0;
    if (!vt) return;
    for (int i = 0; i < g_rsDrawN; i++)
        if (g_rsDraws[i].vtbl == vt) return;
    if (g_rsDrawN == 8 || vt[RS_TYPE_DRAW] == (DWORD)(void*)RsTypeDraw) return;
    g_rsDraws[g_rsDrawN++] = {vt, vt[RS_TYPE_DRAW]};
    const DWORD fn = (DWORD)(void*)RsTypeDraw;
    WriteMem((DWORD)&vt[RS_TYPE_DRAW], &fn, 4);
}

static void RsScrollBind(BYTE* h) {
    g_rsElN = 0;
    g_rsScrollH = h;
    g_rsScrollPage = RsField<BYTE*>(h, RS_H_PAGE);
    g_rsFirst = 0;
    g_rsScrollOk = 1;
    g_rsLastFocus = 0;
    std::vector<RsElem> els;
    for (int row = 0; row < RS_ROW_N; row++) {
        els.clear();
        RsRowElems(row, els);
        for (const RsElem& e : els) {
            BYTE* c = RsChild(h, e.name);
            if (!c || !RsElement(c)) { RLog("settings page: %s missing, no scrolling", e.name.c_str()); g_rsScrollOk = 0; continue; }
            RsScrollEl& x = g_rsEls[g_rsElN];
            x.child = c;
            x.type = RsElement(c);
            x.row = row;
            x.rect = e.rect;
            x.popup = e.role == RS_E_POPUP;
            x.checked = false;
            x.wrote = -1;
            for (int i = 0; i < 4; i++) x.v[i] = (short)e.v[i];
            snprintf(x.name, sizeof x.name, "%s", e.name.c_str());
            RsWrapDraw(x.type);
            g_rsElN++;
        }
    }
    static int s_logged;
    if (!s_logged++) RLog("settings page: %d row elements of %d types scroll", g_rsElN, g_rsDrawN);
}

// What is shown, as g_rsFirst says (the frames follow as they are drawn).
static void RsScrollPut() {
    for (int i = 0; i < g_rsElN; i++)
        if (!g_rsEls[i].popup) RsShow(g_rsEls[i].child, RsRowInView(g_rsEls[i].row));
}

static bool RsAnyListOpen() {
    for (int i = 0; i < g_rsElN; i++)
        if (g_rsEls[i].popup && RsShown(g_rsEls[i].child)) return true;
    return false;
}

static void RsScrollTo(int first, bool fromBar) {
    first = ClampI(first, 0, RsMaxFirst());
    if (first == g_rsFirst || !g_rsScrollOk) return;
    g_rsFirst = first;
    if (g_rsScrollH) RsCloseLists(g_rsScrollH);
    RsScrollPut();
    if (!fromBar && g_rsScrollH)
        if (BYTE* e = RsElement(RsChild(g_rsScrollH, "S_RsScroll"))) ((RsSliderSetFn)VA(RS_FUNC_SLIDER_SET))(e, first);
}

static void RsScrollShowRow(int row) {
    int f = g_rsFirst;
    if (row < f) f = row;
    while (f < row && RsRowTop(row) + RsRowHeight(row) - (RsRowTop(f) - RsRowTop(0)) > RS_VIEW_BOTTOM + 1) f++;
    RsScrollTo(f, false);
}

// The row of a control (or its open list) with the focus; -1: none of ours.
static int RsRowOf(BYTE* child) {
    for (int i = 0; child && i < g_rsElN; i++)
        if (g_rsEls[i].child == child && !g_rsEls[i].rect) return g_rsEls[i].row;
    return -1;
}

static void RsScrollUnbind() {
    for (int i = 0; i < g_rsElN; i++) {                    // the frames as the layout has them
        const RsScrollEl& x = g_rsEls[i];
        if (x.wrote <= 0) continue;
        if (short* p = RsPlace(x.type)) {
            if (x.rect) { p[2] = x.v[1]; p[3] = x.v[3]; }
            else p[1] = x.v[1];
        }
    }
    g_rsScrollH = 0;
    g_rsScrollPage = 0;
    g_rsElN = 0;
}

// Draw hook: the page's children are about to be drawn (container: the page; element: the one now).
extern "C" void RsBeforeDrawElement(BYTE* container, BYTE* element) {
    if (!g_rsScrollPage || container != g_rsScrollPage) return;
    BYTE** kids = RsField<BYTE**>(container, 0x08);
    if (!kids || element != kids[0]) return;               // (once a draw: at the first child)
    BYTE* focus = RsField<BYTE*>(container, RS_PAGE_FOCUS);
    if (focus != g_rsLastFocus) {                          // the focus went to a row out of the view
        g_rsLastFocus = focus;
        const int row = RsRowOf(focus);
        if (row >= 0 && !RsRowInView(row)) RsScrollShowRow(row);
    }
    RsScrollPut();
}

// Key hook: a key the menus have taken (context: the menus' input context; key: menu key, then
// the engine's key as a word at +4), before it goes to the page on top.
extern "C" void RsKeyConverted(void* context, BYTE* key) {
    if (!g_rsScrollPage || !context || !key) return;
    typedef BYTE* (__attribute__((thiscall)) *TopPageFn)(void*, int);
    if (((TopPageFn)VA(RS_FUNC_TOP_PAGE))(context, 0) != g_rsScrollPage) return;
    const int menuKey = RsField<int>(key, 0), engineKey = RsField<WORD>(key, 4);
    if (engineKey == RS_IK_WHEEL_UP || engineKey == RS_IK_WHEEL_DOWN) {
        if (RsAnyListOpen()) return;                       // (the open list's own)
        RsScrollTo(g_rsFirst + (engineKey == RS_IK_WHEEL_UP ? -1 : 1), false);
        // not for the page as well (a slider under the mouse would move): no menu key, and no
        // binding, which the press handler then drops
        static const DWORD s_noBinding[2] = {0, 0};
        RsField<int>(key, 0) = -1;
        RsField<const DWORD*>(key, 0x0C) = s_noBinding;
        return;
    }
    if (menuKey != VK_UP && menuKey != VK_DOWN) return;
    BYTE* focus = RsField<BYTE*>(g_rsScrollPage, RS_PAGE_FOCUS);
    const DWORD id = focus ? RsField<DWORD>(focus, 4) : 0;
    const int row = RsRowOf(focus);
    if (row >= 0) {                                        // the row it moves to is shown first
        for (int i = 0; i < g_rsElN; i++)
            if (g_rsEls[i].child == focus && g_rsEls[i].popup) return;   // (in an open list)
        const int to = row + (menuKey == VK_UP ? -1 : 1);
        if (to >= 0 && to < RS_ROW_N) RsScrollShowRow(to);
        return;
    }
    if (menuKey == VK_DOWN && (id == MgCrc("B_Display") || id == MgCrc("B_Controls") || id == MgCrc("B_Sounds") ||
                               id == MgCrc("B_Enhanced")))
        RsScrollTo(0, false);
    else if (menuKey == VK_UP && (id == MgCrc("B_Save") || id == MgCrc("B_Reset")))
        RsScrollShowRow(RS_ROW_N - 1);
}

extern "C" DWORD g_rsDrawElementFn, g_rsKeyConvertFn, g_rsPageId;
DWORD g_rsDrawElementFn, g_rsKeyConvertFn;
DWORD g_rsPageId;                          // P_RemasteredSettings (the draw hook's quick test)
extern "C" void H_RsDrawElement();
extern "C" void H_RsKeyConvert();

// At the page's draw loop's "mov ecx,[esi]; call DrawElement" (edi: the container).
asm(
    ".text\n"
    ".globl _H_RsDrawElement\n"
    "_H_RsDrawElement:\n"
    "    movl _g_rsPageId, %eax\n"
    "    cmpl %eax, 0x14(%edi)\n"
    "    jne 1f\n"
    "    pushl %ecx\n"
    "    pushl %ecx\n"
    "    pushl %edi\n"
    "    call _RsBeforeDrawElement\n"
    "    addl $8, %esp\n"
    "    popl %ecx\n"
    "1:  jmp *_g_rsDrawElementFn\n"
    // At the key press handler's "lea ecx,[esp+24h]; call ConvertKey" (thiscall, 2 args;
    // ebx: the menus' input context).
    ".globl _H_RsKeyConvert\n"
    "_H_RsKeyConvert:\n"
    "    pushl 8(%esp)\n"
    "    pushl 8(%esp)\n"
    "    call *_g_rsKeyConvertFn\n"
    "    pushl %eax\n"
    "    pushl %eax\n"
    "    pushl %ebx\n"
    "    call _RsKeyConverted\n"
    "    addl $8, %esp\n"
    "    popl %eax\n"
    "    ret $8\n"
);

static bool __fastcall RsOnEvent(BYTE* self, void*, BYTE* event) {
    const DWORD id = RsField<DWORD>(event, 4);
    if (id == g_rsScrollId) {                                       // the view's scrollbar
        if (BYTE* e = RsElement(RsChild(self, "S_RsScroll")))
            if (self == g_rsScrollH) RsScrollTo((int)(RsField<float>(e, RS_SLIDER_VALUE) + 0.5f), true);
        RsHandled(self, false);
        return false;
    }
    for (int row = 0; row < RS_ROW_N; row++) {
        const RsRowDef& r = RS_ROWS[row];
        if (r.kind == RS_CHECK && id == MgCrc(RsName("B_", r.key).c_str())) {
            if (BYTE* c = RsChild(self, RsName("B_", r.key))) {
                g_rsPending[row] = c[RS_C_CHECKED] ? 1 : 0;
                RsShowRow(self, row);
                RsField<bool>(self, RS_H_MODIFIED) = RsPendingDiffers();
            }
            RsHandled(self, true);
            return true;
        }
        if (r.kind == RS_SLIDER && id == MgCrc(RsName("S_", r.key).c_str())) {
            if (BYTE* e = RsElement(RsChild(self, RsName("S_", r.key)))) {
                const int v = ClampI((int)(RsField<float>(e, RS_SLIDER_VALUE) + 0.5f), r.rangeMin, r.rangeMax);
                if (v != g_rsPending[row]) {
                    g_rsPending[row] = v;
                    wchar_t t[16];
                    RsSliderText(row, v, t, 16);
                    RsText(RsChild(self, RsName("L_", r.key, "Value")), t);
                    RsField<bool>(self, RS_H_MODIFIED) = RsPendingDiffers();
                }
            }
            RsHandled(self, false);
            return false;
        }
        if (r.kind != RS_LIST) continue;
        BYTE* list = RsChild(self, RsName("Lst_", r.key));
        if (id == MgCrc(RsName("B_", r.key).c_str())) {           // the dropdown opened / closed
            const bool open = !RsShown(list);
            RsCloseLists(self);
            RsShow(list, open);
            RsShow(RsChild(self, RsName("Slider_", r.key)), open && RsItemCount(row) > r.rangeMax);
            RsShow(RsChild(self, "B_EmptyCatchAllButton"), open);
            RsFocus(self, open ? list : RsChild(self, RsName("B_", r.key)));
            RsHandled(self, false);
            return false;
        }
        if (id == MgCrc(RsName("Lst_", r.key).c_str())) {          // an item picked
            RsCloseLists(self);
            RsFocus(self, RsChild(self, RsName("B_", r.key)));
            if (BYTE* e = RsElement(list)) {
                const short i = RsField<short>(e, RS_LIST_SELECTED);
                if (i >= 0 && i < RsItemCount(row)) {
                    g_rsPending[row] = i;
                    RsShowRow(self, row);
                    RsField<bool>(self, RS_H_MODIFIED) = RsPendingDiffers();
                }
            }
            RsHandled(self, false);
            return false;
        }
    }
    if (id == g_rsCatchAll) {                                       // a click beside an open list
        RsCloseLists(self);
        RsHandled(self, false);
        return false;
    }
    return ((RsEventFn)g_rsBase[RS_SLOT_ONEVENT])(self, event);
}

static bool __fastcall RsBind(BYTE* self, void*) {
    void* pkg = RsField<void*>(self, RS_H_PACKAGE);
    RsField<void*>(self, RS_H_PAGE) = pkg ? ((RsFindFn)VA(RS_FUNC_FIND_AREA))(pkg, MgCrc("P_RemasteredSettings")) : 0;
    return RsField<void*>(self, RS_H_PAGE) != 0;
}

static bool __fastcall RsUninitialise(BYTE* self, void*) {
    if (self == g_rsScrollH) RsScrollUnbind();
    ((RsCtrlFn)g_rsBase[RS_SLOT_UNINITIALISE])(self);
    RsField<bool>(self, RS_H_INIT) = false;
    return true;
}

static void __fastcall RsLocalize(BYTE* self, void*);
static void RsRelabelLists(BYTE* h);

static void __fastcall RsApply(BYTE* self, void*) {
    g_rsApplyH = self;
    int n = 0;
    const bool text = g_rsPending[RS_TEXT_LANG] != RsCurrent(RS_TEXT_LANG);
    for (int i = 0; i < RS_ROW_N; i++)
        if (g_rsPending[i] != RsCurrent(i)) { RsApplyRow(i, g_rsPending[i]); n++; }
    if (text) { RsLocalize(self, 0); RsRelabelLists(self); RsShowAll(self); }   // our page in the new language at once
    if (n) RLog("settings page: %d setting(s) saved", n);
    RsField<bool>(self, RS_H_MODIFIED) = false;
}

static void __fastcall RsRefresh(BYTE* self, void*) {
    for (int i = 0; i < RS_ROW_N; i++) g_rsPending[i] = RsCurrent(i);
    RsCloseLists(self);
    RsShowAll(self);
    RsField<bool>(self, RS_H_MODIFIED) = false;
    if (self == g_rsScrollH) {                                      // the view at its start
        RsScrollTo(0, false);
        if (BYTE* e = RsElement(RsChild(self, "S_RsScroll"))) ((RsSliderSetFn)VA(RS_FUNC_SLIDER_SET))(e, 0);
        RsScrollPut();
    }
}

static void __fastcall RsDefaults(BYTE* self, void*) {
    for (int i = 0; i < RS_ROW_N; i++) g_rsPending[i] = RsDefault(i);
    RsCloseLists(self);
    RsShowAll(self);
    RsField<bool>(self, RS_H_MODIFIED) = RsPendingDiffers();
}

static void __fastcall RsLocalize(BYTE* self, void*) {
    ((RsCtrlVoidFn)g_rsBase[RS_SLOT_LOCALIZE])(self);
    for (int i = 0; i < RS_ROW_N; i++) RsText(RsChild(self, RsName("L_", RS_ROWS[i].key)), RsLabel(i));
}

// The lists' items (once: a list keeps them while the options are loaded).
static void RsFillLists(BYTE* h) {
    for (int row = 0; row < RS_ROW_N; row++) {
        const RsRowDef& r = RS_ROWS[row];
        if (r.kind != RS_LIST) continue;
        BYTE* e = RsElement(RsChild(h, RsName("Lst_", r.key)));
        if (!e) continue;
        e[RS_LIST_B6] = 1;
        if (RsField<BYTE*>(e, RS_LIST_BEGIN) != RsField<BYTE*>(e, RS_LIST_END)) continue;
        wchar_t t[64];
        for (int i = 0; i < RsItemCount(row); i++) {
            RsItemText(row, i, t, 64);
            ((RsListAddFn)VA(RS_FUNC_LIST_ADD))(e, t, 0);
        }
    }
    RsCloseLists(h);
}

// The lists' items in the text language now (their text: the item's first member, a wstring).
static void RsRelabelLists(BYTE* h) {
    typedef void (__attribute__((thiscall)) *AssignFn)(void*, const wchar_t*, size_t);
    for (int row = 0; row < RS_ROW_N; row++) {
        if (RS_ROWS[row].kind != RS_LIST) continue;
        BYTE* e = RsElement(RsChild(h, RsName("Lst_", RS_ROWS[row].key)));
        if (!e) continue;
        BYTE* item = RsField<BYTE*>(e, RS_LIST_BEGIN);
        BYTE* end = RsField<BYTE*>(e, RS_LIST_END);
        wchar_t t[64];
        for (int i = 0; item && item < end && i < RsItemCount(row); i++, item += RS_LIST_ITEM) {
            RsItemText(row, i, t, 64);
            ((AssignFn)VA(RS_FUNC_WSTR_ASSIGN))(item, t, wcslen(t));
        }
        ((RsCtrlVoidFn)VA(RS_FUNC_LIST_LAYOUT))(e);
    }
}

static BYTE* RsCreate(void* menus) {
    void** malloc = *(void***)VA(RS_GMALLOC);
    if (!malloc) return 0;
    BYTE* mem = (BYTE*)((RsMallocFn)(*(DWORD**)malloc)[0])(malloc, 0x80, L"Menus");
    if (!mem) return 0;
    memset(mem, 0, 0x80);
    ((RsCtorFn)VA(RS_FUNC_SETTINGS_CTOR))(mem, menus);
    *(DWORD**)mem = g_rsVtbl;
    return mem;
}

// The options were loaded: our handler for our page (when the menu has it).
static void RsInitialise(void* controller) {
    void* menus = RsField<void*>(controller, 0);
    if (!menus) return;
    void* pkg = ((RsGetPackageFn)(*(DWORD**)menus)[0x34 / 4])(menus, "options_PC");
    if (!pkg || !((RsFindFn)VA(RS_FUNC_FIND_AREA))(pkg, MgCrc("P_RemasteredSettings"))) return;
    RsHandler& h = g_rsHandlers[controller];
    if (h.menus != menus || !h.obj) h = {menus, RsCreate(menus)};
    if (!h.obj) { RLog("settings page: no memory for its handler"); return; }
    const bool ok = ((RsInitFn)g_rsVtbl[RS_SLOT_INITIALISE])(h.obj, pkg);
    RsField<bool>(h.obj, RS_H_INIT) = ok;
    if (ok) {
        RsFillLists(h.obj);
        RsScrollBind(h.obj);
        RsRefresh(h.obj, 0);
    }
    static int s_logged;
    if (!s_logged++) RLog("settings page: REMASTERED page %s", ok ? "ready" : "NOT initialised");
}

static BYTE* RsOurs(void* controller) {
    auto it = g_rsHandlers.find(controller);
    if (it == g_rsHandlers.end() || !it->second.obj || !RsField<bool>(it->second.obj, RS_H_INIT)) return 0;
    return it->second.obj;
}

static bool __fastcall H_RsLoadOptions(void* controller, void*) {
    const bool was = RsField<bool>(controller, 0x18);
    const bool loaded = ((RsCtrlFn)VA(RS_FUNC_LOAD_OPTIONS))(controller);
    if (loaded && !was) RsInitialise(controller);
    return loaded;
}

static bool __fastcall H_RsUnloadOptions(void* controller, void*) {
    if (BYTE* h = RsOurs(controller)) RsUninitialise(h, 0);
    return ((RsCtrlFn)VA(RS_FUNC_UNLOAD_OPTIONS))(controller);
}

static void __fastcall H_RsRefreshAll(void* controller, void*) {
    ((RsCtrlVoidFn)VA(RS_FUNC_REFRESH_ALL))(controller);
    if (BYTE* h = RsOurs(controller)) RsRefresh(h, 0);
}

static void __fastcall H_RsSaveAll(void* controller, void*) {
    ((RsCtrlVoidFn)VA(RS_FUNC_SAVE_ALL))(controller);
    BYTE* h = RsOurs(controller);
    if (h && RsField<bool>(h, RS_H_MODIFIED)) RsApply(h, 0);
}

static bool __fastcall H_RsAnyModified(void* controller, void*) {
    if (((RsCtrlFn)VA(RS_FUNC_ANY_MODIFIED))(controller)) return true;
    BYTE* h = RsOurs(controller);
    return h && RsField<bool>(h, RS_H_MODIFIED);
}

static void ApplySettingsPage() {
    if (!g_cfg.enhanced) return;                 // (the stock menu: not yet)
    const BYTE call[1] = {0xE8}, jmp[1] = {0xE9};
    for (int k = 0; k < 2; k++)
        if (!Check(RS_SITE_LOAD_OPTIONS[k], call, 1) || Rel32Target(RS_SITE_LOAD_OPTIONS[k]) != VA(RS_FUNC_LOAD_OPTIONS) ||
            !Check(RS_SITE_UNLOAD_OPTIONS[k], call, 1) || Rel32Target(RS_SITE_UNLOAD_OPTIONS[k]) != VA(RS_FUNC_UNLOAD_OPTIONS) ||
            !Check(RS_SITE_REFRESH_ALL[k], call, 1) || Rel32Target(RS_SITE_REFRESH_ALL[k]) != VA(RS_FUNC_REFRESH_ALL) ||
            !Check(RS_SITE_SAVE_ALL[k], call, 1) || Rel32Target(RS_SITE_SAVE_ALL[k]) != VA(RS_FUNC_SAVE_ALL) ||
            !Check(RS_SITE_ANY_MODIFIED[k], jmp, 1) || Rel32Target(RS_SITE_ANY_MODIFIED[k]) != VA(RS_FUNC_ANY_MODIFIED)) {
            RLog("settings page: options controller calls not matching, no REMASTERED page");
            return;
        }
    const BYTE drawCall[3] = {0x8B, 0x0E, 0xE8}, keyCall[5] = {0x8D, 0x4C, 0x24, 0x24, 0xE8};
    if (!Check(RS_SITE_DRAW_ELEMENT - 2, drawCall, 3) || Rel32Target(RS_SITE_DRAW_ELEMENT) != VA(RS_FUNC_DRAW_ELEMENT) ||
        !Check(RS_SITE_KEY_CONVERT - 4, keyCall, 5) || Rel32Target(RS_SITE_KEY_CONVERT) != VA(RS_FUNC_KEY_CONVERT)) {
        RLog("settings page: menu draw / key calls not matching, no REMASTERED page");
        return;
    }
    const BYTE ctor[1] = {0x8B};
    if (!Check(RS_FUNC_SETTINGS_CTOR, ctor, 1) || *(BYTE*)VA(RS_FUNC_SETTINGS_CTOR + 13) != 0xC7) {
        RLog("settings page: settings handler not matching, no REMASTERED page");
        return;
    }
    const DWORD* base = *(const DWORD**)VA(RS_FUNC_SETTINGS_CTOR + 15);
    memcpy(g_rsBase, base, sizeof g_rsBase);
    for (int s : {RS_SLOT_BIND, RS_SLOT_APPLY, RS_SLOT_REFRESH, RS_SLOT_DEFAULTS})
        if (g_rsBase[s] != VA(RS_FUNC_PURECALL)) {
            RLog("settings page: settings handler slot %d not abstract, no REMASTERED page", s);
            return;
        }
    memcpy(g_rsVtbl, g_rsBase, sizeof g_rsVtbl);
    g_rsVtbl[RS_SLOT_ONEVENT]      = (DWORD)(void*)RsOnEvent;
    g_rsVtbl[RS_SLOT_UNINITIALISE] = (DWORD)(void*)RsUninitialise;
    g_rsVtbl[RS_SLOT_BIND]         = (DWORD)(void*)RsBind;
    g_rsVtbl[RS_SLOT_LOCALIZE]     = (DWORD)(void*)RsLocalize;
    g_rsVtbl[RS_SLOT_APPLY]        = (DWORD)(void*)RsApply;
    g_rsVtbl[RS_SLOT_REFRESH]      = (DWORD)(void*)RsRefresh;
    g_rsVtbl[RS_SLOT_DEFAULTS]     = (DWORD)(void*)RsDefaults;
    g_rsCatchAll = MgCrc("B_EmptyCatchAllButton");
    g_rsScrollId = MgCrc("S_RsScroll");
    g_rsPageId = MgCrc("P_RemasteredSettings");
    g_rsDrawElementFn = VA(RS_FUNC_DRAW_ELEMENT);
    g_rsKeyConvertFn = VA(RS_FUNC_KEY_CONVERT);
    PatchRel32(RS_SITE_DRAW_ELEMENT, 0xE8, (void*)H_RsDrawElement);
    PatchRel32(RS_SITE_KEY_CONVERT, 0xE8, (void*)H_RsKeyConvert);
    for (int k = 0; k < 2; k++) {
        PatchRel32(RS_SITE_LOAD_OPTIONS[k], 0xE8, (void*)H_RsLoadOptions);
        PatchRel32(RS_SITE_UNLOAD_OPTIONS[k], 0xE8, (void*)H_RsUnloadOptions);
        PatchRel32(RS_SITE_REFRESH_ALL[k], 0xE8, (void*)H_RsRefreshAll);
        PatchRel32(RS_SITE_SAVE_ALL[k], 0xE8, (void*)H_RsSaveAll);
        PatchRel32(RS_SITE_ANY_MODIFIED[k], 0xE9, (void*)H_RsAnyModified);
    }
    g_rsReady = 1;
}
