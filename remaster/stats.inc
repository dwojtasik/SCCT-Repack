// Mission statistics in the OPSAT ([Gameplay] EnableOpsatStatistics).
// Adds STATISTICS under EQUIPMENT in the OPSAT main menu (opsat_PC, Lst_Main_Menu). Picking it
// opens the game's own end-of-mission statistics page (mission_review_PC, P_MissionStatistics)
// filled with the counters of the mission being played, the way the mission end does it: a
// CMissionReview is made on the OPSAT's Magma manager, given the level time, and its stats page is
// shown. The page's buttons become the ones of the other OPSAT pages: left OPSAT (back to the
// OPSAT menu), right EXIT (close the OPSAT, back to the game); retry is hidden. Esc / Backspace also
// go back to the OPSAT, and closing the OPSAT (EXIT, its key) closes the page. The page is refilled every second
// while open, so the mission time keeps running. Nothing is written: the fill only reads the
// mission manager's counters and the profile totals.
// The menu text is STATISTICS (Statistics in Localization\Remastered.<lang>, else the
// built-in translation); the button texts are the ones the OPSAT pages use (Keys K_Opsat,
// Computer Exit).
// REALISTIC (hardcore.inc): the page opens ST_REALISTIC_USES times a level, the row ending with
// the uses left; I AM A SPLINTER CELL: no STATISTICS at all.

static const DWORD ST_SITE_ADD_LAST   = 0x10B2F1AE;   // OPSAT load: AddItem(Equipment) on Lst_Main_Menu
static const DWORD ST_VT_CLICK        = 0x110E01C0;   // OPSAT listener slot: click / activate
static const DWORD ST_FUNC_CLICK      = 0x10B31A90;
static const DWORD ST_FUNC_TOGGLE     = 0x10B31490;   // OPSAT open (1) / close (0), thiscall ret 4
static const DWORD ST_SITE_TOGGLE[9]  = {0x10B230A8, 0x10B259A2, 0x10B259E4, 0x10B25A37, 0x10B25A70,
                                         0x10B317E4, 0x10B318F0, 0x10B31C60, 0x10B31F4D};
static const DWORD ST_GLOBAL_MAINMENU = 0x1122D610;   // hash of Lst_Main_Menu
static const DWORD ST_FUNC_CMR_MAKE   = 0x10B32F70;   // cdecl(CMissionReview** slot, manager): new + load
static const DWORD ST_FUNC_CMR_FREE   = 0x10B32520;   // cdecl(CMissionReview** slot): unload + delete
static const DWORD ST_FUNC_CMR_SHOW   = 0x10B32550;   // thiscall(show, page 0/1/2) ret 8
static const DWORD ST_FUNC_CMR_FILL   = 0x10B33DB0;   // thiscall: fill P_MissionStatistics
static const DWORD ST_VT_CMR_SHOWN    = 0x110E0750;   // CMissionReview slot 1: page shown -> fill
static const DWORD ST_FUNC_CMR_SHOWN  = 0x10B353F0;
static const DWORD ST_VT_CMR_CLICK    = 0x110E0724;   // CMissionReview +8 listener slot 3: button click
static const DWORD ST_FUNC_CMR_CLICK  = 0x10B33180;
static const DWORD ST_GLOBAL_B_OBJ    = 0x1122D674;   // hash of B_Objectives
static const DWORD ST_GLOBAL_B_NEXT   = 0x1122D67C;   // hash of B_NextMission
static const DWORD ST_FUNC_BUTTON_TEXT = 0x10B71F10;  // cdecl(page, hash, section, key, package, 1)
static const DWORD ST_FUNC_WSTR_ASSIGN = 0x10AD8220;  // std::wstring: thiscall(wchar*, length)
static const DWORD ST_FUNC_PLAYER     = 0x10A0E220;   // thiscall: player list (manager +4h)
static const DWORD ST_FUNC_PC         = 0x10A45B50;   // thiscall(index byte) on list +64h: controller
static const DWORD ST_FUNC_NODE_ENABLE = 0x10D32E70;  // node: enabled flag (+4Ch bit 1), thiscall(bool)
static const DWORD ST_FUNC_ROW_FREE   = 0x10D2C900;   // list row (3Ch): frees its text and cells, thiscall
// CMissionReview: +14h manager, +18h loaded, +38h P_MissionStatistics, +50h ReplaceButton node
// (the empty middle panel), +54h B_RetryMission node, +64h level time (double; the fill adds the
// mission manager's +A0h). Magma node: +18h bit 0 visible.

