// Seoul 2 as its own mission.
// Once Bathhouse is listed in the mission list (P_MenuLoadLevel, Lst_Maps: the profile's unlocked
// levels), a row "<Seoul's name> 2" follows Seoul, with Seoul 2's picture (its MapIcon, as its
// saves show). The row is Seoul's (its profile index) up to the difficulty; then:
//   - the game's travel to 08_SeoulOne becomes one to 09_SeoulTwo (UGameEngine::Exec): one load,
//     Seoul 2's loading screen and intro
//   - Seoul 2's NoBriefing flag is off while it runs this way, and its briefing is Seoul's (the
//     briefing looks its level up by the map's name: Seoul 1's is given), so the loadout is Seoul's
//     too; the briefing goes straight on to the loadout (its LOADOUT button), so after the intro
//     comes the loadout; Seoul 1's briefing voices (SCX_Voice_08Seoul1) are loaded for it
//   - the kit comes from Seoul 1's map ini (EMissionManager RetrieveEquipmentSetup), as the
//     loadout page shows it
//   - both Seoul 1 extra objectives count as done (VGame g08SndObjDone, g08OppObjDone, set at the
//     level's first pattern check): Seoul 2's objectives pattern lists all of Seoul 1's objectives
//     as completed; the statistics start at zero (Seoul 1 was not played)
// The result goes to Seoul's record as after the full mission (the game copies Seoul 2's record).
// RESTART MISSION (the game's retry goes back to 08_SeoulOne) starts this Seoul 2 again.

static const DWORD S2_SITE_FILL      = 0x10B57495;   // P_MenuLoadLevel: call FillMaps (page)
static const DWORD S2_FUNC_FILL      = 0x10B57190;
static const DWORD S2_SITE_PICK      = 0x10B572D2;   // P_MenuLoadLevel: call PickMap (page)
static const DWORD S2_FUNC_PICK      = 0x10B57250;
static const DWORD S2_FUNC_LEVEL     = 0x10AE9AD0;   // profile: level of entry i, thiscall(i, coop)
static const DWORD S2_FUNC_EXEC      = 0x10A3F4D0;   // UGameEngine::Exec (every TRAVEL is handled there)
static const DWORD S2_SITE_IMAGE     = 0x10B5741E;   // P_MenuLoadLevel selection: call ShowMap(identity)
static const DWORD S2_FUNC_IMAGE     = 0x10B57060;   //   (I_Maps: the level's MapIcon), thiscall ret 4
static const DWORD S2_GLOBAL_LEVELS  = 0x111FA2E0;   // levels (Maps\*.ini)
static const DWORD S2_FUNC_FIND_MAP  = 0x10AEA040;   // levels: level by MapName, thiscall(name)
static const DWORD S2_SITE_BRIEFING  = 0x10B67E5C;   // briefing show: call FindMap(the map's name)
static const DWORD S2_SITE_BRIEFING_SHOW = 0x10B67ECC;   // ... then call Briefing::Show(1, map)
static const DWORD S2_FUNC_BRIEFING_SHOW = 0x10B789D0;   //   thiscall(show, FString* map)
static const DWORD S2_FUNC_BRIEFING_EVENT = 0x10B78FF0;  // briefing (+8): page event (B_LoadOut ...), thiscall(ev)
static const DWORD S2_FUNC_NAME_ID   = 0x10D233A0;   // Magma name id, cdecl(DWORD* out, const char*)
static const DWORD S2_STR_B_LOADOUT  = 0x110E7610;   // "B_LoadOut"
static const DWORD S2_SITE_EQUIP[3]  = {0x10C29C0D, 0x10C29D22, 0x10C2A3A0};   // call RetrieveEquipment
static const DWORD S2_FUNC_EQUIP     = 0x10C28E80;   // EMissionManager: kit from a map's ini, thiscall(FString*, type)
static const DWORD S2_FUNC_SOUND_CLASS = 0x10906EA0; // USound::StaticClass
static const DWORD S2_FUNC_LOAD_OBJECT = 0x10CE3750; // StaticLoadObject(class, outer, name, file, flags, sandbox)
static const DWORD S2_GNATIVES       = 0x113127B8;   // GNatives[4096]
static const int   S2_NATIVE_CHECK   = 2271;         // EPattern.CheckVariables (first native of the objectives)
static const int   S2_PAGE_LIST = 0x44, S2_PAGE_MENUS = 0x14, S2_MENUS_PROFILE = 0x12C;
static const int   S2_ROW_DATA = 0x1C;               // list row: profile index of the level
static const int   S2_LEVEL_MAP = 0x04, S2_LEVEL_ID = 0x34, S2_LEVEL_FLAGS = 0x7C;   // level: MapName, Identity, Flag
static const BYTE  S2_FLAG_NO_BRIEFING = 0x10;

