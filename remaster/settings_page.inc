// ------------------------------------------------------------------------------------------------
// settings_page.inc - the REMASTER tab of the settings menu.
//
// The menu: Enhanced SCCT loads options_PC.mgm (Magma's XML menu source) from its Data folder in
// place of the game's options_PC.mgb. When the game opens that file (CreateFile, lang_fallback.inc
// RsMenuRedirect*), it gets a copy with the second tab row and P_RemasteredSettings
// (settings_menu.h), written once per run to %TEMP%\SCCT-Remaster\options_PC.mgm. Without
// Enhanced SCCT (stock) the menu loader (0x10ADCEA0: it reads .mgm as well as .mgb, by the name's
// extension) is asked for options_PC.mgm in place of options_PC.mgb at its two call sites, and the
// copy is made from the game's own options menu carried in the DLL (resource OPTIONS_MGM,
// remaster/res/options_PC.mgm: Enhanced SCCT's, MIT, made the game's own again, REMASTER its
// fourth tab).
//
// The pages: the REMASTER page (its categories' buttons, which open their pages as Magma actions)
// and a page per category. Each has, as Enhanced SCCT's own page (its EnhancedSettings), a settings
// handler of the game's (the base class of the stock pages, 0x10B64560) with our slots: Bind finds
// its page; OnEvent takes the clicks on its rows (checkboxes, sliders, dropdown buttons and lists);
// Refresh / Defaults show and reset them. The rows' values being changed (g_rsPending) are one set
// for all the pages: SAVE on any of them writes Remaster.ini and applies every changed row at once.
// The options controller walks its stock handlers only: its load, unload, refresh, save and
// "anything modified" calls are wrapped at their call sites (Enhanced SCCT's hooks on the functions
// themselves stay in place) so our handlers go with them.
// ------------------------------------------------------------------------------------------------
#include "settings_menu.h"
#include <map>

static const DWORD RS_FUNC_LOAD_PACKAGE  = 0x10ADCEA0;   // menu packages: thiscall(owner, dir, file) -> package
static const DWORD RS_SITE_LOAD_PACKAGE[2] = {0x10AD4730, 0x10AD6F9C};
static const BYTE  RS_LOAD_PACKAGE_BYTES[12] = {0x8B, 0x51, 0x40, 0x83, 0xEC, 0x34, 0x53, 0x56, 0x33, 0xC0, 0x85, 0xD2};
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
static const DWORD RS_SITE_PAGE_SCALE     = 0x10ADACA5;   // the page drawers' mov eax,[page X -> clip X scale]
static const DWORD RS_SITE_PAGE_OFFSET    = 0x10ADADBE;   // ... and fsub [their clip X offset]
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
static void FileHookOwners(char* out, int n);   // lang_fallback.inc
static void RsSetFishEye(int off);

// ---------------------------------------------------------------------------- the menu file
static int  g_rsReady;                    // the page's hooks are in (ApplySettingsPage)
static char g_rsMenuPath[MAX_PATH];   // the generated options_PC.mgm ("": not made, "-": could not be)
static wchar_t g_rsMenuPathW[MAX_PATH];

// The game's own options menu carried in the DLL (stock: no Enhanced SCCT; remaster/res/options_PC.mgm).
static bool RsMenuResource(std::string& in) {
    HMODULE self = 0;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)(void*)RsMenuResource, &self);
    HRSRC r = self ? FindResourceA(self, "OPTIONS_MGM", MAKEINTRESOURCEA(10)) : 0;   // RT_RCDATA
    HGLOBAL g = r ? LoadResource(self, r) : 0;
    const char* data = g ? (const char*)LockResource(g) : 0;
    if (!data) return false;
    in.assign(data, SizeofResource(self, r));
    return true;
}

static bool RsMakeMenu() {
    if (g_rsMenuPath[0]) return g_rsMenuPath[0] != '-';
    strcpy(g_rsMenuPath, "-");
    if (!g_rsReady) return false;                // (no handler for the page)
    std::string in;
    const bool stock = !g_cfg.enhanced;
    if (stock) {
        if (!RsMenuResource(in)) { RLog("settings page: no options menu in the DLL, no REMASTER tab"); return false; }
    } else {
        char src[MAX_PATH];
        ExeDir(src, MAX_PATH);
        strncat(src, "Enhanced\\Data\\Magma\\DataPC\\options_PC.mgm", MAX_PATH - strlen(src) - 1);
        FILE* f = fopen(src, "rb");
        if (!f) { RLog("settings page: %s not found, no REMASTER tab", src); return false; }
        char buf[65536];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) in.append(buf, n);
        fclose(f);
    }
    std::string out, why;
    if (!RsBuildOptionsMenu(in, out, why, stock)) {
        RLog("settings page: the options menu not as expected (%s), no REMASTER tab", why.c_str());
        return false;
    }
    char dir[MAX_PATH];
    const DWORD tn = GetTempPathA(MAX_PATH, dir);
    if (!tn || tn > MAX_PATH - 40) return false;
    strcat(dir, "SCCT-Remaster");
    CreateDirectoryA(dir, 0);
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\options_PC.mgm", dir);
    FILE* f = fopen(path, "wb");
    if (!f || fwrite(out.data(), 1, out.size(), f) != out.size()) {
        if (f) fclose(f);
        RLog("settings page: %s not written, no REMASTER tab", path);
        return false;
    }
    fclose(f);
    strcpy(g_rsMenuPath, path);
    MultiByteToWideChar(CP_ACP, 0, path, -1, g_rsMenuPathW, MAX_PATH);
    RLog("settings page: options menu with the REMASTER tab (%s%s)", why.c_str(), stock ? ", the game's own" : "");
    return true;
}

static bool RsIsMenuFile(const char* p) {
    const size_t n = p ? strlen(p) : 0;
    static const char tail[] = "magma\\datapc\\options_pc.mgm";
    return n >= sizeof tail - 1 && !_stricmp(p + n - (sizeof tail - 1), tail);
}

// Stock: the menu loader's options_PC.mgb asked for as options_PC.mgm (ours, by RsMenuRedirect*);
// not loaded: the game's own after all. The packages go on through ui_reload.inc's hook of the same
// calls (g_rsLoadNext: it sees them loading), else to the loader itself.
typedef void* (__thiscall *RsLoadPackageFn)(void*, void*, const char*, const char*);
typedef void* (__fastcall *RsLoadHookFn)(void*, void*, void*, const char*, const char*);
static RsLoadHookFn g_rsLoadNext;
static void* RsLoad(void* self, void* owner, const char* dir, const char* file) {
    if (g_rsLoadNext) return g_rsLoadNext(self, 0, owner, dir, file);
    return ((RsLoadPackageFn)VA(RS_FUNC_LOAD_PACKAGE))(self, owner, dir, file);
}

static void* __fastcall H_RsLoadPackage(void* self, void*, void* owner, const char* dir, const char* file) {
    if (dir && file && !_stricmp(file, "options_PC.mgb") && RsMakeMenu()) {
        if (void* pkg = RsLoad(self, owner, dir, "options_PC.mgm")) return pkg;
        RLog("settings page: the options menu not loaded, the game's own (no REMASTER tab)");
    }
    return RsLoad(self, owner, dir, file);
}

// Split screen (split_screen.inc): Enhanced SCCT's online_PC.mgm with room for one more row on CREATE
// GAME (P_MenuRoomCreateLan; 640 x 480 page units): its option list (Lst_RoomOptions, rows 20 apart)
// shows 7 rows, and what is below it (its frame, the CREATE GAME / PROGRESS buttons, the strokes) goes
// 20 lower. Written once per run to %TEMP%\SCCT-Remaster\online_PC.mgm; Enhanced SCCT only (its
// TICK RATE and INPUT DELAY rows already fill the 6 it has room for), not in player 2's game.
static char g_rsOnlinePath[MAX_PATH];   // "": not made, "-": could not be
static wchar_t g_rsOnlinePathW[MAX_PATH];

static bool RsMakeOnlineMenu() {
    if (g_rsOnlinePath[0]) return g_rsOnlinePath[0] != '-';
    strcpy(g_rsOnlinePath, "-");
    if (!g_cfg.enhanced || strstr(GetCommandLineA(), "-remastersplit=")) return false;
    char src[MAX_PATH];
    ExeDir(src, MAX_PATH);
    strncat(src, "Enhanced\\Data\\Magma\\DataPC\\online_PC.mgm", MAX_PATH - strlen(src) - 1);
    std::string in;
    FILE* f = fopen(src, "rb");
    if (!f) { RLog("split screen: %s not found, CREATE GAME keeps its 6 rows", src); return false; }
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) in.append(buf, n);
    fclose(f);
    const size_t page = in.find("<NAME>P_MenuRoomCreateLan</NAME>");
    const size_t end = page == std::string::npos ? page : in.find("</Page>", page);
    const size_t list = page == std::string::npos ? page : in.find("<NAME>Lst_RoomOptions</NAME>", page);
    const size_t count = list == std::string::npos ? list : in.find("<BUTTONCOUNT>6</BUTTONCOUNT>", list);
    if (end == std::string::npos || list > end || count > end || count - list > 400) {
        RLog("split screen: CREATE GAME's page not as expected, it keeps its 6 rows");
        return false;
    }
    std::string out = in.substr(0, page);
    int moved = 0;
    size_t at = page;
    while (at < end) {
        size_t e = in.find('\n', at);
        if (e == std::string::npos || e > end) e = end;
        std::string line = in.substr(at, e - at);
        size_t lt = line.find('<');
        int v = 0, x = 0;
        char tag[16] = {};
        if (lt != std::string::npos) {
            const char* l = line.c_str() + lt;
            if ((sscanf(l, "<TOP>%d</TOP>", &v) == 1 && strcpy(tag, "TOP")) ||
                (sscanf(l, "<BOTTOM>%d</BOTTOM>", &v) == 1 && strcpy(tag, "BOTTOM"))) {
                if (v >= 292 && v <= 360) {
                    char t[64];
                    snprintf(t, sizeof t, "<%s>%d</%s>", tag, v + 20, tag);
                    line = line.substr(0, lt) + t + (line.size() && line.back() == '\r' ? "\r" : "");
                    moved++;
                }
            } else if (sscanf(l, "<POSITION>%d %d</POSITION>", &x, &v) == 2 && v >= 292 && v <= 360) {
                char t[64];
                snprintf(t, sizeof t, "<POSITION>%d %d</POSITION>", x, v + 20);
                line = line.substr(0, lt) + t + (line.size() && line.back() == '\r' ? "\r" : "");
                moved++;
            }
        }
        if (at <= count && count < e) line.replace(count - at, 28, "<BUTTONCOUNT>7</BUTTONCOUNT>");
        out += line;
        if (e < end) out += '\n';
        at = e + 1;
    }
    out += in.substr(end);
    char dir[MAX_PATH];
    const DWORD tn = GetTempPathA(MAX_PATH, dir);
    if (!tn || tn > MAX_PATH - 40) return false;
    strcat(dir, "SCCT-Remaster");
    CreateDirectoryA(dir, 0);
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\online_PC.mgm", dir);
    f = fopen(path, "wb");
    if (!f || fwrite(out.data(), 1, out.size(), f) != out.size()) {
        if (f) fclose(f);
        RLog("split screen: %s not written, CREATE GAME keeps its 6 rows", path);
        return false;
    }
    fclose(f);
    strcpy(g_rsOnlinePath, path);
    MultiByteToWideChar(CP_ACP, 0, path, -1, g_rsOnlinePathW, MAX_PATH);
    RLog("split screen: CREATE GAME with room for SPLIT SCREEN (7 rows, %d places moved)", moved);
    return true;
}

