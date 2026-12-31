// ------------------------------------------------------------------------------------------------
// Remaster.dll - Splinter Cell: Chaos Theory PC v1.05.157 (Steam and Ubisoft Connect).
//
// Installed as AVIFIL32.dll next to splintercell3.exe (EXE is not modified). On the first
// Direct3DCreate9 call: glow / bloom, pyramid size, camera sway, optional fisheye
// disable, hanging lamps / cables, 4K Bink.
// Settings: Remaster.ini next to the DLL. Optional [Localization] DisplayDialogs overlay,
// DialogShowVideos Bink transcript, and DialogShowBarks P_Barks Play_* cues.
//
// :copyright: (c) 2026 by Dominik Wojtasik.
// :license: MIT, see LICENSE for more details.
// ------------------------------------------------------------------------------------------------
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <d3dcompiler.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define REMASTER_VERSION "2.2.2"   // (also remaster.rc, Remaster_Version, scct/__init__.py)

// ------------------------------------------------------------------------------------------------
// Config
// ------------------------------------------------------------------------------------------------
// [ColorCorrection]'s views: their keys' prefixes (the normal view's keys have none)
enum { CC_VIEW_NORMAL, CC_VIEW_NIGHT, CC_VIEW_THERMAL, CC_VIEW_EMF };
static const char* const CC_VIEW_PREFIX[4] = {"", "NightVision", "ThermalVision", "EMFVision"};

struct Config {
    int   enhanced;        // Enhanced SCCT installed (System\plugins\EnhancedSCCT.asi): its fixes are left to it
    int   overrideBloom;   // [Mods] OverrideBloomAndPyramid: our bloom / pyramid, not Enhanced SCCT's glow
    float noiseRateScale;  // [Mods] VisionNoiseRateScale: vision grain rate = Enhanced SCCT's 30 Hz x this
                           // (0 = every frame, as the original game)
    int   enabled;
    int   fixDownsample;   // anti-aliased reduction of the scene before the game builds its glow
    int   smoothUpsample;  // cubic B-spline upsampling of composited glow levels
    int   modernHDR;       // replace the HDR glow by the bloom chain below
    float intensity;
    float weight[4];       // weights of the 256/128/64/32-equivalent levels
    float fineWeight;      // weight of the two levels finer than the 256-equivalent level
    float radius;          // tent radius in source texels for upsampling
    int   karis;           // Karis average on the first downsample (anti-flicker)
    int   outputDivisor;   // final bloom texture = screen / outputDivisor (2 or 4)
    int   fixLuminance;    // feed the game's 256x256 chain (eye adaptation) from the filtered result
    int   fp16;
    int   pyramidSize;
    int   reduceThermalBloom;   // [Pyramid] ReduceThermalBlooming: thermal coarse glow levels follow Size
    int   disableCargoSway; // 1 = clear ALevelInfo::bCameraRocking (cargo ship)
    int   disableFishEye;   // 1 = no fisheye warp on NV / thermal / optic / cam goggles
    int   aimingDof;           // [Effects] ApplyDoFToAiming: depth of field while aiming
    float aimingDofStrength;   // ... DepthOfFieldStrength: blur radius x this
    int   ocean;               // [Effects] ImprovedOcean (REMASTER tab, GRAPHICS): the sea drawn with waves of ours (ocean.inc)
    int   footprints;          // [Effects] Footprints (REMASTER tab, GRAPHICS): prints in sand, gravel, mud, snow (footprints.inc): 0 off, 1 on, 2 on and warm in thermal vision
    float dofFppMult;          // ... FPPDoFStrengthMultiplier: x this for the always-on first person blur (not aiming)
    int   fieldOfView;         // [Camera] FieldOfView: the player's field of view (degrees, horizontal at 16:9)
    float aimingDofFocusMs;    // ... DepthOfFieldFocusTime: ms for the focus to move (0 = instant)
    float dofFocusStart;       // ... DepthOfFieldFocusStartDepth / EndDepth: depth steps (linearized, 0..1)
    float dofFocusEnd;         //     the focus time grows from (0 ms) / reaches DepthOfFieldFocusTime at
    int   dofCameras;          // ... ApplyDoFToCameras: in the EEV, sticky camera and optic cable views
    int   dofFirstPerson;      // ... ApplyDoFToFirstPersonMode: all the time in first person (at Sam's eyes)
    int   dofOn;               // any of the three (dof.inc's hooks are installed)
    // [ColorCorrection], per view (CC_VIEW_*: normal, night vision, thermal, EMF; keys CC_VIEW_PREFIX):
    int   ccExposure[4];       // ... Exposure: EV x 10 (-20..20)
    int   ccGamma[4];          // ... Gamma: x 10 (-10..10; up: brighter mid-tones)
    int   ccContrast[4];       // ... Contrast: % (50..150)
    int   ccSaturation[4];     // ... Saturation: % (0..200)
    int   ccTemperature[4];    // ... Temperature: -100 (cold) .. 100 (warm)
    float pistolReticleSettleMult;  // 0 = always focused, 1 = original
    float rifleReticleSettleMult;   // 0 = always focused, 1 = original
    float pistolMovePenaltyMult;    // reticle spread while moving: 0 = none, 1 = original
    float rifleMovePenaltyMult;
    float pistolAccuracyBase;       // focused spread floor (crouched: x0.6 by the game)
    float rifleAccuracyBase;
    int   highFpsTickrate; // Hz for hanging-lamp / cable Tick; 0 = original high-FPS dt
    int   enableCustomLoadouts;      // 1 = CUSTOM entry + amount editor on the briefing loadout
    int   customMaxRifleAmmo;        // custom loadout limits; ammo in rounds
    int   customMaxPistolAmmo;
    int   customMaxShotgunAmmo;
    int   customMaxSniperAmmo;
    int   customMaxGadgets;
    int   customMaxGrenades;         // frag / flash / smoke grenades
    int   customMaxMines;            // wall mines
    int   opsatStatistics;           // 1 = MISSION STATISTICS in the OPSAT (live mission statistics page)
    int   opsatCentering;            // 1 = OPSAT main menu centered in its panel
    int   fixBathhouseVent;          // 1 = Bathhouse vent room sightings not counted as identified
    int   fixParticleSorting;        // 1 = particles drawn after the translucent meshes of their group
    int   fixMoonNightVision;        // 1 = Seoul 2's moon drawn in night vision
    int   reactiveShoulderLight;     // 1 = shoulder light: default / yellow visible / red identified
    int   shoulderYellowHue;         // Unreal hue 0-255 for visible (orange)
    int   shoulderRedHue;            // Unreal hue 0-255 for identified
    int   shoulderSaturation;        // 0 = full colour .. 255 = white
    int   shoulderVisibleLevel;      // 1-4: VisBarely / Partially / Mostly / FullyThreshold for yellow
    int   gogglesCustom;             // 1 = the suit lights in gogglesLightColor (shoulder_light.inc), 0 = the game's own
    DWORD gogglesLightColor;         // RRGGBB (Default: SUIT_OWN_COLOR, the settings page's sliders)
    int   blacklistIndicators;       // suit lights by visibility: 0 = off, 1 = dim when seen, 2 = dim when hidden
    int   skipPressAnyKey;           // 1 = no PRESS ANY KEY TO CONTINUE after a level has loaded
    int   customDifficulties;        // 1 = HARDCORE and REALISTIC new game difficulties
    int   minimalHud;                // 1 = only the interaction box and the gadget selection
    int   firstPersonMode;           // 1 = first person camera (SplinterCell3Settings.ini in memory)
    int   screenshotMode;            // 1 = screenshot mode (screenshot.inc)
    int   screenshotKey;             // its key: kShotKeys' (ScreenshotModeKey, F2 by default)
    int   displayDialogs;   // 1 = overlay spoken P_* loc lines at the bottom of the screen
    char  textLangOverride[8];       // [Localization] OverrideTextLanguage; empty = Settings.ini
    char  audioLangOverride[8];      // [Localization] OverrideAudioLanguage; empty = Settings.ini
    char  dialogLangOverride[8];     // overlay only; empty = text language
    int   hideSpeakerName;
    int   dialogSpeakerTrim;         // 1 = Role_Name -> Name
    int   displaySpeakerCueGuess;    // 1 = missing loc speaker -> 3-letter cue shortcut
    int   dialogShowEchelonComms;    // 1 = also overlay _Communications (COM_) lines
    int   dialogShowInterrogations;  // 1 = overlay P_*_Int / Interro lines
    int   dialogShowVideos;          // 1 = overlay JSON transcript during Bink videos
    int   dialogShowBarks;           // 1 = overlay P_Barks Play_* NPC / leftover cues
    int   dialogOnlyNative;          // DisplayOnlyNativeDialogs: in-game only the lines spoken in a native language
    int   dialogOnMinimalHud;        // AllowInGameSubtitlesOnMinimalHud: 1 = in-game subtitles also with the minimal HUD
    int   dialogBgAlpha;             // 0 = none, 1-255 = background alpha
    DWORD dialogBgColor;
    float dialogPadPct;
    int   dialogMaxWidthPct;  // max overlay line width as % of backbuffer
    int   dialogFontSize;
    int   dialogBold;
    int   dialogAlpha;               // 0 = invisible, 1-255 = text alpha
    DWORD dialogColor;
    int   dialogOutlinePx;           // 0 = no outline
    DWORD dialogOutlineColor;
    int   dialogOutlineAlpha;        // 0 = invisible, 1-255 = outline alpha (x the text's)
    int   dialogVideoFontSize;
    int   dialogVideoBold;
    int   dialogVideoAlpha;
    DWORD dialogVideoColor;
    int   dialogVideoOutlinePx;      // 0 = no outline
    DWORD dialogVideoOutlineColor;
    int   dialogVideoOutlineAlpha;
    int   dialogVideoBgAlpha;
    DWORD dialogVideoBgColor;
    DWORD dialogSpeakerColor[12];
    int   dialogSpeakerColorsEnabled; // 1 = colour SPEAKER: from DialogSpeakerColors
    int   dialogSpeakerColors;        // 1 = per-speaker colours, 0 = first colour only
    int   dialogMatchLineColor;       // 1 = body uses the speaker colour too
    int   dialogSpeakerColorN;
    int   reflQuality;                // [Effects] ReflectionQuality: flat reflections' size, % of the scene's (0: off, the game's cubemaps)
    int   splitLayout;                // [SplitScreen] Layout: 0 off, 1 vertical, 2 horizontal (split_screen.inc)
    int   splitSharedSounds;          // [SplitScreen] SharedSounds: 1 sounds both games play once, 0 off
};
static void LoadDialogConfig(const char* ini);
static void LoLoadLocKeys();   // loadout.inc: Localization\Remastered.<lang>
static Config g_cfg;