typedef void  (__attribute__((thiscall)) *S2PageFn)(void*);
typedef void* (__attribute__((thiscall)) *S2LevelFn)(void*, int, int);
typedef int   (__attribute__((thiscall)) *S2AddFn)(void*, const wchar_t*, int);
typedef void  (__attribute__((thiscall)) *S2NativeFn)(void*, void*, void*);
typedef void  (__attribute__((thiscall)) *S2ImageFn)(void*, int);
typedef void* (__attribute__((thiscall)) *S2FindFn)(void*, const wchar_t*);
typedef int   (__attribute__((thiscall)) *S2EquipFn)(void*, const void*, int);
typedef void* (__cdecl *S2ClassFn)();
typedef void  (__attribute__((thiscall)) *S2ShowFn)(void*, int, const void*);
typedef char  (__attribute__((thiscall)) *S2EventFn)(void*, void*);
typedef DWORD* (__cdecl *S2NameIdFn)(DWORD*, const char*);
typedef void* (__cdecl *S2LoadFn)(void*, void*, const wchar_t*, const wchar_t*, DWORD, void*);

struct S2FStr { const wchar_t* data; int num, max; };
static wchar_t g_s2Map08[] = L"08_SeoulOne";
static const S2FStr g_s2Map08Str = {g_s2Map08, 12, 12};

static int    g_s2Pick;        // the SEOUL 2 row was picked (until the next travel)
static int    g_s2Session;     // in 09_SeoulTwo started from that row
static int    g_s2VarsSet;     // its VGame values are set (or come from a save)
static int    g_s2VoiceDone;   // Seoul 1's briefing voices loaded for this load
static int    g_s2FlagCleared; // Seoul 2's NoBriefing flag is off
static wchar_t g_s2Text[96];
static wchar_t g_s2Cmd[1024];
static S2NativeFn o_S2Check;

static void S2SetSession(int on);

static void* S2FindLevel(const wchar_t* map) {
    BYTE* level = (BYTE*)((S2FindFn)VA(S2_FUNC_FIND_MAP))((void*)VA(S2_GLOBAL_LEVELS), map);
    return level && ObjPtrOk(level + S2_LEVEL_FLAGS) ? level : 0;
}

static const wchar_t* S2LevelMap(void* level) {
    BYTE* l = (BYTE*)level;
    if (!l || !ObjPtrOk(l + S2_LEVEL_ID)) return 0;
    const wchar_t* s = *(const wchar_t**)(l + S2_LEVEL_MAP);
    return *(int*)(l + S2_LEVEL_MAP + 4) > 1 && s && ObjPtrOk((void*)s) ? s : 0;
}

// A map name (a command's MAPNAME= value runs to a blank, '?', '"' or '.') is the given one.
static int S2MapIs(const wchar_t* s, const wchar_t* map) {
    if (!s) return 0;
    const size_t n = wcslen(map);
    if (_wcsnicmp(s, map, n)) return 0;
    const wchar_t c = s[n];
    return c == 0 || c == L' ' || c == L'\t' || c == L'?' || c == L'"' || c == L'.';
}

static const wchar_t* S2Find(const wchar_t* s, const wchar_t* key) {
    const size_t n = wcslen(key);
    for (; s && *s; s++)
        if (!_wcsnicmp(s, key, n)) return s + n;
    return 0;
}

static int S2RowText(void* list, int idx, wchar_t* out, int cap) {
    out[0] = 0;
    if (!list || idx < 0 || idx >= LoListCount(list)) return 0;
    BYTE* row = *(BYTE**)((BYTE*)list + LIST_ITEMS_BEGIN) + idx * LIST_ITEM_SIZE;
    const DWORD n = *(DWORD*)(row + 0x18), len = *(DWORD*)(row + 0x14);
    const wchar_t* s = n >= 8 ? *(const wchar_t**)(row + 4) : (const wchar_t*)(row + 4);
    if (!s || len > n || (int)len >= cap || IsBadReadPtr(s, (len + 1) * sizeof(wchar_t))) return 0;
    wcsncpy(out, s, len);
    out[len] = 0;
    return 1;
}

