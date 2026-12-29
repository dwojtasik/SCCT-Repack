// first_person.inc - [Gameplay] EnableFirstPersonMode: first person camera.
//
// The game reads its tuning file SplinterCell3Settings.ini through appLoadFileToString
// (0x10CCEFD0), cdecl(FString& Result, const TCHAR* Filename, FFileManager*). Its call sites are
// redirected; when the settings file has been read, the text is changed in memory before the
// config cache parses it, so the file on disk is never touched. Changes (the first person
// settings of SCCT-Repack\SplinterCell3Settings.ini):
//   - [ECM_GrabFP] (aiming while holding someone): the aiming camera ([ECM_FirstPerson]) put at
//     Sam's eyes, with the game's own pitch limits for it;
//   - [ECM_FirstPerson] (aiming), [ECM_Throw], [ECM_ThrowCr]: the mod's close cameras (Sam turns
//     with the view), replaced as whole sections. The n / s / t values (normal, small, tight
//     areas, chosen by the camera volumes, 0x10C07EE0) are the same;
//     (m_speedWalkFP / m_speedWalkFPCr, the walk speeds while aiming, are the game's own: Sam
//     walks freely in s_PlayerWalking, not in that camera);
//   - [Echelon.EPlayerCam] m_pitchSpeed 40000: look up / down as fast as left / right.
//   - [ECM_Walking] minPitch / maxPitch -15000 / 15000: look up and down as far as when aiming.
// While first person is on, the view is drawn from Sam's eyes.
// How the game builds its view: EPlayerCam::UpdateCamera (0x10C0AFA0) computes the third person
// camera for the current mode and moves the player controller there; other camera natives
// (0x10C083D0, 0x10C08150) move it too, and the camera interpolates from that position, so the
// game's own camera position is left alone (changing it fed back into the camera and the view
// jumped between the two). Only the views that are drawn are changed: UGameEngine::Draw
// (0x10A3E539) and the sound listener (0x10A49BC7) get their location from eventPlayerCalcView
// (0x10A0CB00); after it, when the view is the local player's own (his camera, pawn or
// controller), the location is replaced by a point just in front of Sam's eyes, following his
// head (FpEyes: measured from the eye bone, then carried by the neck bone). The player is the one
// the frame is drawn for (FpUpdatePlayer). The game logic (aiming traces, the camera itself) still
// uses its own view. Sam's body, arms, legs and weapons are drawn; his head is scaled to nothing
// and his trifocal goggles are hidden while the view is at his eyes. Every scene built from the
// local player's view (FCameraSceneNode 0x10AC2850, its eight call sites: UGameEngine::Draw, the
// render device...) is built at the eyes too. The view direction is the game's; so that it is
// also Sam's, while he moves freely (s_PlayerWalking, s_PlayerJumping, not walking himself to an
// interaction: bInProMove) the walking camera uses the aiming camera's parameters (alignPawn;
// ECM_FirstPersonCr crouched), he faces the view and walks where the keys say relative to it,
// sideways too (FirstPerson_BeforeActorTick); the same while he carries a body or holds someone.
// His head is hidden for the view but casts its shadow (FpHeadFrame). In every other state the
// original walking camera is used, so the game turns and moves Sam for its actions. The death
// camera stays third person.

#include <math.h>
#include <string>
#include <vector>

static const DWORD FP_FUNC_LOAD = 0x10CCEFD0;
static const DWORD FP_SITES[7] = {0x10923245, 0x10AD077F, 0x10AED21B, 0x10CD08FE, 0x10CD0A35, 0x10CE8B31, 0x10D01989};
static const DWORD FP_GMALLOC   = 0x111C88A0;   // FMalloc** GMalloc

static const DWORD FP_FUNC_CALCVIEW = 0x10A0CB00;   // APlayerController::eventPlayerCalcView
// 0: UGameEngine::Draw, 1: sound listener; 2-4: script natives of EPlayerController (left as the game has them)
static const DWORD FP_CALCVIEW_SITES[5] = {0x10A3E539, 0x10A49BC7, 0x10A0CD20, 0x10A0CF00, 0x10A0D0BC};
static const int   FP_CALCVIEW_CHANGED = 2;   // sites whose view is moved to the eyes
static const int   FP_SCENE_OVERLAYS = 3;     // FP_SCENENODE_SITES below this: scenes drawn over the view (minigames), not moved
static const DWORD FP_FUNC_SCENENODE = 0x10AC2850;   // FCameraSceneNode::FCameraSceneNode (ret 24h)
static const DWORD FP_SCENENODE_SITES[8] = {0x10A0CD6B, 0x10A0CF4B, 0x10A0D107, 0x10A3E6C0, 0x10A3E8E3,
                                            0x10A494BB, 0x10AC30D6, 0x10CC4900};
static const int   FP_CAM_MODE  = 0x1194;   // EPlayerCam: current ECamMode (byte)
static const int   FP_CAM_PARAM = 0x2B4;    // EPlayerCam: m_camParam[] (ECamParam, 70h bytes)
static const int   FP_CAM_SIZE  = 0x70;
enum { FP_ECM_WALKING = 0, FP_ECM_FIRSTPERSON = 2, FP_ECM_FIRSTPERSONCR = 3 };
static const float FP_EYE_AHEAD = 9.0f;     // view in front of the eye bone, along Sam's facing
static const float FP_EYE_UP    = 1.0f;     // and this much higher (the neck-frame point, learned)
static const float FP_VIEW_AHEAD = 6.0f;    // the view: this far ahead of the middle of the head,
static const float FP_VIEW_UP    = 2.0f;    // level along the view's direction, and this much higher
static const float FP_ARM_CLIP = 22.0f;     // turning round on a pipe: an arm (wrist, forearm) this near the view hidden
static const float FP_FU_AIM_EASE = 0.2f;
static const float FP_HOH_AIM_LEAN = 18.0f;  // aiming hanging by his hands: the view this much further ahead looking straight down
static const float FP_FU_SWITCH = 0.1f;     // ... from hanging to aiming so and back: the view eased so (s) ...
static const float FP_FU_SWITCH_TIME = 0.5f;    // ... for this long (s)   // aiming hanging by his legs: the view to the aim this smoothly (s)
static const float FP_FU_SMOOTH = 0.35f;    // hanging under a pipe: the view turned with his upper body this smoothly (s)
static const float FP_PRO_SMOOTH = 0.08f;   // ... while he kills from there
static const float FP_PRO_CLEAR = 30.0f;    // ... the guard kept this far ahead of the view (moved back)
static const float FP_PRO_BACK = 40.0f;     // ... moved back no more than this
static const float FP_PRO_WIDE = 35.0f;     // ... the guard's points this near the view's line count
static const float FP_FU_YAW = 70.0f;       // hanging under a pipe: the view turned by the mouse sideways (degrees, his head's frame)
static const float FP_FU_UP = 70.0f;        // ... towards the top of his head (away from his body)
static const float FP_FU_DOWN = 10.0f;      // ... towards his chest
static const float FP_MEDKIT_UP = 10.0f;    // using a medkit: the view this much above the middle of his head (along it)
static const float FP_MEDKIT_UP_TIME = 0.15f;   // s: ... eased to it and back
static const float FP_VIEW_DOWN_AHEAD = 8.0f;   // further ahead looking down (all of it at 60 degrees)
static const float FP_HOLD_AHEAD = 0.0f;    // holding someone: above the middle of the head,
static const float FP_HOLD_UP = 4.0f;       // this much higher,
static const float FP_AIM_TIME = 0.15f;     // s to go to the aiming view and back
// the game's aiming view sweeping through Sam (drawing the weapon, switching shoulders with Q):
// nearer his middle sideways than FP_AIM_SIDE_IN of its usual distance to his side (learned for
// each camera mode, standing and crouched), the view stays where it last was clear and goes to his
// eyes, and back out once the aiming view has stopped again (FP_AIM_OUT_STILL)
static const float FP_AIM_SIDE_IN = 0.9f;
static const float FP_AIM_SIDE_DEF = 18.0f;     // the usual distance until one is learned
static const float FP_AIM_SIDE_MIN = 8.0f;      // nearer than this it is not one
static const float FP_AIM_HEAD_R = 12.0f;       // the aiming view this near his head: in it (scope), clear
static const float FP_AIM_STILL = 6.0f;         // units/s sideways: the aiming view is still,
static const float FP_AIM_STILL_TIME = 0.3f;    // for this long: its usual distance
static const float FP_AIM_OUT_STILL = 0.1f;     // s still before the view goes back out to it
static const float FP_AIM_DRAW_IN = 6.0f;       // drawing: the aiming view nearer his middle sideways
static const float FP_AIM_DRAW_OUT = 18.0f;     // than this: his eyes; from this far out: the aiming view
static const float FP_SWAP_TIME = 0.4f;         // s: changing hands, the view's move to the other shoulder
static const float FP_SWAP_HAND = 0.15f;        // s from the end of that move to the aiming view
static const DWORD FP_RESTORE_WAIT = 250;       // ms after changing weapons before the left hand again
static const float FP_HOLD_OUT = 0.35f;
static const float FP_GRAB_DRAW_BACK = 0.0f;    // drawing the pistol while holding someone: the view
static const float FP_GRAB_DRAW_UP = 0.0f;      // where it is when holding him (clear of his head),
static const float FP_GRAB_DRAW_IN = 0.12f;     // s there,
static const float FP_GRAB_DRAW_RAISE = 0.35f;  // until the pistol has been in his hand this long,
static const float FP_GRAB_DRAW_OUT = 0.25f;    // s from there to the aiming camera once drawn
static const float FP_ROLL_DELAY = 0.2f;        // s in s_Roll before it is a roll
static const float FP_ROLL_IN = 0.12f;          // s: rolling, the view to his head's turn,
static const float FP_ROLL_OUT = 0.25f;         // and back to the player's view after         // s from where the view was kept (changing weapons) to it
static const float FP_AIM_BACK = 8.0f;          // the aiming view this much further back than where it
                                                // stays: going back (the weapon put away)
static const float FP_AIM_TO_EYES = 0.2f;       // s to go to his eyes,
static const float FP_AIM_FROM_EYES = 0.35f;    // and back out to the aiming view
static const float FP_HOLD_DOWN_AHEAD = 10.0f;  // and this much ahead looking down (over his neck)
static const int   FP_BONE_SLOT = 7;        // bone scale slot used for the head
static const int   FP_GOG_SLOT = 20;        // ... and 20 for his goggles (FpGogglesShrunk)
static const int   FP_ARM2_SLOT = 23;       // ... and 23, 24 for an arm near the view (FpArmsNear)
static const DWORD FP_ACTION_STUCK = 2500;   // ms aiming while holding someone: steered even with a transition flag set
static const DWORD FP_TRANS_STUCK = 6000;    // ms a transition flag set without a break while holding someone:
                                             // left over (a loaded save), steered all the same
static const DWORD FP_LIFT_START = 150;    // lifting a body: its transition expected within (ms)
static const DWORD FP_LIFT_MAX = 8000;     // ... and never longer
static const DWORD FP_ACTION_SETTLE = 700;  // ms an action must be settled before Sam is steered
static const int   FP_ECM_DEAD  = 25;       // death camera stays third person
static const float FP_OPTIC_AHEAD = 10.f;   // the optic cable's view: taken for the game's camera behind Sam when
static const float FP_OPTIC_FAR = 90.f;     // ... not this far ahead of his eyes and farther than this from them
static const float FP_HEAD_TO_EYES = 8.0f;  // head bone (top of the neck) up to eye height

// First person is installed at start ([Gameplay] EnableFirstPersonMode, or EnableCustomDifficulties
// for I AM A SPLINTER CELL) and on while EnableFirstPersonMode is set or that difficulty is
// played (g_hcSplinter), never in a co-op game: g_fpActive, updated at every view (FpUpdateActive).
// Co-op is lockstep (both games simulate both players from their inputs, their checksums compared):
// first person turns this game's player, his camera and view on this machine only, and the session
// ends at once (a desync). There the camera keeps the game's own values, its pitch speed too, also
// with EnableFirstPersonMode (whose values the config holds): FpCamGuard, FpPitchSpeed.
static int g_fpInstalled;   // the hooks are installed
static int g_fpActive;      // first person is on
static int g_fpEyesView;    // ... and this frame's view is drawn from Sam's eyes (dof.inc ApplyDoFToFirstPersonMode)
static int g_fpLevelLive;   // a view of the level drawn since the last map or save load began (FpLevelGone)

struct FpString { wchar_t* data; int num; int max; };   // FString (TArray<TCHAR>, num with the 0)

// key = 0: the whole section (lines with CRLF) replaces the section's lines
struct FpEdit { const wchar_t* section; const wchar_t* key; const wchar_t* value; };
static const FpEdit g_fpEdits[] = {
    {L"Echelon.EPlayerCam", L"m_pitchSpeed", L"40000.0"},
    {L"ECM_Walking", L"minPitch", L"v=-15000"},
    {L"ECM_Walking", L"maxPitch", L"v=15000"},
    {L"ECM_FirstPerson", 0,
     L"parent=\t\t\t\t\tECM_Walking\r\n"
     L"alignPawn=\t\t\t\tv=1\r\n"
     L"offset=\t\t\t\t\tny=25.0 nz=-15.8 sy=25.0 sz=-15.8 ty=25.0 tz=-15.8\r\n"
     L"distance=\t\t\t\tn=0.0 s=0.0 t=0.0\r\n"
     L"usePitchCurve=\t\t\t\tv=0\r\n"
     L"useCollTarget=\t\t\t\tv=0\r\n"
     L"useCylColl=\t\t\t\tv=0\r\n"
     L"useColl=\t\t\t\tv=1\r\n"
     L"interSpeed=\t\t\t\tv=800.0\r\n"
     L"collInterSpeed=\t\t\t\tv=600.0\r\n"
     L"twigX=\t\t\t\t\tv=30.0\r\n"
     L"twigZ=\t\t\t\t\tv=30.0\r\n"
     L"targetZSpeed=\t\t\t\tv=150.0\r\n"
     L"minYaw=\t\t\t\t\tv=-65536\r\n"
     L"maxYaw=\t\t\t\t\tv=65536\r\n"
     L"minPitch=\t\t\t\tv=-15000\r\n"
     L"maxPitch=\t\t\t\tv=15000\r\n"
     L"damping=\t\t\t\tv=6.0\r\n"
     L"biasCut=\t\t\t\tv=0.75\r\n"
     L"biasSlope=\t\t\t\tv=0.3\r\n"
     L"useCamFlag=\t\t\t\tv=1\r\n"},
    {L"ECM_Throw", 0,
     L"parent=\t\t\t\t\tECM_Walking\r\n"
     L"alignPawn=\t\t\t\tv=1\r\n"
     L"offset=\t\t\t\t\tny=25.0 nz=-15.8 sy=25.0 sz=-15.8 ty=25.0 tz=-15.8\r\n"
     L"distance=\t\t\t\tn=0.0 s=0.0 t=0.0\r\n"
     L"usePitchCurve=\t\t\t\tv=0\r\n"
     L"useCollTarget=\t\t\t\tv=0\r\n"
     L"useCylColl=\t\t\t\tv=0\r\n"
     L"useColl=\t\t\t\tv=1\r\n"
     L"interSpeed=\t\t\t\tv=800.0\r\n"
     L"collInterSpeed=\t\t\t\tv=600.0\r\n"
     L"twigX=\t\t\t\t\tv=30.0\r\n"
     L"twigZ=\t\t\t\t\tv=30.0\r\n"
     L"targetZSpeed=\t\t\t\tv=150.0\r\n"
     L"minYaw=\t\t\t\t\tv=-65536\r\n"
     L"maxYaw=\t\t\t\t\tv=65536\r\n"
     L"minPitch=\t\t\t\tv=-15000\r\n"
     L"maxPitch=\t\t\t\tv=15000\r\n"
     L"damping=\t\t\t\tv=6.0\r\n"
     L"biasCut=\t\t\t\tv=0.75\r\n"
     L"biasSlope=\t\t\t\tv=0.3\r\n"
     L"useCamFlag=\t\t\t\tv=1\r\n"},
    // aiming while holding someone (s_GrabTargeting): the aiming camera put at Sam's eyes (the
    // game aims from it; beside his head it was next to the guard's), with the game's own pitch
    // limits for it; the game's own is 90 behind him. Measured with the aiming camera's offset
    // (25 / -15.8, distance 0): 14.8 ahead of the middle of his head, 27.3 to the side, 5.5 below
    {L"ECM_GrabFP", 0,
     L"parent=\t\t\t\t\tECM_FirstPerson\r\n"
     L"offset=\t\t\t\t\tny=0.0 nz=-8.3 sy=0.0 sz=-8.3 ty=0.0 tz=-8.3\r\n"
     L"distance=\t\t\t\tn=11.0 s=11.0 t=11.0\r\n"
     L"minPitch=\t\t\t\tv=-5000\r\n"
     L"maxPitch=\t\t\t\tv=7500\r\n"},
    {L"ECM_ThrowCr", 0,
     L"parent=\t\t\t\t\tECM_Throw\r\n"
     L"distance=\t\t\t\tv=50.0\r\n"
     L"offset=\t\t\t\t\tny=20.0 nz=5.0 sy=20.0 sz=5.0 ty=20.0 tz=5.0\r\n"},
};

static std::wstring FpTrim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r"), b = s.find_last_not_of(L" \t\r");
    return a == std::wstring::npos ? std::wstring() : s.substr(a, b - a + 1);
}

static bool FpIsSettings(const wchar_t* name) {
    const wchar_t* base = name;
    for (const wchar_t* p = name; *p; p++)
        if (*p == L'\\' || *p == L'/') base = p + 1;
    return _wcsicmp(base, L"SplinterCell3Settings.ini") == 0;
}


static void FpApply(std::vector<std::wstring>& lines, const FpEdit& e, bool crlf) {
    const std::wstring header = std::wstring(L"[") + e.section + L"]";
    size_t h = 0;
    while (h < lines.size() && _wcsicmp(FpTrim(lines[h]).c_str(), header.c_str()) != 0) h++;
    if (h == lines.size()) {                                // section missing: add it at the end
        lines.push_back(crlf ? L"\r" : L"");
        lines.push_back(header + (crlf ? L"\r" : L""));
        h = lines.size() - 1;
    }
    size_t end = h + 1;                                     // the section: up to an empty line
    while (end < lines.size()) {
        std::wstring t = FpTrim(lines[end]);
        if (t.empty() || t[0] == L'[') break;
        end++;
    }
    if (!e.key) {
        std::vector<std::wstring> body;
        for (const wchar_t* p = e.value; *p;) {
            const wchar_t* q = wcschr(p, L'\n');
            std::wstring l(p, q ? q - p : wcslen(p));
            if (!l.empty() && l.back() == L'\r') l.pop_back();
            body.push_back(l + (crlf ? L"\r" : L""));
            p = q ? q + 1 : p + wcslen(p);
        }
        lines.erase(lines.begin() + h + 1, lines.begin() + end);
        lines.insert(lines.begin() + h + 1, body.begin(), body.end());
        return;
    }
    const size_t klen = wcslen(e.key);
    for (size_t i = h + 1; i < end; i++) {
        std::wstring& l = lines[i];
        size_t a = l.find_first_not_of(L" \t");
        if (a == std::wstring::npos || _wcsnicmp(l.c_str() + a, e.key, klen) != 0 || l[a + klen] != L'=') continue;
        size_t v = l.find_first_not_of(L" \t", a + klen + 1);   // keep a comment after the value
        if (v == std::wstring::npos) v = l.size();
        size_t w = l.find_first_of(L" \t\r/", v);
        l.replace(v, (w == std::wstring::npos ? l.size() : w) - v, e.value);
        return;
    }
    lines.insert(lines.begin() + end, std::wstring(e.key) + L"=" + e.value + (crlf ? L"\r" : L""));
}

static int g_fpAliasRead;   // a camera value set being read (FpReadCamSet): 1 the game's own, 2 first person's

// EPlayerCam.m_pitchSpeed, the game's own (FpPitchSpeed): with EnableFirstPersonMode the config's is
// first person's, the game's read from the file before its edit (a co-op game puts it back).
static float g_fpPitchVanilla;
static int   g_fpHavePitch;
static void FpPitchFromFile(const std::wstring& text) {
    const size_t h = text.find(L"[Echelon.EPlayerCam]");
    if (h == std::wstring::npos) return;
    const size_t end = text.find(L"\n[", h);
    const size_t k = text.find(L"m_pitchSpeed=", h);
    if (k == std::wstring::npos || (end != std::wstring::npos && k > end)) return;
    const float v = (float)wcstod(text.c_str() + k + 13, 0);
    if (v > 0.f && v != 40000.f) { g_fpPitchVanilla = v; g_fpHavePitch = 1; }
}

static void FpPatch(FpString* s) {
    if (!s->data || s->num <= 1) return;
    std::wstring text(s->data, wcsnlen(s->data, s->num));
    if (!g_fpAliasRead && !g_fpHavePitch) FpPitchFromFile(text);
    std::vector<std::wstring> lines;
    for (size_t p = 0;;) {
        size_t q = text.find(L'\n', p);
        lines.push_back(text.substr(p, q == std::wstring::npos ? std::wstring::npos : q - p));
        if (q == std::wstring::npos) break;
        p = q + 1;
    }
    const bool crlf = !lines.empty() && !lines[0].empty() && lines[0].back() == L'\r';
    for (const FpEdit& e : g_fpEdits) FpApply(lines, e, crlf);
    std::wstring out;
    for (size_t i = 0; i < lines.size(); i++) { if (i) out += L'\n'; out += lines[i]; }

    typedef void* (__attribute__((thiscall)) *ReallocFn)(void*, void*, DWORD, const wchar_t*);
    void* gm = *(void**)VA(FP_GMALLOC);
    if (!gm) return;
    const int n = (int)out.size() + 1;
    wchar_t* d = (wchar_t*)((ReallocFn)(*(void***)gm)[1])(gm, s->data, n * sizeof(wchar_t), L"Remaster");
    if (!d) return;
    memcpy(d, out.c_str(), n * sizeof(wchar_t));
    s->data = d; s->num = n; s->max = n;
}

typedef int (__cdecl *FpLoadFn)(FpString*, const wchar_t*, void*);


// SplinterCell3Settings.ini: first person's settings when EnableFirstPersonMode is set (the
// config itself); under the other names FpReadCamSet uses, as that set asks
static int __cdecl H_FpLoadFileToString(FpString* result, const wchar_t* name, void* fm) {
    int ok = ((FpLoadFn)VA(FP_FUNC_LOAD))(result, name, fm);
    const int patch = g_fpAliasRead ? g_fpAliasRead == 2 : g_cfg.firstPersonMode;
    if (ok && result && name && FpIsSettings(name) && patch) FpPatch(result);
    return ok;
}


// Actor function lookup and call through UObject::ProcessEvent (vtable +10h).
static void* FpFindFunction(void* obj, const wchar_t* name) {
    void* cls = *(void**)((BYTE*)obj + 0x24);
    wchar_t buf[256];
    for (unsigned depth = 0; cls && depth < 32; depth++, cls = *(void**)((BYTE*)cls + 40)) {
        unsigned count = 0;
        for (void* field = *(void**)((BYTE*)cls + 72); field && ++count <= 4096; ) {
            if (ObjName(field, buf, 256) && NameStarts(buf, L"Function") && wcscmp(NameLeaf(buf), name) == 0)
                return field;
            void* next = *(void**)((BYTE*)field + 44);
            if (next == field) break;
            field = next;
        }
    }
    return 0;
}

static int FpParamOffset(void* func, const wchar_t* name) {
    wchar_t buf[256];
    unsigned count = 0;
    for (void* field = *(void**)((BYTE*)func + 72); field && ++count <= 64; ) {
        if (ObjName(field, buf, 256) && wcscmp(NameLeaf(buf), name) == 0)
            return *(unsigned short*)((BYTE*)field + 68);
        void* next = *(void**)((BYTE*)field + 44);
        if (next == field) break;
        field = next;
    }
    return -1;
}

typedef void (__attribute__((thiscall)) *FpProcessEventFn)(void*, void*, void*, void*);

// Actor.GetBoneCoords(BoneName, ForceRefresh) and Actor.SetBoneScale(Slot, BoneScale, BoneName)
// (native 0x10A7AF60: the mesh instance's bone scale slots), called through ProcessEvent.
static struct {
    void* coords;  int cName, cForce, cRet;
    void* scale;   int sSlot, sScale, sName;
    int   eyeOff, headOff, neckOff;   // EPawn EyeBoneName / HeadBoneName / NeckBoneName
    int   failed;
} g_fpBone = {0, -1, -1, -1, 0, -1, -1, -1, -2, -2, -2, 0};

struct FpCoords { float o[3], x[3], y[3], z[3]; };   // Coords: Origin, XAxis, YAxis, ZAxis

// An object worth a ProcessEvent call: readable, its vtable's ProcessEvent in a loaded module's
// code. A pawn kept from the level before (a map loading, render targets still set) is freed: once
// its memory is used again, that is garbage (the call then crashed).
static int FpLive(void* obj) {
    if (!obj || ((DWORD)obj & 3) || !ObjPtrOk(obj)) return 0;
    const DWORD vt = *(DWORD*)obj;
    if (!vt || (vt & 3) || !ObjPtrOk((void*)(vt + 16))) return 0;
    const DWORD fn = ((DWORD*)vt)[4];
    MEMORY_BASIC_INFORMATION mbi = {};
    return fn && VirtualQuery((void*)fn, &mbi, sizeof mbi) && mbi.State == MEM_COMMIT && mbi.Type == MEM_IMAGE &&
           (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY));
}

static int FpBoneInit(void* pawn) {
    if (g_fpBone.failed) return 0;
    if (g_fpBone.coords) return 1;
    void* f = FpFindFunction(pawn, L"GetBoneCoords");
    if (f) {
        g_fpBone.cName = FpParamOffset(f, L"BoneName");
        g_fpBone.cForce = FpParamOffset(f, L"ForceRefresh");
        g_fpBone.cRet = FpParamOffset(f, L"ReturnValue");
    }
    void* sc = FpFindFunction(pawn, L"SetBoneScale");
    if (sc) {
        g_fpBone.sSlot = FpParamOffset(sc, L"Slot");
        g_fpBone.sScale = FpParamOffset(sc, L"BoneScale");
        g_fpBone.sName = FpParamOffset(sc, L"BoneName");
    }
    g_fpBone.eyeOff = BhPropOffset(pawn, L"EyeBoneName", L"NameProperty");
    g_fpBone.headOff = BhPropOffset(pawn, L"HeadBoneName", L"NameProperty");
    g_fpBone.neckOff = BhPropOffset(pawn, L"NeckBoneName", L"NameProperty");
    if (!f || g_fpBone.cName < 0 || g_fpBone.cRet < 0 || g_fpBone.cName > 200 || g_fpBone.cRet > 200 ||
        g_fpBone.cForce > 200 || (g_fpBone.eyeOff < 0 && g_fpBone.headOff < 0)) {
        RLog("first person: GetBoneCoords / bone names not found (func %p, %d %d, eye %d, head %d)",
             f, g_fpBone.cName, g_fpBone.cRet, g_fpBone.eyeOff, g_fpBone.headOff);
        g_fpBone.failed = 1;
        return 0;
    }
    if (sc && (g_fpBone.sSlot < 0 || g_fpBone.sScale < 0 || g_fpBone.sName < 0 ||
               g_fpBone.sSlot > 200 || g_fpBone.sScale > 200 || g_fpBone.sName > 200)) sc = 0;
    if (!sc || g_fpBone.headOff < 0 || g_fpBone.neckOff < 0)
        RLog("first person: the head can't be hidden alone, the whole model is hidden (SetBoneScale %p, head %d, neck %d)",
             sc, g_fpBone.headOff, g_fpBone.neckOff);
    g_fpBone.coords = f;
    g_fpBone.scale = (g_fpBone.headOff >= 0 && g_fpBone.neckOff >= 0) ? sc : 0;
    return 1;
}

// A pawn bone in the world, from the skeleton as it is posed now (ForceRefresh: not the pose
// cached by the last frame drawn, which lags one frame behind Sam's movement).
static int FpBone(void* pawn, int boneName, FpCoords& c, int force = 1) {
    if (!FpLive(pawn)) return 0;
    alignas(16) BYTE parms[256] = {};
    *(int*)(parms + g_fpBone.cName) = boneName;
    if (g_fpBone.cForce >= 0) *(DWORD*)(parms + g_fpBone.cForce) = force ? 1 : 0;
    ((FpProcessEventFn)(*(void***)pawn)[4])(pawn, g_fpBone.coords, parms, 0);
    memcpy(&c, parms + g_fpBone.cRet, sizeof(c));
    const float* o = c.o;
    return o[0] == o[0] && o[1] == o[1] && o[2] == o[2] && (o[0] != 0 || o[1] != 0 || o[2] != 0);
}

static void FpScaleBone(void* pawn, int boneName, float scale, int slot = FP_BONE_SLOT) {
    if (!FpLive(pawn)) return;
    alignas(16) BYTE parms[256] = {};
    *(int*)(parms + g_fpBone.sSlot) = slot;
    *(float*)(parms + g_fpBone.sScale) = scale;
    *(int*)(parms + g_fpBone.sName) = boneName;
    ((FpProcessEventFn)(*(void***)pawn)[4])(pawn, g_fpBone.scale, parms, 0);
}

static int FpBoneName(void* pawn, int off) { return off >= 0 ? *(int*)((BYTE*)pawn + off) : 0; }

// Sam's head is not drawn while the view is at his eyes (the rest of him is): the head bone is
// scaled to nothing (Actor.SetBoneScale). The eye bone is under the head and shrinks with it, so
// the view is placed from the neck bone: the point in front of the eyes (FP_EYE_AHEAD along his
// facing, FP_EYE_UP higher) is measured in the neck's frame from the skeleton before the head is
// hidden, and then follows the neck as it moves and turns. The vertices shared by the neck and
// the head are pulled towards the head bone, below and behind the view.
static int   g_fpFree;      // Sam is steered by the view and the keys (FirstPerson_BeforeActorTick)
static int g_fpTrans;       // Sam is in a transition animation (choking a guard, grabbing...)
static int   g_fpFreezeOn;      // the view held where it was (the optic cable's getting out / put away)
static float g_fpFreezeLoc[3];
static int   g_fpFreezeRot[3];
static DWORD g_fpPawnSince;     // when the controller's pawn last changed (FpUpdatePlayer)
static wchar_t g_fpState[40];   // the controller's current state (FpStateKind; empty: not known)
static int g_fpLifting;     // Sam lifting a body onto his shoulder
static int g_fpCarrying;    // carrying a body (s_Carry: lifting it, on his shoulder, putting it down):
                            // FpHeadClearance keeps the view out of it
static struct {
    void* pawn;
    int   learned;    // local[]: the view point in the neck bone's frame
    int   hidden;     // the head is scaled down by us
    float local[3];
    float localEye[3];    // the eye bone (middle of the head) in the neck bone's frame
    float localFwd[3];    // where Sam faces and up, in the neck bone's frame (axes: his head's
    float localUp[3];     // turns, for the view while he rolls)
    void* mesh;           // his skeletal mesh (levels differ: suits)
    int   headOk;         // hC/hF/hU known: the eye bone, his facing and up in the head bone's frame
    float hC[3], hF[3], hU[3];  // (unit axes), for the view following his head bone (a medkit)
} g_fpHead;
// learned once for each mesh of Sam's: the same for every pawn with it (loaded saves, levels)
static struct FpHeadLearned { wchar_t mesh[128]; float local[3], localEye[3], localFwd[3], localUp[3]; int headOk; float hC[3], hF[3], hU[3]; } g_fpHeadKnown[8];
static int g_fpHeadKnownN;
static void* FpMeshOf(void* pawn) {
    static int s_off = -2;
    return ReadObjectProp(pawn, L"Mesh", &s_off);
}

// The point in front of Sam's eyes, in the world.
static int FpNorm(float v[3]) {
    const float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (!(l > 1e-4f)) return 0;
    v[0] /= l; v[1] /= l; v[2] /= l;
    return 1;
}