static const int BASE_WIDTH = 256;   // width of the original glow base level

static float IniF(const char* sec, const char* key, float def, const char* ini) {
    char buf[64], d[64];
    snprintf(d, sizeof d, "%g", def);
    GetPrivateProfileStringA(sec, key, d, buf, sizeof buf, ini);
    return (float)atof(buf);
}

// [Effects] ReflectionQuality: one of 100, 75, 50, 25, 0 (the nearest; below 13: off).
static int ReflQualityStep(int q) { return q >= 88 ? 100 : q >= 63 ? 75 : q >= 38 ? 50 : q >= 13 ? 25 : 0; }

static int IniI(const char* sec, const char* key, int def, const char* ini) {
    return GetPrivateProfileIntA(sec, key, def, ini);
}

// The keys the screenshot mode can be on ([Gameplay] ScreenshotModeKey: name; the settings page's
// SCREENSHOT MODE KEY, bound by a key press): the function keys, the letters and digits (not the
// mode's own: W A S D Q E H), the numeric pad's digits, the editing keys, Pause and Scroll Lock (the
// game's key codes: the virtual keys').
struct ShotKey { const char* name; const wchar_t* label; int vk; };
static const ShotKey kShotKeys[] = {
    {"F1", L"F1", VK_F1}, {"F2", L"F2", VK_F2}, {"F3", L"F3", VK_F3}, {"F4", L"F4", VK_F4},
    {"F5", L"F5", VK_F5}, {"F6", L"F6", VK_F6}, {"F7", L"F7", VK_F7}, {"F8", L"F8", VK_F8},
    {"F9", L"F9", VK_F9}, {"F10", L"F10", VK_F10}, {"F11", L"F11", VK_F11}, {"F12", L"F12", VK_F12},
    {"B", L"B", 'B'}, {"C", L"C", 'C'}, {"F", L"F", 'F'}, {"G", L"G", 'G'}, {"I", L"I", 'I'}, {"J", L"J", 'J'},
    {"K", L"K", 'K'}, {"L", L"L", 'L'}, {"M", L"M", 'M'}, {"N", L"N", 'N'}, {"O", L"O", 'O'}, {"P", L"P", 'P'},
    {"R", L"R", 'R'}, {"T", L"T", 'T'}, {"U", L"U", 'U'}, {"V", L"V", 'V'}, {"X", L"X", 'X'}, {"Y", L"Y", 'Y'},
    {"Z", L"Z", 'Z'},
    {"0", L"0", '0'}, {"1", L"1", '1'}, {"2", L"2", '2'}, {"3", L"3", '3'}, {"4", L"4", '4'},
    {"5", L"5", '5'}, {"6", L"6", '6'}, {"7", L"7", '7'}, {"8", L"8", '8'}, {"9", L"9", '9'},
    {"NumPad0", L"NUM 0", VK_NUMPAD0}, {"NumPad1", L"NUM 1", VK_NUMPAD1}, {"NumPad2", L"NUM 2", VK_NUMPAD2},
    {"NumPad3", L"NUM 3", VK_NUMPAD3}, {"NumPad4", L"NUM 4", VK_NUMPAD4}, {"NumPad5", L"NUM 5", VK_NUMPAD5},
    {"NumPad6", L"NUM 6", VK_NUMPAD6}, {"NumPad7", L"NUM 7", VK_NUMPAD7}, {"NumPad8", L"NUM 8", VK_NUMPAD8},
    {"NumPad9", L"NUM 9", VK_NUMPAD9},
    {"Insert", L"INSERT", VK_INSERT}, {"Delete", L"DELETE", VK_DELETE}, {"Home", L"HOME", VK_HOME},
    {"End", L"END", VK_END}, {"PageUp", L"PAGE UP", VK_PRIOR}, {"PageDown", L"PAGE DOWN", VK_NEXT},
    {"Pause", L"PAUSE", VK_PAUSE}, {"ScrollLock", L"SCROLL LOCK", VK_SCROLL},
};
static const int SHOT_KEY_N = (int)(sizeof kShotKeys / sizeof kShotKeys[0]);
static const int SHOT_KEY_DEFAULT = 1;   // F2

static int ShotKeyFind(int vk) {        // -1: not one of them
    for (int i = 0; i < SHOT_KEY_N; i++)
        if (kShotKeys[i].vk == vk) return i;
    return -1;
}

static int ShotKeyIndex(int vk) {
    const int i = ShotKeyFind(vk);
    return i < 0 ? SHOT_KEY_DEFAULT : i;
}

// Remaster.log next to the DLL lists the hooks that could not be installed on this game build,
// and errors.
static char g_logPath[MAX_PATH];

static void RLog(const char* fmt, ...) {
    if (!g_logPath[0]) return;
    FILE* f = fopen(g_logPath, "ab");
    if (!f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(f, "%02d:%02d:%02d.%03d ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputs("\r\n", f);
    fclose(f);
}

// A crash (access violation, illegal instruction, stack overflow...) is written
// to the log: where (module + offset) and the return addresses into the game's modules and this
// DLL found on the stack. First-chance, so before the game's own handler shows its dialog; the
// same address only once, 10 at most.
static LONG CALLBACK CrashLog(EXCEPTION_POINTERS* ep) {
    const DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION &&
        code != EXCEPTION_STACK_OVERFLOW && code != EXCEPTION_INT_DIVIDE_BY_ZERO && code != EXCEPTION_PRIV_INSTRUCTION)
        return EXCEPTION_CONTINUE_SEARCH;
    static void* s_seen[10];
    static int s_n;
    void* at = ep->ExceptionRecord->ExceptionAddress;
    for (int i = 0; i < s_n; i++) if (s_seen[i] == at) return EXCEPTION_CONTINUE_SEARCH;
    if (s_n >= 10) return EXCEPTION_CONTINUE_SEARCH;
    s_seen[s_n++] = at;
    auto where = [](DWORD a, char* buf, int n) {
        HMODULE m = 0;
        char name[MAX_PATH] = "?";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)a, &m) && m) {
            GetModuleFileNameA(m, name, MAX_PATH);
            const char* b = strrchr(name, '\\');
            _snprintf(buf, n, "%s+%lX", b ? b + 1 : name, (unsigned long)(a - (DWORD)m));
        } else _snprintf(buf, n, "%08lX", (unsigned long)a);
        buf[n - 1] = 0;
        return m != 0;
    };
    char w[128], st[1024] = "";
    where((DWORD)at, w, sizeof(w));
    const DWORD* sp = (const DWORD*)ep->ContextRecord->Esp;
    int found = 0;
    for (int i = 0; i < 512 && found < 12; i++) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(sp + i, &mi, sizeof(mi)) || mi.State != MEM_COMMIT) break;
        const DWORD v = sp[i];
        MEMORY_BASIC_INFORMATION mv;
        if (v < 0x10000 || !VirtualQuery((void*)v, &mv, sizeof(mv)) || mv.State != MEM_COMMIT ||
            !(mv.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) continue;
        char r[96];
        if (!where(v, r, sizeof(r))) continue;
        const size_t l = strlen(st);
        _snprintf(st + l, sizeof(st) - l, " %s", r);
        st[sizeof(st) - 1] = 0;
        found++;
    }
    RLog("CRASH? exception %08lX at %s (address %p, reading %p); stack:%s", (unsigned long)code, w, at,
         ep->ExceptionRecord->NumberParameters > 1 ? (void*)ep->ExceptionRecord->ExceptionInformation[1] : 0, st);
    return EXCEPTION_CONTINUE_SEARCH;
}

