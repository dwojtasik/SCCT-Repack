// HARDCORE and REALISTIC difficulties ([Gameplay] EnableCustomDifficulties).
// REALISTIC is HARDCORE with the minimal HUD (minimal_hud.inc) whatever [Gameplay] MinimalHUD says.
// Entries at the end of the new game difficulty list (P_Difficulty, Lst_Difficulty: NORMAL, HARD,
// EXPERT from PreGameMenus OPTIONSVALUE Difficulty[1..3], and what another mod adds after them,
// e.g. Enhanced SCCT's ELITE): the list is filled by the page (vtable slot), and ours go in once
// that call returns, so after every entry filled before them. It starts the game on EXPERT and,
// until a new game is started on another difficulty, turns saving off:
//   - QUICKSAVE, QUICKLOAD and every SAVEGAME (menu saves and the checkpoint autosave
//     SAVEGAME FILENAME=AUTO) are dropped in UGameEngine::Exec
//   - LOADGAME FILENAME=AUTO (load the last checkpoint) is dropped too, and the retry after a
//     failed mission restarts the level instead of loading the checkpoint
// Loading a save from the LOAD GAME menu and restarting the level still work; a loaded save
// plays as a normal game (HARDCORE only starts from a new game or the next level).
// The CUSTOM briefing loadout becomes NO ITEMS (loadout.inc): no ammo, no gadgets, only BRING SC-20K.
// REALISTIC also cuts the hacking minigame to 40% of its EXPERT time, limits the SC pistol's OCP
// to 10 shots per mission, and counts every body found and every guard that starts a fight with
// Sam as TIMES IDENTIFIED AS INTRUDER.
// I AM A SPLINTER CELL is REALISTIC in first person (first_person.inc, whatever
// [Gameplay] EnableFirstPersonMode says), with 25% of the EXPERT time for hacking and 5 OCP shots.

static const DWORD HC_FUNC_ADD_ITEM   = 0x10D2FC80;   // thiscall list AddItem(text, data), ret 8
// P_Difficulty page: +40h Lst_Difficulty, +4Ch accepting input
static const DWORD HC_VT_DIFF_FILL    = 0x110E3A08;   // fill Lst_Difficulty, thiscall()
static const DWORD HC_FUNC_DIFF_FILL  = 0x10B54E50;
static const DWORD HC_VT_DIFF_EVENT   = 0x110E39CC;   // list event, thiscall char(event), ret 4: a click
static const DWORD HC_FUNC_DIFF_EVENT = 0x10B551D0;   // or Enter starts the game (row 0..2 = difficulty 1..3)
static const DWORD HC_GLOBAL_EV_PICK[2] = {0x1122DFC8, 0x1122DFCC};   // events that start the game
static const DWORD HC_GLOBAL_EV_BACK  = 0x1122E4B0;   // handled first by the page base (0x10B65920)
static const DWORD HC_VT_GAME_EXEC    = 0x110D6198;   // UGameEngine FExec vtable: Exec(cmd, ar)
static const DWORD HC_FUNC_GAME_EXEC  = 0x10A3F4D0;
static const DWORD HC_FUNC_RETRY      = 0x10B23870;   // thiscall(0 = load checkpoint, else restart)
static const DWORD HC_SITE_RETRY[4]   = {0x10B2454A, 0x10B3278C, 0x10B36FE6, 0x10B382AC};
// P_Pause: Lst_menu (page +50h) rows SAVE, LOAD, RESTART, RESUME, OPTIONS, QUIT; SAVE opens the
// MenuSaveGame page (+44h, built by 0x10B55560).
static const DWORD HC_VT_PAUSE_FIND   = 0x110E0E04;   // P_Pause: find page + Lst_menu, thiscall bool()
static const DWORD HC_FUNC_PAUSE_FIND = 0x10B37480;
static const DWORD HC_VT_PAUSE_EVENT  = 0x110E0DCC;   // P_Pause: list event, thiscall char(event), ret 4
static const DWORD HC_FUNC_PAUSE_EVENT = 0x10B374C0;
static const DWORD HC_GLOBAL_LST_MENU = 0x1122D704;   // hash of Lst_menu
static const DWORD HC_FUNC_ROW_STYLE  = 0x10D2A260;   // list: row style, thiscall(short row, int style), ret 8
static const int   HC_PAUSE_SAVE_ROW  = 0;
static const int   HC_DIFF_EXPERT     = 3;
// Our rows from g_hcRowFirst of g_hcDiffList: HARDCORE, REALISTIC (HARDCORE + minimal HUD),
// I AM A SPLINTER CELL (REALISTIC + first person)
enum { HC_ROW_HARDCORE, HC_ROW_REALISTIC, HC_ROW_SPLINTER, HC_ROWS };
static void* g_hcDiffList;
static int   g_hcRowFirst = -1;

typedef void (__attribute__((thiscall)) *HcAddFn)(void*, const wchar_t*, int);
typedef void (__attribute__((thiscall)) *HcFillFn)(void*);
typedef char (__attribute__((thiscall)) *HcEventFn)(void*, void*);
typedef int  (__attribute__((thiscall)) *HcExecFn)(void*, const wchar_t*, void*);
typedef void (__attribute__((thiscall)) *HcRetryFn)(void*, int);
typedef char (__attribute__((thiscall)) *HcPauseFindFn)(void*);
typedef char (__attribute__((thiscall)) *HcPauseEventFn)(void*, void*);
typedef void (__attribute__((thiscall)) *HcRowStyleFn)(void*, short, int);

static BYTE* g_hcPause;          // P_Pause page (its SAVE row is greyed out on HARDCORE)
static DWORD g_hcPauseVt;

static const wchar_t* HcRealisticName() {
    static wchar_t name[64];
    const wchar_t* ini = LoKeyText("Realistic");
    if (!ini) {
        char lang[8] = {};
        EffectiveTextLanguage(lang, sizeof lang);
        static const struct { const char* lang; const wchar_t* text; } kNames[] = {
            {"cze", L"REALISTICK\u00C1"},
            {"deu", L"REALISTISCH"},
            {"esp", L"REALISTA"},
            {"fra", L"R\u00C9ALISTE"},
            {"hun", L"VAL\u00D3S\u00C1GH\u0170"},
            {"ita", L"REALISTICO"},
            {"pol", L"REALISTYCZNY"},
            {"prt", L"REALISTA"},
            {"rus", L"\u0420\u0415\u0410\u041B\u0418\u0421\u0422\u0418\u0427\u041D\u042B\u0419"},
            {"svk", L"REALISTICK\u00C1"},
        };
        ini = L"REALISTIC";
        for (const auto& k : kNames)
            if (!_stricmp(lang, k.lang)) ini = k.text;
    }
    wcsncpy(name, ini, 63);
    name[63] = 0;
    CharUpperBuffW(name, (DWORD)wcslen(name));
    LoToMagmaCells(name, 64);
    return name;
}