typedef void (__cdecl *StMakeFn)(void**, void*);
typedef void (__cdecl *StFreeFn)(void**);
typedef void (__attribute__((thiscall)) *StShowFn)(void*, int, int);
typedef char (__attribute__((thiscall)) *StClickFn)(void*, void*);
typedef char (__attribute__((thiscall)) *StShownFn)(void*, void*);
typedef void (__attribute__((thiscall)) *StToggleFn)(void*, int);
typedef void* (__attribute__((thiscall)) *StPcFn)(void*, int);
typedef void (__attribute__((thiscall)) *StEnableFn)(void*, int);
typedef void (__cdecl *StButtonTextFn)(void*, DWORD, const wchar_t*, const wchar_t*, const wchar_t*, int);

#include <stddef.h>
#include <tlhelp32.h>

static int GameIsLoading();     // dialog.inc
static int ReadableMem(const void* p, size_t n);   // dialog.inc

static int   g_stActive;        // the statistics hooks are in (EnableOpsatStatistics)
static void* g_stList;          // OPSAT Lst_Main_Menu with our entry
static int   g_stIndex = -1;    // our row in it
static void* g_stCmr;           // the statistics page's CMissionReview (kept until a safe point)
static BYTE* g_stCmrMgr;
static BYTE* g_stOpsat;         // the OPSAT it was opened from
static int   g_stShown;         // the page is on screen
static int   g_stSecond = -1;   // mission second last shown
static DWORD g_stSwallowKey;    // key whose release / hold still belongs to the close
static const int ST_REALISTIC_USES = 3;
static int   g_stUsesLeft;      // REALISTIC: openings left this level (set when the OPSAT loads)
static int   g_stRowDirty;      // our row's text changed: the list is laid out again (Stats_OnPresent)
static int   g_stRowRemove;     // REALISTIC: no uses left, our row is taken out (Stats_OnPresent)
static void* g_stMenu;          // the loaded OPSAT's Lst_Main_Menu (with our row or without)
static DWORD g_stMenuVt;        // its vtable then
static int   g_stRowMode = -1;  // the difficulty our row was made for (StMode), -1 = no menu yet
static int   g_stMaxRowsWas;    // the menu's row count before ours made it longer (0: not changed)

// The heap is read while other threads (sound, streaming, the driver) allocate and free in it, so
// a block that VirtualQuery called committed can be gone by the time it is read: the memory is
// copied with ReadProcessMemory, which fails instead of faulting.
static int StCopy(const void* p, void* buf, size_t n) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), p, buf, n, &got) && got == n;
}

static int StWritable(const MEMORY_BASIC_INFORMATION& mi) {
    return mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) &&
           !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS));
}

// OPSAT main menu ([Gameplay] EnableOpsatCentering, with or without our entry): the game places it
// low in the panel (and ours makes it a row longer), so it is moved up to the middle of the panel
// (from the ruler to the bottom of the button bar, opsat_PC frame lines, Magma units), as if
// opsat_PC.mgb had it there. A widget's state is {vtable, colour, x, y}: the list keeps its live
// one at +0Ch; showing the OPSAT sets it again from the page's keyframes (the file's position),
// through the state's Assign / Interpolate (vtable +0Ch / +08h). Those are hooked: for the menu's
// state, the file's y comes out as the centred one.
static const int ST_MENU_PANEL_TOP = 116, ST_MENU_PANEL_BOTTOM = 368;
static const DWORD ST_VT_POS_STATE    = 0x1113A6B0;   // {colour, x, y} state vtable
static const DWORD ST_FUNC_POS_SET    = 0x10D25900;   // +18h SetPosition(point*)
static const DWORD ST_FUNC_POS_LERP   = 0x10D612F0;   // +08h Interpolate(anim*)
static const DWORD ST_FUNC_POS_ASSIGN = 0x10D61280;   // +0Ch Assign(state*)
typedef void (__attribute__((thiscall)) *StStateFn)(void*, void*);

static BYTE* g_stCenterState;   // the menu's state
static short g_stCenterFrom;    // its y in the file
static short g_stCenterTo;      // the centred y

static void StCenterFix(BYTE* state) {
    if (state == g_stCenterState && *(short*)(state + 0xA) == g_stCenterFrom) *(short*)(state + 0xA) = g_stCenterTo;
}
static void __attribute__((thiscall)) H_StPosLerp(void* state, void* anim) {
    ((StStateFn)VA(ST_FUNC_POS_LERP))(state, anim);
    StCenterFix((BYTE*)state);
}
static void __attribute__((thiscall)) H_StPosAssign(void* state, void* from) {
    ((StStateFn)VA(ST_FUNC_POS_ASSIGN))(state, from);
    StCenterFix((BYTE*)state);
}

