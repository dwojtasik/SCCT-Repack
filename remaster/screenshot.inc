// ------------------------------------------------------------------------------------------------
// screenshot.inc - [Gameplay] EnableScreenshotMode: a photo mode on its key (ScreenshotModeKey, F2).
//
// Its key in a level (the 3D view drawn, no menu up, the OPSAT closed, the game not paused, Sam alive,
// not looking through a sniper scope and in no full-screen interaction: a lock, a keypad, a
// computer, the optic cable...) freezes the game and puts a free camera and a small settings panel
// on screen; Esc (or the key) goes back to the game.
//
// Freezing: the player controller's PauseGame(true) (the script event the pause and OPSAT menus
// call, 0x10BC3170) and, while the mode is on, the level ticked for its viewports only (gameplay.inc
// LevelTick_C: LEVELTICK_ViewportsOnly), so nothing in the world moves. The game is drawn as ever.
// What the drawing itself picks at random (flickering lights) does so from the C runtime's rand()
// (0x10F31B61, its seed in the thread's data at +14h, 0x10F38168 _getptd): the seed is put back to
// the one at the start after every frame, so each frame draws them alike.
//
// Input: every key, mouse button and mouse move of the game's viewport goes through its
// CauseInputEvent (UWindowsViewport vtable slot 78h: the keyboard from the window's messages, the
// mouse from DirectInput); while the mode is on all of it is taken here and nothing reaches the
// game (no pause menu, no quick save / load, no action). A key pressed in the mode has its release
// taken too, after the mode has ended.
//
// The camera: the view the game builds (eventPlayerCalcView, first_person.inc H_FpCalcView sites
// 0 / 1: the drawn view and the sound listener) and every scene node built from the player's view
// (H_FpSceneNode, sites 3-7: location, rotation, field of view) are given the free camera's. It
// starts at the game's view and field of view (the controller's FovAngle with [Camera] FieldOfView);
// the focal length shown is the picture's on the screen (Enhanced SCCT's wide screen widening counted).
// Started in first person, Sam's head stays hidden till the camera has left it, then it is drawn.
//
// The goggles' fish-eye warp: switched as the REMASTERED tab's NO FISH-EYE VISION does (settings_page.inc
// RsSetFishEye), from that setting at the start; the setting is put back at the end (Remaster.ini kept).
//
// Vision modes: the controller's RendMap set at every drawn view (normal, night vision, thermal,
// EMF; the game's own put back at the end), from the panel or from the keys the game binds to its
// vision modes in SplinterCell3User.ini (SwitchHeadset -1 / 1 / 0: night vision / thermal / EMF).
//
// The picture: the 3D scene is copied at its end (dof.inc H_DofScene, after the depth of field),
// before the HUD, the menus and the subtitles are drawn; at the present the copy is drawn over the
// whole frame through the colour pass (exposure / ISO, white balance, contrast, saturation,
// filters, vignette, grain, digital zoom), then the panel. A screenshot is that colour pass drawn
// into a texture of its own (no panel), read back and written as a PNG by a thread of its own
// (Windows Imaging Component) into System\Screenshots.
//
// Depth of field: dof.inc's blur, focused on the point picked (a click on the picture, or the
// middle), its circle of confusion and radius from the aperture and the focal length.
//
// The panel: drawn with a font atlas of its own (GDI, the text language's characters), the same
// size on the screen at any resolution, 75% opaque; it opens at the bottom right and can be dragged
// by its title or its help (its place kept as a part of the screen). Its texts: Remastered.<lang>
// [Screenshot].
// ------------------------------------------------------------------------------------------------

#include <wincodec.h>

static const DWORD SH_VP_VTBL_INPUT = 0x11130148;   // UWindowsViewport vtable +78h: CauseInputEvent
static const DWORD SH_FUNC_INPUT    = 0x10CC28B0;   // thiscall(key, action, delta) ret 0Ch
static const DWORD SH_FUNC_PAUSE    = 0x10BC3170;   // EPlayerController eventPauseGame: thiscall(bool) ret 4
static const DWORD SH_FUNC_PAUSED   = 0x10BC31C0;   // ... eventIsGamePaused: thiscall() -> bool
static const int   SH_CTRL_FOV      = 0x2BC;        // PlayerController.FovAngle (the view's field of view)
static const DWORD SH_FUNC_RAND     = 0x10F31B61;   // rand(): call _getptd, then its seed at +14h
static const DWORD SH_FUNC_GETPTD   = 0x10F38168;   // _getptd: cdecl() -> the thread's C runtime data
static const BYTE  SH_RAND_BYTES[9] = {0x8B, 0x48, 0x14, 0x69, 0xC9, 0xFD, 0x43, 0x03, 0x00};   // at rand + 5
static const DWORD SH_SITE_HORPLUS  = 0x10AC29A7;   // FCameraSceneNode: its UpdateMatrices call (call rel32), where
                                                    // Enhanced SCCT widens the field of view for wide screens

enum { SH_IST_PRESS = 1, SH_IST_RELEASE = 3, SH_IST_AXIS = 4 };
enum { SH_IK_LMB = 0x01, SH_IK_RMB = 0x02, SH_IK_MOUSEX = 0xE4, SH_IK_MOUSEY = 0xE5,
       SH_IK_WHEELUP = 0xEC, SH_IK_WHEELDOWN = 0xED };

typedef int (__attribute__((thiscall)) *ShInputFn)(void*, int, int, float);
typedef int (__attribute__((thiscall)) *ShPauseFn)(void*, int);
typedef int (__attribute__((thiscall)) *ShPausedFn)(void*);

static const float SH_PI = 3.14159265f;
static const float SH_ROT = 65536.0f / 360.0f;     // Unreal rotation units per degree

static const float kShAperture[] = {1.4f, 2.0f, 2.8f, 4.0f, 5.6f, 8.0f, 11.0f, 16.0f, 22.0f};
static const int   kShIso[] = {100, 200, 400, 800, 1600, 3200, 6400};
static const char* kShFilterKey[] = {"ShotFilterNone", "ShotFilterBW", "ShotFilterSepia", "ShotFilterNoir",
                                     "ShotFilterCold", "ShotFilterWarm", "ShotFilterVintage"};
static const wchar_t* kShFilter[] = {L"NONE", L"BLACK & WHITE", L"SEPIA", L"NOIR", L"COLD", L"WARM", L"VINTAGE"};
enum { SH_N_APERTURE = 9, SH_N_ISO = 7, SH_N_FILTER = 7 };

// The settings (kept for the next time in this run).
struct ShSettings {
    float focal;        // mm (35 mm film): the field of view
    float zoom;         // digital zoom (crop)
    float roll;         // degrees
    float speed;        // move speed x
    int   dof;          // depth of field
    int   aperture;     // kShAperture[]
    int   autofocus;    // 1: the middle of the picture, 0: the point clicked
    float focusX, focusY;
    int   iso;          // kShIso[]
    int   filter;       // kShFilter[]
    float exposure;     // EV
    float contrast, saturation, temperature, tint, vignette;
};
static const ShSettings kShColorDefault = {0, 0, 0, 0, 0, 0, 0, 0.5f, 0.5f, 0, 0, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f};

static struct {
    int   active;
    int   uiHidden;
    int   tab;                  // 0 camera, 1 depth of field, 2 colour
    // the view the game draws (kept while the mode is off: the camera starts there)
    void* ctrl;
    void* viewActor;
    float viewLoc[3];
    int   viewRot[3];
    float viewFov;
    DWORD viewAt;
    DWORD sceneAt;              // the 3D scene was last drawn (its end reached)
    // the free camera
    float loc[3];
    float pitch, yaw;           // Unreal units
    float startLoc[3], startPitch, startYaw, startFocal;
    int   paused;               // PauseGame(true) was called by us
    DWORD randSeed;             // rand()'s seed at the start (put back after every frame)
    int   randHeld;
    int   vision, startVision;  // kShRendMap[]: the vision mode shown, and the game's at the start
    int   rendOff;              // PlayerController.RendMap (the game's own value restored at the end)
    int   rendStart;
    int   fishEye, fishStart;   // the goggles' fish-eye warp on (the REMASTERED setting at the start, put back at the end)
    int   grain;                // VISION GRAIN: the vision modes' grain shown (on at first)
    BYTE  visKey[256];          // keys bound to the game's vision modes: 1 night vision, 2 thermal, 3 EMF
    int   startEyes;            // first person, the view at Sam's eyes at the start: his head hidden till the camera leaves it
    FILETIME visIniTime;
    ShSettings set;
    int   setInited;
    // input
    BYTE  down[256];
    BYTE  swallow[256];         // releases to take (pressed in the mode)
    BYTE  gameDown[256];        // keys the game has seen pressed (their releases still go to it)
    float mouseDX, mouseDY;
    int   wheel;
    float mx, my;               // the cursor (screen pixels)
    int   drag;                 // slider being dragged (its row id), -1 the panel
    int   click;                // left button pressed this frame (not handled yet)
    int   clickHeld;
    // drawing
    IDirect3DDevice9* dev;
    UINT  w, h;
    IDirect3DTexture9* scene;   IDirect3DSurface9* sceneSurf;   D3DFORMAT sceneFmt;
    UINT  sceneW, sceneH;       // the 3D scene's size (the screen's), noted while the mode is off too
    IDirect3DTexture9* cap;     IDirect3DSurface9* capSurf;
    IDirect3DSurface9* capSys;
    IDirect3DPixelShader9* psGrade;
    IDirect3DTexture9* font;    // atlas (managed)
    int   fontPx;
    char  fontLang[8];          // the text language the font was made for
    float panelX, panelY;       // where the panel is, as parts of the screen (kept at another resolution):
                                // its left edge of the room left beside it (0 left .. 1 right), its bottom
                                // edge of the screen's height (kept as the tabs change its height)
    float grabX, grabY;
    int   sceneOk;              // a copy of the scene exists
    int   capture;              // take a screenshot at the next present
    float grainSeed;
    LARGE_INTEGER last;
    wchar_t toast[200];
    DWORD toastAt;
    int   failed;
    volatile LONG saving;
} g_shot;

// The panel's font: ASCII and the other characters of the text language's texts, two sizes.
struct ShGlyph { wchar_t ch; short x, y, w, h, adv, ox; };
static struct { std::vector<ShGlyph> g[2]; int lineH[2]; } g_shFont;   // [0] normal, [1] small
enum { SH_ATLAS_W = 1024, SH_ATLAS_H = 1024 };

static int Shot_Active() { return g_shot.active; }

static void ShDefaults() {
    ShSettings& s = g_shot.set;
    s = kShColorDefault;
    s.focal = 35.0f;
    s.zoom = 1.0f;
    s.roll = 0.0f;
    s.speed = 1.0f;
    s.dof = 0;
    s.aperture = 2;        // f/2.8
    s.autofocus = 1;
    s.iso = 0;             // ISO 100
    g_shot.panelX = -1.0f; // (the panel: bottom right, placed at its first frame; where it was moved after)
}

static void ShColorDefaults() {
    ShSettings& s = g_shot.set;
    s.filter = 0;
    s.exposure = 0.0f;
    s.contrast = 1.0f;
    s.saturation = 1.0f;
    s.temperature = 0.0f;
    s.tint = 0.0f;
    s.vignette = 0.0f;
    s.iso = 0;
}

// The game's fields of view are horizontal at 4:3; Enhanced SCCT (its FOV feature, a jump at the scene
// node's UpdateMatrices call) widens them so a wider screen keeps 4:3's vertical view. The panel shows
// the field of view (and the focal length) of the picture as it is on the screen.
static bool ShHorPlus() { return *(const BYTE*)VA(SH_SITE_HORPLUS) == 0xE9; }