// "I AM A SPLINTER CELL": SPLINTER CELL is never translated.
static const wchar_t* HcSplinterName() {
    static wchar_t name[64];
    const wchar_t* ini = LoKeyText("IAmASplinterCell");
    if (!ini) {
        char lang[8] = {};
        EffectiveTextLanguage(lang, sizeof lang);
        static const struct { const char* lang; const wchar_t* text; } kNames[] = {
            {"cze", L"JSEM SPLINTER CELL"},
            {"deu", L"ICH BIN EIN SPLINTER CELL"},
            {"esp", L"SOY UN SPLINTER CELL"},
            {"fra", L"JE SUIS UN SPLINTER CELL"},
            {"hun", L"SPLINTER CELL VAGYOK"},
            {"ita", L"SONO UNO SPLINTER CELL"},
            {"pol", L"JESTEM SPLINTER CELL"},
            {"prt", L"SOU UM SPLINTER CELL"},
            {"rus", L"\u042F - SPLINTER CELL"},
            {"svk", L"SOM SPLINTER CELL"},
        };
        ini = L"I AM A SPLINTER CELL";
        for (const auto& k : kNames)
            if (!_stricmp(lang, k.lang)) ini = k.text;
    }
    wcsncpy(name, ini, 63);
    name[63] = 0;
    CharUpperBuffW(name, (DWORD)wcslen(name));
    LoToMagmaCells(name, 64);
    return name;
}

static const wchar_t* HcName() {
    static wchar_t name[64];     // read each time: the language can change in the options
    const wchar_t* ini = LoKeyText("Hardcore");
    if (!ini) {
        char lang[8] = {};
        EffectiveTextLanguage(lang, sizeof lang);
        static const struct { const char* lang; const wchar_t* text; } kNames[] = {
            {"esp", L"EXTREMO"}, {"ita", L"ESTREMO"}, {"prt", L"EXTREMO"},
            {"rus", L"\x0425\x0410\x0420\x0414\x041A\x041E\x0420"},   // "HARDCORE" in Cyrillic
        };
        ini = L"HARDCORE";
        for (const auto& k : kNames)
            if (!_stricmp(lang, k.lang)) ini = k.text;
    }
    wcsncpy(name, ini, 63);
    name[63] = 0;
    CharUpperBuffW(name, (DWORD)wcslen(name));
    LoToMagmaCells(name, 64);
    return name;
}

// The difficulty page (Save_Load_PC, P_Difficulty) frames the list for the rows it shows (its
// max rows, 3 of 21): a dark box behind it ("black", y 183..246) and a line under it (y 246..247,
// the separator under EXPERT). Both are images whose shown keyframe is {colour, x0, x1, y0, y1}
// (Magma units, alpha 46h / 80h; the page fades them in from y 230). Another mod's page can frame
// more rows (Enhanced SCCT: 4 for ELITE, box 183..267, no line), so the frame is looked for at the
// list's own top and bottom before our rows (HcFrame). Both rects are unique among the game's
// Magma files, so their copies in memory (the page's keyframes, the live widgets) are found by
// value and moved to the grown list's bottom: first near the list, and only when nothing there
// needed moving (the keyframes can sit anywhere in the heap) in the rest of the private memory.
enum { HC_FRAME_X0 = 52, HC_FRAME_X1 = 587, HC_FRAME_LIST_Y = 183 };
struct HcFrame { short top, from, to; };   // list top, bottom before our rows, bottom with them

// moved[0]: copies of the box, moved[1]: of the line (each searched until found).
// k: {colour, x0 | x1 << 16, y0 | y1 << 16}; k[2] is changed to the moved rect.
static int HcFrameAt(DWORD* k, const HcFrame& f, int* moved) {
    const DWORD c = k[0];
    if ((c & 0x00FFFFFF) != 0x00FFFFFF || !(c >> 24)) return 0;
    if ((short)(k[1] & 0xFFFF) != HC_FRAME_X0 || (short)(k[1] >> 16) != HC_FRAME_X1) return 0;
    const short y0 = (short)(k[2] & 0xFFFF), y1 = (short)(k[2] >> 16);
    auto ys = [](short a, short b) { return (DWORD)(WORD)a | (DWORD)(WORD)b << 16; };
    if (y0 == f.from && y1 == f.from + 1) {                                 // the line
        k[2] = ys(f.to, (short)(f.to + 1)); moved[1]++; return 1;
    }
    if (y0 == f.top && y1 == f.from) {                                      // the box
        k[2] = ys(y0, f.to); moved[0]++; return 1;
    }
    if (y0 == f.to && y1 == f.to + 1) { moved[1]++; return 1; }              // moved already
    if (y0 == f.top && y1 == f.to) { moved[0]++; return 1; }
    return 0;
}

static int HcScanFrame(BYTE* lo, BYTE* hi, const HcFrame& bottom, int privateOnly, int* moved) {   // moved[2]
    int found = 0;
    for (BYTE* a = lo; a < hi;) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(a, &mi, sizeof mi)) break;
        BYTE* rb = (BYTE*)mi.BaseAddress;
        BYTE* re = rb + mi.RegionSize;
        if (re <= a) break;
        if (StWritable(mi) && (!privateOnly || mi.Type == MEM_PRIVATE)) {
            // read through copies (StCopy, stats.inc): other threads free heap blocks meanwhile
            enum { CHUNK = 0x10000 };
            static DWORD buf[CHUNK / 4];
            BYTE* s = (BYTE*)(((UINT_PTR)(rb < lo ? lo : rb) + 3) & ~(UINT_PTR)3);
            BYTE* e = re > hi ? hi : re;
            for (BYTE* c = s; c + 12 <= e;) {   // chunks overlap by 8 bytes (a rect is 12)
                size_t len = (size_t)(e - c) < (size_t)CHUNK ? (size_t)(e - c) & ~(size_t)3 : (size_t)CHUNK;
                if (len < 12) break;
                if (StCopy(c, buf, len))
                    for (size_t i = 0; i + 3 <= len / 4; i++)
                        if (buf[i + 1] == ((DWORD)HC_FRAME_X1 << 16 | HC_FRAME_X0)) {
                            DWORD rect[3] = {buf[i], buf[i + 1], buf[i + 2]};
                            if (!HcFrameAt(rect, bottom, moved)) continue;
                            found++;
                            if (rect[2] != buf[i + 2])
                                WriteProcessMemory(GetCurrentProcess(), c + i * 4 + 8, &rect[2], 4, 0);
                        }
                if (c + len >= e) break;
                c += len - 8;
            }
        }
        a = re;
    }
    return found;
}