static int StCenterHooks() {
    static int s_ok = -1;
    if (s_ok >= 0) return s_ok;
    DWORD* vt = (DWORD*)VA(ST_VT_POS_STATE);
    s_ok = vt[2] == VA(ST_FUNC_POS_LERP) && vt[3] == VA(ST_FUNC_POS_ASSIGN) && vt[6] == VA(ST_FUNC_POS_SET);
    if (!s_ok) { RLog("opsat centering: menu position code not matching, not centred"); return 0; }
    DWORD fn = (DWORD)(void*)H_StPosLerp;
    WriteMem((DWORD)&vt[2], &fn, 4);
    fn = (DWORD)(void*)H_StPosAssign;
    WriteMem((DWORD)&vt[3], &fn, 4);
    return 1;
}

static void StCenterMenu(BYTE* list) {
    BYTE* state = list + 0xC;
    if (*(DWORD*)state != VA(ST_VT_POS_STATE) || !StCenterHooks()) return;
    short top = *(short*)(list + 0x94), bottom = *(short*)(list + 0x96);
    short x = *(short*)(state + 8), y = *(short*)(state + 0xA);
    int height = bottom - top;
    if (height <= 0 || top != y) return;
    if (state != g_stCenterState) {                  // a new menu: where the file puts it
        g_stCenterState = state;
        g_stCenterFrom = y;
    }
    g_stCenterTo = (short)((ST_MENU_PANEL_TOP + ST_MENU_PANEL_BOTTOM - height) / 2);
    if (g_stCenterTo == y) return;
    short pt[2] = {x, g_stCenterTo};
    typedef void (__attribute__((thiscall)) *SetPosFn)(void*, const short*);
    ((SetPosFn)VA(ST_FUNC_POS_SET))(state, pt);
    ((LoVoidFn)VA(LO_FUNC_LIST_LAYOUT))(list);
}

// Buttons of P_MissionStatistics: B_Objectives (left) = OPSAT, B_NextMission (right) = EXIT,
// B_RetryMission hidden, ReplaceButton (middle panel) shown. How they were is kept for the real
// mission end (the file stays loaded; the texts are set again by every load).
enum { STB_LEFT, STB_RIGHT, STB_RETRY, STB_MIDDLE, ST_BUTTONS };
struct StButton { BYTE* node; BYTE vis; BYTE en; };
static StButton g_stButtons[ST_BUTTONS];
static int g_stButtonsSaved;

static const wchar_t* StMenuText() {
    static wchar_t name[64];   // read each time: the language can change in the options
    const wchar_t* ini = LoKeyText("Statistics");
    if (!ini) {
        char lang[8] = {};
        EffectiveTextLanguage(lang, sizeof lang);
        static const struct { const char* lang; const wchar_t* text; } kNames[] = {
            {"cze", L"STATISTIKY"},
            {"deu", L"STATISTIKEN"},
            {"esp", L"ESTAD\u00CDSTICAS"},
            {"fra", L"STATISTIQUES"},
            {"hun", L"STATISZTIKA"},
            {"ita", L"STATISTICHE"},
            {"pol", L"STATYSTYKI"},
            {"prt", L"ESTAT\u00CDSTICAS"},
            {"rus", L"\u0421\u0422\u0410\u0422\u0418\u0421\u0422\u0418\u041A\u0410"},
            {"svk", L"\u0160TATISTIKY"},
        };
        ini = L"STATISTICS";
        for (const auto& k : kNames)
            if (!_stricmp(lang, k.lang)) ini = k.text;
    }
    wcsncpy(name, ini, 63);
    name[63] = 0;
    CharUpperBuffW(name, (DWORD)wcslen(name));
    LoToMagmaCells(name, 64);
    return name;
}

// The row's text: STATISTICS, on REALISTIC followed by the uses left.
static void StRowText(wchar_t* out, int n) {
    wcsncpy(out, StMenuText(), n - 1);
    out[n - 1] = 0;
    if (!g_hcRealistic) return;
    wchar_t num[16];
    _itow(g_stUsesLeft, num, 10);
    wcsncat(out, L" (", n - 1 - wcslen(out));
    wcsncat(out, num, n - 1 - wcslen(out));
    wcsncat(out, L")", n - 1 - wcslen(out));
}