static float ShAspectK() {   // the screen's aspect / 4:3 when the game's field of view is widened, else 1
    if (!g_shot.sceneW || !g_shot.sceneH || !ShHorPlus()) return 1.0f;
    return ((float)g_shot.sceneW / (float)g_shot.sceneH) / (4.0f / 3.0f);
}

static float ShShownFov(float gameFov) {
    const float k = SH_PI / 360.0f;
    return atanf(tanf(gameFov * k) * ShAspectK()) / k;
}

static float ShGameFov(float shownFov) {
    const float k = SH_PI / 360.0f;
    return atanf(tanf(shownFov * k) / ShAspectK()) / k;
}

// field of view (degrees, horizontal) <-> focal length (mm, 36 mm wide frame)
static float ShFovOf(float focal) { return 2.0f * atanf(18.0f / focal) * 180.0f / SH_PI; }
static float ShFocalOf(float fov) { return 18.0f / tanf(fov * 0.5f * SH_PI / 180.0f); }

// ---------------------------------------------------------------------------------- the game

// rand()'s seed (this thread's), 0: the game's rand not as known.
static DWORD* ShRandSeed() {
    static int s_ok = -1;
    if (s_ok < 0) {
        s_ok = Check(SH_FUNC_RAND + 5, SH_RAND_BYTES, sizeof SH_RAND_BYTES) ? 1 : 0;
        if (!s_ok) RLog("screenshot mode: rand not matching (flickering lights not held)");
    }
    if (!s_ok) return 0;
    typedef BYTE* (__cdecl *GetPtdFn)();
    BYTE* ptd = ((GetPtdFn)VA(SH_FUNC_GETPTD))();
    return ptd ? (DWORD*)(ptd + 0x14) : 0;
}

static void ShPauseGame(int pause) {
    void* c = g_shot.ctrl;
    if (!c || !ObjPtrOk(c) || !ClassIsA(c, L"EPlayerController")) return;
    ((ShPauseFn)VA(SH_FUNC_PAUSE))(c, pause);
}

static int ShGamePaused() {
    void* c = g_shot.ctrl;
    if (!c || !ObjPtrOk(c) || !ClassIsA(c, L"EPlayerController")) return 1;
    return ((ShPausedFn)VA(SH_FUNC_PAUSED))(c) & 1;
}

// The OPSAT open (the Magma C++ object's +C5Ch, stats.inc ST_FUNC_TOGGLE's this; +1Dh: open). It
// does not pause the game.
static int ShOpsatOpen() {
    BYTE* m = (BYTE*)g_magmaCpp;
    if (!m || ((DWORD)m & 3) || !ReadableMem(m + 0xC5C, 0x20)) return 0;
    return m[0xC5C + 0x1D] != 0;
}

// Sam in a full-screen interaction that holds him (the controller's state, first_person.inc
// FpStateKind): a lock, a keypad, a keyboard or computer, the optic cable, a retinal scanner, a bomb...
// (the sticky camera, an interrogation, aiming: not); the EEV only while it works a computer or hacks
// at a distance (its EEEV's eCurrentAction: eEEVActions_RemoteAccess 2, _DistanceHack 3; scanning
// and laser designation: not).
static int ShInteracting() {
    static const wchar_t* const kStates[] = {
        L"s_PickLock", L"s_KeyPadInteract", L"s_KeyPadInteractHanged", L"s_Keyboard", L"s_Computer",
        L"s_OpticCable", L"s_HackWire", L"s_RetinalScanner", L"s_ScanFiles", L"s_DefuseBomb",
        L"s_DefuseObject", L"s_Dead", L"s_DeadLast", L"s_Dying", L"s_coopViewSharing",
    };
    void* c = g_shot.ctrl;
    if (!c || !ObjPtrOk(c)) return 0;
    FpStateKind(c);
    for (const wchar_t* st : kStates)
        if (!_wcsicmp(g_fpState, st)) return 1;
    if (!_wcsicmp(g_fpState, L"s_EEV"))
        if (void* eev = LoObjProp(c, L"EEV")) {
            const int off = BhPropOffset(eev, L"eCurrentAction", L"ByteProperty");
            if (off > 0) {
                const BYTE action = *((BYTE*)eev + off);
                if (action == 2 || action == 3) return 1;
            }
        }
    return 0;
}

// Sam dead (the ragdoll, MISSION FAILED): the controller's pawn (Pawn, else its EPawn) gone, or its
// Health at 0.
static int ShSamDead() {
    void* c = g_shot.ctrl;
    if (!c || !ObjPtrOk(c)) return 1;
    void* pawn = LoObjProp(c, L"Pawn");
    if (!pawn) pawn = LoObjProp(c, L"EPawn");
    if (!pawn) return 1;
    static void* s_cls;
    static int s_off = -1;
    void* cls = *(void**)((BYTE*)pawn + 0x24);
    if (cls != s_cls) { s_cls = cls; s_off = BhPropOffset(pawn, L"Health", L"IntProperty"); }
    return s_off > 0 && *(int*)((BYTE*)pawn + s_off) <= 0;
}

// Sam looking through a sniper scope (s_PlayerSniping and the states made from it: rappelling,
// split jump, team shoulders...): Sam hidden, the scope's ring and blur on the screen.
static int ShSniping() {
    void* c = g_shot.ctrl;
    if (!c || !ObjPtrOk(c)) return 0;
    FpStateKind(c);
    const size_t n = wcslen(g_fpState);
    return n > 7 && !_wcsicmp(g_fpState + n - 7, L"Sniping");
}

static int ShCanStart() {
    const DWORD now = GetTickCount();
    if (!g_cfg.screenshotMode || g_shot.active) return 0;
    if (!g_shot.ctrl || now - g_shot.viewAt > 300 || now - g_shot.sceneAt > 300) return 0;   // no 3D view drawn
    if (GameIsLoading() || VideoIsActive()) return 0;
    if (GameIsPaused() || ShGamePaused() || ShOpsatOpen()) return 0;   // a menu up (pause, OPSAT)
    if (ShSamDead() || ShInteracting() || ShSniping()) return 0;
    return 1;
}

// --- the vision modes: PlayerController.RendMap (normal, night vision, thermal, EMF: dof.inc's values),
// set at every drawn view while the mode is on (the game's own put back at its end)
static const int kShRendMap[] = {5, 11, 10, 42};
enum { SH_N_VISION = 4 };

static int* ShRendMap() {
    void* c = g_shot.ctrl;
    if (!c || !ObjPtrOk(c)) return 0;
    if (g_shot.rendOff <= 0) g_shot.rendOff = BhPropOffset(c, L"RendMap", L"IntProperty");
    return g_shot.rendOff > 0 ? (int*)((BYTE*)c + g_shot.rendOff) : 0;
}

// The game's vision keys, from SplinterCell3User.ini [Engine.Input] (read again when it changes):
// a key whose command (through its aliases) runs SwitchHeadset -1 is night vision (NightVision),
// SwitchHeadset 1 thermal vision (ThermalVision), SwitchHeadset 0 EMF vision (EEVMode).
static int ShKeyCode(const char* n) {
    static const struct { const char* name; int code; } kKeys[] = {
        {"LeftMouse", 0x01}, {"RightMouse", 0x02}, {"MiddleMouse", 0x04}, {"Backspace", 0x08}, {"Tab", 0x09},
        {"Enter", 0x0D}, {"Shift", 0x10}, {"Ctrl", 0x11}, {"Alt", 0x12}, {"Pause", 0x13}, {"CapsLock", 0x14},
        {"Escape", 0x1B}, {"Space", 0x20}, {"PageUp", 0x21}, {"PageDown", 0x22}, {"End", 0x23}, {"Home", 0x24},
        {"Left", 0x25}, {"Up", 0x26}, {"Right", 0x27}, {"Down", 0x28}, {"Insert", 0x2D}, {"Delete", 0x2E},
        {"GreyStar", 0x6A}, {"GreyPlus", 0x6B}, {"Separator", 0x6C}, {"GreyMinus", 0x6D}, {"NumPadPeriod", 0x6E},
        {"GreySlash", 0x6F}, {"NumLock", 0x90}, {"ScrollLock", 0x91}, {"LShift", 0xA0}, {"RShift", 0xA1},
        {"LControl", 0xA2}, {"RControl", 0xA3}, {"Semicolon", 0xBA}, {"Equals", 0xBB}, {"Comma", 0xBC},
        {"Minus", 0xBD}, {"Period", 0xBE}, {"Slash", 0xBF}, {"Tilde", 0xC0}, {"LeftBracket", 0xDB},
        {"Backslash", 0xDC}, {"RightBracket", 0xDD}, {"SingleQuote", 0xDE},
        {"MouseWheelUp", 0xEC}, {"MouseWheelDown", 0xED},
    };
    if (!n[1] && ((n[0] >= '0' && n[0] <= '9') || (n[0] >= 'A' && n[0] <= 'Z'))) return n[0];
    if (!n[1] && n[0] >= 'a' && n[0] <= 'z') return n[0] - 32;
    if ((n[0] == 'F' || n[0] == 'f') && n[1] >= '1' && n[1] <= '9') {
        const int f = atoi(n + 1);
        if (f >= 1 && f <= 24) return VK_F1 + f - 1;
    }
    if (!_strnicmp(n, "NumPad", 6) && n[6] >= '0' && n[6] <= '9' && !n[7]) return 0x60 + n[6] - '0';
    for (const auto& k : kKeys)
        if (!_stricmp(n, k.name)) return k.code;
    return -1;
}

// What a command does to the vision: 1 night vision, 2 thermal, 3 EMF, 0 nothing. Aliases followed.
static int ShVisionOf(const std::string& cmd, const std::vector<std::pair<std::string, std::string>>& aliases,
                      int depth) {
    if (depth > 4) return 0;
    size_t at = 0;
    while (at <= cmd.size()) {
        size_t bar = cmd.find('|', at);
        if (bar == std::string::npos) bar = cmd.size();
        std::string part = cmd.substr(at, bar - at);
        while (!part.empty() && (part[0] == ' ' || part[0] == '\t')) part.erase(0, 1);
        while (!part.empty() && (part.back() == ' ' || part.back() == '\t')) part.pop_back();
        at = bar + 1;
        if (part.empty()) continue;
        if (!_strnicmp(part.c_str(), "SwitchHeadset", 13)) {
            const char* a = part.c_str() + 13;
            while (*a == ' ') a++;
            if (*a == '-' || *a == '+' || (*a >= '0' && *a <= '9')) {
                const int dir = atoi(a);
                return dir < 0 ? 1 : dir > 0 ? 2 : 3;
            }
        }
        for (const auto& a : aliases)
            if (!_stricmp(a.first.c_str(), part.c_str()))
                if (int v = ShVisionOf(a.second, aliases, depth + 1)) return v;
    }
    return 0;
}

static void ShReadVisionKeys() {
    char ini[MAX_PATH];
    SystemDir(ini, MAX_PATH);
    strncat(ini, "SplinterCell3User.ini", MAX_PATH - strlen(ini) - 1);
    WIN32_FILE_ATTRIBUTE_DATA fa;
    if (!GetFileAttributesExA(ini, GetFileExInfoStandard, &fa)) return;
    if (!CompareFileTime(&fa.ftLastWriteTime, &g_shot.visIniTime)) return;
    g_shot.visIniTime = fa.ftLastWriteTime;
    memset(g_shot.visKey, 0, sizeof g_shot.visKey);
    std::vector<char> buf(65536);
    const DWORD n = GetPrivateProfileSectionA("Engine.Input", buf.data(), (DWORD)buf.size(), ini);
    std::vector<std::pair<std::string, std::string>> aliases, binds;
    for (const char* p = buf.data(); p < buf.data() + n && *p; p += strlen(p) + 1) {
        const char* eq = strchr(p, '=');
        if (!eq) continue;
        std::string key(p, eq - p), val(eq + 1);
        if (!_strnicmp(key.c_str(), "Aliases[", 8)) {       // (Command="...",Alias="...")
            const size_t c0 = val.find("Command=\""), a0 = val.find("Alias=\"");
            if (c0 == std::string::npos || a0 == std::string::npos) continue;
            const size_t c1 = val.find('"', c0 + 9), a1 = val.find('"', a0 + 7);
            if (c1 == std::string::npos || a1 == std::string::npos) continue;
            aliases.push_back({val.substr(a0 + 7, a1 - a0 - 7), val.substr(c0 + 9, c1 - c0 - 9)});
        } else {
            binds.push_back({key, val});
        }
    }
    int found = 0;
    for (const auto& b : binds) {
        const int code = ShKeyCode(b.first.c_str());
        if (code <= 0 || code > 255) continue;
        if (const int v = ShVisionOf(b.second, aliases, 0)) { g_shot.visKey[code] = (BYTE)v; found++; }
    }
    RLog("screenshot mode: %d keys of the game's vision modes", found);
}