static void HcGrowFrame(BYTE* list, const HcFrame& bottom) {
    if (bottom.to <= bottom.from || bottom.from <= bottom.top) return;
    int moved[2] = {0, 0};
    BYTE* near0 = list > (BYTE*)0x4010000 ? list - 0x4000000 : (BYTE*)0x10000;
    BYTE* near1 = list < (BYTE*)0xFBFF0000 ? list + 0x4000000 : (BYTE*)0xFFFF0000;
    HcScanFrame(near0, near1, bottom, 0, moved);
    if (!moved[0] || !moved[1]) {   // a page without a line (or box) scans everything once per fill
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        HcScanFrame((BYTE*)si.lpMinimumApplicationAddress, near0, bottom, 1, moved);
        if (near1 < (BYTE*)si.lpMaximumApplicationAddress)
            HcScanFrame(near1, (BYTE*)si.lpMaximumApplicationAddress, bottom, 1, moved);
    }
    if (!moved[0] || !moved[1])
        RLog("hardcore: difficulty list frame (y %d..%d): box %d, line %d copies, grown to %d", bottom.top,
             bottom.from, moved[0], moved[1], bottom.to);
}

// The page fills the list (NORMAL, HARD, EXPERT and anything another mod adds), then ours go
// after them. The list is laid out for its three rows: grow it to show ours too (as the loadout
// list). page = the difficulty page object: +38h its Magma page, +40h Lst_Difficulty.
static void __attribute__((thiscall)) H_HcDiffFill(BYTE* page) {
    ((HcFillFn)VA(HC_FUNC_DIFF_FILL))(page);
    void* list = page ? *(void**)(page + 0x40) : 0;
    if (!list || !ObjPtrOk(list)) return;
    g_hcDiffList = list;
    g_hcRowFirst = LoListCount(list);
    ((HcAddFn)VA(HC_FUNC_ADD_ITEM))(list, HcName(), 0);
    ((HcAddFn)VA(HC_FUNC_ADD_ITEM))(list, HcRealisticName(), 0);
    ((HcAddFn)VA(HC_FUNC_ADD_ITEM))(list, HcSplinterName(), 0);
    int n = LoListCount(list);
    BYTE* maxRows = (BYTE*)list + LIST_MAX_ROWS;
    if (n > 0 && *maxRows < n) {
        // the page framed its max rows (or the rows before ours, if fewer)
        const int framed = *maxRows < g_hcRowFirst ? *maxRows : g_hcRowFirst;
        *maxRows = (BYTE)n;
        ((LoVoidFn)VA(LO_FUNC_LIST_LAYOUT))(list);
        // rows laid out from +94h to +96h (list space, 0 at its top); the page's frame is in page
        // units: the list's position is in its state (+0Ch: {vtable, colour, x, y})
        const int top = *(short*)((BYTE*)list + 0x94), bottomNow = *(short*)((BYTE*)list + 0x96);
        const int gap = (signed char)((BYTE*)list)[0xA4];      // between rows (layout: n rows + n-1 gaps)
        const int rowH = (bottomNow - top - (n - 1) * gap) / n;
        short y = *(short*)((BYTE*)list + 0xC + 0xA);
        if (y <= 0 || y >= 480) y = HC_FRAME_LIST_Y;
        HcFrame f;
        f.top = y;
        f.from = (short)(y + framed * rowH + (framed - 1) * gap);
        f.to = (short)(y + bottomNow - top);
        HcGrowFrame((BYTE*)list, f);
    }
}

// RESTART MISSION (the retry 0x10B23870 with restart) reloads Engine.SavegameName when it is set
// (LOADGAME COOPFRIENDLY=1 FILENAME="<name>"), else it restarts the mission (video, briefing,
// loadout). A loaded save sets it and HARDCORE blocks the saves that would change it, so a
// HARDCORE mission started after a loaded save restarted into that save (or crashed when it was
// another level's): it is cleared when a HARDCORE / REALISTIC mission starts. The engine is the
// object at +34h of 0x11317D04 (as the retry reads it).
static const DWORD HC_GLOBAL_ENGINE_HOLDER = 0x11317D04;
static const int   HC_ENGINE_SAVEGAME      = 0xE0;     // FString {Data, Num, Max} (0x10B23919)

static void HcClearRestartSave() {
    BYTE* holder = *(BYTE**)VA(HC_GLOBAL_ENGINE_HOLDER);
    if (!holder || !ObjPtrOk(holder + 0x38)) return;
    BYTE* engine = *(BYTE**)(holder + 0x34);
    if (!engine || !ObjPtrOk(engine + 0x28)) return;
    static int s_off = -2;
    if (s_off == -2) s_off = BhPropOffset(engine, L"SavegameName", L"StrProperty");
    if (s_off != HC_ENGINE_SAVEGAME || !ObjPtrOk(engine + s_off + 8)) return;   // the field the retry reads
    wchar_t* text = *(wchar_t**)(engine + s_off);
    int* num = (int*)(engine + s_off + 4);
    if (*num <= 0) return;
    if (text && ObjPtrOk(text)) text[0] = 0;
    *num = 0;                                  // as on a fresh start: no name at all
}

// A click / Enter on Lst_Difficulty (page accepting input, a pick event that the page base does
// not take) starts the game: StartNewGame(difficulty) from the selected row (list +A8h), rows 0..2
// = 1..3 and any other row 0 (StartNewGame then uses HARD) unless another mod maps its own row
// (Enhanced SCCT: ELITE). Ours start EXPERT: the selection is put on EXPERT (row 2) for the call.
static char __attribute__((thiscall)) H_HcDiffEvent(BYTE* page, BYTE* ev) {
    HcEventFn orig = (HcEventFn)VA(HC_FUNC_DIFF_EVENT);
    if (!page || !ev || !ObjPtrOk(page + 0x4C) || !page[0x4C] || !ObjPtrOk(ev + 4)) return orig(page, ev);
    const DWORD id = *(DWORD*)(ev + 4);
    if (id == *(DWORD*)VA(HC_GLOBAL_EV_BACK) ||
        (id != *(DWORD*)VA(HC_GLOBAL_EV_PICK[0]) && id != *(DWORD*)VA(HC_GLOBAL_EV_PICK[1])))
        return orig(page, ev);
    BYTE* list = *(BYTE**)(page + 0x40);
    if (!list || !ObjPtrOk(list + LIST_SELECTED)) return orig(page, ev);
    short* selected = (short*)(list + LIST_SELECTED);
    const short sel = *selected;
    const int row = list == g_hcDiffList && g_hcRowFirst >= 0 && sel >= g_hcRowFirst &&
                    sel < g_hcRowFirst + HC_ROWS ? sel - g_hcRowFirst : -1;
    g_hcActive = row >= 0;
    g_hcRealistic = row == HC_ROW_REALISTIC || row == HC_ROW_SPLINTER;
    g_hcSplinter = row == HC_ROW_SPLINTER;
    if (!g_hcActive) return orig(page, ev);
    HcClearRestartSave();
    *selected = HC_DIFF_EXPERT - 1;
    char r = orig(page, ev);
    *selected = sel;                           // the page is still up after the call (it reads it too)
    return r;
}