static int FpEyes(void* pawn, float out[3], float center[3] = 0) {
    if (!FpBoneInit(pawn)) return 0;
    if (g_fpHead.pawn != pawn) {
        g_fpHead.pawn = pawn;
        g_fpHead.learned = 0;
        g_fpHead.headOk = 0;
        g_fpHead.hidden = 0;
        g_fpHead.mesh = FpMeshOf(pawn);
        wchar_t mesh[128];
        if (!g_fpHead.mesh || !ObjName(g_fpHead.mesh, mesh, 128)) mesh[0] = 0;
        for (int i = 0; mesh[0] && i < g_fpHeadKnownN; i++)
            if (!wcscmp(g_fpHeadKnown[i].mesh, mesh)) {
                const FpHeadLearned& k = g_fpHeadKnown[i];
                memcpy(g_fpHead.local, k.local, 12); memcpy(g_fpHead.localEye, k.localEye, 12);
                memcpy(g_fpHead.localFwd, k.localFwd, 12); memcpy(g_fpHead.localUp, k.localUp, 12);
                g_fpHead.headOk = k.headOk;
                memcpy(g_fpHead.hC, k.hC, 12); memcpy(g_fpHead.hF, k.hF, 12); memcpy(g_fpHead.hU, k.hU, 12);
                g_fpHead.learned = 1;
            }
        // a save made with his head shrunk (before FpSaveBegin): full size again
        const int head = FpBoneName(pawn, g_fpBone.headOff);
        if (head && g_fpBone.scale) FpScaleBone(pawn, head, 1.0f);
    }
    const int neck = FpBoneName(pawn, g_fpBone.neckOff);
    FpCoords n, e;
    if (g_fpHead.learned) {
        if (!neck || !FpBone(pawn, neck, n)) return 0;
        const float* l = g_fpHead.local;
        for (int i = 0; i < 3; i++) out[i] = n.o[i] + l[0] * n.x[i] + l[1] * n.y[i] + l[2] * n.z[i];
        if (center) {
            const float* m = g_fpHead.localEye;
            for (int i = 0; i < 3; i++) center[i] = n.o[i] + m[0] * n.x[i] + m[1] * n.y[i] + m[2] * n.z[i];
        }
        return 1;
    }
    // the eyes from the skeleton (the head is still drawn)
    const int eye = FpBoneName(pawn, g_fpBone.eyeOff);
    const int head = FpBoneName(pawn, g_fpBone.headOff);
    int used = 0;
    if (eye && FpBone(pawn, eye, e)) used = 1;
    else if (head && FpBone(pawn, head, e)) { e.o[2] += FP_HEAD_TO_EYES; used = 2; }
    if (!used) return 0;
    static int s_offRot = -2;
    if (s_offRot == -2) s_offRot = BhPropOffset(pawn, L"Rotation", L"StructProperty");
    const float yaw = s_offRot >= 0 ? (float)*(int*)((BYTE*)pawn + s_offRot + 4) * (3.14159265f / 32768.0f) : 0.f;
    // where his face looks and up: the head bone's own axes nearest to his facing and to up (so
    // the point in front of his eyes is the same in any pose: crouched, in an action, a save
    // loaded in any pose); his facing and up if the head bone can't be read
    float fh[3] = {cosf(yaw), sinf(yaw), 0.f}, uh[3] = {0.f, 0.f, 1.f};
    FpCoords hb;
    if (head && FpBone(pawn, head, hb)) {
        float a[3][3];
        const float* src[3] = {hb.x, hb.y, hb.z};
        int okAx = 1;
        for (int k = 0; k < 3; k++) { memcpy(a[k], src[k], 12); okAx &= FpNorm(a[k]); }
        if (okAx) {
            int kf = 0, ku = -1;
            float bf = 0.f, bu = 0.f, sf = 1.f, su = 1.f;
            for (int k = 0; k < 3; k++) {
                const float d = a[k][0] * fh[0] + a[k][1] * fh[1];
                if (fabsf(d) > bf) { bf = fabsf(d); kf = k; sf = d < 0.f ? -1.f : 1.f; }
            }
            for (int k = 0; k < 3; k++) {
                if (k == kf) continue;
                if (fabsf(a[k][2]) > bu) { bu = fabsf(a[k][2]); ku = k; su = a[k][2] < 0.f ? -1.f : 1.f; }
            }
            if (ku >= 0 && bf > 0.5f && bu > 0.5f) {
                for (int i = 0; i < 3; i++) { fh[i] = sf * a[kf][i]; uh[i] = su * a[ku][i]; }
                // the same in the head bone's own frame (the view following it: a medkit)
                for (int k = 0; k < 3; k++) {
                    g_fpHead.hC[k] = (e.o[0] - hb.o[0]) * a[k][0] + (e.o[1] - hb.o[1]) * a[k][1] + (e.o[2] - hb.o[2]) * a[k][2];
                    g_fpHead.hF[k] = k == kf ? sf : 0.f;
                    g_fpHead.hU[k] = k == ku ? su : 0.f;
                }
                g_fpHead.headOk = 1;
            }
        }
    }
    for (int i = 0; i < 3; i++) out[i] = e.o[i] + fh[i] * FP_EYE_AHEAD + uh[i] * FP_EYE_UP;
    if (center) memcpy(center, e.o, 12);
    if (g_fpBone.scale && neck && FpBone(pawn, neck, n)) {
        const float d[3] = {out[0] - n.o[0], out[1] - n.o[1], out[2] - n.o[2]};
        const float de[3] = {e.o[0] - n.o[0], e.o[1] - n.o[1], e.o[2] - n.o[2]};
        const float* ax[3] = {n.x, n.y, n.z};
        int ok = 1;
        for (int k = 0; k < 3 && ok; k++) {
            const float len2 = ax[k][0] * ax[k][0] + ax[k][1] * ax[k][1] + ax[k][2] * ax[k][2];
            if (!(len2 > 1e-6f)) ok = 0;
            else {
                g_fpHead.local[k] = (d[0] * ax[k][0] + d[1] * ax[k][1] + d[2] * ax[k][2]) / len2;
                g_fpHead.localEye[k] = (de[0] * ax[k][0] + de[1] * ax[k][1] + de[2] * ax[k][2]) / len2;
                g_fpHead.localFwd[k] = (fh[0] * ax[k][0] + fh[1] * ax[k][1] + fh[2] * ax[k][2]) / len2;
                g_fpHead.localUp[k] = (uh[0] * ax[k][0] + uh[1] * ax[k][1] + uh[2] * ax[k][2]) / len2;
            }
        }
        g_fpHead.learned = ok;
        if (ok && g_fpHead.mesh && g_fpHeadKnownN < 8 && ObjName(g_fpHead.mesh, g_fpHeadKnown[g_fpHeadKnownN].mesh, 128)) {
            FpHeadLearned& k = g_fpHeadKnown[g_fpHeadKnownN++];
            memcpy(k.local, g_fpHead.local, 12); memcpy(k.localEye, g_fpHead.localEye, 12);
            memcpy(k.localFwd, g_fpHead.localFwd, 12); memcpy(k.localUp, g_fpHead.localUp, 12);
            k.headOk = g_fpHead.headOk;
            memcpy(k.hC, g_fpHead.hC, 12); memcpy(k.hF, g_fpHead.hF, 12); memcpy(k.hU, g_fpHead.hU, 12);
        }
    }
    return 1;
}

static UINT     g_fpBackW, g_fpBackH;
static int      g_fpFrameStart = 1; // no render target set yet this frame

// Sam's head casts its shadow although it is not seen. Per light the game draws a shadow map (a
// square render target) and then lights the view with it (a target of the back buffer's size),
// and every draw of Sam reads his skeleton (USkeletalMeshInstance at actor +64h: bone coords,
// 30h bytes each, at +168h, their count at +16Ch, the frame they were built in at +60h / +64h).
// At the start of every frame his skeleton is built twice from the same pose (GetBoneCoords with
// ForceRefresh after clearing the frame stamp): with the head scaled to nothing (SetBoneScale)
// and at full size. The bones that differ are the head and the bones under it (found once,
// FpLearnHeadBones); both versions of them are kept, and the full skeleton stays built for the
// frame (locked: FpLockSkeleton). Then on every switch of render target only those bones are
// written: shrunk for the view,
// full for a shadow map. All the other bones are the same in both, so his body shadows itself
// exactly (rebuilding the whole skeleton at every switch moved his body slightly between his
// shadow and his view: flickering black triangles).
static const int FP_INSTANCE = 0x64;        // actor: its mesh instance
static const int FP_ARR_MIN_IN = 32;         // a per-bone array swapped: at least this many head floats changed
static const int FP_ARR_MAX_STRIDE = 64;     // ... and its slots at most this big
static const int FP_INST_STAMP = 0x60;      // mesh instance: frame of its skeleton (64 bits)
static const int FP_INST_BONES = 0x168;     // mesh instance: bone coords (FCoords, 30h bytes)
static const int FP_INST_NBONES = 0x16C;    //                their count
static const int FP_MAX_BONES = 256;
static const int FP_MAX_HEAD = 48;
static const int FP_INST_SCAN = 0x600;     // mesh instance bytes searched for per-bone arrays
static const int FP_MAX_ARR = 8;
struct FpBoneC { float f[12]; };
// The skeleton's per-bone arrays (TArray: data, count, max) in the mesh instance: the bone coords
// and whatever the game derives from them for drawing (found by building the skeleton with and
// without the head: the arrays whose head bones' slots change). For each, both versions of the
// head bones' slots are kept every frame.
struct FpArr { int off, stride; BYTE* data; BYTE full[FP_MAX_HEAD * 128], shrunk[FP_MAX_HEAD * 128]; };
static struct {
    void*   pawn;          // the arrays were looked for in this pawn's mesh instance
    int     nb;            // bones
    int     n;             // head bones (-1: not found)
    int     idx[FP_MAX_HEAD];
    int     cand[64], ncand;   // instance offsets of per-bone arrays
    FpArr   arr[FP_MAX_ARR];
    int     narr;
    int     have;          // both versions taken this frame
    int     shrunkNow;     // the shrunk version is written in the skeleton
} g_fpSub = {0, 0, -1};
static DWORD g_fpSubFailAt;    // when the head bones were last not found (looked for again a little later)

// What was found, per mesh: a loaded save's Sam (a new pawn) gets it at once. Found again on his
// first frames, it was sometimes not found there (his head shrunk in all passes meanwhile): his
// shadow was drawn without his head and kept so until he moved.
struct FpSubKnown { wchar_t mesh[128]; int nb, n, idx[FP_MAX_HEAD], narr, off[FP_MAX_ARR], stride[FP_MAX_ARR]; };
static FpSubKnown g_fpSubKnown[8];
static int g_fpSubKnownN;
static wchar_t g_fpSubMesh[128];   // the mesh of g_fpSub.pawn

static void FpSubRecall(int nb) {
    for (int k = 0; g_fpSubMesh[0] && k < g_fpSubKnownN; k++) {
        const FpSubKnown& K = g_fpSubKnown[k];
        if (K.nb != nb || wcscmp(K.mesh, g_fpSubMesh)) continue;
        int ok = 1;
        for (int a = 0; a < K.narr && ok; a++) {
            ok = 0;
            for (int c = 0; c < g_fpSub.ncand; c++) if (g_fpSub.cand[c] == K.off[a]) ok = 1;
        }
        if (!ok) continue;
        g_fpSub.n = K.n;
        memcpy(g_fpSub.idx, K.idx, sizeof K.idx);
        g_fpSub.narr = K.narr;
        for (int a = 0; a < K.narr; a++) { g_fpSub.arr[a].off = K.off[a]; g_fpSub.arr[a].stride = K.stride[a]; }
        return;
    }
}

static void FpSubRemember() {
    if (!g_fpSubMesh[0] || g_fpSub.n <= 0) return;
    int k = 0;
    while (k < g_fpSubKnownN && (g_fpSubKnown[k].nb != g_fpSub.nb || wcscmp(g_fpSubKnown[k].mesh, g_fpSubMesh))) k++;
    if (k == g_fpSubKnownN) {
        if (g_fpSubKnownN == 8) return;
        g_fpSubKnownN++;
    }
    FpSubKnown& K = g_fpSubKnown[k];
    wcscpy(K.mesh, g_fpSubMesh);
    K.nb = g_fpSub.nb;
    K.n = g_fpSub.n;
    memcpy(K.idx, g_fpSub.idx, sizeof K.idx);
    K.narr = g_fpSub.narr;
    for (int a = 0; a < g_fpSub.narr; a++) { K.off[a] = g_fpSub.arr[a].off; K.stride[a] = g_fpSub.arr[a].stride; }
}

static FpBoneC* FpSkeleton(void* pawn, int* count) {
    BYTE* inst = *(BYTE**)((BYTE*)pawn + FP_INSTANCE);
    if (!inst || !ObjPtrOk(inst) || !ObjPtrOk(inst + FP_INST_NBONES + 4)) return 0;
    FpBoneC* bones = *(FpBoneC**)(inst + FP_INST_BONES);
    const int n = *(int*)(inst + FP_INST_NBONES);
    if (!bones || n <= 0 || n > FP_MAX_BONES || !ObjPtrOk(bones) || !ObjPtrOk(bones + n - 1)) return 0;
    *count = n;
    return bones;
}

// Builds the skeleton now, from the current pose and bone scales.
static FpBoneC* FpBuildSkeleton(void* pawn, int* count) {
    BYTE* inst = *(BYTE**)((BYTE*)pawn + FP_INSTANCE);
    if (!inst || !ObjPtrOk(inst) || !ObjPtrOk(inst + FP_INST_NBONES + 4)) return 0;
    *(DWORD*)(inst + FP_INST_STAMP) = 0;
    *(DWORD*)(inst + FP_INST_STAMP + 4) = 0;
    const int neck = FpBoneName(pawn, g_fpBone.neckOff);
    FpCoords c;
    if (!neck || !FpBone(pawn, neck, c)) return 0;
    return FpSkeleton(pawn, count);
}

// The skeleton built for the frame is kept for the whole frame: its frame stamp is set as far
// ahead as it goes, so the game doesn't build it again before drawing Sam. Every frame it is built
// again here (FpHeadFrame), so he is still animated; unlocked when the head is shown again.
static void FpLockSkeleton(void* pawn, int lock) {
    BYTE* inst = *(BYTE**)((BYTE*)pawn + FP_INSTANCE);
    if (!inst || !ObjPtrOk(inst) || !ObjPtrOk(inst + FP_INST_STAMP + 8)) return;
    *(DWORD*)(inst + FP_INST_STAMP) = lock ? 0xFFFFFFFFu : 0;
    *(DWORD*)(inst + FP_INST_STAMP + 4) = lock ? 0x7FFFFFFFu : 0;
}

static int FpBoneSame(const FpBoneC& a, const FpBoneC& b) {
    for (int k = 0; k < 12; k++) if (fabsf(a.f[k] - b.f[k]) > 1e-3f) return 0;
    return 1;
}

// Fallback: the head shrunk for the whole frame, without its shadow.
static void FpHeadShrunkOnly(void* pawn, int head) {
    int n = 0;
    FpScaleBone(pawn, head, 0.0f);
    FpBuildSkeleton(pawn, &n);
    g_fpSub.have = 0;
}

// A per-bone array of the instance at off: its data if it still holds nb elements.
static BYTE* FpArrData(BYTE* inst, int off, int nb, int bytes) {
    BYTE* data = *(BYTE**)(inst + off);
    const int num = *(int*)(inst + off + 4), max = *(int*)(inst + off + 8);
    if (!data || num != nb || max < num || ((DWORD)data & 3)) return 0;
    if (!ObjPtrOk(data) || !ObjPtrOk(data + ((bytes - 4) & ~3))) return 0;
    return data;
}

// Start of a frame: both versions of the head bones' slots in every per-bone array, the full
// skeleton left built (and locked for the frame).
static void FpHeadFrame(void* pawn) {
    static BYTE s_snap[64][FP_MAX_BONES * 128];  // the arrays as built with the head shrunk
    static int  s_len[64];                        // their readable size (up to 128 bytes a bone)
    g_fpSub.have = 0;
    g_fpSub.shrunkNow = 0;
    const int head = FpBoneName(pawn, g_fpBone.headOff);
    if (!head || !g_fpBone.scale) return;
    BYTE* inst = *(BYTE**)((BYTE*)pawn + FP_INSTANCE);
    if (!inst || !ObjPtrOk(inst) || !ObjPtrOk(inst + FP_INST_SCAN)) { FpHeadShrunkOnly(pawn, head); return; }
    int nb = 0, nb2 = 0;
    FpScaleBone(pawn, head, 0.0f);
    if (!FpBuildSkeleton(pawn, &nb)) { FpHeadShrunkOnly(pawn, head); return; }
    // the per-bone arrays of this instance (the head bones looked for again while not found: his
    // first skeletons after a load may not tell them apart yet)
    if (g_fpSub.pawn != pawn || g_fpSub.nb != nb || (g_fpSub.n < 0 && GetTickCount() - g_fpSubFailAt > 250)) {
        g_fpSub.pawn = pawn;
        g_fpSub.nb = nb;
        g_fpSub.n = 0;
        g_fpSub.narr = 0;
        g_fpSub.ncand = 0;
        for (int off = 0x40; off < FP_INST_SCAN && g_fpSub.ncand < 64; off += 4)
            if (FpArrData(inst, off, nb, nb * 16)) g_fpSub.cand[g_fpSub.ncand++] = off;
        void* mesh = FpMeshOf(pawn);
        if (!mesh || !ObjName(mesh, g_fpSubMesh, 128)) g_fpSubMesh[0] = 0;
        FpSubRecall(nb);
    }
    const int learning = g_fpSub.n == 0;
    BYTE* cdata[64] = {};
    for (int c = 0; c < g_fpSub.ncand; c++) {
        s_len[c] = 0;
        for (int st = 128; st >= 16 && !cdata[c]; st -= 16)
            if ((cdata[c] = FpArrData(inst, g_fpSub.cand[c], nb, nb * st))) s_len[c] = nb * st;
        if (cdata[c]) memcpy(s_snap[c], cdata[c], s_len[c]);
    }
    FpScaleBone(pawn, head, 1.0f);
    FpBoneC* f = FpBuildSkeleton(pawn, &nb2);
    if (!f || nb2 != nb) { FpHeadShrunkOnly(pawn, head); return; }
    if (learning) {
        // the head bones: the bone coords (+168h) the scale changes
        int ci = -1;
        for (int c = 0; c < g_fpSub.ncand; c++) if (g_fpSub.cand[c] == FP_INST_BONES) ci = c;
        if (ci >= 0 && cdata[ci]) {
            const FpBoneC* b = (const FpBoneC*)s_snap[ci];
            for (int i = 0; i < nb; i++)
                if (!FpBoneSame(f[i], b[i])) {
                    if (g_fpSub.n == FP_MAX_HEAD) { g_fpSub.n = 0; break; }
                    g_fpSub.idx[g_fpSub.n++] = i;
                }
        }
        if (g_fpSub.n == 0) g_fpSub.n = -1;
        if (g_fpSub.n < 0) g_fpSubFailAt = GetTickCount();
        // per array, the slot size whose head bones' slots hold the changes (two builds also
        // differ by rounding noise elsewhere: a few changes outside are tolerated, and only the
        // head bones' slots are ever written)
        for (int c = 0; c < g_fpSub.ncand && g_fpSub.n > 0; c++) {
            BYTE* live = cdata[c];
            if (!live || FpArrData(inst, g_fpSub.cand[c], nb, s_len[c]) != live) continue;
            const float* fl = (const float*)live;
            const float* fs = (const float*)s_snap[c];
            const int nf = s_len[c] / 4;
            static unsigned char s_chg[FP_MAX_BONES * 32];
            for (int k = 0; k < nf; k++) {
                const float x = fl[k], y = fs[k];
                s_chg[k] = !(fabsf(x - y) <= 1e-3f * (1.f + fabsf(x)));
            }
            int best = 0, bestIn = 0, bestOut = 1 << 30;
            for (int st = 16; st <= 128; st += 16) {
                if (nb * st > s_len[c]) break;
                int in = 0, out = 0;
                for (int k = 0; k < nb * st / 4; k++) {
                    if (!s_chg[k]) continue;
                    const int bone = k * 4 / st;
                    int h = 0;
                    while (h < g_fpSub.n && g_fpSub.idx[h] != bone) h++;
                    if (h < g_fpSub.n) in++; else out++;
                }
                if (in > 0 && out <= 2 + in / 20 && (out < bestOut || (out == bestOut && in > bestIn))) {
                    best = st; bestIn = in; bestOut = out;
                }
            }
            // only arrays the head really changes (its bones' coords: every float of its slots,
            // well over FP_ARR_MIN_IN), never one with a few rounding differences: its element
            // size is only a guess there, and its slots written at that size went past its end
            // into other objects (a save then crashed on one of them)
            if (!best || bestIn < FP_ARR_MIN_IN || best > FP_ARR_MAX_STRIDE || g_fpSub.narr >= FP_MAX_ARR) continue;
            g_fpSub.arr[g_fpSub.narr].off = g_fpSub.cand[c];
            g_fpSub.arr[g_fpSub.narr].stride = best;
            g_fpSub.narr++;
        }
        if (g_fpSub.narr == 0) { g_fpSub.n = -1; g_fpSubFailAt = GetTickCount(); }
        FpSubRemember();
    }
    if (g_fpSub.n <= 0) { FpHeadShrunkOnly(pawn, head); return; }
    for (int a = 0; a < g_fpSub.narr; a++) {
        FpArr& r = g_fpSub.arr[a];
        int c = 0;
        while (c < g_fpSub.ncand && g_fpSub.cand[c] != r.off) c++;
        BYTE* live = FpArrData(inst, r.off, nb, nb * r.stride);
        if (c == g_fpSub.ncand || !live || live != cdata[c]) { FpHeadShrunkOnly(pawn, head); return; }
        r.data = live;
        for (int h = 0; h < g_fpSub.n; h++) {
            const int i = g_fpSub.idx[h];
            memcpy(r.full + h * r.stride, live + i * r.stride, r.stride);
            memcpy(r.shrunk + h * r.stride, s_snap[c] + i * r.stride, r.stride);
        }
    }
    g_fpSub.have = 1;
    FpLockSkeleton(pawn, 1);
}

// Writes the shrunk or the full head bones into the skeleton's arrays.
static void FpHeadWrite(void* pawn, int shrunk) {
    if (!g_fpSub.have || g_fpSub.pawn != pawn) return;
    BYTE* inst = *(BYTE**)((BYTE*)pawn + FP_INSTANCE);
    if (!inst || !ObjPtrOk(inst)) return;
    for (int a = 0; a < g_fpSub.narr; a++) {
        FpArr& r = g_fpSub.arr[a];
        if (FpArrData(inst, r.off, g_fpSub.nb, g_fpSub.nb * r.stride) != r.data) { g_fpSub.have = 0; return; }
    }
    // rebuilt by the game since: what is there now is the full head
    for (int a = 0; a < g_fpSub.narr; a++) {
        FpArr& r = g_fpSub.arr[a];
        const BYTE* expect = g_fpSub.shrunkNow ? r.shrunk : r.full;
        if (memcmp(r.data + g_fpSub.idx[0] * r.stride, expect, r.stride)) {
            for (int b = 0; b < g_fpSub.narr; b++) {
                FpArr& q = g_fpSub.arr[b];
                for (int h = 0; h < g_fpSub.n; h++) memcpy(q.full + h * q.stride, q.data + g_fpSub.idx[h] * q.stride, q.stride);
            }
            g_fpSub.shrunkNow = 0;
            break;
        }
    }
    if (g_fpSub.shrunkNow == shrunk) return;
    for (int a = 0; a < g_fpSub.narr; a++) {
        FpArr& r = g_fpSub.arr[a];
        for (int h = 0; h < g_fpSub.n; h++)
            memcpy(r.data + g_fpSub.idx[h] * r.stride, (shrunk ? r.shrunk : r.full) + h * r.stride, r.stride);
    }
    g_fpSub.shrunkNow = shrunk;
}

// The head is hidden for the view while the view is at the eyes (the bones are written at every
// render target switch, FirstPerson_OnRenderTarget); shown again, the full bones are put back.
static void FpHideHead(void* pawn, int hide) {
    if (!g_fpBone.scale || !pawn || pawn != g_fpHead.pawn || !FpLive(pawn)) return;
    if (hide && g_fpHead.learned) {
        g_fpHead.hidden = 1;
    } else if (!hide && g_fpHead.hidden) {
        FpHeadWrite(pawn, 0);
        const int head = FpBoneName(pawn, g_fpBone.headOff);
        if (head) FpScaleBone(pawn, head, 1.0f);
        FpLockSkeleton(pawn, 0);
        g_fpSub.have = 0;
        g_fpHead.hidden = 0;
    }
}

static int g_fpViewYaw;     // the drawn view's yaw (last frame)
static int g_fpViewPitch;
static int g_fpHaveYaw;
static DWORD g_fpYawTime;   // when the view's yaw was taken: Sam is only turned to a fresh one (a
                            // loaded save's first ticks turned him to the yaw before the load)
static const float FP_FACE_RATE = 480.f;     // degrees a second: Sam turning to a view far off him
static const float FP_FACE_SNAP = 12.f * 182.044f;   // ... a turn up to this at once (the mouse's)
static const DWORD FP_FACE_SETTLE = 1000;   // ms: a new character not turned to the view yet
static const DWORD FP_YAW_FRESH = 250;      // ms: the view's yaw older than this is not turned to
static const int FP_PHYS_ROOTMOTION = 7;    // EPhysics: PHYS_RootMotion
static const int FP_PHYS_LINEAR = 8;        // EPhysics: PHYS_Linear (the game's MoveToDestination)
static const int FP_LATENT_MOVETODEST = 0x44D;   // the controller's latent action: MoveToDestination's poll
static const DWORD FP_LINEAR_STUCK = 600;   // ms: that move not moving him this long: ended
static const DWORD FP_LINEAR_AT = 50;       // ms: ... already where it moves him, this long
static int   g_fpStwOut, g_fpStwHave;   // back to a wall: the wall's outward side (FpLimitLook)
static float g_fpStwPeekW;              // ... looking round its corner (bPeeking): 0..1
static int   g_fpStwPeekLock;           // ... the view held for it (the player's look not taken)
static float g_fpStwPeekLoc[3];         // ... the view drawn from there
static int   g_fpStwPeekRot[3];
static void* g_fpArmPawn;   // the pawn with an arm shrunk near the view (FpArmsNear)
static void FpArmsNear(void* pawn, const float* view);
static int g_fpPipeTurn;    // turning round on a pipe (hands only): the view his head's (FpRollView)
static int g_fpPipeBackLatch;   // turned round on a pipe: backward held off until let go (FpPipeTick)
static int g_fpFuView;      // hanging under a pipe by his hands and legs: the view his head's (FpRollView)
static int g_fpProKill;     // ... killing from there (the inverted neck snap): the view held, at his eyes
static int g_fpOptic;       // the optic cable is out: the game's view, not the eyes (FpOwnView)
// A minigame (picking a lock: s_PickLock; hacking: an active EHackingGameplay): its device (the
// lock, the hacking device) is placed before the game's own view (CustomizeViewPosRot) every
// tick. Drawn from the eyes it was off its place and shook as the view moved: while it is on, the
// view is drawn from the game's own (the camera kept on the first person values: at his head,
// where the eyes are), only drawn so (H_FpSceneNode), the game given the eyes as ever.
static int   g_fpMgOn;          // a minigame on (this frame)
static int   g_fpMgHideSam;     // ... one Sam is hidden for (the game's view would show him: picking, a keypad)
static float g_fpMgLoc[3];      // the game's own view then
static int   g_fpMgRot[3];
static void* g_fpHackActor;     // the hacking minigame's actor (EHackingGameplay), as last ticked
// Picking a lock (g_fpMgHold): the view kept still. The mouse (which works the picks) turned the
// game's camera: its turn speeds (m_yawSpeed, m_pitchSpeed: first person's set every frame) are 0
// meanwhile, its damped turn too, and the mouse's axes (aTurn, aLookUp, aMouseX, aMouseY) are 0
// for the camera's tick (put back after it: the controller gives them to the picks).
static int   g_fpMgHold;
static const wchar_t* const FP_HOLD_AXES[4] = {L"aTurn", L"aLookUp", L"aMouseX", L"aMouseY"};
static const wchar_t* const FP_HOLD_CAM[4] = {L"m_yawSpeed", L"m_pitchSpeed", L"m_dampedTurn", L"m_dampedLookUp"};
static float g_fpHoldAxes[4];
static float g_fpHoldCamKeep[2];    // the camera's turn speeds as the hold began
static DWORD g_fpHackTick;
static int g_fpFaceOnly;    // Sam turns with the view but isn't walked
static int g_fpSteerAction; // steered while carrying, holding, interrogating: A / D must not turn him
static int g_fpHolding;     // carrying a body, holding or interrogating someone (any phase)
static int g_fpHoldKeys;    // carrying, holding, interrogating (any phase): A / D never turn him
static int g_fpGrabAim;     // aiming while holding someone (s_GrabTargeting): the game's aiming
                            // camera is at his eyes ([ECM_GrabFP]), the view simply goes to it
static int g_fpAiming;      // aiming (targeting, sniping...): the game's own view, no limit
// Aiming while hanging from a pipe (s_HOHTargeting: by his hands, or by his legs head down), on a
// rope (s_RappellingTargeting) or in a split jump (s_SplitTargeting): the game's aiming camera
// there is off beside, above or behind him. The view stays at his eyes, turned as the controller;
// the shots are traced from there (FpAimFromEyes) and their target kept on the view's line
// (FpHohAimTarget). Only drawn so (H_FpSceneNode); the game gets its own view back.
static int   g_fpHohAim;
static int   g_fpFuAim;     // ... from hanging by his hands and legs (he hangs head down by his legs): FpRollView
static int   g_fpAimFix;    // the shots' target put on the view's line (FpHohAimTarget) this frame
static int   g_fpConvOn, g_fpConvRot[3];
static float g_fpConvLoc[3];
static const float FP_AIM_MIN = 20.0f;      // ... the shots' target no nearer his eyes than this
static float g_fpGameLoc[3];    // the game's own view location this frame
// Where the player hears from: the drawn view (UGameEngine::Draw), first or third person. Read by
// the subtitles (dialog.inc) to leave out lines spoken too far away to be heard.
static float g_viewLoc[3];
static DWORD g_viewLocAt;       // GetTickCount of the last frame that set it (0: never)
static int g_fpRestoreLeft;     // a weapon changed in the left hand, to go back to it (FpHandedness)
static float g_fpStrafe;    // the strafe keys, taken from the controller before its tick
static unsigned g_fpTick;   // drawn frames
static void* g_fpCtrl;      // the drawn player controller, his pawn and camera (FpUpdatePlayer)
static void* g_fpPawn;
static BYTE* g_fpCam;


// Opening a door stealthily (g_fpHeadSimple): his head simply shrunk (all passes, no shadow of it),
// his skeleton left to the game (not built here nor kept for the frame, no per-bone arrays
// swapped): the door's opening follows his animation (the controller's native for the peek sets
// its frame from aForward: opened at 0.5, 0.74 crouched; the Open part replays PeekBegin), and with
// his skeleton kept from frame to frame the door swung back towards shut as he pushed it open,
// which it doesn't in third person.
static int g_fpHeadSimple;
static void* g_fpHeadSimpleOn;  // the pawn in that mode now (FpHeadSimpleMode)
static void FpHeadSimpleMode(void* pawn) {
    void*& s_on = g_fpHeadSimpleOn;
    const int want = g_fpHeadSimple && g_fpHead.hidden && pawn && FpLive(pawn) && g_fpBone.scale;
    if (want && s_on != pawn) {
        FpHeadWrite(pawn, 0);
        FpLockSkeleton(pawn, 0);
        g_fpSub.have = 0;
        const int head = FpBoneName(pawn, g_fpBone.headOff);
        if (head) FpScaleBone(pawn, head, 0.0f);
        s_on = pawn;
    } else if (!want && s_on) {
        if (s_on == g_fpPawn && FpLive(s_on)) {     // (another pawn: maybe gone)
            const int head = FpBoneName(s_on, g_fpBone.headOff);
            if (head) FpScaleBone(s_on, head, 1.0f);
        }
        s_on = 0;
    }
}