// The uses left in our row's text, changed in place: a list row (3Ch bytes) starts with its text,
// a std::wstring (+4 inline buffer or heap pointer when +18h capacity >= 8, +14h length); the
// number keeps its one digit. (SetCellText needs the rows' cells, which Lst_Main_Menu has not.)
static void StRowShowUses(void* list) {
    if (!list || g_stIndex < 0 || g_stIndex >= LoListCount(list)) return;
    BYTE* row = *(BYTE**)((BYTE*)list + LIST_ITEMS_BEGIN) + g_stIndex * LIST_ITEM_SIZE;
    const DWORD cap = *(DWORD*)(row + 0x18), len = *(DWORD*)(row + 0x14);
    wchar_t* s = cap >= 8 ? *(wchar_t**)(row + 4) : (wchar_t*)(row + 4);
    if (!s || len < 3 || len > cap || !ReadableMem(s, (len + 1) * sizeof(wchar_t))) return;
    if (s[len - 1] != L')' || s[len - 3] != L'(' || s[len - 2] < L'0' || s[len - 2] > L'9') return;
    s[len - 2] = (wchar_t)(L'0' + (g_stUsesLeft < 0 ? 0 : g_stUsesLeft > 9 ? 9 : g_stUsesLeft));
    g_stRowDirty = 1;   // laid out again next frame (not inside the list's own click)
}

// The text language changed (settings page): our row's text in it (laid out again next frame).
static void StRelabelRow() {
    BYTE* list = (BYTE*)g_stList;
    if (!list || !ObjPtrOk(list) || g_stIndex < 0 || g_stIndex >= LoListCount(list)) return;
    BYTE* row = *(BYTE**)(list + LIST_ITEMS_BEGIN) + g_stIndex * LIST_ITEM_SIZE;
    wchar_t text[96];
    StRowText(text, 96);
    typedef void (__attribute__((thiscall)) *AssignFn)(void*, const wchar_t*, unsigned);
    ((AssignFn)VA(ST_FUNC_WSTR_ASSIGN))(row, text, (unsigned)wcslen(text));
    g_stRowDirty = 1;
}

// REALISTIC, no uses left: our row (the list's last) is taken out of the OPSAT main menu. The
// selected / pressed / hovered row moves off it, and the shorter menu is centred again.
static void StRemoveRow() {
    BYTE* list = (BYTE*)g_stList;
    const int idx = g_stIndex;
    g_stIndex = -1;
    g_stList = 0;
    if (!list || !ObjPtrOk(list) || idx <= 0 || idx != LoListCount(list) - 1) return;
    BYTE* row = *(BYTE**)(list + LIST_ITEMS_BEGIN) + idx * LIST_ITEM_SIZE;
    typedef void (__attribute__((thiscall)) *RowFreeFn)(void*);
    ((RowFreeFn)VA(ST_FUNC_ROW_FREE))(row);
    *(BYTE**)(list + LIST_ITEMS_END) = row;
    short* sel = (short*)(list + LIST_SELECTED);
    if (*sel >= idx) *sel = (short)(idx - 1);
    short* press = (short*)(list + 0xAA);
    if (*press >= idx) *press = -1;
    short* hover = (short*)(list + LIST_HOVER);
    if (*hover >= idx) *hover = -1;
    BYTE* maxRows = list + LIST_MAX_ROWS;          // as tall as before our row (it is what is centred)
    if (g_stMaxRowsWas && *maxRows > idx) *maxRows = (BYTE)(idx > g_stMaxRowsWas ? idx : g_stMaxRowsWas);
    g_stMaxRowsWas = 0;
    ((LoVoidFn)VA(LO_FUNC_LIST_LAYOUT))(list);
    for (short r = 0; r < idx; r++) ((LoTopFn)VA(LO_FUNC_LIST_ROWSTYLE))(list, r);
    if (g_cfg.opsatCentering) StCenterMenu(list);
}

static void StSetNode(BYTE* n, int vis, int en) {
    if (!n) return;
    n[0x18] = (BYTE)((n[0x18] & 0xFE) | (vis ? 1 : 0));
    ((StEnableFn)VA(ST_FUNC_NODE_ENABLE))(n, en);
}