// The game's vision keys in the mode: each turns its own mode on, or off again (as in the game).
static void ShVisionKey(int kind) {
    if (g_shot.rendStart < 0 || kind < 1 || kind >= SH_N_VISION) return;
    g_shot.vision = g_shot.vision == kind ? 0 : kind;
}

// first_person.inc FpCalcView: Sam's head stays hidden while the free camera is still in it (the
// mode started in first person, the camera at his eyes).
static int Shot_HideHead() {
    if (!g_shot.active || !g_shot.startEyes) return 0;
    float d2 = 0;
    for (int i = 0; i < 3; i++) d2 += (g_shot.loc[i] - g_shot.startLoc[i]) * (g_shot.loc[i] - g_shot.startLoc[i]);
    return d2 < 25.0f * 25.0f;
}

// A co-op level: its player's controller is a co-op one (ECoopPlayerController).
static int ShInCoop() {
    void* c = g_shot.ctrl;
    if (!c || !ObjPtrOk(c)) return 0;
    wchar_t n[96] = {};
    ObjName(c, n, 96);
    return wcsstr(n, L"Coop") != 0;
}

static void ShStart() {
    if (!g_shot.setInited) { ShDefaults(); g_shot.setInited = 1; }
    memcpy(g_shot.loc, g_shot.viewLoc, sizeof g_shot.loc);
    g_shot.pitch = (float)(short)(g_shot.viewRot[0] & 0xFFFF);
    g_shot.yaw = (float)g_shot.viewRot[1];
    if (g_shot.pitch > 89.0f * SH_ROT) g_shot.pitch = 89.0f * SH_ROT;
    if (g_shot.pitch < -89.0f * SH_ROT) g_shot.pitch = -89.0f * SH_ROT;
    // the field of view the game draws with now: the controller's FovAngle (UGameEngine::Draw reads it,
    // +2BCh) with [Camera] FieldOfView (gameplay.inc), else the one the last view was drawn with
    float fov = g_shot.viewFov;
    if (g_shot.ctrl && ObjPtrOk(g_shot.ctrl)) {
        const float a = *(float*)((BYTE*)g_shot.ctrl + SH_CTRL_FOV);
        if (a > 1.0f && a < 170.0f) fov = Fov_Scale(a);
    }
    if (!(fov > 1.0f && fov < 170.0f)) fov = 75.0f;
    g_shot.set.focal = ShFocalOf(ShShownFov(fov));
    g_shot.set.zoom = 1.0f;
    g_shot.set.roll = 0.0f;
    memcpy(g_shot.startLoc, g_shot.loc, sizeof g_shot.loc);
    g_shot.startPitch = g_shot.pitch;
    g_shot.startYaw = g_shot.yaw;
    g_shot.startFocal = g_shot.set.focal;
    memset(g_shot.down, 0, sizeof g_shot.down);
    g_shot.mouseDX = g_shot.mouseDY = 0.0f;
    g_shot.wheel = 0;
    g_shot.drag = 0;
    g_shot.click = g_shot.clickHeld = 0;
    g_shot.uiHidden = 0;
    g_shot.mx = g_shot.w ? g_shot.w * 0.5f : 640.0f;
    g_shot.my = g_shot.h ? g_shot.h * 0.5f : 360.0f;
    g_shot.last.QuadPart = 0;
    g_shot.toast[0] = 0;
    g_shot.sceneOk = 0;
    g_shot.rendStart = -1;
    g_shot.vision = 0;
    if (int* rm = ShRendMap()) {
        g_shot.rendStart = *rm;
        for (int i = 0; i < SH_N_VISION; i++)
            if (kShRendMap[i] == *rm) g_shot.vision = i;
    }
    g_shot.startVision = g_shot.vision;
    g_shot.fishEye = g_shot.fishStart = !g_cfg.disableFishEye;
    g_shot.startEyes = g_fpEyesView;                    // (the last drawn view's)
    ShReadVisionKeys();
    g_shot.active = 1;
    g_shot.paused = 0;
    if (!ShGamePaused()) { ShPauseGame(1); g_shot.paused = 1; }
    g_shot.randHeld = 0;
    if (DWORD* seed = ShRandSeed()) { g_shot.randSeed = *seed; g_shot.randHeld = 1; }
    RLog("screenshot mode: on (%s)", ShGamePaused() ? "game paused" : "the game's pause not set, the level held");
}

static void ShStop() {
    if (!g_shot.active) return;
    g_shot.active = 0;
    if (g_shot.rendStart >= 0)
        if (int* rm = ShRendMap()) *rm = g_shot.rendStart;   // (the game's own vision mode back)
    if (g_shot.fishEye != g_shot.fishStart) RsSetFishEye(!g_shot.fishStart);   // (settings_page.inc)
    if (g_shot.paused) ShPauseGame(0);
    g_shot.paused = 0;
    g_shot.randHeld = 0;
    g_shot.drag = 0;
    RLog("screenshot mode: off");
}

// first_person.inc H_FpCalcView: sites 0 (the drawn view) and 1 (the sound listener).
static void Shot_OnCalcView(int site, void* ctrl, void** viewActor, float* loc, int* rot) {
    if (site > 1 || !loc || !rot) return;
    if (!g_shot.active) {
        if (site == 0) {
            g_shot.ctrl = ctrl;
            g_shot.viewActor = viewActor ? *viewActor : 0;
            memcpy(g_shot.viewLoc, loc, sizeof g_shot.viewLoc);
            memcpy(g_shot.viewRot, rot, sizeof g_shot.viewRot);
            g_shot.viewAt = GetTickCount();
        }
        return;
    }
    if (site == 0 && ctrl != g_shot.ctrl) { ShStop(); return; }   // another player / level
    if (site == 0 && g_shot.rendStart >= 0)
        if (int* rm = ShRendMap()) *rm = kShRendMap[g_shot.vision];
    memcpy(loc, g_shot.loc, sizeof g_shot.loc);
    rot[0] = (int)g_shot.pitch;
    rot[1] = (int)g_shot.yaw;
    rot[2] = (int)(g_shot.set.roll * SH_ROT);
}

// first_person.inc H_FpSceneNode: the scenes built from the player's view (sites 3-7).
static int Shot_SceneNode(int site, void* actor, float* x, float* y, float* z, int* pitch, int* yaw, int* roll,
                          float* fov) {
    if (site < 3 || !actor) return 0;
    const int own = actor == g_shot.ctrl || actor == g_shot.viewActor;
    if (!own) return 0;
    *fov = Fov_Scale(*fov);                             // [Camera] FieldOfView (gameplay.inc)
    if (!g_shot.active) {
        if (site == 3) g_shot.viewFov = *fov;
        return 0;
    }
    *x = g_shot.loc[0]; *y = g_shot.loc[1]; *z = g_shot.loc[2];
    *pitch = (int)g_shot.pitch;
    *yaw = (int)g_shot.yaw;
    *roll = (int)(g_shot.set.roll * SH_ROT);
    *fov = ShGameFov(ShFovOf(g_shot.set.focal));
    return 1;
}

// gameplay.inc LevelTick_C: the level held (its viewports only) while the mode is on.
static int Shot_HoldLevel() { return g_shot.active; }

// dof.inc Dof_OnView: the depth of field of the mode (0: the mode is off).
static int Shot_Dof(int* want, float* fx, float* fy, float* radius, float* coc) {
    if (!g_shot.active) return 0;
    const ShSettings& s = g_shot.set;
    *want = s.dof;
    *fx = s.autofocus ? 0.5f : s.focusX;
    *fy = s.autofocus ? 0.5f : s.focusY;
    const float n = kShAperture[s.aperture], f = s.focal;
    float k = 3.0f * (f / 50.0f) * (4.0f / n);
    *coc = k < 0.3f ? 0.3f : k > 40.0f ? 40.0f : k;
    float r = 1.5f * sqrtf(4.0f / n) * sqrtf(f / 50.0f);
    *radius = r < 0.5f ? 0.5f : r > 4.0f ? 4.0f : r;
    return 1;
}

// ---------------------------------------------------------------------------------- input

static void ShKey(int key, int action, float delta) {
    if (action == SH_IST_AXIS) {
        if (key == SH_IK_MOUSEX) g_shot.mouseDX += delta;
        else if (key == SH_IK_MOUSEY) g_shot.mouseDY += delta;
        return;
    }
    if (key < 0 || key > 255) return;
    if (action == SH_IST_PRESS) {
        g_shot.swallow[key] = 1;
        if (key == SH_IK_WHEELUP) { g_shot.wheel++; return; }
        if (key == SH_IK_WHEELDOWN) { g_shot.wheel--; return; }
        const int was = g_shot.down[key];
        g_shot.down[key] = 1;
        if (was) return;
        if (key == g_cfg.screenshotKey) { ShStop(); return; }
        if (g_shot.visKey[key] && key != VK_ESCAPE) { ShVisionKey(g_shot.visKey[key]); return; }
        switch (key) {
            case VK_ESCAPE: ShStop(); return;
            case 'H': g_shot.uiHidden ^= 1; g_shot.drag = 0; return;
            case VK_RETURN: case VK_F12: g_shot.capture = 1; return;
            case VK_TAB: g_shot.tab = (g_shot.tab + 1) % 3; return;
            case SH_IK_LMB: g_shot.click = 1; g_shot.clickHeld = 1; return;
        }
    } else if (action == SH_IST_RELEASE) {
        g_shot.down[key] = 0;
        if (key == SH_IK_LMB) { g_shot.clickHeld = 0; g_shot.drag = 0; }
    }
}

static ShInputFn o_ShInput;

static int __attribute__((thiscall)) H_ShInput(void* vp, int key, int action, float delta) {
    const int k = key & 0xFF;
    if (g_shot.active) {
        ShKey(k, action, delta);
        // a key held since before the mode: its release still goes to the game (else it stays held)
        if (action == SH_IST_RELEASE && g_shot.gameDown[k]) {
            g_shot.gameDown[k] = 0;
            g_shot.swallow[k] = 0;
            return o_ShInput(vp, key, action, delta);
        }
        return 1;
    }
    if (action == SH_IST_PRESS && RsCaptureKey(k)) {      // a settings page's key binding waiting for its key
        g_shot.swallow[k] = 1;
        return 1;
    }
    if (action == SH_IST_RELEASE && g_shot.swallow[k]) { g_shot.swallow[k] = 0; return 1; }
    if (k == g_cfg.screenshotKey) {                     // (its game function: never passed on; F2's ShowDebug)
        if (action == SH_IST_PRESS) {
            g_shot.swallow[k] = 1;
            if (Ss_Running() || ShInCoop()) {   // co-op: no screenshot mode (it broke the session)
                static int s_logged;
                if (!s_logged++) RLog("screenshot mode: not in co-op");
            } else if (ShCanStart()) {
                ShStart();
                g_shot.down[k] = 1;
            }
        }
        return 1;
    }
    if (action == SH_IST_PRESS) { g_shot.swallow[k] = 0; g_shot.gameDown[k] = 1; }
    else if (action == SH_IST_RELEASE) g_shot.gameDown[k] = 0;
    return o_ShInput(vp, key, action, delta);
}