static int g_fpInView;      // the current render target is the view's

// Reflections are scenes of their own inside the view's: child scene nodes of the level's (built
// from the scene drawing the level, FMemStack, then drawn: their Render, vtable +14h). Three kinds
// (mirrors, the sky, warp zones / portals: each Render sets the viewport's +428h pass to 9 or 5
// and draws the level's way, 10AC3AE0); all are views from somewhere else than his eyes, so his
// head is drawn full in them (FpHeadWrite 0), shrunk again after (and kept full on the view's
// render targets meanwhile).
struct FpChildVt { DWORD vt, render; };
static const FpChildVt FP_CHILD_SCENES[3] = {
    {0x110DA694, 0x10AC3FB0}, {0x110DA6D4, 0x10AC4050}, {0x110DA794, 0x10AC4000}};
typedef void (__attribute__((thiscall)) *FpChildRenderFn)(void*, void*, void*, void*);
static FpChildRenderFn g_fpChildRender[3];
static int g_fpChildDepth;          // child scenes being drawn
static void FpChildScene(int enter) {
    g_fpChildDepth += enter ? 1 : -1;
    if (g_fpChildDepth < 0) g_fpChildDepth = 0;
    if (!g_fpActive || !g_fpHead.hidden || !g_fpSub.have || g_fpHeadSimple) return;
    void* pawn = g_fpHead.pawn;
    if (!pawn || pawn != g_fpPawn || !FpLive(pawn)) return;
    if (enter && g_fpChildDepth == 1) FpHeadWrite(pawn, 0);
    else if (!enter && g_fpChildDepth == 0 && g_fpInView) FpHeadWrite(pawn, 1);
}
template <int K>
static void __attribute__((thiscall)) H_FpChildRender(void* node, void* ri, void* a, void* b) {
    FpChildScene(1);
    g_fpChildRender[K](node, ri, a, b);
    FpChildScene(0);
}
static void FpInstallChildScenes() {
    void* hooks[3] = {(void*)H_FpChildRender<0>, (void*)H_FpChildRender<1>, (void*)H_FpChildRender<2>};
    for (int k = 0; k < 3; k++) {
        const DWORD slot = VA(FP_CHILD_SCENES[k].vt + 0x14);
        if (*(DWORD*)slot != VA(FP_CHILD_SCENES[k].render)) {
            RLog("first person: child scene %d not matching (no head in reflections)", k);
            continue;
        }
        g_fpChildRender[k] = (FpChildRenderFn)VA(FP_CHILD_SCENES[k].render);
        DWORD h = (DWORD)hooks[k];
        WriteMem(slot, &h, 4);
    }
}

static void FirstPerson_OnRenderTarget(IDirect3DDevice9* d, UINT w, UINT h) {
    if (!g_fpLevelLive) return;         // a loading screen: the level's objects are gone or not loaded yet
    if (!g_fpActive || !g_fpHead.hidden || !g_fpBone.scale) { FpHeadSimpleMode(g_fpHead.pawn); return; }
    void* pawn = g_fpHead.pawn;
    if (!pawn || pawn != g_fpPawn || !FpLive(pawn)) return;
    FpHeadSimpleMode(pawn);
    if (g_fpHeadSimple) return;
    if (!g_fpBackW) {
        IDirect3DSurface9* bb = 0;
        if (SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
            D3DSURFACE_DESC dd;
            if (SUCCEEDED(bb->GetDesc(&dd))) { g_fpBackW = dd.Width; g_fpBackH = dd.Height; }
            bb->Release();
        }
    }
    const int shadow = w == h && w != g_fpBackW && w >= 1024;   // shadow maps (smaller: effects)
    const int view = w == g_fpBackW && h == g_fpBackH;
    if (g_fpFrameStart) {                   // first target of the frame: build both versions
        g_fpFrameStart = 0;
        FpHeadFrame(pawn);
    }
    g_fpInView = view;
    if (!g_fpSub.have) return;
    if (view && g_fpChildDepth > 0) FpHeadWrite(pawn, 0);   // a reflection (child scene) being drawn
    else if (view) FpHeadWrite(pawn, 1);
    else if (shadow) FpHeadWrite(pawn, 0);
}

// The frame shown: the next frame starts.
static void FirstPerson_OnPresent() {
    g_fpInView = 0;
    g_fpBackW = g_fpBackH = 0;      // read again next frame (the device may have been reset)
    g_fpFrameStart = 1;
}


// The player controller's script state: 1 = free movement (s_PlayerWalking / s_PlayerJumping),
// 3 = an action in which he still walks where he wants (carrying a body: s_Carry; holding someone:
// s_Grab, s_GrabTargeting), 0 = anything else. UObject +Ch is its FStateFrame; the State objects
// in it are looked up by name (cached).
static int FpStateKind(void* ctrl) {
    g_fpState[0] = 0;
    BYTE* sf = *(BYTE**)((BYTE*)ctrl + 0xC);
    if (!sf || ((DWORD)sf & 3) || !ObjPtrOk(sf) || !ObjPtrOk(sf + 0x3C)) return 0;
    static BYTE*   s_ptr[32];
    static char    s_val[32];      // 0 = not a state, 1 = free movement, 3 = walking action,
                                   // 4 = interrogation, 5 = finishing move, 6 = aiming, 2 = another state
    static wchar_t s_name[32][40];
    static int     s_next;
    int has[7] = {};
    // the current state is at one offset of the state frame (StateNode); another state may be
    // kept at a later one (after a save, s_Idle: then held with s_Grab and A / D turned Sam).
    // Learned from frames with only the two (Node, StateNode: the same state).
    static int s_stateOff = -1;
    int foundOff[8], foundVal[8], foundK[8], nFound = 0;
    BYTE* foundPtr[8];
    for (int off = 4; off < 0x40; off += 4) {
        BYTE* p = *(BYTE**)(sf + off);
        if (!p || p == (BYTE*)ctrl) continue;
        int k = 0;
        while (k < 32 && s_ptr[k] != p) k++;
        if (k == 32) {
            if (!IsUObject(p)) continue;
            wchar_t buf[256];
            char v = 0;
            k = s_next;
            s_name[k][0] = 0;
            if (ObjName(p, buf, 256) && NameStarts(buf, L"State")) {
                const wchar_t* leaf = NameLeaf(buf);
                v = wcscmp(leaf, L"s_PlayerWalking") == 0 || wcscmp(leaf, L"s_PlayerJumping") == 0 ? 1 :
                    wcscmp(leaf, L"s_Carry") == 0 || wcscmp(leaf, L"s_Grab") == 0 ? 3 :
                    wcscmp(leaf, L"s_GrabTargeting") == 0 ? 6 :
                    wcscmp(leaf, L"s_Conversation") == 0 ? 4 :
                    wcscmp(leaf, L"s_ShortRangeAttack") == 0 ? 5 :
                    wcscmp(leaf, L"s_Targeting") == 0 || wcscmp(leaf, L"s_FirstPersonTargeting") == 0 ||
                    wcscmp(leaf, L"s_PlayerSniping") == 0 || wcscmp(leaf, L"s_SplitTargeting") == 0 ||
                    wcscmp(leaf, L"s_SplitSniping") == 0 || wcscmp(leaf, L"s_HOHTargeting") == 0 ||
                    wcscmp(leaf, L"s_RappellingTargeting") == 0 || wcscmp(leaf, L"s_RappellingSniping") == 0 ||
                    wcscmp(leaf, L"s_SwitchAttachment") == 0 ? 6 : 2;
                wcsncpy(s_name[k], leaf, 39);
                s_name[k][39] = 0;
            }
            s_ptr[k] = p;
            s_val[k] = v;
            s_next = (s_next + 1) & 31;
        }
        has[(int)s_val[k]] = 1;
        if (s_name[k][0] && nFound < 8) { foundOff[nFound] = off; foundVal[nFound] = s_val[k]; foundK[nFound] = k; foundPtr[nFound++] = p; }
    }
    if (nFound == 2 && foundPtr[0] == foundPtr[1] && s_stateOff < 0) s_stateOff = foundOff[1];
    if (s_stateOff >= 0) {
        for (int i = 0; i < nFound; i++)
            if (foundOff[i] == s_stateOff) {
                const int v = foundVal[i];
                wcscpy(g_fpState, s_name[foundK[i]]);
                return v == 2 ? 0 : v;
            }
    }
    return has[2] ? 0 : has[6] ? 6 : has[5] ? 5 : has[4] ? 4 : has[1] ? 1 : has[3] ? 3 : 0;
}

// The player whose view is drawn (UGameEngine::Draw's viewport controller), read at every drawn
// frame. Not from the level ticks: the menu level stays loaded under the mission with its own Sam
// and player controller and ticks too, and taking the player from it made some frames be drawn
// from the game's own camera (the flicker).
static int FpInState(void* ctrl, const wchar_t* name, void*& cache);

// A save keeps the camera's values (m_camParam...), so a save made in first person brought its
// cameras into a game without it, and one made by an earlier version the aiming camera's values
// into the walking camera: every camera seen (a level, a loaded save) gets its values from the
// config again (EPlayerCam.InitCameraSettings, as its PostBeginPlay does): first person's when it
// is on, the game's own when it is off.
// (InitCameraSettings is a numbered native, which ProcessEvent doesn't run: what it does is
// done here: its "read" and "reading" flags of the 34 modes cleared (0x1122F1D8, 0x1122F150),
// then each mode read from the config, its parent's first (0x10C0DD00, thiscall(mode)).)
static const DWORD FP_FUNC_CAM_INIT = 0x10C0E830;   // execInitCameraSettings
static const DWORD FP_FUNC_CAM_MODE = 0x10C0DD00;   // read one mode's ECamParam
static const DWORD FP_CAM_READ      = 0x1122F1D8;   // int[34]
static const DWORD FP_CAM_READING   = 0x1122F150;   // int[34]
static const int   FP_CAM_MODES     = 34;
typedef int (__attribute__((thiscall)) *FpCamModeFn)(void*, int);
// the config's values, as last read into a camera: what the camera keeps (FpCamGuard)
static BYTE g_fpCamCfg[FP_CAM_MODES * FP_CAM_SIZE];
static int  g_fpHaveCamCfg;

// Both camera value sets, the game's own (for saves, and with first person off) and first
// person's: the config holds one of them (first person's when EnableFirstPersonMode is set), the
// other is read once by the camera's reader (0x10C0DD00, its push of the file name
// "SplinterCell3Settings" at 0x10C0DDBF) pointed for once at the same file under another name,
// which the config cache reads anew and the mod changes or leaves (g_fpAliasRead); the camera's
// values are put back after.
static const int FP_CAM_GUARD_MIN = 6;      // modes with other values at once: a save's (FpCamGuard)
static const DWORD FP_SITE_CAM_FILE = 0x10C0DDBF;
static const DWORD FP_STR_SETTINGS  = 0x110E6364;
static const wchar_t FP_VANILLA_FILE[] = L".\\SplinterCell3Settings.ini";
static const wchar_t FP_FPSET_FILE[]   = L".\\.\\SplinterCell3Settings.ini";
static BYTE g_fpCamVanilla[FP_CAM_MODES * FP_CAM_SIZE];
static BYTE g_fpCamFp[FP_CAM_MODES * FP_CAM_SIZE];
static int  g_fpHaveVanilla, g_fpHaveFp;
static int FpReadCamSet(BYTE* cam, int fpSet, BYTE* out) {
    const BYTE* site = (const BYTE*)VA(FP_SITE_CAM_FILE);
    if (site[0] != 0x68 || *(const DWORD*)(site + 1) != VA(FP_STR_SETTINGS)) {
        RLog("first person: camera file name not matching (the other camera values not read)");
        return 0;
    }
    static BYTE s_keep[FP_CAM_MODES * FP_CAM_SIZE];
    memcpy(s_keep, cam + FP_CAM_PARAM, sizeof(s_keep));
    const DWORD alias = (DWORD)(fpSet ? FP_FPSET_FILE : FP_VANILLA_FILE), orig = VA(FP_STR_SETTINGS);
    WriteMem(VA(FP_SITE_CAM_FILE + 1), &alias, 4);
    g_fpAliasRead = fpSet ? 2 : 1;
    memset((void*)VA(FP_CAM_READ), 0, FP_CAM_MODES * 4);
    memset((void*)VA(FP_CAM_READING), 0, FP_CAM_MODES * 4);
    for (int m = 0; m < FP_CAM_MODES; m++) ((FpCamModeFn)VA(FP_FUNC_CAM_MODE))(cam, m);
    memset((void*)VA(FP_CAM_READ), 0, FP_CAM_MODES * 4);
    memset((void*)VA(FP_CAM_READING), 0, FP_CAM_MODES * 4);
    g_fpAliasRead = 0;
    WriteMem(VA(FP_SITE_CAM_FILE + 1), &orig, 4);
    memcpy(out, cam + FP_CAM_PARAM, FP_CAM_MODES * FP_CAM_SIZE);
    memcpy(cam + FP_CAM_PARAM, s_keep, sizeof(s_keep));
    const float* aim = (const float*)(out + 2 * FP_CAM_SIZE);
    const int ok = memcmp(out, g_fpCamCfg, FP_CAM_MODES * FP_CAM_SIZE) != 0 && (fpSet ? aim[9] < 1.f : aim[9] > 1.f);
    if (!ok) RLog("first person: %s camera values not read", fpSet ? "first person's" : "the game's own (for saves)");
    return ok;
}
static void FpReadCamSets(BYTE* cam) {
    static int s_tried;
    if (s_tried || !g_fpInstalled) return;
    s_tried = 1;
    if (g_cfg.firstPersonMode) {
        memcpy(g_fpCamFp, g_fpCamCfg, sizeof(g_fpCamFp));
        g_fpHaveFp = 1;
        g_fpHaveVanilla = FpReadCamSet(cam, 0, g_fpCamVanilla);
    } else {
        memcpy(g_fpCamVanilla, g_fpCamCfg, sizeof(g_fpCamVanilla));
        g_fpHaveVanilla = 1;
        g_fpHaveFp = FpReadCamSet(cam, 1, g_fpCamFp);
    }
}
static void FpInitCameraSettings(void* cam) {
    static int s_ok = -1;
    if (!cam || !ObjPtrOk(cam)) return;
    if (s_ok < 0) {
        const BYTE init[8] = {0x8B, 0x44, 0x24, 0x04, 0x56, 0x8B, 0x70, 0x0C};
        const BYTE mode[3] = {0x83, 0xEC, 0x20};
        const BYTE flags[5] = {0x68, 0xD8, 0xF1, 0x22, 0x11};       // push offset read flags (in init)
        s_ok = Check(FP_FUNC_CAM_INIT, init, 8) && Check(FP_FUNC_CAM_MODE, mode, 3) && Check(FP_FUNC_CAM_INIT + 0x2D, flags, 5);
        if (!s_ok) RLog("first person: camera settings reader not matching (a save's camera values stay)");
    }
    if (!s_ok) return;
    memset((void*)VA(FP_CAM_READ), 0, FP_CAM_MODES * 4);
    memset((void*)VA(FP_CAM_READING), 0, FP_CAM_MODES * 4);
    for (int m = 0; m < FP_CAM_MODES; m++) ((FpCamModeFn)VA(FP_FUNC_CAM_MODE))(cam, m);
    memcpy(g_fpCamCfg, (BYTE*)cam + FP_CAM_PARAM, sizeof(g_fpCamCfg));
    g_fpHaveCamCfg = 1;
    FpReadCamSets((BYTE*)cam);
}

// A save keeps the camera's values (m_camParam, every mode's): a loaded save puts the ones it was
// made with into the camera, after the level's own camera has read the config. So the camera keeps
// the config's values (FpCamGuard), and a save made in first person gets the game's own ones
// (FpSaveBegin).
static void* g_fpCamClass;          // EPlayerCam's class, once a camera has been seen
static void* g_fpCtrlClass;         // the player controller's class, once seen
static void* g_fpCamInited;         // the last camera given its values
static void FpCamSeen(void* cam) {
    if (!g_fpCamClass && cam && ObjPtrOk(cam)) g_fpCamClass = *(void**)((BYTE*)cam + 0x24);
}
// A camera without its values: a loaded one (none saved). Its first person mode's are never all
// zero once read (the walking ones are swapped while walking, those not).
static bool FpCamEmpty(const void* cam) {
    const BYTE* p = (const BYTE*)cam + FP_CAM_PARAM + FP_ECM_FIRSTPERSON * FP_CAM_SIZE;
    for (int i = 0; i < FP_CAM_SIZE; i++) if (p[i]) return false;
    return true;
}
// The camera keeps the config's values: any other ones in it (a save's, whatever brought them in)
// are replaced by them. First person on, not the walking mode's: the mod's own there (FpUpdatePlayer,
// FpSaveBegin).
// The values kept: first person's while it is on, the game's own while it is off.
static const BYTE* FpCamWanted() {
    if (g_fpActive) return g_fpHaveFp ? g_fpCamFp : g_cfg.firstPersonMode && g_fpHaveCamCfg ? g_fpCamCfg : 0;
    return g_fpHaveVanilla ? g_fpCamVanilla : !g_cfg.firstPersonMode && g_fpHaveCamCfg ? g_fpCamCfg : 0;
}
// Only a whole set of other values is replaced: a save's (it brings every mode's at once) or the
// other set when first person is turned on or off (FpUpdateActive: g_fpCamRewrite). A mode or two
// changed is the game's own doing while playing (the optic cable...): kept.
static int g_fpCamRewrite;
static void FpCamGuard(BYTE* cam) {
    const BYTE* want = FpCamWanted();
    if (!want) return;
    int differ = 0;
    for (int m = g_fpActive ? 1 : 0; m < FP_CAM_MODES; m++)
        if (memcmp(cam + FP_CAM_PARAM + m * FP_CAM_SIZE, want + m * FP_CAM_SIZE, FP_CAM_SIZE)) differ++;
    if (!differ) return;
    if (differ < FP_CAM_GUARD_MIN && !g_fpCamRewrite) return;
    if (!g_fpCamRewrite && g_fpActive) {
        // a save's values: a save is being loaded, Sam's first ticks come before the view is
        // worked out again. What was worked out before the load (walking him, the view's yaw,
        // the state) must not be applied to him: he was turned to the view of before the load
        // (in a vent then lined up with it sideways or backwards).
        g_fpFree = g_fpFaceOnly = g_fpSteerAction = 0;
        g_fpHaveYaw = 0;
        g_fpState[0] = 0;
        g_fpPawnSince = GetTickCount();
    }
    g_fpCamRewrite = 0;
    for (int m = g_fpActive ? 1 : 0; m < FP_CAM_MODES; m++) {
        BYTE* p = cam + FP_CAM_PARAM + m * FP_CAM_SIZE;
        const BYTE* c = want + m * FP_CAM_SIZE;
        if (!memcmp(p, c, FP_CAM_SIZE)) continue;
        memcpy(p, c, FP_CAM_SIZE);
    }
}
// (not by its address alone: a camera loaded later can be at the address of the one before it)
static void FpPitchSpeed(BYTE* cam);
static void FpEnsureCamInit(void* cam) {
    if (!cam || !ObjPtrOk(cam)) return;
    if (cam != g_fpCamInited || FpCamEmpty(cam)) {
        g_fpCamInited = cam;
        FpInitCameraSettings(cam);
    }
    FpCamGuard((BYTE*)cam);
    if (g_cfg.firstPersonMode && !g_fpActive) FpPitchSpeed((BYTE*)cam);   // (a co-op game: every camera)
}

// Before the camera's natives that use its values (FollowingRotation, which computes the view,
// FollowingCalcView, SetMode, UpdateView, UpdateOffset: GNatives 0x113127B8 entries), a camera
// without them (loaded) gets them: nothing of the camera runs on the empty ones.
static const DWORD FP_GNATIVES = 0x113127B8;
struct FpCamNative { int index; DWORD func; };
static const FpCamNative FP_CAM_NATIVES[5] = {
    {0x45E, 0x10C0D4C0}, {0x45F, 0x10C0D580}, {0x460, 0x10C08BB0}, {0x474, 0x10C0D420}, {0x475, 0x10C08790}};
extern "C" DWORD g_fpCamNativeOrig[5];
DWORD g_fpCamNativeOrig[5];
extern "C" void __cdecl FpCamNativeBefore(void* cam) {
    FpCamSeen(cam);
    FpEnsureCamInit(cam);
}
#define FP_CAM_THUNK(n) \
    "\n.globl _FpCamThunk" #n "\n_FpCamThunk" #n ":\n" \
    "    pushl %ecx\n    pushl %ecx\n    call _FpCamNativeBefore\n    addl $4, %esp\n    popl %ecx\n" \
    "    jmp *(_g_fpCamNativeOrig + 4 * " #n ")\n"
__asm__(FP_CAM_THUNK(0) FP_CAM_THUNK(1) FP_CAM_THUNK(2) FP_CAM_THUNK(3) FP_CAM_THUNK(4));
extern "C" void FpCamThunk0(); extern "C" void FpCamThunk1(); extern "C" void FpCamThunk2();
extern "C" void FpCamThunk3(); extern "C" void FpCamThunk4();
static void FirstPerson_InstallCamHooks() {
    FpInstallChildScenes();
    void (*thunks[5])() = {FpCamThunk0, FpCamThunk1, FpCamThunk2, FpCamThunk3, FpCamThunk4};
    for (int i = 0; i < 5; i++)
        if (*(DWORD*)VA(FP_GNATIVES + FP_CAM_NATIVES[i].index * 4) != VA(FP_CAM_NATIVES[i].func)) {
            RLog("first person: camera native %X not matching (a loaded camera may use the save's values)", FP_CAM_NATIVES[i].index);
            return;
        }
    for (int i = 0; i < 5; i++) {
        g_fpCamNativeOrig[i] = VA(FP_CAM_NATIVES[i].func);
        DWORD t = (DWORD)thunks[i];
        WriteMem(VA(FP_GNATIVES + FP_CAM_NATIVES[i].index * 4), &t, 4);
    }
}


static BYTE* g_fpWalkCam;          // camera the original ECM_Walking values come from
static BYTE  g_fpWalk[FP_CAM_SIZE];
static BYTE  g_fpWalkGood[FP_CAM_SIZE];   // the original ones as first seen (for a camera from a
static int   g_fpHaveWalkGood;            // save made with the aiming camera's values in them)

static void FpUpdatePlayer(void* ctrl) {
    static int s_offCam = -2;
    static HcBool s_crouched = {-2, 0}, s_proMove = {-2, 0};
    BYTE*& s_walkCam = g_fpWalkCam;
    BYTE*  s_walk = g_fpWalk;
    g_fpTick++;
    g_fpCtrl = ctrl;
    {
        void* before = g_fpPawn;
        g_fpPawn = ctrl ? ReadObjectProp(ctrl, L"Pawn", &g_offPawn) : 0;
        if (g_fpPawn && !ObjPtrOk(g_fpPawn)) g_fpPawn = 0;
        static void* s_ctrl;
        if (g_fpPawn != before || ctrl != s_ctrl) g_fpPawnSince = GetTickCount();
        s_ctrl = ctrl;
    }
    BYTE* cam = ctrl ? (BYTE*)ReadObjectProp(ctrl, L"m_camera", &s_offCam) : 0;
    if (cam && cam != g_fpCam && !ClassIsA(cam, L"EPlayerCam")) cam = 0;
    g_fpCam = cam;
    // Sam faces the view while he moves freely: the walking camera uses the aiming camera's
    // parameters (alignPawn turns him with the view). Elsewhere the original ones, so the game
    // turns him for its actions.
    if (cam) { FpCamSeen(cam); FpEnsureCamInit(cam); g_fpCtrlClass = *(void**)((BYTE*)ctrl + 0x24); }
    if (cam && cam != s_walkCam && !g_cfg.firstPersonMode && g_fpHaveFp) {
        // first person forced (I AM A SPLINTER CELL): its own walking values (the config has the
        // game's)
        s_walkCam = cam;
        memcpy(s_walk, g_fpCamFp, FP_CAM_SIZE);
        memcpy(cam + FP_CAM_PARAM, s_walk, FP_CAM_SIZE);
    }
    if (cam && cam != s_walkCam) {
        s_walkCam = cam;
        memcpy(s_walk, cam + FP_CAM_PARAM, FP_CAM_SIZE);
        // saved with the aiming camera's values in (before FpSaveBegin): the ones
        // first seen, if any
        const int copied = !memcmp(s_walk, cam + FP_CAM_PARAM + FP_ECM_FIRSTPERSON * FP_CAM_SIZE, FP_CAM_SIZE) ||
                           !memcmp(s_walk, cam + FP_CAM_PARAM + FP_ECM_FIRSTPERSONCR * FP_CAM_SIZE, FP_CAM_SIZE);
        if (copied && g_fpHaveWalkGood) memcpy(s_walk, g_fpWalkGood, FP_CAM_SIZE);
        else if (!copied && !g_fpHaveWalkGood) { memcpy(g_fpWalkGood, s_walk, FP_CAM_SIZE); g_fpHaveWalkGood = 1; }
    }
    const int kind = g_fpPawn ? FpStateKind(ctrl) : 0;
    const int proMove = kind ? HcBoolProp(ctrl, L"bInProMove", s_proMove) : 0;
    // carrying a body, holding someone: steered too, but only once the game has finished taking
    // hold (no transition, not putting him down, for FP_ACTION_SETTLE ms): the grab and the
    // pick-up turn and move Sam themselves
    static HcBool s_ctrlTrans = {-2, 0}, s_pawnTrans = {-2, 0}, s_grabPut = {-2, 0};
    static DWORD s_actionSince;
    int free = 0;
    const int grabPut = kind == 3 || kind == 4 ? HcBoolProp(ctrl, L"bInGrabPut", s_grabPut) : 0;
    // (holding someone this long, not putting him down: steered whatever the transition flags
    // say; one left set, after a loaded save, kept A / D turning the view)
    // (aiming while holding someone, s_GrabTargeting, too: A / D turned him there, also while
    // the pistol is put away)
    static DWORD s_holdSince;
    static int s_lastHoldKind;
    static void* s_grabAimState;
    g_fpGrabAim = kind == 6 && FpInState(ctrl, L"s_GrabTargeting", s_grabAimState);
    const int holdKind = kind == 3 || kind == 4 ? kind : g_fpGrabAim ? 7 : 0;
    const DWORD nowMs = GetTickCount();
    if (holdKind && !s_lastHoldKind) s_holdSince = nowMs;
    s_lastHoldKind = holdKind;
    const int ctrlTrans = holdKind ? HcBoolProp(ctrl, L"bInTransition", s_ctrlTrans) : 0;
    const int pawnTrans = holdKind ? HcBoolProp(g_fpPawn, L"bInTransition", s_pawnTrans) : 0;
    // lifting a body (s_Carry, from the ground or a guard just knocked out): its transition, from
    // the start of the state until it first ends (a save loaded while carrying: none), at most
    // FP_LIFT_MAX ms
    {
        static DWORD s_carrySince;
        static int s_liftDone;
        const int inCarry = kind == 3 && !wcscmp(g_fpState, L"s_Carry");
        if (!inCarry) { s_carrySince = 0; s_liftDone = 0; }
        else if (!s_carrySince) s_carrySince = nowMs | 1;
        // (since | 1 can be a millisecond ahead: counted as 0)
        const int ms = inCarry && (int)(nowMs - s_carrySince) > 0 ? (int)(nowMs - s_carrySince) : 0;
        if (inCarry && !ctrlTrans && !pawnTrans && ms >= (int)FP_LIFT_START) s_liftDone = 1;
        if (ms >= (int)FP_LIFT_MAX) s_liftDone = 1;
        const int lifting = inCarry && !s_liftDone && (ctrlTrans || pawnTrans || ms < (int)FP_LIFT_START);
        g_fpLifting = lifting;
        g_fpCarrying = inCarry;
    }
    // a transition flag left set (a loaded save): while aiming (drawing and putting the pistol
    // away are transitions, sidestepped through) once held FP_ACTION_STUCK; otherwise only once
    // it has been set FP_TRANS_STUCK without a break: the game's own moves while holding someone
    // (using a retinal scanner with him...) are transitions of a few seconds, and steering him
    // then took the scanner use away
    static DWORD s_transSince;
    const int anyTrans = holdKind && (ctrlTrans || pawnTrans);
    if (!anyTrans) s_transSince = 0;
    else if (!s_transSince) s_transSince = nowMs | 1;
    const int stuck = holdKind == 7 ? (int)(nowMs - s_holdSince) >= (int)FP_ACTION_STUCK
                                    : anyTrans && (int)(nowMs - s_transSince) >= (int)FP_TRANS_STUCK;
    if (holdKind && !grabPut && ((!ctrlTrans && !pawnTrans) || stuck)) {
        if (!s_actionSince) s_actionSince = nowMs | 1;
        free = (int)(nowMs - s_actionSince) >= (int)FP_ACTION_SETTLE;   // (since | 1: maybe 1 ms ahead)
    } else s_actionSince = 0;
    if (cam && cam[FP_CAM_MODE] == FP_ECM_WALKING) {
        const BYTE* from = s_walk;
        if ((kind == 1 && !proMove) || g_fpMgOn) {
            if (!g_fpMgOn) free = 1;
            const int mode = HcBoolProp(g_fpPawn, L"bIsCrouched", s_crouched) ? FP_ECM_FIRSTPERSONCR : FP_ECM_FIRSTPERSON;
            from = cam + FP_CAM_PARAM + mode * FP_CAM_SIZE;
        }
        memcpy(cam + FP_CAM_PARAM, from, FP_CAM_SIZE);
    }
    g_fpFree = free;
    g_fpTrans = g_fpPawn && (HcBoolProp(ctrl, L"bInTransition", s_ctrlTrans) || HcBoolProp(g_fpPawn, L"bInTransition", s_pawnTrans));
    // interrogating (s_Conversation): Sam (and the guard he holds) turns with the view, no limit;
    // a finishing move (choking, knocking out, killing) is limited like a transition
    // holding someone without a transition (interrogating, forward comms...): not walked by us
    // unless settled (free), but always turned with the view, without a limit
    g_fpFaceOnly = 0;
    g_fpSteerAction = free && holdKind;
    g_fpHoldKeys = holdKind != 0;
    g_fpHolding = kind == 3 || kind == 4 || g_fpGrabAim;
    g_fpAiming = kind == 6;
    // (aiming hanging from a pipe, or on a rope: s_RappellingTargeting; the game's aiming view
    // there is far above and behind him: the view stays at his eyes, the shots put on its line)
    // (and in a split jump between two walls: s_SplitTargeting, its aiming view far above him too)
    g_fpHohAim = g_fpAiming && (!wcscmp(g_fpState, L"s_HOHTargeting") || !wcscmp(g_fpState, L"s_RappellingTargeting")
                                || !wcscmp(g_fpState, L"s_SplitTargeting"));
    if (kind == 5) g_fpTrans = 1;
}

// The view: in front of Sam's eyes, following his head in everything he does. The height is
// smoothed a little (FP_Z_TIME, never more than FP_Z_LAG behind) against steps and the skeleton's
// small jolts. Read from the skeleton once per drawn frame (fresh: UGameEngine::Draw's view) and
// reused by the scenes and the sound of that frame; when it can't be read, the last view relative
// to the pawn is kept.
static const float FP_Z_TIME = 0.03f;
static const float FP_Z_LAG = 4.0f;