static void StSetupButtons() {
    BYTE* cmr = (BYTE*)g_stCmr;
    if (!cmr) return;
    BYTE* page = *(BYTE**)(cmr + 0x38);
    if (!page) return;
    LoFindFn find = (LoFindFn)VA(LO_FUNC_FIND_CHILD);
    DWORD hObj = *(DWORD*)VA(ST_GLOBAL_B_OBJ), hNext = *(DWORD*)VA(ST_GLOBAL_B_NEXT);
    BYTE* nodes[ST_BUTTONS];
    nodes[STB_LEFT] = hObj ? (BYTE*)find(page, hObj) : 0;
    nodes[STB_RIGHT] = hNext ? (BYTE*)find(page, hNext) : 0;
    nodes[STB_RETRY] = *(BYTE**)(cmr + 0x54);
    nodes[STB_MIDDLE] = *(BYTE**)(cmr + 0x50);
    if (!g_stButtonsSaved) {
        for (int i = 0; i < ST_BUTTONS; i++) {
            BYTE* n = nodes[i];
            g_stButtons[i].node = n;
            g_stButtons[i].vis = n ? (n[0x18] & 1) : 0;
            g_stButtons[i].en = n ? ((n[0x4C] >> 1) & 1) : 0;
        }
        g_stButtonsSaved = 1;
    }
    StButtonTextFn text = (StButtonTextFn)VA(ST_FUNC_BUTTON_TEXT);
    if (hObj) text(page, hObj, L"Keys", L"K_Opsat", L"Localization\\PreGame_PC", 1);
    if (hNext) text(page, hNext, L"Computer", L"Exit", L"Localization\\PreGame_PC", 1);
    StSetNode(nodes[STB_LEFT], 1, 1);
    StSetNode(nodes[STB_RIGHT], 1, 1);
    StSetNode(nodes[STB_RETRY], 0, 0);
    if (nodes[STB_MIDDLE]) nodes[STB_MIDDLE][0x18] |= 1;
}

static void StRestoreButtons() {
    if (!g_stButtonsSaved) return;
    for (int i = 0; i < ST_BUTTONS; i++)
        StSetNode(g_stButtons[i].node, g_stButtons[i].vis, g_stButtons[i].en);
    g_stButtonsSaved = 0;
}