// VGame (EchelonGameInfo.VarObject) of a level: Seoul 1's extra objectives done.
static int S2SetGameVars(void* info) {
    void* var = LoObjProp(LoObjProp(info, L"Game"), L"VarObject");
    if (!var) return 0;
    const int snd = BhPropOffset(var, L"g08SndObjDone", L"IntProperty");
    const int opp = BhPropOffset(var, L"g08OppObjDone", L"IntProperty");
    if (snd <= 0 || opp <= 0) return 0;
    *(int*)((BYTE*)var + snd) = 1;
    *(int*)((BYTE*)var + opp) = 1;
    return 1;
}

// ---- mission list ---------------------------------------------------------------------------------

// After the list is filled: SEOUL 2 after Seoul, when Bathhouse is listed. The rows after Seoul
// are taken out and added again after it (the list only adds at the end).
static void S2AddRow(BYTE* page) {
    BYTE* list = *(BYTE**)(page + S2_PAGE_LIST);
    BYTE* menus = *(BYTE**)(page + S2_PAGE_MENUS);
    if (!list || !menus || !ObjPtrOk(list + 0xB8) || !ObjPtrOk(menus + S2_MENUS_PROFILE + 4)) return;
    void* profile = *(void**)(menus + S2_MENUS_PROFILE);
    if (!profile || !ObjPtrOk(profile)) return;
    const int n = LoListCount(list);
    if (n <= 0 || n > 64) return;
    BYTE* rows = *(BYTE**)(list + LIST_ITEMS_BEGIN);
    int seoulRow = -1, seoulIdx = 0, bath = 0;
    for (int r = 0; r < n; r++) {
        const int idx = *(int*)(rows + r * LIST_ITEM_SIZE + S2_ROW_DATA);
        void* level = ((S2LevelFn)VA(S2_FUNC_LEVEL))(profile, idx, 0);
        const wchar_t* map = S2LevelMap(level);
        if (S2MapIs(map, L"08_SeoulOne")) {
            seoulRow = r;
            seoulIdx = idx;
        } else if (S2MapIs(map, L"10_Bathhouse")) {
            bath = 1;
        }
    }
    if (seoulRow < 0 || !bath) return;

    // the name Seoul's row shows, and " 2"
    if (!S2RowText(list, seoulRow, g_s2Text, 90) || !g_s2Text[0]) return;
    wcscat(g_s2Text, L" 2");

    static wchar_t s_text[64][96];
    static int s_data[64];
    const int after = n - seoulRow - 1;
    for (int k = 0; k < after; k++) {
        const int r = seoulRow + 1 + k;
        if (!S2RowText(list, r, s_text[k], 96)) return;   // (nothing changed yet)
        s_data[k] = *(int*)(rows + r * LIST_ITEM_SIZE + S2_ROW_DATA);
    }
    short* sel = (short*)(list + LIST_SELECTED);
    const short selected = *sel;
    for (int r = n - 1; r > seoulRow; r--)
        ((LoVoidFn)VA(LO_FUNC_ROW_FREE))(rows + r * LIST_ITEM_SIZE);
    *(BYTE**)(list + LIST_ITEMS_END) = rows + (seoulRow + 1) * LIST_ITEM_SIZE;
    S2AddFn add = (S2AddFn)VA(LO_FUNC_LIST_ADD);
    add(list, g_s2Text, 0);
    for (int k = 0; k < after; k++) add(list, s_text[k], 0);
    rows = *(BYTE**)(list + LIST_ITEMS_BEGIN);            // (the rows may have moved)
    const int count = LoListCount(list);
    *(int*)(rows + (seoulRow + 1) * LIST_ITEM_SIZE + S2_ROW_DATA) = seoulIdx;
    for (int k = 0; k < after && seoulRow + 2 + k < count; k++)
        *(int*)(rows + (seoulRow + 2 + k) * LIST_ITEM_SIZE + S2_ROW_DATA) = s_data[k];
    *sel = selected > seoulRow ? (short)(selected + 1) : selected;
    short* hover = (short*)(list + LIST_HOVER);
    short* press = (short*)(list + 0xAA);
    if (*hover > seoulRow) *hover = -1;
    if (*press > seoulRow) *press = -1;
    ((LoVoidFn)VA(LO_FUNC_LIST_LAYOUT))(list);
    for (short r = 0; r < count; r++) ((LoTopFn)VA(LO_FUNC_LIST_ROWSTYLE))(list, r);
}