// Nothing comes inside the view. Another character (a guard held, interrogated, choked,
// carried...) is kept away, his head FP_CLEAR_R and his body FP_CLEAR_BODY (FpClearOf): the view is moved
// up from in front of Sam's eyes (FP_CLEAR_UP at most), and back a little towards the middle of his
// head (FP_CLEAR_BACK_MAX of the way at most: behind it, his hidden head's neck is seen from inside).
// The heads of the pawns near Sam (the
// level's controllers) are read from their skeletons as last built. Then the world: a box trace
// (Actor.Trace, FP_CLEAR_BOX) from the middle of his head to the view stops the view short of
// walls and objects. The view moves back quickly and comes forward again smoothly.
static const float FP_CLEAR_R = 20.0f;
static const float FP_CLEAR_R_HOLD = 24.0f;   // the head of the one Sam holds (interrogating, choking)
static const float FP_CLEAR_BACK_MAX = 0.6f;  // back towards the middle of his head at most
static const float FP_CLEAR_BODY = 16.0f;
static const float FP_CLEAR_UP = 14.0f;
static const float FP_LIFT_R = 22.0f;         // carrying a body: the view kept this far from its bones
static const float FP_LIFT_HEAD_R = 20.0f;    // ... and from its head bone
static const float FP_CLEAR_BOX = 5.0f;
static const float FP_CLEAR_IN = 0.04f;     // s to move back
static const float FP_CLEAR_OUT = 0.25f;    // s to come forward again

struct FpNear { float head[3], neck[3], loc[3]; void* pawn; };

static int FpNearHeads(const float cam[3], FpNear* out, int max) {
    static int s_offLevel = -2, s_offList = -2, s_offNext = -2, s_offPawn = -2;
    void* info = ReadObjectProp(g_fpPawn, L"Level", &s_offLevel);
    if (!info || !ObjPtrOk(info)) return 0;
    void* ctrl = ReadObjectProp(info, L"ControllerList", &s_offList);
    int n = 0;
    for (int k = 0; ctrl && k < 256 && n < max; k++) {
        void* p = ReadObjectProp(ctrl, L"Pawn", &s_offPawn);
        float loc[3];
        if (p && p != g_fpPawn && ObjPtrOk(p) && BhLocation(p, loc)) {
            const float dx = loc[0] - cam[0], dy = loc[1] - cam[1], dz = loc[2] - cam[2];
            const int head = g_fpBone.headOff >= 0 ? *(int*)((BYTE*)p + g_fpBone.headOff) : 0;
            const int neck = g_fpBone.neckOff >= 0 ? *(int*)((BYTE*)p + g_fpBone.neckOff) : 0;
            FpCoords c, nc;
            if (dx * dx + dy * dy + dz * dz < 200.f * 200.f && head && FpBone(p, head, c, 0)) {
                FpNear& r = out[n++];
                memcpy(r.head, c.o, 12);
                memcpy(r.loc, loc, 12);
                if (neck && FpBone(p, neck, nc, 0)) memcpy(r.neck, nc.o, 12);
                else memcpy(r.neck, c.o, 12);
                r.pawn = p;
            }
        }
        void* next = ReadObjectProp(ctrl, L"nextController", &s_offNext);
        if (!next || next == ctrl) break;
        ctrl = next;
    }
    return n;
}

// Clear of a character: of his head (FP_CLEAR_R) and of his body, from his neck down to the
// middle of his collision cylinder (FP_CLEAR_BODY).
static int FpClearOf(const float p[3], const FpNear* who, int n) {
    for (int i = 0; i < n; i++) {
        const FpNear& r = who[i];
        const float dx = p[0] - r.head[0], dy = p[1] - r.head[1], dz = p[2] - r.head[2];
        const float rh = g_fpHolding ? FP_CLEAR_R_HOLD : FP_CLEAR_R;
        const float rb = FP_CLEAR_BODY;
        if (dx * dx + dy * dy + dz * dz < rh * rh) return 0;
        float ab[3], ap[3];
        for (int k = 0; k < 3; k++) { ab[k] = r.loc[k] - r.neck[k]; ap[k] = p[k] - r.neck[k]; }
        const float l2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
        float t = l2 > 1e-3f ? (ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / l2 : 0.f;
        if (t < 0.f) t = 0.f;
        if (t > 1.f) t = 1.f;
        float d2 = 0.f;
        for (int k = 0; k < 3; k++) { const float e = ap[k] - ab[k] * t; d2 += e * e; }
        if (d2 < rb * rb) return 0;
    }
    return 1;
}

// Actor.Trace(HitLocation, HitNormal, TraceEnd, TraceStart, Extent, ..., bNoPawn) on Sam.
static int FpTrace(const float from[3], const float to[3], float hit[3], int type = 0, float extent = FP_CLEAR_BOX, int noPawn = 1) {
    static void* s_f;
    static int s_hit = -1, s_end = -1, s_start = -1, s_ext = -1, s_nopawn = -1, s_ret = -1, s_type = -1, s_failed;
    if (s_failed || !g_fpPawn) return 0;
    if (!s_f) {
        s_f = FpFindFunction(g_fpPawn, L"Trace");
        if (s_f) {
            s_hit = FpParamOffset(s_f, L"HitLocation");
            s_end = FpParamOffset(s_f, L"TraceEnd");
            s_start = FpParamOffset(s_f, L"TraceStart");
            s_ext = FpParamOffset(s_f, L"Extent");
            s_nopawn = FpParamOffset(s_f, L"bNoPawn");
            s_ret = FpParamOffset(s_f, L"ReturnValue");
            s_type = FpParamOffset(s_f, L"TraceType");
        }
        if (!s_f || s_hit < 0 || s_end < 0 || s_start < 0 || s_ext < 0 || s_ret < 0 || s_ret > 240) {
            RLog("first person: Trace not found (%p %d %d %d %d %d)", s_f, s_hit, s_end, s_start, s_ext, s_ret);
            s_failed = 1;
            return 0;
        }
    }
    alignas(16) BYTE parms[256] = {};
    memcpy(parms + s_end, to, 12);
    memcpy(parms + s_start, from, 12);
    float* ext = (float*)(parms + s_ext);
    ext[0] = ext[1] = ext[2] = extent;
    if (s_nopawn >= 0) *(DWORD*)(parms + s_nopawn) = noPawn ? 1 : 0;
    if (s_type >= 0) parms[s_type] = (BYTE)type;
    if (!FpLive(g_fpPawn)) return 0;
    ((FpProcessEventFn)(*(void***)g_fpPawn)[4])(g_fpPawn, s_f, parms, 0);
    if (!*(void**)(parms + s_ret)) return 0;
    memcpy(hit, parms + s_hit, 12);
    return hit[0] == hit[0] && hit[1] == hit[1] && hit[2] == hit[2];
}

// The optic cable under a door: the door (the controller's Interaction, an EDoorInteraction:
// MyDoor) and Sam's side of it, taken as the cable comes out. The door's slab is its static
// mesh's bounding box (UPrimitive.BoundingBox, found by its shape: thin, wide, tall) in the door's
// frame (Location, Rotation's yaw, DrawScale x DrawScale3D); the cable's view is told by it to be
// on the door's far side (H_FpCalcView).
static DWORD g_fpDoorUntil;     // GetTickCount() up to which the door is kept
static void* g_fpDoor;          // the door
static int   g_fpDoorSide;      // Sam's side of its slab (+1 / -1; 0: not known yet)
static int FpDoorNear() { return g_fpDoor && g_fpDoorUntil && (int)(g_fpDoorUntil - GetTickCount()) > 0; }
struct FpDoorBox { void* mesh; float mn[3], mx[3]; int thin, ok; };
static FpDoorBox* FpDoorBoxOf(void* door) {
    static FpDoorBox s_box;
    static int s_offMesh = -2;
    BYTE* mesh = (BYTE*)ReadObjectProp(door, L"StaticMesh", &s_offMesh);
    if (!mesh) return 0;
    if (s_box.mesh == mesh) return s_box.ok ? &s_box : 0;
    s_box.mesh = mesh;
    s_box.ok = 0;
    if (!ObjPtrOk(mesh + 0x240)) return 0;
    for (int off = 0x20; off <= 0x200 && !s_box.ok; off += 4) {
        const float* f = (const float*)(mesh + off);
        int good = 1;
        float e[3];
        for (int i = 0; i < 3 && good; i++) {
            if (!(f[i] == f[i]) || !(f[i + 3] == f[i + 3]) || fabsf(f[i]) > 2000.f || fabsf(f[i + 3]) > 2000.f) good = 0;
            e[i] = f[i + 3] - f[i];
        }
        if (!good) continue;
        const int thin = e[0] < e[1] ? 0 : 1;
        const float t = e[thin], w = e[1 - thin];
        if (t < 0.5f || t > 16.f || w < 24.f || w > 200.f || e[2] < 50.f || e[2] > 300.f) continue;
        memcpy(s_box.mn, f, 12);
        memcpy(s_box.mx, f + 3, 12);
        s_box.thin = thin;
        s_box.ok = 1;
    }
    return s_box.ok ? &s_box : 0;
}
// p in the door's frame (to: 1) or back (to: 0)
static int FpDoorFrame(void* door, float q[3], const float p[3], int to) {
    static int s_offRot = -2, s_offDS = -2, s_offDS3 = -2;
    float loc[3];
    if (!BhLocation(door, loc)) return 0;
    if (s_offRot == -2) s_offRot = BhPropOffset(door, L"Rotation", L"StructProperty");
    if (s_offDS == -2) s_offDS = BhPropOffset(door, L"DrawScale", L"FloatProperty");
    if (s_offDS3 == -2) s_offDS3 = BhPropOffset(door, L"DrawScale3D", L"StructProperty");
    if (s_offRot < 0) return 0;
    const float yaw = (float)(*(int*)((BYTE*)door + s_offRot + 4) & 0xFFFF) * (6.2831853f / 65536.f);
    float sc[3] = {1.f, 1.f, 1.f};
    const float ds = s_offDS >= 0 ? *(float*)((BYTE*)door + s_offDS) : 1.f;
    for (int i = 0; i < 3; i++) {
        sc[i] = ds * (s_offDS3 >= 0 ? ((float*)((BYTE*)door + s_offDS3))[i] : 1.f);
        if (!(fabsf(sc[i]) > 0.01f && fabsf(sc[i]) < 100.f)) sc[i] = 1.f;
    }
    const float c = cosf(yaw), sn = sinf(yaw);
    if (to) {
        const float dx = p[0] - loc[0], dy = p[1] - loc[1], dz = p[2] - loc[2];
        q[0] = (c * dx + sn * dy) / sc[0];
        q[1] = (-sn * dx + c * dy) / sc[1];
        q[2] = dz / sc[2];
    } else {
        const float lx = p[0] * sc[0], ly = p[1] * sc[1];
        q[0] = loc[0] + c * lx - sn * ly;
        q[1] = loc[1] + sn * lx + c * ly;
        q[2] = loc[2] + p[2] * sc[2];
    }
    return 1;
}
// The door of the state (and Sam's side of it), as it starts.
static void FpDoorTake(void* ctrl, const float center[3]) {
    static int s_offInter = -2, s_offDoor = -2;
    void* inter = ReadObjectProp(ctrl, L"Interaction", &s_offInter);
    void* door = inter && ClassIsA(inter, L"EDoorInteraction") ? ReadObjectProp(inter, L"MyDoor", &s_offDoor) : 0;
    if (!door || door == g_fpDoor) return;
    g_fpDoor = door;
    g_fpDoorSide = 0;
    FpDoorBox* b = FpDoorBoxOf(door);
    float q[3];
    if (!b || !FpDoorFrame(door, q, center, 1)) return;
    const int t = b->thin;
    g_fpDoorSide = q[t] >= (b->mn[t] + b->mx[t]) * 0.5f ? 1 : -1;
}
// Where the view goes (an offset from in front of the eyes) to be clear of the characters near
// Sam: looking down, first straight up (FP_CLEAR_UP at most: it stays in front of his neck, whose
// opening isn't seen from there, and looks over a guard he holds), else back towards
// the middle of his head and further back, level, along the view.
static void FpOthersClearance(const float eyes[3], const float center[3], float off[3]) {
    off[0] = off[1] = off[2] = 0.f;
    FpNear heads[16];
    const int n = FpNearHeads(eyes, heads, 16);
    if (!n || FpClearOf(eyes, heads, n)) return;
    // never back behind the middle of his head (FP_CLEAR_BACK_MAX of the way there at most): from
    // there his hidden head's neck is seen from inside. Up first, then back a little and up.
    for (int step = 0; step <= 5; step++) {
        const float t = FP_CLEAR_BACK_MAX * step / 5.f;
        for (float up = step ? 0.f : 2.f; up <= FP_CLEAR_UP; up += 2.f) {
            float p[3];
            for (int i = 0; i < 3; i++) p[i] = eyes[i] + (center[i] - eyes[i]) * t;
            p[2] += up;
            if (FpClearOf(p, heads, n)) {
                for (int i = 0; i < 3; i++) off[i] = p[i] - eyes[i];
                return;
            }
        }
    }
    for (int i = 0; i < 3; i++) off[i] = (center[i] - eyes[i]) * FP_CLEAR_BACK_MAX;   // not clear: as
    off[2] += FP_CLEAR_UP;                                                            // far as it goes
}
// Carrying a body (lifting it: the game swings it up past Sam's face; on his shoulder; putting it
// down): the view is pushed out of it wherever it would be inside, all along (no jump back into
// it when the lift is over): the body is its skeleton (every bone to its parent, FP_LIFT_R round, its head
// FP_LIFT_HEAD_R), read from the game each frame; the view goes straight out of the bone it is
// deepest in, again until it is out of all of them.
// The bones (names, parents) are the mesh's reference skeleton: the TArray of the mesh whose
// elements start with a bone name and end with the parent's index, one of them the pawn's neck.
struct FpSkel { void* mesh; int n; int name[256]; int parent[256]; };
static const int FP_SKEL_SCAN = 0x1000;     // the mesh's bytes searched for its skeleton
static FpSkel* FpSkeletonOf(void* pawn) {
    static FpSkel s_sk[6];
    static int s_n;
    static int s_offMesh = -2;
    BYTE* mesh = (BYTE*)ReadObjectProp(pawn, L"Mesh", &s_offMesh);
    if (!mesh || !ObjPtrOk(mesh) || !ObjPtrOk(mesh + FP_SKEL_SCAN)) return 0;
    for (int i = 0; i < s_n; i++) if (s_sk[i].mesh == mesh) return s_sk[i].n ? &s_sk[i] : 0;
    FpSkel& sk = s_sk[s_n < 6 ? s_n++ : 5];
    sk.mesh = mesh;
    sk.n = 0;
    const int neck = FpBoneName(pawn, g_fpBone.neckOff);
    int strides[24], nst = 0;
    for (int st = 0x3C; st <= 0x88 && nst < 24; st += 4) strides[nst++] = st;
    for (int st = 0x38; st >= 0x28 && nst < 24; st -= 4) strides[nst++] = st;
    int found = 0;
    for (int off = 0x28; off < FP_SKEL_SCAN && !found && neck; off += 4) {
        BYTE* data = *(BYTE**)(mesh + off);
        const int num = *(int*)(mesh + off + 4), max = *(int*)(mesh + off + 8);
        if (!data || ((DWORD)data & 3) || num < 8 || num > 256 || max < num || !ObjPtrOk(data)) continue;
        for (int si = 0; si < nst; si++) {
            const int st = strides[si];
            if (!ObjPtrOk(data + num * st - 4)) continue;
            // every element starts with a bone name, one of them the neck's
            int has = 0, ok = 1;
            for (int k = 0; k < num && ok; k++) {
                const int nm = *(int*)(data + k * st);
                if (nm <= 0 || nm > 400000) ok = 0;
                if (nm == neck) has = 1;
            }
            if (!ok || !has) continue;
            // the parent's index: the int field (the last one first) that is one for every bone
            // (the root's: itself, 0, or none, -1)
            // A field that only looks like it (a bone's depth, ...) is told from it by the
            // children counts: the bone's own field with its number of children (NumChildren)
            // must match the bones naming it as their parent.
            int po = -1;
            for (int f = st - 4; f >= 4; f -= 4) {
                int good = 1, linked = 0;
                for (int k = 0; k < num && good; k++) {
                    const int par = *(int*)(data + k * st + f);
                    if (k ? par < 0 || par >= k : par > 0 || par < -1) good = 0;
                    if (par > 0) linked++;
                }
                if (!good || linked <= num / 2) continue;           // (not a field of zeros)
                int cnt[256] = {};
                for (int k = 1; k < num; k++) cnt[*(int*)(data + k * st + f)]++;
                int matched = 0;
                for (int g = 4; g < st && !matched; g += 4) {
                    if (g == f) continue;
                    int all = 1;
                    for (int k = 0; k < num && all; k++) if (*(int*)(data + k * st + g) != cnt[k]) all = 0;
                    matched = all;
                }
                if (matched) { po = f; break; }
                if (po < 0) po = f;
            }
            if (po < 0) continue;
            for (int k = 0; k < num; k++) {
                sk.name[k] = *(int*)(data + k * st);
                sk.parent[k] = k ? *(int*)(data + k * st + po) : 0;
            }
            sk.n = num;
            found = 1;
            break;
        }
    }
    return sk.n ? &sk : 0;
}
// Push p out of a character's skeleton (every used bone to its parent, r round, its head headR):
// straight out of the bone it is deepest in, again until it is out of all of them. 1 if moved.
static int FpPushOut(void* body, const FpSkel* sk, const unsigned char* use, float r0, float headR, float p[3]) {
    static float s_pos[256][3];
    static unsigned char s_ok[256];
    for (int k = 0; k < sk->n; k++) {
        FpCoords c;
        s_ok[k] = (unsigned char)FpBone(body, sk->name[k], c, body == g_fpPawn);   // (his own: built now)
        if (s_ok[k]) memcpy(s_pos[k], c.o, 12);
    }
    const int head = FpBoneName(body, g_fpBone.headOff);
    int moved = 0;
    for (int it = 0; it < 8; it++) {
        float deep = 0.f, dir[3] = {0.f, 0.f, 1.f};
        for (int k = 0; k < sk->n; k++) {
            if ((use && !use[k]) || !s_ok[k] || !s_ok[sk->parent[k]]) continue;
            const float* a = s_pos[k];
            const float* b = s_pos[sk->parent[k]];
            const float r = sk->name[k] == head ? headR : r0;
            float ab[3], ap[3];
            for (int i = 0; i < 3; i++) { ab[i] = b[i] - a[i]; ap[i] = p[i] - a[i]; }
            const float l2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
            float t = l2 > 1e-3f ? (ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / l2 : 0.f;
            if (t < 0.f) t = 0.f;
            if (t > 1.f) t = 1.f;
            float e[3];
            for (int i = 0; i < 3; i++) e[i] = ap[i] - ab[i] * t;
            const float d = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
            if (r - d > deep) {
                deep = r - d;
                if (d > 1e-3f) for (int i = 0; i < 3; i++) dir[i] = e[i] / d;
                else { dir[0] = 0.f; dir[1] = 0.f; dir[2] = 1.f; }
            }
        }
        if (deep <= 0.f) break;
        for (int i = 0; i < 3; i++) p[i] += dir[i] * (deep + 0.5f);
        moved = 1;
    }
    return moved;
}
static void FpLiftPush(float p[3], const float eyes[3]) {
    if (!g_fpBone.coords) return;
    // the body: the controller's m_AttackTarget (s_Carry: whom he carries; an unconscious guard
    // has no controller of his own, so the characters' list, FpNearHeads, did not have him), else
    // the other character whose head is nearest
    void* body = 0;
    {
        static int s_offAt = -2;
        void* at = g_fpCtrl && ObjPtrOk(g_fpCtrl) ? ReadObjectProp(g_fpCtrl, L"m_AttackTarget", &s_offAt) : 0;
        if (at && at != g_fpPawn && ObjPtrOk(at) && FpSkeletonOf(at)) body = at;
    }
    FpNear nb[16];
    const int n = body ? 0 : FpNearHeads(eyes, nb, 16);
    float best = 1e9f;
    for (int i = 0; i < n; i++) {
        const float dx = nb[i].head[0] - eyes[0], dy = nb[i].head[1] - eyes[1], dz = nb[i].head[2] - eyes[2];
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < best) { best = d2; body = nb[i].pawn; }
    }
    if (!body) return;
    FpSkel* sk = FpSkeletonOf(body);
    if (!sk) return;
    FpPushOut(body, sk, 0, FP_LIFT_R, FP_LIFT_HEAD_R, p);
}
// A bone's name ("B L Clavicle"...: ESam.ukx) found by the engine's own FName::FName(const
// TCHAR*, EFindName) with FNAME_Find (0: not added); the name table keeps its texts as 8-bit
// strings (FNameEntry +Ch), not wide ones.
static const DWORD FP_FUNC_FNAME = 0x10CD4790;
static const BYTE  FP_FNAME_BYTES[8] = {0x83, 0xEC, 0x44, 0xA1, 0xD0, 0x36, 0x1D, 0x11};
typedef void* (__attribute__((thiscall)) *FpFNameFn)(int*, const wchar_t*, int);
static int FpNameIndex(const wchar_t* text) {
    static int s_ok = -1;
    if (s_ok < 0) {
        s_ok = Check(FP_FUNC_FNAME, FP_FNAME_BYTES, sizeof FP_FNAME_BYTES);
        if (!s_ok) RLog("first person: FName lookup not matching");
    }
    if (!s_ok) return 0;
    int n = 0;
    ((FpFNameFn)VA(FP_FUNC_FNAME))(&n, text, 0);
    return n;
}
static void FpHeadClearance(const float eyes[3], const float center[3], float off[3]) {
    FpOthersClearance(eyes, center, off);
    // (carrying a body; or a close attack, s_ShortRangeAttack: the guard he knifes or hits, right
    // against him, falls past the view: kept out of him too, m_AttackTarget)
    if (!g_fpCarrying && wcscmp(g_fpState, L"s_ShortRangeAttack")) return;
    float p[3];
    for (int i = 0; i < 3; i++) p[i] = eyes[i] + off[i];
    FpLiftPush(p, eyes);
    for (int i = 0; i < 3; i++) off[i] = p[i] - eyes[i];
}

// The aiming view (the game's own: the shots go where its middle is), blended in by aim (0..1) over
// the eyes in view. Places are kept along the view from the middle of Sam's head (ahead, to his
// right, up: "view frame"), so they turn with the view. The game's view passes through Sam's body
// when the weapon is drawn, when it changes hands (Q) and when it is put away:
//  - drawing: the aiming view all along (the weapon drawn where it is aimed from, as in third
//    person), but his eyes while it passes near his middle sideways (FP_AIM_DRAW_IN, _OUT);
//  - changing hands (EPlayerController.bLeftHandness changing): a move of its own, over
//    FP_SWAP_TIME, from where the view is to the other shoulder (where the aiming view stays on
//    that side), going through his eyes on the way without stopping there, then the aiming view;
//  - putting it away: from where the view last was to his eyes, as soon as the aiming view starts
//    going back (behind him) or Sam stops aiming;
//  - changing weapons (any transition while aiming, EPlayerController.bInTransition): the view
//    stays where it was until the game is done (a left handed Sam is switched to his right hand
//    and back for it), then on to the aiming view;
//  - anything else bringing the aiming view near his middle: to his eyes, and back out once it
//    has stopped. How far out it usually is gets learned for each camera mode, standing and
//    crouched, so crouching (or standing up) while aiming is not taken for any of these.
// view 0: not aiming (resets).
static void FpVfToWorld(const float c[3], float y, const float vf[3], float out[3]) {
    const float cy = cosf(y), sy = sinf(y);
    out[0] = c[0] + cy * vf[0] - sy * vf[1];
    out[1] = c[1] + sy * vf[0] + cy * vf[1];
    out[2] = c[2] + vf[2];
}
static void FpWorldToVf(const float c[3], float y, const float w[3], float out[3]) {
    const float cy = cosf(y), sy = sinf(y), dx = w[0] - c[0], dy = w[1] - c[1];
    out[0] = dx * cy + dy * sy;
    out[1] = -dx * sy + dy * cy;
    out[2] = w[2] - c[2];
}
static float FpSmooth(float t) { if (t <= 0.f) return 0.f; if (t >= 1.f) return 1.f; return t * t * (3.f - 2.f * t); }

static void FpAimBlend(float* view, const float pawn[3], const float crel[3], float aim, int entering, float dt) {
    static float s_ref[128];        // usual distance to his side, by camera mode * 2 + crouched
    static float s_set[128][3];     // where the aiming view stays (view frame, side as a distance)
    static int   s_key = -1;
    static int   s_trans;           // the key changed and the view has not been still since
    static float s_transRef;        // the usual distance before that
    static float s_prev[3], s_still;
    static int   s_unsafe;
    static float s_anc[3];          // the place used while not following the aiming view (view frame)
    static float s_w;               // 0: the place, 1: his eyes
    static HcBool s_crouch = {-2, 0}, s_leftProp = {-2, 0};
    static float s_lastVf[3], s_lastW;    // the place used last frame (view frame), its weight
    static int   s_leaving;
    static int   s_draw;
    static float s_drawT;
    static int   s_swap, s_lastLeft = -1; // changing hands: 1 the move, 2 waiting for the aiming view
    static float s_swapT, s_from[3], s_to[3];
    static float s_hand, s_handFrom[3];   // from the end of a move to the aiming view (1..0)
    static float s_handTime = FP_SWAP_HAND;
    static int   s_hold;                  // a transition while aiming (changing weapons): the view kept
    static float s_holdT, s_holdVf[3];
    if (!view) { s_unsafe = 0; s_w = 0.f; s_still = 0.f; s_leaving = 0; s_lastW = 0.f; s_swap = 0; s_hand = 0.f; return; }
    float k = FpSmooth(aim);
    float c[3], g[3], eyes[3];
    for (int i = 0; i < 3; i++) { c[i] = pawn[i] + crel[i]; g[i] = g_fpGameLoc[i]; }
    if (!g_fpHaveYaw) { for (int i = 0; i < 3; i++) view[i] += (g[i] - view[i]) * k; return; }
    const float y = (float)g_fpViewYaw * (3.14159265f / 32768.0f);
    FpWorldToVf(c, y, view, eyes);
    auto apply = [&](const float vf[3], float w) {          // the view: eyes .. place, by k * w
        float at[3];
        FpVfToWorld(c, y, vf, at);
        memcpy(s_lastVf, vf, sizeof(s_lastVf));
        s_lastW = w;
        for (int i = 0; i < 3; i++) view[i] += (at[i] - view[i]) * k * w;
    };
    // aiming while holding someone: the game's aiming camera is at his eyes, straight to it
    if (g_fpGrabAim) {
        float rel[3];
        FpWorldToVf(c, y, g, rel);
        s_leaving = 0; s_swap = 0; s_hold = 0; s_unsafe = 0; s_w = 0.f; s_draw = 0;
        // drawing the pistol: his arm and the pistol come up right in front of his face (no
        // transition flag for it); meanwhile the view is further back in his head, and goes to
        // the aiming camera once the pistol is in his hand (EPawn.HandItem, DoDrawW) and up
        // (FP_GRAB_DRAW_RAISE): no shooting before
        static float s_grabW, s_inHand;
        static int s_offHand = -2;
        if (s_offHand == -2 && g_fpPawn) s_offHand = BhPropOffset(g_fpPawn, L"HandItem", L"ObjectProperty");
        const int inHand = s_offHand < 0 || !g_fpPawn || *(void**)((BYTE*)g_fpPawn + s_offHand) != 0;
        if (entering) { s_grabW = 0.f; s_inHand = 0.f; }
        s_inHand = inHand ? s_inHand + dt : 0.f;
        if (s_inHand < FP_GRAB_DRAW_RAISE) { s_grabW -= dt / FP_GRAB_DRAW_IN; if (s_grabW < 0.f) s_grabW = 0.f; }
        else { s_grabW += dt / FP_GRAB_DRAW_OUT; if (s_grabW > 1.f) s_grabW = 1.f; }
        const float back[3] = {eyes[0] - FP_GRAB_DRAW_BACK, eyes[1], eyes[2] + FP_GRAB_DRAW_UP};
        const float gw = FpSmooth(s_grabW);
        float vf[3];
        for (int i = 0; i < 3; i++) vf[i] = back[i] + (rel[i] - back[i]) * gw;
        apply(vf, 1.f);
        return;
    }
    // putting the weapon away: from where the view last was to his eyes, not along with the game's
    // view going back through Sam
    if (!g_fpAiming) {
        s_leaving = 1;
        s_swap = 0;
        s_hold = 0;
        const float vf[3] = {s_lastVf[0], s_lastVf[1], s_lastVf[2]};
        apply(vf, s_lastW);
        return;
    }
    if (s_leaving) {            // aiming again on the way back: from where the view is
        s_leaving = 0;
        s_unsafe = 1;
        s_still = 0.f;
        s_w = 1.f - s_lastW;
        memcpy(s_anc, s_lastVf, sizeof(s_anc));
    }
    // the aiming view from the middle of his head along the view: ahead, to the side, up
    float rel[3];
    FpWorldToVf(c, y, g, rel);
    const float lat = fabsf(rel[1]);
    const float d2 = rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2];
    // the camera mode and posture: each has its own usual distance
    const int crouched = g_fpPawn && HcBoolProp(g_fpPawn, L"bIsCrouched", s_crouch) ? 1 : 0;
    const int key = (g_fpCam ? (g_fpCam[FP_CAM_MODE] & 63) : 0) * 2 + crouched;
    if (key != s_key) {
        // from a mode it was settled in while aiming (not the walking view it starts from)
        if (s_key >= 0 && !entering && aim >= 1.f && s_ref[s_key] > 0.f) {
            s_trans = 1;
            s_transRef = s_ref[s_key];
        } else s_trans = 0;
        s_key = key;
        s_still = 0.f;
    }
    // still: the aiming view is where it stays, how far out it is is its usual distance
    if (dt > 0.f) {
        const float m2 = (rel[0] - s_prev[0]) * (rel[0] - s_prev[0]) + (rel[1] - s_prev[1]) * (rel[1] - s_prev[1]) +
                         (rel[2] - s_prev[2]) * (rel[2] - s_prev[2]);
        if (!entering && m2 < FP_AIM_STILL * dt * FP_AIM_STILL * dt) s_still += dt;
        else s_still = 0.f;
    }
    memcpy(s_prev, rel, sizeof(s_prev));
    if (s_still >= FP_AIM_STILL_TIME && aim >= 1.f && !s_swap && !s_draw) {
        s_trans = 0;
        if (lat >= FP_AIM_SIDE_MIN) {
            s_ref[key] = lat;
            s_set[key][0] = rel[0]; s_set[key][1] = lat; s_set[key][2] = rel[2];
        }
    }
    float ref = s_ref[key] > 0.f ? s_ref[key] : FP_AIM_SIDE_DEF;
    // changing mode or posture: the smaller of the two, until the view is still again
    if (s_trans) ref = fminf(s_transRef, s_ref[key] > 0.f ? s_ref[key] : FP_AIM_SIDE_DEF);
    const float r = lat / ref;
    const int inHead = d2 < FP_AIM_HEAD_R * FP_AIM_HEAD_R;
    // the hand Sam aims with: right handed, the aiming view is to his right
    const int left = g_fpCtrl && ObjPtrOk(g_fpCtrl) ? HcBoolProp(g_fpCtrl, L"bLeftHandness", s_leftProp) : 0;
    const int handChanged = s_lastLeft >= 0 && left != s_lastLeft;
    s_lastLeft = left;

    // drawing the weapon
    if (entering) { s_draw = 1; s_drawT = 0.f; s_swap = 0; s_hand = 0.f; s_hold = 0; }
    if (s_draw) {
        s_drawT += dt;
        if ((s_still >= FP_AIM_OUT_STILL && aim >= 1.f && (lat >= FP_AIM_SIDE_MIN || inHead)) || s_drawT > 3.f) {
            s_draw = 0;
            if (lat >= FP_AIM_SIDE_MIN && !s_trans) {
                s_ref[key] = lat;
                s_set[key][0] = rel[0]; s_set[key][1] = lat; s_set[key][2] = rel[2];
            }
        } else {
            float w = (lat - FP_AIM_DRAW_IN) / (FP_AIM_DRAW_OUT - FP_AIM_DRAW_IN);
            if (inHead) w = 1.f;
            s_unsafe = 0;
            s_w = 0.f;
            apply(rel, FpSmooth(w));
            return;
        }
    }

    // the move to the other shoulder (toLeft: to his left), from a place (view frame)
    auto startSwap = [&](const float from[3], int toLeft) {
        memcpy(s_from, from, sizeof(s_from));
        const float sgn = toLeft ? -1.f : 1.f;
        if (s_set[key][1] > 0.f) { s_to[0] = s_set[key][0]; s_to[1] = sgn * s_set[key][1]; s_to[2] = s_set[key][2]; }
        else { s_to[0] = s_from[0]; s_to[1] = sgn * fmaxf(fabsf(s_from[1]), ref); s_to[2] = s_from[2]; }
        s_swap = 1;
        s_swapT = 0.f;
        s_hand = 0.f;
    };
    float here[3];                  // where the view was last frame (view frame)
    for (int i = 0; i < 3; i++) here[i] = eyes[i] + (s_lastVf[i] - eyes[i]) * s_lastW;

    // changing weapons (pistol / rifle) and anything else the game does in a transition while
    // aiming (EPlayerController.bInTransition; s_FirstPersonTargeting.NotifySwitchItem: a left
    // handed Sam is switched to his right hand to put the weapon away and draw the other one, and
    // back): the view stays where it was, on his side, until the game is done and its aiming view
    // has stopped; then on to it (on the other side: the move to the other shoulder)
    static HcBool s_transProp = {-2, 0};
    const int busy = g_fpCtrl && ObjPtrOk(g_fpCtrl) && HcBoolProp(g_fpCtrl, L"bInTransition", s_transProp);
    static int s_holdDone;          // given up on one (still in it after 5 s): not again until it ends
    if (!busy) s_holdDone = 0;
    if (busy && !s_hold && !s_holdDone && aim >= 1.f) {
        s_hold = 1;
        s_holdT = 0.f;
        memcpy(s_holdVf, here, sizeof(s_holdVf));
        s_swap = 0;
        s_hand = 0.f;
    }
    if (s_hold) {
        s_holdT += dt;
        float at[3];
        memcpy(at, s_holdVf, sizeof(at));
        if ((!busy && !g_fpRestoreLeft && s_still >= FP_AIM_OUT_STILL && lat >= FP_AIM_SIDE_MIN) || s_holdT > 6.f) {
            s_hold = 0;
            s_holdDone = busy;
            s_trans = 0;
            if (lat >= FP_AIM_SIDE_MIN) s_ref[key] = lat;
            if (rel[1] * at[1] < -1.f) startSwap(at, rel[1] < 0.f);   // ended on his other side
            else {
                s_hand = 1.f;
                s_handTime = FP_HOLD_OUT;
                memcpy(s_handFrom, at, sizeof(s_handFrom));
                s_unsafe = 0;
                s_w = 0.f;
            }
        } else { apply(at, 1.f); return; }
    }

    // changing hands: the move from where the view is to the other shoulder, through his eyes
    if (handChanged && aim >= 1.f) startSwap(here, left);
    if (s_swap) {
        s_swapT += dt;
        const float u = FpSmooth(s_swapT / FP_SWAP_TIME);
        const float b = sinf(3.14159265f * u);           // 0 .. 1 (his eyes, halfway) .. 0
        float vf[3];
        for (int i = 0; i < 3; i++) {
            const float base = s_from[i] + (s_to[i] - s_from[i]) * u;
            vf[i] = base + (eyes[i] - base) * b * b * (3.f - 2.f * b);
        }
        if (s_swapT >= FP_SWAP_TIME) {
            // the aiming view out on that side: from there to it; not yet: wait there
            const int there = rel[1] * s_to[1] > 0.f && lat >= 0.8f * fabsf(s_to[1]);
            if (there || s_swapT > FP_SWAP_TIME + 1.f) {
                s_swap = 0;
                s_hand = 1.f;
                s_handTime = FP_SWAP_HAND;
                memcpy(s_handFrom, s_to, sizeof(s_handFrom));
                s_unsafe = 0;
                s_w = 0.f;
            } else s_swap = 2;
        }
        if (s_swap) { apply(vf, 1.f); return; }
    }

    // putting the weapon away (it goes back behind him before Sam's state changes), or anything
    // else bringing the aiming view near his middle
    const int back = s_set[key][1] > 0.f && rel[0] < s_set[key][0] - FP_AIM_BACK;
    int unsafe;
    if (!s_unsafe) unsafe = r < FP_AIM_SIDE_IN || back;
    else unsafe = back || !(s_still >= FP_AIM_OUT_STILL && (lat >= FP_AIM_SIDE_MIN || inHead));
    if (s_unsafe && !unsafe) {  // where it stopped: its usual distance (also after a new mode or posture)
        s_trans = 0;
        if (lat >= FP_AIM_SIDE_MIN) s_ref[key] = lat;
    }
    if (unsafe && !s_unsafe) {  // from where the view is
        const float lw = s_lastW;
        for (int i = 0; i < 3; i++) s_anc[i] = eyes[i] + (s_lastVf[i] - eyes[i]) * lw;
        s_w = 0.f;
        s_hand = 0.f;
    }
    s_unsafe = unsafe;
    if (unsafe) {
        s_w += dt / FP_AIM_TO_EYES;
        if (s_w > 1.f) s_w = 1.f;
        apply(s_anc, 1.f - FpSmooth(s_w));
        return;
    }
    // the aiming view (out from his eyes after waiting there, or on from the end of a move)
    float vf[3];
    memcpy(vf, rel, sizeof(vf));
    if (s_hand > 0.f) {
        s_hand -= dt / s_handTime;
        const float h = FpSmooth(s_hand);
        for (int i = 0; i < 3; i++) vf[i] = rel[i] + (s_handFrom[i] - rel[i]) * h;
    }
    s_w -= dt / FP_AIM_FROM_EYES;
    if (s_w < 0.f) s_w = 0.f;
    apply(vf, 1.f - FpSmooth(s_w));
}