// ---------------------------------------------------------------------------------- the camera

static void ShMoveCamera(float dt) {
    const bool look = g_shot.down[SH_IK_RMB] != 0;   // (also with the panel hidden)
    if (look) {
        g_shot.yaw += g_shot.mouseDX * 0.06f * SH_ROT;
        g_shot.pitch -= g_shot.mouseDY * 0.06f * SH_ROT;
        if (g_shot.pitch > 89.0f * SH_ROT) g_shot.pitch = 89.0f * SH_ROT;
        if (g_shot.pitch < -89.0f * SH_ROT) g_shot.pitch = -89.0f * SH_ROT;
        g_shot.yaw = fmodf(g_shot.yaw, 65536.0f);
    } else {
        const float k = g_shot.h > 1080 ? g_shot.h / 1080.0f : 1.0f;   // (the same speed at any resolution)
        g_shot.mx += g_shot.mouseDX * k;
        g_shot.my += g_shot.mouseDY * k;
        if (g_shot.mx < 0) g_shot.mx = 0;
        if (g_shot.my < 0) g_shot.my = 0;
        if (g_shot.mx > g_shot.w - 1.0f) g_shot.mx = g_shot.w - 1.0f;
        if (g_shot.my > g_shot.h - 1.0f) g_shot.my = g_shot.h - 1.0f;
    }
    g_shot.mouseDX = g_shot.mouseDY = 0.0f;
    const float p = g_shot.pitch / SH_ROT * SH_PI / 180.0f, a = g_shot.yaw / SH_ROT * SH_PI / 180.0f;
    const float fwd[3] = {cosf(p) * cosf(a), cosf(p) * sinf(a), sinf(p)};
    const float right[3] = {-sinf(a), cosf(a), 0.0f};
    float mv[3] = {0, 0, 0};
    float f = 0, r = 0, u = 0;
    if (g_shot.down['W']) f += 1;
    if (g_shot.down['S']) f -= 1;
    if (g_shot.down['D']) r += 1;
    if (g_shot.down['A']) r -= 1;
    if (g_shot.down['E'] || g_shot.down[VK_SPACE]) u += 1;
    if (g_shot.down['Q'] || g_shot.down['C']) u -= 1;
    for (int i = 0; i < 3; i++) mv[i] = fwd[i] * f + right[i] * r + (i == 2 ? u : 0.0f);
    float speed = 250.0f * g_shot.set.speed;
    if (g_shot.down[VK_SHIFT]) speed *= 4.0f;
    if (g_shot.down[VK_CONTROL]) speed *= 0.25f;
    for (int i = 0; i < 3; i++) g_shot.loc[i] += mv[i] * speed * dt;
}

// ---------------------------------------------------------------------------------- drawing

static const char* HLSL_SHOT_GRADE =
    // s0 = the scene. c0 = (exposure gain, contrast, saturation, vignette), c1 = (temperature,
    // tint, grain, seed), c2 = (zoom, filter, aspect, ISO gain), c3.xy = screen size.
    "float4 c2 : register(c2);\n"
    "float4 c3 : register(c3);\n"
    "float H(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float2 q = 0.5 + (uv - 0.5) / c2.x;\n"
    "  float3 col = tex2D(s0, q).rgb;\n"
    "  float3 lin = pow(max(col, 0.0), 2.2) * c0.x * c2.w;\n"
    "  lin *= float3(1.0 + c1.x * 0.25, 1.0 - c1.y * 0.15, 1.0 - c1.x * 0.25) * float3(1.0 + c1.y * 0.05, 1.0, 1.0 + c1.y * 0.05);\n"
    "  col = pow(max(lin, 0.0), 1.0 / 2.2);\n"
    "  col = (col - 0.5) * c0.y + 0.5;\n"
    "  float l = dot(col, float3(0.2126, 0.7152, 0.0722));\n"
    "  col = lerp(l.xxx, col, c0.z);\n"
    "  float f = c2.y;\n"
    "  l = dot(saturate(col), float3(0.2126, 0.7152, 0.0722));\n"
    "  if (f > 0.5 && f < 1.5) col = l.xxx;\n"
    "  else if (f > 1.5 && f < 2.5) col = l * float3(1.07, 0.88, 0.66) + float3(0.04, 0.02, 0.0);\n"
    "  else if (f > 2.5 && f < 3.5) { float n = saturate((l - 0.5) * 1.6 + 0.5); col = (n * n * (3.0 - 2.0 * n)).xxx; }\n"
    "  else if (f > 3.5 && f < 4.5) col = col * float3(0.88, 0.98, 1.12) + float3(0.0, 0.01, 0.03);\n"
    "  else if (f > 4.5 && f < 5.5) col = col * float3(1.12, 1.0, 0.84) + float3(0.02, 0.01, 0.0);\n"
    "  else if (f > 5.5) { col = lerp(col, l * float3(1.05, 0.95, 0.78), 0.45) * 0.88 + float3(0.07, 0.06, 0.04); }\n"
    "  float2 d = (uv - 0.5) * float2(c2.z, 1.0);\n"
    "  float v = saturate((length(d) - 0.35) / 0.65);\n"
    "  col *= 1.0 - c0.w * v * v * 1.4;\n"
    "  float g = H(uv * c3.xy + c1.w) + H(uv * c3.xy * 1.37 - c1.w) - 1.0;\n"
    "  col += g * c1.z * (1.0 - 0.6 * l);\n"
    "  return float4(saturate(col), 1.0);\n"
    "}\n";

static void ShRelease(bool keepShaders) {
    REL(g_shot.sceneSurf); REL(g_shot.scene);
    REL(g_shot.capSurf); REL(g_shot.cap);
    REL(g_shot.capSys);
    if (!keepShaders) { REL(g_shot.psGrade); REL(g_shot.font); g_shot.dev = 0; }
    g_shot.sceneOk = 0;
}

static void Shot_OnRelease(bool reset) { ShRelease(reset); }

// The texts of the panel: Remastered.<text language> (Shot* keys), else English.
static const wchar_t* ShT(const char* key, const wchar_t* def) {
    const wchar_t* t = LoKeyTextIn(key, g_shot.fontLang);
    return t && t[0] ? t : def;
}

// The font atlas: ASCII and every other character of the Shot* texts of the text language (and
// English), in two sizes, plus a white block (the panel's plain quads) at 0,0.
static bool ShMakeFont(IDirect3DDevice9* d) {
    if (g_shot.font) return true;
    std::vector<wchar_t> chars;
    for (wchar_t c = 32; c < 127; c++) chars.push_back(c);
    auto addChars = [&](const wchar_t* t) {
        for (; t && *t; t++)
            if (*t >= 127 && std::find(chars.begin(), chars.end(), *t) == chars.end()) chars.push_back(*t);
    };
    addChars(L"\u00B0");
    char suffix[2][16];
    snprintf(suffix[0], sizeof suffix[0], ".%s", g_shot.fontLang);
    snprintf(suffix[1], sizeof suffix[1], ".int");
    for (int i = 0; i < g_loKeyN; i++) {
        const char* k = g_loKeys[i].key;
        if (_strnicmp(k, "Shot", 4)) continue;
        const char* dot = strrchr(k, '.');
        if (dot && (!_stricmp(dot, suffix[0]) || !_stricmp(dot, suffix[1]))) addChars(g_loKeys[i].text);
    }
    // the same size on the screen at any resolution (34 px at 2160 lines)
    int px = (int)floorf(34.0f * g_shot.h / 2160.0f + 0.5f);
    if (px < 11) px = 11;
    const int sizes[2] = {px, px * 4 / 5};
    const int W = SH_ATLAS_W, Hh = SH_ATLAS_H, GAP = 6;   // (the gap: a glyph's edge never shows in its neighbour)
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -Hh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = 0;
    HDC dc = CreateCompatibleDC(0);
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, 0, 0);
    if (!dc || !bmp || !bits) { if (bmp) DeleteObject(bmp); if (dc) DeleteDC(dc); return false; }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    memset(bits, 0, W * Hh * 4);
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);
    int x = 8, y = 0, rowH = 0;
    bool fits = true;
    for (int f = 0; f < 2 && fits; f++) {
        g_shFont.g[f].clear();
        HFONT font = CreateFontW(-sizes[f], 0, 0, 0, f == 0 ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                                 OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        HGDIOBJ oldFont = SelectObject(dc, font);
        TEXTMETRICW tm;
        GetTextMetricsW(dc, &tm);
        g_shFont.lineH[f] = tm.tmHeight;
        for (wchar_t ch : chars) {
            ABC abc = {};
            SIZE sz = {};
            GetCharABCWidthsW(dc, ch, ch, &abc);
            GetTextExtentPoint32W(dc, &ch, 1, &sz);
            const int left = abc.abcA < 0 ? -abc.abcA : 0;
            const int gw = left + (int)abc.abcB + (abc.abcC < 0 ? -abc.abcC : 0) + 4;   // (2 px each side)
            if (x + gw + GAP > W) { x = 0; y += rowH + GAP; rowH = 0; }
            if (y + tm.tmHeight + GAP > Hh) { fits = false; break; }
            TextOutW(dc, x + left + 2, y, &ch, 1);
            ShGlyph g = {ch, (short)x, (short)y, (short)gw, (short)tm.tmHeight, (short)sz.cx, (short)(left + 2)};
            g_shFont.g[f].push_back(g);
            x += gw + GAP;
            if (tm.tmHeight > rowH) rowH = tm.tmHeight;
        }
        SelectObject(dc, oldFont);
        DeleteObject(font);
        x = 8; y += rowH + GAP; rowH = 0;
    }
    GdiFlush();
    bool ok = false;
    if (fits) {
        bool wasInternal = g_internal;
        g_internal = true;
        if (SUCCEEDED(d->CreateTexture(W, Hh, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_shot.font, 0))) {
            D3DLOCKED_RECT lr;
            if (SUCCEEDED(g_shot.font->LockRect(0, &lr, 0, 0))) {
                for (int yy = 0; yy < Hh; yy++) {
                    const DWORD* src = (const DWORD*)bits + yy * W;
                    DWORD* o = (DWORD*)((BYTE*)lr.pBits + yy * lr.Pitch);
                    for (int xx = 0; xx < W; xx++) {
                        DWORD p = src[xx];
                        DWORD a = (p & 0xFF);
                        if (((p >> 8) & 0xFF) > a) a = (p >> 8) & 0xFF;
                        if (((p >> 16) & 0xFF) > a) a = (p >> 16) & 0xFF;
                        o[xx] = (a << 24) | 0xFFFFFF;
                    }
                }
                for (int yy = 0; yy < 4; yy++)
                    for (int xx = 0; xx < 4; xx++) ((DWORD*)((BYTE*)lr.pBits + yy * lr.Pitch))[xx] = 0xFFFFFFFF;
                g_shot.font->UnlockRect(0);
                ok = true;
            }
        }
        g_internal = wasInternal;
        if (!ok) REL(g_shot.font);
    } else {
        RLog("screenshot mode: the panel's font does not fit its texture");
    }
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    g_shot.fontPx = px;
    return ok;
}