// ParseCommand: the word (any case) followed by the end or a blank.
static int HcIsCmd(const wchar_t* s, const wchar_t* word) {
    size_t n = wcslen(word);
    return !_wcsnicmp(s, word, n) && (s[n] == 0 || s[n] == L' ' || s[n] == L'\t');
}

static int HcBlocked(const wchar_t* cmd) {
    if (!cmd) return 0;
    while (*cmd == L' ' || *cmd == L'\t') cmd++;
    if (HcIsCmd(cmd, L"QUICKSAVE") || HcIsCmd(cmd, L"QUICKLOAD") || HcIsCmd(cmd, L"SAVEGAME"))
        return 1;
    if (HcIsCmd(cmd, L"LOADGAME")) {
        const wchar_t* f = cmd;
        while (*f) {
            if (!_wcsnicmp(f, L"FILENAME=AUTO", 13) && (f[13] == 0 || f[13] == L' ')) return 1;
            f++;
        }
    }
    return 0;
}

static int __attribute__((thiscall)) H_HcGameExec(void* self, const wchar_t* cmd, void* ar) {
    if (g_hcActive && HcBlocked(cmd)) return 1;
    if (cmd) {
        const wchar_t* c = cmd;
        while (*c == L' ' || *c == L'\t') c++;
        int load = HcIsCmd(c, L"LOADGAME"), quick = HcIsCmd(c, L"QUICKLOAD");
        if (load || quick) SlOnLoadCommand();            // shoulder light: state from the save
        // RESTART MISSION loads the mission start: LOADGAME COOPFRIENDLY=1 FILENAME="..."
        int restart = load && wcsstr(c, L"COOPFRIENDLY=1") != 0;
        if (load && !restart && g_hcActive) {             // a saved game is never HARDCORE / REALISTIC
            g_hcActive = 0;
            g_hcRealistic = 0;
            g_hcSplinter = 0;
        }
    }
    return ((HcExecFn)VA(HC_FUNC_GAME_EXEC))(self, cmd, ar);
}

static void __attribute__((thiscall)) H_HcRetry(void* self, int restart) {
    if (g_hcActive) restart = 1;
    ((HcRetryFn)VA(HC_FUNC_RETRY))(self, restart);
}

static BYTE* HcPauseList() {
    if (!g_hcPause) return 0;
    if (!ObjPtrOk(g_hcPause) || *(DWORD*)g_hcPause != g_hcPauseVt) { g_hcPause = 0; return 0; }
    BYTE* list = *(BYTE**)(g_hcPause + 0x50);
    return list && ObjPtrOk(list) ? list : 0;
}

static char __attribute__((thiscall)) H_HcPauseFind(BYTE* page) {
    char ok = ((HcPauseFindFn)VA(HC_FUNC_PAUSE_FIND))(page);
    if (ok) { g_hcPause = page; g_hcPauseVt = *(DWORD*)page; }
    return ok;
}

// SAVE picked on HARDCORE: nothing happens (the save page would wait for a save that never
// comes and the game would hang).
static char __attribute__((thiscall)) H_HcPauseEvent(BYTE* page, BYTE* ev) {
    if (g_hcActive && ev && *(DWORD*)(ev + 4) == *(DWORD*)VA(HC_GLOBAL_LST_MENU)) {
        BYTE* list = *(BYTE**)(page + 0x50);
        if (list && *(short*)(list + LIST_SELECTED) == HC_PAUSE_SAVE_ROW) return 1;
    }
    return ((HcPauseEventFn)VA(HC_FUNC_PAUSE_EVENT))(page, ev);
}

// Every frame: grey out the SAVE row (row +35h = disabled, style 2 = disabled look). Moving with
// the keys over a disabled row leaves the row it came from lit, so whenever the selected / lit /
// pressed row changes every row is styled again from the list's own state.
static BYTE* g_hcOcpGun;         // REALISTIC OCP shots (below): the pistol they are counted for
static int   g_hcGlowN = -1;     // its OCP light materials: -1 = not looked up on this level

// One greyed-out row of a list, kept greyed as above; *last: the list's state when last styled.
static void HcGreyRow(BYTE* list, int greyRow, DWORD* last) {
    int n = list ? LoListCount(list) : 0;
    if (greyRow < 0 || n <= greyRow || n > 32) return;
    BYTE* row = *(BYTE**)(list + LIST_ITEMS_BEGIN) + greyRow * LIST_ITEM_SIZE;
    DWORD state = (DWORD)(BYTE)*(short*)(list + LIST_SELECTED) | (DWORD)(BYTE)*(short*)(list + 0xAA) << 8 |
                  (DWORD)(BYTE)*(short*)(list + LIST_HOVER) << 16 | (DWORD)(BYTE)greyRow << 24;
    if (row[0x35] && state == *last) return;
    *last = state;
    row[0x35] = 1;
    for (short r = 0; r < n; r++)
        if (r != greyRow) ((LoTopFn)VA(LO_FUNC_LIST_ROWSTYLE))(list, r);
    ((HcRowStyleFn)VA(HC_FUNC_ROW_STYLE))(list, (short)greyRow, 2);
}

static void Hardcore_OnPresent() {
    if (GameIsLoading()) {                    // a new level or a restart: a new set of OCP shots
        g_hcOcpGun = 0;
        g_hcGlowN = -1;                       // the materials may be unloaded: look them up again
    }
    static DWORD s_state = 0xFFFFFFFF;
    if (!g_hcActive || GameIsLoading()) { s_state = 0xFFFFFFFF; return; }
    HcGreyRow(HcPauseList(), HC_PAUSE_SAVE_ROW, &s_state);
}