static int FpViewEyes(float out[3], int fresh) {
    static void*    s_pawn;
    static float    s_view[3];     // the view as used this frame
    static float    s_rel[3];      // the view relative to the pawn (last read)
    static unsigned s_tick;
    static float    s_z;           // smoothed view height (world)
    static LARGE_INTEGER s_last;
    static int      s_fails;
    float pawn[3], eyes[3], center[3];
    static float s_crel[3];        // the middle of the head relative to the pawn
    if (!g_fpPawn || !ObjPtrOk(g_fpPawn) || !BhLocation(g_fpPawn, pawn)) return 0;
    if (g_fpCam && g_fpCam[FP_CAM_MODE] == FP_ECM_DEAD) return 0;
    if (!fresh && s_pawn == g_fpPawn && s_tick == g_fpTick) { memcpy(out, s_view, 12); return 1; }
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = s_last.QuadPart ? (float)(now.QuadPart - s_last.QuadPart) / (float)freq.QuadPart : 0.f;
    s_last = now;
    if (dt < 0.f) dt = 0.f;
    if (dt > 0.1f) dt = 0.1f;
    if (FpEyes(g_fpPawn, eyes, center)) {
        // level ahead of the middle of his head along the view, not along his neck: bent over a
        // guard he holds, a point fixed in front of his face went down into his chest
        static int s_offRot = -2;
        if (s_offRot == -2) s_offRot = BhPropOffset(g_fpPawn, L"Rotation", L"StructProperty");
        const int yawU = g_fpHaveYaw ? g_fpViewYaw : s_offRot >= 0 ? *(int*)((BYTE*)g_fpPawn + s_offRot + 4) : 0;
        const float yaw = (float)yawU * (3.14159265f / 32768.0f);
        for (int i = 0; i < 3; i++) s_crel[i] = center[i] - pawn[i];
        // looking down, further ahead (as a head bends forward): above the neck the view looked
        // down into his body through the hidden head's opening
        float down = g_fpHaveYaw ? -(float)(short)(g_fpViewPitch & 0xFFFF) / (60.f * 182.044f) : 0.f;
        if (down < 0.f) down = 0.f;
        if (down > 1.f) down = 1.f;
        // holding someone (interrogating, choking...): further back and a little higher, where
        // the eyes of a man holding someone close are, not in the guard's face
        const float ahead = g_fpHolding ? FP_HOLD_AHEAD + FP_HOLD_DOWN_AHEAD * down : FP_VIEW_AHEAD + FP_VIEW_DOWN_AHEAD * down;
        s_rel[0] = s_crel[0] + cosf(yaw) * ahead;
        s_rel[1] = s_crel[1] + sinf(yaw) * ahead;
        s_rel[2] = s_crel[2] + (g_fpHolding ? FP_HOLD_UP : FP_VIEW_UP);
    } else {
        if (s_fails < 5) RLog("first person: eyes not read (%d)", ++s_fails);
        if (s_pawn != g_fpPawn) return 0;
    }
    const float z = pawn[2] + s_rel[2];
    if (s_pawn != g_fpPawn) s_z = z;
    else {
        s_z += (z - s_z) * (1.f - expf(-dt / FP_Z_TIME));
        if (s_z < z - FP_Z_LAG) s_z = z - FP_Z_LAG;
        if (s_z > z + FP_Z_LAG) s_z = z + FP_Z_LAG;
    }
    s_view[0] = pawn[0] + s_rel[0];
    s_view[1] = pawn[1] + s_rel[1];
    s_view[2] = s_z;
    // clear of other characters and of the world
    static float s_off[3];
    if (g_fpHaveYaw) {
        float c[3];
        for (int i = 0; i < 3; i++) c[i] = pawn[i] + s_crel[i];
        c[2] += s_view[2] - (pawn[2] + s_rel[2]);    // the same height smoothing
        float need[3];
        FpHeadClearance(s_view, c, need);
        const float nn = need[0] * need[0] + need[1] * need[1] + need[2] * need[2];
        const float no = s_off[0] * s_off[0] + s_off[1] * s_off[1] + s_off[2] * s_off[2];
        const float tc = nn > no ? FP_CLEAR_IN : FP_CLEAR_OUT;
        for (int i = 0; i < 3; i++) {
            s_off[i] += (need[i] - s_off[i]) * (1.f - expf(-dt / tc));
            if (s_pawn != g_fpPawn) s_off[i] = need[i];
        }
        float at[3];
        for (int i = 0; i < 3; i++) at[i] = s_view[i] + s_off[i];
        float hit[3];
        if (FpTrace(c, at, hit)) memcpy(at, hit, 12);
        memcpy(s_view, at, 12);
    }
    // aiming: the view goes to the game's own aiming view (the shots go where its middle is), and
    // back to the eyes when Sam stops aiming, over FP_AIM_TIME
    static float s_aim;
    const int entering = s_aim <= 0.f;
    const float aimTarget = g_fpAiming && !g_fpHohAim ? 1.f : 0.f;
    if (s_pawn != g_fpPawn) s_aim = aimTarget;
    else if (s_aim < aimTarget) { s_aim += dt / FP_AIM_TIME; if (s_aim > 1.f) s_aim = 1.f; }
    else if (s_aim > aimTarget) { s_aim -= dt / FP_AIM_TIME; if (s_aim < 0.f) s_aim = 0.f; }
    if (s_aim > 0.f) FpAimBlend(s_view, pawn, s_crel, s_aim, entering, dt);
    else FpAimBlend(0, pawn, s_crel, 0.f, 0, dt);
    s_pawn = g_fpPawn;
    s_tick = g_fpTick;
    memcpy(out, s_view, 12);
    return 1;
}

// While the view is at his eyes Sam's head is hidden (FpHideHead) and his trifocal goggles (an
// actor of their own, EPlayerController.Goggle, attached to the head) get Actor.bHidden; when the
// head can't be hidden alone, his whole pawn is hidden. Set on every drawn frame, and shown again
// as they were when the view leaves the eyes (death camera, cutscenes, any other view).
static HcBool g_fpHidden = {-2, 0};
struct FpHid { BYTE* actor; int wasHidden; };
static FpHid g_fpHid[2];   // 0: pawn, 1: goggles (hidden by us)

static void FpHideActor(FpHid& h, BYTE* actor) {
    if (h.actor && h.actor != actor) {                         // show the actor we hid
        if (ObjPtrOk(h.actor) && !h.wasHidden && g_fpHidden.off >= 0)
            *(DWORD*)(h.actor + g_fpHidden.off) &= ~g_fpHidden.mask;
        h.actor = 0;
    }
    if (!actor) return;
    if (!h.actor) {
        // (the goggles: a save made with them hidden by us kept them hidden; never hidden by the game)
        h.wasHidden = &h == &g_fpHid[1] ? 0 : HcBoolProp(actor, L"bHidden", g_fpHidden);
        h.actor = actor;
    }
    if (g_fpHidden.off >= 0) *(DWORD*)(actor + g_fpHidden.off) |= g_fpHidden.mask;
}

// What is attached to Sam (Actor.Attached): every EGoggle on him hidden with his head (the
// goggles coming down before the eyes for the optic cable were another EGoggle than the
// controller's).
struct FpAtt { BYTE* a; int was; };
static FpAtt g_fpAtt[16];
static int   g_fpNAtt;
static void FpAttachedHide(BYTE* pawn) {
    static int s_offAtt = -2;
    if (g_fpHidden.off < 0 && g_fpHidden.off != -2) return;
    BYTE* want[16];
    int nw = 0;
    if (pawn && ObjPtrOk(pawn)) {
        if (s_offAtt == -2) s_offAtt = BhPropOffset(pawn, L"Attached", L"ArrayProperty");
        if (s_offAtt >= 0) {
            BYTE** data = *(BYTE***)(pawn + s_offAtt);
            const int num = *(int*)(pawn + s_offAtt + 4);
            if (data && num > 0 && num <= 64 && ObjPtrOk(data) && ObjPtrOk(data + num - 1))
                for (int i = 0; i < num && nw < 16; i++) {
                    BYTE* a = data[i];
                    if (!a || !ObjPtrOk(a) || a == (BYTE*)g_fpHid[1].actor) continue;
                    if (ClassIsA(a, L"EGoggle")) want[nw++] = a;
                }
        }
    }
    for (int k = 0; k < g_fpNAtt; ) {      // shown again: no longer wanted hidden
        int keep = 0;
        for (int i = 0; i < nw; i++) if (want[i] == g_fpAtt[k].a) keep = 1;
        if (keep) { k++; continue; }
        if (ObjPtrOk(g_fpAtt[k].a) && !g_fpAtt[k].was && g_fpHidden.off >= 0) *(DWORD*)(g_fpAtt[k].a + g_fpHidden.off) &= ~g_fpHidden.mask;
        g_fpAtt[k] = g_fpAtt[--g_fpNAtt];
    }
    for (int i = 0; i < nw; i++) {
        int k = 0;
        while (k < g_fpNAtt && g_fpAtt[k].a != want[i]) k++;
        if (k == g_fpNAtt) {
            if (g_fpNAtt >= 16) continue;
            g_fpAtt[k].a = want[i];
            const int cur = HcBoolProp(want[i], L"bHidden", g_fpHidden);
            g_fpAtt[k].was = ClassIsA(want[i], L"EGoggle") ? 0 : cur;    // (never hidden by the game: a save made hidden)
            g_fpNAtt++;
        }
        if (g_fpHidden.off >= 0) *(DWORD*)(want[i] + g_fpHidden.off) |= g_fpHidden.mask;
    }
}

// His goggles are part of his model (bone "BF NVGoggles", under the head): lowered for the optic
// cable (or night vision) their lenses came down right before the eyes, drawn all the same (a
// pass of their own); shrunk to nothing (slot FP_GOG_SLOT) for as long as his head is hidden.
static void* g_fpGogPawn;           // the pawn whose goggles are shrunk
static void FpGogglesShrunk(void* pawn) {
    static int s_name = -1;
    if (s_name < 0) s_name = FpNameIndex(L"BF NVGoggles");
    if (g_fpGogPawn == pawn || !s_name || !g_fpBone.scale) return;
    // (put back only on the current pawn: a pawn of before, the menu's or a level's left behind, may
    // be gone though its memory still reads, its calls then crashing)
    if (g_fpGogPawn && g_fpGogPawn == g_fpPawn && ObjPtrOk(g_fpGogPawn)) FpScaleBone(g_fpGogPawn, s_name, 1.0f, FP_GOG_SLOT);
    g_fpGogPawn = pawn;
    if (pawn && ObjPtrOk(pawn)) FpScaleBone(pawn, s_name, 0.0f, FP_GOG_SLOT);
}

static void FpHideSam(void* ctrl, int hide) {
    static int s_offGoggle = -2;
    FpGogglesShrunk(hide && g_fpBone.scale ? g_fpPawn : 0);
    if (g_fpBone.scale) {
        if (hide) FpHideHead(g_fpPawn, 1);
        else if (g_fpHead.hidden) FpHideHead(g_fpHead.pawn, 0);
    }
    // (picking a lock: all of him hidden, the view held at his head as his arms reach for the lock)
    BYTE* pawn = ((hide && !g_fpBone.scale) || g_fpMgHold || g_fpMgHideSam) && g_fpPawn && ClassIsA(g_fpPawn, L"Actor") ? (BYTE*)g_fpPawn : 0;
    BYTE* goggle = hide && ctrl ? (BYTE*)ReadObjectProp(ctrl, L"Goggle", &s_offGoggle) : 0;
    if (goggle && goggle != g_fpHid[1].actor && !ClassIsA(goggle, L"Actor")) goggle = 0;
    FpHideActor(g_fpHid[0], pawn);
    FpHideActor(g_fpHid[1], goggle);
    FpAttachedHide(hide ? (BYTE*)g_fpPawn : 0);
}

// While he moves freely, carries a body or holds someone, Sam always faces the view and walks
// straight where the keys say,
// relative to the view (W / S forwards and backwards, A / D sideways), without turning first:
// right before his physics runs (FirstPerson_BeforeActorTick, his actor tick) his yaw is set to
// the view's and his acceleration to the keys' direction (PlayerController.aForward / aStrafe),
// replacing the walking state's own steering (s_PlayerWalking.SetPawnAccel / SetPawnRotation turn
// him towards the keys' direction first and only push him along his facing). His yaw is set again
// on every drawn frame, so he is drawn facing the view. His walk animations play facing the view.

// (never in a vent, nor in the first FP_FACE_SETTLE ms of a character: a loaded save's Sam)
static void FpFaceView(int yaw) {
    static int s_offRot = -2;
    if (!g_fpPawn || !ObjPtrOk(g_fpPawn)) return;
    if (!wcscmp(g_fpState, L"s_Vent") || GetTickCount() - g_fpPawnSince < FP_FACE_SETTLE) return;
    // the game moving him itself (MoveToDestination, PHYS_Linear: stepping onto or over something
    // low, the rim of the bank's sink; a hoist from the air; root motion): not turned. Its move
    // only ends once his yaw is within 5 of the one it turns him to (AController::
    // execMoveToDestination, pawn +0xF8 against +0x384): turned to the view every tick he never
    // got there, stuck, running in the air
    {
        static int s_offPhys = -2;
        if (s_offPhys == -2) s_offPhys = BhPropOffset(g_fpPawn, L"Physics", L"ByteProperty");
        const int phys = s_offPhys >= 0 ? *((BYTE*)g_fpPawn + s_offPhys) : 1;
        const int walkTrans = g_fpTrans && (!wcscmp(g_fpState, L"s_PlayerWalking") || !wcscmp(g_fpState, L"s_PlayerJumping"));
        if (phys == FP_PHYS_LINEAR || phys == FP_PHYS_ROOTMOTION || walkTrans) return;
    }
    if (s_offRot == -2) s_offRot = BhPropOffset(g_fpPawn, L"Rotation", L"StructProperty");
    if (s_offRot < 0) return;
    int* r = (int*)((BYTE*)g_fpPawn + s_offRot + 4);
    // a big turn (the view left off him by an action: a vent, a door...) at FP_FACE_RATE, not
    // at once; a mouse's turn (up to FP_FACE_SNAP in a call) at once
    static LARGE_INTEGER s_last;
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = s_last.QuadPart ? (float)(now.QuadPart - s_last.QuadPart) / (float)freq.QuadPart : 0.f;
    s_last = now;
    if (dt < 0.f || dt > 0.1f) dt = 0.1f;
    const int d = (short)((yaw - *r) & 0xFFFF);
    const int step = (int)(FP_FACE_RATE * 182.044f * dt) + 1;
    if ((d >= -(int)FP_FACE_SNAP && d <= (int)FP_FACE_SNAP) || step >= abs(d)) *r = yaw;
    else *r += d > 0 ? step : -step;
}

// First person forced (I AM A SPLINTER CELL, EnableFirstPersonMode off): the config has the game's
// own EPlayerCam.m_pitchSpeed (the camera's class default), first person's (FP_PITCH_SPEED, as its
// config edit) is set on the camera while it is on, the game's own (as first seen, in the menu)
// put back when it is off and for saves. With EnableFirstPersonMode the class default is first
// person's: left while it is on; in a co-op game (off) every camera gets the game's own (as the
// file has it, FpPitchFromFile), so both games' cameras turn alike.
static const float FP_PITCH_SPEED = 40000.f;    // g_fpEdits' m_pitchSpeed
static int   g_fpPitchOff = -2;
static void FpPitchSpeed(BYTE* cam) {
    if ((g_cfg.firstPersonMode && g_fpActive) || !g_fpInstalled || !cam || !ObjPtrOk(cam)) return;
    if (g_fpPitchOff == -2) g_fpPitchOff = BhPropOffset(cam, L"m_pitchSpeed", L"FloatProperty");
    if (g_fpPitchOff < 0) return;
    float* p = (float*)(cam + g_fpPitchOff);
    if (g_fpActive && !g_fpMgHold) *p = FP_PITCH_SPEED;
    else if (!g_fpHavePitch) { if (!g_cfg.firstPersonMode) { g_fpPitchVanilla = *p; g_fpHavePitch = 1; } }
    else if (*p == FP_PITCH_SPEED) *p = g_fpPitchVanilla;
}

// Every save (UGameEngine::SaveGame, engine vtable +E8h, called from the engine's tick for menu,
// quick and checkpoint saves alike): what first person changes on Sam and his camera is put back
// for it, so a save made in first person is one made without it. The camera gets the game's own
// values in every mode (g_fpCamVanilla; else the walking mode's own), the head its full size, the
// goggles (or Sam) are shown; right after the save the first person ones are back.
static const DWORD FP_VT_SAVEGAME   = 0x110D6288;
static const DWORD FP_FUNC_SAVEGAME = 0x10A44EE0;
typedef int (__attribute__((thiscall)) *FpSaveFn)(void*, const wchar_t*);
static BYTE  g_fpSaveCamKeep[FP_CAM_MODES * FP_CAM_SIZE];
static BYTE* g_fpSaveCam;
static int   g_fpSaveShown[2];
static BYTE* g_fpSaveAtt[16];
static int   g_fpSaveNAtt;
static float g_fpSavePitch;
static int   g_fpSavePitchSet;
static void FpSaveBegin() {
    BYTE* cam = g_fpCam && ObjPtrOk(g_fpCam) ? g_fpCam : 0;
    g_fpSaveCam = cam;
    g_fpSavePitchSet = 0;
    if (cam && !g_cfg.firstPersonMode && g_fpHavePitch && g_fpPitchOff >= 0) {   // forced: the game's own pitch speed
        g_fpSavePitch = *(float*)(cam + g_fpPitchOff);
        *(float*)(cam + g_fpPitchOff) = g_fpPitchVanilla;
        g_fpSavePitchSet = 1;
    }
    if (cam) {
        memcpy(g_fpSaveCamKeep, cam + FP_CAM_PARAM, sizeof(g_fpSaveCamKeep));
        if (g_fpHaveVanilla) memcpy(cam + FP_CAM_PARAM, g_fpCamVanilla, sizeof(g_fpCamVanilla));
        else if (g_fpWalkCam == cam) memcpy(cam + FP_CAM_PARAM, g_fpWalk, FP_CAM_SIZE);
    }
    void* pawn = g_fpHead.pawn;
    if (pawn && ObjPtrOk(pawn) && g_fpBone.scale) {
        const int head = FpBoneName(pawn, g_fpBone.headOff);
        if (head) FpScaleBone(pawn, head, 1.0f);
    }
    for (int i = 0; i < 2; i++) {
        g_fpSaveShown[i] = 0;
        if (g_fpHid[i].actor && ObjPtrOk(g_fpHid[i].actor) && !g_fpHid[i].wasHidden && g_fpHidden.off >= 0) {
            *(DWORD*)(g_fpHid[i].actor + g_fpHidden.off) &= ~g_fpHidden.mask;
            g_fpSaveShown[i] = 1;
        }
    }
    if (g_fpGogPawn) FpGogglesShrunk(0);
    if (g_fpArmPawn) FpArmsNear(0, 0);
    g_fpSaveNAtt = 0;
    for (int k = 0; k < g_fpNAtt; k++)
        if (ObjPtrOk(g_fpAtt[k].a) && !g_fpAtt[k].was && g_fpHidden.off >= 0) {
            *(DWORD*)(g_fpAtt[k].a + g_fpHidden.off) &= ~g_fpHidden.mask;
            g_fpSaveAtt[g_fpSaveNAtt++] = g_fpAtt[k].a;
        }
}
static void FpSaveEnd() {
    for (int k = 0; k < g_fpSaveNAtt; k++)
        if (ObjPtrOk(g_fpSaveAtt[k]) && g_fpHidden.off >= 0) *(DWORD*)(g_fpSaveAtt[k] + g_fpHidden.off) |= g_fpHidden.mask;
    g_fpSaveNAtt = 0;
    if (g_fpSaveCam && ObjPtrOk(g_fpSaveCam)) {
        memcpy(g_fpSaveCam + FP_CAM_PARAM, g_fpSaveCamKeep, sizeof(g_fpSaveCamKeep));
        if (g_fpSavePitchSet) *(float*)(g_fpSaveCam + g_fpPitchOff) = g_fpSavePitch;
    }
    g_fpSaveCam = 0;
    for (int i = 0; i < 2; i++)
        if (g_fpSaveShown[i] && g_fpHid[i].actor && ObjPtrOk(g_fpHid[i].actor))
            *(DWORD*)(g_fpHid[i].actor + g_fpHidden.off) |= g_fpHidden.mask;
}
static int __attribute__((thiscall)) H_FpSaveGame(void* engine, const wchar_t* name) {
    const int fp = g_fpActive;
    if (fp) FpSaveBegin();
    const int r = ((FpSaveFn)VA(FP_FUNC_SAVEGAME))(engine, name);
    if (fp) FpSaveEnd();
    return r;
}
static void FirstPerson_InstallSaveHook() {
    if (!g_fpInstalled) return;
    if (*(DWORD*)VA(FP_VT_SAVEGAME) != VA(FP_FUNC_SAVEGAME)) {
        RLog("first person: SaveGame not matching (saves keep the first person changes)");
        return;
    }
    const DWORD h = (DWORD)H_FpSaveGame;
    WriteMem(VA(FP_VT_SAVEGAME), &h, 4);
}

// gameplay.inc ActorTick_C, before every actor's tick.
// Is the controller in the script state of this name (its FStateFrame, UObject +Ch)?
static int FpInState(void* ctrl, const wchar_t* name, void*& cache) {
    BYTE* sf = *(BYTE**)((BYTE*)ctrl + 0xC);
    if (!sf || ((DWORD)sf & 3) || !ObjPtrOk(sf) || !ObjPtrOk(sf + 0x3C)) return 0;
    for (int off = 4; off < 0x40; off += 4) {
        BYTE* p = *(BYTE**)(sf + off);
        if (!p || p == (BYTE*)ctrl) continue;
        if (cache) { if (p == cache) return 1; continue; }
        if (!IsUObject(p)) continue;
        wchar_t buf[256];
        if (ObjName(p, buf, 256) && NameStarts(buf, L"State") && wcscmp(NameLeaf(buf), name) == 0) { cache = p; return 1; }
    }
    return 0;
}

// Sam's hand (EPlayerController.bLeftHandness: Q while aiming; the game's script puts him back
// right handed when the weapon is put away).
static void FpHandedness(void* ctrl) {
    static HcBool s_leftProp = {-2, 0};
    static void*  s_state;
    const int left = HcBoolProp(ctrl, L"bLeftHandness", s_leftProp);
    if (s_leftProp.off < 0) return;
    const int aiming = FpInState(ctrl, L"s_FirstPersonTargeting", s_state);
    // changing weapons in the left hand (and swapping the SC-20K's grip, s_SwitchAttachment: its
    // ProcessSwitchAttachment switches him to the right hand for it too; the game's own switch back
    // when it is over, s_FirstPersonTargeting.PlayerMove with bWasLeftHand, is tried once only, and
    // fails while the swap is still ending): the game puts Sam's weapon away and draws the other one
    // right handed (s_FirstPersonTargeting.NotifySwitchItem: switched to the right hand first, and
    // left there; there is only a right handed draw: making him left handed for the draw breaks
    // the weapon's hold). Once that is done the other weapon goes to his left hand as Q does
    // (EPlayerController.SwitchHandness, the game's own switch: it does nothing until it can), so
    // it stays in the hand the first one was in. Meanwhile the view stays where it was (FpAimBlend).
    {
        static HcBool s_transProp = {-2, 0};
        static int    s_prevLeft = -1, s_freed;
        static DWORD  s_freeSince;
        static void*  s_switch = (void*)-1;
        static void*  s_attachState;
        const int busy = HcBoolProp(ctrl, L"bInTransition", s_transProp);
        const DWORD nowMs = GetTickCount();
        const int inAim = aiming || FpInState(ctrl, L"s_SwitchAttachment", s_attachState);
        if (!inAim) g_fpRestoreLeft = 0;
        else if (s_prevLeft == 1 && !left && busy && !g_fpRestoreLeft) {
            g_fpRestoreLeft = 1;
            s_freed = 0;
        }
        if (g_fpRestoreLeft) {
            if (left) g_fpRestoreLeft = 0;
            else if (busy) s_freed = 0;           // still changing (it is not for a moment on the way)
            else {
                if (!s_freed) { s_freed = 1; s_freeSince = nowMs; }
                const DWORD idle = nowMs - s_freeSince;
                if (idle > 4000) g_fpRestoreLeft = 0;
                else if (idle >= FP_RESTORE_WAIT) {
                    if (s_switch == (void*)-1) s_switch = FpFindFunction(ctrl, L"SwitchHandness");
                    if (!s_switch) g_fpRestoreLeft = 0;
                    else if (!aiming) {}            // the grip swap not over yet
                    else {
                        alignas(16) BYTE parms[64] = {};
                        if (FpLive(ctrl)) ((FpProcessEventFn)(*(void***)ctrl)[4])(ctrl, s_switch, parms, 0);
                    }
                }
            }
        }
        s_prevLeft = inAim ? left : -1;
    }
}