// Enhanced SCCT is installed: System\plugins\EnhancedSCCT.asi next to the EXE.
static bool EnhancedInstalled() {
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    char* slash = strrchr(path, '\\');
    if (!slash || (size_t)(slash + 1 - path) + sizeof "plugins\\EnhancedSCCT.asi" > MAX_PATH) return false;
    strcpy(slash + 1, "plugins\\EnhancedSCCT.asi");
    const DWORD a = GetFileAttributesA(path);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static char g_iniPath[MAX_PATH];   // Remaster.ini (settings_page.inc writes it)

static void LoadConfig(const char* dir) {
    char ini[MAX_PATH];
    snprintf(ini, sizeof ini, "%sRemaster.ini", dir);
    snprintf(g_iniPath, sizeof g_iniPath, "%s", ini);
    // (split screen: player 2's game logs to its own file, split_screen.inc)
    snprintf(g_logPath, sizeof g_logPath, "%s%s", dir,
             strstr(GetCommandLineA(), "-remastersplit=") ? "Remaster_P2.log" : "Remaster.log");
    DeleteFileA(g_logPath);
    RLog("Remaster %s log", REMASTER_VERSION);
    g_cfg.enabled        = IniI("Bloom", "Enabled", 1, ini);
    g_cfg.fixDownsample  = IniI("Bloom", "FixDownsample", 1, ini);
    g_cfg.smoothUpsample = IniI("Bloom", "SmoothUpsample", 1, ini);
    g_cfg.modernHDR      = IniI("Bloom", "ModernHDRBloom", 1, ini);
    g_cfg.intensity      = IniF("Bloom", "Intensity", 0.9f, ini);
    g_cfg.weight[0]      = IniF("Bloom", "Weight256", 1.4f, ini);
    g_cfg.weight[1]      = IniF("Bloom", "Weight128", 1.3f, ini);
    g_cfg.weight[2]      = IniF("Bloom", "Weight64", 1.2f, ini);
    g_cfg.weight[3]      = IniF("Bloom", "Weight32", 1.6f, ini);
    g_cfg.fineWeight     = IniF("Bloom", "FineWeight", 0.15f, ini);
    g_cfg.radius         = IniF("Bloom", "UpsampleRadius", 0.75f, ini);
    g_cfg.karis          = IniI("Bloom", "KarisAverage", 1, ini);
    g_cfg.outputDivisor  = IniI("Bloom", "OutputDivisor", 2, ini);
    g_cfg.fixLuminance   = IniI("Bloom", "FixLuminanceSource", 1, ini);
    g_cfg.fp16           = IniI("Bloom", "UseFP16", 1, ini);
    g_cfg.pyramidSize       = IniI("Pyramid", "Size", 512, ini);
    g_cfg.reduceThermalBloom = IniI("Pyramid", "ReduceThermalBlooming", 1, ini) ? 1 : 0;
    g_cfg.aimingDof         = IniI("Effects", "ApplyDoFToAiming", 1, ini) ? 1 : 0;
    g_cfg.aimingDofStrength = IniF("Effects", "DepthOfFieldStrength", 1.0f, ini);
    if (!(g_cfg.aimingDofStrength >= 0.0f)) g_cfg.aimingDofStrength = 0.0f;
    if (g_cfg.aimingDofStrength > 4.0f) g_cfg.aimingDofStrength = 4.0f;
    g_cfg.dofFppMult = IniF("Effects", "FPPDoFStrengthMultiplier", 0.5f, ini);
    if (!(g_cfg.dofFppMult >= 0.0f)) g_cfg.dofFppMult = 0.0f;
    if (g_cfg.dofFppMult > 4.0f) g_cfg.dofFppMult = 4.0f;
    g_cfg.aimingDofFocusMs  = IniF("Effects", "DepthOfFieldFocusTime", 350.0f, ini);
    if (!(g_cfg.aimingDofFocusMs >= 0.0f)) g_cfg.aimingDofFocusMs = 0.0f;
    g_cfg.dofFocusStart     = IniF("Effects", "DepthOfFieldFocusStartDepth", 0.0f, ini);
    g_cfg.dofFocusEnd       = IniF("Effects", "DepthOfFieldFocusEndDepth", 0.25f, ini);
    if (!(g_cfg.dofFocusStart >= 0.0f)) g_cfg.dofFocusStart = 0.0f;
    if (!(g_cfg.dofFocusEnd >= 0.0f)) g_cfg.dofFocusEnd = 0.0f;
    if (g_cfg.dofFocusStart > 1.0f) g_cfg.dofFocusStart = 1.0f;
    if (g_cfg.dofFocusEnd > 1.0f) g_cfg.dofFocusEnd = 1.0f;
    g_cfg.dofCameras        = IniI("Effects", "ApplyDoFToCameras", 1, ini) ? 1 : 0;
    g_cfg.reflQuality       = ReflQualityStep(IniI("Effects", "ReflectionQuality", 50, ini));
    g_cfg.ocean             = IniI("Effects", "ImprovedOcean", 1, ini) ? 1 : 0;
    g_cfg.footprints        = IniI("Effects", "Footprints", 2, ini);
    if (g_cfg.footprints < 0 || g_cfg.footprints > 2) g_cfg.footprints = 2;
    g_cfg.dofFirstPerson    = IniI("Effects", "ApplyDoFToFirstPersonMode", 1, ini) ? 1 : 0;
    g_cfg.dofOn = (g_cfg.aimingDof || g_cfg.dofCameras || g_cfg.dofFirstPerson) && g_cfg.aimingDofStrength > 0.0f;
    for (int v = 0; v < 4; v++) {
        auto clamp = [](int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; };
        auto key = [v](const char* name) { static char k[64]; snprintf(k, sizeof k, "%s%s", CC_VIEW_PREFIX[v], name); return k; };
        const float ev = IniF("ColorCorrection", key("Exposure"), 0.0f, ini);
        g_cfg.ccExposure[v]    = ev == ev ? clamp((int)floorf(ev * 10.0f + 0.5f), -20, 20) : 0;
        const float gamma = IniF("ColorCorrection", key("Gamma"), 0.0f, ini);
        g_cfg.ccGamma[v]       = gamma == gamma ? clamp((int)floorf(gamma * 10.0f + 0.5f), -10, 10) : 0;
        g_cfg.ccContrast[v]    = clamp(IniI("ColorCorrection", key("Contrast"), 100, ini), 50, 150);
        g_cfg.ccSaturation[v]  = clamp(IniI("ColorCorrection", key("Saturation"), 100, ini), 0, 200);
        g_cfg.ccTemperature[v] = clamp(IniI("ColorCorrection", key("Temperature"), 0, ini), -100, 100);
    }
    g_cfg.disableCargoSway  = IniI("Camera", "DisableCargoShipSway", 0, ini);
    g_cfg.fieldOfView = IniI("Camera", "FieldOfView", 91, ini);
    if (g_cfg.fieldOfView < 70) g_cfg.fieldOfView = 70;
    if (g_cfg.fieldOfView > 120) g_cfg.fieldOfView = 120;
    g_cfg.disableFishEye    = IniI("Camera", "DisableFishEyeVision", 0, ini);
    g_cfg.pistolReticleSettleMult = IniF("Weapons", "PistolReticleSettleMult", 0.75f, ini);
    g_cfg.rifleReticleSettleMult  = IniF("Weapons", "RifleReticleSettleMult", 0.75f, ini);
    if (g_cfg.pistolReticleSettleMult < 0.f) g_cfg.pistolReticleSettleMult = 0.f;
    if (g_cfg.rifleReticleSettleMult < 0.f) g_cfg.rifleReticleSettleMult = 0.f;
    g_cfg.pistolMovePenaltyMult = IniF("Weapons", "PistolMoveSpeedPenaltyMult", 0.75f, ini);
    g_cfg.rifleMovePenaltyMult  = IniF("Weapons", "RifleMoveSpeedPenaltyMult", 0.75f, ini);
    if (g_cfg.pistolMovePenaltyMult < 0.f) g_cfg.pistolMovePenaltyMult = 0.f;
    if (g_cfg.rifleMovePenaltyMult < 0.f) g_cfg.rifleMovePenaltyMult = 0.f;
    g_cfg.pistolAccuracyBase = IniF("Weapons", "PistolAccuracyBase", 0.4f, ini);
    g_cfg.rifleAccuracyBase  = IniF("Weapons", "RifleAccuracyBase", 0.35f, ini);
    if (g_cfg.pistolAccuracyBase < 0.f) g_cfg.pistolAccuracyBase = 0.f;
    if (g_cfg.rifleAccuracyBase < 0.f) g_cfg.rifleAccuracyBase = 0.f;
    // [Fixes] (older Remaster.ini: [Physics] / [Gameplay])
    int hz = GetPrivateProfileIntA("Fixes", "HighFpsForcedTickrate", -1, ini);
    if (hz < 0)
        hz = GetPrivateProfileIntA("Physics", "HighFpsForcedTickrate", -1, ini);
    if (hz < 0)
        hz = GetPrivateProfileIntA("Physics", "FixHighFPSForcedTickrate", -1, ini);
    if (hz < 0) {
        int legacy = GetPrivateProfileIntA("Physics", "FixHighFPS", -1, ini);
        hz = (legacy < 0) ? 35 : (legacy ? 35 : 0);
    }
    if (hz < 0) hz = 0;
    if (hz > 1000) hz = 1000;
    g_cfg.highFpsTickrate = hz;
    g_cfg.enableCustomLoadouts = IniI("Gameplay", "EnableCustomLoadouts", 1, ini);
    LoLoadLocKeys();
    g_cfg.opsatStatistics = IniI("Gameplay", "EnableOpsatStatistics", 1, ini);
    g_cfg.opsatCentering  = IniI("Gameplay", "EnableOpsatCentering", 1, ini);
    g_cfg.fixBathhouseVent = IniI("Fixes", "FixBathhouseVentEnemySpotted",
                                  IniI("Gameplay", "FixBathhouseVentEnemySpotted", 1, ini), ini);
    g_cfg.fixParticleSorting = IniI("Fixes", "FixParticleSorting", 1, ini);
    g_cfg.fixMoonNightVision = IniI("Fixes", "FixMoonInNightVision", 1, ini);
    g_cfg.reactiveShoulderLight = IniI("Gameplay", "EnableReactiveShoulderLight", 1, ini);
    g_cfg.shoulderYellowHue  = IniI("Gameplay", "ShoulderLightVisibleHue", 30, ini) & 0xFF;
    g_cfg.shoulderRedHue     = IniI("Gameplay", "ShoulderLightIdentifiedHue", 0, ini) & 0xFF;
    g_cfg.shoulderSaturation = IniI("Gameplay", "ShoulderLightSaturation", 0, ini) & 0xFF;
    g_cfg.shoulderVisibleLevel = IniI("Gameplay", "ShoulderLightVisibleLevel", 1, ini);
    {
        char hex[32];
        GetPrivateProfileStringA("Gameplay", "GogglesLightColor", "Default", hex, sizeof hex, ini);
        g_cfg.gogglesCustom = hex[0] && _stricmp(hex, "Default") != 0;
        g_cfg.gogglesLightColor = g_cfg.gogglesCustom ? (DWORD)strtoul(hex, 0, 16) & 0xFFFFFF : 0x37FF4F;   // (RRGGBB, 0x too)
    }
    g_cfg.blacklistIndicators = IniI("Gameplay", "BlacklistIndicators", 0, ini);
    g_cfg.skipPressAnyKey = IniI("Gameplay", "SkipPressAnyKeyToContinue", 0, ini);
    g_cfg.splitLayout = IniI("SplitScreen", "Layout", 0, ini);
    if (g_cfg.splitLayout < 0 || g_cfg.splitLayout > 2) g_cfg.splitLayout = 0;
    g_cfg.splitSharedSounds = IniI("SplitScreen", "SharedSounds", 1, ini);
    // EnableCustomDifficulties (older: EnableHardcoreDifficulty)
    g_cfg.customDifficulties = IniI("Gameplay", "EnableCustomDifficulties",
                                    IniI("Gameplay", "EnabledCustomDifficulties",
                                         IniI("Gameplay", "EnableHardcoreDifficulty", 1, ini), ini), ini);
    g_cfg.minimalHud = IniI("Gameplay", "MinimalHUD", 0, ini);
    g_cfg.firstPersonMode = IniI("Gameplay", "EnableFirstPersonMode", 0, ini);
    g_cfg.screenshotMode = IniI("Gameplay", "EnableScreenshotMode", 1, ini);
    {
        char k[32];
        GetPrivateProfileStringA("Gameplay", "ScreenshotModeKey", "F2", k, sizeof k, ini);
        g_cfg.screenshotKey = kShotKeys[SHOT_KEY_DEFAULT].vk;
        for (int i = 0; i < SHOT_KEY_N; i++)
            if (!_stricmp(k, kShotKeys[i].name)) g_cfg.screenshotKey = kShotKeys[i].vk;
    }
    g_cfg.customMaxRifleAmmo   = IniI("Gameplay", "CustomLoadoutMaxRifleAmmoAmount", 300, ini);
    g_cfg.customMaxPistolAmmo  = IniI("Gameplay", "CustomLoadoutMaxPistolAmmoAmount", 100, ini);
    g_cfg.customMaxShotgunAmmo = IniI("Gameplay", "CustomLoadoutMaxShotgunAmmoAmount", 35, ini);
    g_cfg.customMaxSniperAmmo  = IniI("Gameplay", "CustomLoadoutMaxSniperAmmoAmount", 30, ini);
    g_cfg.customMaxGadgets     = IniI("Gameplay", "CustomLoadoutMaxGadgetAmount", 10, ini);
    g_cfg.customMaxGrenades    = IniI("Gameplay", "CustomLoadoutMaxGrenadeAmount", 5, ini);
    g_cfg.customMaxMines       = IniI("Gameplay", "CustomLoadoutMaxMineAmount", 5, ini);
    int* lim[7] = {&g_cfg.customMaxRifleAmmo, &g_cfg.customMaxPistolAmmo, &g_cfg.customMaxShotgunAmmo,
                   &g_cfg.customMaxSniperAmmo, &g_cfg.customMaxGadgets, &g_cfg.customMaxGrenades,
                   &g_cfg.customMaxMines};
    for (int k = 0; k < 7; k++) {
        if (*lim[k] < 0) *lim[k] = 0;
        if (*lim[k] > 999) *lim[k] = 999;
    }
    LoadDialogConfig(ini);
    if (g_cfg.outputDivisor != 4) g_cfg.outputDivisor = 2;
    // Remaster on top of Enhanced SCCT: detected by System\plugins\EnhancedSCCT.asi next to the EXE
    // (no setting; the ASI is loaded later, at the game's PreInit). What Enhanced SCCT fixes too is
    // left to it: soft body tick (its SoftBodyTick), the glow chains,
    // bloom and glow pyramid (GlowResolution), the Bink video texture size (BinkResolution) and
    // the device kept on alt-tab (DeviceReset).
    // OverrideBloomAndPyramid: the glow stays ours ([Bloom], [Pyramid]) and Enhanced SCCT's glow
    // rendering (GlowResolution) is taken out (EnhancedSitesOff). VisionNoiseRateScale: the vision
    // grain Enhanced SCCT holds for 1/30 s changes this many times faster (NoiseRateApply).
    g_cfg.enhanced = EnhancedInstalled() ? 1 : 0;
    g_cfg.overrideBloom = g_cfg.enhanced && IniI("Mods", "OverrideBloomAndPyramid", 1, ini) ? 1 : 0;
    g_cfg.noiseRateScale = IniF("Mods", "VisionNoiseRateScale", 3.0f, ini);
    if (!(g_cfg.noiseRateScale >= 0.0f)) g_cfg.noiseRateScale = 1.0f;
    if (g_cfg.noiseRateScale > 100.0f) g_cfg.noiseRateScale = 100.0f;
    if (g_cfg.enhanced) {
        g_cfg.highFpsTickrate = 0;
        if (!g_cfg.overrideBloom) {
            g_cfg.enabled = 0;
            g_cfg.pyramidSize = 256;
        }
        RLog("Enhanced SCCT installed: soft body tick, %sBink 4K texture and device reset are left to it",
             g_cfg.overrideBloom ? "" : "bloom, glow pyramid, ");
    }
}

// ------------------------------------------------------------------------------------------------
// Shared render state
// ------------------------------------------------------------------------------------------------
enum { MAXL = 12 };
struct Level { IDirect3DTexture9* tex; IDirect3DSurface9* surf; UINT w, h; };

struct Bloom {
    IDirect3DDevice9*            dev;
    UINT                         srcW, srcH;
    int                          nLevels;    // D[1..nLevels]
    int                          k0;         // level matching the original 256 glow level
    int                          outLevel;   // level of the final bloom texture (1 = W/2)
    Level                        D[MAXL + 1];
    Level                        U[MAXL + 1];
    IDirect3DVertexShader9*      vs;
    IDirect3DPixelShader9*       psDown, *psDownKaris, *psUp, *psBicubic;
    IDirect3DVertexDeclaration9* decl;
    IDirect3DStateBlock9*        sb;
    D3DFORMAT                    fmt;
    bool                         ready;
    bool                         failed;     // creation failed for this size; retried after a reset
} g_b;

static void SafeRel(IUnknown** p) { if (*p) { (*p)->Release(); *p = 0; } }
#define REL(x) SafeRel((IUnknown**)&(x))

static bool g_internal;   // true while the DLL issues its own draw calls (D3D hooks pass through)
static int  g_lpPumping;  // an extra loading screen present (loading_pump.inc): only the present itself
static void LoadingPump_Tick();

#include "loc_paths.inc"
#include "shaders.inc"

static void Chain_Release() {
    for (int i = 0; i <= MAXL; i++) {
        REL(g_b.D[i].surf); REL(g_b.D[i].tex);
        REL(g_b.U[i].surf); REL(g_b.U[i].tex);
    }
    g_b.ready = false; g_b.failed = false; g_b.srcW = g_b.srcH = 0;
}

static void Common_Release() {
    REL(g_b.vs); REL(g_b.psDown); REL(g_b.psDownKaris); REL(g_b.psUp); REL(g_b.psBicubic); REL(g_b.decl); REL(g_b.sb);
    g_b.dev = 0;
}

static void GlowFix_Release();
static void Dialog_OnPresent(IDirect3DDevice9* d);
static void Stats_OnPresent();   // stats.inc
static void Hardcore_OnPresent();   // hardcore.inc
static void Loadout_OnPresent();    // loadout.inc
static void Hardcore_OnLevelTick(void* level);   // hardcore.inc
static void Footprints_OnLevelTick(void* level, float dt);   // footprints.inc
static void MinimalHud_Apply();     // minimal_hud.inc
static void ApplyShoulderLight(void* level);   // shoulder_light.inc
static void ApplySuitLights(void* level);      // shoulder_light.inc
static void FirstPerson_BeforeActorTick(void* actor);         // first_person.inc
static void FirstPerson_AfterActorTick(void* actor);          // first_person.inc
static void FirstPerson_OnRenderTarget(IDirect3DDevice9* d, UINT w, UINT h);   // first_person.inc
static void FirstPerson_OnPresent();                          // first_person.inc
static void FirstPerson_InstallSaveHook();                    // first_person.inc
static void FirstPerson_InstallCamHooks();                    // first_person.inc
static void Shoulder_OnDraw(IDirect3DDevice9* d);   // shoulder_light.inc
static bool Suit_BeginDraw(IDirect3DDevice9* d);   // shoulder_light.inc
static void Suit_EndDraw(IDirect3DDevice9* d);
static int Moon_Drawing();                         // seoul_moon.inc
static int g_psSmokeDraw;                          // particle_sort.inc: a smoke draw (glow_fix.inc's mask)
static void Moon_BeginDraw(IDirect3DDevice9* d);
static void Moon_EndDraw(IDirect3DDevice9* d);
static IDirect3DSurface9* Dof_MapRT(IDirect3DDevice9* d, IDirect3DSurface9* s);   // dof.inc
static IDirect3DSurface9* Dof_MapDS(IDirect3DDevice9* d, IDirect3DSurface9* s);
static IDirect3DSurface9* Dof_MapCopy(IDirect3DSurface9* s);
static void Dof_OnPresent(IDirect3DDevice9* d);
static void Dof_OnCreateDevice(IDirect3DDevice9* d);
static void Dof_OnView(void* ctrl);
static void Refl_Release();            // reflections.inc
static void Ocean_OnRelease();         // ocean.inc
static void Dof_AfterPresent(IDirect3DDevice9* d);
static void Dof_Release(bool keepShaders);
static int  g_hcActive;   // hardcore.inc: the game in progress was started on HARDCORE (or REALISTIC)
static int  g_hcRealistic;   // hardcore.inc: ... on REALISTIC (HARDCORE + minimal HUD)
static int  g_hcSplinter;    // hardcore.inc: ... on I AM A SPLINTER CELL (REALISTIC in first person)
static void Dialog_OnRelease();
static bool ApplyDialogHooks();
// screenshot.inc
static int  Shot_Active();
static int  Shot_HideHead();
static void Shot_OnCalcView(int site, void* ctrl, void** viewActor, float* loc, int* rot);
static int  Shot_SceneNode(int site, void* actor, float* x, float* y, float* z, int* pitch, int* yaw, int* roll,
                           float* fov);
static int  Shot_HoldLevel();
static int  Shot_Dof(int* want, float* fx, float* fy, float* radius, float* coc);
static void Shot_SceneEnd();
static void Shot_OnPresent(IDirect3DDevice9* d);
static void Shot_OnRelease(bool reset);
// settings_page.inc
static void RsPreview_OnPresent(IDirect3DDevice9* d);
// color_correction.inc
static void Cc_OnView(void* ctrl);
static void Cc_SceneEnd();
static void Cc_OnRelease(bool keepShaders);
// split_screen.inc
static void Ss_Early(const char* dir);
static void Ss_OnPresent();
static void Ss_DeviceDone(HRESULT hr, HWND w);
static void Ss_FixPresent(D3DPRESENT_PARAMETERS* pp);
static void Fp_OnPresent();
static int Ss_IsChild();
static int Ss_Running();
static int Ss_MutedVol(void* inst, int* vol);
static int Ss_OtherView(float* out);
static int Ss_SubtitleArea(RECT* area);
static void Ss_SubtitleShow(const RECT& area, const unsigned* px, int w, int h, unsigned ver, int pad);
static void Ss_SubtitleHide();
static void Ss_OnBinkOpen(void* bink, const char* name);
static void Ss_OnBinkClose(void* bink);
static bool Ss_RetryCreateDevice(HRESULT hr, HWND w, D3DPRESENT_PARAMETERS* pp, int tries);
static void ApplySplitScreen();
static int  Ss_AudioOn();
static int  Ss_VoiceObj(void* obj);
static void Ss_PreLeaf(void* res, void* params, int voiceSound);
static void Ss_OnLeaf(void* res, void* inst, void* params);
static void Ss_OnInstFree(void* inst);

// keepShaders: the device is reset, not destroyed (device_reset.inc); shaders and the vertex
// declaration survive IDirect3DDevice9::Reset, the state block and the render targets do not.
static void Bloom_Release(bool keepShaders) {
    GlowFix_Release(); Chain_Release();
    if (keepShaders) REL(g_b.sb); else Common_Release();
}

// Shaders, vertex declaration and state block shared by all passes. Retried every 10 s on failure.
static bool  g_commonFailed;
static DWORD g_commonFailTime;

static bool Common_Ensure(IDirect3DDevice9* dev) {
    if (g_b.dev == dev && g_b.vs) {
        if (g_b.sb) return true;                     // after a reset only the state block is missing
        if (g_commonFailed && GetTickCount() - g_commonFailTime < 10000) return false;
        g_commonFailed = FAILED(dev->CreateStateBlock(D3DSBT_ALL, &g_b.sb));
        if (g_commonFailed) { g_b.sb = 0; g_commonFailTime = GetTickCount(); }
        return !g_commonFailed;
    }
    if (g_commonFailed && g_b.dev == dev && GetTickCount() - g_commonFailTime < 10000) return false;
    Chain_Release(); Common_Release();
    g_b.dev = dev; g_commonFailed = true; g_commonFailTime = GetTickCount();
    D3DDEVICE_CREATION_PARAMETERS cp;
    if (SUCCEEDED(dev->GetCreationParameters(&cp)) && (cp.BehaviorFlags & D3DCREATE_PUREDEVICE)) return false;

    bool wasInternal = g_internal;
    g_internal = true;
    bool ok = MakeVS(dev, HLSL_VS, &g_b.vs) &&
              MakePS(dev, HLSL_DOWN, &g_b.psDown) &&
              MakePS(dev, HLSL_DOWN_KARIS, &g_b.psDownKaris) &&
              MakePS(dev, HLSL_UP, &g_b.psUp) &&
              MakePS(dev, HLSL_BICUBIC, &g_b.psBicubic);
    g_internal = wasInternal;
    D3DVERTEXELEMENT9 el[] = {
        {0, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
        {0, 16, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
        D3DDECL_END()};
    ok = ok && SUCCEEDED(dev->CreateVertexDeclaration(el, &g_b.decl)) &&
         SUCCEEDED(dev->CreateStateBlock(D3DSBT_ALL, &g_b.sb));
    if (!ok) { Common_Release(); g_b.dev = dev; return false; }
    g_commonFailed = false;
    return true;
}

struct Vtx { float x, y, z, w, u, v; };

// du / dv: shift of the source coordinates (glow_fix.inc: thermal levels aligned to the game's offsets).
static HRESULT Pass(IDirect3DSurface9* rt, UINT w, UINT h, IDirect3DPixelShader9* ps,
                 IDirect3DTexture9* t0, IDirect3DTexture9* t1, const float* c, UINT nc,
                 float du = 0.0f, float dv = 0.0f) {
    IDirect3DDevice9* d = g_b.dev;
    d->SetRenderTarget(0, rt);
    D3DVIEWPORT9 vp = {0, 0, w, h, 0.0f, 1.0f};
    d->SetViewport(&vp);
    d->SetPixelShader(ps);
    d->SetTexture(0, t0);
    d->SetTexture(1, t1 ? t1 : t0);
    d->SetPixelShaderConstantF(0, c, nc);
    const float hx = 1.0f / w, hy = 1.0f / h;   // D3D9 half-pixel offset in clip units
    Vtx v[4] = {
        {-1 - hx,  1 + hy, 0, 1, du,     dv},
        { 1 - hx,  1 + hy, 0, 1, 1 + du, dv},
        {-1 - hx, -1 + hy, 0, 1, du,     1 + dv},
        { 1 - hx, -1 + hy, 0, 1, 1 + du, 1 + dv}};
    return d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vtx));
}

static void SetCommonState(IDirect3DDevice9* d) {
    d->SetDepthStencilSurface(0);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    d->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_FOGENABLE, FALSE);
    d->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    d->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    for (DWORD s = 0; s < 2; s++) {
        d->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        d->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
        d->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        d->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        d->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        d->SetSamplerState(s, D3DSAMP_SRGBTEXTURE, FALSE);
    }
    d->SetVertexShader(g_b.vs);
    d->SetVertexDeclaration(g_b.decl);
}