static bool RsIsOnlineFile(const char* p) {
    const size_t n = p ? strlen(p) : 0;
    static const char tail[] = "magma\\datapc\\online_pc.mgm";
    return n >= sizeof tail - 1 && !_stricmp(p + n - (sizeof tail - 1), tail);
}

// lang_fallback.inc H_CreateFileA / W, H_GetFileAttributesA / W: the options menu opened -> ours.
static const char* RsMenuRedirectA(const char* name) {
    if (RsIsOnlineFile(name) && RsMakeOnlineMenu()) return g_rsOnlinePath;
    if (!RsIsMenuFile(name) || !RsMakeMenu()) return 0;
    static int s_logged;
    if (!s_logged++) RLog("settings page: options menu opened from %s", name);
    return g_rsMenuPath;
}

static const wchar_t* RsMenuRedirectW(const wchar_t* name) {
    if (!name) return 0;
    char a[MAX_PATH];
    if (!WideCharToMultiByte(CP_ACP, 0, name, -1, a, MAX_PATH, 0, 0)) return 0;
    const char* r = RsMenuRedirectA(a);
    return !r ? 0 : r == g_rsOnlinePath ? g_rsOnlinePathW : g_rsMenuPathW;
}

// ---------------------------------------------------------------------------- settings
enum {   // RS_ROWS' order (settings_menu.h)
    RS_TEXT_LANG, RS_AUDIO_LANG, RS_PYRAMID, RS_REFLECTIONS, RS_OCEAN, RS_FOOTPRINTS, RS_SHOT_KEY,
    RS_GOGGLES, RS_GOGGLES_R, RS_GOGGLES_G, RS_GOGGLES_B, RS_INDICATORS, RS_SHOULDER, RS_SKIP_KEY,
    RS_DIALOGS, RS_VIDEO_DIALOGS, RS_COMMS, RS_INTERROGATIONS, RS_BARKS, RS_ONLY_NATIVE, RS_MINIMAL_HUD,
    RS_DIALOG_FONT, RS_DIALOG_OUTLINE, RS_DIALOG_BOLD, RS_HIDE_SPEAKER,
    RS_DIALOG_COLOR_HEAD, RS_DIALOG_OL_HEAD, RS_DIALOG_BACK_HEAD,
    RS_DIALOG_R, RS_DIALOG_OL_R, RS_DIALOG_BG_R, RS_DIALOG_G, RS_DIALOG_OL_G, RS_DIALOG_BG_G,
    RS_DIALOG_B, RS_DIALOG_OL_B, RS_DIALOG_BG_B, RS_DIALOG_A, RS_DIALOG_OL_A, RS_DIALOG_BG_A,
    RS_VIDEO_FONT, RS_VIDEO_OUTLINE, RS_VIDEO_BOLD,
    RS_VIDEO_COLOR_HEAD, RS_VIDEO_OL_HEAD, RS_VIDEO_BACK_HEAD,
    RS_VIDEO_R, RS_VIDEO_OL_R, RS_VIDEO_BG_R, RS_VIDEO_G, RS_VIDEO_OL_G, RS_VIDEO_BG_G,
    RS_VIDEO_B, RS_VIDEO_OL_B, RS_VIDEO_BG_B, RS_VIDEO_A, RS_VIDEO_OL_A, RS_VIDEO_BG_A,
    RS_FOV, RS_DOF_STRENGTH, RS_DOF_FOCUS, RS_DOF_FP, RS_DOF_FPP_MULT, RS_DOF_AIM, RS_DOF_CAM, RS_FISHEYE, RS_CARGO,
    RS_CC_EXPOSURE, RS_CC_GAMMA, RS_CC_CONTRAST, RS_CC_SATURATION, RS_CC_TEMPERATURE
};
static_assert(RS_CC_TEMPERATURE + 1 == RS_ROW_N, "RS_ROWS and its names differ");
static int g_rsPending[RS_ROW_N];   // the rows' values being set (all the pages')

// The COLOR CORRECTION page: its picture's view (CC_VIEW_*, its arrows), whose values its rows
// show and set; every view's values being set (as the rows': g_rsPending holds the shown view's).
static const int RS_CC_N = 5;
static const int RS_CC_ROWS[RS_CC_N] = {RS_CC_EXPOSURE, RS_CC_GAMMA, RS_CC_CONTRAST, RS_CC_SATURATION, RS_CC_TEMPERATURE};
static int g_rsCcView;
static int g_rsCcPending[4][RS_CC_N];

// The goggles light colour as its R, G, B rows have it (pending).
static DWORD RsGogglesPending() {
    return (DWORD)(ClampI(g_rsPending[RS_GOGGLES_R], 0, 255) << 16 | ClampI(g_rsPending[RS_GOGGLES_G], 0, 255) << 8 |
                   ClampI(g_rsPending[RS_GOGGLES_B], 0, 255));
}

// The goggles light colour's list (0 DEFAULT: the game's own lights, 1 CUSTOM) and its R, G, B rows
// kept in step (pending): a preset picked sets the rows to its colour (CUSTOM shown), DEFAULT sets
// them to the game's green (shown, the game's own lights used); the rows moved: CUSTOM. True: the
// rows changed.
static bool RsGogglesSync(int row) {
    if (row == RS_GOGGLES) {
        const int i = g_rsPending[RS_GOGGLES];
        DWORD rgb = RsGogglesPending();
        if (i >= 2 && i < 2 + SUIT_COLOR_N) rgb = kSuitColors[i - 2].rgb;
        else if (!i) rgb = SUIT_OWN_COLOR;
        g_rsPending[RS_GOGGLES] = i ? 1 : 0;
        const bool changed = rgb != RsGogglesPending();
        for (int k = 0; k < 3; k++) g_rsPending[RS_GOGGLES_R + k] = (int)(rgb >> (16 - 8 * k) & 0xFF);
        return changed;
    }
    if (row >= RS_GOGGLES_R && row <= RS_GOGGLES_B) g_rsPending[RS_GOGGLES] = 1;
    return false;
}
static const char* const RS_LANG_CODES[12] = {"", "int", "fra", "deu", "esp", "ita", "pol", "rus", "cze", "hun", "prt", "svk"};
// Each language by its own name in plain letters (the menu font holds one language's letters).
static const wchar_t* const RS_LANG_PLAIN[12] = {L"", L"ENGLISH", L"FRANCAIS", L"DEUTSCH", L"ESPANOL", L"ITALIANO",
    L"POLSKI", L"RUSSKIJ", L"CESTINA", L"MAGYAR", L"PORTUGUES", L"SLOVENCINA"};
static const int RS_PYRAMID_SIZES[5] = {256, 512, 1024, 2048, 4096};
static const int RS_REFL_QUALITIES[5] = {100, 75, 50, 25, 0};   // (ReflectionQuality; 0: off)
static const int RS_FONT_MIN = 16;   // font size sliders: RS_FONT_MIN + 0..80

static int RsLangIndex(const char* code) {
    for (int i = 1; i < 12; i++)
        if (!_stricmp(code, RS_LANG_CODES[i])) return i;
    return 0;
}

static int RsItemCount(int row) {
    if (row == RS_SHOT_KEY) return SHOT_KEY_N;          // (remaster.cpp kShotKeys)
    if (row == RS_INDICATORS || row == RS_FOOTPRINTS) return 3;
    if (row == RS_GOGGLES) return 2 + SUIT_COLOR_N;     // DEFAULT, CUSTOM, shoulder_light.inc kSuitColors
    return row == RS_PYRAMID || row == RS_REFLECTIONS ? 5 : (row == RS_TEXT_LANG || row == RS_AUDIO_LANG) ? 12 : 0;
}

// The subtitle colours' R, G, B, A rows: 6 groups (in-game text, its backdrop, video text, its
// backdrop, in-game outline, video outline), in columns of the pages' grids.
static const int RS_COLOR_GROUPS = 6;
static const int RS_COLOR_ROWS[RS_COLOR_GROUPS][4] = {
    {RS_DIALOG_R, RS_DIALOG_G, RS_DIALOG_B, RS_DIALOG_A}, {RS_DIALOG_BG_R, RS_DIALOG_BG_G, RS_DIALOG_BG_B, RS_DIALOG_BG_A},
    {RS_VIDEO_R, RS_VIDEO_G, RS_VIDEO_B, RS_VIDEO_A}, {RS_VIDEO_BG_R, RS_VIDEO_BG_G, RS_VIDEO_BG_B, RS_VIDEO_BG_A},
    {RS_DIALOG_OL_R, RS_DIALOG_OL_G, RS_DIALOG_OL_B, RS_DIALOG_OL_A},
    {RS_VIDEO_OL_R, RS_VIDEO_OL_G, RS_VIDEO_OL_B, RS_VIDEO_OL_A}};
static const char* const RS_COLOR_KEY[RS_COLOR_GROUPS] = {"DialogColor", "DialogBackgroundColor", "DialogVideoColor",
                                                          "DialogVideoBackgroundColor", "DialogOutlineColor",
                                                          "DialogVideoOutlineColor"};
static const char* const RS_ALPHA_KEY[RS_COLOR_GROUPS] = {"DialogAlpha", "DialogBackgroundAlpha", "DialogVideoAlpha",
                                                          "DialogVideoBackgroundAlpha", "DialogOutlineAlpha",
                                                          "DialogVideoOutlineAlpha"};

// A row's colour group (-1: none) and its component (0..3: R, G, B, A).
static int RsColorGroup(int row, int& comp) {
    for (int g = 0; g < RS_COLOR_GROUPS; g++)
        for (int k = 0; k < 4; k++)
            if (RS_COLOR_ROWS[g][k] == row) { comp = k; return g; }
    return -1;
}

static DWORD& RsGroupColor(Config& c, int g) {
    switch (g) {
        case 0: return c.dialogColor;
        case 1: return c.dialogBgColor;
        case 2: return c.dialogVideoColor;
        case 3: return c.dialogVideoBgColor;
        case 4: return c.dialogOutlineColor;
        default: return c.dialogVideoOutlineColor;
    }
}