static bool ShEnsure(IDirect3DDevice9* d, UINT w, UINT h) {
    if (g_shot.dev != d) { ShRelease(false); g_shot.dev = d; }
    if (g_shot.w != w || g_shot.h != h) { ShRelease(false); g_shot.dev = d; g_shot.w = w; g_shot.h = h; }
    if (g_shot.failed) return false;
    char lang[8] = {};
    EffectiveTextLanguage(lang, sizeof lang);
    if (strcmp(lang, g_shot.fontLang)) {               // (the text language changed: its characters)
        REL(g_shot.font);
        snprintf(g_shot.fontLang, sizeof g_shot.fontLang, "%s", lang);
    }
    bool wasInternal = g_internal;
    g_internal = true;
    bool ok = true;
    if (!g_shot.psGrade) ok = MakePS(d, HLSL_SHOT_GRADE, &g_shot.psGrade);
    g_internal = wasInternal;
    if (ok) ok = ShMakeFont(d);
    if (!ok) {
        g_shot.failed = 1;
        RLog("screenshot mode: its shader or font could not be made, off");
    }
    return ok;
}

// dof.inc H_DofScene: the 3D scene is done (after the depth of field); copied for the mode.
// The target and the screen's size are asked of the device: after a device reset (alt-tab, a
// minimized game) the game draws into the new back buffer without binding it (no SetRenderTarget
// seen), and dof.inc's screen size is only known while its blur is on.
static void Shot_SceneEnd() {
    if (!g_cfg.screenshotMode || g_internal) return;
    IDirect3DDevice9* d = g_dof.dev ? g_dof.dev : g_b.dev;
    if (!d) return;
    IDirect3DSurface9 *rt = 0, *bb = 0;
    D3DSURFACE_DESC td, bd;
    const bool got = SUCCEEDED(d->GetRenderTarget(0, &rt)) && rt &&
                     SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb &&
                     SUCCEEDED(bb->GetDesc(&bd));
    REL(bb);
    if (rt) rt->Release();                              // (the device keeps it alive)
    if (!got) return;
    IDirect3DSurface9* target = rt;
    if (DofTwin* t = DofTwinSurf(target)) target = t->real;   // (a frame drawn into the blur's twins)
    if (FAILED(target->GetDesc(&td)) || td.Width != bd.Width || td.Height != bd.Height) return;
    g_shot.sceneAt = GetTickCount();
    g_shot.sceneW = td.Width;
    g_shot.sceneH = td.Height;
    if (!g_shot.active) return;
    if (!ShEnsure(d, td.Width, td.Height)) return;
    bool wasInternal = g_internal;
    g_internal = true;
    if (g_shot.scene && g_shot.sceneFmt != td.Format) { REL(g_shot.sceneSurf); REL(g_shot.scene); }
    if (!g_shot.scene &&
        SUCCEEDED(d->CreateTexture(td.Width, td.Height, 1, D3DUSAGE_RENDERTARGET, td.Format, D3DPOOL_DEFAULT,
                                   &g_shot.scene, 0))) {
        g_shot.scene->GetSurfaceLevel(0, &g_shot.sceneSurf);
        g_shot.sceneFmt = td.Format;
    }
    if (g_shot.sceneSurf && SUCCEEDED(o_StretchRect(d, target, 0, g_shot.sceneSurf, 0, D3DTEXF_NONE)))
        g_shot.sceneOk = 1;
    g_internal = wasInternal;
}

// --- the panel's quads
struct ShV { float x, y, z, w; DWORD c; float u, v; };
static std::vector<ShV> g_shV;
static const float SH_WU = 1.5f / SH_ATLAS_W, SH_WV = 1.5f / SH_ATLAS_H;   // the white block

static float g_shAlpha = 1.0f;   // the panel's opacity (75%: the picture shows through)

static void ShQuad(float x0, float y0, float x1, float y1, DWORD c, float u0 = SH_WU, float v0 = SH_WV,
                   float u1 = SH_WU, float v1 = SH_WV) {
    if (g_shAlpha < 1.0f) c = (c & 0xFFFFFF) | ((DWORD)((c >> 24) * g_shAlpha) << 24);
    x0 -= 0.5f; y0 -= 0.5f; x1 -= 0.5f; y1 -= 0.5f;
    ShV a = {x0, y0, 0, 1, c, u0, v0}, b = {x1, y0, 0, 1, c, u1, v0}, e = {x0, y1, 0, 1, c, u0, v1},
        f = {x1, y1, 0, 1, c, u1, v1};
    g_shV.push_back(a); g_shV.push_back(b); g_shV.push_back(e);
    g_shV.push_back(b); g_shV.push_back(f); g_shV.push_back(e);
}

static void ShFrame(float x0, float y0, float x1, float y1, float t, DWORD c) {
    ShQuad(x0, y0, x1, y0 + t, c);
    ShQuad(x0, y1 - t, x1, y1, c);
    ShQuad(x0, y0, x0 + t, y1, c);
    ShQuad(x1 - t, y0, x1, y1, c);
}

static const ShGlyph* ShGlyphOf(int f, wchar_t c) {
    const std::vector<ShGlyph>& g = g_shFont.g[f];
    if (g.size() < 95) return 0;
    if (c >= 32 && c < 127) return &g[c - 32];
    for (size_t i = 95; i < g.size(); i++)
        if (g[i].ch == c) return &g[i];
    return &g['?' - 32];
}

static float ShTextW(const wchar_t* s, int f) {
    float w = 0;
    for (; *s; s++)
        if (const ShGlyph* g = ShGlyphOf(f, *s)) w += g->adv;
    return w;
}

// align: 0 left, 1 centre, 2 right of x. y: the top of the line.
static void ShText(float x, float y, const wchar_t* s, DWORD col, int f = 0, int align = 0) {
    if (align) x -= ShTextW(s, f) * (align == 1 ? 0.5f : 1.0f);
    x = floorf(x); y = floorf(y);
    for (; *s; s++) {
        const ShGlyph* g = ShGlyphOf(f, *s);
        if (!g) continue;
        if (*s != L' ')
            ShQuad(x - g->ox, y, x - g->ox + g->w, y + g->h, col, (float)g->x / SH_ATLAS_W, (float)g->y / SH_ATLAS_H,
                   (float)(g->x + g->w) / SH_ATLAS_W, (float)(g->y + g->h) / SH_ATLAS_H);
        x += g->adv;
    }
}

static bool ShIn(float x0, float y0, float x1, float y1) {
    return g_shot.mx >= x0 && g_shot.mx < x1 && g_shot.my >= y0 && g_shot.my < y1;
}

// --- the rows
enum { SH_ROW_SLIDER, SH_ROW_LIST, SH_ROW_TOGGLE, SH_ROW_BUTTON };
struct ShRow { int id; int kind; const char* key; const wchar_t* label; };
enum {
    SR_FOCAL = 1, SR_ZOOM, SR_ROLL, SR_SPEED, SR_ISO, SR_CAM_RESET, SR_VISION, SR_GRAIN, SR_FISHEYE,
    SR_DOF, SR_APERTURE, SR_FOCUS,
    SR_FILTER, SR_EXPOSURE, SR_CONTRAST, SR_SATURATION, SR_TEMP, SR_TINT, SR_VIGNETTE, SR_COLOR_RESET,
};
static const ShRow kShRows[3][9] = {
    {{SR_FOCAL, SH_ROW_SLIDER, "ShotFocal", L"FOCAL LENGTH"}, {SR_ZOOM, SH_ROW_SLIDER, "ShotZoom", L"DIGITAL ZOOM"},
     {SR_ROLL, SH_ROW_SLIDER, "ShotRoll", L"ROLL"}, {SR_VISION, SH_ROW_LIST, "ShotVision", L"VISION"},
     {SR_GRAIN, SH_ROW_TOGGLE, "ShotGrain", L"VISION GRAIN"},
     {SR_FISHEYE, SH_ROW_TOGGLE, "ShotFishEye", L"FISH-EYE EFFECT"},
     {SR_ISO, SH_ROW_LIST, "ShotIso", L"ISO"},
     {SR_SPEED, SH_ROW_SLIDER, "ShotSpeed", L"CAMERA SPEED"},
     {SR_CAM_RESET, SH_ROW_BUTTON, "ShotResetCamera", L"RESET CAMERA"}},
    {{SR_DOF, SH_ROW_TOGGLE, "ShotDof", L"DEPTH OF FIELD"}, {SR_APERTURE, SH_ROW_LIST, "ShotAperture", L"APERTURE"},
     {SR_FOCUS, SH_ROW_LIST, "ShotFocus", L"FOCUS"}},
    {{SR_FILTER, SH_ROW_LIST, "ShotFilter", L"FILTER"}, {SR_EXPOSURE, SH_ROW_SLIDER, "ShotExposure", L"EXPOSURE"},
     {SR_CONTRAST, SH_ROW_SLIDER, "ShotContrast", L"CONTRAST"},
     {SR_SATURATION, SH_ROW_SLIDER, "ShotSaturation", L"SATURATION"},
     {SR_TEMP, SH_ROW_SLIDER, "ShotTemperature", L"TEMPERATURE"}, {SR_TINT, SH_ROW_SLIDER, "ShotTint", L"TINT"},
     {SR_VIGNETTE, SH_ROW_SLIDER, "ShotVignette", L"VIGNETTE"},
     {SR_COLOR_RESET, SH_ROW_BUTTON, "ShotResetColor", L"RESET COLOR"}},
};

// A slider's value as 0..1 and back.
static float* ShSlider(int id, float* lo, float* hi, int* logScale) {
    ShSettings& s = g_shot.set;
    *logScale = 0;
    switch (id) {
        case SR_FOCAL:      *lo = 10; *hi = 300; *logScale = 1; return &s.focal;
        case SR_ZOOM:       *lo = 1; *hi = 4; return &s.zoom;
        case SR_ROLL:       *lo = -45; *hi = 45; return &s.roll;
        case SR_SPEED:      *lo = 0.1f; *hi = 10; *logScale = 1; return &s.speed;
        case SR_EXPOSURE:   *lo = -3; *hi = 3; return &s.exposure;
        case SR_CONTRAST:   *lo = 0.5f; *hi = 1.5f; return &s.contrast;
        case SR_SATURATION: *lo = 0; *hi = 2; return &s.saturation;
        case SR_TEMP:       *lo = -1; *hi = 1; return &s.temperature;
        case SR_TINT:       *lo = -1; *hi = 1; return &s.tint;
        case SR_VIGNETTE:   *lo = 0; *hi = 1; return &s.vignette;
    }
    return 0;
}

static float ShToUnit(float v, float lo, float hi, int lg) {
    float t = lg ? logf(v / lo) / logf(hi / lo) : (v - lo) / (hi - lo);
    return t < 0 ? 0 : t > 1 ? 1 : t;
}

static float ShFromUnit(float t, float lo, float hi, int lg) {
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return lg ? lo * powf(hi / lo, t) : lo + (hi - lo) * t;
}