// ------------------------------------------------------------------------------------------------
// Modern HDR bloom: 13-tap downsample chain W/2 .. W/2^n, tent upsample with the original weights
// ------------------------------------------------------------------------------------------------
static bool MakeRT(Level& L, UINT w, UINT h) {
    L.w = w; L.h = h;
    if (FAILED(g_b.dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, g_b.fmt, D3DPOOL_DEFAULT, &L.tex, 0))) return false;
    L.tex->GetSurfaceLevel(0, &L.surf);
    return true;
}

static bool Bloom_Create(IDirect3DDevice9* dev, UINT W, UINT H) {
    if (!Common_Ensure(dev)) return false;
    Chain_Release();
    g_b.srcW = W; g_b.srcH = H;

    // level k has size ceil(W / 2^k); k0 = level whose width is closest (log scale) to BASE_WIDTH
    int k0 = (int)floorf(log2f((float)W / BASE_WIDTH) + 0.5f);
    if (k0 < 1) k0 = 1;
    int n = k0 + 3;
    if (n > MAXL) { n = MAXL; k0 = n - 3; }
    g_b.k0 = k0; g_b.nLevels = n;
    g_b.outLevel = (g_cfg.outputDivisor == 4) ? 2 : 1;
    if (g_b.outLevel > k0) g_b.outLevel = k0;

    g_b.fmt = g_cfg.fp16 ? D3DFMT_A16B16G16R16F : D3DFMT_A8R8G8B8;
    for (int attempt = 0; attempt < 2; attempt++) {
        bool ok = true;
        UINT w = W, h = H;
        for (int k = 1; k <= n && ok; k++) {
            w = (w + 1) / 2; h = (h + 1) / 2;
            if (!w) w = 1;
            if (!h) h = 1;
            ok = MakeRT(g_b.D[k], w, h);
            if (ok && k >= g_b.outLevel && k < n) ok = MakeRT(g_b.U[k], w, h);
        }
        if (ok) { g_b.ready = true; return true; }
        Chain_Release();
        g_b.srcW = W; g_b.srcH = H;
        if (g_b.fmt == D3DFMT_A8R8G8B8) break;
        g_b.fmt = D3DFMT_A8R8G8B8;   // FP16 render targets unavailable
    }
    g_b.failed = true;
    return false;
}

