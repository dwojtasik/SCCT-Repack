// Minimal HUD ([Gameplay] MinimalHUD, always on REALISTIC difficulty).
// The in-game HUD (hud_PC) is the HUD object built at 0x10B68320: +28h page P_hud, +30h the page
// inside its A_HUD instance (bottom right: weapon name, ammo, light meter), +160h page A_Life
// (health, top right). P_hud keeps the reticle and the interaction box (A_Interact with its
// texts), so only the named parts are hidden there: A_HUD, Slider_soundmeter (noise meter),
// A_Communications, A_Goals, A_Notes, L_Alarms / I_Alarms (alarm counter and its icon),
// I_Talking, A_Info_teamate, A_icon_coopaction. Names are CRC-32 hashed (LO_FUNC_CRC).
// Every node of the A_HUD page and of A_Life is hidden. The gadget selection while Ctrl is held
// (P_QuickInventory_pc), the end of mission page and the fade to black are pages of their own.
// Node: +4h name hash, +18h bit 0 = visible (as StSetNode). Page: nodes from +8h to +Ch.

static const DWORD MH_SITE_HUD_INIT = 0x10B69D51;   // call HUD init (thiscall, returns al)
static const DWORD MH_FUNC_HUD_INIT = 0x10B68320;

typedef char (__attribute__((thiscall)) *MhInitFn)(void*);

static BYTE* g_mhHud;
static DWORD g_mhHudVt;

static char __attribute__((thiscall)) H_MhHudInit(BYTE* hud) {
    char ok = ((MhInitFn)VA(MH_FUNC_HUD_INIT))(hud);
    g_mhHud = hud;
    g_mhHudVt = *(DWORD*)hud;
    return ok;
}

static DWORD MhHash(const char* name) {
    DWORD h = 0;
    ((LoCrcFn)VA(LO_FUNC_CRC))(&h, name);
    return h;
}

// hide = 1: hide the nodes named in list; hide = 0: hide every node.
static void MhHidePage(BYTE* page, const DWORD* list, int n, int named) {
    if (!page || !ObjPtrOk(page + 0xC)) return;
    BYTE** b = *(BYTE***)(page + 8);
    BYTE** e = *(BYTE***)(page + 0xC);
    if (!b || e < b || e - b > 4096) return;
    for (BYTE** p = b; p < e; p++) {
        BYTE* node = *p;
        if (!node || !ObjPtrOk(node + 0x18)) continue;
        if (named) {
            DWORD h = *(DWORD*)(node + 4);
            int k = 0;
            while (k < n && list[k] != h) k++;
            if (k == n) continue;
        }
        if (node[0x18] & 1) node[0x18] &= 0xFE;
    }
}

static const char* kMhHidden[] = {
    "A_HUD", "Slider_soundmeter", "A_Communications", "A_Goals", "A_Notes", "L_Alarms",
    "I_Alarms", "I_Talking", "A_Info_teamate", "A_icon_coopaction",
};
enum { MH_HIDDEN = sizeof kMhHidden / sizeof kMhHidden[0] };

// After every level tick (before the frame is drawn) and on every Present.
static int MhOn() { return g_cfg.minimalHud || g_hcRealistic; }

// A loaded save builds the HUD again (H_MhHudInit), so ending REALISTIC needs nothing restored.
static void MinimalHud_Apply() {
    if (!g_mhHud || !MhOn()) return;
    if (GameIsLoading()) return;
    if (!ObjPtrOk(g_mhHud + 0x164) || *(DWORD*)g_mhHud != g_mhHudVt) { g_mhHud = 0; return; }
    static DWORD hidden[MH_HIDDEN];
    if (!hidden[0])
        for (int k = 0; k < MH_HIDDEN; k++) hidden[k] = MhHash(kMhHidden[k]);
    MhHidePage(*(BYTE**)(g_mhHud + 0x28), hidden, MH_HIDDEN, 1);   // P_hud: the named parts
    MhHidePage(*(BYTE**)(g_mhHud + 0x30), 0, 0, 0);                // A_HUD contents (bottom right)
    MhHidePage(*(BYTE**)(g_mhHud + 0x160), 0, 0, 0);               // A_Life (health)
}

// The objective / note popups (HUD 0x10B67260 / 0x10B67360 show A_Goals / A_Notes with their
// animation): not shown at all with the minimal HUD.
static const DWORD MH_FUNC_SHOW_GOALS = 0x10B67260;
static const DWORD MH_FUNC_SHOW_NOTES = 0x10B67360;
static const DWORD MH_SITE_SHOW[4] = {0x10B25DD1, 0x10B6A24C, 0x10B25E03, 0x10B6A2B9};
typedef void (__attribute__((thiscall)) *MhShowFn)(void*);

static void __attribute__((thiscall)) H_MhShowGoals(void* hud) {
    if (MhOn()) return;
    ((MhShowFn)VA(MH_FUNC_SHOW_GOALS))(hud);
}

static void __attribute__((thiscall)) H_MhShowNotes(void* hud) {
    if (MhOn()) return;
    ((MhShowFn)VA(MH_FUNC_SHOW_NOTES))(hud);
}

// The mission message box (the new objective "RESCUE MORGENHOLT", alerts and other notices, right
// middle): HUD 0x10B69190 shows the text in one of the pages a_MissionMessage_2lines / 4lines /
// 6lines (HUD +128h..+130h, L_Msg at +134h..+13Ch) and hides the others; no text hides them all.
// With the minimal HUD every message is passed on as no text.
static const DWORD MH_FUNC_MESSAGE = 0x10B69190;      // thiscall(const wchar_t* text or 0), ret 4
static const DWORD MH_SITE_MESSAGE[4] = {0x10B23311, 0x10B2644D, 0x10B69E64, 0x10B6A15D};
typedef void (__attribute__((thiscall)) *MhMessageFn)(void*, const wchar_t*);

static void __attribute__((thiscall)) H_MhMessage(void* hud, const wchar_t* text) {
    if (text && MhOn()) text = 0;
    ((MhMessageFn)VA(MH_FUNC_MESSAGE))(hud, text);
}

static void ApplyMinimalHudHooks() {
    if (!g_cfg.minimalHud && !g_cfg.customDifficulties) return;   // REALISTIC needs it too
    const BYTE call[1] = {0xE8};
    if (!Check(MH_SITE_HUD_INIT, call, 1) || Rel32Target(MH_SITE_HUD_INIT) != VA(MH_FUNC_HUD_INIT)) {
        RLog("minimal hud: HUD init site not matching (full HUD)");
        return;
    }
    PatchRel32(MH_SITE_HUD_INIT, 0xE8, (void*)H_MhHudInit);
    for (int k = 0; k < 4; k++) {
        DWORD fn = k < 2 ? MH_FUNC_SHOW_GOALS : MH_FUNC_SHOW_NOTES;
        if (Check(MH_SITE_SHOW[k], call, 1) && Rel32Target(MH_SITE_SHOW[k]) == VA(fn))
            PatchRel32(MH_SITE_SHOW[k], 0xE8, k < 2 ? (void*)H_MhShowGoals : (void*)H_MhShowNotes);
        else
            RLog("minimal hud: popup site %d not matching", k);
    }
    for (int k = 0; k < 4; k++) {
        if (Check(MH_SITE_MESSAGE[k], call, 1) && Rel32Target(MH_SITE_MESSAGE[k]) == VA(MH_FUNC_MESSAGE))
            PatchRel32(MH_SITE_MESSAGE[k], 0xE8, (void*)H_MhMessage);
        else
            RLog("minimal hud: message site %d not matching", k);
    }
}