// Other mods can keep a pointer to the review the statistics page was shown with: Enhanced SCCT
// keeps the last shown CMissionReview (its page-shown hook) for its mouse handling until the
// level changes, and reads its Magma manager (+14h) every frame. The game's own review lives until
// the level ends, ours is deleted when the page closes, so after the delete such a pointer would
// point into freed memory (a crash in Enhanced SCCT a while later). Plain pointers to it in the
// writable sections of other loaded modules (not the game, not Windows, not this DLL) are cleared.
static int StClearForeignRefs(const void* obj) {
    if (!obj) return 0;
    HMODULE self = 0, exe = GetModuleHandleW(0);
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)&StClearForeignRefs, &self);
    wchar_t win[MAX_PATH];
    UINT winLen = GetSystemWindowsDirectoryW(win, MAX_PATH);
    if (!winLen || winLen >= MAX_PATH) winLen = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    int cleared = 0;
    MODULEENTRY32W me;
    me.dwSize = sizeof me;
    for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me)) {
        if (me.hModule == exe || me.hModule == self) continue;
        if (winLen && !_wcsnicmp(me.szExePath, win, winLen)) continue;
        BYTE* base = me.modBaseAddr;
        IMAGE_DOS_HEADER dos;
        IMAGE_NT_HEADERS32 nt;
        if (!StCopy(base, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) continue;
        if (!StCopy(base + dos.e_lfanew, &nt, sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE) continue;
        BYTE* secs = base + dos.e_lfanew + offsetof(IMAGE_NT_HEADERS32, OptionalHeader) +
                     nt.FileHeader.SizeOfOptionalHeader;
        for (int i = 0; i < nt.FileHeader.NumberOfSections; i++) {
            IMAGE_SECTION_HEADER sh;
            if (!StCopy(secs + i * sizeof sh, &sh, sizeof sh)) break;
            if (!(sh.Characteristics & IMAGE_SCN_MEM_WRITE)) continue;
            BYTE* p = base + sh.VirtualAddress;
            BYTE* end = p + (sh.Misc.VirtualSize & ~3u);
            while (p < end) {
                MEMORY_BASIC_INFORMATION mi;
                if (!VirtualQuery(p, &mi, sizeof mi)) break;
                BYTE* re = (BYTE*)mi.BaseAddress + mi.RegionSize;
                if (re <= p) break;
                if (re > end) re = end;
                if (StWritable(mi))
                    for (LONG* q = (LONG*)p; (BYTE*)(q + 1) <= re; q++)
                        if (*q == (LONG)(UINT_PTR)obj &&
                            InterlockedCompareExchange(q, 0, (LONG)(UINT_PTR)obj) == (LONG)(UINT_PTR)obj) {
                            static int logged;   // once a session
                            if (!logged++) {
                                char name[MAX_PATH];
                                WideCharToMultiByte(CP_UTF8, 0, me.szModule, -1, name, sizeof name, 0, 0);
                                RLog("stats: closed page's review cleared from %s+%X", name, (unsigned)((BYTE*)q - base));
                            }
                            cleared++;
                        }
                p = re;
            }
        }
    }
    CloseHandle(snap);
    return cleared;
}

// Deletes our review and clears what other mods kept of it.
static void StFreeCmr() {
    void* cmr = g_stCmr;
    ((StFreeFn)VA(ST_FUNC_CMR_FREE))(&g_stCmr);
    g_stCmr = 0;
    StClearForeignRefs(cmr);
}

// Take the page off screen; the review itself stays until StClose (not safe from its own click).
static void StHidePage() {
    if (!g_stCmr || !g_stShown) return;
    ((StShowFn)VA(ST_FUNC_CMR_SHOW))(g_stCmr, 0, 1);
    g_stShown = 0;
}

static void StClose() {
    if (!g_stCmr) return;
    StHidePage();
    StRestoreButtons();
    StFreeCmr();
    g_stCmrMgr = 0;
}

// A new level or a load: the old review went with the old Magma pages; forget it.
static void StForget() {
    g_stCmr = 0;
    g_stCmrMgr = 0;
    g_stOpsat = 0;
    g_stShown = 0;
    g_stButtonsSaved = 0;
}

// The level time the mission end gives the review: player controller -> Level (+7Ch) -> +C4h.
static int StLevelTime(BYTE* mgr, double* out) {
    void* players = *(void**)(mgr + 4);
    if (!players) return 0;
    BYTE* slot = (BYTE*)((LoGetFn)VA(ST_FUNC_PLAYER))(players);
    if (!slot || !*(void**)(slot + 0x64)) return 0;
    BYTE* pc = (BYTE*)((StPcFn)VA(ST_FUNC_PC))(*(void**)(slot + 0x64), mgr[0xC]);
    if (!pc || !*(void**)(pc + 0x5C0)) return 0;   // no mission manager: the fill would show nothing
    BYTE* level = *(BYTE**)(pc + 0x7C);
    if (!level) return 0;
    memcpy(out, level + 0xC4, sizeof *out);
    return 1;
}

static void StOpen(BYTE* opsat) {
    BYTE* mgr = *(BYTE**)(opsat + 0x18);
    if (!mgr) return;
    StClose();
    double t;
    if (!StLevelTime(mgr, &t)) return;
    ((StMakeFn)VA(ST_FUNC_CMR_MAKE))(&g_stCmr, mgr);
    BYTE* cmr = (BYTE*)g_stCmr;
    if (!cmr) return;
    if (!cmr[0x18] || !*(void**)(cmr + 0x38)) {     // mission_review_PC did not load
        StFreeCmr();
        return;
    }
    g_stCmrMgr = mgr;
    g_stOpsat = opsat;
    memcpy(cmr + 0x64, &t, sizeof t);
    g_stSecond = (int)t;
    g_stShown = 1;
    ((StShowFn)VA(ST_FUNC_CMR_SHOW))(cmr, 1, 1);   // shows P_MissionStatistics; its listener fills it
    StSetupButtons();
}

// What the row is for: 0 STATISTICS, 1 REALISTIC (with the uses left), 2 I AM A SPLINTER CELL (no row).
static int StMode() { return g_hcSplinter ? 2 : g_hcRealistic ? 1 : 0; }

// Our row, added at the end of the OPSAT main menu for this difficulty (uses left: all of them).
static void StAddRow(void* list) {
    LoAddFn add = (LoAddFn)VA(LO_FUNC_LIST_ADD);
    g_stUsesLeft = ST_REALISTIC_USES;
    g_stIndex = LoListCount(list);
    wchar_t row[96];
    StRowText(row, 96);
    add(list, row, 0);
    g_stList = list;
    int n = LoListCount(list);
    BYTE* maxRows = (BYTE*)list + LIST_MAX_ROWS;
    g_stMaxRowsWas = 0;
    if (n > 0 && *maxRows < n) {
        g_stMaxRowsWas = *maxRows;
        *maxRows = (BYTE)n;
        ((LoVoidFn)VA(LO_FUNC_LIST_LAYOUT))(list);
    }
}

// The difficulty changed with the OPSAT already loaded (a saved game of another one loaded in the
// same level, or a level kept loaded): our row is made again for it, or taken out / put back
// (I AM A SPLINTER CELL has none). Only while it is the menu's last row.
static void StSyncRow() {
    BYTE* list = (BYTE*)g_stMenu;
    if (!list || !ObjPtrOk(list) || *(DWORD*)list != g_stMenuVt) { g_stMenu = 0; g_stRowMode = -1; return; }
    const int mode = StMode();
    if (g_stCmr) StForget();
    g_stRowRemove = 0;
    if (g_stList && g_stIndex >= 0) {
        if (g_stList != list || g_stIndex != LoListCount(list) - 1) { g_stRowMode = mode; return; }
        StRemoveRow();
    }
    if (mode != 2) {
        StAddRow(list);
        ((LoVoidFn)VA(LO_FUNC_LIST_LAYOUT))(list);
        for (short r = 0; r < LoListCount(list); r++) ((LoTopFn)VA(LO_FUNC_LIST_ROWSTYLE))(list, r);
        if (g_cfg.opsatCentering) StCenterMenu(list);
    }
    g_stRowMode = mode;
}

// Called every frame (Present): refill once a second so the mission time runs.
static void Stats_OnPresent() {
    if (g_stActive && g_stMenu && g_stRowMode >= 0 && g_stRowMode != StMode() && !GameIsLoading()) StSyncRow();
    if (g_stRowRemove) {
        g_stRowRemove = 0;
        g_stRowDirty = 0;
        if (!GameIsLoading()) StRemoveRow();
    }
    if (g_stRowDirty) {
        g_stRowDirty = 0;
        if (g_stList && ObjPtrOk(g_stList) && !GameIsLoading())
            ((LoVoidFn)VA(LO_FUNC_LIST_LAYOUT))(g_stList);   // the rows take their texts again
    }
    if (!g_stCmr) return;
    if (GameIsLoading()) { StForget(); return; }
    if (!g_stShown) return;
    BYTE* cmr = (BYTE*)g_stCmr;
    BYTE* mgr = g_stCmrMgr;
    if (!ObjPtrOk(cmr) || !ObjPtrOk(mgr) || *(DWORD*)cmr != VA(0x110E074C)) { StForget(); return; }
    // The OPSAT closed by a path that skips its toggle (its key, F1): the page goes with it.
    if (g_stOpsat && ObjPtrOk(g_stOpsat) && !g_stOpsat[0x1D]) { StClose(); return; }
    double t;
    if (!StLevelTime(mgr, &t) || (int)t == g_stSecond) return;
    g_stSecond = (int)t;
    memcpy(cmr + 0x64, &t, sizeof t);
    ((LoVoidFn)VA(ST_FUNC_CMR_FILL))(cmr);
    StSetupButtons();
}

// ---- hooks ---------------------------------------------------------------------------------------

extern "C" void StatsAddLast_Hook();
extern "C" void __cdecl OnStatsAddLast(void* list, const wchar_t* text, int data) {
    LoAddFn add = (LoAddFn)VA(LO_FUNC_LIST_ADD);
    add(list, text, data);
    if (!list) return;
    g_stCenterState = 0;                             // a new OPSAT: the old menu is gone
    if (g_stActive) {
        if (g_stCmr) StForget();                    // a new level: the old page is gone
        g_stIndex = -1;
        g_stList = 0;
        g_stRowRemove = 0;
    }
    if (g_stActive) {
        if (!g_hcSplinter) StAddRow(list);           // a new level (or a restart): all uses
        g_stMenu = list;
        g_stMenuVt = *(DWORD*)list;
        g_stRowMode = StMode();
    }
    if (g_cfg.opsatCentering) StCenterMenu((BYTE*)list);
}

asm(
    ".text\n"
    ".globl _StatsAddLast_Hook\n"
    "_StatsAddLast_Hook:\n"             // ecx = Lst_Main_Menu, [esp+4] text, [esp+8] data
    "    pushl 8(%esp)\n"
    "    pushl 8(%esp)\n"
    "    pushl %ecx\n"
    "    call _OnStatsAddLast\n"
    "    addl $12, %esp\n"
    "    ret $8\n"
);

static char __attribute__((thiscall)) H_StClick(void* opsat, void* ev) {
    BYTE* o = (BYTE*)opsat;
    void* list = *(void**)(o + 0x40);
    if (ev && list && list == g_stList && g_stIndex >= 0 &&
        *(DWORD*)((BYTE*)ev + 4) == *(DWORD*)VA(ST_GLOBAL_MAINMENU) &&
        *(short*)((BYTE*)list + LIST_SELECTED) == g_stIndex) {
        if (!g_hcRealistic || g_stUsesLeft > 0) {
            StOpen(o);
            if (g_hcRealistic && g_stCmr && g_stShown) {   // one use gone: the row shows the rest
                g_stUsesLeft--;
                if (g_stUsesLeft > 0) StRowShowUses(list);
                else g_stRowRemove = 1;             // taken out next frame (not inside the click)
            }
        }
        BYTE* mgr = *(BYTE**)(o + 0x18);
        if (mgr) mgr[0x14] = 1;                     // handled
        return 1;
    }
    return ((StClickFn)VA(ST_FUNC_CLICK))(opsat, ev);
}

// The review fills its stats page when the page is shown; set our buttons again after it.
static char __attribute__((thiscall)) H_StCmrShown(void* cmr, void* page) {
    char r = ((StShownFn)VA(ST_FUNC_CMR_SHOWN))(cmr, page);
    if (cmr && cmr == g_stCmr) StSetupButtons();
    return r;
}

// Clicks on our page: OPSAT = back to the menu, EXIT = close the OPSAT; nothing else (no retry /
// next mission / objectives). The review is freed later: this runs inside its own listener.
static char __attribute__((thiscall)) H_StCmrClick(void* sub, void* ev) {
    BYTE* cmr = (BYTE*)sub - 8;
    if (!g_stCmr || cmr != (BYTE*)g_stCmr || !ev) return ((StClickFn)VA(ST_FUNC_CMR_CLICK))(sub, ev);
    if (g_stCmrMgr) g_stCmrMgr[0x14] = 1;          // handled
    DWORD h = *(DWORD*)((BYTE*)ev + 4);
    if (h == *(DWORD*)VA(ST_GLOBAL_B_OBJ)) {
        StHidePage();
    } else if (h == *(DWORD*)VA(ST_GLOBAL_B_NEXT)) {
        StHidePage();
        if (g_stOpsat) ((StToggleFn)VA(ST_FUNC_TOGGLE))(g_stOpsat, 0);
    }
    return 0;
}

// The OPSAT key on our page asks to open the OPSAT again: like on the other OPSAT pages it closes
// everything instead.
static void __attribute__((thiscall)) H_StToggle(void* opsat, int open) {
    if ((open & 0xFF) && g_stCmr && g_stShown) {
        StClose();
        ((StToggleFn)VA(ST_FUNC_TOGGLE))(opsat, 0);
        return;
    }
    if (!(open & 0xFF)) StClose();
    ((StToggleFn)VA(ST_FUNC_TOGGLE))(opsat, open);
}

// Magma key events (H_LoMagmaKey): while the page is open, Esc / Backspace go back to the OPSAT.
// action: 1 press, 2 hold, 3 release. The release of that key is eaten too.
static int StHandleKey(DWORD key, DWORD action) {
    if (!g_cfg.opsatStatistics) return 0;
    if (g_stSwallowKey && key == g_stSwallowKey) {
        if (action != 1) {
            if (action == 3) g_stSwallowKey = 0;
            return 1;
        }
        g_stSwallowKey = 0;                           // a new press: the old release never came
    }
    if (action != 1 || !g_stCmr || !g_stShown) return 0;
    if (key != 0x1B && key != 0x08) return 0;
    StClose();
    g_stSwallowKey = key;
    return 1;
}

// The OPSAT menu hook serves both options; the rest only the statistics page.
static void ApplyStatsHooks() {
    if (!g_cfg.opsatStatistics && !g_cfg.opsatCentering) return;
    const BYTE call[1] = {0xE8};
    if (!Check(ST_SITE_ADD_LAST, call, 1) || Rel32Target(ST_SITE_ADD_LAST) != VA(LO_FUNC_LIST_ADD)) return;
    int stats = g_cfg.opsatStatistics &&
        *(DWORD*)VA(ST_VT_CLICK) == VA(ST_FUNC_CLICK) &&
        *(DWORD*)VA(ST_VT_CMR_SHOWN) == VA(ST_FUNC_CMR_SHOWN) &&
        *(DWORD*)VA(ST_VT_CMR_CLICK) == VA(ST_FUNC_CMR_CLICK);
    for (int k = 0; stats && k < 9; k++)
        if (!Check(ST_SITE_TOGGLE[k], call, 1) || Rel32Target(ST_SITE_TOGGLE[k]) != VA(ST_FUNC_TOGGLE))
            stats = 0;
    PatchRel32(ST_SITE_ADD_LAST, 0xE8, (void*)StatsAddLast_Hook);
    if (!stats) return;
    g_stActive = 1;
    for (int k = 0; k < 9; k++) PatchRel32(ST_SITE_TOGGLE[k], 0xE8, (void*)H_StToggle);
    DWORD fn = (DWORD)(void*)H_StClick;
    WriteMem(VA(ST_VT_CLICK), &fn, 4);
    fn = (DWORD)(void*)H_StCmrShown;
    WriteMem(VA(ST_VT_CMR_SHOWN), &fn, 4);
    fn = (DWORD)(void*)H_StCmrClick;
    WriteMem(VA(ST_VT_CMR_CLICK), &fn, 4);
}