static void ShValueText(int id, wchar_t* out, int n) {
    const ShSettings& s = g_shot.set;
    switch (id) {
        case SR_FOCAL:      _snwprintf(out, n, L"%.0f mm  (%.0f\u00B0)", s.focal, ShFovOf(s.focal)); break;
        case SR_ZOOM:       _snwprintf(out, n, L"%.2fx", s.zoom); break;
        case SR_ROLL:       _snwprintf(out, n, L"%+.0f\u00B0", s.roll); break;
        case SR_SPEED:      _snwprintf(out, n, L"%.2fx", s.speed); break;
        case SR_ISO:        _snwprintf(out, n, L"%d", kShIso[s.iso]); break;
        case SR_VISION: {
            static const char* kKey[SH_N_VISION] = {"ShotVisionNormal", "ShotVisionNight", "ShotVisionThermal", "ShotVisionEmf"};
            static const wchar_t* kDef[SH_N_VISION] = {L"NORMAL", L"NIGHT VISION", L"THERMAL VISION", L"EMF VISION"};
            _snwprintf(out, n, L"%ls", ShT(kKey[g_shot.vision], kDef[g_shot.vision]));
            break;
        }
        case SR_DOF:        _snwprintf(out, n, L"%ls", s.dof ? ShT("ShotOn", L"ON") : ShT("ShotOff", L"OFF")); break;
        case SR_FISHEYE:    _snwprintf(out, n, L"%ls", g_shot.fishEye ? ShT("ShotOn", L"ON") : ShT("ShotOff", L"OFF")); break;
        case SR_GRAIN:      _snwprintf(out, n, L"%ls", g_shot.grain ? ShT("ShotOn", L"ON") : ShT("ShotOff", L"OFF")); break;
        case SR_APERTURE:   _snwprintf(out, n, L"f/%g", kShAperture[s.aperture]); break;
        case SR_FOCUS:      _snwprintf(out, n, L"%ls", s.autofocus ? ShT("ShotFocusMiddle", L"MIDDLE") :
                                                       ShT("ShotFocusPoint", L"POINT CLICKED")); break;
        case SR_FILTER:     _snwprintf(out, n, L"%ls", ShT(kShFilterKey[s.filter], kShFilter[s.filter])); break;
        case SR_EXPOSURE:   _snwprintf(out, n, L"%+.1f EV", s.exposure); break;
        case SR_CONTRAST:   _snwprintf(out, n, L"%.0f%%", s.contrast * 100); break;
        case SR_SATURATION: _snwprintf(out, n, L"%.0f%%", s.saturation * 100); break;
        case SR_TEMP:       _snwprintf(out, n, L"%+.0f", s.temperature * 100); break;
        case SR_TINT:       _snwprintf(out, n, L"%+.0f", s.tint * 100); break;
        case SR_VIGNETTE:   _snwprintf(out, n, L"%.0f%%", s.vignette * 100); break;
        default: out[0] = 0;
    }
    out[n - 1] = 0;
}

static void ShStep(int id, int dir) {
    ShSettings& s = g_shot.set;
    switch (id) {
        case SR_ISO:      s.iso = (s.iso + dir + SH_N_ISO) % SH_N_ISO; return;
        case SR_VISION:   if (g_shot.rendStart >= 0) g_shot.vision = (g_shot.vision + dir + SH_N_VISION) % SH_N_VISION; return;
        case SR_APERTURE: s.aperture = (s.aperture + dir + SH_N_APERTURE) % SH_N_APERTURE; return;
        case SR_FILTER:   s.filter = (s.filter + dir + SH_N_FILTER) % SH_N_FILTER; return;
        case SR_FOCUS:    s.autofocus ^= 1; return;
        case SR_DOF:      s.dof ^= 1; return;
        case SR_FISHEYE:  g_shot.fishEye ^= 1; RsSetFishEye(!g_shot.fishEye); return;
        case SR_GRAIN:    g_shot.grain ^= 1; return;
    }
    float lo, hi;
    int lg;
    if (float* v = ShSlider(id, &lo, &hi, &lg)) *v = ShFromUnit(ShToUnit(*v, lo, hi, lg) + dir * 0.02f, lo, hi, lg);
}

static void ShButton(int id) {
    switch (id) {
        case SR_CAM_RESET:
            memcpy(g_shot.loc, g_shot.startLoc, sizeof g_shot.loc);
            g_shot.pitch = g_shot.startPitch;
            g_shot.yaw = g_shot.startYaw;
            g_shot.set.focal = g_shot.startFocal;
            g_shot.set.zoom = 1.0f;
            g_shot.set.roll = 0.0f;
            g_shot.set.speed = 1.0f;
            g_shot.set.iso = 0;
            g_shot.vision = g_shot.startVision;
            if (g_shot.fishEye != g_shot.fishStart) { g_shot.fishEye = g_shot.fishStart; RsSetFishEye(!g_shot.fishEye); }
            g_shot.grain = 1;
            return;
        case SR_COLOR_RESET: ShColorDefaults(); return;
    }
}

static const DWORD SH_ACCENT = 0xFF9BD14F;   // the goggles' green
static const DWORD SH_BG = 0xD80C0F12, SH_TEXT = 0xFFE6E6E6, SH_DIM = 0xFF8A949C;

// The panel: built (and its clicks handled) from the cursor; returns true if the cursor is on it.
// Its title bar and its help at the bottom move it (dragged with the left button).
static bool ShPanel() {
    const float s = g_shot.fontPx / 19.0f;
    const float pad = floorf(14 * s), rowH = floorf(52 * s), tabH = floorf(34 * s), btnH = floorf(40 * s);
    const float lh = (float)g_shFont.lineH[0], lhs = (float)g_shFont.lineH[1];
    const int tab = g_shot.tab;
    int nRows = 0;
    while (nRows < 9 && kShRows[tab][nRows].id) nRows++;
    // the texts, and the width they need
    const wchar_t* tabs[3] = {ShT("ShotTabCamera", L"CAMERA"), ShT("ShotFocus", L"FOCUS"), ShT("ShotTabColor", L"COLOR")};
    wchar_t take[96], hide[96], quit[96];
    _snwprintf(take, 96, L"%ls  (ENTER)", ShT("ShotTake", L"TAKE SCREENSHOT")); take[95] = 0;
    _snwprintf(hide, 96, L"%ls  (H)", ShT("ShotHide", L"HIDE UI")); hide[95] = 0;
    _snwprintf(quit, 96, L"%ls  (ESC)", ShT("ShotExit", L"EXIT")); quit[95] = 0;
    const wchar_t* help[3] = {ShT("ShotHelp1", L"Right mouse: look around    WASD: move"),
                              ShT("ShotHelp2", L"Q / E: down / up    Shift / Ctrl: faster / slower"),
                              ShT("ShotHelp3", L"Wheel: camera speed    Tab: next tab")};
    const wchar_t* hint = tab != 1 ? 0 : g_shot.set.dof ? ShT("ShotHintFocus", L"Click the picture to focus on that point.")
                                                        : ShT("ShotHintDof", L"Turn DEPTH OF FIELD on to blur by distance.");
    float need = floorf(420 * s) - pad * 2;
    for (const wchar_t* t : tabs) need = fmaxf(need, (ShTextW(t, 0) + floorf(24 * s)) * 3.0f);
    for (int r = 0; r < nRows; r++)
        need = fmaxf(need, ShTextW(ShT(kShRows[tab][r].key, kShRows[tab][r].label), 0) + floorf(190 * s));
    need = fmaxf(need, ShTextW(take, 0) + floorf(24 * s));
    need = fmaxf(need, (fmaxf(ShTextW(hide, 0), ShTextW(quit, 0)) + floorf(24 * s)) * 2.0f + pad);
    for (const wchar_t* t : help) need = fmaxf(need, ShTextW(t, 1));
    if (hint) need = fmaxf(need, ShTextW(hint, 1) + floorf(6 * s));
    const float pw = floorf(need + pad * 2);
    // where it is (moved, then kept on the screen)
    const float yRows0 = pad + lh + pad + tabH + pad;
    const float yHint0 = yRows0 + nRows * rowH;
    const float yButtons0 = yHint0 + (hint ? lhs + pad : 0.0f) + pad * 0.5f;
    const float hy0 = yButtons0 + btnH * 2 + pad * 2;
    const float ph = hy0 + lhs * 3 + pad;
    const float roomX = fmaxf(1.0f, g_shot.w - pw);
    if (g_shot.panelX < 0) {                            // at first: the bottom right corner
        g_shot.panelX = (roomX - floorf(24 * s)) / roomX;
        g_shot.panelY = (g_shot.h - floorf(24 * s)) / (float)g_shot.h;
    }
    if (g_shot.drag == -1 && g_shot.clickHeld) {
        g_shot.panelX = (g_shot.mx - g_shot.grabX) / roomX;
        g_shot.panelY = (g_shot.my - g_shot.grabY + ph) / (float)g_shot.h;
    }
    g_shot.panelX = fmaxf(0.0f, fminf(g_shot.panelX, 1.0f));
    g_shot.panelY = fmaxf(ph / g_shot.h, fminf(g_shot.panelY, 1.0f));
    const float x0 = floorf(g_shot.panelX * roomX), y0 = floorf(g_shot.panelY * g_shot.h - ph), y1 = y0 + ph;
    const float ty = y0 + pad + lh + pad, yRows = y0 + yRows0, yHint = y0 + yHint0, yButtons = y0 + yButtons0;
    const float hy = y0 + hy0;
    const bool onPanel = ShIn(x0, y0, x0 + pw, y1);
    // the title bar and the help: grab the panel
    if (g_shot.click && (ShIn(x0, y0, x0 + pw, ty) || ShIn(x0, hy - pad * 0.5f, x0 + pw, y1))) {
        g_shot.drag = -1;
        g_shot.grabX = g_shot.mx - x0;
        g_shot.grabY = g_shot.my - y0;
        g_shot.click = 0;
    }
    ShQuad(x0, y0, x0 + pw, y1, SH_BG);
    ShQuad(x0, y0, x0 + pw, y0 + floorf(3 * s), SH_ACCENT);
    ShText(x0 + pad, y0 + pad, ShT("ShotTitle", L"SCREENSHOT MODE"), SH_ACCENT);
    // tabs
    const float tw = (pw - pad * 2) / 3.0f;
    for (int i = 0; i < 3; i++) {
        const float a = x0 + pad + tw * i, b = a + tw - floorf(4 * s);
        const bool hov = ShIn(a, ty, b, ty + tabH);
        ShQuad(a, ty, b, ty + tabH, i == tab ? 0x509BD14F : hov ? 0x30FFFFFF : 0x18FFFFFF);
        if (i == tab) ShQuad(a, ty + tabH - floorf(2 * s), b, ty + tabH, SH_ACCENT);
        ShText((a + b) * 0.5f, ty + (tabH - lh) * 0.5f, tabs[i], i == tab ? 0xFFFFFFFF : SH_TEXT, 0, 1);
        if (hov && g_shot.click) { g_shot.tab = i; g_shot.click = 0; }
    }
    // rows
    wchar_t val[96];
    for (int r = 0; r < nRows; r++) {
        const ShRow& row = kShRows[tab][r];
        const wchar_t* label = ShT(row.key, row.label);
        const float ry = yRows + r * rowH, rx0 = x0 + pad, rx1 = x0 + pw - pad;
        const bool hov = ShIn(rx0, ry, rx1, ry + rowH - floorf(4 * s));
        if (row.kind == SH_ROW_BUTTON) {
            const float by0 = ry + floorf(6 * s), by1 = ry + rowH - floorf(8 * s);
            ShQuad(rx0, by0, rx1, by1, hov ? 0x40FFFFFF : 0x20FFFFFF);
            ShText((rx0 + rx1) * 0.5f, (by0 + by1 - lh) * 0.5f, label, SH_TEXT, 0, 1);
            if (hov && g_shot.click) { ShButton(row.id); g_shot.click = 0; }
            continue;
        }
        if (hov) ShQuad(rx0, ry, rx1, ry + rowH - floorf(4 * s), 0x18FFFFFF);
        ShText(rx0 + floorf(6 * s), ry + floorf(4 * s), label, SH_DIM);
        ShValueText(row.id, val, 96);
        const bool disabled = (tab == 1 && row.id != SR_DOF && !g_shot.set.dof) || (row.id == SR_GRAIN && !g_shot.vision);
        const float sy = ry + floorf(4 * s) + lh + floorf(9 * s);   // the second line's middle
        if (row.kind == SH_ROW_SLIDER) {
            float lo, hi;
            int lg;
            float* v = ShSlider(row.id, &lo, &hi, &lg);
            ShText(rx1 - floorf(6 * s), ry + floorf(4 * s), val, SH_TEXT, 0, 2);
            const float sx0 = rx0 + floorf(6 * s), sx1 = rx1 - floorf(6 * s);
            const float t = ShToUnit(*v, lo, hi, lg);
            ShQuad(sx0, sy - floorf(2 * s), sx1, sy + floorf(2 * s), 0x50FFFFFF);
            ShQuad(sx0, sy - floorf(2 * s), sx0 + (sx1 - sx0) * t, sy + floorf(2 * s), SH_ACCENT);
            const float kx = sx0 + (sx1 - sx0) * t, kr = floorf(7 * s);
            ShQuad(kx - kr, sy - kr, kx + kr, sy + kr, g_shot.drag == row.id ? SH_ACCENT : 0xFFFFFFFF);
            if (hov && g_shot.click) { g_shot.drag = row.id; g_shot.click = 0; }
            if (g_shot.drag == row.id && g_shot.clickHeld)
                *v = ShFromUnit((g_shot.mx - sx0) / (sx1 - sx0), lo, hi, lg);
            if (hov && g_shot.wheel) { ShStep(row.id, g_shot.wheel > 0 ? 1 : -1); g_shot.wheel = 0; }
        } else {
            // a list / toggle: the value between two arrows; a click left of the middle goes back
            const bool on = row.id == SR_DOF ? g_shot.set.dof != 0 : row.id == SR_FISHEYE ? g_shot.fishEye != 0 :
                            row.id == SR_GRAIN ? g_shot.grain != 0 : false;
            const DWORD vc = disabled ? SH_DIM : (row.kind == SH_ROW_TOGGLE && on ? SH_ACCENT : SH_TEXT);
            const float mid = (rx0 + rx1) * 0.5f, vy = sy - lh * 0.5f, half = ShTextW(val, 0) * 0.5f + floorf(22 * s);
            ShText(mid, vy, val, vc, 0, 1);
            ShText(mid - half, vy, L"<", vc, 0, 2);
            ShText(mid + half, vy, L">", vc, 0, 0);
            if (hov && g_shot.click) { ShStep(row.id, g_shot.mx < mid ? -1 : 1); g_shot.click = 0; }
            if (hov && g_shot.wheel) { ShStep(row.id, g_shot.wheel > 0 ? 1 : -1); g_shot.wheel = 0; }
        }
    }
    if (hint) ShText(x0 + pad + floorf(6 * s), yHint, hint, SH_DIM, 1);
    // the mode's buttons
    const wchar_t* labels[3] = {take, hide, quit};
    const float bw = (pw - pad * 3) / 2.0f;
    for (int i = 0; i < 3; i++) {
        float bx0, bx1, by0;
        if (i == 0) { bx0 = x0 + pad; bx1 = x0 + pw - pad; by0 = yButtons + floorf(8 * s); }
        else { bx0 = x0 + pad + (i - 1) * (bw + pad); bx1 = bx0 + bw; by0 = yButtons + btnH + floorf(14 * s); }
        const float by1 = by0 + btnH - floorf(6 * s);
        const bool hov = ShIn(bx0, by0, bx1, by1);
        ShQuad(bx0, by0, bx1, by1, i == 0 ? (hov ? 0xFFB4E36A : SH_ACCENT) : hov ? 0x50FFFFFF : 0x28FFFFFF);
        ShText((bx0 + bx1) * 0.5f, (by0 + by1 - lh) * 0.5f, labels[i], i == 0 ? 0xFF101410 : SH_TEXT, 0, 1);
        if (hov && g_shot.click) {
            g_shot.click = 0;
            if (i == 0) g_shot.capture = 1;
            else if (i == 1) { g_shot.uiHidden = 1; g_shot.drag = 0; }
            else ShStop();
        }
    }
    for (int i = 0; i < 3; i++) ShText(x0 + pad, hy + lhs * i, help[i], SH_DIM, 1);
    return onPanel || g_shot.drag == -1;
}