static int& RsGroupAlpha(Config& c, int g) {
    switch (g) {
        case 0: return c.dialogAlpha;
        case 1: return c.dialogBgAlpha;
        case 2: return c.dialogVideoAlpha;
        case 3: return c.dialogVideoBgAlpha;
        case 4: return c.dialogOutlineAlpha;
        default: return c.dialogVideoOutlineAlpha;
    }
}

// A group's colour and alpha as its rows have them (pending: g_rsPending).
static void RsGroupFromRows(Config& c, int g, const int* rows) {
    const int* r = RS_COLOR_ROWS[g];
    RsGroupColor(c, g) = (DWORD)(ClampI(rows[r[0]], 0, 255) << 16 | ClampI(rows[r[1]], 0, 255) << 8 | ClampI(rows[r[2]], 0, 255));
    RsGroupAlpha(c, g) = ClampI(rows[r[3]], 0, 255);
}

// The subtitle line kinds (DisplayOnlyNativeDialogs: none of the others), as dialog.inc loads them.
static void RsDialogKinds() {
    g_cfg.dialogOnlyNative = IniILoc("DisplayOnlyNativeDialogs", 0, g_iniPath) ? 1 : 0;
    g_cfg.dialogShowEchelonComms = !g_cfg.dialogOnlyNative && IniILoc("DialogShowEchelonComms", 0, g_iniPath);
    g_cfg.dialogShowInterrogations = !g_cfg.dialogOnlyNative && IniILoc("DialogShowInterrogations", 1, g_iniPath);
    g_cfg.dialogShowBarks = !g_cfg.dialogOnlyNative && IniILoc("DialogShowBarks", 1, g_iniPath);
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
        case RS_REFLECTIONS:
            for (int i = 0; i < 5; i++)
                if (g_cfg.reflQuality == RS_REFL_QUALITIES[i]) return i;
            return 2;
        case RS_DIALOGS:       return g_cfg.displayDialogs ? 1 : 0;
        case RS_VIDEO_DIALOGS: return g_cfg.dialogShowVideos ? 1 : 0;
        case RS_COMMS:         return IniILoc("DialogShowEchelonComms", 0, g_iniPath) ? 1 : 0;   // (as set, also
        case RS_INTERROGATIONS: return IniILoc("DialogShowInterrogations", 1, g_iniPath) ? 1 : 0; // when only the
        case RS_BARKS:         return IniILoc("DialogShowBarks", 1, g_iniPath) ? 1 : 0;           // native lines are)
        case RS_ONLY_NATIVE:   return g_cfg.dialogOnlyNative ? 1 : 0;
        case RS_MINIMAL_HUD:   return g_cfg.dialogOnMinimalHud ? 1 : 0;
        case RS_HIDE_SPEAKER:  return g_cfg.hideSpeakerName ? 1 : 0;
        case RS_DIALOG_BOLD:   return g_cfg.dialogBold ? 1 : 0;
        case RS_VIDEO_BOLD:    return g_cfg.dialogVideoBold ? 1 : 0;
        case RS_DIALOG_OUTLINE: return ClampI(g_cfg.dialogOutlinePx, 0, 8);
        case RS_VIDEO_OUTLINE: return ClampI(g_cfg.dialogVideoOutlinePx, 0, 8);
        case RS_SHOULDER:      return g_cfg.reactiveShoulderLight ? 1 : 0;
        case RS_SKIP_KEY:      return g_cfg.skipPressAnyKey ? 1 : 0;
        case RS_GOGGLES:       return g_cfg.gogglesCustom ? 1 : 0;   // (CUSTOM / DEFAULT)
        case RS_GOGGLES_R: case RS_GOGGLES_G: case RS_GOGGLES_B:
            return (int)(g_cfg.gogglesLightColor >> (16 - 8 * (row - RS_GOGGLES_R)) & 0xFF);
        case RS_INDICATORS:    return ClampI(g_cfg.blacklistIndicators, 0, 2);
        case RS_DIALOG_FONT:   return ClampI(g_cfg.dialogFontSize - RS_FONT_MIN, 0, 80);
        case RS_VIDEO_FONT:    return ClampI(g_cfg.dialogVideoFontSize - RS_FONT_MIN, 0, 80);
        case RS_FOV:           return ClampI(g_cfg.fieldOfView, 70, 120);
        case RS_DOF_STRENGTH:  return ClampI((int)(g_cfg.aimingDofStrength * 10.0f + 0.5f), 1, 40);
        case RS_DOF_FOCUS:     return ClampI((int)(g_cfg.aimingDofFocusMs / 10.0f + 0.5f), 0, 100);
        case RS_DOF_FPP_MULT:  return ClampI((int)(g_cfg.dofFppMult * 10.0f + 0.5f), 1, 20);
        case RS_DOF_FP:        return g_cfg.dofFirstPerson ? 1 : 0;
        case RS_DOF_AIM:       return g_cfg.aimingDof ? 1 : 0;
        case RS_DOF_CAM:       return g_cfg.dofCameras ? 1 : 0;
        case RS_CARGO:         return g_cfg.disableCargoSway ? 1 : 0;
        case RS_OCEAN:         return g_cfg.ocean ? 1 : 0;
        case RS_FOOTPRINTS:    return ClampI(g_cfg.footprints, 0, 2);
        case RS_SHOT_KEY:      return ShotKeyIndex(g_cfg.screenshotKey);
        case RS_FISHEYE:       return g_cfg.disableFishEye ? 1 : 0;
        case RS_CC_EXPOSURE:   return g_cfg.ccExposure[g_rsCcView] + 20;   // (the view shown)
        case RS_CC_GAMMA:      return g_cfg.ccGamma[g_rsCcView] + 10;
        case RS_CC_CONTRAST:   return g_cfg.ccContrast[g_rsCcView];
        case RS_CC_SATURATION: return g_cfg.ccSaturation[g_rsCcView];
        case RS_CC_TEMPERATURE: return g_cfg.ccTemperature[g_rsCcView] + 100;
    }
    int comp;
    const int g = RsColorGroup(row, comp);
    if (g >= 0) {
        Config& c = g_cfg;
        return comp < 3 ? (int)(RsGroupColor(c, g) >> (16 - 8 * comp) & 255) : ClampI(RsGroupAlpha(c, g), 0, 255);
    }
    return 0;
}