// Builds the bloom chain from 'scene' (full-res bright-passed scene copy). If 'out256' is given,
// also writes a filtered downsample into it (input of the game's luminance / glow chain).
static bool Bloom_Build(IDirect3DDevice9* d, IDirect3DTexture9* scene, IDirect3DSurface9* out256) {
    D3DSURFACE_DESC sd;
    if (!scene || FAILED(scene->GetLevelDesc(0, &sd))) return false;
    if (!g_b.ready || g_b.dev != d || g_b.srcW != sd.Width || g_b.srcH != sd.Height) {
        if (g_b.failed && g_b.dev == d && g_b.srcW == sd.Width && g_b.srcH == sd.Height) return false;
        if (!Bloom_Create(d, sd.Width, sd.Height)) return false;
    }
    g_internal = true;
    IDirect3DSurface9 *oldRT = 0, *oldDS = 0;
    d->GetRenderTarget(0, &oldRT);
    d->GetDepthStencilSurface(&oldDS);
    g_b.sb->Capture();
    SetCommonState(d);

    float c[8];
    const int n = g_b.nLevels, k0 = g_b.k0;

    // progressive downsample
    for (int k = 1; k <= n; k++) {
        IDirect3DTexture9* src = (k == 1) ? scene : g_b.D[k - 1].tex;
        UINT sw = (k == 1) ? sd.Width : g_b.D[k - 1].w, sh = (k == 1) ? sd.Height : g_b.D[k - 1].h;
        c[0] = c[2] = 1.0f / sw; c[1] = c[3] = 1.0f / sh;
        Pass(g_b.D[k].surf, g_b.D[k].w, g_b.D[k].h, (k == 1 && g_cfg.karis) ? g_b.psDownKaris : g_b.psDown, src, 0, c, 1);
    }

    // filtered input for the game's 256x256 chain (eye adaptation + legacy glow)
    if (out256 && g_cfg.fixLuminance) {
        D3DSURFACE_DESC od;
        out256->GetDesc(&od);
        int j = 0;   // finest level that is still >= target width, else the full-res scene
        for (int k = 1; k <= n; k++) if (g_b.D[k].w >= od.Width) j = k;
        IDirect3DTexture9* src = j ? g_b.D[j].tex : scene;
        UINT sw = j ? g_b.D[j].w : sd.Width, sh = j ? g_b.D[j].h : sd.Height;
        c[0] = c[2] = 1.0f / sw; c[1] = c[3] = 1.0f / sh;
        Pass(out256, od.Width, od.Height, g_b.psDown, src, 0, c, 1);
    }

    // progressive tent upsample, accumulating the 4 glow levels with the original weights
    const float I = g_cfg.intensity;
    float w[MAXL + 1] = {};
    for (int k = k0 - 2; k < k0; k++) if (k >= 1) w[k] = g_cfg.fineWeight * I;
    for (int i = 0; i < 4; i++) if (k0 + i <= MAXL) w[k0 + i] = g_cfg.weight[i] * I;
    for (int k = n - 1; k >= g_b.outLevel; k--) {
        IDirect3DTexture9* lower = (k == n - 1) ? g_b.D[n].tex : g_b.U[k + 1].tex;
        UINT lw = (k == n - 1) ? g_b.D[n].w : g_b.U[k + 1].w, lh = (k == n - 1) ? g_b.D[n].h : g_b.U[k + 1].h;
        c[0] = c[2] = g_cfg.radius / lw; c[1] = c[3] = g_cfg.radius / lh;
        c[4] = (k == n - 1) ? w[n] : 1.0f;   // the coarsest level carries its own weight
        c[5] = w[k]; c[6] = c[7] = 0;
        Pass(g_b.U[k].surf, g_b.U[k].w, g_b.U[k].h, g_b.psUp, lower, g_b.D[k].tex, c, 2);
    }

    d->SetRenderTarget(0, oldRT);
    d->SetDepthStencilSurface(oldDS);
    g_b.sb->Apply();
    REL(oldRT); REL(oldDS);
    g_internal = false;
    return true;
}