// The game's MoveToDestination (PHYS_Linear: stepping onto or over something low, the rim of the
// bank's sink; hoists from the air): in first person it could stay on (the controller's latent
// action 0x44D, its poll) for good with Sam already where it moves him and standing still, him
// running in the air, the view held. Held FP_LINEAR_STUCK without him moving: ended as its poll
// ends it (AController::execPollMoveToDestination: the latent action 0, the controller's flag
// 0x200 off), the state's code goes on (his climb, his drop).
static void FpLinearStuck(BYTE* ctrl) {
    static DWORD s_since;
    static float s_at[3];
    BYTE* pw = (BYTE*)g_fpPawn;
    if (!pw || !ObjPtrOk(pw) || *(BYTE**)(ctrl + 0x2B4) != pw) { s_since = 0; return; }
    static int s_offPh = -2;
    if (s_offPh == -2) s_offPh = BhPropOffset(pw, L"Physics", L"ByteProperty");
    BYTE* frame = *(BYTE**)(ctrl + 0xC);
    const int moving = s_offPh >= 0 && *(pw + s_offPh) == FP_PHYS_LINEAR && frame && !IsBadReadPtr(frame + 0x28, 4)
                    && *(int*)(frame + 0x28) == FP_LATENT_MOVETODEST;
    if (!moving) { s_since = 0; return; }
    float l[3] = {};
    if (!BhLocation(pw, l)) return;
    const DWORD now = GetTickCount();
    const float dx = l[0] - s_at[0], dy = l[1] - s_at[1], dz = l[2] - s_at[2];
    if (!s_since || dx * dx + dy * dy + dz * dz > 0.25f) { s_since = now | 1; memcpy(s_at, l, sizeof(s_at)); return; }
    // already where it moves him (+368h; the hoist from the sink's rim starts him there): ended
    // as soon as he stays (FP_LINEAR_AT), turned as it turns him; anywhere else FP_LINEAR_STUCK
    const float* dst = (const float*)(pw + 0x368);
    const float ex = l[0] - dst[0], ey = l[1] - dst[1], ez = l[2] - dst[2];
    const int there = ex * ex + ey * ey + ez * ez < 0.25f;
    if ((int)(now - s_since) < (int)(there ? FP_LINEAR_AT : FP_LINEAR_STUCK)) return;
    static int s_offRot = -2;
    if (s_offRot == -2) s_offRot = BhPropOffset(pw, L"Rotation", L"StructProperty");
    if (there && s_offRot == 0xF4) *(int*)(pw + 0xF8) = (*(int*)(pw + 0xF8) & ~0xFFFF) | (*(int*)(pw + 0x384) & 0xFFFF);
    *(int*)(frame + 0x28) = 0;
    *(DWORD*)(ctrl + 0x2C0) &= ~0x200u;
    s_since = 0;
}

static int FpHoldOff(void* obj, const wchar_t* name, int* cache) {
    if (*cache == -2) *cache = BhPropOffset(obj, name, L"FloatProperty");
    return *cache;
}
static int g_fpHoldAxOff[4] = {-2, -2, -2, -2}, g_fpHoldCamOff[4] = {-2, -2, -2, -2};
static void FpHoldCamera(int begin, int end) {
    BYTE* cam = g_fpCam;
    if (!cam || !ObjPtrOk(cam)) return;
    for (int k = 0; k < 4; k++) {
        const int off = FpHoldOff(cam, FP_HOLD_CAM[k], &g_fpHoldCamOff[k]);
        if (off < 0) continue;
        float* v = (float*)(cam + off);
        if (begin && k < 2) g_fpHoldCamKeep[k] = *v;
        if (end) { if (k < 2) *v = g_fpHoldCamKeep[k]; }
        else *v = 0.f;
    }
}
// before / after the camera's tick: the mouse's axes 0 for it, put back after
static void FpHoldAxes(int zero) {
    void* ctrl = g_fpCtrl;
    if (!ctrl || !ObjPtrOk(ctrl)) return;
    for (int k = 0; k < 4; k++) {
        const int off = FpHoldOff(ctrl, FP_HOLD_AXES[k], &g_fpHoldAxOff[k]);
        if (off < 0) continue;
        float* v = (float*)((BYTE*)ctrl + off);
        if (zero) { g_fpHoldAxes[k] = *v; *v = 0.f; }
        else *v = g_fpHoldAxes[k];
    }
}

// The hacking minigame's actor (EHackingGameplay) as it ticks: its class found by name once.
static void FpNoteMinigameActor(void* actor) {
    static void* s_cls;
    static void* s_seen[512];
    void* cls = *(void**)((BYTE*)actor + 0x24);
    if (!cls) return;
    if (cls == s_cls) { g_fpHackActor = actor; g_fpHackTick = GetTickCount(); return; }
    if (s_cls) return;
    const unsigned h = ((DWORD)cls >> 4) & 511;
    for (unsigned k = 0; k < 8; k++) if (s_seen[(h + k) & 511] == cls) return;
    wchar_t buf[256];
    if (ObjName(cls, buf, 256) && !wcscmp(NameLeaf(buf), L"EHackingGameplay")) {
        s_cls = cls;
        g_fpHackActor = actor;
        g_fpHackTick = GetTickCount();
        return;
    }
    for (unsigned k = 0; k < 8; k++) if (!s_seen[(h + k) & 511]) { s_seen[(h + k) & 511] = cls; return; }
    s_seen[h] = cls;
}

// After an actor's tick: picking a lock, the mouse's axes back after the camera's tick
// On a pipe (hanging hand over hand, by hands or hands and legs): the keys move him along it,
// forward or backward, whatever the view: for the controller's tick its turn is his (level, his
// yaw) and the strafe keys are 0; after it the view's turn is put back, with what the mouse added.
// (The game tells forward from backward by the view's turn: looking up at the ceiling from under
// the pipe he didn't move; A / D went along as diagonals.)
static int g_fpPipeTick, g_fpPipeRot[2], g_fpPipeTmp[2];
static int FpOnPipe() {
    return !wcscmp(g_fpState, L"s_HandOverHand") || !wcscmp(g_fpState, L"s_HandOverHandFeetUp");
}
static void FpPipeTick(void* ctrl, int before) {
    static int s_offRot = -2, s_offStr = -2, s_offRotP = -2, s_offFwd = -2;
    if (s_offRot == -2) s_offRot = BhPropOffset(ctrl, L"Rotation", L"StructProperty");
    if (s_offFwd == -2) s_offFwd = BhPropOffset(ctrl, L"aForward", L"FloatProperty");
    if (s_offStr == -2) s_offStr = BhPropOffset(ctrl, L"aStrafe", L"FloatProperty");
    if (s_offRot < 0) return;
    int* r = (int*)((BYTE*)ctrl + s_offRot);
    if (before) {
        g_fpPipeTick = 0;
        if (!FpOnPipe() || !g_fpPawn || !ObjPtrOk(g_fpPawn)) return;
        if (s_offRotP == -2) s_offRotP = BhPropOffset(g_fpPawn, L"Rotation", L"StructProperty");
        if (s_offRotP < 0) return;
        g_fpPipeRot[0] = r[0]; g_fpPipeRot[1] = r[1];
        g_fpPipeTmp[0] = 0; g_fpPipeTmp[1] = *(int*)((BYTE*)g_fpPawn + s_offRotP + 4);
        r[0] = g_fpPipeTmp[0]; r[1] = g_fpPipeTmp[1];
        if (s_offStr >= 0) *(float*)((BYTE*)ctrl + s_offStr) = 0.f;
        // turned round (his yaw turned more than 120 degrees since backward was pressed, at once or
        // through an animation): backward held off until let go
        static int s_backYaw, s_backHeld;
        if (s_offFwd >= 0) {
            const float fwd = *(float*)((BYTE*)ctrl + s_offFwd);
            if (fwd < 0.f && !s_backHeld) { s_backHeld = 1; s_backYaw = g_fpPipeTmp[1]; }
            else if (fwd >= 0.f) s_backHeld = 0;
            if (s_backHeld && !g_fpPipeBackLatch && abs((short)((g_fpPipeTmp[1] - s_backYaw) & 0xFFFF)) > 21845)
                g_fpPipeBackLatch = 1;
        }
        if (g_fpPipeBackLatch && s_offFwd >= 0) {
            float* fw = (float*)((BYTE*)ctrl + s_offFwd);
            if (*fw < 0.f) *fw = 0.f;
            else if (!g_fpTrans) g_fpPipeBackLatch = 0;
        }
        g_fpPipeTick = 1;
    } else if (g_fpPipeTick) {
        g_fpPipeTick = 0;
        const int dp = (short)((r[0] - g_fpPipeTmp[0]) & 0xFFFF), dy = r[1] - g_fpPipeTmp[1];
        r[0] = (g_fpPipeRot[0] + dp) & 0xFFFF;
        r[1] = g_fpPipeRot[1] + dy;
    }
}

static void FpHohAimTarget(void* ctrl, int afterTick);
// Aiming from a pipe, a rope or a split jump (g_fpAimFix): the game traces the shots' line
// (UpdateCameraRotation: GetFireStart, the controller's place and turn) from its own camera's
// place, away from his eyes: its trace stopped on what that line met, not on what the view's
// middle is on, and the shot passed beside it. For the controller's tick its place is his eyes
// (the view's), so the game traces the view's very line; put back after.
static int   g_fpAimLocSet;
static float g_fpAimLocSaved[3], g_fpAimLocPut[3];
static void FpAimFromEyes(void* ctrl, int before) {
    static int s_off = -2;
    if (s_off == -2) s_off = BhPropOffset(ctrl, L"Location", L"StructProperty");
    if (s_off < 0) return;
    float* l = (float*)((BYTE*)ctrl + s_off);
    if (before) {
        if (g_fpAimLocSet && !memcmp(l, g_fpAimLocPut, 12)) memcpy(l, g_fpAimLocSaved, 12);   // (no tick after the last)
        memcpy(g_fpAimLocSaved, l, 12);
        memcpy(g_fpAimLocPut, g_fpConvLoc, 12);
        memcpy(l, g_fpConvLoc, 12);
        g_fpAimLocSet = 1;
    } else if (g_fpAimLocSet) {
        g_fpAimLocSet = 0;
        if (!memcmp(l, g_fpAimLocPut, 12)) memcpy(l, g_fpAimLocSaved, 12);   // (moved in its tick: left so)
    }
}
static void FirstPerson_AfterActorTick(void* actor) {
    if (g_fpActive && g_fpMgHold && actor && actor == (void*)g_fpCam) FpHoldAxes(0);
    if (g_fpActive && g_fpAimFix && actor && actor == g_fpCtrl && ObjPtrOk(actor)) FpHohAimTarget(actor, 1);
    if (g_fpAimLocSet && actor && actor == g_fpCtrl && ObjPtrOk(actor)) FpAimFromEyes(actor, 0);
    if (g_fpActive && actor && actor == g_fpCtrl && ObjPtrOk(actor)) FpPipeTick(actor, 0);
}

static void FirstPerson_BeforeActorTick(void* actor) {
    if (g_fpActive && actor) FpNoteMinigameActor(actor);
    if (g_fpActive && actor && actor == g_fpCtrl && ObjPtrOk(actor)) FpPipeTick(actor, 1);
    // aiming hanging by his legs: the view upside down (his head's); the mouse turned the aim the
    // other way on screen: its axes reversed for the controller's tick
    if (g_fpActive && g_fpFuAim && actor && actor == g_fpCtrl && ObjPtrOk(actor)) {
        static int s_off[4] = {-2, -2, -2, -2};
        static const wchar_t* const kAx[4] = {L"aTurn", L"aLookUp", L"aMouseX", L"aMouseY"};
        for (int k = 0; k < 4; k++) {
            if (s_off[k] == -2) s_off[k] = BhPropOffset(actor, kAx[k], L"FloatProperty");
            if (s_off[k] >= 0) { float* v = (float*)((BYTE*)actor + s_off[k]); *v = -*v; }
        }
    }
    // aiming from a pipe or a rope: the game's shots traced from his eyes (the view's place)
    if (g_fpActive && g_fpAimFix && actor && actor == g_fpCtrl && ObjPtrOk(actor)) FpAimFromEyes(actor, 1);
    if (g_fpActive && g_fpMgHold && actor && actor == (void*)g_fpCam) { FpHoldCamera(0, 0); FpHoldAxes(1); }
    if (actor && g_fpCamClass) {    // a loaded camera: its values before its, or its controller's, first tick
        void* cls = *(void**)((BYTE*)actor + 0x24);
        if (cls == g_fpCamClass) FpEnsureCamInit(actor);
        else if (cls == g_fpCtrlClass) {
            static int s_offCam = -2;
            void* cam = ReadObjectProp(actor, L"m_camera", &s_offCam);
            if (cam && ObjPtrOk(cam) && *(void**)((BYTE*)cam + 0x24) == g_fpCamClass) FpEnsureCamInit(cam);
        }
    }
    if (g_fpActive && actor && actor == g_fpCtrl && ObjPtrOk(actor)) { FpHandedness(actor); FpLinearStuck((BYTE*)actor); }
    static int s_offFwd = -2, s_offStr = -2, s_offAcc = -2, s_offRate = -2;
    // carrying, holding, interrogating: the game turns Sam (and the view) with A / D; the strafe
    // keys are taken away from it before the controller's tick (always, also while he takes hold
    // or puts his weapon away) and used here to sidestep (once he is steered)
    if (g_fpActive && actor && actor == g_fpCtrl && g_fpHoldKeys && ObjPtrOk(actor)) {
        static int s_off = -2;
        if (s_off == -2) s_off = BhPropOffset(actor, L"aStrafe", L"FloatProperty");
        if (s_off >= 0) {
            float* a = (float*)((BYTE*)actor + s_off);
            g_fpStrafe = *a;
            *a = 0.f;
        }
        return;
    }
    if (actor == g_fpCtrl && !g_fpSteerAction) g_fpStrafe = 0.f;
    if (!g_fpActive || !actor || actor != g_fpPawn || !(g_fpFree || g_fpFaceOnly) || !g_fpHaveYaw || !g_fpCtrl) return;
    if (GetTickCount() - g_fpYawTime > FP_YAW_FRESH) return;
    if (!ObjPtrOk(g_fpPawn) || !ObjPtrOk(g_fpCtrl)) return;
    if (s_offFwd == -2) {
        s_offFwd = BhPropOffset(g_fpCtrl, L"aForward", L"FloatProperty");
        s_offStr = BhPropOffset(g_fpCtrl, L"aStrafe", L"FloatProperty");
        s_offAcc = BhPropOffset(g_fpPawn, L"Acceleration", L"StructProperty");
        s_offRate = BhPropOffset(g_fpPawn, L"AccelRate", L"FloatProperty");
        if (s_offFwd < 0 || s_offStr < 0 || s_offAcc < 0)
            RLog("first person: steering properties not found (aForward %d aStrafe %d Acceleration %d): Sam not steered by the view",
                 s_offFwd, s_offStr, s_offAcc);
    }
    FpFaceView(g_fpViewYaw);
    if (!g_fpFree || s_offFwd < 0 || s_offStr < 0 || s_offAcc < 0) return;
    // in the air (jumping, falling: not PHYS_Walking) his acceleration is the game's own: steered
    // at the full walking rate there he flew about and, caught on an edge he couldn't land on
    // (the sink under the bank's mirror), kept floating, fast
    {
        static int s_offPhys = -2;
        if (s_offPhys == -2) s_offPhys = BhPropOffset(g_fpPawn, L"Physics", L"ByteProperty");
        const int phys = s_offPhys >= 0 ? *((BYTE*)g_fpPawn + s_offPhys) : 1;
        if (phys != 1 || !wcscmp(g_fpState, L"s_PlayerJumping")) return;
    }
    const float f = *(float*)((BYTE*)g_fpCtrl + s_offFwd);
    float r = *(float*)((BYTE*)g_fpCtrl + s_offStr);
    if (g_fpSteerAction && r == 0.f) r = g_fpStrafe > 0.f ? 1.f : g_fpStrafe < 0.f ? -1.f : 0.f;   // raw: its sign
    const float len = sqrtf(f * f + r * r);
    if (!(len > 0.01f)) return;                    // no keys: the game's own (stopping)
    const float y = (float)g_fpViewYaw * (3.14159265f / 32768.0f);
    const float cy = cosf(y), sy = sinf(y);
    float rate = s_offRate >= 0 ? *(float*)((BYTE*)g_fpPawn + s_offRate) : 0.f;
    if (!(rate > 1.f)) rate = 2048.f;
    float* acc = (float*)((BYTE*)g_fpPawn + s_offAcc);
    acc[0] = (f * cy - r * sy) / len * rate;       // forward (cos, sin) and right (-sin, cos)
    acc[1] = (f * sy + r * cy) / len * rate;
    acc[2] = 0.f;
}

// The controller based on something else (EStickyCamera.BeginEvent: SetBase(the camera), the
// view the camera's): the game's view, not his eyes.
static int FpRemoteView() {
    static int s_offBase = -2;
    void* b = g_fpCtrl && ObjPtrOk(g_fpCtrl) ? ReadObjectProp(g_fpCtrl, L"Base", &s_offBase) : 0;
    return b && b != g_fpPawn && b != g_fpCam && ObjPtrOk(b);
}
static int FpOwnView(void* actor) {
    if (g_fpOptic) return 0;
    if (FpRemoteView()) return 0;
    return actor && g_fpCtrl && (actor == g_fpCtrl || actor == g_fpPawn || actor == g_fpCam);
}

// While the game moves Sam himself (actions, aiming: anything but free movement), the view can't
// turn further than FP_LOOK_YAW from where his body faces, nor further up or down than
// FP_LOOK_PITCH, so his body (headless for the view) can't be looked at from inside; during a
// transition animation (choking a guard after an interrogation, taking hold...) the limit is
// FP_ANIM_LOOK degrees.
// The limit is applied to the drawn view and written back into the controller's and the camera's
// rotation, so the mouse stops at it and nothing jumps when the limit is lifted. Lifted or widened
// smoothly (FP_LOOK_TIME).
static const float FP_LOOK_YAW = 60.0f * 182.044f;
static const int   FP_ANIM_LOOK = 60;   // degrees the view may turn during a transition animation
static const float FP_LOOK_PITCH = 60.0f * 182.044f;
// hanging by his hands (a ledge, a pipe hand over hand), on a ladder (a hand up beside his head
// as he climbs): looked at from inside sideways or up. The view held nearer where he faces there:
// degrees to the side, up, and down (the lowest pitch: negative below level). Hanging under a pipe
// by his hands and legs (on his back, his body and legs before and below the view): the view
// looks up, wider to the sides, never down towards his body (eased there as he takes it).
static const struct { const wchar_t* state; float yaw, up, low; } FP_HANG[] = {
    {L"s_Ledge", 35.f, 50.f, -60.f}, {L"s_GrabbingLedge", 35.f, 50.f, -60.f},
    {L"s_HandOverHand", 35.f, 50.f, -60.f}, {L"s_GrabbingHandOverHand", 35.f, 50.f, -60.f},
    {L"s_HandOverHandFeetUp", 35.f, 50.f, -60.f},     // (letting go with his legs; else the view his head's, FpRollView)
    {L"s_NarrowLadder", 25.f, 50.f, -60.f}, {L"s_GrabbingNarrowLadder", 25.f, 50.f, -60.f},
    // on a rope (facing the wall, a hand up on the rope beside his head, his chest and legs below)
    {L"s_Rappelling", 35.f, 40.f, -35.f},
    // climbing a rope: hand over hand along it right before his face, the upper hand going past
    // it (looking aside, up or down: into an arm)
    {L"s_SBRopeClimb", 20.f, 25.f, -20.f},
};
static const float FP_LOOK_TIME = 0.15f;
// back to a wall (s_SideToWall): Sam faces along the wall (the way he sidesteps), his back to it;
// the limit (FP_LOOK_YAW) around his facing let the view turn into the wall right behind his head
// (the view all wall). The view is held around the wall's outward side instead (his right or
// left: the one his head faces), FP_STW_YAW either way, blended to over FP_STW_IN s
static const float FP_STW_YAW = 75.0f;
static const float FP_STW_IN = 0.3f;
static const float FP_SWITCH_YAW = 50.0f;   // swapping the SC-20K's grip: the view this far either side of his facing
// ... round a corner (he takes the next wall: its outward side 90 degrees on): the middle eased
// there (FP_STW_TURN_TIME s, a time constant) and the view turned with it, as he goes round
static const float FP_STW_TURN_TIME = 0.15f;
// ... looking round the wall's corner (EPlayerController.bPeeking, the key held): the view moved
// along the wall past its end (FP_STW_PEEK_SIDE, the way he faces; FP_STW_PEEK_OUT out from it)
// and turned FP_STW_PEEK_TURN degrees from facing out, round the corner (down the corridor behind
// it), level, eased in and out over FP_STW_PEEK_TIME s. The player's look is held meanwhile (the
// controller's turn as it was: the keys keep meaning what they did, and the view comes back to it)
// until the peek is over and the view back. (Turning the controller instead changes what the keys
// mean: the game ends the peek and turns Sam round.)
static const float FP_STW_PEEK_OUT = 6.0f;
static const float FP_STW_PEEK_SIDE = 32.0f;
static const float FP_STW_PEEK_TIME = 0.35f;
static const float FP_STW_PEEK_TURN = 160.0f;
static const float FP_STW_PEEK_HOLD = 0.3f;
static const float FP_VENT_MOVING = 3.0f;    // in a vent: crawling above this speed (the game aligns him then)

// The player's look (pitch, yaw) written into the controller's and the camera's rotation.
static void FpSetLook(void* ctrl, int pitch, int yaw) {
    static int s_offRot = -2;
    if (s_offRot == -2 && ctrl) s_offRot = BhPropOffset(ctrl, L"Rotation", L"StructProperty");
    if (s_offRot < 0) return;
    void* actors[2] = {ctrl, g_fpCam};
    for (int i = 0; i < 2; i++)
        if (actors[i] && ObjPtrOk(actors[i])) {
            int* r = (int*)((BYTE*)actors[i] + s_offRot);
            r[0] = pitch;
            r[1] = yaw;
        }
}

static int FpHeadBasis(void* pawn, float c[3], float f[3], float u[3]);
static void FpLimitLook(void* ctrl, int* rot) {
    static int s_offRot = -2;
    static float s_lim = 32768.f;   // current yaw limit
    static LARGE_INTEGER s_last;
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = s_last.QuadPart ? (float)(now.QuadPart - s_last.QuadPart) / (float)freq.QuadPart : 0.f;
    s_last = now;
    if (dt < 0.f || dt > 0.1f) dt = 0.1f;
    const int anim = FP_ANIM_LOOK;
    // getting into / out of a vent: the view turns with his head (FpRollView), not limited
    const int ventTrans = g_fpTrans && !wcscmp(g_fpState, L"s_Vent");
    // swapping the SC-20K's grip (s_SwitchAttachment, an aiming kind): Sam does not turn with the
    // view meanwhile (it turned all the way round): held to FP_SWITCH_YAW of his facing
    const int swAtt = !wcscmp(g_fpState, L"s_SwitchAttachment");
    const int unlimited = !swAtt && (ventTrans || g_fpFree || g_fpFaceOnly || g_fpAiming);
    int hang = -1;
    for (int k = 0; k < (int)(sizeof(FP_HANG) / sizeof(FP_HANG[0])); k++) if (!wcscmp(g_fpState, FP_HANG[k].state)) hang = k;
    const int stw = !wcscmp(g_fpState, L"s_SideToWall");
    float target = unlimited ? 32768.f : g_fpTrans ? (float)anim * 182.044f : FP_LOOK_YAW;
    if (hang >= 0 && !unlimited && (!g_fpTrans || target > FP_HANG[hang].yaw * 182.044f)) target = FP_HANG[hang].yaw * 182.044f;
    if (stw && !unlimited) target = FP_STW_YAW * 182.044f;
    if (swAtt) target = FP_SWITCH_YAW * 182.044f;
    if (g_fpStwPeekLock) return;    // (looking round a corner: the look held there)
    if (target > s_lim) s_lim = target;                     // widened at once (no jump: the view is inside)
    else s_lim += (target - s_lim) * (1.f - expf(-dt / FP_LOOK_TIME));
    if (unlimited || !g_fpPawn) return;
    if (s_offRot == -2) s_offRot = BhPropOffset(g_fpPawn, L"Rotation", L"StructProperty");
    if (s_offRot < 0) return;
    int pawnYaw = *(int*)((BYTE*)g_fpPawn + s_offRot + 4);
    // In a vent (s_Vent, not getting in or out) the game turns Sam toward where he looks (the
    // view as the camera's), and its own alignment to the vent's walls (when he crawls) turns him
    // all the way round once he is more than 90 degrees off: the view turned him sideways or
    // backwards. There: while he doesn't crawl, Sam keeps the yaw he had (put back at every
    // view); crawling, the game's alignment turns him and that is kept. The view is limited
    // around that yaw.
    {
        static int s_inVent, s_ventYaw;
        static int s_offVel = -2;
        const int vent = !g_fpTrans && !wcscmp(g_fpState, L"s_Vent");
        if (!vent) s_inVent = 0;
        else {
            if (s_offVel == -2) s_offVel = BhPropOffset(g_fpPawn, L"Velocity", L"StructProperty");
            const float* vel = s_offVel >= 0 ? (const float*)((BYTE*)g_fpPawn + s_offVel) : 0;
            const int crawling = vel && vel[0] * vel[0] + vel[1] * vel[1] > FP_VENT_MOVING * FP_VENT_MOVING;
            // only a turn toward the view, by no more than it (a loaded save, the game's own
            // turns: kept)
            const int turn = (short)((pawnYaw - s_ventYaw) & 0xFFFF);
            const int toView = (short)((rot[1] - s_ventYaw) & 0xFFFF);
            const int byView = turn && ((turn > 0) == (toView > 0)) && abs(turn) <= abs(toView) + 364 && abs(turn) < 8192;
            static void* s_pawn;
            if (s_pawn != g_fpPawn) { s_pawn = g_fpPawn; s_inVent = 0; }
            if (!s_inVent || crawling || !byView) { s_inVent = 1; s_ventYaw = pawnYaw; }
            else {
                *(int*)((BYTE*)g_fpPawn + s_offRot + 4) = s_ventYaw;
                pawnYaw = s_ventYaw;
            }
        }
    }
    // back to a wall: the middle of the limit the wall's outward side (FP_STW_YAW above)
    static float s_stwTurnAcc;      // the view's turn with it (whole units carried over)
    float stwTurn = 0.f;
    {
        static float s_w, s_undecided;
        static int s_out, s_haveOut;
        if (stw && g_fpPawn) {
            // (his head along the wall from the start: the side the view looks to, after a while)
            if (!s_haveOut) {
                s_undecided += dt;
                if (s_undecided > 0.5f) {
                    const float k = 3.14159265f / 32768.f, py = (float)pawnYaw * k, vy = (float)rot[1] * k;
                    const float d = cosf(vy) * -sinf(py) + sinf(vy) * cosf(py);
                    s_out = pawnYaw + (d >= 0.f ? 16384 : -16384);
                    s_haveOut = 1;
                }
            }
            float c[3], f[3], u[3];
            if (FpHeadBasis(g_fpPawn, c, f, u)) {
                const float k = 3.14159265f / 32768.f, py = (float)pawnYaw * k;
                const float hl = sqrtf(f[0] * f[0] + f[1] * f[1]);
                // (his head toward his right or left, clearly: the outward side; along the wall,
                // as he looks where he sidesteps: kept)
                const float d = hl > 0.3f ? (f[0] * -sinf(py) + f[1] * cosf(py)) / hl : 0.f;
                if (d > 0.5f || d < -0.5f) {
                    const int out = pawnYaw + (d > 0.f ? 16384 : -16384);
                    s_out = out;
                    s_haveOut = 1;
                }
            }
            if (s_haveOut) { s_w += dt / FP_STW_IN; if (s_w > 1.f) s_w = 1.f; }
        } else { s_w = 0.f; s_haveOut = 0; s_undecided = 0.f; }
        static float s_outD;     // the middle as drawn: eased to s_out
        static int s_outDOn;
        if (stw && s_haveOut) {
            if (!s_outDOn) { s_outDOn = 1; s_outD = (float)s_out; }
            const float dd = (float)(short)((s_out - (int)lrintf(s_outD)) & 0xFFFF);
            const float step = dd * (1.f - expf(-dt / FP_STW_TURN_TIME));
            s_outD += step;
            if (s_w >= 1.f && step != 0.f) { stwTurn += step; }
        } else s_outDOn = 0;
        const int outD = (int)lrintf(s_outD);
        g_fpStwHave = stw && s_haveOut;
        g_fpStwOut = outD;
        if (stw && s_haveOut) pawnYaw += (int)((float)(short)((outD - pawnYaw) & 0xFFFF) * FpSmooth(s_w));
    }
    int forceWrite = 0;
    if (stwTurn != 0.f) {
        s_stwTurnAcc += stwTurn;
        const int t = (int)s_stwTurnAcc;
        if (t) { rot[1] += t; s_stwTurnAcc -= (float)t; forceWrite = 1; }
    }
    int rel = (short)((rot[1] - pawnYaw) & 0xFFFF);
    const int lim = (int)s_lim;
    if (rel > lim) rel = lim;
    if (rel < -lim) rel = -lim;
    int pitch = (short)(rot[0] & 0xFFFF);
    const int pUp = hang >= 0 ? (int)(FP_HANG[hang].up * 182.044f) : (int)FP_LOOK_PITCH;
    // the lowest pitch: lowered at once, raised smoothly (FP_LOOK_TIME: the view brought up)
    static float s_low = -FP_LOOK_PITCH;
    float lowTarget = hang >= 0 ? FP_HANG[hang].low * 182.044f : -FP_LOOK_PITCH;
    if (lowTarget < s_low) s_low = lowTarget;
    else s_low += (lowTarget - s_low) * (1.f - expf(-dt / FP_LOOK_TIME));
    if (pitch > pUp) pitch = pUp;
    if (pitch < (int)s_low) pitch = (int)s_low;
    const int yaw = pawnYaw + rel;
    if (!forceWrite && yaw == rot[1] && pitch == (short)(rot[0] & 0xFFFF)) return;
    rot[1] = yaw;
    rot[0] = pitch & 0xFFFF;
    FpSetLook(ctrl, rot[0], rot[1]);
}

typedef void (__attribute__((thiscall)) *FpCalcViewFn)(void*, void**, float*, int*);

// eventPlayerCalcView(ViewActor&, CameraLocation&, CameraRotation&) for the drawn view and the
// sound: the location is Sam's eyes. The drawn view also decides whether his head is hidden
// (shown again for the death camera, cutscenes and any other view).
// Rolling (EPlayerController.s_Roll): the view turns with Sam's head, all the way round, from
// his eyes. His head's facing and up (learned in the neck bone's frame while he stands) give the
// view's axes, blended in and out from the player's view (FP_ROLL_IN, _OUT).
static float g_fpRollW;             // 0: the player's view, 1: his head's
static float g_fpRollLoc[3];        // the view this frame while rolling (also for the scene nodes)
static int   g_fpRollRot[3];