// UGameEngine::Exec: HARDCORE save blocking, loads for the shoulder light, saves for first person.
static void ApplyGameExecHook() {
    static int done;
    if (done || *(DWORD*)VA(HC_VT_GAME_EXEC) != VA(HC_FUNC_GAME_EXEC)) return;
    DWORD exec = (DWORD)H_HcGameExec;
    WriteMem(VA(HC_VT_GAME_EXEC), &exec, 4);
    done = 1;
}

// REALISTIC: the hacking minigame (keypads, retinal scanners, computers: EHackingGameplay) gets
// 40% of its EXPERT time (HC_HACK_TIME; I AM A SPLINTER CELL: 25%, HC_HACK_TIME_SC). Setup (0x10BF5A90) copies HackingInfos[level] into
// CurrentHackInfo {fUpdateStep +4B0h, fDuration +4B4h, ...}, sets bActive (+4FCh bit 0) and fCurrentDuration
// (+4CCh) to 0; Tick adds 1 to fCurrentDuration every fUpdateStep seconds and fails the hack at
// fDuration. fDuration is cut at the first tick of each hack: CurrentHackInfo is copied anew by
// every Setup, so a time limit other than the one written here is a new hack. At least one
// step is left.
static const DWORD HC_VT_HACK_TICK   = 0x110EF760;   // EHackingGameplay vtable +B0h: Tick(dt, type)
static const DWORD HC_FUNC_HACK_TICK = 0x10BF5030;   // thiscall, ret 8
static const int   HC_HACK_DURATION  = 0x4B4;
static const int   HC_HACK_ACTIVE    = 0x4FC;
static const float HC_HACK_TIME      = 0.4f;         // part of the EXPERT time left
static const float HC_HACK_TIME_SC   = 0.25f;        // ... on I AM A SPLINTER CELL

typedef int (__attribute__((thiscall)) *HcHackTickFn)(void*, float, int);

static int __attribute__((thiscall)) H_HcHackTick(BYTE* hack, float dt, int type) {
    // The actor does not tick between hacks, so a new hack is recognised by its time limit: Setup
    // copies the full one again, which differs from the cut one written here.
    static BYTE* s_hack;
    static float s_cut = -1.f;
    if (hack != s_hack) { s_hack = hack; s_cut = -1.f; }
    float* dur = (float*)(hack + HC_HACK_DURATION);
    if (g_hcRealistic && (hack[HC_HACK_ACTIVE] & 1) && *dur != s_cut) {
        if (*dur > 0.f && *dur < 100000.f) {
            float d = *dur * (g_hcSplinter ? HC_HACK_TIME_SC : HC_HACK_TIME);
            *dur = d < 1.f ? 1.f : d;
        }
        s_cut = *dur;
    }
    return ((HcHackTickFn)VA(HC_FUNC_HACK_TICK))(hack, dt, type);
}

// REALISTIC: the SC pistol's OCP (EHandGun) has HC_OCP_SHOTS shots per mission (I AM A SPLINTER
// CELL: HC_OCP_SHOTS_SC). In single player
// (bOCPMode, +550h bit 0) a shot needs a full battery (fBatteryLife +554h, 0..1), empties it,
// and Tick recharges it over fOCPChargeTime. The shot (vtable +2DCh, 0x10BFB060) fires when the
// battery is full (or always outside bOCPMode); shots that fire are counted, and once they are
// used up the shot is refused.
// Only the pistol that fires the OCP is counted (guards carry EHandGuns too); the count starts
// again with another pistol and on every level load (a new level, a restarted mission).
// The pistol's OCP light (LightGlow +544h with the SCX_glow_materials FN57_SAM_Glow_ON /
// FN57_SAM_Glow_ONGreen) shows the shots left. A shot turns it green (hit) or red (0x10BFADF3)
// until the battery is full again; each shot shows at its own level (the first at full
// brightness, an equal step less for each next one: 10% for 10 shots, 20% for 5), and when the recharge completes the
// light steps to the next shot's level, or after the last shot to orange (Hue HC_OCP_EMPTY_HUE)
// at 25%. Then the pistol is put back into the state a shot leaves it in (OCP fire 0x10BFB060:
// bJamming +578h bit 0 set, the light +30h bit 80h cleared, the battery emptied), without the
// shot itself, and the battery is held empty: an endless cooldown, so the orange light shows and
// hides with the pistol exactly as the OCP indicator does after a shot. The materials are put
// back as loaded on the next level.
static const DWORD HC_VT_OCP_FIRE    = 0x110F123C;   // EHandGun vtable +2DCh: OCP shot, thiscall void()
static const DWORD HC_FUNC_OCP_FIRE  = 0x10BFB060;
static const DWORD HC_VT_GUN_TICK    = 0x110F1010;   // EHandGun vtable +B0h: Tick(dt, type), ret 8
static const DWORD HC_FUNC_GUN_TICK  = 0x10BFAEE0;
static const int   HC_GUN_OCP_MODE   = 0x550;        // bit 0
static const int   HC_GUN_BATTERY    = 0x554;        // float 0..1
static const int   HC_GUN_LIGHTGLOW  = 0x544;        // the OCP light actor (+30h bit 80h)
static const int   HC_GUN_JAMMING    = 0x578;        // bJamming, bit 0
static const int   HC_OCP_SHOTS      = 10;
static const int   HC_OCP_SHOTS_SC   = 5;            // ... on I AM A SPLINTER CELL
static int HcOcpShots() { return g_hcSplinter ? HC_OCP_SHOTS_SC : HC_OCP_SHOTS; }
static const int   HC_OCP_EMPTY_HUE  = 20;           // orange (Unreal hue 0-255)
static const int   HC_OCP_EMPTY_LEVEL = 25;          // % of the loaded brightness

typedef void (__attribute__((thiscall)) *HcOcpFireFn)(void*);
typedef int  (__attribute__((thiscall)) *HcGunTickFn)(void*, float, int);

static int   g_hcOcpUsed;

// The OCP light materials of the current level, with their loaded saturation / brightness (kept
// by name: a material that stays loaded into the next level still has the values set here).
struct HcGlowMat { BYTE* obj; BYTE hue, sat, bri; };
static HcGlowMat g_hcGlow[4];
static int       g_hcGlowShown = -1; // shots used the materials show (-1 = as loaded)
static int       g_hcGlowDirty;      // changed on an earlier level: put back on the next one