static IDirect3DTexture9* Bloom_Result() { return g_b.ready ? g_b.U[g_b.outLevel].tex : 0; }

// ------------------------------------------------------------------------------------------------
// Game sites
// ------------------------------------------------------------------------------------------------
static const DWORD IMAGE_BASE         = 0x10900000;
static const DWORD SITE_CREATE_FLAGS  = 0x10C7FD07;   // push 50h: CreateDevice BehaviorFlags (HWVP | PURE)
static const DWORD SITE_RELEASE       = 0x10C8A3C0;   // jmp to the render-target release (device reset)
static const DWORD FUNC_RELEASE       = 0x10C89850;
static const DWORD SITE_HDR_VPASS     = 0x10C9E851;   // SM3 HDR: 2nd downsample draw
static const DWORD SITE_HDR_FINAL     = 0x10C9F806;   // SM3 HDR: final composite draw
static const DWORD IAT_DIRECT3DCREATE9 = 0x110B7730;

// device object (UD3DRenderDevice) field offsets
static const int OFF_SCENECOPY_TEX = 0x4BA4;
static const int OFF_S_A256        = 0x4BBC;
static const int OFF_S_B256        = 0x4BE0;
static const int OFF_FLAG_4D4D     = 0x4D4D;

static DWORD g_delta;   // relocation delta of splintercell3.exe
#define VA(x) ((DWORD)(x) + g_delta)

static void WriteMem(DWORD addr, const void* data, int n) {
    DWORD old;
    VirtualProtect((void*)addr, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy((void*)addr, data, n);
    VirtualProtect((void*)addr, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)addr, n);
}

static bool g_gameHooksTried, g_gameHooked;
static bool InstallGameHooks();
static bool Check(DWORD va, const BYTE* b, int n);
static DWORD Rel32Target(DWORD va);
static void PatchRel32(DWORD va, BYTE op, void* target);
static void PatchCall6(DWORD va, void* target);

#include "device_reset.inc"
#include "glow_fix.inc"
#include "pyramid.inc"
#include "gameplay.inc"
#include "loadout.inc"
#include "stats.inc"
#include "bathhouse.inc"
#include "particle_sort.inc"
#include "shoulder_light.inc"
#include "hardcore.inc"
#include "seoul_two.inc"
#include "seoul_moon.inc"
#include "first_person.inc"
#include "reflections.inc"
#include "ocean.inc"
#include "minimal_hud.inc"
#include "overlay_text.inc"
#include "dialog.inc"
#include "smaa.inc"
#include "dof.inc"
#include "color_correction.inc"
#include "footprints.inc"
#include "settings_page.inc"
#include "lang_fallback.inc"
#include "fonts.inc"
#include "ui_reload.inc"
#include "bink.inc"
#include "loading_pump.inc"
#include "video_transcript.inc"
#include "screenshot.inc"
#include "game_exit.inc"
#include "split_screen.inc"
#include "proxy.inc"

extern "C" {
    BYTE* g_devobj;
    DWORD g_origRelease;
    void  VPassThunk();
    void  FinalThunk();
    void  ReleaseThunk();
}

static bool g_builtThisFrame;

extern "C" HRESULT __stdcall VPassDraw_C(IDirect3DDevice9* dev, D3DPRIMITIVETYPE t, INT bv, UINT mi, UINT nv, UINT si, UINT pc) {
    HRESULT hr = dev->DrawIndexedPrimitive(t, bv, mi, nv, si, pc);
    g_builtThisFrame = false;
    if (g_cfg.enabled && g_cfg.modernHDR && g_devobj) {
        IDirect3DTexture9* scene = *(IDirect3DTexture9**)(g_devobj + OFF_SCENECOPY_TEX);
        IDirect3DSurface9* out = *(IDirect3DSurface9**)(g_devobj + (g_devobj[OFF_FLAG_4D4D] ? OFF_S_B256 : OFF_S_A256));
        g_builtThisFrame = Bloom_Build(dev, scene, out);
    }
    return hr;
}