// Defaults: Remaster.ini's (remaster_patch.py).
static int RsDefault(int row) {
    switch (row) {
        case RS_TEXT_LANG: case RS_AUDIO_LANG: return 0;
        case RS_PYRAMID:      return 1;
        case RS_REFLECTIONS:  return 2;   // (50 %)
        case RS_DIALOGS: case RS_VIDEO_DIALOGS: case RS_SHOULDER: return 1;
        case RS_SKIP_KEY: case RS_INDICATORS: case RS_GOGGLES: return 0;
        case RS_GOGGLES_R: case RS_GOGGLES_G: case RS_GOGGLES_B:   // (DEFAULT's: the game's green)
            return (int)(SUIT_OWN_COLOR >> (16 - 8 * (row - RS_GOGGLES_R)) & 0xFF);
        case RS_HIDE_SPEAKER: case RS_COMMS: case RS_ONLY_NATIVE: case RS_MINIMAL_HUD: return 0;
        case RS_INTERROGATIONS: case RS_BARKS: return 1;
        case RS_DIALOG_BOLD: case RS_VIDEO_BOLD: case RS_DIALOG_OUTLINE: case RS_VIDEO_OUTLINE: return 1;
        case RS_DIALOG_OL_R: case RS_DIALOG_OL_G: case RS_DIALOG_OL_B: return 0;   // (black)
        case RS_VIDEO_OL_R: case RS_VIDEO_OL_G: case RS_VIDEO_OL_B: return 0;
        case RS_DIALOG_OL_A: case RS_VIDEO_OL_A: return 255;
        case RS_DIALOG_R: case RS_DIALOG_G: case RS_DIALOG_B: case RS_DIALOG_A: return 255;   // (white)
        case RS_VIDEO_R: case RS_VIDEO_G: case RS_VIDEO_B: case RS_VIDEO_A: return 255;
        case RS_DIALOG_BG_R: case RS_DIALOG_BG_G: case RS_DIALOG_BG_B: case RS_DIALOG_BG_A: return 0;   // (none)
        case RS_VIDEO_BG_R: case RS_VIDEO_BG_G: case RS_VIDEO_BG_B: return 0;
        case RS_VIDEO_BG_A: return 128;
        case RS_DIALOG_FONT: case RS_VIDEO_FONT: return 38 - RS_FONT_MIN;
        case RS_FOV:          return 91;
        case RS_DOF_STRENGTH: return 10;
        case RS_DOF_FOCUS:    return 35;
        case RS_DOF_FPP_MULT: return 5;
        case RS_DOF_FP: case RS_DOF_AIM: case RS_DOF_CAM: return 1;
        case RS_CARGO: case RS_FISHEYE: return 0;
        case RS_OCEAN:        return 1;
        case RS_FOOTPRINTS:   return 2;   // (ON WITH HEAT)
        case RS_SHOT_KEY:     return SHOT_KEY_DEFAULT;
        case RS_CC_EXPOSURE:   return 20;
        case RS_CC_GAMMA:      return 10;
        case RS_CC_CONTRAST: case RS_CC_SATURATION: case RS_CC_TEMPERATURE: return 100;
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
    int comp;
    const int g = RsColorGroup(row, comp);
    if (g >= 0) {                                    // the group's colour and alpha (from all its rows)
        RsGroupFromRows(g_cfg, g, g_rsPending);
        char b[8];
        snprintf(b, sizeof b, "%06X", (unsigned)RsGroupColor(g_cfg, g));
        WritePrivateProfileStringA("Localization", RS_COLOR_KEY[g], b, g_iniPath);
        RsWriteInt("Localization", RS_ALPHA_KEY[g], RsGroupAlpha(g_cfg, g));
        Dialog_Release();
        return;
    }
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
        case RS_REFLECTIONS:                         // (reflections.inc: from the next drawn frame)
            RsWriteInt("Effects", "ReflectionQuality", RS_REFL_QUALITIES[v]);
            Refl_SetQuality(RS_REFL_QUALITIES[v]);
            break;
        case RS_OCEAN:                               // (ocean.inc: from the next drawn frame)
            g_cfg.ocean = v;
            RsWriteInt("Effects", "ImprovedOcean", v);
            break;
        case RS_FOOTPRINTS:                          // (footprints.inc: from the next step / frame)
            Footprints_Set(v);
            RsWriteInt("Effects", "Footprints", v);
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
        case RS_COMMS:
        case RS_INTERROGATIONS:
        case RS_BARKS:
        case RS_ONLY_NATIVE:
            RsWriteInt("Localization", row == RS_COMMS ? "DialogShowEchelonComms" : row == RS_INTERROGATIONS
                       ? "DialogShowInterrogations" : row == RS_BARKS ? "DialogShowBarks" : "DisplayOnlyNativeDialogs", v);
            RsDialogKinds();
            break;
        case RS_MINIMAL_HUD:
            g_cfg.dialogOnMinimalHud = v;
            RsWriteInt("Localization", "AllowInGameSubtitlesOnMinimalHud", v);
            break;
        case RS_DIALOG_BOLD:
        case RS_VIDEO_BOLD:
            (row == RS_VIDEO_BOLD ? g_cfg.dialogVideoBold : g_cfg.dialogBold) = v;
            RsWriteInt("Localization", row == RS_VIDEO_BOLD ? "DialogVideoBold" : "DialogBold", v);
            Dialog_Release();
            break;
        case RS_DIALOG_OUTLINE:
        case RS_VIDEO_OUTLINE: {
            const bool video = row == RS_VIDEO_OUTLINE;
            (video ? g_cfg.dialogVideoOutlinePx : g_cfg.dialogOutlinePx) = v;
            RsWriteInt("Localization", video ? "DialogVideoOutlinePixels" : "DialogOutlinePixels", v);
            Dialog_Release();
            break;
        }
        case RS_SHOULDER:
            g_cfg.reactiveShoulderLight = v;
            RsWriteInt("Gameplay", "EnableReactiveShoulderLight", v);
            if (v) { ApplyShoulderLightHooks(); ApplyGameExecHook(); }
            else Shoulder_Off();
            break;
        case RS_SKIP_KEY:                            // (gameplay.inc: from the next level loaded)
            g_cfg.skipPressAnyKey = v;
            RsWriteInt("Gameplay", "SkipPressAnyKeyToContinue", v);
            ApplySkipPressAnyKey();
            break;
        case RS_GOGGLES:                             // (shoulder_light.inc: from the next drawn frame)
        case RS_GOGGLES_R:
        case RS_GOGGLES_G:
        case RS_GOGGLES_B: {
            g_cfg.gogglesCustom = g_rsPending[RS_GOGGLES] ? 1 : 0;
            g_cfg.gogglesLightColor = g_cfg.gogglesCustom ? RsGogglesPending() : SUIT_OWN_COLOR;
            char b[8];
            snprintf(b, sizeof b, "%06X", (unsigned)g_cfg.gogglesLightColor);
            WritePrivateProfileStringA("Gameplay", "GogglesLightColor", g_cfg.gogglesCustom ? b : "Default", g_iniPath);
            ApplyShoulderLightHooks();
            break;
        }
        case RS_INDICATORS:
            g_cfg.blacklistIndicators = v;
            RsWriteInt("Gameplay", "BlacklistIndicators", v);
            ApplyShoulderLightHooks();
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
        case RS_DOF_FOCUS:                           // (dof.inc: from the next drawn frame)
            g_cfg.aimingDofFocusMs = v * 10.0f;
            RsWriteInt("Effects", "DepthOfFieldFocusTime", v * 10);
            break;
        case RS_DOF_FPP_MULT: {
            g_cfg.dofFppMult = v / 10.0f;
            char b[16];
            snprintf(b, sizeof b, "%.1f", g_cfg.dofFppMult);
            WritePrivateProfileStringA("Effects", "FPPDoFStrengthMultiplier", b, g_iniPath);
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
        case RS_SHOT_KEY:                            // (screenshot.inc: from the next key press)
            g_cfg.screenshotKey = kShotKeys[v].vk;
            WritePrivateProfileStringA("Gameplay", "ScreenshotModeKey", kShotKeys[v].name, g_iniPath);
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

// The COLOR CORRECTION page's rows: the shown view's values kept (the rows' now) / shown.
static void RsCcStore() {
    for (int k = 0; k < RS_CC_N; k++) g_rsCcPending[g_rsCcView][k] = g_rsPending[RS_CC_ROWS[k]];
}
static void RsCcLoad() {
    for (int k = 0; k < RS_CC_N; k++) g_rsPending[RS_CC_ROWS[k]] = g_rsCcPending[g_rsCcView][k];
}

// A view's value k (RS_CC_ROWS' order) as in effect / as its row shows it.
static int RsCcCurrent(int view, int k) {
    switch (k) {
        case 0:  return g_cfg.ccExposure[view] + 20;
        case 1:  return g_cfg.ccGamma[view] + 10;
        case 2:  return g_cfg.ccContrast[view];
        case 3:  return g_cfg.ccSaturation[view];
        default: return g_cfg.ccTemperature[view] + 100;
    }
}

// ... put in effect and written to Remaster.ini (color_correction.inc: from the next drawn frame).
static void RsCcApply(int view, int k, int v) {
    static const char* const kNames[RS_CC_N] = {"Exposure", "Gamma", "Contrast", "Saturation", "Temperature"};
    char key[64], b[16];
    snprintf(key, sizeof key, "%s%s", CC_VIEW_PREFIX[view], kNames[k]);
    switch (k) {
        case 0:  g_cfg.ccExposure[view] = v - 20;     snprintf(b, sizeof b, "%.1f", (v - 20) / 10.0f); break;
        case 1:  g_cfg.ccGamma[view] = v - 10;        snprintf(b, sizeof b, "%.1f", (v - 10) / 10.0f); break;
        case 2:  g_cfg.ccContrast[view] = v;          snprintf(b, sizeof b, "%d", v); break;
        case 3:  g_cfg.ccSaturation[view] = v;        snprintf(b, sizeof b, "%d", v); break;
        default: g_cfg.ccTemperature[view] = v - 100; snprintf(b, sizeof b, "%d", v - 100); break;
    }
    WritePrivateProfileStringA("ColorCorrection", key, b, g_iniPath);
}

static bool RsIsCcRow(int row) { return row >= RS_CC_EXPOSURE && row <= RS_CC_TEMPERATURE; }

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
    const RsRowDef& r = RS_ROWS[row];
    if (r.lkey && !r.lkey[0]) _snwprintf(label[row], 63, L"%hs", r.label);   // (not translated: R, G, B, A)
    else RsMenuText(r.lkey ? r.lkey : r.key + 2, r.label, label[row], 64);
    label[row][63] = 0;
    return label[row];
}

static void RsLangName(int i, wchar_t* out, int n) {
    if (!i) { RsMenuText("Default", "DEFAULT", out, n); return; }
    _snwprintf(out, n, L"%ls", RS_LANG_PLAIN[i]);
    out[n - 1] = 0;
}

// ---------------------------------------------------------------------------- the handlers
// One per page (RS_PAGE_N) and options controller; the rows' values being changed: one set.
struct RsHandler { void* menus; BYTE* obj[RS_PAGE_N]; };
static std::map<void*, RsHandler> g_rsHandlers;   // per options controller
static std::map<BYTE*, int> g_rsPageOf;           // handler -> its page
static DWORD g_rsVtbl[RS_SLOTS];
static DWORD g_rsBase[RS_SLOTS];
static DWORD g_rsCatchAll;

template <class T> static T& RsField(void* o, int off) { return *(T*)((BYTE*)o + off); }

static int RsPageOf(BYTE* h) {
    auto it = g_rsPageOf.find(h);
    return it == g_rsPageOf.end() ? -1 : it->second;
}

// The rows a page shows (the REMASTER page: none).
static bool RsRowOn(BYTE* h, int row) { return RS_ROWS[row].cat + 1 == RsPageOf(h); }

// Our handlers set up (with their pages), of every options controller.
template <class F> static void RsEachHandler(F f) {
    for (auto& c : g_rsHandlers)
        for (BYTE* o : c.second.obj)
            if (o && RsField<bool>(o, RS_H_INIT)) f(o);
}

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

static void RsButtonText(BYTE* child, const wchar_t* t) {
    if (BYTE* e = RsElement(child)) ((RsTextFn)VA(RS_FUNC_SET_LABEL))(e, t);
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
    if (row == RS_SHOT_KEY) { _snwprintf(out, n, L"%ls", kShotKeys[i].label); out[n - 1] = 0; return; }
    if (row == RS_GOGGLES) {
        if (i >= 2) RsMenuText(kSuitColors[i - 2].key, kSuitColors[i - 2].label, out, n);
        else if (i) RsMenuText("ColorCustom", "CUSTOM", out, n);
        else RsMenuText("Default", "DEFAULT", out, n);
        return;
    }
    if (row == RS_FOOTPRINTS) {   // OFF, ON, ON WITH HEAT (warm in thermal vision too)
        if (i == 2) RsMenuText("FootprintsHeat", "ON WITH HEAT", out, n);
        else _snwprintf(out, n, L"%ls", RsOnOff(i == 1));
        out[n - 1] = 0;
        return;
    }
    if (row == RS_INDICATORS) {
        if (i) RsMenuText(i == 1 ? "IndicatorsBlacklist" : "IndicatorsInverted", i == 1 ? "BLACKLIST" : "INVERTED", out, n);
        else _snwprintf(out, n, L"%ls", RsOnOff(false));
        out[n - 1] = 0;
        return;
    }
    if (row == RS_REFLECTIONS) {
        if (RS_REFL_QUALITIES[i]) _snwprintf(out, n, L"%d%%", RS_REFL_QUALITIES[i]);
        else _snwprintf(out, n, L"%ls", RsOnOff(false));
        out[n - 1] = 0;
        return;
    }
    RsLangName(i, out, n);
}

static void RsSliderText(int row, int v, wchar_t* out, int n) {
    if (row == RS_DOF_STRENGTH || row == RS_DOF_FPP_MULT) _snwprintf(out, n, L"%d.%d", v / 10, v % 10);
    else if (row == RS_DOF_FOCUS) _snwprintf(out, n, L"%d", v * 10);
    else if (row == RS_DIALOG_OUTLINE || row == RS_VIDEO_OUTLINE) _snwprintf(out, n, L"%d", v);
    else if (row == RS_CC_EXPOSURE || row == RS_CC_GAMMA) {
        const int x = v - (row == RS_CC_GAMMA ? 10 : 20);
        _snwprintf(out, n, L"%ls%d.%d", x < 0 ? L"-" : L"", abs(x) / 10, abs(x) % 10);
    }
    else if (row == RS_CC_TEMPERATURE) _snwprintf(out, n, L"%d", v - 100);
    else if (row == RS_CC_CONTRAST || row == RS_CC_SATURATION) _snwprintf(out, n, L"%d", v);
    else if (row == RS_FOV || RS_ROWS[row].kind == RS_CELL) _snwprintf(out, n, L"%d", v);
    else _snwprintf(out, n, L"%d", RS_FONT_MIN + v);
    out[n - 1] = 0;
}

// A key binding row waiting for its key (the cell: PRESS A KEY): its page's handler, its row (-1:
// none); the key that ended the last wait and when (its press also seen by the other input path:
// dropped there too).
static BYTE* g_rsCapH;
static int   g_rsCapRow = -1;
static int   g_rsCapEnd = -1;
static DWORD g_rsCapEndAt;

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
    if (r.kind == RS_HEADER) return;
    if (RsIsSlider(r.kind)) {
        if (BYTE* e = RsElement(RsChild(h, RsName("S_", r.key)))) ((RsSliderSetFn)VA(RS_FUNC_SLIDER_SET))(e, v);
        wchar_t t[16];
        RsSliderText(row, v, t, 16);
        RsText(RsChild(h, RsName("L_", r.key, "Value")), t);
        return;
    }
    wchar_t t[64];
    if (r.kind == RS_KEY && row == g_rsCapRow) RsMenuText("PressKey", "PRESS A KEY", t, 64);
    else RsItemText(row, v, t, 64);
    RsButtonText(RsChild(h, RsName("B_", r.key)), t);
    if (r.kind == RS_KEY) return;
    if (v < RsItemCount(row))
        if (BYTE* l = RsElement(RsChild(h, RsName("Lst_", r.key)))) ((RsListSelectFn)VA(RS_FUNC_LIST_SELECT))(l, v, 0, 0);
}

static void RsShowAll(BYTE* h) {
    for (int i = 0; i < RS_ROW_N; i++)
        if (RsRowOn(h, i)) RsShowRow(h, i);
}

static bool RsPendingDiffers() {
    for (int i = 0; i < RS_ROW_N; i++)
        if (!RsIsCcRow(i) && g_rsPending[i] != RsCurrent(i)) return true;
    RsCcStore();
    for (int v = 0; v < 4; v++)
        for (int k = 0; k < RS_CC_N; k++)
            if (g_rsCcPending[v][k] != RsCcCurrent(v, k)) return true;
    return false;
}

// Every page of ours modified or not as the rows now are (SAVE on any one saves them all).
static void RsSetModified() {
    const bool m = RsPendingDiffers();
    RsEachHandler([m](BYTE* o) { RsField<bool>(o, RS_H_MODIFIED) = m; });
}

static void RsCloseLists(BYTE* h) {
    for (int row = 0; row < RS_ROW_N; row++)
        if (RsRowOn(h, row) && RsIsList(RS_ROWS[row].kind)) {
            RsShow(RsChild(h, RsName("Lst_", RS_ROWS[row].key)), false);
            RsShow(RsChild(h, RsName("Slider_", RS_ROWS[row].key)), false);
        }
    RsShow(RsChild(h, "B_EmptyCatchAllButton"), false);
}

static void RsHandled(BYTE* h, bool handled) {
    if (BYTE* m = RsField<BYTE*>(h, RS_H_MENUS)) m[0x14] = handled ? 1 : 0;
}

static void RsFocus(BYTE* h, BYTE* child) {
    if (child) ((RsFocusFn)VA(RS_FUNC_SET_FOCUS))(RsField<void*>(h, RS_H_PAGE), child);
}

// The COLOR CORRECTION page's picture: its view's name (0..3: normal, night vision, thermal, EMF).
static const char* const RS_VIEW_KEYS[4] = {"ViewNormal", "ViewNight", "ViewThermal", "ViewEmf"};
static const char* const RS_VIEW_LABELS[4] = {"NORMAL", "NIGHT VISION", "THERMAL VISION", "EMF VISION"};

static void RsShowView(BYTE* h) {
    wchar_t t[64];
    RsMenuText(RS_VIEW_KEYS[g_rsCcView], RS_VIEW_LABELS[g_rsCcView], t, 64);
    RsText(RsChild(h, "L_RsViewName"), t);
}

static bool __fastcall RsOnEvent(BYTE* self, void*, BYTE* event) {
    const DWORD id = RsField<DWORD>(event, 4);
    if (g_rsCapRow >= 0) {                                          // anything else clicked: no key
        const int row = g_rsCapRow;
        BYTE* h = g_rsCapH;
        g_rsCapRow = -1;
        RsShowRow(h, row);
        if (h == self && id == MgCrc(RsName("B_", RS_ROWS[row].key).c_str())) {   // (its cell again)
            RsHandled(self, true);
            return true;
        }
    }
    if (id == MgCrc("B_RsViewPrev") || id == MgCrc("B_RsViewNext")) {   // the picture's view: its values
        RsCcStore();
        g_rsCcView = (g_rsCcView + (id == MgCrc("B_RsViewNext") ? 1 : 3)) % 4;
        RsCcLoad();
        RsShowView(self);
        for (int k = 0; k < RS_CC_N; k++)
            if (RsRowOn(self, RS_CC_ROWS[k])) RsShowRow(self, RS_CC_ROWS[k]);
        RsHandled(self, true);
        return true;
    }
    for (int row = 0; row < RS_ROW_N; row++) {
        if (!RsRowOn(self, row)) continue;
        const RsRowDef& r = RS_ROWS[row];
        if (r.kind == RS_CHECK && id == MgCrc(RsName("B_", r.key).c_str())) {
            if (BYTE* c = RsChild(self, RsName("B_", r.key))) {
                g_rsPending[row] = c[RS_C_CHECKED] ? 1 : 0;
                RsShowRow(self, row);
                RsSetModified();
            }
            RsHandled(self, true);
            return true;
        }
        if (RsIsSlider(r.kind) && id == MgCrc(RsName("S_", r.key).c_str())) {
            if (BYTE* e = RsElement(RsChild(self, RsName("S_", r.key)))) {
                const int v = ClampI((int)(RsField<float>(e, RS_SLIDER_VALUE) + 0.5f), r.rangeMin, r.rangeMax);
                if (v != g_rsPending[row]) {
                    g_rsPending[row] = v;
                    wchar_t t[16];
                    RsSliderText(row, v, t, 16);
                    RsText(RsChild(self, RsName("L_", r.key, "Value")), t);
                    if (row >= RS_GOGGLES_R && row <= RS_GOGGLES_B) {   // (the colour's list: CUSTOM / DEFAULT)
                        const int was = g_rsPending[RS_GOGGLES];
                        RsGogglesSync(row);
                        if (was != g_rsPending[RS_GOGGLES]) RsShowRow(self, RS_GOGGLES);
                    }
                    RsSetModified();
                }
            }
            RsHandled(self, false);
            return false;
        }
        if (r.kind == RS_KEY && id == MgCrc(RsName("B_", r.key).c_str())) {   // a key binding: wait for its key
            RsCloseLists(self);
            g_rsCapH = self;
            g_rsCapRow = row;
            RsShowRow(self, row);
            RsHandled(self, true);
            return true;
        }
        if (!RsIsList(r.kind)) continue;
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
                    if (RsGogglesSync(row))
                        for (int k = RS_GOGGLES_R; k <= RS_GOGGLES_B; k++) RsShowRow(self, k);
                    RsShowRow(self, row);
                    RsSetModified();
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

// Key hook: a key the menus have taken (context: the menus' input context; key: menu key, then
// the engine's key as a word at +4), before it goes to the page on top. The mouse wheel on our
// pages: not for the page (a slider under the mouse would move), unless a dropdown's list is open
// (the list's own).
// A key pressed (the engine's key) while a key binding row waits: one of the keys it can be (remaster.cpp
// kShotKeys) is its value (saved with SAVE), Esc / a mouse or pad button: no key, others: nothing;
// true: the key is taken (not for the menus or the game). Also the press that ended the wait, seen
// again (by the other input path).
static bool RsCaptureKey(int ik) {
    if (g_rsCapRow < 0) return ik == g_rsCapEnd && GetTickCount() - g_rsCapEndAt < 250;
    if (ik == RS_IK_WHEEL_UP || ik == RS_IK_WHEEL_DOWN) return true;
    const int i = ShotKeyFind(ik);
    const bool cancel = ik == VK_ESCAPE || ik == VK_LBUTTON || ik == VK_RBUTTON || ik == VK_MBUTTON ||
                        (ik >= 0xC4 && ik <= 0xEB);                   // (the pad's buttons and axes)
    if (i < 0 && !cancel) return true;
    const int row = g_rsCapRow;
    g_rsCapRow = -1;
    g_rsCapEnd = ik;
    g_rsCapEndAt = GetTickCount();
    if (i >= 0 && row == RS_SHOT_KEY) {
        g_rsPending[row] = i;
        RsSetModified();
    }
    RsShowRow(g_rsCapH, row);
    return true;
}

extern "C" void RsKeyConverted(void* context, BYTE* key) {
    if (!context || !key) return;
    const int engineKey = RsField<WORD>(key, 4);
    typedef BYTE* (__attribute__((thiscall)) *TopPageFn)(void*, int);
    BYTE* top = ((TopPageFn)VA(RS_FUNC_TOP_PAGE))(context, 0);
    BYTE* h = 0;
    RsEachHandler([&](BYTE* o) { if (RsField<BYTE*>(o, RS_H_PAGE) == top) h = o; });
    if (g_rsCapRow >= 0 && h != g_rsCapH) {                         // its page gone: no key
        const int row = g_rsCapRow;
        g_rsCapRow = -1;
        RsShowRow(g_rsCapH, row);
    }
    // no menu key, and no binding, which the press handler then drops
    static const DWORD s_noBinding[2] = {0, 0};
    if (h && RsCaptureKey(engineKey)) {
        RsField<int>(key, 0) = -1;
        RsField<const DWORD*>(key, 0x0C) = s_noBinding;
        return;
    }
    if (engineKey != RS_IK_WHEEL_UP && engineKey != RS_IK_WHEEL_DOWN) return;
    if (!h) return;
    for (int row = 0; row < RS_ROW_N; row++)
        if (RsRowOn(h, row) && RsIsList(RS_ROWS[row].kind) && RsShown(RsChild(h, RsName("Lst_", RS_ROWS[row].key))))
            return;
    RsField<int>(key, 0) = -1;
    RsField<const DWORD*>(key, 0x0C) = s_noBinding;
}

extern "C" DWORD g_rsKeyConvertFn;
DWORD g_rsKeyConvertFn;
extern "C" void H_RsKeyConvert();

// At the key press handler's "lea ecx,[esp+24h]; call ConvertKey" (thiscall, 2 args; ebx: the
// menus' input context).
asm(
    ".text\n"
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

// ---------------------------------------------------------------------------- subtitle preview
// The SUBTITLES > FONT and SUBTITLES > VIDEO FONT pages show a subtitle ("SPEAKER: Example text line",
// a video's without its speaker, in the text language: Remastered.<lang> PreviewSpeaker /
// PreviewText) drawn as dialog.inc draws
// them, with the page's settings as they are being changed (not yet saved): under its rows, at
// the size it has on the screen. The page is seen drawn (the draw hook below: its first child), and
// the preview is drawn right after its last child: over the page, under whatever the menus draw
// after it (a message box, the mouse cursor); if that was not seen, over the frame at its present
// (glow_fix.inc H_Present). Not while one of the page's dropdowns is open. Its texture is
// dialog.inc's (owner 3: the game's lines build theirs again).
// The COLOR CORRECTION page shows a picture of the game the same way, through the colour pass with
// its values as they are being set (color_correction.inc Cc_DrawPreview), right of its sliders; the
// GAMEPLAY page the goggles' three lights in the colour of its R, G, B rows, right of them.
static int RsCatIndex(const char* key) {
    for (int c = 0; c < RS_CAT_N; c++)
        if (!strcmp(RS_CATS[c].key, key)) return c;
    return -2;
}
static const int RS_CAT_SUB_FONT = RsCatIndex("RsCatSubtitleFont"), RS_CAT_VIDEO_FONT = RsCatIndex("RsCatVideoFont"),
                 RS_CAT_COLOR = RsCatIndex("RsCatColor"), RS_CAT_GAMEPLAY = RsCatIndex("RsCatGameplay");   // RS_CATS
extern "C" DWORD g_rsDrawElementFn, g_rsPreviewIds[4];
DWORD g_rsDrawElementFn, g_rsPreviewIds[4];       // P_RsCatSubtitleFont, P_RsCatVideoFont, P_RsCatColor, P_RsCatGameplay
static BYTE* g_rsPreviewPage;                       // one of them drawn this frame
static bool  g_rsPreviewDrawn;                      // its preview drawn this frame
static IDirect3DDevice9* g_rsDev;                   // the device presenting (the last frame's)
static float g_rsPageScale, g_rsPageOffset;         // the page's X on the screen as it was drawn (0: not known)

static void RsPreviewDraw(IDirect3DDevice9* d);

// Draw hook: a child of one of the pages is about to be drawn (container: the page).
extern "C" void RsBeforeDrawElement(BYTE* container, BYTE* element) {
    BYTE** kids = RsField<BYTE**>(container, 0x08);
    if (kids && element == kids[0]) {
        g_rsPreviewPage = container;
        // the game's: clip X = page X * scale - offset (2 / 640 and 1: stretched over the screen);
        // Enhanced SCCT points its drawers at its own (4:3 kept, in the middle), set for each page
        const BYTE mov = 0xA1, fsub[2] = {0xD8, 0x25};
        g_rsPageScale = 0.0f;
        if (Check(RS_SITE_PAGE_SCALE, &mov, 1) && Check(RS_SITE_PAGE_OFFSET, fsub, 2)) {
            const float* scale = *(const float**)(VA(RS_SITE_PAGE_SCALE) + 1);
            const float* offset = *(const float**)(VA(RS_SITE_PAGE_OFFSET) + 2);
            if (scale && offset && *scale > 0.0f && *scale < 1.0f && *offset > 0.0f && *offset < 2.0f) {
                g_rsPageScale = *scale;
                g_rsPageOffset = *offset;
            }
        }
    }
}

// ... and its last child has been drawn.
extern "C" void RsAfterPageDrawn(BYTE* container) {
    if (g_rsPreviewPage == container && !g_rsPreviewDrawn && g_rsDev) {
        g_rsPreviewDrawn = true;
        RsPreviewDraw(g_rsDev);
    }
}

extern "C" void H_RsDrawElement();
// At the page's draw loop's "mov ecx,[esi]; call DrawElement" (edi: the container, esi: the child's slot):
// the page's last child drawn here, then its preview, and back to the loop.
asm(
    ".text\n"
    ".globl _H_RsDrawElement\n"
    "_H_RsDrawElement:\n"
    "    movl 0x14(%edi), %eax\n"
    "    cmpl _g_rsPreviewIds, %eax\n"
    "    je 2f\n"
    "    cmpl _g_rsPreviewIds+4, %eax\n"
    "    je 2f\n"
    "    cmpl _g_rsPreviewIds+8, %eax\n"
    "    je 2f\n"
    "    cmpl _g_rsPreviewIds+12, %eax\n"
    "    jne 1f\n"
    "2:  pushl %ecx\n"
    "    pushl %ecx\n"
    "    pushl %edi\n"
    "    call _RsBeforeDrawElement\n"
    "    addl $8, %esp\n"
    "    popl %ecx\n"
    "    leal 4(%esi), %eax\n"            // (esi: the child's slot; the page's last child?)
    "    cmpl 0x0C(%edi), %eax\n"
    "    jne 1f\n"
    "    call *_g_rsDrawElementFn\n"      // drawn, then the preview over it
    "    pushl %edi\n"
    "    call _RsAfterPageDrawn\n"
    "    addl $4, %esp\n"
    "    ret\n"
    "1:  jmp *_g_rsDrawElementFn\n"
);

// The page's 640 x 480 on the screen (x = ox + page x * sx, y = oy + page y * sy): its height the
// screen's, its width as it was drawn (stretched over the screen, or 4:3 in the middle with Enhanced
// SCCT); not known: as large as it fits, in the middle.
static void RsPageToScreen(UINT sw, UINT sh, float& sx, float& sy, float& ox, float& oy) {
    if (g_rsPageScale > 0.0f) {
        sx = g_rsPageScale * (float)sw / 2.0f;
        ox = (1.0f - g_rsPageOffset) * (float)sw / 2.0f;
        sy = (float)sh / 480.0f;
        oy = 0.0f;
        return;
    }
    sx = sy = (float)sw / 640.0f < (float)sh / 480.0f ? (float)sw / 640.0f : (float)sh / 480.0f;
    ox = ((float)sw - 640.0f * sx) / 2.0f;
    oy = ((float)sh - 480.0f * sy) / 2.0f;
}

// The COLOR CORRECTION page's picture (settings_menu.h RsPictureRect) in the view its arrows chose,
// with that view's values. Kept 16 : 9 on a stretched page, in the middle of its room.
static void RsColorPreview(IDirect3DDevice9* d, BYTE* h) {
    int top, bottom;
    if (!RsPictureRect(RsPageOf(h) - 1, top, bottom)) return;
    UINT sw = 0, sh = 0;
    if (!DlgBackSize(d, &sw, &sh)) return;
    float sx, sy, ox, oy;
    RsPageToScreen(sw, sh, sx, sy, ox, oy);
    const float k = sx < sy ? sx : sy;
    const float cx = ox + (RS_PIC_L + RS_PIC_R) / 2.0f * sx, cy = oy + (top + bottom) / 2.0f * sy;
    const float hw = (RS_PIC_R - RS_PIC_L) / 2.0f * k, hh = (bottom - top) / 2.0f * k;
    static int s_shown = -1;                        // (its name on the page: when the view changed)
    if (s_shown != g_rsCcView) { s_shown = g_rsCcView; RsShowView(h); }
    Cc_DrawPreview(d, sw, sh, g_rsCcView, cx - hw, cy - hh, cx + hw, cy + hh, g_rsPending[RS_CC_EXPOSURE] - 20,
                   g_rsPending[RS_CC_GAMMA] - 10, g_rsPending[RS_CC_CONTRAST], g_rsPending[RS_CC_SATURATION],
                   g_rsPending[RS_CC_TEMPERATURE] - 100);
}

// The GAMEPLAY page's goggle lights: the trifocal goggles' three lenses (one above two) lit in the
// colour of its R, G, B rows as they are being set (DEFAULT: the game's green), as our suit
// light shaders draw them (shoulder_light.inc: the colour, white in the lenses' cores), with their
// glow, added onto the page right of the rows (columns 2 and 3 of their grid).
static const char* const HLSL_GOGGLES_PREVIEW =
    // c0.rgb = the colour, c0.w = the picture's width / height
    "float Lens(float2 p, float2 c, float r) { float d = length(p - c) / r; return saturate(1.0 - d * d); }\n"
    "float Glow(float2 p, float2 c, float r) { float d = length(p - c) / r; return exp(-d * d) * 0.35; }\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float2 p = (uv - 0.5) * float2(c0.w, 1.0);\n"
    "  float2 a = float2(0.0, -0.2), b = float2(-0.27, 0.17), e = float2(0.27, 0.17);\n"
    "  float i = max(Lens(p, a, 0.13), max(Lens(p, b, 0.16), Lens(p, e, 0.16)));\n"
    "  float g = Glow(p, a, 0.3) + Glow(p, b, 0.36) + Glow(p, e, 0.36);\n"
    "  float peak = max(c0.r, max(c0.g, c0.b)), white = i * i * 0.4;\n"
    "  return float4(c0.rgb * (i - white + g) + white * peak, 1.0);\n"
    "}\n";

static void RsGogglesPreview(IDirect3DDevice9* d) {
    static IDirect3DDevice9* s_dev;
    static IDirect3DPixelShader9* s_ps;
    UINT sw = 0, sh = 0;
    if (!d || g_internal || !DlgBackSize(d, &sw, &sh) || !Common_Ensure(d)) return;
    if (s_dev != d) { s_dev = d; s_ps = 0; }          // (a new device: the old one is gone with its shader)
    g_internal = true;
    if (!s_ps && !MakePS(d, HLSL_GOGGLES_PREVIEW, &s_ps)) { g_internal = false; return; }
    float sx, sy, ox, oy;
    RsPageToScreen(sw, sh, sx, sy, ox, oy);
    const float top = RsRowTop(RS_GOGGLES_R) - 2.0f, bottom = RsRowTop(RS_GOGGLES_B) + 22.0f;
    const float left = (float)(RS_GOGGLES_X + RS_CELL_W + RS_GOGGLES_GAP);   // (settings_menu.h: right of the cells)
    const float x0 = ox + left * sx, x1 = ox + (left + RS_GOGGLES_PIC_W) * sx;
    const float y0 = oy + top * sy, y1 = oy + bottom * sy;
    const DWORD rgb = RsGogglesPending();
    const float c[4] = {(rgb >> 16 & 255) / 255.0f, (rgb >> 8 & 255) / 255.0f, (rgb & 255) / 255.0f,
                        (x1 - x0) / (y1 - y0)};
    IDirect3DSurface9* ds = 0;
    d->GetDepthStencilSurface(&ds);
    g_b.sb->Capture();
    SetCommonState(d);
    D3DVIEWPORT9 vp = {0, 0, sw, sh, 0.0f, 1.0f};
    d->SetViewport(&vp);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);   // (added onto the page)
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    d->SetPixelShader(s_ps);
    d->SetPixelShaderConstantF(0, c, 1);
    const float cx0 = (x0 - 0.5f) / sw * 2.0f - 1.0f, cx1 = (x1 - 0.5f) / sw * 2.0f - 1.0f;
    const float cy0 = 1.0f - (y0 - 0.5f) / sh * 2.0f, cy1 = 1.0f - (y1 - 0.5f) / sh * 2.0f;
    Vtx v[4] = {{cx0, cy0, 0, 1, 0, 0}, {cx1, cy0, 0, 1, 1, 0}, {cx0, cy1, 0, 1, 0, 1}, {cx1, cy1, 0, 1, 1, 1}};
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vtx));
    o_SetDepthStencilSurface(d, ds);
    if (ds) ds->Release();
    g_b.sb->Apply();
    g_internal = false;
}

// The frame's present: the preview drawn now if the cursor's drawing did not (no cursor shown).
static void RsPreview_OnPresent(IDirect3DDevice9* d) {
    g_rsDev = d;
    if (g_rsPreviewPage && !g_rsPreviewDrawn) RsPreviewDraw(d);
    static bool s_colorShown;                       // (the COLOR CORRECTION page opened: its normal view)
    const bool color = g_rsPreviewPage && RsField<DWORD>(g_rsPreviewPage, 0x14) == g_rsPreviewIds[2];
    if (!color && s_colorShown && g_rsCcView) { RsCcStore(); g_rsCcView = 0; RsCcLoad(); }
    s_colorShown = color;
    g_rsPreviewPage = 0;
    g_rsPreviewDrawn = false;
}

static void RsPreviewDraw(IDirect3DDevice9* d) {
    BYTE* page = g_rsPreviewPage;
    if (!page || !d) return;
    BYTE* h = 0;
    RsEachHandler([&](BYTE* o) { if (RsField<BYTE*>(o, RS_H_PAGE) == page) h = o; });
    if (!h) return;
    const int cat = RsPageOf(h) - 1;
    if (cat == RS_CAT_COLOR) { RsColorPreview(d, h); return; }
    if (cat == RS_CAT_GAMEPLAY) {                 // (not over the colour's open dropdown: it opens over the picture)
        if (!RsShown(RsChild(h, RsName("Lst_", RS_ROWS[RS_GOGGLES].key)))) RsGogglesPreview(d);
        return;
    }
    const bool video = cat == RS_CAT_VIDEO_FONT;
    if (cat != RS_CAT_SUB_FONT && !video) return;
    for (int row = 0; row < RS_ROW_N; row++)
        if (RsRowOn(h, row) && RsIsList(RS_ROWS[row].kind) && RsShown(RsChild(h, RsName("Lst_", RS_ROWS[row].key))))
            return;
    int roomTop, roomBottom;                          // (settings_menu.h: under the rows, in the panel)
    RsPreviewRoom(cat, roomTop, roomBottom);
    UINT sw = 0, sh = 0;
    if (!DlgBackSize(d, &sw, &sh)) return;

    // the settings as the page has them
    Config c = g_cfg;
    for (int g = 0; g < RS_COLOR_GROUPS; g++) RsGroupFromRows(c, g, g_rsPending);
    if (video) {
        c.dialogVideoFontSize = RS_FONT_MIN + g_rsPending[RS_VIDEO_FONT];
        c.dialogVideoBold = g_rsPending[RS_VIDEO_BOLD];
        c.dialogVideoOutlinePx = g_rsPending[RS_VIDEO_OUTLINE];
    } else {
        c.dialogFontSize = RS_FONT_MIN + g_rsPending[RS_DIALOG_FONT];
        c.dialogBold = g_rsPending[RS_DIALOG_BOLD];
        c.dialogOutlinePx = g_rsPending[RS_DIALOG_OUTLINE];
        c.hideSpeakerName = g_rsPending[RS_HIDE_SPEAKER];
    }
    // the line: in-game, its speaker apart (put before it as the game's lines have theirs); a video's:
    // no speaker
    wchar_t speaker[64], full[256];
    const wchar_t* s = LoKeyText("PreviewSpeaker");
    const wchar_t* t = LoKeyText("PreviewText");
    _snwprintf(speaker, 63, L"%ls", s ? s : L"SPEAKER");
    speaker[63] = 0;
    _snwprintf(full, 255, L"%ls", t ? t : L"Example text line");
    full[255] = 0;

    // built again only when something it shows changed
    static Config s_cfg;
    static wchar_t s_full[256];
    static UINT s_sw, s_sh;
    static int s_video = -1;
    if (!g_dlgTex || g_dlgDev != d || g_dlgTexOwner != 3 || s_video != (int)video || s_sw != sw || s_sh != sh ||
        memcmp(&s_cfg, &c, sizeof c) || wcscmp(s_full, full)) {
        const Config saved = g_cfg;
        g_cfg = c;
        const int ok = BuildDialogBitmap(d, full, video ? 0 : speaker, 0, sw, sh, video);
        g_cfg = saved;
        if (!ok) return;
        g_dlgTexOwner = 3;
        s_cfg = c;
        wcscpy(s_full, full);
        s_sw = sw; s_sh = sh;
        s_video = video;
    }
    // in the middle of its room under the page's rows (the page as it is on the screen)
    float sx, sy, ox, oy;
    RsPageToScreen(sw, sh, sx, sy, ox, oy);
    const int top = (int)(oy + roomTop * sy);
    int y = (int)(oy + (roomTop + roomBottom) / 2.0f * sy) - (int)g_dlgTexH / 2;
    if (y < top) y = top;
    DrawDialogQuad(d, sw, sh, (int)(ox + 319.5f * sx), y);
}

static bool __fastcall RsBind(BYTE* self, void*) {
    void* pkg = RsField<void*>(self, RS_H_PACKAGE);
    const int page = RsPageOf(self);
    RsField<void*>(self, RS_H_PAGE) =
        pkg && page >= 0 ? ((RsFindFn)VA(RS_FUNC_FIND_AREA))(pkg, MgCrc(RsPageName(page).c_str())) : 0;
    return RsField<void*>(self, RS_H_PAGE) != 0;
}

static bool __fastcall RsUninitialise(BYTE* self, void*) {
    ((RsCtrlFn)g_rsBase[RS_SLOT_UNINITIALISE])(self);
    RsField<bool>(self, RS_H_INIT) = false;
    return true;
}

static void __fastcall RsLocalize(BYTE* self, void*);
static void RsRelabelLists(BYTE* h);

// Every changed row put in effect and written (SAVE on any of our pages).
static void __fastcall RsApply(BYTE* self, void*) {
    g_rsApplyH = self;
    int n = 0;
    const bool text = g_rsPending[RS_TEXT_LANG] != RsCurrent(RS_TEXT_LANG);
    for (int i = 0; i < RS_ROW_N; i++)
        if (!RsIsCcRow(i) && g_rsPending[i] != RsCurrent(i)) { RsApplyRow(i, g_rsPending[i]); n++; }
    RsCcStore();                                                 // (the COLOR CORRECTION page: every view)
    for (int v = 0; v < 4; v++)
        for (int k = 0; k < RS_CC_N; k++)
            if (g_rsCcPending[v][k] != RsCcCurrent(v, k)) { RsCcApply(v, k, g_rsCcPending[v][k]); n++; }
    if (text)                                                    // our pages in the new language at once
        RsEachHandler([](BYTE* o) { RsLocalize(o, 0); RsRelabelLists(o); RsShowAll(o); });
    if (n) RLog("settings page: %d setting(s) saved", n);
    RsEachHandler([](BYTE* o) { RsField<bool>(o, RS_H_MODIFIED) = false; });
}

// Every page's rows as they are in effect.
static void RsRefreshAll() {
    g_rsCapRow = -1;
    for (int i = 0; i < RS_ROW_N; i++) g_rsPending[i] = RsCurrent(i);
    for (int v = 0; v < 4; v++)
        for (int k = 0; k < RS_CC_N; k++) g_rsCcPending[v][k] = RsCcCurrent(v, k);
    RsEachHandler([](BYTE* o) {
        RsCloseLists(o);
        RsShowAll(o);
        RsField<bool>(o, RS_H_MODIFIED) = false;
    });
}

static void __fastcall RsRefresh(BYTE*, void*) { RsRefreshAll(); }

// DEFAULT: the page's rows at their defaults.
static void __fastcall RsDefaults(BYTE* self, void*) {
    g_rsCapRow = -1;
    for (int i = 0; i < RS_ROW_N; i++)
        if (RsRowOn(self, i)) g_rsPending[i] = RsDefault(i);
    if (RsRowOn(self, RS_CC_EXPOSURE))                           // (the COLOR CORRECTION page: every view)
        for (int v = 0; v < 4; v++)
            for (int k = 0; k < RS_CC_N; k++) g_rsCcPending[v][k] = RsDefault(RS_CC_ROWS[k]);
    RsEachHandler([](BYTE* o) { RsCloseLists(o); RsShowAll(o); });
    RsSetModified();
}

// A category's name in the text language (a sub-category's after its parent's: SUBTITLES > FONT).
static void RsCatText(int c, wchar_t* out, int n) {
    const RsCatDef& d = RS_CATS[c];
    if (d.parent < 0) { RsMenuText(d.key + 2, d.label, out, n); return; }
    RsCatText(d.parent, out, n);
    const size_t len = wcslen(out);
    if ((int)len + 3 < n) {
        wcscpy(out + len, L" > ");
        RsMenuText(d.bkey, d.blabel, out + len + 3, n - (int)len - 3);
    }
}

static void __fastcall RsLocalize(BYTE* self, void*) {
    ((RsCtrlVoidFn)g_rsBase[RS_SLOT_LOCALIZE])(self);
    const int page = RsPageOf(self);
    if (page < 0) return;
    wchar_t t[64];
    for (int c = 0; c < RS_CAT_N; c++) {                         // the buttons of the categories under it
        if (RS_CATS[c].parent != page - 1) continue;
        if (page) RsMenuText(RS_CATS[c].bkey, RS_CATS[c].blabel, t, 64);
        else RsMenuText(RS_CATS[c].key + 2, RS_CATS[c].label, t, 64);
        RsButtonText(RsChild(self, RsName("B_", RS_CATS[c].key)), t);
    }
    if (!page) {                                                 // the version, above the panel
        RsMenuText("Version", "VERSION", t, 48);
        const size_t n = wcslen(t);
        _snwprintf(t + n, 64 - n, L" %hs", REMASTER_VERSION);
        t[63] = 0;
        RsText(RsChild(self, "L_RsVersion"), t);
    }
    if (page) {                                                  // the category's name above the panel, BACK
        RsCatText(page - 1, t, 64);
        RsText(RsChild(self, "L_RsPageName"), t);
        RsMenuText("Back", "BACK", t, 64);
        RsButtonText(RsChild(self, "B_RsBack"), t);
    }
    for (int i = 0; i < RS_ROW_N; i++)
        if (RsRowOn(self, i)) RsText(RsChild(self, RsName("L_", RS_ROWS[i].key)), RsLabel(i));
    RsShowView(self);                                            // (the COLOR CORRECTION page's)
}

// The lists' items (once: a list keeps them while the options are loaded).
static void RsFillLists(BYTE* h) {
    for (int row = 0; row < RS_ROW_N; row++) {
        const RsRowDef& r = RS_ROWS[row];
        if (!RsRowOn(h, row) || !RsIsList(r.kind)) continue;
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
        if (!RsRowOn(h, row) || !RsIsList(RS_ROWS[row].kind)) continue;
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

// The kinds (vtables) of our rows' elements: a text, a dropdown button, a list (ui_reload.inc
// takes the menus' elements of these kinds as ours); 0: none of that kind set up.
static void RsElementKinds(DWORD& textVt, DWORD& buttonVt, DWORD& listVt) {
    textVt = buttonVt = listVt = 0;
    RsEachHandler([&](BYTE* o) {
        for (int row = 0; row < RS_ROW_N; row++) {
            if (!RsRowOn(o, row)) continue;
            const RsRowDef& r = RS_ROWS[row];
            if (BYTE* e = RsElement(RsChild(o, RsName("L_", r.key)))) textVt = *(DWORD*)e;
            if (!RsIsList(r.kind)) continue;
            if (BYTE* e = RsElement(RsChild(o, RsName("B_", r.key)))) buttonVt = *(DWORD*)e;
            if (BYTE* e = RsElement(RsChild(o, RsName("Lst_", r.key)))) listVt = *(DWORD*)e;
        }
    });
}

static BYTE* RsCreate(void* menus, int page) {
    void** malloc = *(void***)VA(RS_GMALLOC);
    if (!malloc) return 0;
    BYTE* mem = (BYTE*)((RsMallocFn)(*(DWORD**)malloc)[0])(malloc, 0x80, L"Menus");
    if (!mem) return 0;
    memset(mem, 0, 0x80);
    ((RsCtorFn)VA(RS_FUNC_SETTINGS_CTOR))(mem, menus);
    *(DWORD**)mem = g_rsVtbl;
    g_rsPageOf[mem] = page;
    return mem;
}

// The options were loaded: our handlers for our pages (when the menu has them).
static void RsInitialise(void* controller) {
    void* menus = RsField<void*>(controller, 0);
    if (!menus) return;
    void* pkg = ((RsGetPackageFn)(*(DWORD**)menus)[0x34 / 4])(menus, "options_PC");
    if (!pkg || !((RsFindFn)VA(RS_FUNC_FIND_AREA))(pkg, MgCrc("P_RemasteredSettings"))) {
        static int s_told;
        if (pkg && !g_rsMenuPath[0] && !s_told++) {   // (the menu file never came past the remaster's hooks)
            char owners[512];
            FileHookOwners(owners, sizeof owners);
            RLog("settings page: the options menu was read without the remaster seeing it, no REMASTER tab (%s)",
                 owners[0] ? owners : "its file hooks in place");
        }
        return;
    }
    RsHandler& h = g_rsHandlers[controller];
    if (h.menus != menus) {
        h.menus = menus;
        for (int p = 0; p < RS_PAGE_N; p++) h.obj[p] = 0;
    }
    int ok = 0;
    for (int p = 0; p < RS_PAGE_N; p++) {
        if (!h.obj[p]) h.obj[p] = RsCreate(menus, p);
        if (!h.obj[p]) { RLog("settings page: no memory for its handler"); continue; }
        const bool in = ((RsInitFn)g_rsVtbl[RS_SLOT_INITIALISE])(h.obj[p], pkg);
        RsField<bool>(h.obj[p], RS_H_INIT) = in;
        if (in) { RsFillLists(h.obj[p]); ok++; }
        else RLog("settings page: %s NOT initialised", RsPageName(p).c_str());
    }
    RsRefreshAll();
    static int s_logged;
    if (!s_logged++) RLog("settings page: REMASTER pages ready (%d of %d)", ok, RS_PAGE_N);
}

static RsHandler* RsOurs(void* controller) {
    auto it = g_rsHandlers.find(controller);
    return it == g_rsHandlers.end() ? 0 : &it->second;
}

static bool __fastcall H_RsLoadOptions(void* controller, void*) {
    const bool was = RsField<bool>(controller, 0x18);
    const bool loaded = ((RsCtrlFn)VA(RS_FUNC_LOAD_OPTIONS))(controller);
    if (loaded && !was) RsInitialise(controller);
    return loaded;
}

static bool __fastcall H_RsUnloadOptions(void* controller, void*) {
    if (RsHandler* h = RsOurs(controller))
        for (BYTE* o : h->obj)
            if (o && RsField<bool>(o, RS_H_INIT)) RsUninitialise(o, 0);
    return ((RsCtrlFn)VA(RS_FUNC_UNLOAD_OPTIONS))(controller);
}

static void __fastcall H_RsRefreshAll(void* controller, void*) {
    ((RsCtrlVoidFn)VA(RS_FUNC_REFRESH_ALL))(controller);
    if (RsOurs(controller)) RsRefreshAll();
}

// One of ours modified: all are (one set of values); saved once.
static BYTE* RsModified(void* controller) {
    if (RsHandler* h = RsOurs(controller))
        for (BYTE* o : h->obj)
            if (o && RsField<bool>(o, RS_H_INIT) && RsField<bool>(o, RS_H_MODIFIED)) return o;
    return 0;
}

static void __fastcall H_RsSaveAll(void* controller, void*) {
    ((RsCtrlVoidFn)VA(RS_FUNC_SAVE_ALL))(controller);
    if (BYTE* o = RsModified(controller)) RsApply(o, 0);
}

static bool __fastcall H_RsAnyModified(void* controller, void*) {
    if (((RsCtrlFn)VA(RS_FUNC_ANY_MODIFIED))(controller)) return true;
    return RsModified(controller) != 0;
}

static void ApplySettingsPage() {
    const BYTE call[1] = {0xE8}, jmp[1] = {0xE9};
    if (!g_cfg.enhanced)                         // (stock: the menu loader asked for our .mgm)
        for (int k = 0; k < 2; k++)
            if (!Check(RS_FUNC_LOAD_PACKAGE, RS_LOAD_PACKAGE_BYTES, sizeof RS_LOAD_PACKAGE_BYTES) ||
                !Check(RS_SITE_LOAD_PACKAGE[k], call, 1) || Rel32Target(RS_SITE_LOAD_PACKAGE[k]) != VA(RS_FUNC_LOAD_PACKAGE)) {
                RLog("settings page: menu loader not matching, no REMASTER page");
                return;
            }
    for (int k = 0; k < 2; k++)
        if (!Check(RS_SITE_LOAD_OPTIONS[k], call, 1) || Rel32Target(RS_SITE_LOAD_OPTIONS[k]) != VA(RS_FUNC_LOAD_OPTIONS) ||
            !Check(RS_SITE_UNLOAD_OPTIONS[k], call, 1) || Rel32Target(RS_SITE_UNLOAD_OPTIONS[k]) != VA(RS_FUNC_UNLOAD_OPTIONS) ||
            !Check(RS_SITE_REFRESH_ALL[k], call, 1) || Rel32Target(RS_SITE_REFRESH_ALL[k]) != VA(RS_FUNC_REFRESH_ALL) ||
            !Check(RS_SITE_SAVE_ALL[k], call, 1) || Rel32Target(RS_SITE_SAVE_ALL[k]) != VA(RS_FUNC_SAVE_ALL) ||
            !Check(RS_SITE_ANY_MODIFIED[k], jmp, 1) || Rel32Target(RS_SITE_ANY_MODIFIED[k]) != VA(RS_FUNC_ANY_MODIFIED)) {
            RLog("settings page: options controller calls not matching, no REMASTER page");
            return;
        }
    const BYTE drawCall[3] = {0x8B, 0x0E, 0xE8}, keyCall[5] = {0x8D, 0x4C, 0x24, 0x24, 0xE8};
    if (!Check(RS_SITE_DRAW_ELEMENT - 2, drawCall, 3) || Rel32Target(RS_SITE_DRAW_ELEMENT) != VA(RS_FUNC_DRAW_ELEMENT) ||
        !Check(RS_SITE_KEY_CONVERT - 4, keyCall, 5) || Rel32Target(RS_SITE_KEY_CONVERT) != VA(RS_FUNC_KEY_CONVERT)) {
        RLog("settings page: menu draw / key calls not matching, no REMASTER page");
        return;
    }
    const BYTE ctor[1] = {0x8B};
    if (!Check(RS_FUNC_SETTINGS_CTOR, ctor, 1) || *(BYTE*)VA(RS_FUNC_SETTINGS_CTOR + 13) != 0xC7) {
        RLog("settings page: settings handler not matching, no REMASTER page");
        return;
    }
    const DWORD* base = *(const DWORD**)VA(RS_FUNC_SETTINGS_CTOR + 15);
    memcpy(g_rsBase, base, sizeof g_rsBase);
    for (int s : {RS_SLOT_BIND, RS_SLOT_APPLY, RS_SLOT_REFRESH, RS_SLOT_DEFAULTS})
        if (g_rsBase[s] != VA(RS_FUNC_PURECALL)) {
            RLog("settings page: settings handler slot %d not abstract, no REMASTER page", s);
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
    g_rsKeyConvertFn = VA(RS_FUNC_KEY_CONVERT);
    PatchRel32(RS_SITE_KEY_CONVERT, 0xE8, (void*)H_RsKeyConvert);
    g_rsPreviewIds[0] = MgCrc(RsPageName(1 + RS_CAT_SUB_FONT).c_str());
    g_rsPreviewIds[1] = MgCrc(RsPageName(1 + RS_CAT_VIDEO_FONT).c_str());
    g_rsPreviewIds[2] = MgCrc(RsPageName(1 + RS_CAT_COLOR).c_str());
    g_rsPreviewIds[3] = MgCrc(RsPageName(1 + RS_CAT_GAMEPLAY).c_str());
    g_rsDrawElementFn = VA(RS_FUNC_DRAW_ELEMENT);
    PatchRel32(RS_SITE_DRAW_ELEMENT, 0xE8, (void*)H_RsDrawElement);
    for (int k = 0; k < 2; k++) {
        PatchRel32(RS_SITE_LOAD_OPTIONS[k], 0xE8, (void*)H_RsLoadOptions);
        PatchRel32(RS_SITE_UNLOAD_OPTIONS[k], 0xE8, (void*)H_RsUnloadOptions);
        PatchRel32(RS_SITE_REFRESH_ALL[k], 0xE8, (void*)H_RsRefreshAll);
        PatchRel32(RS_SITE_SAVE_ALL[k], 0xE8, (void*)H_RsSaveAll);
        PatchRel32(RS_SITE_ANY_MODIFIED[k], 0xE9, (void*)H_RsAnyModified);
        if (!g_cfg.enhanced) PatchRel32(RS_SITE_LOAD_PACKAGE[k], 0xE8, (void*)H_RsLoadPackage);
    }
    g_rsReady = 1;
}