static void HcGlowCollect(void* known) {
    g_hcGlowN = 0;
    g_hcGlowShown = -1;
    if (!g_getFullName || !SlFindObjects(known)) return;
    DWORD* objects = (DWORD*)g_slObjArr[0];
    int num = (int)g_slObjArr[1];
    if (!objects || num <= 0 || num > 0x200000 || !ObjPtrOk(objects) || !ObjPtrOk(objects + num - 1)) return;
    static struct { wchar_t name[40]; BYTE hue, sat, bri; } seen[4];
    static int seenN;
    std::map<void*, char> isGlowClass;
    wchar_t buf[1024];
    for (int i = 0; i < num && g_hcGlowN < 4; i++) {
        BYTE* o = (BYTE*)objects[i];
        if (!o || ((DWORD)o & 3)) continue;
        void* cls = *(void**)(o + 0x24);
        if (!cls) continue;
        auto it = isGlowClass.find(cls);
        if (it == isGlowClass.end()) {
            buf[0] = 0;
            g_getFullName(cls, buf);
            buf[1023] = 0;
            it = isGlowClass.emplace(cls, !wcscmp(NameLeaf(buf), L"SCX_glow_material")).first;
        }
        if (!it->second) continue;
        buf[0] = 0;
        g_getFullName(o, buf);
        buf[1023] = 0;
        const wchar_t* n = NameLeaf(buf);
        if (wcsncmp(n, L"FN57_SAM_Glow", 13) != 0) continue;
        if (SlByteOff(o, L"Hue", &g_slHueOff) < 0 || SlByteOff(o, L"Saturation", &g_slSatOff) < 0 ||
            SlByteOff(o, L"Brightness", &g_slBriOff) < 0)
            return;
        HcGlowMat& m = g_hcGlow[g_hcGlowN++];
        m.obj = o;
        int k = 0;
        while (k < seenN && wcsncmp(seen[k].name, n, 39) != 0) k++;
        if (k == seenN && seenN < 4) {
            wcsncpy(seen[k].name, n, 39);
            seen[k].name[39] = 0;
            seen[k].hue = o[g_slHueOff];
            seen[k].sat = o[g_slSatOff];
            seen[k].bri = o[g_slBriOff];
            seenN++;
        }
        m.hue = k < seenN ? seen[k].hue : o[g_slHueOff];
        m.sat = k < seenN ? seen[k].sat : o[g_slSatOff];
        m.bri = k < seenN ? seen[k].bri : o[g_slBriOff];
    }
}

// used = OCP shots fired, -1 = as loaded.
static void HcGlowShow(int used) {
    if (used == g_hcGlowShown) return;
    g_hcGlowShown = used;
    for (int i = 0; i < g_hcGlowN; i++) {
        HcGlowMat& m = g_hcGlow[i];
        const int shots = HcOcpShots();
        int empty = used >= shots;
        int level = used < 0 ? 100 : empty ? HC_OCP_EMPTY_LEVEL : 100 - 100 * used / shots;
        m.obj[g_slBriOff] = (BYTE)(m.bri * level / 100);
        m.obj[g_slHueOff] = empty ? (BYTE)HC_OCP_EMPTY_HUE : m.hue;
        m.obj[g_slSatOff] = empty ? 0 : m.sat;
    }
    if (used > 0) g_hcGlowDirty = 1;
}

static void __attribute__((thiscall)) H_HcOcpFire(BYTE* gun) {
    if (g_hcRealistic) {
        if (gun != g_hcOcpGun) { g_hcOcpGun = gun; g_hcOcpUsed = 0; }
        if (g_hcOcpUsed >= HcOcpShots()) return;
        int ocpMode = gun[HC_GUN_OCP_MODE] & 1;
        if (!ocpMode || *(float*)(gun + HC_GUN_BATTERY) >= 1.0f) {
            g_hcOcpUsed++;
            if (g_hcGlowN < 0) HcGlowCollect(gun);
            if (!ocpMode) HcGlowShow(g_hcOcpUsed);    // no recharge to wait for
        }
    }
    ((HcOcpFireFn)VA(HC_FUNC_OCP_FIRE))(gun);
}

// The recharge after a shot completes: the light steps to what is left.
static int __attribute__((thiscall)) H_HcGunTick(BYTE* gun, float dt, int type) {
    int mine = g_hcRealistic && gun == g_hcOcpGun;
    int endless = mine && g_hcOcpUsed >= HcOcpShots() && g_hcGlowShown >= HcOcpShots();
    if (endless) *(float*)(gun + HC_GUN_BATTERY) = 0.0f;   // the cooldown never ends
    float before = mine ? *(float*)(gun + HC_GUN_BATTERY) : 0.0f;
    int r = ((HcGunTickFn)VA(HC_FUNC_GUN_TICK))(gun, dt, type);
    if (endless) {
        *(float*)(gun + HC_GUN_BATTERY) = 0.0f;
    } else if (mine && before < 1.0f && *(float*)(gun + HC_GUN_BATTERY) >= 1.0f) {
        HcGlowShow(g_hcOcpUsed);
        if (g_hcOcpUsed >= HcOcpShots()) {          // used up: back into a shot's cooldown, for good
            BYTE* glow = *(BYTE**)(gun + HC_GUN_LIGHTGLOW);
            *(DWORD*)(gun + HC_GUN_JAMMING) |= 1;
            if (glow && ObjPtrOk(glow + 0x34)) *(DWORD*)(glow + 0x30) &= ~0x80u;
            *(float*)(gun + HC_GUN_BATTERY) = 0.0f;
        }
    }
    return r;
}

// REALISTIC: TIMES IDENTIFIED AS INTRUDER (STAT_PlayerIdentified) also counts
//   - every body found: when EMissionManager::AddStat (thiscall(type, actor), 0x10C290D0; one
//     event per type and actor, any number with no actor) records a new STAT_EnemyKnockedDeadFound,
//     one STAT_PlayerIdentified without an actor is added;
//   - every alarm raised (a new STAT_AlarmTriggered), the same way;
//   - every guard that starts a fight with Sam: the game counts a guard only when he identifies
//     Sam by sight (0x10BB3EF0), not when he fights back after being shot. A guard that fires
//     (Controller.bFire, EAIController.bFired) or whose fire target (TargetActorToFire) is
//     Sam's pawn is counted with that guard as the actor, so a guard already counted is not
//     counted again; guards the game keeps out of the statistic
//     (EPawn.bNotAlteringPlayerIdentifiedStats) are left out;
//   - every security camera that sees Sam: the level's cameras (actors whose class has
//     EBaseCam.SamDetected) are listed once per level and read after every level tick (the
//     cameras themselves are left alone); one whose SamDetected is Sam's pawn is counted once,
//     without an actor (a camera is not a pawn).
static const DWORD HC_FUNC_ADD_STAT    = 0x10C290D0;
// 0x10BB3F66 (AddStats(7, npc), identified) is bathhouse.inc BhIdent_Hook and not needed here.
static const DWORD HC_SITE_ADD_STAT[3] = {0x10BCEBDC, 0x10C125D1, 0x10C29FC5};