static void __attribute__((thiscall)) H_S2Fill(BYTE* page) {
    S2SetSession(0);   // back in the menus (their travel is not always an Exec TRAVEL)
    ((S2PageFn)VA(S2_FUNC_FILL))(page);
    if (page && ObjPtrOk(page + S2_PAGE_LIST + 4)) S2AddRow(page);
}

// The selected row is ours (by its text: the list may have been refilled since).
static int S2SelectedIsOurs(BYTE* page) {
    BYTE* list = page && ObjPtrOk(page + S2_PAGE_LIST + 4) ? *(BYTE**)(page + S2_PAGE_LIST) : 0;
    if (!list || !ObjPtrOk(list + LIST_SELECTED) || !g_s2Text[0]) return 0;
    wchar_t text[96];
    return S2RowText(list, *(short*)(list + LIST_SELECTED), text, 96) && !wcscmp(text, g_s2Text);
}

static void __attribute__((thiscall)) H_S2Pick(BYTE* page) {
    g_s2Pick = S2SelectedIsOurs(page);
    ((S2PageFn)VA(S2_FUNC_PICK))(page);
}

// The selected row's picture: Seoul 2's own (as its saves show) for our row.
static void __attribute__((thiscall)) H_S2Image(BYTE* page, int id) {
    if (S2SelectedIsOurs(page)) {
        BYTE* level = (BYTE*)S2FindLevel(L"09_SeoulTwo");
        if (level) id = *(int*)(level + S2_LEVEL_ID);
        else RLog("seoul 2: level 09_SeoulTwo not found (Seoul's picture shown)");
    }
    ((S2ImageFn)VA(S2_FUNC_IMAGE))(page, id);
}

// ---- the mission ---------------------------------------------------------------------------------

// Seoul 2's NoBriefing flag: off while it runs as its own mission (its loading screen then goes to the
// briefing, as for a mission start), back on otherwise (the mission list hides it by that flag).
static void S2SetSession(int on) {
    g_s2Session = on;
    BYTE* level = (BYTE*)S2FindLevel(L"09_SeoulTwo");
    if (!level) return;
    if (on && !g_s2FlagCleared && (level[S2_LEVEL_FLAGS] & S2_FLAG_NO_BRIEFING)) {
        level[S2_LEVEL_FLAGS] &= ~S2_FLAG_NO_BRIEFING;
        g_s2FlagCleared = 1;
    } else if (!on && g_s2FlagCleared) {
        level[S2_LEVEL_FLAGS] |= S2_FLAG_NO_BRIEFING;
        g_s2FlagCleared = 0;
    }
}

// UGameEngine::Exec: where the game goes next. Returns the command to run (a travel to Seoul 1
// from the SEOUL 2 row, or a restart of this Seoul 2, goes to Seoul 2).
static const wchar_t* SeoulTwo_OnExec(const wchar_t* cmd) {
    if (!cmd) return cmd;
    const wchar_t* c = cmd;
    while (*c == L' ' || *c == L'\t') c++;
    const wchar_t* out = cmd;
    if (HcIsCmd(c, L"TRAVEL")) {
        const wchar_t* map = S2Find(c, L"MAPNAME=");
        const int save = S2Find(c, L"SAVEGAME=") != 0;
        if (S2MapIs(map, L"08_SeoulOne") && !save && (g_s2Pick || g_s2Session)) {
            const size_t pre = map - cmd, len = wcslen(cmd);
            const wchar_t* rest = map + 11;   // past "08_SeoulOne"
            if (len + 8 < sizeof g_s2Cmd / sizeof g_s2Cmd[0]) {
                wcsncpy(g_s2Cmd, cmd, pre);
                g_s2Cmd[pre] = 0;
                wcscat(g_s2Cmd, L"09_SeoulTwo");
                wcscat(g_s2Cmd, rest);
                out = g_s2Cmd;
                S2SetSession(1);
                g_s2VarsSet = 0;
                g_s2VoiceDone = 0;
            } else {
                S2SetSession(0);
            }
        } else if (S2MapIs(map, L"09_SeoulTwo") && g_s2Session) {
            g_s2VarsSet = save;   // (a save has its own values)
            g_s2VoiceDone = 0;
        } else {
            S2SetSession(0);
        }
        g_s2Pick = 0;
    } else if (HcIsCmd(c, L"LOADGAME") || HcIsCmd(c, L"QUICKLOAD")) {
        if (g_s2Session) { g_s2VarsSet = 1; g_s2VoiceDone = 0; }   // (a save in Seoul 2 stays Seoul 2)
        g_s2Pick = 0;
    } else if (HcIsCmd(c, L"OPEN")) {
        S2SetSession(0);
        g_s2Pick = 0;
    }
    return out;
}