extern "C" HRESULT __stdcall FinalDraw_C(IDirect3DDevice9* dev, D3DPRIMITIVETYPE t, INT bv, UINT mi, UINT nv, UINT si, UINT pc) {
    IDirect3DTexture9* bloom = g_builtThisFrame ? Bloom_Result() : 0;
    if (!bloom || g_b.dev != dev) return dev->DrawIndexedPrimitive(t, bv, mi, nv, si, pc);

    IDirect3DBaseTexture9* old = 0;
    dev->GetTexture(1, &old);
    float oldC[4];
    dev->GetVertexShaderConstantF(0x67, oldC, 1);
    DWORD smin, smag, smip, au, av;
    dev->GetSamplerState(1, D3DSAMP_MINFILTER, &smin);
    dev->GetSamplerState(1, D3DSAMP_MAGFILTER, &smag);
    dev->GetSamplerState(1, D3DSAMP_MIPFILTER, &smip);
    dev->GetSamplerState(1, D3DSAMP_ADDRESSU, &au);
    dev->GetSamplerState(1, D3DSAMP_ADDRESSV, &av);

    // c103 = glow texture mapping, same formula as the game helper 0x10C91900
    const Level& L = g_b.U[g_b.outLevel];
    float c[4] = {1.0f, -1.0f, 0.5f / L.w, 0.5f / L.h + 1.0f};
    dev->SetTexture(1, bloom);
    dev->SetVertexShaderConstantF(0x67, c, 1);
    dev->SetSamplerState(1, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(1, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(1, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    dev->SetSamplerState(1, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetSamplerState(1, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

    HRESULT hr = dev->DrawIndexedPrimitive(t, bv, mi, nv, si, pc);

    dev->SetTexture(1, old);
    dev->SetVertexShaderConstantF(0x67, oldC, 1);
    dev->SetSamplerState(1, D3DSAMP_MINFILTER, smin);
    dev->SetSamplerState(1, D3DSAMP_MAGFILTER, smag);
    dev->SetSamplerState(1, D3DSAMP_MIPFILTER, smip);
    dev->SetSamplerState(1, D3DSAMP_ADDRESSU, au);
    dev->SetSamplerState(1, D3DSAMP_ADDRESSV, av);
    if (old) old->Release();
    g_builtThisFrame = false;
    return hr;
}

extern "C" void __stdcall OnRelease_C(BYTE*) {
    Dialog_OnRelease();
    Bloom_Release(g_srInReset != 0);
    Dof_Release(g_srInReset != 0);
    Shot_OnRelease(g_srInReset != 0);
    Cc_OnRelease(g_srInReset != 0);
    Shoulder_OnDeviceRelease();
    Refl_Release();
    Ocean_OnRelease();
    Footprints_OnRelease();
    LoadingPump_Release();
    g_builtThisFrame = false;
}

// Thunks (GNU as, AT&T syntax). The patched call sites keep the stack layout of
// IDirect3DDevice9::DrawIndexedPrimitive (this + 6 args, stdcall).
asm(
    ".text\n"
    ".globl _VPassThunk\n"
    "_VPassThunk:\n"
    "    movl %edi, _g_devobj\n"
    "    jmp _VPassDraw_C@28\n"
    ".globl _FinalThunk\n"
    "_FinalThunk:\n"
    "    jmp _FinalDraw_C@28\n"
    ".globl _ReleaseThunk\n"
    "_ReleaseThunk:\n"
    "    pushl %ecx\n"
    "    pushl %ecx\n"
    "    call _OnRelease_C@4\n"
    "    popl %ecx\n"
    "    jmp *_g_origRelease\n"
);

static bool Check(DWORD va, const BYTE* b, int n) { return memcmp((void*)VA(va), b, n) == 0; }

static DWORD Rel32Target(DWORD va) { return VA(va) + 5 + *(int*)(VA(va) + 1); }

static void PatchCall6(DWORD va, void* target) {   // 6-byte indirect call -> call rel32 + nop
    BYTE b[6] = {0xE8, 0, 0, 0, 0, 0x90};
    *(DWORD*)(b + 1) = (DWORD)target - (VA(va) + 5);
    WriteMem(VA(va), b, 6);
}

static void PatchRel32(DWORD va, BYTE op, void* target) {
    BYTE b[5] = {op};
    *(DWORD*)(b + 1) = (DWORD)target - (VA(va) + 5);
    WriteMem(VA(va), b, 5);
}

// OverrideBloomAndPyramid: Enhanced SCCT's GlowResolution redirects the glow passes (calls to its
// own chains, hooks jumping to its code). Its sites get the game's own bytes back, read from the
// EXE on disk, so the stock glow (and with it ours) runs. Only a site that now branches out of the
// EXE is restored.
struct GlowSite { DWORD va; int len; const char* name; };
static const GlowSite kEnhancedGlowSites[] = {
    {0x10C9C31E, 5, "glow pass chain sum"},   {0x10C89874, 6, "glow target release"},
    {0x10C9C150, 5, "scene glow chain"},      {0x10C9B460, 5, "scene glow sum"},
    {0x10CA2439, 5, "night vision chain"},    {0x10CA2A16, 5, "night vision combine"},
    {0x10C9E993, 5, "HDR bloom chain"},       {0x10C9F761, 6, "HDR bloom final"},
};

// VisionNoiseRateScale (Enhanced SCCT only): its VisionNoiseRate makes the night vision, thermal
// and EMF grain overlays (each a random angle, then two random offsets per draw: appFrand calls)
// roll new values at 30 Hz instead of every frame. Its calls are taken over by the same hold at
// 30 Hz x the scale: the grain rate is set by time, so it is the same at any frame rate. Scale 0:
// the game's own calls are put back (new grain every frame, as the original game).
static const DWORD NOISE_FUNC_FRAND = 0x10CCAC70;   // appFrand, cdecl float()
static const DWORD kNoiseSites[3][3] = {          // per overlay: angle, x offset, y offset
    {0x10CA25BB, 0x10CA25E6, 0x10CA25F3},          // night vision
    {0x10C9AD49, 0x10C9AD86, 0x10C9ADAB},          // thermal
    {0x10C9A2B8, 0x10C9A32D, 0x10C9A33A},          // EMF
};

struct NoiseHold { float values[3]; double last; };
static NoiseHold g_noise[3] = {{{0, 0, 0}, -1.0}, {{0, 0, 0}, -1.0}, {{0, 0, 0}, -1.0}};
static double g_noiseStep = 1.0 / 30.0;

static double NoiseNow() {
    static double freq = 0;
    LARGE_INTEGER t;
    if (!freq) { QueryPerformanceFrequency(&t); freq = (double)t.QuadPart; }
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / freq;
}

// The angle call of an overlay decides whether its three values are rolled again (as Enhanced SCCT).
static void NoiseRefresh(NoiseHold& h) {
    const double now = NoiseNow();
    if (h.last >= 0.0) {
        const double elapsed = now - h.last;
        if (elapsed >= 0.0 && elapsed < g_noiseStep) return;
        h.last = elapsed < 1.0 ? h.last + floor(elapsed / g_noiseStep) * g_noiseStep : now;
    } else {
        h.last = now;
    }
    typedef float (__cdecl *FrandFn)();
    for (float& v : h.values) v = ((FrandFn)VA(NOISE_FUNC_FRAND))();
}

template <int O, int I>
static float __cdecl NoiseHeld() {
    if (I == 0) NoiseRefresh(g_noise[O]);
    return g_noise[O].values[I];
}

static void* const kNoiseHeld[3][3] = {
    {(void*)NoiseHeld<0, 0>, (void*)NoiseHeld<0, 1>, (void*)NoiseHeld<0, 2>},
    {(void*)NoiseHeld<1, 0>, (void*)NoiseHeld<1, 1>, (void*)NoiseHeld<1, 2>},
    {(void*)NoiseHeld<2, 0>, (void*)NoiseHeld<2, 1>, (void*)NoiseHeld<2, 2>},
};

static void EnhancedSitesOff(const GlowSite* sites, int n, const char* what);

// Only where Enhanced SCCT holds the grain (all nine calls lead out of the EXE); 1 = its own rate.
static void NoiseRateApply() {
    if (g_cfg.noiseRateScale == 1.0f) return;
    if (g_cfg.noiseRateScale == 0.0f) {
        static const char* const kOverlay[3] = {"night vision grain", "thermal grain", "EMF grain"};
        GlowSite sites[9];
        for (int o = 0; o < 3; o++)
            for (int i = 0; i < 3; i++) sites[o * 3 + i] = {kNoiseSites[o][i], 5, kOverlay[o]};
        EnhancedSitesOff(sites, 9, "VisionNoiseRateScale 0 (grain every frame)");
        return;
    }
    BYTE* base = (BYTE*)GetModuleHandleA(NULL);
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    const DWORD lo = (DWORD)base, hi = lo + nt->OptionalHeader.SizeOfImage;
    for (int o = 0; o < 3; o++)
        for (int i = 0; i < 3; i++) {
            const DWORD to = *(BYTE*)VA(kNoiseSites[o][i]) == 0xE8 ? Rel32Target(kNoiseSites[o][i]) : 0;
            if (!to || (to >= lo && to < hi)) {
                RLog("VisionNoiseRateScale: grain call %08lX not held by Enhanced SCCT, scale not used",
                     (unsigned long)VA(kNoiseSites[o][i]));
                return;
            }
        }
    g_noiseStep = 1.0 / (30.0 * g_cfg.noiseRateScale);
    for (int o = 0; o < 3; o++)
        for (int i = 0; i < 3; i++) PatchRel32(kNoiseSites[o][i], 0xE8, kNoiseHeld[o][i]);
    RLog("VisionNoiseRateScale: vision grain rolls at %.1f Hz (%.2f x Enhanced SCCT)", 30.0 * g_cfg.noiseRateScale,
         g_cfg.noiseRateScale);
}

// Bytes of the EXE file at a VA of the loaded image (sections mapped from the PE headers).
static bool ExeFileBytes(DWORD va, BYTE* out, int n) {
    char path[MAX_PATH];
    if (!GetModuleFileNameA(NULL, path, MAX_PATH)) return false;
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    bool ok = false;
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS32 nt;
    if (fread(&dos, sizeof dos, 1, f) == 1 && dos.e_magic == IMAGE_DOS_SIGNATURE &&
        !fseek(f, dos.e_lfanew, SEEK_SET) && fread(&nt, sizeof nt, 1, f) == 1 && nt.Signature == IMAGE_NT_SIGNATURE) {
        const DWORD rva = va - IMAGE_BASE;
        fseek(f, dos.e_lfanew + offsetof(IMAGE_NT_HEADERS32, OptionalHeader) + nt.FileHeader.SizeOfOptionalHeader, SEEK_SET);
        for (int i = 0; i < nt.FileHeader.NumberOfSections; i++) {
            IMAGE_SECTION_HEADER s;
            if (fread(&s, sizeof s, 1, f) != 1) break;
            if (rva >= s.VirtualAddress && rva + n <= s.VirtualAddress + s.SizeOfRawData) {
                ok = !fseek(f, s.PointerToRawData + (rva - s.VirtualAddress), SEEK_SET) &&
                     fread(out, 1, n, f) == (size_t)n;
                break;
            }
        }
    }
    fclose(f);
    return ok;
}

static void EnhancedSitesOff(const GlowSite* sites, int n, const char* what) {
    BYTE* base = (BYTE*)GetModuleHandleA(NULL);
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    const DWORD lo = (DWORD)base, hi = lo + nt->OptionalHeader.SizeOfImage;
    int restored = 0;
    for (int i = 0; i < n; i++) {
        const GlowSite& s = sites[i];
        BYTE stock[8];
        const BYTE op = *(BYTE*)VA(s.va);
        if (!ExeFileBytes(s.va, stock, s.len)) { RLog("%s: %s: EXE not readable", what, s.name); continue; }
        if (!memcmp((void*)VA(s.va), stock, s.len)) continue;   // not hooked
        const DWORD to = (op == 0xE8 || op == 0xE9) ? Rel32Target(s.va) : 0;
        if (!to || (to >= lo && to < hi)) {
            RLog("%s: %s at %08lX changed by another patch, left as is", what, s.name,
                 (unsigned long)VA(s.va));
            continue;
        }
        WriteMem(VA(s.va), stock, s.len);
        restored++;
    }
    RLog("%s: %d of %d Enhanced SCCT sites set back to the game's own code", what, restored, n);
}

// Verifies and patches the game code. Called on the first Direct3DCreate9 call.
static bool InstallGameHooks() {
    ApplyGameplayHooks();
    ApplyLoadoutHooks();
    ApplyStatsHooks();
    ApplyBathhouseHooks();
    ApplyParticleSortHooks();
    ApplyMoonHooks();
    ApplyHardcoreHooks();
    ApplySeoulTwoHooks();
    FirstPerson_InstallCamHooks();
    FirstPerson_InstallSaveHook();
    ApplyShoulderLightHooks();
    ApplySkipPressAnyKey();
    ApplyMinimalHudHooks();
    ApplyMagmaKeyHook();
    ApplyDialogHooks();
    ApplyBink4K();
    ApplyDofHooks();
    ApplySoftLightHooks();
    ApplySettingsPage();
    ApplyUiReloadCodeHooks();   // (Enhanced SCCT has looked for its patterns)
    ApplyScreenshotHooks();
    ApplyReflectionHooks();
    ApplyFootprintsHooks();
    ApplyOceanHooks();
    ApplyScreenQuadCoverage();
    ApplySplitScreen();
    if (g_cfg.enhanced && !GetModuleHandleA("EnhancedSCCT.asi"))
        RLog("Enhanced SCCT: EnhancedSCCT.asi not loaded (its fixes are not in place)");
    if (g_cfg.overrideBloom)
        EnhancedSitesOff(kEnhancedGlowSites, (int)(sizeof kEnhancedGlowSites / sizeof kEnhancedGlowSites[0]),
                         "OverrideBloomAndPyramid");
    if (g_cfg.enhanced) NoiseRateApply();
    ApplyLoadingPump();
    ApplyGameExitHooks();

    // verify every site before touching anything (SCCT PC v1.05.157 only)
    const BYTE DIP_CALL[6] = {0xFF, 0x91, 0x48, 0x01, 0x00, 0x00};   // call [ecx+148h]
    const BYTE JMP_REL[1] = {0xE9};
    const BYTE PUSH_50[2] = {0x6A, 0x50};
    if (!Check(SITE_HDR_VPASS, DIP_CALL, 6) || !Check(SITE_HDR_FINAL, DIP_CALL, 6) ||
        !Check(SITE_RELEASE, JMP_REL, 1) || Rel32Target(SITE_RELEASE) != VA(FUNC_RELEASE) ||
        !Check(SITE_CREATE_FLAGS, PUSH_50, 2)) {
        RLog("glow: render sites not matching (HDR passes %d %d, release %d, create flags %d) - glow hooks off",
             Check(SITE_HDR_VPASS, DIP_CALL, 6), Check(SITE_HDR_FINAL, DIP_CALL, 6),
             Check(SITE_RELEASE, JMP_REL, 1) && Rel32Target(SITE_RELEASE) == VA(FUNC_RELEASE),
             Check(SITE_CREATE_FLAGS, PUSH_50, 2));
        return false;
    }

    // The game creates a PURE device (no Get* / state-block capture). Drop D3DCREATE_PUREDEVICE so
    // the passes above can save and restore device state exactly.
    const BYTE push40[2] = {0x6A, D3DCREATE_HARDWARE_VERTEXPROCESSING};
    WriteMem(VA(SITE_CREATE_FLAGS), push40, 2);
    PatchCall6(SITE_HDR_VPASS, (void*)VPassThunk);
    PatchCall6(SITE_HDR_FINAL, (void*)FinalThunk);
    g_origRelease = VA(FUNC_RELEASE);
    PatchRel32(SITE_RELEASE, 0xE9, (void*)ReleaseThunk);
    if (!g_cfg.enhanced) ApplyDeviceResetHooks();
    g_pyrReady = true;
    ApplyPyramidSize(g_cfg.pyramidSize);
    ApplyThermalSumHook();
    return true;
}

// ------------------------------------------------------------------------------------------------
// Exports
// ------------------------------------------------------------------------------------------------
// Identifies the DLL (remaster_patch_exe checks for it before replacing / removing AVIFIL32.dll).
extern "C" int Remaster_Version() { return 20202; }   // 2.2.2

// The Windows AVIFIL32.dll imports msvfw32.dll and msacm32.dll; mods such as Ultimate ASI Loader
// (widescreen fix) are installed under those names next to the EXE. Import them too, so they are
// still loaded at start-up exactly as with the original AVIFIL32.dll.
extern "C" DWORD WINAPI VideoForWindowsVersion(void);
extern "C" DWORD WINAPI acmGetVersion(void);
extern "C" void* const g_keepImports[] = {(void*)VideoForWindowsVersion, (void*)acmGetVersion};

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        char exe[MAX_PATH];
        GetModuleFileNameA(NULL, exe, MAX_PATH);
        const char* name = strrchr(exe, '\\');
        name = name ? name + 1 : exe;
        if (_stricmp(name, "splintercell3.exe") != 0) return TRUE;   // plain AVIFIL32 proxy elsewhere
        char dir[MAX_PATH];
        GetModuleFileNameA(h, dir, MAX_PATH);
        char* s = strrchr(dir, '\\');
        if (s) s[1] = 0; else dir[0] = 0;
        LoadConfig(dir);
        g_delta = (DWORD)GetModuleHandleA(NULL) - IMAGE_BASE;
        AddVectoredExceptionHandler(1, CrashLog);
        Ss_Early(dir);   // split screen: player 2's game (before Enhanced SCCT reads its ini)
        NameGuard_Init();   // (ahead of CrashLog)
        InstallD3DHook();
        ApplyFirstPersonMode();
        ApplySoundFallback();
        ApplyLocFonts();
        ApplyUiReloadHooks();   // (before any menu package loads its fonts)
    }
    return TRUE;
}