typedef void (__attribute__((thiscall)) *HcAddStatFn)(void*, int, void*);

static int HcStatCount(BYTE* mm, int type) {
    BYTE* ev = *(BYTE**)(mm + SL_MM_STATS);
    int n = *(int*)(mm + SL_MM_STATS + 4), c = 0;
    if (!ev || n <= 0 || n > 100000) return 0;
    for (int i = 0; i < n; i++) c += ev[i * 8] == type;
    return c;
}

static void __attribute__((thiscall)) H_HcAddStat(BYTE* mm, int type, void* actor) {
    int watch = g_hcRealistic && mm && (type == SL_STAT_BODY_FOUND || type == SL_STAT_ALARM);
    int before = watch ? HcStatCount(mm, type) : 0;
    ((HcAddStatFn)VA(HC_FUNC_ADD_STAT))(mm, type, actor);
    if (watch && HcStatCount(mm, type) > before)
        ((HcAddStatFn)VA(HC_FUNC_ADD_STAT))(mm, SL_STAT_IDENTIFIED, 0);
}

// After every level tick (gameplay.inc LevelTick_C).
// A bool property: offset and mask, looked up once (off -2 = not yet, -1 = none).
struct HcBool { int off; DWORD mask; };
static HcBool g_hcNoStatsProp = {-2, 0}, g_hcFiredProp = {-2, 0};

static int HcBoolProp(void* obj, const wchar_t* name, HcBool& b) {
    if (b.off == -2) {
        void* prop = FindProperty(obj, name, L"BoolProperty");
        b.off = prop ? *(unsigned short*)((BYTE*)prop + 68) : -1;
        b.mask = prop ? *(DWORD*)((BYTE*)prop + 84) : 0;
        if (!b.mask || (b.mask & (b.mask - 1))) b.off = -1;
    }
    return b.off >= 0 && (*(DWORD*)((BYTE*)obj + b.off) & b.mask);
}

// A guard's controller shooting, or about to shoot at Sam. The offsets are taken from the first
// guard controller (EAIController) seen.
static int HcGuardFights(BYTE* ctrl, BYTE* sam) {
    static int s_fireOff = -2, s_targetOff = -2;
    static void* s_aiClass;                    // the class declaring TargetActorToFire
    if (s_targetOff == -2) {
        void* prop = FindProperty(ctrl, L"TargetActorToFire", L"ObjectProperty");
        if (!prop) return 0;                   // not a guard controller
        s_aiClass = *(void**)((BYTE*)prop + 0x18);
        s_targetOff = *(unsigned short*)((BYTE*)prop + 68);
        void* fire = FindProperty(ctrl, L"bFire", L"ByteProperty");
        s_fireOff = fire ? *(unsigned short*)((BYTE*)fire + 68) : -1;
    }
    void* cls = *(void**)(ctrl + 0x24);        // only controllers of that class (not cameras...)
    int depth = 0;
    while (cls && cls != s_aiClass && depth++ < 32) cls = *(void**)((BYTE*)cls + 40);
    if (cls != s_aiClass) return 0;
    if (s_targetOff > 0 && *(BYTE**)(ctrl + s_targetOff) == sam) return 1;
    if (s_fireOff >= 0 && ctrl[s_fireOff]) return 1;
    return HcBoolProp(ctrl, L"bFired", g_hcFiredProp);
}

static void* g_hcCounted[64];              // guards / cameras already counted on this level
static int   g_hcCountedN;
static BYTE* g_hcSam;                      // REALISTIC: Sam and his mission manager, from the
static BYTE* g_hcMm;                       // level tick

// actor (a guard, a camera) identified Sam: counted once per actor and level.
static void HcCountIdentified(void* actor) {
    if (!actor || !g_hcMm) return;
    int i = 0;
    while (i < g_hcCountedN && g_hcCounted[i] != actor) i++;
    if (i < g_hcCountedN || g_hcCountedN >= 64) return;
    g_hcCounted[g_hcCountedN++] = actor;
    ((HcAddStatFn)VA(HC_FUNC_ADD_STAT))(g_hcMm, SL_STAT_IDENTIFIED, actor);
}

// The level's cameras, listed once per level (-1 = not yet).
static BYTE* g_hcCams[64];
static int   g_hcCamN = -1;
static int   g_hcCamSeenOff = -1;          // EBaseCam.SamDetected

// ULevel's actor list: the TArray whose first actor is the LevelInfo (as LevelInfoOf finds it).
static void HcListCameras(void* level, void* info) {
    g_hcCamN = 0;
    BYTE** actors = 0;
    int num = 0;
    for (int off = 0x28; off <= 0x180; off += 4) {
        BYTE** data = *(BYTE***)((BYTE*)level + off);
        int n = *(int*)((BYTE*)level + off + 4);
        if (data && !((DWORD)data & 3) && n > 0 && n < 100000 && ObjPtrOk(data) && data[0] == info) {
            actors = data;
            num = n;
            break;
        }
    }
    if (!actors || !ObjPtrOk(actors + num - 1)) return;
    std::map<void*, int> camClass;             // class -> SamDetected offset, -1 = not a camera
    for (int i = 0; i < num && g_hcCamN < 64; i++) {
        BYTE* a = actors[i];
        if (!a || ((DWORD)a & 3) || !ObjPtrOk(a + 0x28)) continue;
        void* cls = *(void**)(a + 0x24);
        auto it = camClass.find(cls);
        if (it == camClass.end()) {
            void* prop = FindProperty(a, L"SamDetected", L"ObjectProperty");
            it = camClass.emplace(cls, prop ? (int)*(unsigned short*)((BYTE*)prop + 68) : -1).first;
        }
        if (it->second <= 0) continue;
        g_hcCamSeenOff = it->second;
        g_hcCams[g_hcCamN++] = a;
    }
}