// UGameEngine::Exec entry: [esp+4] command (replaced in place on the stack when it changes).
extern "C" { DWORD g_s2ExecCont; }
extern "C" const wchar_t* __cdecl S2OnExecC(const wchar_t* cmd) { return SeoulTwo_OnExec(cmd); }
extern "C" void S2Exec_Hook();
asm(
    ".text\n"
    ".globl _S2Exec_Hook\n"
    "_S2Exec_Hook:\n"
    "    pushal\n"
    "    pushl 36(%esp)\n"
    "    call _S2OnExecC\n"
    "    addl $4, %esp\n"
    "    movl %eax, 36(%esp)\n"
    "    popal\n"
    "    subl $0x1C, %esp\n"
    "    pushl %ebx\n"
    "    pushl %esi\n"
    "    pushl %edi\n"
    "    movl _g_s2ExecCont, %eax\n"
    "    jmpl *%eax\n"
);

// Seoul 1's briefing voices: the briefing finds its lines by name among the loaded sounds, and
// Seoul 1's sound package is only loaded with its map.
static void S2LoadBriefingVoice() {
    static const wchar_t* kLines[] = {
        L"SCX_Voice_08Seoul1.Play_BRF_08_000_01Lam", L"SCX_Voice_08Seoul1.Play_BRF_08_000_02Gri",
        L"SCX_Voice_08Seoul1.Play_BRF_08_000_03Red", L"SCX_Voice_08Seoul1.Play_BRF_08_000_04Mas" };
    void* cls = ((S2ClassFn)VA(S2_FUNC_SOUND_CLASS))();
    if (!cls) return;
    int found = 0;
    for (const wchar_t* line : kLines)
        if (((S2LoadFn)VA(S2_FUNC_LOAD_OBJECT))(cls, 0, line, 0, 0x2002, 0)) found++;
    if (found < 4) RLog("seoul 2: %d of 4 Seoul 1 briefing voices found", found);
}

// The briefing's level (by the map's name): Seoul 1's in this Seoul 2.
static void* __attribute__((thiscall)) H_S2BriefingLevel(void* levels, const wchar_t* map) {
    if (g_s2Session && S2MapIs(map, L"09_SeoulTwo")) {
        map = g_s2Map08;
        if (!g_s2VoiceDone) { g_s2VoiceDone = 1; S2LoadBriefingVoice(); }
    }
    return ((S2FindFn)VA(S2_FUNC_FIND_MAP))(levels, map);
}

// The briefing shown: straight on to the loadout, as its LOADOUT button does (the briefing stays
// under it and is closed with it at CONTINUE, as usual).
static void __attribute__((thiscall)) H_S2BriefingShow(BYTE* briefing, int show, const void* map) {
    ((S2ShowFn)VA(S2_FUNC_BRIEFING_SHOW))(briefing, show, map);
    if (!g_s2Session || !show || !briefing) return;
    DWORD id = 0;
    ((S2NameIdFn)VA(S2_FUNC_NAME_ID))(&id, (const char*)VA(S2_STR_B_LOADOUT));
    DWORD ev[8] = {0, id};
    ((S2EventFn)VA(S2_FUNC_BRIEFING_EVENT))(briefing + 8, ev);
}