static void FpRotAxes(const int r[3], float X[3], float Y[3], float Z[3]) {
    const float k = 3.14159265f / 32768.f;
    const float SP = sinf(r[0] * k), CP = cosf(r[0] * k), SY = sinf(r[1] * k), CY = cosf(r[1] * k),
                SR = sinf(r[2] * k), CR = cosf(r[2] * k);
    X[0] = CP * CY; X[1] = CP * SY; X[2] = SP;
    Y[0] = SR * SP * CY - CR * SY; Y[1] = SR * SP * SY + CR * CY; Y[2] = -SR * CP;
    Z[0] = -(CR * SP * CY + SR * SY); Z[1] = CY * SR - CR * SP * SY; Z[2] = CR * CP;
}
static void FpAxesRot(const float X[3], const float Y[3], const float Z[3], int r[3]) {
    const float k = 32768.f / 3.14159265f;
    const float pitch = atan2f(X[2], sqrtf(X[0] * X[0] + X[1] * X[1])), yaw = atan2f(X[1], X[0]);
    const float y0[3] = {-sinf(yaw), cosf(yaw), 0.f};
    const float roll = atan2f(Z[0] * y0[0] + Z[1] * y0[1] + Z[2] * y0[2], Y[0] * y0[0] + Y[1] * y0[1] + Y[2] * y0[2]);
    r[0] = (int)lrintf(pitch * k) & 0xFFFF;
    r[1] = (int)lrintf(yaw * k) & 0xFFFF;
    r[2] = (int)lrintf(roll * k) & 0xFFFF;
}
// Sam's head: its middle, facing and up (world)
static int FpHeadBasis(void* pawn, float c[3], float f[3], float u[3]) {
    if (!g_fpHead.learned || g_fpHead.pawn != pawn) return 0;
    const int neck = FpBoneName(pawn, g_fpBone.neckOff);
    FpCoords n;
    if (!neck || !FpBone(pawn, neck, n)) return 0;
    const float *m = g_fpHead.localEye, *a = g_fpHead.localFwd, *b = g_fpHead.localUp;
    for (int i = 0; i < 3; i++) {
        c[i] = n.o[i] + m[0] * n.x[i] + m[1] * n.y[i] + m[2] * n.z[i];
        f[i] = a[0] * n.x[i] + a[1] * n.y[i] + a[2] * n.z[i];
        u[i] = b[0] * n.x[i] + b[1] * n.y[i] + b[2] * n.z[i];
    }
    if (!FpNorm(f)) return 0;
    const float d = u[0] * f[0] + u[1] * f[1] + u[2] * f[2];
    for (int i = 0; i < 3; i++) u[i] -= d * f[i];
    return FpNorm(u);
}
// His head bone itself (in the simple head mode only: his skeleton the game's, the head bone
// just scaled to nothing): its coords read with it full size for a moment (built, read, shrunk
// and built again). Its middle, facing and up as the neck's (FpHeadBasis) put in its frame at the
// first read (he stands as an action starts), then following it: his head tipping on his neck
// (drinking from the medkit) turns and moves the view with it.
static int FpHeadBoneBasis(void* pawn, float c[3], float f[3], float u[3], int fresh) {
    static void* s_pawn;
    static float s_lc[3], s_lf[3], s_lu[3];
    if (fresh) s_pawn = 0;
    if (!pawn || g_fpHeadSimpleOn != pawn || !g_fpBone.scale) return 0;
    const int head = FpBoneName(pawn, g_fpBone.headOff);
    if (!head) return 0;
    int nb = 0;
    FpScaleBone(pawn, head, 1.0f);
    FpBuildSkeleton(pawn, &nb);
    FpCoords h;
    const int ok = FpBone(pawn, head, h);
    FpScaleBone(pawn, head, 0.0f);
    FpBuildSkeleton(pawn, &nb);
    if (!ok) return 0;
    float* ax[3] = {h.x, h.y, h.z};
    for (int k = 0; k < 3; k++) if (!FpNorm(ax[k])) return 0;
    if (s_pawn != pawn && g_fpHead.headOk && g_fpHead.pawn == pawn) {
        // as learned with his head drawn (standing): the same in any pose he starts from
        memcpy(s_lc, g_fpHead.hC, 12); memcpy(s_lf, g_fpHead.hF, 12); memcpy(s_lu, g_fpHead.hU, 12);
        s_pawn = pawn;
    }
    if (s_pawn != pawn) {   // not learned so: from his neck's (as he starts: standing, best)
        float nc[3], nf[3], nu[3];
        if (!FpHeadBasis(pawn, nc, nf, nu)) return 0;
        for (int k = 0; k < 3; k++) {
            s_lc[k] = (nc[0] - h.o[0]) * ax[k][0] + (nc[1] - h.o[1]) * ax[k][1] + (nc[2] - h.o[2]) * ax[k][2];
            s_lf[k] = nf[0] * ax[k][0] + nf[1] * ax[k][1] + nf[2] * ax[k][2];
            s_lu[k] = nu[0] * ax[k][0] + nu[1] * ax[k][1] + nu[2] * ax[k][2];
        }
        s_pawn = pawn;
    }
    for (int i = 0; i < 3; i++) {
        c[i] = h.o[i] + s_lc[0] * ax[0][i] + s_lc[1] * ax[1][i] + s_lc[2] * ax[2][i];
        f[i] = s_lf[0] * ax[0][i] + s_lf[1] * ax[1][i] + s_lf[2] * ax[2][i];
        u[i] = s_lu[0] * ax[0][i] + s_lu[1] * ax[1][i] + s_lu[2] * ax[2][i];
    }
    if (!FpNorm(f)) return 0;
    const float d = u[0] * f[0] + u[1] * f[1] + u[2] * f[2];
    for (int i = 0; i < 3; i++) u[i] -= d * f[i];
    if (!FpNorm(u)) return 0;
    return 1;
}

// His head's middle, facing and up (FpHeadBasis) carried by his upper body (bone "B Spine2"):
// put in its frame once (as he first hangs so, his head straight on his body), then following it
// only, not his neck's or head's own turns.
static int FpSpineHead(void* pawn, float c[3], float f[3], float u[3]) {
    static int s_name = -1;
    static void* s_pawn;
    static float s_lc[3], s_lf[3], s_lu[3];
    if (s_name < 0) s_name = FpNameIndex(L"B Spine2");
    if (!s_name) return 0;
    FpCoords b;
    if (!FpBone(pawn, s_name, b)) return 0;
    float* ax[3] = {b.x, b.y, b.z};
    for (int k = 0; k < 3; k++) if (!FpNorm(ax[k])) return 0;
    if (s_pawn != pawn) {
        float hc[3], hf[3], hu[3];
        if (!FpHeadBasis(pawn, hc, hf, hu)) return 0;
        for (int k = 0; k < 3; k++) {
            s_lc[k] = (hc[0] - b.o[0]) * ax[k][0] + (hc[1] - b.o[1]) * ax[k][1] + (hc[2] - b.o[2]) * ax[k][2];
            s_lf[k] = hf[0] * ax[k][0] + hf[1] * ax[k][1] + hf[2] * ax[k][2];
            s_lu[k] = hu[0] * ax[k][0] + hu[1] * ax[k][1] + hu[2] * ax[k][2];
        }
        s_pawn = pawn;
    }
    for (int i = 0; i < 3; i++) {
        c[i] = b.o[i] + s_lc[0] * ax[0][i] + s_lc[1] * ax[1][i] + s_lc[2] * ax[2][i];
        f[i] = s_lf[0] * ax[0][i] + s_lf[1] * ax[1][i] + s_lf[2] * ax[2][i];
        u[i] = s_lu[0] * ax[0][i] + s_lu[1] * ax[1][i] + s_lu[2] * ax[2][i];
    }
    if (!FpNorm(f)) return 0;
    const float d = u[0] * f[0] + u[1] * f[1] + u[2] * f[2];
    for (int i = 0; i < 3; i++) u[i] -= d * f[i];
    return FpNorm(u);
}

// Turning round on a pipe: his arms swing over and past his head to take hold behind him; an arm
// whose wrist or forearm comes within FP_ARM_CLIP of the view is shrunk away (from the clavicle,
// slots FP_ARM2_SLOT..+1) while it is so near, shown again after.
static int   g_fpArmShrunk[2];
static void FpArmsNear(void* pawn, const float* view) {
    static int s_cl[2] = {-1, -1}, s_pts[2][2] = {{-1, -1}, {-1, -1}};
    if (s_cl[0] < 0) {
        s_cl[0] = FpNameIndex(L"B L Clavicle"); s_cl[1] = FpNameIndex(L"B R Clavicle");
        s_pts[0][0] = FpNameIndex(L"BR L Wrist"); s_pts[0][1] = FpNameIndex(L"B L Forearm");
        s_pts[1][0] = FpNameIndex(L"BR R Wrist"); s_pts[1][1] = FpNameIndex(L"B R Forearm");
    }
    if (!g_fpBone.scale) return;
    // (put back only on the current pawn)
    if (g_fpArmPawn && g_fpArmPawn != pawn) {
        if (g_fpArmPawn == g_fpPawn && ObjPtrOk(g_fpArmPawn))
            for (int k = 0; k < 2; k++) if (g_fpArmShrunk[k] && s_cl[k]) FpScaleBone(g_fpArmPawn, s_cl[k], 1.0f, FP_ARM2_SLOT + k);
        g_fpArmShrunk[0] = g_fpArmShrunk[1] = 0;
        g_fpArmPawn = 0;
    }
    if (!pawn || !ObjPtrOk(pawn) || !view) return;
    g_fpArmPawn = pawn;
    for (int k = 0; k < 2; k++) {
        if (!s_cl[k]) continue;
        // (read with the arm full size: shrunk, its bones sit at the clavicle)
        if (g_fpArmShrunk[k]) { FpScaleBone(pawn, s_cl[k], 1.0f, FP_ARM2_SLOT + k); int nb = 0; FpBuildSkeleton(pawn, &nb); }
        int isNear = 0;
        for (int j = 0; j < 2; j++) {
            FpCoords b;
            if (!s_pts[k][j] || !FpBone(pawn, s_pts[k][j], b)) continue;
            const float d[3] = {b.o[0] - view[0], b.o[1] - view[1], b.o[2] - view[2]};
            if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < FP_ARM_CLIP * FP_ARM_CLIP) isNear = 1;
        }
        if (isNear || g_fpArmShrunk[k]) FpScaleBone(pawn, s_cl[k], isNear ? 0.0f : 1.0f, FP_ARM2_SLOT + k);
        if (g_fpArmShrunk[k] && isNear) { int nb = 0; FpBuildSkeleton(pawn, &nb); }
        g_fpArmShrunk[k] = isNear;
    }
}

// Aiming from a pipe, a rope or a split jump: the game shoots at the controller's
// m_targetLocation, set in its tick (UpdateCameraRotation, from PlayerTick: traced along the
// controller's turn, from his eyes: FpAimFromEyes). Right after the controller's tick (afterTick)
// it is taken (how far along its trace stopped) and kept on the drawn view's line from his eyes
// (also as the view moves between ticks): the shots go where the crosshair, in the view's
// middle, is.
static void FpHohAimTarget(void* ctrl, int afterTick) {
    static int s_offT = -2, s_offRotC = -2;
    static float s_along = -1.f;
    if (s_offT == -2) s_offT = BhPropOffset(ctrl, L"m_targetLocation", L"StructProperty");
    if (s_offRotC == -2) s_offRotC = BhPropOffset(ctrl, L"Rotation", L"StructProperty");
    if (s_offT < 0 || s_offRotC < 0) return;
    const int* cr = (const int*)((BYTE*)ctrl + s_offRotC);
    const float k = 3.14159265f / 32768.f;
    const float p = (float)(short)(cr[0] & 0xFFFF) * k, y = (float)cr[1] * k;
    const float dir[3] = {cosf(p) * cosf(y), cosf(p) * sinf(y), sinf(p)};
    float* t = (float*)((BYTE*)ctrl + s_offT);
    if (afterTick) {     // the game's, just set: how far along it stopped, from his eyes
        const float r[3] = {t[0] - g_fpConvLoc[0], t[1] - g_fpConvLoc[1], t[2] - g_fpConvLoc[2]};
        s_along = r[0] * dir[0] + r[1] * dir[1] + r[2] * dir[2];
        if (s_along < FP_AIM_MIN) s_along = FP_AIM_MIN;
    }
    if (s_along < 0.f) return;
    float q[3];
    for (int i = 0; i < 3; i++) q[i] = g_fpConvLoc[i] + dir[i] * s_along;
    memcpy(t, q, 12);
}

static void FpRollView(void* ctrl, float* loc, int* rot) {
    static void* s_state;
    static LARGE_INTEGER s_freq, s_last;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!s_freq.QuadPart) QueryPerformanceFrequency(&s_freq);
    float dt = s_last.QuadPart ? (float)(now.QuadPart - s_last.QuadPart) / (float)s_freq.QuadPart : 0.f;
    s_last = now;
    if (dt > 0.1f) dt = 0.1f;
    static float s_inRoll;
    const int inRoll = FpInState(ctrl, L"s_Roll", s_state);
    s_inRoll = inRoll ? s_inRoll + dt : 0.f;
    // crouching or standing up while running enters s_Roll for a moment (~0.13 s) without a roll:
    // the view turns with his head only once it lasts (FP_ROLL_DELAY)
    // getting into / out of a vent (s_Vent's transitions): his eyes' look too, until he is in
    // control again
    const int ventMove = g_fpTrans && !wcscmp(g_fpState, L"s_Vent");
    // using a medkit (s_MedKit): his head's look too (the bottle brought to his mouth as he tips
    // his head; with the view held level it came down from above, as if to the top of his head)
    const int medkit = !wcscmp(g_fpState, L"s_MedKit");
    // hanging under a pipe by his hands and legs (s_HandOverHandFeetUp: on his back, his body and
    // legs before and below his face): the view his head's, turned by the mouse in his head's own
    // frame (sideways a turn of the head on its neck, the view tilting as it does looking up), up
    // to FP_FU_YAW sideways, FP_FU_UP towards the top of his head, FP_FU_DOWN towards his chest
    const int feetUp = !wcscmp(g_fpState, L"s_HandOverHandFeetUp");
    // an attack from a pipe overhead (s_ShortRangeAttack right after hanging from it: the inverted
    // neck snap, swung down by the legs): his head's look all through (the view held level it went
    // through his body and the pipe as he swung)
    static wchar_t s_prev[40], s_cur[40];
    static int s_hohAttack;
    if (wcscmp(s_cur, g_fpState)) {
        wcscpy(s_prev, s_cur);
        wcsncpy(s_cur, g_fpState, 39);
        s_cur[39] = 0;
        s_hohAttack = !wcscmp(s_cur, L"s_ShortRangeAttack") && (!wcscmp(s_prev, L"s_HandOverHandFeetUp") || !wcscmp(s_prev, L"s_HandOverHand"));
    }
    const int hohAttack = s_hohAttack && !wcscmp(g_fpState, L"s_ShortRangeAttack");
    // (his legs let go, back to his hands only: the transition after he hung so, still in that
    // state: the view back to the player's from its start, not his head's swinging round)
    static int s_fuSettled;
    if (!feetUp) s_fuSettled = 0;
    else if (!g_fpTrans) s_fuSettled = 1;
    // killing from there (the inverted neck snap, s_HandOverHandFeetUp's pro move: bInProMove):
    // the view his as ever (his body's, below), the mouse's turn held as it began
    static HcBool s_inPro = {-2, 0};
    const int proKill = feetUp && HcBoolProp(ctrl, L"bInProMove", s_inPro);
    const int fuView = feetUp && (proKill || !(s_fuSettled && g_fpTrans));
    g_fpFuView = fuView;
    g_fpProKill = proKill;
    static int s_pro;
    const int proStart = proKill && !s_pro;
    s_pro = proKill;
    // turning round on a pipe, by his hands (s_HandOverHand's transition with backward pressed or
    // his yaw flipped meanwhile): his head's look all through (he swings round under the pipe,
    // his facing flips at once; the view limited around it jumped, or turned faster than he did),
    // then the player's look from there (within the hanging limits), the backward key held off until
    // let go (FpPipeTick)
    static int s_ptCand, s_ptYaw, s_ptTrans;
    const int onHoh = !wcscmp(g_fpState, L"s_HandOverHand");
    {
        static int s_offRotP = -2, s_offFwd = -2;
        if (s_offRotP == -2 && g_fpPawn) s_offRotP = BhPropOffset(g_fpPawn, L"Rotation", L"StructProperty");
        if (s_offFwd == -2) s_offFwd = BhPropOffset(ctrl, L"aForward", L"FloatProperty");
        const int py = s_offRotP >= 0 && g_fpPawn && ObjPtrOk(g_fpPawn) ? *(int*)((BYTE*)g_fpPawn + s_offRotP + 4) : 0;
        const int trans = onHoh && g_fpTrans;
        if (trans && !s_ptTrans) {
            s_ptYaw = py;
            s_ptCand = s_offFwd >= 0 && *(float*)((BYTE*)ctrl + s_offFwd) < 0.f;
        }
        if (trans && abs((short)((py - s_ptYaw) & 0xFFFF)) > 16384) s_ptCand = 1;
        if (!trans) s_ptCand = 0;
        s_ptTrans = trans;
    }
    const int pipeTurn = onHoh && g_fpTrans && s_ptCand;
    if (pipeTurn && !g_fpPipeTurn) g_fpPipeBackLatch = 1;
    g_fpPipeTurn = pipeTurn;
    // drawing or putting away his pistol hanging from a pipe: his arms near the view shrunk too
    // (FpArmsNear; hanging by his hands: CalcView, the view not his head's)
    const int aimArms = g_fpHohAim && g_fpTrans;
    if (!pipeTurn && !aimArms && g_fpArmPawn) FpArmsNear(0, 0);
    // aiming hanging by his legs (head down): the view at his head, as his head all through his
    // swing down (g_fpTrans); then turned as the controller (where the shots go), his head's way up
    // (upside down), eased (FP_FU_AIM_EASE)
    const int fuAim = g_fpFuAim;
    // lifting a body onto his shoulder: the view his head's (his eyes look away from the body as
    // it swings up past him; the player's look went into it), kept out of the body; at the end
    // the player's look put where his head looks then (no swing back)
    // (and a close attack, s_ShortRangeAttack: the guard in front of him falls past the view; his
    // eyes follow him down and away)
    const int closeKill = !wcscmp(g_fpState, L"s_ShortRangeAttack");
    const int lifting = g_fpLifting || closeKill;
    static int s_lifting;
    if (!lifting && s_lifting && g_fpRollW > 0.f) {
        float AX[3], AY[3], AZ[3];
        FpRotAxes(g_fpRollRot, AX, AY, AZ);
        const float kr = 32768.f / 3.14159265f;
        int np = (int)(asinf(AX[2] > 1.f ? 1.f : AX[2] < -1.f ? -1.f : AX[2]) * kr);
        if (np > (int)FP_LOOK_PITCH) np = (int)FP_LOOK_PITCH;
        if (np < -(int)FP_LOOK_PITCH) np = -(int)FP_LOOK_PITCH;
        const int ny = (int)(atan2f(AX[1], AX[0]) * kr);
        rot[0] = np & 0xFFFF;
        rot[1] = rot[1] + (short)((ny - rot[1]) & 0xFFFF);
        FpSetLook(ctrl, rot[0], rot[1]);
    }
    s_lifting = lifting;
    const int rolling = (inRoll && s_inRoll >= FP_ROLL_DELAY) || ventMove || medkit || fuView || hohAttack || pipeTurn || fuAim || lifting;
    if (rolling) { g_fpRollW += dt / FP_ROLL_IN; if (g_fpRollW > 1.f) g_fpRollW = 1.f; }
    else { g_fpRollW -= dt / FP_ROLL_OUT; if (g_fpRollW < 0.f) g_fpRollW = 0.f; }
    float c[3], f[3], u[3];
    static int s_medkit;
    const int medkitStart = medkit && !s_medkit, medkitEnd = !medkit && s_medkit;
    s_medkit = medkit;
    // the medkit used: the view back to where the player looked as he began (the controller's and
    // the camera's turn put back; the game turned it meanwhile), blended to from his head's look
    static int s_startRot[2], s_haveStart;
    if (medkitStart) { s_startRot[0] = rot[0]; s_startRot[1] = rot[1]; s_haveStart = 1; }
    if (medkitEnd && s_haveStart) {
        s_haveStart = 0;
        rot[0] = s_startRot[0];
        rot[1] = s_startRot[1];
        FpSetLook(ctrl, rot[0], rot[1]);
    }
    static int s_fu, s_fu0[2];
    {
        if (fuView && !s_fu) { s_fu0[0] = rot[0]; s_fu0[1] = rot[1]; }
        static int s_hoh, s_pt;
        // let go with his legs (back to his hands only), or the attack from the pipe over: the
        // player's look from where the view was, within the limits of what comes next (hanging by
        // his hands: FP_HANG's; else FP_LOOK_PITCH up or down): the view blends to it, no later snap
        const int fuEnd = !fuView && s_fu && !proKill && !fuAim;
        if (fuEnd || (!hohAttack && s_hoh) || (!pipeTurn && s_pt)) {
            // (his legs let go: where the player looked as he lifted them, as hanging by his hands)
            rot[0] = (fuEnd ? s_fu0[0] : g_fpRollRot[0]) & 0xFFFF;
            rot[1] = fuEnd ? s_fu0[1] : g_fpRollRot[1];
            int hk = -1;
            const wchar_t* lim = fuEnd ? L"s_HandOverHand" : g_fpState;
            for (int k = 0; k < (int)(sizeof(FP_HANG) / sizeof(FP_HANG[0])); k++) if (!wcscmp(lim, FP_HANG[k].state)) hk = k;
            int pitch = (short)(rot[0] & 0xFFFF);
            const int up = hk >= 0 ? (int)(FP_HANG[hk].up * 182.044f) : (int)FP_LOOK_PITCH;
            const int low = hk >= 0 ? (int)(FP_HANG[hk].low * 182.044f) : -(int)FP_LOOK_PITCH;
            if (pitch > up) pitch = up;
            if (pitch < low) pitch = low;
            rot[0] = pitch & 0xFFFF;
            static int s_offRotP = -2;
            if (s_offRotP == -2 && g_fpPawn) s_offRotP = BhPropOffset(g_fpPawn, L"Rotation", L"StructProperty");
            if (hk >= 0 && s_offRotP >= 0 && g_fpPawn && ObjPtrOk(g_fpPawn)) {
                const int py = *(int*)((BYTE*)g_fpPawn + s_offRotP + 4), ly = (int)(FP_HANG[hk].yaw * 182.044f);
                int rel = (short)((rot[1] - py) & 0xFFFF);
                if (rel > ly) rel = ly;
                if (rel < -ly) rel = -ly;
                rot[1] = py + rel;
            }
            FpSetLook(ctrl, rot[0], rot[1]);
        }
        s_fu = fuView;
        s_hoh = hohAttack;
        s_pt = pipeTurn;
    }
    const int byHead = medkit && g_fpPawn && FpHeadBoneBasis(g_fpPawn, c, f, u, medkitStart);
    // hanging under a pipe: his head's look as his upper body carries it (FpSpineHead): his head
    // turning itself (to look at a guard coming under him) turned the view
    int bySpine = !byHead && fuView && g_fpPawn && FpSpineHead(g_fpPawn, c, f, u);
    static int s_spineOn;
    const int spineStart = bySpine && !s_spineOn;
    s_spineOn = bySpine;
    if (bySpine) {
        // from where his head really is (his neck's: the view stays at his eyes as he bends; at a
        // place fixed on his upper body it went inside his neck and shoulders), turned as his
        // upper body, smoothly (FP_FU_SMOOTH; FP_PRO_SMOOTH while he kills): a guard coming under
        // him puts him in another pose (his ready one, piphprcent0, blended in 0.2 s), the view
        // jumped with it
        float hc[3], hf[3], hu[3];
        if (FpHeadBasis(g_fpPawn, hc, hf, hu)) memcpy(c, hc, 12);
        static float s_sf[3], s_su[3];
        if (spineStart) { memcpy(s_sf, f, 12); memcpy(s_su, u, 12); }
        const float k = 1.f - expf(-dt / (proKill ? FP_PRO_SMOOTH : FP_FU_SMOOTH));
        for (int i = 0; i < 3; i++) { s_sf[i] += (f[i] - s_sf[i]) * k; s_su[i] += (u[i] - s_su[i]) * k; }
        FpNorm(s_sf);
        const float dd = s_su[0] * s_sf[0] + s_su[1] * s_sf[1] + s_su[2] * s_sf[2];
        for (int i = 0; i < 3; i++) s_su[i] -= dd * s_sf[i];
        if (FpNorm(s_su)) { memcpy(f, s_sf, 12); memcpy(u, s_su, 12); }
    }
    if (!byHead && !bySpine && (g_fpRollW <= 0.f || !g_fpPawn || !FpHeadBasis(g_fpPawn, c, f, u))) { g_fpRollW = rolling ? g_fpRollW : 0.f; return; }
    if (g_fpRollW <= 0.f) return;
    const float w = g_fpRollW * g_fpRollW * (3.f - 2.f * g_fpRollW);
    float vf[3], vu[3];     // the view's facing and up (his head's, turned by the mouse while hanging under a pipe)
    memcpy(vf, f, 12);
    memcpy(vu, u, 12);
    if (fuView) {
        // the mouse's turn since he took hold of the pipe, limited (and so written back: it stops)
        int ry = (short)((rot[1] - s_fu0[1]) & 0xFFFF), rp = (short)((rot[0] - s_fu0[0]) & 0xFFFF);
        const int ly = (int)(FP_FU_YAW * 182.044f), lu = (int)(FP_FU_UP * 182.044f), ld = (int)(FP_FU_DOWN * 182.044f);
        int cy = ry > ly ? ly : ry < -ly ? -ly : ry, cp = rp > lu ? lu : rp < -ld ? -ld : rp;
        // (the kill: the turn as it began, the mouse not turning it)
        static int s_proCy, s_proCp;
        if (proStart) { s_proCy = cy; s_proCp = cp; }
        if (proKill) { cy = s_proCy; cp = s_proCp; }
        if (cy != ry || cp != rp) {
            FpSetLook(ctrl, (s_fu0[0] + cp) & 0xFFFF, s_fu0[1] + cy);
        }
        const float a = (float)cy * (3.14159265f / 32768.f), b = (float)cp * (3.14159265f / 32768.f);
        const float r[3] = {u[1] * f[2] - u[2] * f[1], u[2] * f[0] - u[0] * f[2], u[0] * f[1] - u[1] * f[0]};   // u x f: his right
        float f1[3];
        for (int i = 0; i < 3; i++) f1[i] = f[i] * cosf(a) + r[i] * sinf(a);
        for (int i = 0; i < 3; i++) { vf[i] = f1[i] * cosf(b) + u[i] * sinf(b); vu[i] = u[i] * cosf(b) - f1[i] * sinf(b); }
    }
    {
        static float s_aimW;
        static int s_aimTrans;
        if (fuAim) {
            // his gun drawn (his swing done): the aim (the controller's and the camera's turn) put
            // where the view (his head) looks then; the view stays, no swing over to the old aim
            if (s_aimTrans && !g_fpTrans) {
                float AX[3], AY[3], AZ[3];
                FpRotAxes(g_fpRollRot, AX, AY, AZ);
                const float kr = 32768.f / 3.14159265f;
                const int np = (int)(asinf(AX[2] > 1.f ? 1.f : AX[2] < -1.f ? -1.f : AX[2]) * kr);
                const int ny = (int)(atan2f(AX[1], AX[0]) * kr);
                rot[0] = np & 0xFFFF;
                rot[1] = rot[1] + (short)((ny - rot[1]) & 0xFFFF);
                FpSetLook(ctrl, rot[0], rot[1]);
                s_aimW = 1.f;
            }
            s_aimTrans = g_fpTrans;
            // the controller's turn (the aim) against his head's, eased in once his swing is done
            s_aimW += (g_fpTrans ? -dt : dt) / FP_FU_AIM_EASE;
            s_aimW = s_aimW < 0.f ? 0.f : s_aimW > 1.f ? 1.f : s_aimW;
            if (s_aimW > 0.f) {
                float CX[3], CY[3], CZ[3];
                FpRotAxes(rot, CX, CY, CZ);
                const float aw = FpSmooth(s_aimW);
                for (int i = 0; i < 3; i++) vf[i] += (CX[i] - vf[i]) * aw;
                FpNorm(vf);
                const float dd = vu[0] * vf[0] + vu[1] * vf[1] + vu[2] * vf[2];
                for (int i = 0; i < 3; i++) vu[i] -= dd * vf[i];
                if (!FpNorm(vu)) memcpy(vu, CZ, 12);
            }
        } else { s_aimW = 0.f; s_aimTrans = 0; }
    }
    float X[3], Y[3], Z[3];
    FpRotAxes(rot, X, Y, Z);
    for (int i = 0; i < 3; i++) { X[i] += (vf[i] - X[i]) * w; Z[i] += (vu[i] - Z[i]) * w; }
    // between hanging by his legs and aiming so (either way): the view eased from where it was
    // (FP_FU_SWITCH, FP_FU_SWITCH_TIME) rather than jumping to the other's
    static float s_cont;
    {
        static int s_mode;
        const int mode = fuAim ? 2 : fuView ? 1 : 0;
        if (mode != s_mode && (mode && s_mode)) s_cont = FP_FU_SWITCH_TIME;
        if (!mode) s_cont = 0.f;
        s_mode = mode;
        if (s_cont > 0.f && g_fpRollW > 0.f) {
            s_cont -= dt;
            float PX[3], PY[3], PZ[3];
            FpRotAxes(g_fpRollRot, PX, PY, PZ);
            const float kk = 1.f - expf(-dt / FP_FU_SWITCH);
            for (int i = 0; i < 3; i++) { X[i] = PX[i] + (X[i] - PX[i]) * kk; Z[i] = PZ[i] + (Z[i] - PZ[i]) * kk; }
        }
    }
    if (!FpNorm(X)) return;
    const float d = Z[0] * X[0] + Z[1] * X[1] + Z[2] * X[2];
    for (int i = 0; i < 3; i++) Z[i] -= d * X[i];
    if (!FpNorm(Z)) return;
    Y[0] = Z[1] * X[2] - Z[2] * X[1];       // Z x X
    Y[1] = Z[2] * X[0] - Z[0] * X[2];
    Y[2] = Z[0] * X[1] - Z[1] * X[0];
    FpAxesRot(X, Y, Z, rot);
    // getting out of (into) a vent: where his head looks is the player's look from then on (the
    // controller's and the camera's turn), nothing turned back to where it was as he gets control
    if (ventMove && g_fpRollW >= 1.f) {
        FpSetLook(ctrl, rot[0] & 0xFFFF, rot[1]);
    }
    // in (out of) the vent: the player's look along it, level, where he faces (his head ended the
    // move turned toward a corner of the vent); the view eases there from his head's (FP_ROLL_OUT)
    {
        static int s_ventMove, s_offRotV = -2;
        if (!ventMove && s_ventMove && g_fpPawn && ObjPtrOk(g_fpPawn)) {
            if (s_offRotV == -2) s_offRotV = BhPropOffset(g_fpPawn, L"Rotation", L"StructProperty");
            if (s_offRotV >= 0) FpSetLook(ctrl, 0, *(int*)((BYTE*)g_fpPawn + s_offRotV + 4));
        }
        s_ventMove = ventMove;
    }
    // killing from under a pipe: the view moved back (along the view) from the guard he holds up to
    // his face, so the guard (his head, neck, back, middle) is at least FP_PRO_CLEAR ahead of it
    // (no more than FP_PRO_BACK back; eased: FP_PRO_SMOOTH): at his eyes the guard's back filled
    // the view, cut through
    {
        static float s_push;
        float want = 0.f;
        static int s_offTgt = -2;
        void* tgt = proKill ? ReadObjectProp(ctrl, L"m_AttackTarget", &s_offTgt) : 0;
        if (tgt && ObjPtrOk(tgt) && ClassIsA(tgt, L"Actor")) {
            static int s_names[4] = {-1, -1, -1, -1};
            static const wchar_t* const kNames[4] = {L"B Head", L"B Neck", L"B Spine2", L"B Pelvis"};
            float pts[5][3];
            int n = 0;
            for (int k = 0; k < 4; k++) {
                if (s_names[k] < 0) s_names[k] = FpNameIndex(kNames[k]);
                FpCoords b;
                if (s_names[k] && FpBone(tgt, s_names[k], b)) { memcpy(pts[n], b.o, 12); n++; }
            }
            if (BhLocation(tgt, pts[n])) n++;
            float cam[3];
            for (int i = 0; i < 3; i++) cam[i] = c[i] + f[i] * FP_VIEW_AHEAD + u[i] * FP_VIEW_UP;
            for (int k = 0; k < n; k++) {
                const float rr[3] = {pts[k][0] - cam[0], pts[k][1] - cam[1], pts[k][2] - cam[2]};
                const float ahead = rr[0] * vf[0] + rr[1] * vf[1] + rr[2] * vf[2];
                const float l2 = rr[0] * rr[0] + rr[1] * rr[1] + rr[2] * rr[2] - ahead * ahead;
                if (l2 < FP_PRO_WIDE * FP_PRO_WIDE && ahead > -FP_PRO_BACK && FP_PRO_CLEAR - ahead > want) want = FP_PRO_CLEAR - ahead;
            }
            if (want > FP_PRO_BACK) want = FP_PRO_BACK;
        }
        s_push += (want - s_push) * (1.f - expf(-dt / FP_PRO_SMOOTH));
        if (s_push > 0.01f) for (int i = 0; i < 3; i++) c[i] -= vf[i] * s_push;
    }
    // using a medkit: higher on his head (FP_MEDKIT_UP; eased in and out): his head bone (and the
    // eye bone, at it) is about at his mouth, the jar he drinks from came up into the view's middle
    static float s_up = FP_VIEW_UP;
    s_up += ((byHead ? FP_MEDKIT_UP : FP_VIEW_UP) - s_up) * (1.f - expf(-dt / FP_MEDKIT_UP_TIME));
    for (int i = 0; i < 3; i++) loc[i] += (c[i] + f[i] * FP_VIEW_AHEAD + u[i] * s_up - loc[i]) * w;
    if (s_cont > 0.f && g_fpRollW > 0.f) {
        const float kk = 1.f - expf(-dt / FP_FU_SWITCH);
        for (int i = 0; i < 3; i++) loc[i] = g_fpRollLoc[i] + (loc[i] - g_fpRollLoc[i]) * kk;
    }
    if (g_fpCarrying || closeKill) FpLiftPush(loc, loc);     // (out of the body he lifts, carries, attacks)
    memcpy(g_fpRollLoc, loc, sizeof(g_fpRollLoc));
    memcpy(g_fpRollRot, rot, sizeof(g_fpRollRot));
    FpArmsNear(pipeTurn || aimArms ? g_fpPawn : 0, loc);
}