static void HcCheckCameras() {
    for (int i = 0; i < g_hcCamN; i++) {
        BYTE* cam = g_hcCams[i];
        if (!cam || !ObjPtrOk(cam + g_hcCamSeenOff + 4) || *(BYTE**)(cam + g_hcCamSeenOff) != g_hcSam) continue;
        int k = 0;
        while (k < g_hcCountedN && g_hcCounted[k] != cam) k++;
        if (k < g_hcCountedN || g_hcCountedN >= 64) continue;
        g_hcCounted[g_hcCountedN++] = cam;
        ((HcAddStatFn)VA(HC_FUNC_ADD_STAT))(g_hcMm, SL_STAT_IDENTIFIED, 0);
    }
}

static void Hardcore_OnLevelTick(void* level) {
    if (GameIsLoading() || !g_hcRealistic) {
        g_hcSam = 0;
        g_hcMm = 0;
    }
    if (GameIsLoading()) {                     // a new level or a restart (LevelInfo can be reused)
        g_hcCountedN = 0;
        g_hcCamN = -1;
        return;
    }
    if (!g_hcRealistic && !g_hcGlowDirty) return;
    void* info = LevelInfoOf(level);
    BYTE* player = info ? (BYTE*)LocalPlayerController(level) : 0;
    BYTE* sam = player ? (BYTE*)ReadObjectProp(player, L"Pawn", &g_offPawn) : 0;
    if (sam && g_hcGlowDirty && g_hcGlowN < 0) {   // OCP light materials dimmed on an earlier level
        HcGlowCollect(sam);
        g_hcGlowShown = 0;
        HcGlowShow(-1);
        g_hcGlowDirty = 0;
    }
    if (!g_hcRealistic) return;
    if (!sam || !ObjPtrOk(player + SL_PC_MISSION_MGR + 4)) return;
    BYTE* mm = *(BYTE**)(player + SL_PC_MISSION_MGR);
    if (!mm || !ObjPtrOk(mm + SL_MM_STATS + 8)) return;
    g_hcSam = sam;
    g_hcMm = mm;
    if (g_hcCamN < 0) HcListCameras(level, info);
    HcCheckCameras();
    static int s_pawnOff = -2;
    void* ctrl = ReadObjectProp(info, L"ControllerList", &g_offCtrlList);
    for (int k = 0; ctrl && k < 256; k++) {
        if (ctrl != player && HcGuardFights((BYTE*)ctrl, sam)) {
            BYTE* guard = (BYTE*)ReadObjectProp(ctrl, L"Pawn", &s_pawnOff);
            if (guard && guard != sam && !HcBoolProp(guard, L"bNotAlteringPlayerIdentifiedStats", g_hcNoStatsProp)) {
                HcCountIdentified(guard);
            }
        }
        void* next = ReadObjectProp(ctrl, L"nextController", &g_offNextCtrl);
        if (!next || next == ctrl) break;
        ctrl = next;
    }
}

static void ApplyHardcoreHooks() {
    if (g_cfg.reactiveShoulderLight) ApplyGameExecHook();
    if (!g_cfg.customDifficulties) return;
    if (*(DWORD*)VA(HC_VT_HACK_TICK) == VA(HC_FUNC_HACK_TICK)) {
        DWORD f = (DWORD)H_HcHackTick;
        WriteMem(VA(HC_VT_HACK_TICK), &f, 4);
    } else {
        RLog("hardcore: hacking tick slot not matching (full hacking time)");
    }
    for (int k = 0; k < 3; k++) {
        const BYTE call[1] = {0xE8};
        if (Check(HC_SITE_ADD_STAT[k], call, 1) && Rel32Target(HC_SITE_ADD_STAT[k]) == VA(HC_FUNC_ADD_STAT))
            PatchRel32(HC_SITE_ADD_STAT[k], 0xE8, (void*)H_HcAddStat);
        else
            RLog("hardcore: add stat site %d not matching (bodies found not counted as identified)", k);
    }
    if (*(DWORD*)VA(HC_VT_OCP_FIRE) == VA(HC_FUNC_OCP_FIRE) && *(DWORD*)VA(HC_VT_GUN_TICK) == VA(HC_FUNC_GUN_TICK)) {
        DWORD fire = (DWORD)H_HcOcpFire, tick = (DWORD)H_HcGunTick;
        WriteMem(VA(HC_VT_OCP_FIRE), &fire, 4);
        WriteMem(VA(HC_VT_GUN_TICK), &tick, 4);
    } else {
        RLog("hardcore: SC pistol slots not matching (OCP not limited)");
    }
    if (*(DWORD*)VA(HC_VT_DIFF_FILL) != VA(HC_FUNC_DIFF_FILL) ||
        *(DWORD*)VA(HC_VT_DIFF_EVENT) != VA(HC_FUNC_DIFF_EVENT) ||
        (*(DWORD*)VA(HC_VT_GAME_EXEC) != VA(HC_FUNC_GAME_EXEC) &&
         *(DWORD*)VA(HC_VT_GAME_EXEC) != (DWORD)H_HcGameExec)) {
        RLog("hardcore: fill %08X event %08X exec %08X - slots not matching, hooks off",
             *(DWORD*)VA(HC_VT_DIFF_FILL), *(DWORD*)VA(HC_VT_DIFF_EVENT), *(DWORD*)VA(HC_VT_GAME_EXEC));
        return;
    }
    DWORD fill = (DWORD)H_HcDiffFill, event = (DWORD)H_HcDiffEvent;
    WriteMem(VA(HC_VT_DIFF_FILL), &fill, 4);
    WriteMem(VA(HC_VT_DIFF_EVENT), &event, 4);
    for (int k = 0; k < 4; k++) {
        BYTE op = *(BYTE*)VA(HC_SITE_RETRY[k]);   // call, or a tail jump (load checkpoint)
        if ((op == 0xE8 || op == 0xE9) && Rel32Target(HC_SITE_RETRY[k]) == VA(HC_FUNC_RETRY))
            PatchRel32(HC_SITE_RETRY[k], op, (void*)H_HcRetry);
        else
            RLog("hardcore: retry site %d not matching (a failed mission may load the checkpoint)", k);
    }
    if (*(DWORD*)VA(HC_VT_PAUSE_FIND) == VA(HC_FUNC_PAUSE_FIND) &&
        *(DWORD*)VA(HC_VT_PAUSE_EVENT) == VA(HC_FUNC_PAUSE_EVENT)) {
        DWORD f = (DWORD)H_HcPauseFind, ev = (DWORD)H_HcPauseEvent;
        WriteMem(VA(HC_VT_PAUSE_FIND), &f, 4);
        WriteMem(VA(HC_VT_PAUSE_EVENT), &ev, 4);
    } else {
        RLog("hardcore: pause menu slots not matching (SAVE stays active)");
    }
    ApplyGameExecHook();
}