// The kit from a map's ini: Seoul 1's in this Seoul 2 (the briefing's loadout lists Seoul 1's).
static int __attribute__((thiscall)) H_S2Equip(void* mm, const void* map, int type) {
    const S2FStr* m = (const S2FStr*)map;
    if (g_s2Session && m && ObjPtrOk((void*)m) && m->num > 1 && m->data && S2MapIs(m->data, L"09_SeoulTwo"))
        map = &g_s2Map08Str;
    return ((S2EquipFn)VA(S2_FUNC_EQUIP))(mm, map, type);
}

// The first pattern check of Seoul 2 (its objectives pattern starts with one): VGame set before it.
// Once Seoul 2 has run, a pattern of another level (a save of another level loaded) ends the mode.
static void __attribute__((thiscall)) H_S2Check(void* self, void* stack, void* result) {
    if (g_s2Session) {
        void* info = LoObjProp(self, L"Level");
        wchar_t buf[256];
        const int seoul2 = info && ObjName(info, buf, 256) && S2Find(buf, L" 09_SeoulTwo.");
        float t = 0.f;
        if (seoul2 && !g_s2VarsSet && LoLevelTime(info, &t) && t < 5.f) {   // (not the Seoul 2 being left)
            g_s2VarsSet = 1;
            if (!S2SetGameVars(info)) RLog("seoul 2: game values not found (Seoul 1's objectives may be missing)");
        } else if (info && !seoul2 && g_s2VarsSet) {
            S2SetSession(0);
        }
    }
    o_S2Check(self, stack, result);
}

static void ApplySeoulTwoHooks() {
    const BYTE call[1] = {0xE8};
    const BYTE exec0[6] = {0x83, 0xEC, 0x1C, 0x53, 0x56, 0x57};
    S2NativeFn* gn = (S2NativeFn*)VA(S2_GNATIVES);
    int ok = Check(S2_SITE_FILL, call, 1) && Rel32Target(S2_SITE_FILL) == VA(S2_FUNC_FILL) &&
             Check(S2_SITE_PICK, call, 1) && Rel32Target(S2_SITE_PICK) == VA(S2_FUNC_PICK) &&
             Check(S2_SITE_IMAGE, call, 1) && Rel32Target(S2_SITE_IMAGE) == VA(S2_FUNC_IMAGE) &&
             Check(S2_SITE_BRIEFING, call, 1) && Rel32Target(S2_SITE_BRIEFING) == VA(S2_FUNC_FIND_MAP) &&
             Check(S2_SITE_BRIEFING_SHOW, call, 1) && Rel32Target(S2_SITE_BRIEFING_SHOW) == VA(S2_FUNC_BRIEFING_SHOW) &&
             Check(S2_FUNC_EXEC, exec0, 6) && gn[S2_NATIVE_CHECK];
    for (int k = 0; k < 3; k++)
        ok = ok && Check(S2_SITE_EQUIP[k], call, 1) && Rel32Target(S2_SITE_EQUIP[k]) == VA(S2_FUNC_EQUIP);
    if (!ok) {
        RLog("seoul 2: sites not matching, no SEOUL 2 in the mission list");
        return;
    }
    o_S2Check = gn[S2_NATIVE_CHECK];
    S2NativeFn check = H_S2Check;
    WriteMem((DWORD)&gn[S2_NATIVE_CHECK], &check, 4);
    g_s2ExecCont = VA(S2_FUNC_EXEC + 6);
    BYTE jmp[6] = {0xE9, 0, 0, 0, 0, 0x90};
    *(DWORD*)(jmp + 1) = (DWORD)(void*)S2Exec_Hook - (VA(S2_FUNC_EXEC) + 5);
    WriteMem(VA(S2_FUNC_EXEC), jmp, 6);
    PatchRel32(S2_SITE_IMAGE, 0xE8, (void*)H_S2Image);
    PatchRel32(S2_SITE_FILL, 0xE8, (void*)H_S2Fill);
    PatchRel32(S2_SITE_PICK, 0xE8, (void*)H_S2Pick);
    PatchRel32(S2_SITE_BRIEFING, 0xE8, (void*)H_S2BriefingLevel);
    PatchRel32(S2_SITE_BRIEFING_SHOW, 0xE8, (void*)H_S2BriefingShow);
    for (int k = 0; k < 3; k++) PatchRel32(S2_SITE_EQUIP[k], 0xE8, (void*)H_S2Equip);
}