// First person off: a save made in first person by an earlier version kept Sam's head shrunk and
// his goggles hidden; for each pawn and goggles seen, the head full size and the goggles shown.
static void FpRepairSaved(void* ctrl) {
    static void* s_pawn;
    static void* s_goggle;
    static void* s_cam;
    static int s_offGoggle = -2, s_offCam = -2, s_frames;
    void* pawn = ReadObjectProp(ctrl, L"Pawn", &g_offPawn);
    if (pawn && pawn != s_pawn && ObjPtrOk(pawn) && ClassIsA(pawn, L"Actor")) { s_pawn = pawn; s_frames = 0; }
    // the head full size, for the first frames he is drawn (his mesh instance, which keeps the
    // scale, may not be there yet on the first one)
    if (pawn && pawn == s_pawn && s_frames < 300 && ObjPtrOk(pawn)) {
        s_frames++;
        if (FpBoneInit(pawn) && g_fpBone.scale) {
            const int head = FpBoneName(pawn, g_fpBone.headOff);
            if (head) FpScaleBone(pawn, head, 1.0f);
        }
    }
    BYTE* cam = (BYTE*)ReadObjectProp(ctrl, L"m_camera", &s_offCam);
    if (cam && cam != s_cam && ObjPtrOk(cam) && ClassIsA(cam, L"EPlayerCam")) s_cam = cam;
    if (cam && cam == s_cam) { FpCamSeen(cam); FpEnsureCamInit(cam); g_fpCtrlClass = *(void**)((BYTE*)ctrl + 0x24); }
    BYTE* goggle = (BYTE*)ReadObjectProp(ctrl, L"Goggle", &s_offGoggle);
    if (goggle && goggle != s_goggle && ObjPtrOk(goggle) && ClassIsA(goggle, L"Actor")) {
        s_goggle = goggle;
        if (HcBoolProp(goggle, L"bHidden", g_fpHidden) && g_fpHidden.off >= 0) {
            *(DWORD*)(goggle + g_fpHidden.off) &= ~g_fpHidden.mask;
            RLog("first person off: goggles from a save made in first person shown");
        }
    }
}

// First person on or off as wanted (EnableFirstPersonMode, I AM A SPLINTER CELL being played; off
// in a co-op game): turned off, Sam and his goggles are shown again and its steering stops; either
// way the camera gets the values of the other set at its next use (FpCamGuard) and the walking
// values are taken again (FpUpdatePlayer).
static int Ss_InCoop();   // split_screen.inc
static void FpUpdateActive() {
    const int coop = Ss_InCoop();
    const int want = g_fpInstalled && !coop && (g_cfg.firstPersonMode || g_hcSplinter);
    if (want == g_fpActive) return;
    g_fpActive = want;
    if (coop) RLog("first person off (a co-op game)");
    else RLog("first person %s (I AM A SPLINTER CELL %d)", want ? "on" : "off", g_hcSplinter);
    g_fpWalkCam = 0;
    g_fpCamRewrite = 1;
    if (!want) {
        FpHideSam(g_fpCtrl && ObjPtrOk(g_fpCtrl) ? g_fpCtrl : 0, 0);
        g_fpFree = g_fpFaceOnly = g_fpSteerAction = g_fpHoldKeys = g_fpHolding = g_fpAiming = 0;
        g_fpGrabAim = g_fpLifting = g_fpCarrying = 0;
        g_fpRollW = 0.f;
    }
}

static void FpCalcView(int site, void* ctrl, void** viewActor, float* loc, int* rot) {
    if (site == 0) {
        g_fpEyesView = 0;
        g_fpLevelLive = 1;
        FpUpdateActive();
        static int s_offCamP = -2;
        if (ctrl && ObjPtrOk(ctrl)) FpPitchSpeed((BYTE*)ReadObjectProp(ctrl, L"m_camera", &s_offCamP));
    }
    if (!g_fpActive || Shot_Active()) {   // first person off (only putting saved changes right),
        if (site == 0 && ctrl && !g_fpActive) FpRepairSaved(ctrl);   // or the screenshot mode's camera:
        if (site == 0 && g_fpActive) FpHideSam(ctrl, Shot_HideHead());   // his head shown once the camera left it
        ((FpCalcViewFn)VA(FP_FUNC_CALCVIEW))(ctrl, viewActor, loc, rot);
        return;
    }
    if (site == 0) FpUpdatePlayer(ctrl);
    ((FpCalcViewFn)VA(FP_FUNC_CALCVIEW))(ctrl, viewActor, loc, rot);
    if (site >= FP_CALCVIEW_CHANGED || ctrl != g_fpCtrl || !viewActor || !loc) return;
    float eyes[3];
    // the optic cable under a door (s_OpticCable, out: no transition): the game's own view, at
    // the cable's end on the other side of the door, turned as the game turns it
    int optic = !g_fpTrans && !wcscmp(g_fpState, L"s_OpticCable");
    // (only where the game's view is ahead of him, at the cable: a frame of its own camera behind
    // him, as the cable comes out or goes back, showed all of him: the eyes then)
    static int s_opticBehind;
    if (site == 0) {
        s_opticBehind = 0;
        static int s_offRotO = -2;
        float e[3];
        // the door the cable goes under (the controller's Interaction): the game's view is the
        // cable's only on the door's other side; on Sam's side (its camera behind him as the cable
        // comes out or goes back) the eyes
        int decided = 0;
        if (!wcscmp(g_fpState, L"s_OpticCable") && g_fpPawn) {
            float e2[3], center[3];
            if (FpEyes(g_fpPawn, e2, center)) FpDoorTake(ctrl, center);
            g_fpDoorUntil = GetTickCount() + 500;
        }
        if (optic && g_fpDoor && g_fpDoorSide && ObjPtrOk(g_fpDoor)) {
            FpDoorBox* b = FpDoorBoxOf(g_fpDoor);
            float q[3];
            if (b && FpDoorFrame(g_fpDoor, q, loc, 1)) {
                const int t = b->thin;
                const float mid = (b->mn[t] + b->mx[t]) * 0.5f;
                const int farSide = g_fpDoorSide > 0 ? q[t] < mid : q[t] > mid;
                s_opticBehind = !farSide;
                decided = 1;
            }
        }
        if (!decided && optic && g_fpPawn && ObjPtrOk(g_fpPawn) && FpViewEyes(e, 0)) {
            if (s_offRotO == -2) s_offRotO = BhPropOffset(g_fpPawn, L"Rotation", L"StructProperty");
            if (s_offRotO >= 0) {
                const float yaw = (float)(*(int*)((BYTE*)g_fpPawn + s_offRotO + 4) & 0xFFFF) * (6.2831853f / 65536.f);
                const float dx = loc[0] - e[0], dy = loc[1] - e[1], dz = loc[2] - e[2];
                const float ahead = dx * cosf(yaw) + dy * sinf(yaw);
                const float away = sqrtf(dx * dx + dy * dy + dz * dz);
                s_opticBehind = ahead < FP_OPTIC_AHEAD && away > FP_OPTIC_FAR;
            }
        }
    }
    if (s_opticBehind) optic = 0;
    if (site == 0) g_fpOptic = optic;
    const int own = FpOwnView(*viewActor) && !optic;
    if (site == 0) memcpy(g_fpGameLoc, loc, sizeof(g_fpGameLoc));
    // the game's own view (a minigame is drawn from it: g_fpMgLoc)
    float gameLoc[3];
    int gameRot[3] = {0, 0, 0};
    memcpy(gameLoc, loc, 12);
    if (rot) memcpy(gameRot, rot, 12);
    // opening a door stealthily (s_OpenDoorStealth: the peek, opening it slowly, stopping, letting
    // go): all as the game has it (its camera's turn, the door peek's included), only from the
    // eyes (the location); the view not limited around his body
    const int doorAction = !wcscmp(g_fpState, L"s_OpenDoorStealth");
    // (using a medkit too: the view follows his head bone then, FpHeadBoneBasis)
    if (site == 0) g_fpHeadSimple = own && (doorAction || !wcscmp(g_fpState, L"s_MedKit"));
    if (site == 0 && own && rot && g_fpCam && g_fpCam[FP_CAM_MODE] != FP_ECM_DEAD && !doorAction && !g_fpMgOn
        && !g_fpFuView && !g_fpProKill && !g_fpPipeTurn) FpLimitLook(ctrl, rot);
    if (site == 0 && own && rot) { g_fpViewYaw = rot[1]; g_fpViewPitch = rot[0]; g_fpHaveYaw = 1; g_fpYawTime = GetTickCount(); }
    if (site == 0 && own && (g_fpFree || g_fpFaceOnly) && rot) FpFaceView(rot[1]);
    const int fp = own && FpViewEyes(eyes, site == 0);
    if (site == 0) g_fpEyesView = fp;
    if (site == 0 && own) {     // back to a wall, looking round its corner (FP_STW_PEEK_*)
        static HcBool s_peek = {-2, 0};
        static LARGE_INTEGER s_last, s_freq;
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        if (!s_freq.QuadPart) QueryPerformanceFrequency(&s_freq);
        float dt = s_last.QuadPart ? (float)(now.QuadPart - s_last.QuadPart) / (float)s_freq.QuadPart : 0.f;
        s_last = now;
        if (dt < 0.f || dt > 0.1f) dt = 0.1f;
        const int stwNow = !wcscmp(g_fpState, L"s_SideToWall");
        const int rawPeek = stwNow && HcBoolProp(ctrl, L"bPeeking", s_peek);
        // (the game's flag can drop for a frame or two: kept on FP_STW_PEEK_HOLD s after it last was)
        static float s_peekOff;
        static int s_peekOn;
        if (rawPeek && g_fpStwHave) { s_peekOn = 1; s_peekOff = 0.f; }
        else if (s_peekOn) { s_peekOff += dt; if (s_peekOff >= FP_STW_PEEK_HOLD || !stwNow) s_peekOn = 0; }
        static int s_O, s_toC, s_rot0[2];
        static float s_E0[3];
        static int s_offRotP = -2;
        if (s_offRotP == -2 && g_fpPawn) s_offRotP = BhPropOffset(g_fpPawn, L"Rotation", L"StructProperty");
        if (s_peekOn && !g_fpStwPeekLock && fp && rot && g_fpPawn && s_offRotP >= 0 && ObjPtrOk(g_fpPawn)) {
            const int py = *(int*)((BYTE*)g_fpPawn + s_offRotP + 4);
            s_O = g_fpStwOut;
            s_toC = (short)((py - s_O) & 0xFFFF) > 0 ? 1 : -1;
            s_rot0[0] = rot[0] & 0xFFFF;
            s_rot0[1] = rot[1];
            // (from his head's middle, not the eyes: they are ahead of it the way the view looks,
            // so looking away from the corner the peek started further back, seeing less round it;
            // as if looking towards the corner: FP_VIEW_AHEAD that way)
            float hc[3], hf[3], hu[3];
            if (FpHeadBasis(g_fpPawn, hc, hf, hu)) {
                const float ay0 = ((float)s_O * 3.14159265f / 32768.f) + (float)s_toC * 1.5707963f;
                s_E0[0] = hc[0] + cosf(ay0) * FP_VIEW_AHEAD;
                s_E0[1] = hc[1] + sinf(ay0) * FP_VIEW_AHEAD;
                s_E0[2] = hc[2] + FP_VIEW_UP;
            } else memcpy(s_E0, eyes, 12);
            g_fpStwPeekLock = 1;
            g_fpStwPeekW = 0.f;
        }
        if (g_fpStwPeekLock) {
            g_fpStwPeekW += (s_peekOn ? dt : -dt) / FP_STW_PEEK_TIME;
            if (!stwNow || !fp || !rot) g_fpStwPeekW = 0.f;    // (off the wall, the view not his: at once)
            g_fpStwPeekW = g_fpStwPeekW < 0.f ? 0.f : g_fpStwPeekW > 1.f ? 1.f : g_fpStwPeekW;
            if (!s_peekOn && g_fpStwPeekW <= 0.f) g_fpStwPeekLock = 0;
        }
        if (g_fpStwPeekLock && rot) {
            // the player's look held (the controller's and the camera's turn)
            rot[0] = s_rot0[0];
            rot[1] = s_rot0[1];
            FpSetLook(ctrl, rot[0], rot[1]);
            // the view drawn: past the corner, turned round it
            const float k = 3.14159265f / 32768.f, w = FpSmooth(g_fpStwPeekW);
            const float oy = (float)s_O * k, ay = oy + (float)s_toC * 1.5707963f;
            float t[3];
            t[0] = s_E0[0] + cosf(oy) * FP_STW_PEEK_OUT + cosf(ay) * FP_STW_PEEK_SIDE;
            t[1] = s_E0[1] + sinf(oy) * FP_STW_PEEK_OUT + sinf(ay) * FP_STW_PEEK_SIDE;
            t[2] = s_E0[2];
            for (int i = 0; i < 3; i++) g_fpStwPeekLoc[i] = eyes[i] + (t[i] - eyes[i]) * w;
            const int rel0 = (short)((s_rot0[1] - s_O) & 0xFFFF);
            const int relT = (int)((float)s_toC * (FP_STW_PEEK_TURN >= 180.f ? 32767.f : FP_STW_PEEK_TURN * 182.044f));
            g_fpStwPeekRot[1] = s_O + rel0 + (int)((float)(relT - rel0) * w);
            g_fpStwPeekRot[0] = (int)((float)(short)s_rot0[0] * (1.f - w)) & 0xFFFF;
            g_fpStwPeekRot[2] = 0;
        }
    }
    if (fp) memcpy(loc, eyes, sizeof(eyes));
    if (site == 0 && !FpDoorNear()) g_fpDoor = 0;     // (the optic cable away a while: its door forgotten)
    if (site == 0) {
        g_fpConvOn = 0;
        // (aiming from hanging by his legs, head down: the view his head's, FpRollView; it came
        // from there: the state before aiming)
        static wchar_t s_before[40];
        const int targeting = !wcscmp(g_fpState, L"s_HOHTargeting");
        if (!targeting && g_fpState[0]) { wcsncpy(s_before, g_fpState, 39); s_before[39] = 0; }
        const int fuAim = targeting && !wcscmp(s_before, L"s_HandOverHandFeetUp");
        g_fpFuAim = fuAim;
        if (fp && rot && g_fpHohAim && !fuAim) {
            // the view at his eyes, turned as the controller (the player's aim: the game shoots
            // along it), level; the shots' target (m_targetLocation) put where its middle meets the
            // world from there (FpHohAimTarget), here and after each controller tick
            static int s_offRotC = -2;
            if (s_offRotC == -2) s_offRotC = BhPropOffset(ctrl, L"Rotation", L"StructProperty");
            const int* cr = s_offRotC >= 0 ? (const int*)((BYTE*)ctrl + s_offRotC) : gameRot;
            memcpy(g_fpConvLoc, loc, 12);
            // looking down: further ahead (FP_HOH_AIM_LEAN at straight down), his head leaning
            // out over his body (it was looked into, his chest and arms right below the eyes)
            if (!wcscmp(g_fpState, L"s_HOHTargeting")) {     // (on a rope he faces the wall: not so)
                const float k = 3.14159265f / 32768.f;
                const float pp = (float)(short)(cr[0] & 0xFFFF) * k, yy = (float)cr[1] * k;
                const float down = pp < 0.f ? -sinf(pp) : 0.f;
                g_fpConvLoc[0] += cosf(yy) * FP_HOH_AIM_LEAN * down;
                g_fpConvLoc[1] += sinf(yy) * FP_HOH_AIM_LEAN * down;
            }
            g_fpConvRot[0] = cr[0] & 0xFFFF;
            g_fpConvRot[1] = cr[1];
            g_fpConvRot[2] = 0;
            g_fpConvOn = 1;
        }
    }
    if (site == 0 && fp && rot) FpRollView(ctrl, loc, rot);
    if (site == 0 && fp && rot && g_fpHohAim && !g_fpFuAim && g_fpTrans && g_fpConvOn) FpArmsNear(g_fpPawn, g_fpConvLoc);
    if (site == 0) {
        // the shots' target on the drawn view's line (the controller's turn from his eyes, or
        // from where his head's view is hanging by his legs)
        g_fpAimFix = fp && rot && g_fpHohAim;
        if (g_fpAimFix) {
            if (g_fpFuAim) memcpy(g_fpConvLoc, g_fpRollW > 0.f ? g_fpRollLoc : loc, 12);
            FpHohAimTarget(ctrl, 0);
        }
    }
    else if (site != 0 && fp && rot && g_fpRollW > 0.f) { memcpy(loc, g_fpRollLoc, 12); memcpy(rot, g_fpRollRot, 12); }
    if (site == 0) {
        static HcBool s_hackActive = {-2, 0};
        const int hacking = g_fpHackActor && GetTickCount() - g_fpHackTick < 250 && ObjPtrOk(g_fpHackActor)
                         && HcBoolProp(g_fpHackActor, L"bActive", s_hackActive);
        // (a keypad, s_KeyPadInteract, the same: its close view placed before the game's own)
        const int keypad = !wcscmp(g_fpState, L"s_KeyPadInteract");
        const int mg = fp && rot && (hacking || keypad || !wcscmp(g_fpState, L"s_PickLock"));
        g_fpMgHideSam = mg && (keypad || !wcscmp(g_fpState, L"s_PickLock"));
        if (mg) { memcpy(g_fpMgLoc, gameLoc, 12); memcpy(g_fpMgRot, gameRot, 12); }
        const int hold = mg && !wcscmp(g_fpState, L"s_PickLock");
        if (hold != g_fpMgHold) FpHoldCamera(hold, !hold);
        g_fpMgHold = hold;
        g_fpMgOn = mg;
    }
    if (site == 0) FpHideSam(ctrl, fp || !wcscmp(g_fpState, L"s_OpticCable"));

}

// The local player's controller. In co-op each game has both players' controllers and draws the scene
// from both every frame (UGameEngine::Draw with the viewport's Actor set to each): its own first (the
// frame shown), then the other's (left in the viewport's Actor at the present). The local one: the
// first view worked out (site 0) after a present, the same for 8 frames running. Only its view is
// changed (the other's: the game's alone, not first person, depth of field, colour, the listener...).
static void* g_fpLocalCtrl;
static void* g_fpPresentCtrl;   // the last frame's first
static void* g_fpFirstCtrl;     // this frame's first (site 0)
static int g_fpPresentRun;

static void* FpViewportActor() {
    BYTE* engine = *(BYTE**)VA(LO_GLOBAL_ENGINE);
    if (!engine || ((DWORD)engine & 3) || !ReadableMem(engine, 0x48)) return 0;
    BYTE* client = *(BYTE**)(engine + 0x44);
    if (!client || ((DWORD)client & 3) || !ReadableMem(client, 0x34)) return 0;
    void** vps = *(void***)(client + 0x2C);
    if (*(int*)(client + 0x30) < 1 || !vps || !ReadableMem(vps, 4) || !vps[0] || ((DWORD)vps[0] & 3) ||
        !ReadableMem(vps[0], 0x34))
        return 0;
    void* a = *(void**)((BYTE*)vps[0] + 0x30);   // UViewport::Actor (UGameEngine::Draw's [vp+30h])
    return a && !((DWORD)a & 3) && ObjPtrOk(a) ? a : 0;
}

// After each frame is drawn (glow_fix.inc H_Present).
static void Fp_OnPresent() {
    void* a = g_fpFirstCtrl;
    g_fpFirstCtrl = 0;
    if (!a) a = FpViewportActor();   // (no view worked out this frame: the menus)
    if (!a || !ObjPtrOk(a)) return;
    if (a == g_fpPresentCtrl) g_fpPresentRun++;
    else { g_fpPresentCtrl = a; g_fpPresentRun = 1; }
    if (g_fpPresentRun >= 8 && a != g_fpLocalCtrl) {
        g_fpLocalCtrl = a;
        wchar_t n[64] = {};
        ObjName(a, n, 64);
        RLog("view: the local controller is %ls", n);
    }
}

static int FpIsLocalCtrl(void* ctrl) {
    if (!ctrl || !g_fpLocalCtrl || ctrl == g_fpLocalCtrl) return 1;
    // a controller not seen at the present yet (a new level): local until one is
    if (!ObjPtrOk(g_fpLocalCtrl) || g_fpPresentCtrl != g_fpLocalCtrl) return 1;
    static void* s_logged;
    if (s_logged != ctrl) {
        s_logged = ctrl;
        wchar_t n[64] = {};
        ObjName(ctrl, n, 64);
        RLog("view: co-op: %ls's view (the other player's) left to the game", n);
    }
    return 0;
}

static void __attribute__((thiscall)) H_FpCalcView(void* ctrl, void** viewActor, float* loc, int* rot) {
    const DWORD ret = (DWORD)__builtin_return_address(0) - 5;
    int site = 0;
    while (site < 5 && VA(FP_CALCVIEW_SITES[site]) != ret) site++;
    if (site == 0 && !g_fpFirstCtrl) g_fpFirstCtrl = ctrl;
    if (site == 0 && !FpIsLocalCtrl(ctrl)) {   // (co-op: the other player's view)
        ((FpCalcViewFn)VA(FP_FUNC_CALCVIEW))(ctrl, viewActor, loc, rot);
        return;
    }
    if (site == 0) Fov_Note(ctrl);   // [Camera] FieldOfView: the game's DefaultFOV (gameplay.inc)
    FpCalcView(site, ctrl, viewActor, loc, rot);
    Shot_OnCalcView(site, ctrl, viewActor, loc, rot);   // screenshot mode: its free camera
    if (site == 0) Dof_OnView(ctrl);   // aiming: the scene drawn for its depth of field
    if (site == 0) Moon_OnView(ctrl);  // Seoul 2's moon in night vision (seoul_moon.inc)
    if (site == 0) Smoke_OnView(ctrl); // smoke over the glow of lights (particle_sort.inc)
    if (site == 0) Cc_OnView(ctrl);    // colour correction: the normal view or a vision mode
    if (site == 0 && loc) {
        memcpy(g_viewLoc, loc, sizeof(g_viewLoc));
        g_viewLocAt = GetTickCount() | 1;
    }
}

typedef void* (__attribute__((thiscall)) *FpSceneNodeFn)(void*, void*, void*, float, float, float, int, int, int, float);

// FCameraSceneNode(Viewport, ViewActor, Location, Rotation, FOV): every scene drawn from the
// local player's view (UGameEngine::Draw, the render device...) is drawn from Sam's eyes.
static void* __attribute__((thiscall)) H_FpSceneNode(void* node, void* viewport, void* actor, float x, float y, float z,
                                                     int pitch, int yaw, int roll, float fov) {
    const DWORD ret = (DWORD)__builtin_return_address(0) - 5;
    int site = 0;
    while (site < 8 && VA(FP_SCENENODE_SITES[site]) != ret) site++;
    // screenshot mode (screenshot.inc): its free camera, else its view's field of view noted
    if (Shot_SceneNode(site, actor, &x, &y, &z, &pitch, &yaw, &roll, &fov) || !g_fpActive)
        return ((FpSceneNodeFn)VA(FP_FUNC_SCENENODE))(node, viewport, actor, x, y, z, pitch, yaw, roll, fov);
    const int own = FpOwnView(actor);
    float eyes[3];
    // the scenes drawn over the view from the game's own camera (the view of eventPlayerCalcView's
    // sites 2-4, left as the game has it: FP_CALCVIEW_CHANGED): a minigame's device (the lock
    // picked, the hacking device), centred before the game's camera; kept, the view stays the eyes'
    const int overlay = site < FP_SCENE_OVERLAYS;
    const int moved = own && !overlay && FpViewEyes(eyes, 0);
    if (moved) { x = eyes[0]; y = eyes[1]; z = eyes[2]; }
    if (moved && g_fpStwPeekLock && g_fpStwPeekW > 0.f) {      // looking round a corner
        x = g_fpStwPeekLoc[0]; y = g_fpStwPeekLoc[1]; z = g_fpStwPeekLoc[2];
        pitch = g_fpStwPeekRot[0]; yaw = g_fpStwPeekRot[1]; roll = g_fpStwPeekRot[2];
    }
    if (moved && g_fpMgOn) {
        x = g_fpMgLoc[0]; y = g_fpMgLoc[1]; z = g_fpMgLoc[2];
        pitch = g_fpMgRot[0]; yaw = g_fpMgRot[1]; roll = g_fpMgRot[2];
    }
    if (moved && g_fpConvOn && !g_fpMgOn) {
        x = g_fpConvLoc[0]; y = g_fpConvLoc[1]; z = g_fpConvLoc[2];
        pitch = g_fpConvRot[0]; yaw = g_fpConvRot[1]; roll = g_fpConvRot[2];
    }
    if (moved && g_fpFreezeOn) {
        x = g_fpFreezeLoc[0]; y = g_fpFreezeLoc[1]; z = g_fpFreezeLoc[2];
        pitch = g_fpFreezeRot[0]; yaw = g_fpFreezeRot[1]; roll = g_fpFreezeRot[2];
    }
    if (moved && g_fpRollW > 0.f && !g_fpFreezeOn) {     // rolling: the view turned with his head
        x = g_fpRollLoc[0]; y = g_fpRollLoc[1]; z = g_fpRollLoc[2];
        pitch = g_fpRollRot[0]; yaw = g_fpRollRot[1]; roll = g_fpRollRot[2];
    }
    return ((FpSceneNodeFn)VA(FP_FUNC_SCENENODE))(node, viewport, actor, x, y, z, pitch, yaw, roll, fov);
}

// A map or a save being loaded (UGameEngine::LoadMap / LoadGame): the level's objects are freed
// and their memory used again by the loaded ones. What was kept of them is forgotten first and
// never written to again (a pawn's bones written at the loading screen's render targets went into
// an object being loaded: the load crashed); nothing is done at render targets until a view of
// the new level is drawn (FpCalcView).
static const DWORD FP_VT_LOADMAP    = 0x110D6284;   // UGameEngine vtable: LoadMap(const FURL&, FString& error)
static const DWORD FP_FUNC_LOADMAP  = 0x10A40EE0;
static const DWORD FP_VT_LOADGAME   = 0x110D628C;   // ... LoadGame(name)
static const DWORD FP_FUNC_LOADGAME = 0x10A3FAC0;
typedef DWORD (__attribute__((thiscall)) *FpLoadMapFn)(void*, void*, void*);
typedef DWORD (__attribute__((thiscall)) *FpLoadGameFn)(void*, void*);
static FpLoadMapFn  o_FpLoadMap;
static FpLoadGameFn o_FpLoadGame;

static void FpLevelGone() {
    g_fpLevelLive = 0;
    g_fpPawn = 0;
    g_fpCtrl = 0;
    g_fpCam = 0;
    g_fpWalkCam = 0;
    g_fpCamInited = 0;
    g_fpHid[0].actor = 0;
    g_fpHid[1].actor = 0;
    g_fpNAtt = 0;
    g_fpGogPawn = 0;
    g_fpArmPawn = 0;
    g_fpDoor = 0;
    g_fpHackActor = 0;
    g_fpHeadSimpleOn = 0;
    g_fpHead.pawn = 0;
    g_fpHead.mesh = 0;
    g_fpHead.hidden = 0;
    g_fpSub.pawn = 0;
    g_fpSub.have = 0;
    g_fpSub.shrunkNow = 0;
}

static DWORD __attribute__((thiscall)) H_FpLoadMap(void* engine, void* url, void* error) {
    FpLevelGone();
    return o_FpLoadMap(engine, url, error);
}

static DWORD __attribute__((thiscall)) H_FpLoadGame(void* engine, void* name) {
    FpLevelGone();
    return o_FpLoadGame(engine, name);
}

static void FpLoadHooks() {
    if (*(DWORD*)VA(FP_VT_LOADMAP) != VA(FP_FUNC_LOADMAP) || *(DWORD*)VA(FP_VT_LOADGAME) != VA(FP_FUNC_LOADGAME)) {
        RLog("first person: map load slots not matching (Sam's bones may be written during a load)");
        return;
    }
    o_FpLoadMap = (FpLoadMapFn)VA(FP_FUNC_LOADMAP);
    o_FpLoadGame = (FpLoadGameFn)VA(FP_FUNC_LOADGAME);
    DWORD map = (DWORD)H_FpLoadMap, game = (DWORD)H_FpLoadGame;
    WriteMem(VA(FP_VT_LOADMAP), &map, 4);
    WriteMem(VA(FP_VT_LOADGAME), &game, 4);
}

// DllMain: before the game reads any config file.
static void ApplyFirstPersonMode() {
    const BYTE call[1] = {0xE8};
    auto viewOnly = [&]() {         // off: the view hook only for FpRepairSaved (and the screenshot mode)
        for (int k = 0; k < 5; k++)
            if (!Check(FP_CALCVIEW_SITES[k], call, 1) || Rel32Target(FP_CALCVIEW_SITES[k]) != VA(FP_FUNC_CALCVIEW)) return;
        for (int k = 0; k < 5; k++) PatchRel32(FP_CALCVIEW_SITES[k], 0xE8, (void*)H_FpCalcView);
        for (int k = 0; k < 8; k++)     // the field of view and the screenshot mode's camera: the scenes drawn from it
            if (!Check(FP_SCENENODE_SITES[k], call, 1) || Rel32Target(FP_SCENENODE_SITES[k]) != VA(FP_FUNC_SCENENODE)) {
                RLog("view: scene site %d not matching (FieldOfView and the screenshot mode off)", k);
                g_cfg.screenshotMode = 0;
                g_cfg.fieldOfView = 0;
                return;
            }
        for (int k = 0; k < 8; k++) PatchRel32(FP_SCENENODE_SITES[k], 0xE8, (void*)H_FpSceneNode);
    };
    // installed for EnableFirstPersonMode, and for I AM A SPLINTER CELL (EnableCustomDifficulties)
    if (!g_cfg.firstPersonMode && !g_cfg.customDifficulties) { viewOnly(); return; }
    for (int k = 0; k < 7; k++)
        if (!Check(FP_SITES[k], call, 1) || Rel32Target(FP_SITES[k]) != VA(FP_FUNC_LOAD)) {
            RLog("first person: file load site %d not matching (first person mode off)", k);
            viewOnly();
            return;
        }
    for (int k = 0; k < 5; k++)
        if (!Check(FP_CALCVIEW_SITES[k], call, 1) || Rel32Target(FP_CALCVIEW_SITES[k]) != VA(FP_FUNC_CALCVIEW)) {
            RLog("first person: view site %d not matching (first person mode off)", k);
            return;
        }
    for (int k = 0; k < 8; k++)
        if (!Check(FP_SCENENODE_SITES[k], call, 1) || Rel32Target(FP_SCENENODE_SITES[k]) != VA(FP_FUNC_SCENENODE)) {
            RLog("first person: scene site %d not matching (first person mode off)", k);
            viewOnly();
            return;
        }
    for (int k = 0; k < 7; k++) PatchRel32(FP_SITES[k], 0xE8, (void*)H_FpLoadFileToString);
    for (int k = 0; k < 8; k++) PatchRel32(FP_SCENENODE_SITES[k], 0xE8, (void*)H_FpSceneNode);
    for (int k = 0; k < 5; k++) PatchRel32(FP_CALCVIEW_SITES[k], 0xE8, (void*)H_FpCalcView);
    FpLoadHooks();
    g_fpInstalled = 1;
    g_fpActive = g_cfg.firstPersonMode;
}