// The panel, the focus mark, the cursor and a message, drawn over the frame.
static void ShDrawUi(IDirect3DDevice9* d) {
    g_shV.clear();
    const float s = g_shot.fontPx / 19.0f;
    bool onPanel = false;
    if (!g_shot.uiHidden) {
        g_shAlpha = 0.75f;
        onPanel = ShPanel();
        g_shAlpha = 1.0f;
        // the focus point (where it shows after the zoom)
        if (g_shot.tab == 1 && g_shot.set.dof) {
            float fx = g_shot.set.autofocus ? 0.5f : g_shot.set.focusX, fy = g_shot.set.autofocus ? 0.5f : g_shot.set.focusY;
            fx = (0.5f + (fx - 0.5f) * g_shot.set.zoom) * g_shot.w;
            fy = (0.5f + (fy - 0.5f) * g_shot.set.zoom) * g_shot.h;
            const float r = floorf(16 * s), t = floorf(2 * s) < 1 ? 1 : floorf(2 * s);
            ShFrame(fx - r, fy - r, fx + r, fy + r, t, 0xC09BD14F);
        }
        // a click on the picture: the focus point
        if (g_shot.click && !onPanel && g_shot.tab == 1 && g_shot.set.dof) {
            g_shot.set.focusX = 0.5f + (g_shot.mx / g_shot.w - 0.5f) / g_shot.set.zoom;
            g_shot.set.focusY = 0.5f + (g_shot.my / g_shot.h - 0.5f) / g_shot.set.zoom;
            g_shot.set.autofocus = 0;
        }
    }
    g_shot.click = 0;
    if (!onPanel && g_shot.wheel) {                     // the wheel off the panel: the camera's speed
        g_shot.set.speed *= powf(1.25f, (float)g_shot.wheel);
        if (g_shot.set.speed < 0.1f) g_shot.set.speed = 0.1f;
        if (g_shot.set.speed > 10.0f) g_shot.set.speed = 10.0f;
    }
    g_shot.wheel = 0;
    if (g_shot.toast[0] && GetTickCount() - g_shot.toastAt < 4000) {
        const float tw = ShTextW(g_shot.toast, 0) + floorf(32 * s), th = g_shFont.lineH[0] + floorf(16 * s);
        const float tx = (g_shot.w - tw) * 0.5f, ty = g_shot.h - th - floorf(40 * s);
        ShQuad(tx, ty, tx + tw, ty + th, SH_BG);
        ShQuad(tx, ty, tx + floorf(3 * s), ty + th, SH_ACCENT);
        ShText(g_shot.w * 0.5f, ty + floorf(8 * s), g_shot.toast, SH_TEXT, 0, 1);
    }
    if (!g_shot.uiHidden && !g_shot.down[SH_IK_RMB]) {   // the cursor: an arrow of quads
        const float cx = floorf(g_shot.mx), cy = floorf(g_shot.my), u = s < 1 ? 1 : floorf(s + 0.5f);
        for (int i = 0; i < 14; i++) {
            const float w = (i < 10 ? i : 10 - (i - 10) * 2) * u;
            if (w <= 0) continue;
            ShQuad(cx - u, cy + i * u - u, cx + w + u, cy + (i + 1) * u + u, 0xFF000000);
        }
        for (int i = 0; i < 14; i++) {
            const float w = (i < 10 ? i : 10 - (i - 10) * 2) * u;
            if (w <= 0) continue;
            ShQuad(cx, cy + i * u, cx + w, cy + (i + 1) * u, 0xFFFFFFFF);
        }
    }
    if (g_shV.empty()) return;
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    d->SetRenderState(D3DRS_LIGHTING, FALSE);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    d->SetVertexShader(0);
    d->SetPixelShader(0);
    d->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
    d->SetTexture(0, g_shot.font);
    d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, (UINT)g_shV.size() / 3, g_shV.data(), sizeof(ShV));
    d->SetTexture(0, 0);
}

// The colour pass from the scene's copy into 'rt'.
static HRESULT ShGrade(IDirect3DDevice9* d, IDirect3DSurface9* rt) {
    const ShSettings& s = g_shot.set;
    const float iso = (float)kShIso[s.iso] / 100.0f;
    const float stops = log2f(iso);                     // 0 .. 6
    float c[16] = {
        powf(2.0f, s.exposure), s.contrast, s.saturation, s.vignette,
        s.temperature, s.tint, stops * 0.012f, g_shot.grainSeed,
        s.zoom, (float)s.filter, (float)g_shot.w / (float)g_shot.h, powf(2.0f, stops * 0.2f),
        (float)g_shot.w, (float)g_shot.h, 0.0f, 0.0f};
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    const HRESULT hr = Pass(rt, g_shot.w, g_shot.h, g_shot.psGrade, g_shot.scene, 0, c, 4);
    d->SetTexture(0, 0);
    d->SetTexture(1, 0);
    return hr;
}

// --- the PNG (Windows Imaging Component, loaded at run time)
static const GUID kShClsidWic = {0xcacaf262, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
static const GUID kShIidWic = {0xec5ec8a9, 0xc395, 0x4314, {0x9c, 0x77, 0x54, 0xd7, 0xa9, 0x35, 0xff, 0x70}};
static const GUID kShPng = {0x1b7cfaf4, 0x713f, 0x473c, {0xbb, 0xcd, 0x61, 0x37, 0x42, 0x5f, 0xae, 0xaf}};
static const GUID kShBgr24 = {0x6fddc324, 0x4e03, 0x4bfe, {0xb1, 0x85, 0x3d, 0x77, 0x76, 0x8d, 0xc9, 0x0c}};

struct ShSave { wchar_t path[MAX_PATH]; char name[96]; UINT w, h; BYTE* bgr; };

static DWORD WINAPI ShSaveThread(void* p) {
    ShSave* job = (ShSave*)p;
    typedef HRESULT (WINAPI* CoInit_t)(void*, DWORD);
    typedef HRESULT (WINAPI* CoCreate_t)(REFCLSID, IUnknown*, DWORD, REFIID, void**);
    typedef void (WINAPI* CoUninit_t)();
    HMODULE ole = LoadLibraryA("ole32.dll");
    CoInit_t coInit = ole ? (CoInit_t)GetProcAddress(ole, "CoInitializeEx") : 0;
    CoCreate_t coCreate = ole ? (CoCreate_t)GetProcAddress(ole, "CoCreateInstance") : 0;
    CoUninit_t coUninit = ole ? (CoUninit_t)GetProcAddress(ole, "CoUninitialize") : 0;
    HRESULT hr = E_FAIL;
    if (coInit && coCreate && coUninit && SUCCEEDED(coInit(0, 0 /* COINIT_MULTITHREADED */))) {
        IWICImagingFactory* f = 0;
        IWICStream* st = 0;
        IWICBitmapEncoder* enc = 0;
        IWICBitmapFrameEncode* fr = 0;
        hr = coCreate(kShClsidWic, 0, CLSCTX_INPROC_SERVER, kShIidWic, (void**)&f);
        if (SUCCEEDED(hr)) hr = f->CreateStream(&st);
        if (SUCCEEDED(hr)) hr = st->InitializeFromFilename(job->path, GENERIC_WRITE);
        if (SUCCEEDED(hr)) hr = f->CreateEncoder(kShPng, 0, &enc);
        if (SUCCEEDED(hr)) hr = enc->Initialize(st, WICBitmapEncoderNoCache);
        if (SUCCEEDED(hr)) hr = enc->CreateNewFrame(&fr, 0);
        if (SUCCEEDED(hr)) hr = fr->Initialize(0);
        if (SUCCEEDED(hr)) hr = fr->SetSize(job->w, job->h);
        WICPixelFormatGUID fmt = kShBgr24;
        if (SUCCEEDED(hr)) hr = fr->SetPixelFormat(&fmt);
        if (SUCCEEDED(hr) && memcmp(&fmt, &kShBgr24, sizeof fmt)) hr = E_FAIL;
        const UINT stride = job->w * 3;
        if (SUCCEEDED(hr)) hr = fr->WritePixels(job->h, stride, stride * job->h, job->bgr);
        if (SUCCEEDED(hr)) hr = fr->Commit();
        if (SUCCEEDED(hr)) hr = enc->Commit();
        if (fr) fr->Release();
        if (enc) enc->Release();
        if (st) st->Release();
        if (f) f->Release();
        coUninit();
    }
    if (SUCCEEDED(hr)) RLog("screenshot mode: saved Screenshots\\%s (%ux%u)", job->name, job->w, job->h);
    else {
        RLog("screenshot mode: Screenshots\\%s not saved (%08lX)", job->name, (unsigned long)hr);
        DeleteFileW(job->path);
    }
    free(job->bgr);
    free(job);
    InterlockedDecrement(&g_shot.saving);
    return 0;
}

// The level's name (its package): "01_Lighthouse" from "LevelInfo 01_Lighthouse.LevelInfo0".
static void ShLevelName(char* out, int n) {
    out[0] = 0;
    wchar_t buf[256];
    void* info = LoLevelInfo();
    if (!info || !ObjName(info, buf, 256)) return;
    const wchar_t* a = wcschr(buf, L' ');
    a = a ? a + 1 : buf;
    int k = 0;
    for (; *a && *a != L'.' && k < n - 1; a++)
        if ((*a >= L'0' && *a <= L'9') || (*a >= L'A' && *a <= L'Z') || (*a >= L'a' && *a <= L'z') || *a == L'_')
            out[k++] = (char)*a;
    out[k] = 0;
}

static void ShCapture(IDirect3DDevice9* d) {
    g_shot.capture = 0;
    if (g_shot.saving > 2) {
        _snwprintf(g_shot.toast, 199, L"%ls", ShT("ShotBusy", L"STILL SAVING, TRY AGAIN"));
        g_shot.toastAt = GetTickCount();
        return;
    }
    const UINT w = g_shot.w, h = g_shot.h;
    if (!g_shot.cap && SUCCEEDED(d->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                                  &g_shot.cap, 0)))
        g_shot.cap->GetSurfaceLevel(0, &g_shot.capSurf);
    if (!g_shot.capSys)
        d->CreateOffscreenPlainSurface(w, h, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &g_shot.capSys, 0);
    bool ok = g_shot.capSurf && g_shot.capSys && SUCCEEDED(ShGrade(d, g_shot.capSurf)) &&
              SUCCEEDED(d->GetRenderTargetData(g_shot.capSurf, g_shot.capSys));
    BYTE* bgr = ok ? (BYTE*)malloc((size_t)w * h * 3) : 0;
    D3DLOCKED_RECT lr;
    if (bgr && SUCCEEDED(g_shot.capSys->LockRect(&lr, 0, D3DLOCK_READONLY))) {
        for (UINT y = 0; y < h; y++) {
            const BYTE* s = (const BYTE*)lr.pBits + y * lr.Pitch;
            BYTE* o = bgr + (size_t)y * w * 3;
            for (UINT x = 0; x < w; x++, s += 4, o += 3) { o[0] = s[0]; o[1] = s[1]; o[2] = s[2]; }
        }
        g_shot.capSys->UnlockRect();
    } else {
        free(bgr);
        bgr = 0;
    }
    if (!bgr) {
        RLog("screenshot mode: the picture could not be read back");
        _snwprintf(g_shot.toast, 199, L"%ls", ShT("ShotFailed", L"SCREENSHOT FAILED"));
        g_shot.toastAt = GetTickCount();
        return;
    }
    ShSave* job = (ShSave*)calloc(1, sizeof(ShSave));
    char dir[MAX_PATH], level[64];
    SystemDir(dir, MAX_PATH);
    strncat(dir, "Screenshots", MAX_PATH - strlen(dir) - 1);
    CreateDirectoryA(dir, 0);
    ShLevelName(level, sizeof level);
    SYSTEMTIME t;
    GetLocalTime(&t);
    snprintf(job->name, sizeof job->name, "SCCT_%s%s%04u-%02u-%02u_%02u-%02u-%02u.png", level, level[0] ? "_" : "",
             t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    char full[MAX_PATH];
    snprintf(full, sizeof full, "%s\\%s", dir, job->name);
    for (int i = 2; GetFileAttributesA(full) != INVALID_FILE_ATTRIBUTES && i < 100; i++) {   // (two in one second)
        char* dot = strrchr(job->name, '.');
        if (dot) snprintf(dot, sizeof job->name - (dot - job->name), "_%d.png", i);
        snprintf(full, sizeof full, "%s\\%s", dir, job->name);
    }
    MultiByteToWideChar(CP_ACP, 0, full, -1, job->path, MAX_PATH);
    job->w = w; job->h = h; job->bgr = bgr;
    InterlockedIncrement(&g_shot.saving);
    HANDLE th = CreateThread(0, 0, ShSaveThread, job, 0, 0);
    if (th) CloseHandle(th);
    else { InterlockedDecrement(&g_shot.saving); free(bgr); free(job); return; }
    _snwprintf(g_shot.toast, 199, L"%ls  Screenshots\\%hs", ShT("ShotSaved", L"SAVED"), job->name);
    g_shot.toastAt = GetTickCount();
}

// glow_fix.inc H_Present, right before the frame is presented: the mode's picture and panel over
// it (the HUD, the menus and the subtitles under it).
static void Shot_OnPresent(IDirect3DDevice9* d) {
    if (!g_shot.active) return;
    if (g_shot.randHeld)                                  // (the next frame's random picks as this one's)
        if (DWORD* seed = ShRandSeed()) *seed = g_shot.randSeed;
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = g_shot.last.QuadPart ? (float)((double)(now.QuadPart - g_shot.last.QuadPart) / freq.QuadPart) : 0.0f;
    g_shot.last = now;
    if (dt < 0.0f || dt > 0.1f) dt = 0.0f;
    if (GameIsLoading() || VideoIsActive()) { ShStop(); return; }
    ShMoveCamera(dt);
    if (!g_shot.sceneOk || !g_shot.dev || g_shot.dev != d || !Common_Ensure(d)) return;
    if (d->TestCooperativeLevel() != D3D_OK) return;
    IDirect3DSurface9* bb = 0;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
    g_shot.grainSeed = (float)(GetTickCount() % 1000) * 0.618f;
    bool wasInternal = g_internal;
    g_internal = true;
    IDirect3DSurface9 *oldRT = 0, *oldDS = 0;           // (not in the state block)
    d->GetRenderTarget(0, &oldRT);
    d->GetDepthStencilSurface(&oldDS);
    g_b.sb->Capture();
    SetCommonState(d);
    if (g_shot.capture) ShCapture(d);
    SetCommonState(d);
    ShGrade(d, bb);
    o_SetRenderTarget(d, 0, bb);
    D3DVIEWPORT9 vp = {0, 0, g_shot.w, g_shot.h, 0.0f, 1.0f};
    d->SetViewport(&vp);
    ShDrawUi(d);
    if (oldRT) o_SetRenderTarget(d, 0, oldRT);           // (first: it resets the viewport)
    o_SetDepthStencilSurface(d, oldDS);
    g_b.sb->Apply();
    REL(oldRT);
    REL(oldDS);
    g_internal = wasInternal;
    bb->Release();
}

// VISION GRAIN off: the grain of night vision, EMF vision (an overlay added over the picture, the
// noise texture on stage 0) and thermal vision (in its picture, stage 2) made even. Each pass puts
// its grain's place on the screen in two vertex shader constants, (x scale, y scale, offset, -) a
// row, rolled each frame (a turn, two offsets: remaster.cpp kNoiseSites): their scales made 0, every
// pixel reads the noise at one place; and the noise's smallest mip (MAXMIPLEVEL, put back after the
// pass's draw) is its average: no grain, the picture as bright as with it.
struct ShGrainPass { DWORD constSite, drawSite; BYTE drawOp[6]; DWORD stage; };
static const ShGrainPass kShGrain[3] = {
    {0x10CA267D, 0x10CA27AC, {0xFF, 0x91, 0x44, 0x01, 0x00, 0x00}, 0},   // night vision: DrawPrimitive
    {0x10C9B06C, 0x10C9B1C1, {0xFF, 0x90, 0x44, 0x01, 0x00, 0x00}, 2},   // thermal: DrawPrimitive
    {0x10C9A3A9, 0x10C9A49B, {0xFF, 0x91, 0x48, 0x01, 0x00, 0x00}, 0},   // EMF: DrawIndexedPrimitive
};

static bool ShGrainOff() { return g_shot.active && !g_shot.grain; }

static HRESULT __stdcall H_ShGrainConst(IDirect3DDevice9* d, UINT reg, const float* c, UINT n) {
    if (!ShGrainOff() || n != 2 || !c) return d->SetVertexShaderConstantF(reg, c, n);
    float k[8];
    memcpy(k, c, sizeof k);
    k[0] = k[1] = k[4] = k[5] = 0.0f;
    return d->SetVertexShaderConstantF(reg, k, n);
}

template <int P>
static void ShGrainMip(IDirect3DDevice9* d, DWORD* old) {
    if (old[1]) d->SetSamplerState(kShGrain[P].stage, D3DSAMP_MAXMIPLEVEL, old[0]);
    else if (d->GetSamplerState(kShGrain[P].stage, D3DSAMP_MAXMIPLEVEL, old) == D3D_OK) {
        old[1] = 1;
        d->SetSamplerState(kShGrain[P].stage, D3DSAMP_MAXMIPLEVEL, 15);
    }
}

template <int P>
static HRESULT __stdcall H_ShGrainDraw(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT a, UINT b) {
    if (!ShGrainOff()) return d->DrawPrimitive(t, a, b);
    DWORD old[2] = {0, 0};
    ShGrainMip<P>(d, old);
    const HRESULT hr = d->DrawPrimitive(t, a, b);
    if (old[1]) ShGrainMip<P>(d, old);
    return hr;
}

static HRESULT __stdcall H_ShGrainDrawIndexed(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT base, UINT lo, UINT nv,
                                              UINT start, UINT count) {
    if (!ShGrainOff()) return d->DrawIndexedPrimitive(t, base, lo, nv, start, count);
    DWORD old[2] = {0, 0};
    ShGrainMip<2>(d, old);
    const HRESULT hr = d->DrawIndexedPrimitive(t, base, lo, nv, start, count);
    if (old[1]) ShGrainMip<2>(d, old);
    return hr;
}

static void ShApplyGrainHooks() {
    static const BYTE kConstOp[6] = {0xFF, 0x91, 0x78, 0x01, 0x00, 0x00};   // call [ecx+178h] (SetVertexShaderConstantF)
    void* const draws[3] = {(void*)H_ShGrainDraw<0>, (void*)H_ShGrainDraw<1>, (void*)H_ShGrainDrawIndexed};
    for (int p = 0; p < 3; p++) {
        const ShGrainPass& g = kShGrain[p];
        if (!Check(g.constSite, kConstOp, 6) || !Check(g.drawSite, g.drawOp, 6)) {
            RLog("screenshot mode: vision grain pass %d changed by another mod, its grain always shown", p);
            continue;
        }
        static const BYTE nop = 0x90;
        PatchRel32(g.constSite, 0xE8, (void*)H_ShGrainConst);
        WriteMem(VA(g.constSite) + 5, &nop, 1);
        PatchRel32(g.drawSite, 0xE8, draws[p]);
        WriteMem(VA(g.drawSite) + 5, &nop, 1);
    }
}

static void ApplyScreenshotHooks() {
    if (!g_cfg.screenshotMode) return;
    g_shot.grain = 1;
    ShApplyGrainHooks();
    const DWORD cur = *(DWORD*)VA(SH_VP_VTBL_INPUT);
    if (cur != VA(SH_FUNC_INPUT)) RLog("screenshot mode: viewport input changed by another mod (chained)");
    if (!cur) { g_cfg.screenshotMode = 0; return; }
    o_ShInput = (ShInputFn)cur;
    const DWORD hook = (DWORD)(void*)H_ShInput;
    WriteMem(VA(SH_VP_VTBL_INPUT), &hook, 4);
}
