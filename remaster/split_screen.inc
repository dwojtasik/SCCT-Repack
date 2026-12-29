// ------------------------------------------------------------------------------------------------
// Split-screen co-op (needs Enhanced SCCT)
// ------------------------------------------------------------------------------------------------
// Create Game (co-op) gets a SPLIT SCREEN row: OFF, VERTICAL (side by side) or HORIZONTAL (one above
// the other), kept in Remaster.ini [SplitScreen] Layout. When a game is created with it on, the host's
// game (player 1: keyboard and mouse) goes to its half of the monitor as a borderless window and
// starts a second copy of the game for player 2 (controller only) in the other half; until that one
// shows, the screen behind player 1's window is black, with "Coop window is starting." over player
// 2's half. That copy:
//   - joins 127.0.0.1 through Enhanced SCCT's -escctjoin (its IpJoin: the menus are walked to the
//     Games List and the host joined; run by its Steam invites when Steam runs, else by player 2's
//     game: SsJoinWithoutSteam); Enhanced's AllowMultipleInstances lets it start;
//   - starts with player 2's Enhanced SCCT settings (windowed, controller input in the background,
//     DirectConnect 127.0.0.1, push-to-talk voice, no UPnP: put in its ini for that start only,
//     SsSwapIni), its own save folder (the game's with its last letter 2: Profiles -> Profile2) and
//     the profile "Player 2", made when a mode is picked; no splash picture;
//   - never takes the focus: its window does not activate (but for a moment while it makes its D3D
//     device), the cursor clip / position, capture and focus calls its game makes do nothing, and it
//     reads no mouse or keyboard (its controller only), so player 1's keyboard and mouse stay with
//     player 1 (player 1's mouse kept in its half);
//   - plays no music; sounds both games play once (Remaster.ini [SplitScreen] SharedSounds): a
//     spoken line or a sound with a position in the game whose player is nearer to it, others in
//     player 1's;
//   - shows no subtitles: player 1's game shows them for both players, over the whole screen;
//   - logs to Remaster_P2.log, and ends with player 1's game.
// The menus' background video fills each half. Player 1's game takes no controller input while
// split. The session ending (back out of the lobby) or player 2's game closing ends the split:
// player 2's game is closed and player 1's window goes back to how it was.
// Co-op is lockstep (both games simulate the same world), so nothing the games do is skipped: a
// sound is only muted.

static const DWORD SS_CREATE_SHOW     = 0x10B50E30;   // Create Game page Show (thiscall(page, bool)); +914h its options
static const DWORD SS_CREATE_OPTIONS  = 0x10B51350;   // session options' rows (thiscall(options, 3 args))
static const DWORD SS_ROWS_CLOSE      = 0x10B762A0;   // closes the rows' popup (thiscall(rows))
static const DWORD SS_ROWS_ADD        = 0x10B762D0;   // adds a row (thiscall(rows, row))
static const DWORD SS_OPEN_POPUP      = 0x10AD7880;   // thiscall(popup, items, selected, row)
static const DWORD SS_FSTRING_CTOR    = 0x1090BA00;   // FString(const wchar_t*) (thiscall)
static const DWORD SS_FSTRING_DTOR    = 0x1090BA70;
static const DWORD SS_FSTRING_ASSIGN  = 0x109097E0;   // FString::operator=(const FString&) (thiscall)
static const DWORD SS_LAST_PROFILE    = 0x10AED6E0;   // ProfileMgr: the newest profile (thiscall(mgr, FString* out), ret 4)
static const DWORD SS_PROFILE_EXISTS  = 0x10AEC600;   // ProfileMgr (thiscall(mgr, FString*))
static const DWORD SS_PROFILE_CREATE  = 0x10AED120;   // ProfileMgr (thiscall(mgr, FString*))
static bool ExeFileBytes(DWORD va, BYTE* out, int n);   // remaster.cpp
static void SsRestoreIni(const char* why);

static const DWORD SS_SAVE_BASE       = 0x11230570;   // *(this) + 58h: FString, the folder of the profiles
static const DWORD SS_GAME_OPTIONS    = 0x111F9F64;   // +2Bh music, +2Ch ambient, +2Dh sfx volume (bytes)
static const DWORD SS_GENGINE         = 0x11232828;   // UGameEngine*
static const DWORD SS_SETRES_GATE     = 0x10CA3F04;   // SetRes: cmp [GIsEditor], ebx / mov ecx, esi / je (recreate) +8

// UGameEngine: +44h client, +48h audio, +B0h session role (1 host, 2 joiner; SessionStart / End)
// client: +2Ch viewports, +50h..5Ch windowed / fullscreen sizes, +D4h joystick manager (+28h UseJoystick)
// viewport: +60h render device (vtable +68h SetRes(viewport, x, y, fullscreen, colorBytes)),
//           +1F0h window (+4 hWnd), +204h bit 0 fullscreen, +210h mouse captured (vtable slot 59 SetMouseCapture
//           (capture, clip, only when focused): the cursor hidden and put in the client area's middle;
//           +218h/+21Ch the cursor's place before, where it is put back when let go; -1: none)
enum { SS_ENGINE_TICK_SLOT = 24, SS_AUDIO_VOLUME_SLOT = 0x19C / 4, SS_SETRES_SLOT = 0x68 / 4, SS_CAPTURE_SLOT = 59 };

struct SsFString { wchar_t* data; int num; int max; };
struct SsGameArray { const SsFString* data; int num; int max; };

typedef void* (__attribute__((thiscall)) *SsFStrCtorFn)(SsFString*, const wchar_t*);
typedef void  (__attribute__((thiscall)) *SsFStrDtorFn)(SsFString*);
typedef void* (__attribute__((thiscall)) *SsFStrAssignFn)(SsFString*, const SsFString*);
typedef int   (__attribute__((thiscall)) *SsProfileFn)(void*, SsFString*);
typedef void  (__attribute__((thiscall)) *SsTickFn)(void*, float);
typedef void  (__attribute__((thiscall)) *SsVolumeFn)(void*, float, float, float);
typedef int   (__attribute__((thiscall)) *SsSetResFn)(void*, void*, int, int, int, int);
typedef void  (__attribute__((thiscall)) *SsCaptureFn)(void*, int, int, int);
typedef void  (__attribute__((thiscall)) *SsShowFn)(BYTE*, DWORD);
typedef DWORD (__attribute__((thiscall)) *SsOptionsFn)(BYTE*, DWORD, DWORD, DWORD);
typedef void  (__attribute__((thiscall)) *SsRowsFn)(BYTE*);
typedef void  (__attribute__((thiscall)) *SsAddRowFn)(BYTE*, void*);
typedef void  (__attribute__((thiscall)) *SsOpenPopupFn)(BYTE*, const SsGameArray*, int, void*);

// Shared between the two games (Local\SCCTRemasterSplit<player 1's process id>).
struct SsShared {
    DWORD magic;
    volatile LONG quit;        // player 1's game asks player 2's to end
    float loc[2][3];           // each player's view (sounds heard by both: the nearer one plays them)
    volatile DWORD locAt[2];   // GetTickCount when set (0: not in a level)
    volatile DWORD hwnd[2];
    volatile LONG p2Front;     // player 2's game needs its window in front to make its device
    volatile LONG p2Drawn;     // player 2's game has shown frames (player 1's placeholder goes)
    struct Snd {               // sounds (not spoken lines) each game plays: sounds both games play
        volatile LONG state;   // 0 free, 1 playing, 2 ended
        DWORD id, at, endedAt; // (the same sound at the same place) are paired by player 2's game
        LONG pos[3];           // the source (Dare 16.16), its play parameters' +0Ch
        LONG twoD;
        volatile LONG paired;  // matched with the other game's
        volatile LONG muteReq; // player 2's game asks player 1's to mute it (player 2 nearer)
    } snd[2][128];
};
static const DWORD SS_MAGIC = 0x53504C54;   // 'SPLT'

enum { SS_MUTED_N = 256, SS_SND_N = 128 };

static struct {
    int   child;              // this is player 2's game (-remastersplit=)
    int   available;          // Enhanced SCCT loaded: the row is offered (player 1's game)
    char  dir[MAX_PATH];      // System\ (with the backslash)
    wchar_t dirW[MAX_PATH];
    // both
    int   layoutOn;           // the window is kept in its half
    RECT  rect;               // its half (screen coordinates)
    RECT  area;               // the whole screen both halves share (player 1's game)
    HWND  hwnd;               // the game window
    BYTE* rd;                 // its render device / SetRes slot replaced
    DWORD* setResSlot;
    SsSetResFn setResOrig;    // what the slot held (Enhanced SCCT's hook or the game's)
    SsSetResFn setResStock;   // the game's SetRes (a trampoline past Enhanced SCCT's borderless)
    SsTickFn tickOrig;
    int   tickHooked;
    HANDLE map;
    SsShared* sh;
    int   audio;              // shared sounds decided (both games while split)
    CRITICAL_SECTION cs;
    int   csInit;
    void* muted[SS_MUTED_N];   // voices muted here (kept muted: SsKeepMuted)
    DWORD mutedAt[SS_MUTED_N];
    int   mutedVol[SS_MUTED_N];   // its own volume before (dialog.inc: whether its line is heard)
    DWORD lastWindowFix;
    int   windowFixes;
    // player 2's game
    DWORD parentPid;
    HWND  parentHwnd;
    HANDLE parent;
    int   layout;
    int   subclassed;
    int   windowSeen;         // its window's first frame (SsChildTick)
    WNDPROC wndOrig;
    SsVolumeFn volumeOrig;
    DWORD* volumeSlot;
    void* profileMgr;
    // player 1's game
    BYTE* createOptions;      // Create Game's options (Show)
    int   createShown;        // Create Game shown (or gone back to: a split ended) since the last split started
    SsShowFn showOrig;
    SsOptionsFn optionsOrig;
    int   prevRole;
    int   active;             // split running
    HANDLE proc;              // player 2's game
    DWORD pid;
    DWORD startedAt, endSeenAt;
    int   savedMode;          // 0 fullscreen, 1 borderless, 2 windowed
    LONG  savedStyle, savedExStyle;
    RECT  savedRect;
    int   savedSizes[4];      // client +50h..5Ch
    int   savedJoy;
    int   joySaved;
    int   fgFixes;
    int   clipped;            // the mouse kept in player 1's window (ClipCursor)
} g_ss;

static void SsLock()   { if (g_ss.csInit) EnterCriticalSection(&g_ss.cs); }
static void SsUnlock() { if (g_ss.csInit) LeaveCriticalSection(&g_ss.cs); }

// ---------------------------------------------------------------------------- small helpers
template <typename T> static T& SsAt(void* p, int off) { return *(T*)((BYTE*)p + off); }

static BYTE* SsEngine() {
    BYTE* e = *(BYTE**)VA(SS_GENGINE);
    return e && !((DWORD)e & 3) && ReadableMem(e, 0x1E0) ? e : 0;
}

// The first viewport: its render device and window.
static BYTE* SsViewport(BYTE* engine, BYTE** client, BYTE** rd, HWND* hwnd) {
    *client = 0; *rd = 0; *hwnd = 0;
    if (!engine) return 0;
    BYTE* c = SsAt<BYTE*>(engine, 0x44);
    if (!c || ((DWORD)c & 3) || !ReadableMem(c, 0xD8)) return 0;
    *client = c;
    void** data = SsAt<void**>(c, 0x2C);
    const int n = SsAt<int>(c, 0x30);
    if (!data || n < 1 || !ReadableMem(data, 4)) return 0;
    BYTE* vp = (BYTE*)data[0];
    if (!vp || ((DWORD)vp & 3) || !ReadableMem(vp, 0x220)) return 0;
    *rd = SsAt<BYTE*>(vp, 0x60);
    BYTE* win = SsAt<BYTE*>(vp, 0x1F0);
    if (win && !((DWORD)win & 3) && ReadableMem(win, 8)) *hwnd = SsAt<HWND>(win, 4);
    if (*hwnd && !IsWindow(*hwnd)) *hwnd = 0;
    return vp;
}

static bool SsHookSlot(DWORD* slot, void* fn, void** orig) {
    if (!slot || !ReadableMem(slot, 4)) return false;
    if ((void*)*slot == fn) return true;
    *orig = (void*)*slot;
    DWORD old;
    if (!VirtualProtect(slot, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    *slot = (DWORD)fn;
    VirtualProtect(slot, 4, old, &old);
    return true;
}

static void SsUnhookSlot(DWORD* slot, void* fn, void* orig) {
    if (!slot || (void*)*slot != fn || !orig) return;
    DWORD old;
    if (!VirtualProtect(slot, 4, PAGE_EXECUTE_READWRITE, &old)) return;
    *slot = (DWORD)orig;
    VirtualProtect(slot, 4, old, &old);
}

// A function an inline hook (an E9 at its start) already redirects: the hook gets ours in front of
// it; returns where the E9 went (to be called as the function), else 0.
static void* SsChainE9(DWORD fnVa, void* hook) {
    const BYTE* p = (const BYTE*)VA(fnVa);
    if (p[0] != 0xE9) return 0;
    void* old = (void*)(VA(fnVa) + 5 + *(const int*)(p + 1));
    PatchRel32(fnVa, 0xE9, hook);
    return old;
}

// One import of a module (by name, or by ordinal when name is 0): the slot gets hook.
static bool SsHookImport(HMODULE mod, const char* dll, const char* name, WORD ordinal, void* hook, void** orig) {
    BYTE* base = (BYTE*)mod;
    if (!base) return false;
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS32* nt = (IMAGE_NT_HEADERS32*)(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dirImp = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dirImp.VirtualAddress) return false;
    for (IMAGE_IMPORT_DESCRIPTOR* d = (IMAGE_IMPORT_DESCRIPTOR*)(base + dirImp.VirtualAddress); d->Name; d++) {
        if (dll && _stricmp((const char*)(base + d->Name), dll)) continue;
        if (!d->OriginalFirstThunk) continue;
        IMAGE_THUNK_DATA32* names = (IMAGE_THUNK_DATA32*)(base + d->OriginalFirstThunk);
        IMAGE_THUNK_DATA32* slots = (IMAGE_THUNK_DATA32*)(base + d->FirstThunk);
        for (int i = 0; names[i].u1.AddressOfData; i++) {
            const DWORD v = names[i].u1.AddressOfData;
            bool match;
            if (v & IMAGE_ORDINAL_FLAG32) match = !name && (WORD)(v & 0xFFFF) == ordinal;
            else match = name && !strcmp((const char*)((IMAGE_IMPORT_BY_NAME*)(base + v))->Name, name);
            if (!match) continue;
            DWORD* slot = (DWORD*)&slots[i].u1.Function;
            if ((void*)*slot == hook) return true;
            *orig = (void*)*slot;
            DWORD old;
            if (!VirtualProtect(slot, 4, PAGE_READWRITE, &old)) return false;
            *slot = (DWORD)hook;
            VirtualProtect(slot, 4, old, &old);
            return true;
        }
    }
    return false;
}


static wchar_t* SsFStrText(const SsFString* s) {
    return s && s->data && s->num > 1 ? s->data : 0;
}

// ---------------------------------------------------------------------------- shared memory
static void SsPublishView() {
    if (!g_ss.sh) return;
    const int me = g_ss.child ? 1 : 0;
    const DWORD at = g_viewLocAt;
    if (at && (int)(GetTickCount() - at) < 1000) {
        g_ss.sh->loc[me][0] = g_viewLoc[0];
        g_ss.sh->loc[me][1] = g_viewLoc[1];
        g_ss.sh->loc[me][2] = g_viewLoc[2];
        g_ss.sh->locAt[me] = GetTickCount() | 1;
    } else g_ss.sh->locAt[me] = 0;
}

// ---------------------------------------------------------------------------- shared sounds
// Dare play parameters (dialog.inc, LeafHearing): +0Ch the source (units * 0.01, 16.16),
// +24h bit 0 no position (2D), +A4h linear transition radius, +A8h inaudible radius (meters, 16.16).
// The voice instance's first field: +100h state (0..2 playing), +20h its play parameters (+4h its
// volume, dB 16.16).
static const int SS_SILENT_DB = -96 * 65536;

static int Ss_AudioOn() { return g_ss.audio && g_ss.sh; }

static int Ss_VoiceObj(void* obj) {
    if (!obj || !IsSafeUObject(obj)) return 0;
    wchar_t nb[256] = {};
    if (!ObjName(obj, nb, 256) || !nb[0]) return 0;
    if (wcsstr(nb, L"Stop_")) return 0;
    if (wcsstr(nb, L"CNV_") || wcsstr(nb, L"SPC_") || wcsstr(nb, L"SRC_") || wcsstr(nb, L"COM_") ||
        wcsstr(nb, L"INT_") || wcsstr(nb, L"SCX_Voice"))
        return 1;
    return IsNpcBarkName(nb);
}

// The other player's game plays this sound (so this one mutes it).
static int SsOtherPlays(const int* q, int voice) {
    const int me = g_ss.child ? 1 : 0, other = 1 - me;
    if ((q[0x24 / 4] & 1) || (!q[3] && !q[4] && !q[5]))   // 2D: player 1's game (spoken lines only)
        return voice && me == 1;
    const DWORD now = GetTickCount();
    const DWORD atMe = g_ss.sh->locAt[me], atOther = g_ss.sh->locAt[other];
    if (!atOther || (int)(now - atOther) > 2000) return 0;   // the other player is not in a level
    float p[3], dMe = -1.f, dOther;
    for (int i = 0; i < 3; i++) p[i] = (float)q[3 + i] * (100.f / 65536.f);
    {
        const float* o = g_ss.sh->loc[other];
        const float dx = p[0] - o[0], dy = p[1] - o[1], dz = p[2] - o[2];
        dOther = sqrtf(dx * dx + dy * dy + dz * dz) / 100.f;
    }
    if (atMe && (int)(now - atMe) <= 2000) {
        const float* o = g_ss.sh->loc[me];
        const float dx = p[0] - o[0], dy = p[1] - o[1], dz = p[2] - o[2];
        dMe = sqrtf(dx * dx + dy * dy + dz * dz) / 100.f;
    }
    const int inaud = q[0xA8 / 4];
    if (inaud > 0 && dOther > (float)inaud / 65536.f) return 0;   // the other player does not hear it
    if (dMe < 0.f) return 1;
    if (dOther + 0.05f < dMe) return 1;
    if (dMe + 0.05f < dOther) return 0;
    return me == 1;   // as near: player 1's
}

static void SsSetVoiceVol(void* inst, int vol) {
    if (!inst || ((DWORD)inst & 3) || !ReadableMem(inst, 4)) return;
    BYTE* ll = *(BYTE**)inst;
    if (!ll || ((DWORD)ll & 3) || !ReadableMem(ll, 0x114)) return;
    *(int*)(ll + 0x20 + 4) = vol;
}

// Muting a leaf: its play parameters' volume silent while Dare makes its voice (Dare sets the sound
// buffer's volume from them then; a change afterwards is only used when it recomputes it), and the
// voice's own copy kept silent (SsKeepMuted).
static struct { void* params; int vol; DWORD thread; DWORD res; int voice; } g_ssPre;

// Dare moving a playing voice (its source's new place, every frame): the voice gets the caller's play
// parameters again (0x1105DB50 copies them over its own and sets its volume from them). A muted voice
// gets them with -96 dB.
static const DWORD SS_INST_PARAMS = 0x11059E50;
static const DWORD SS_INST_PARAMS_CALLS[4] = {0x1104C8C3, 0x1104F5E1, 0x1104FB21, 0x1104FC51};
static const DWORD SS_INST_PARAMS_JMP = 0x1105A5F0;
typedef int(__attribute__((thiscall)) * SsInstParamsFn)(void*, void*, int*);
static SsInstParamsFn o_SsInstParams;
static bool SsIsMuted(void* inst);
static int g_ssInstMuted;

static int __attribute__((thiscall)) H_SsInstParams(void* self, void* inst, int* params) {
    if (g_ss.audio && params && params[1] != SS_SILENT_DB && SsIsMuted(inst) && ReadableMem(params, 0xDC)) {
        int copy[0xDC / 4];
        memcpy(copy, params, sizeof copy);
        copy[1] = SS_SILENT_DB;
        if (g_ssInstMuted < 1) RLog("split screen: muted voice moved; kept muted (its new volume was %.1f dB)", params[1] / 65536.0);
        g_ssInstMuted++;
        return o_SsInstParams(self, inst, copy);
    }
    return o_SsInstParams(self, inst, params);
}

static void SsHookInstParams() {
    static bool done;
    if (done) return;
    done = true;
    o_SsInstParams = (SsInstParamsFn)VA(SS_INST_PARAMS);
    int n = 0;
    for (DWORD site : SS_INST_PARAMS_CALLS)
        if (*(BYTE*)VA(site) == 0xE8 && Rel32Target(site) == VA(SS_INST_PARAMS)) {
            PatchRel32(site, 0xE8, (void*)H_SsInstParams);
            n++;
        }
    if (*(BYTE*)VA(SS_INST_PARAMS_JMP) == 0xE9 && Rel32Target(SS_INST_PARAMS_JMP) == VA(SS_INST_PARAMS)) {
        PatchRel32(SS_INST_PARAMS_JMP, 0xE9, (void*)H_SsInstParams);
        n++;
    }
    RLog("split screen: muted voices kept muted when they move (%d of 5 places)", n);
}

static void Dialog_InstallAudioWatch();
static void SsInstallAudio() {
    Dialog_InstallAudioWatch();
    SsHookInstParams();
}

// The last spoken lines played here (the twin rule: another take of one while it still plays is muted).
struct SsLine { void* inst; BYTE* ll; DWORD at, bank; int pos[3]; };
static SsLine g_ssLines[8];          // the last spoken lines played here (twin rule)
static int g_ssLineNext, g_ssLinePend = -1;

// An instance still the one noted (its voice the same: Dare reuses freed instances) and playing.
static bool SsInstLive(void* inst, BYTE* ll) {
    if (!inst || !ll || ((DWORD)inst & 3) || !ReadableMem(inst, 0x1C)) return false;
    if (*(BYTE**)inst != ll || ((DWORD)ll & 3) || !ReadableMem(ll, 0x114)) return false;
    const int state = *(int*)(ll + 0x100);
    return state >= 0 && state <= 2;
}

static bool SsIsMuted(void* inst) {
    if (!inst) return false;
    bool m = false;
    SsLock();
    for (int i = 0; i < SS_MUTED_N && !m; i++) m = g_ss.muted[i] == inst;
    SsUnlock();
    return m;
}

// ---- sounds both games play (not spoken lines): played once
// Each game lists the sounds it plays (SsShared::snd). Player 2's game pairs the same sound at the same
// place: one without a position plays in player 1's game; one with a position in the game whose player
// is nearer to it. Its own copy is muted before it starts (player 1's game played it first) or at
// once (Dare given its parameters at -96 dB again, SsMuteNow); player 1's copy when asked (muteReq).
static void* g_ssSndInst[SS_SND_N];   // this game's list: the sound's instance
static BYTE* g_ssSndLL[SS_SND_N];     // its voice when listed (an instance reused: not ours)
static int g_ssSndDone[SS_SND_N];     // muted at the other game's ask
static int g_ssSndNext;
static struct { int on; DWORD id; LONG pos[3]; LONG twoD; LONG paired; } g_ssSndPend;
static int g_ssSndLogged;

static void SsAddMuted(void* inst, int vol);
typedef void(__cdecl* SsSetInstParamsFn)(void*, void*);
static const DWORD SS_SET_INST_PARAMS = 0x1104F5D0;   // Dare: an instance's play parameters (cdecl)

// A playing sound muted from now on (still the instance noted: inst / ll): its parameters again, at
// -96 dB. (An instance made of others, +4h and +18h set: only noted muted.)
static void SsMuteNow(void* inst, BYTE* ll) {
    if (!SsInstLive(inst, ll)) return;
    SsAddMuted(inst, *(int*)(ll + 0x24));
    *(int*)(ll + 0x24) = SS_SILENT_DB;
    if (*(DWORD*)((BYTE*)inst + 4) && *(DWORD*)((BYTE*)inst + 0x18)) return;
    int copy[0xDC / 4];
    memcpy(copy, ll + 0x20, sizeof copy);
    copy[1] = SS_SILENT_DB;
    ((SsSetInstParamsFn)VA(SS_SET_INST_PARAMS))(inst, copy);
}

static bool SsSamePlace(const SsShared::Snd& e, DWORD id, const LONG* pos, LONG twoD) {
    if (e.id != id || e.twoD != twoD) return false;
    if (twoD) return true;
    const LONG lim = 2 << 16;   // 2 m
    return labs(e.pos[0] - pos[0]) < lim && labs(e.pos[1] - pos[1]) < lim && labs(e.pos[2] - pos[2]) < lim;
}

// The other game's unpaired sound matching this one (playing, or just ended), the latest.
static int SsFindOther(int other, DWORD id, const LONG* pos, LONG twoD, DWORD now) {
    int best = -1;
    DWORD bestAt = 0;
    for (int i = 0; i < SS_SND_N; i++) {
        const SsShared::Snd& e = g_ss.sh->snd[other][i];
        const LONG st = e.state;
        if (st == 0 || e.paired) continue;
        if (st == 2 && (int)(now - e.endedAt) > 300) continue;
        if (!SsSamePlace(e, id, pos, twoD)) continue;
        if (best < 0 || (int)(e.at - bestAt) > 0) { best = i; bestAt = e.at; }
    }
    return best;
}

// Player 2's game: which plays a sound both play. 1: player 2's (player 1's muted), 0: player 1's.
static int SsP2Plays(const LONG* pos, LONG twoD) {
    if (twoD) return 0;
    const DWORD now = GetTickCount();
    if (!g_ss.sh->locAt[0] || !g_ss.sh->locAt[1] || (int)(now - g_ss.sh->locAt[0]) > 2000 ||
        (int)(now - g_ss.sh->locAt[1]) > 2000)
        return 0;
    float d[2];
    for (int g = 0; g < 2; g++) {
        const float* o = g_ss.sh->loc[g];
        const float dx = pos[0] * (100.f / 65536.f) - o[0], dy = pos[1] * (100.f / 65536.f) - o[1],
                    dz = pos[2] * (100.f / 65536.f) - o[2];
        d[g] = sqrtf(dx * dx + dy * dy + dz * dz) / 100.f;
    }
    return d[1] + 0.5f < d[0];
}

static void SsSndLog(DWORD id, LONG twoD, const char* what) {
    if (g_ssSndLogged >= 10) return;
    g_ssSndLogged++;
    RLog("split screen: sound %08lX (%s) both games play: %s", (unsigned long)id, twoD ? "2D" : "positional", what);
}

// Before Dare starts a sound (not a spoken line). Returns 1: muted here.
static int SsSharedSound(DWORD id, const int* q) {
    g_ssSndPend.on = 0;
    if (!id) return 0;
    const int me = g_ss.child ? 1 : 0;
    LONG pos[3] = {q[3], q[4], q[5]};
    const LONG twoD = (q[0x24 / 4] & 1) || (!q[3] && !q[4] && !q[5]);
    LONG paired = 0;
    if (me == 1) {   // player 2's game: player 1's already playing it?
        const DWORD now = GetTickCount();
        const int k = SsFindOther(0, id, pos, twoD, now);
        if (k >= 0 && InterlockedCompareExchange(&g_ss.sh->snd[0][k].paired, 1, 0) == 0) {
            if (!SsP2Plays(pos, twoD)) {
                SsSndLog(id, twoD, "player 1's game plays it, muted here");
                return 1;
            }
            g_ss.sh->snd[0][k].muteReq = 1;
            paired = 1;
            SsSndLog(id, twoD, "played here (player 2 nearer), player 1's game mutes it");
        }
    }
    g_ssSndPend.on = 1;   // (listed when Dare gives its instance: Ss_OnLeaf)
    g_ssSndPend.id = id;
    memcpy(g_ssSndPend.pos, pos, sizeof pos);
    g_ssSndPend.twoD = twoD;
    g_ssSndPend.paired = paired;
    return 0;
}

static void SsListSound(void* inst) {
    if (!g_ssSndPend.on) return;
    g_ssSndPend.on = 0;
    if (!inst || inst == (void*)-1) return;
    const int me = g_ss.child ? 1 : 0;
    int slot = -1;
    for (int n = 0; n < SS_SND_N && slot < 0; n++) {
        const int i = (g_ssSndNext + n) % SS_SND_N;
        if (g_ss.sh->snd[me][i].state != 1) slot = i;
    }
    if (slot < 0) slot = g_ssSndNext;   // (all playing: the oldest place)
    g_ssSndNext = (slot + 1) % SS_SND_N;
    SsShared::Snd& e = g_ss.sh->snd[me][slot];
    e.state = 0;
    MemoryBarrier();
    e.id = g_ssSndPend.id;
    e.at = GetTickCount();
    e.endedAt = 0;
    memcpy(e.pos, g_ssSndPend.pos, sizeof e.pos);
    e.twoD = g_ssSndPend.twoD;
    e.paired = g_ssSndPend.paired;
    e.muteReq = 0;
    g_ssSndInst[slot] = inst;
    g_ssSndLL[slot] = !((DWORD)inst & 3) && ReadableMem(inst, 4) ? *(BYTE**)inst : 0;
    g_ssSndDone[slot] = 0;
    MemoryBarrier();
    e.state = 1;
}

// Every frame: this game's sounds that ended; player 2's game pairs the sounds it started first;
// player 1's game mutes those player 2's game asked for.
static void SsSharedTick() {
    if (!g_ss.sh || g_cfg.splitSharedSounds <= 0) return;
    const int me = g_ss.child ? 1 : 0;
    const DWORD now = GetTickCount();
    for (int i = 0; i < SS_SND_N; i++) {
        SsShared::Snd& e = g_ss.sh->snd[me][i];
        if (e.state != 1) continue;
        void* inst = g_ssSndInst[i];
        BYTE* ll = g_ssSndLL[i];
        const int age = (int)(now - e.at);
        if (!SsInstLive(inst, ll)) {
            e.endedAt = now;
            e.state = 2;
            g_ssSndInst[i] = 0;
            continue;
        }
        if (me == 0) {
            if (e.muteReq && !g_ssSndDone[i]) { g_ssSndDone[i] = 1; if (age < 5000) SsMuteNow(inst, ll); }
            continue;
        }
        if (e.paired || age > 3000) continue;   // (both games start a sound they share together)
        const int k = SsFindOther(0, e.id, e.pos, e.twoD, now);
        if (k < 0 || InterlockedCompareExchange(&g_ss.sh->snd[0][k].paired, 1, 0) != 0) continue;
        e.paired = 1;
        if (SsP2Plays(e.pos, e.twoD)) {
            g_ss.sh->snd[0][k].muteReq = 1;
            SsSndLog(e.id, e.twoD, "started here first, kept here (player 2 nearer), player 1's game mutes it");
        } else {
            SsMuteNow(inst, ll);
            SsSndLog(e.id, e.twoD, "started here first, muted here now (player 1's game plays it)");
        }
    }
}

static void SsSharedClear() {
    for (int i = 0; i < SS_SND_N; i++) g_ssSndInst[i] = 0;
    g_ssSndPend.on = 0;
}

static void Ss_PreLeaf(void* res, void* params, int voiceSound) {
    g_ssPre.params = 0;
    g_ssSndPend.on = 0;
    g_ssLinePend = -1;
    if (!g_ss.sh || !params || ((DWORD)params & 3) || !ReadableMem(params, 0xAC)) return;
    const int mode = g_cfg.splitSharedSounds;
    if (mode <= 0) return;
    const DWORD id = res && !((DWORD)res & 3) && ReadableMem(res, 8) ? *(DWORD*)res : 0;
    int voice = voiceSound;
    if (!voice) {
        const DWORD bank = id >> 16;
        voice = bank >= 0xEE && bank <= 0x130;   // NPC barks, the agents' co-op calls
    }
    int* q = (int*)params;
    if (!voice) {   // a sound both games play: once
        if (!SsSharedSound(id, q)) return;
        g_ssPre.params = params;
        g_ssPre.vol = q[1];
        g_ssPre.thread = GetCurrentThreadId();
        g_ssPre.res = id;
        g_ssPre.voice = 0;
        q[1] = SS_SILENT_DB;
        return;
    }
    int other = SsOtherPlays(q, voice);
    // The same spoken call twice in one game (the co-op calls: another take of the line, from the same
    // bank, at the same place, while the first still plays): the second is muted.
    const DWORD now = GetTickCount();
    bool twin = false;
    for (const SsLine& l : g_ssLines) {
        if (!voice || !l.at || l.bank != (id >> 16)) continue;
        const int age = (int)(now - l.at);
        if (abs(q[3] - l.pos[0]) >= (300 << 16) / 100 || abs(q[4] - l.pos[1]) >= (300 << 16) / 100 ||
            abs(q[5] - l.pos[2]) >= (300 << 16) / 100)
            continue;
        if (age < 400 || (age < 4000 && SsInstLive(l.inst, l.ll))) { twin = true; break; }
    }
    if (twin && !other) {
        other = 2;
    }
    if (voice && !twin && !other) {   // (played here: its voice noted by Ss_OnLeaf)
        SsLine& l = g_ssLines[g_ssLineNext];
        g_ssLinePend = g_ssLineNext;
        g_ssLineNext = (g_ssLineNext + 1) % 8;
        l.at = now;
        l.bank = id >> 16;
        l.inst = 0;
        l.ll = 0;
        l.pos[0] = q[3]; l.pos[1] = q[4]; l.pos[2] = q[5];
    }
    static int s_logged;
    if (s_logged < 10) {
        s_logged++;
        RLog("split screen: %s %08lX (%s) %s", voice ? "spoken line" : "sound", (unsigned long)id,
             (q[0x24 / 4] & 1) || (!q[3] && !q[4] && !q[5]) ? "2D" : "positional",
             other == 2 ? "muted here, a second take of the line just started" :
             other ? "muted here, the other player's game plays it" : "played here");
    }
    if (!other) return;
    g_ssPre.params = params;
    g_ssPre.vol = q[1];
    g_ssPre.thread = GetCurrentThreadId();
    g_ssPre.res = id;
    g_ssPre.voice = voice;
    q[1] = SS_SILENT_DB;
}

static void Ss_OnLeaf(void* res, void* inst, void* params) {
    (void)res;
    if (g_ssSndPend.on) SsListSound(inst);
    if (g_ssLinePend >= 0) {
        SsLine& l = g_ssLines[g_ssLinePend];
        g_ssLinePend = -1;
        if (!g_ssPre.params && inst && inst != (void*)-1 && !((DWORD)inst & 3) && ReadableMem(inst, 4)) {
            l.inst = inst;
            l.ll = *(BYTE**)inst;
        }
    }
    if (!g_ssPre.params || g_ssPre.params != params || g_ssPre.thread != GetCurrentThreadId()) return;
    ((int*)params)[1] = g_ssPre.vol;   // (the caller's parameters as they were)
    g_ssPre.params = 0;
    if (!inst || inst == (void*)-1) return;
    SsSetVoiceVol(inst, SS_SILENT_DB);
    SsAddMuted(inst, g_ssPre.vol);
}

static void SsAddMuted(void* inst, int vol) {
    SsLock();
    int slot = -1;
    for (int i = 0; i < SS_MUTED_N; i++)
        if (!g_ss.muted[i] || g_ss.muted[i] == inst) { slot = i; break; }
    if (slot < 0) slot = (int)(GetTickCount() % SS_MUTED_N);
    if (g_ss.muted[slot] != inst || vol != SS_SILENT_DB) g_ss.mutedVol[slot] = vol;
    g_ss.muted[slot] = inst;
    g_ss.mutedAt[slot] = GetTickCount();
    SsUnlock();
}

// dialog.inc (player 1's subtitles, for both players): a voice muted here, its own volume before
// (1: muted, *vol set).
static int Ss_MutedVol(void* inst, int* vol) {
    if (!inst || !g_ss.audio) return 0;
    int r = 0;
    SsLock();
    for (int i = 0; i < SS_MUTED_N && !r; i++)
        if (g_ss.muted[i] == inst) { *vol = g_ss.mutedVol[i]; r = 1; }
    SsUnlock();
    return r && *vol != SS_SILENT_DB;
}

// dialog.inc: player 2's view (player 1's game in split screen; sounds heard by either player get
// their subtitle), Dare units. 0 when not known.
static int Ss_OtherView(float* out) {
    if (g_ss.child || !g_ss.active || !g_ss.sh) return 0;
    const DWORD at = g_ss.sh->locAt[1];
    if (!at || (int)(GetTickCount() - at) > 2000) return 0;
    memcpy(out, (const void*)g_ss.sh->loc[1], 3 * sizeof(float));
    return 1;
}

static void Ss_OnInstFree(void* inst) {
    for (SsLine& l : g_ssLines)
        if (l.inst == inst) l.inst = 0;
    if (g_ss.sh)
        for (int i = 0; i < SS_SND_N; i++)
            if (g_ssSndInst[i] == inst) {
                g_ssSndInst[i] = 0;
                SsShared::Snd& e = g_ss.sh->snd[g_ss.child ? 1 : 0][i];
                if (e.state == 1) { e.endedAt = GetTickCount(); e.state = 2; }
            }
    SsLock();
    for (int i = 0; i < SS_MUTED_N; i++)
        if (g_ss.muted[i] == inst) g_ss.muted[i] = 0;
    SsUnlock();
}

// Dare may set a voice's volume again (a fade): muted voices stay muted.
static void SsKeepMuted() {
    SsLock();
    for (int i = 0; i < SS_MUTED_N; i++) {
        void* inst = g_ss.muted[i];
        if (!inst) continue;
        if (((DWORD)inst & 3) || !ReadableMem(inst, 4)) { g_ss.muted[i] = 0; continue; }
        BYTE* ll = *(BYTE**)inst;
        if (!ll || ((DWORD)ll & 3) || !ReadableMem(ll, 0x114)) {   // (its voice may come a moment later)
            if ((int)(GetTickCount() - g_ss.mutedAt[i]) > 2000) g_ss.muted[i] = 0;
            continue;
        }
        const int state = *(int*)(ll + 0x100);
        if (state < 0 || state > 2) { g_ss.muted[i] = 0; continue; }
        if (*(int*)(ll + 0x24) != SS_SILENT_DB) *(int*)(ll + 0x24) = SS_SILENT_DB;
    }
    SsUnlock();
}

static void SsClearMuted() {
    SsLock();
    for (int i = 0; i < SS_MUTED_N; i++) g_ss.muted[i] = 0;
    SsUnlock();
}

// ---------------------------------------------------------------------------- the window
// The desktop of the window's monitor (in exclusive fullscreen the monitor runs the game's mode).
static bool SsDesktopArea(HWND hwnd, RECT* area) {
    MONITORINFOEXW mi = {};
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) return false;
    *area = mi.rcMonitor;
    DEVMODEW dm = {};
    dm.dmSize = sizeof dm;
    if (EnumDisplaySettingsExW(mi.szDevice, ENUM_REGISTRY_SETTINGS, &dm, 0) && dm.dmPelsWidth && dm.dmPelsHeight) {
        if (dm.dmFields & DM_POSITION) { area->left = dm.dmPosition.x; area->top = dm.dmPosition.y; }
        area->right = area->left + (LONG)dm.dmPelsWidth;
        area->bottom = area->top + (LONG)dm.dmPelsHeight;
    }
    return true;
}

static bool SsWindowRight(HWND hwnd) {
    RECT r;
    if (!GetWindowRect(hwnd, &r)) return true;
    const LONG style = GetWindowLongW(hwnd, GWL_STYLE);
    return (style & WS_POPUP) && !(style & WS_CAPTION) && r.left == g_ss.rect.left && r.top == g_ss.rect.top &&
           r.right == g_ss.rect.right && r.bottom == g_ss.rect.bottom;
}

static int g_ssInSetRes;   // a SetRes the window's resize (WM_SIZE) asks for meanwhile is not done again

// A window marked fullscreen for the taskbar (ITaskbarList2::MarkFullscreenWindow: the taskbar goes
// under it while it is active, as under a window covering the whole monitor), or no longer. COM from
// ole32 loaded at run time (nothing more linked); on the game's thread.
static bool SsMarkFullscreen(HWND h, bool on) {
    typedef HRESULT (WINAPI* CoInitExFn)(void*, DWORD);
    typedef HRESULT (WINAPI* CoCreateFn)(const GUID&, void*, DWORD, const GUID&, void**);
    typedef ULONG (WINAPI* ReleaseFn)(void*);
    typedef HRESULT (WINAPI* HrInitFn)(void*);
    typedef HRESULT (WINAPI* MarkFn)(void*, HWND, BOOL);
    static CoCreateFn s_create;
    static bool s_tried;
    if (!s_tried) {
        s_tried = true;
        if (HMODULE m = LoadLibraryW(L"ole32.dll")) {
            // (COINIT_APARTMENTTHREADED; COM already set up on the thread: left as it is)
            if (CoInitExFn init = (CoInitExFn)GetProcAddress(m, "CoInitializeEx")) init(0, 2);
            s_create = (CoCreateFn)GetProcAddress(m, "CoCreateInstance");
        }
    }
    if (!s_create || !h) return false;
    static const GUID clsid = {0x56FDF344, 0xFD6D, 0x11D0, {0x95, 0x8A, 0x00, 0x60, 0x97, 0xC9, 0xA0, 0x90}};   // CLSID_TaskbarList
    static const GUID iid = {0x602D4995, 0xB13A, 0x429B, {0xA6, 0x6E, 0x19, 0x35, 0xE4, 0x4F, 0x43, 0x17}};     // IID_ITaskbarList2
    void* tb = 0;
    if (FAILED(s_create(clsid, 0, 1 /* CLSCTX_INPROC_SERVER */, iid, &tb)) || !tb) return false;
    void** vt = *(void***)tb;   // IUnknown (0 - 2), ITaskbarList (3 HrInit - 7), ITaskbarList2 (8 MarkFullscreenWindow)
    HRESULT hr = ((HrInitFn)vt[3])(tb);
    if (SUCCEEDED(hr)) hr = ((MarkFn)vt[8])(tb, h, on ? TRUE : FALSE);
    ((ReleaseFn)vt[2])(tb);
    return SUCCEEDED(hr);
}

// Borderless in its half, above other windows; player 2's never activates.
static void SsApplyWindow(HWND hwnd) {
    if (!hwnd) return;
    const int was = g_ssInSetRes;
    g_ssInSetRes = 1;
    SetWindowLongW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    if (g_ss.child) SetWindowLongW(hwnd, GWL_EXSTYLE, GetWindowLongW(hwnd, GWL_EXSTYLE) | WS_EX_NOACTIVATE);
    SetWindowPos(hwnd, HWND_TOPMOST, g_ss.rect.left, g_ss.rect.top, g_ss.rect.right - g_ss.rect.left,
                 g_ss.rect.bottom - g_ss.rect.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW | (g_ss.child ? SWP_NOACTIVATE : 0));
    g_ssInSetRes = was;
}

// The game's SetRes from its start: Enhanced SCCT's hook would make a borderless window desktop-sized.
// Its first 11 bytes (mov eax, [GIsEditor]; sub esp, 80h) are position independent: they run from a
// trampoline that jumps back past them.
static SsSetResFn SsStockSetRes(DWORD fn) {
    static DWORD s_fn;
    static SsSetResFn s_tramp;
    if (s_fn == fn) return s_tramp;
    BYTE b[11];
    if (*(BYTE*)fn == 0xE9) {
        if (!ExeFileBytes(fn - g_delta, b, 11)) return 0;
        *(DWORD*)(b + 1) += g_delta;
    } else memcpy(b, (void*)fn, 11);
    const BYTE tail[6] = {0x81, 0xEC, 0x80, 0x00, 0x00, 0x00};
    if (b[0] != 0xA1 || memcmp(b + 5, tail, 6)) {
        RLog("split screen: SetRes at %08lX not the game's (%02X %02X %02X %02X %02X %02X); the window keeps the game's size",
             (unsigned long)fn, b[0], b[5], b[6], b[7], b[8], b[9]);
        return 0;
    }
    BYTE* t = (BYTE*)VirtualAlloc(0, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!t) return 0;
    memcpy(t, b, 11);
    t[11] = 0xE9;
    *(int*)(t + 12) = (int)(fn + 11 - ((DWORD)t + 16));
    FlushInstructionCache(GetCurrentProcess(), t, 16);
    s_fn = fn;
    s_tramp = (SsSetResFn)(void*)t;
    return s_tramp;
}

// While split every resolution change is the half, windowed (then made borderless again).
static int __attribute__((thiscall)) H_SsSetRes(void* rd, void* vp, int x, int y, int full, int cb) {
    if (!g_ss.layoutOn || !g_ss.setResStock) return g_ss.setResOrig(rd, vp, x, y, full, cb);
    if (g_ssInSetRes) return 1;
    const int w = g_ss.rect.right - g_ss.rect.left, h = g_ss.rect.bottom - g_ss.rect.top;
    g_ssInSetRes = 1;
    const int r = g_ss.setResStock(rd, vp, w, h, 0, cb);
    g_ssInSetRes = 0;
    if (g_ss.hwnd) SsApplyWindow(g_ss.hwnd);
    static int s_logged;
    if (s_logged < 6) { s_logged++; RLog("split screen: SetRes %dx%d%s -> %dx%d windowed (%d)", x, y, full ? " fullscreen" : "", w, h, r); }
    return r;
}

static bool SsHookSetRes(BYTE* rd) {
    if (!rd || ((DWORD)rd & 3) || !ReadableMem(rd, 4)) return false;
    DWORD* vt = *(DWORD**)rd;
    if (!vt || !ReadableMem(vt + SS_SETRES_SLOT, 4)) return false;
    DWORD* slot = vt + SS_SETRES_SLOT;
    if ((void*)*slot == (void*)H_SsSetRes) return true;
    SsSetResFn stock = SsStockSetRes(*slot);
    if (!stock) return false;
    g_ss.setResStock = stock;
    if (!SsHookSlot(slot, (void*)H_SsSetRes, (void**)&g_ss.setResOrig)) return false;
    g_ss.setResSlot = slot;
    g_ss.rd = rd;
    return true;
}

static void SsUnhookSetRes() {
    SsUnhookSlot(g_ss.setResSlot, (void*)H_SsSetRes, (void*)g_ss.setResOrig);
    g_ss.setResSlot = 0;
}

// The window is checked every frame (the game can put its caption back): at most twice a second.
static void SsKeepWindow(BYTE* vp) {
    if (!g_ss.layoutOn || !g_ss.hwnd || SsWindowRight(g_ss.hwnd)) return;
    const DWORD now = GetTickCount();
    if (g_ss.lastWindowFix && (int)(now - g_ss.lastWindowFix) < 500) return;
    g_ss.lastWindowFix = now;
    if (g_ss.windowFixes++ < 5) {
        RECT r = {};
        GetWindowRect(g_ss.hwnd, &r);
        RLog("split screen: window at %ld,%ld %ldx%ld (style %08lX) back to its half", r.left, r.top, r.right - r.left,
             r.bottom - r.top, (unsigned long)GetWindowLongW(g_ss.hwnd, GWL_STYLE));
    }
    SsApplyWindow(g_ss.hwnd);
    if (!g_ss.child && vp && SsAt<int>(vp, 0x210))   // the clip rectangle follows the new client area
        ((SsCaptureFn)(*(DWORD**)vp)[SS_CAPTURE_SLOT])(vp, 1, 1, 1);
}

// ---------------------------------------------------------------------------- player 2's game
// The calls player 2's game makes that would take player 1's focus, cursor or mouse.
static BOOL (WINAPI* o_SsClipCursor)(const RECT*);
static BOOL (WINAPI* o_SsSetCursorPos)(int, int);
static HWND (WINAPI* o_SsSetCapture)(HWND);
static BOOL (WINAPI* o_SsSetForeground)(HWND);
static HWND (WINAPI* o_SsSetFocus)(HWND);
static HWND (WINAPI* o_SsSetActive)(HWND);
static BOOL (WINAPI* o_SsShowWindow)(HWND, int);
static HWND (WINAPI* o_SsCreateDialogW)(HINSTANCE, LPCWSTR, HWND, DLGPROC, LPARAM);
static HWND (WINAPI* o_SsCreateDialogA)(HINSTANCE, LPCSTR, HWND, DLGPROC, LPARAM);
static HWND g_ssSplash;   // player 2's game's splash picture (a dialog of its own before its window): never shown
static BOOL (WINAPI* o_SsSetWindowPos)(HWND, HWND, int, int, int, int, UINT);
static HRESULT (WINAPI* o_SsDSCreate8)(const GUID*, void**, void*);
static HRESULT (WINAPI* o_SsDSCreateBuffer)(void*, const void*, void**, void*);

static BOOL WINAPI H_SsClipCursor(const RECT*) { return TRUE; }
static BOOL WINAPI H_SsSetCursorPos(int, int) { return TRUE; }
static HWND WINAPI H_SsSetCapture(HWND) { return 0; }
static BOOL WINAPI H_SsSetForeground(HWND) { return TRUE; }
static HWND WINAPI H_SsSetFocus(HWND) { return GetFocus(); }
static HWND WINAPI H_SsSetActive(HWND) { return GetActiveWindow(); }

static bool SsIsViewportWindow(HWND h) {
    wchar_t cls[96] = {};
    return h && GetClassNameW(h, cls, 96) && wcsstr(cls, L"ViewportWindow");
}

// The game window: borderless in its half from the start (a captioned window as tall as the monitor
// would not fit on it), never activated.
static void SsTakeWindow(HWND h) {
    if (!h || g_ss.hwnd == h) return;
    g_ss.hwnd = h;
    g_ss.layoutOn = 1;
    if (g_ss.sh) g_ss.sh->hwnd[1] = (DWORD)h;
    SetWindowLongW(h, GWL_STYLE, WS_POPUP | (GetWindowLongW(h, GWL_STYLE) & WS_VISIBLE));
    SetWindowLongW(h, GWL_EXSTYLE, (GetWindowLongW(h, GWL_EXSTYLE) & ~(WS_EX_APPWINDOW)) | WS_EX_NOACTIVATE);
    SetWindowPos(h, HWND_TOPMOST, g_ss.rect.left, g_ss.rect.top, g_ss.rect.right - g_ss.rect.left,
                 g_ss.rect.bottom - g_ss.rect.top, SWP_NOACTIVATE | SWP_FRAMECHANGED);
    RLog("split screen: player 2's game window %p made borderless at %ld,%ld %ldx%ld", (void*)h, g_ss.rect.left,
         g_ss.rect.top, g_ss.rect.right - g_ss.rect.left, g_ss.rect.bottom - g_ss.rect.top);
}

static HWND (WINAPI* o_SsCreateWindowExW)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static HWND (WINAPI* o_SsCreateWindowExA)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static LONG (WINAPI* o_SsSetWindowLongW)(HWND, int, LONG);
static LONG (WINAPI* o_SsSetWindowLongA)(HWND, int, LONG);
static BOOL (WINAPI* o_SsMoveWindow)(HWND, int, int, int, int, BOOL);

static HWND WINAPI H_SsCreateWindowExW(DWORD ex, LPCWSTR cls, LPCWSTR title, DWORD style, int x, int y, int w, int h,
                                       HWND parent, HMENU menu, HINSTANCE inst, LPVOID param) {
    const bool view = !g_ss.hwnd && !parent && cls && ((UINT_PTR)cls >> 16) && wcsstr(cls, L"ViewportWindow");
    if (view) {
        style = WS_POPUP | (style & WS_VISIBLE);
        ex = (ex & ~WS_EX_APPWINDOW) | WS_EX_NOACTIVATE;
        x = g_ss.rect.left; y = g_ss.rect.top;
        w = g_ss.rect.right - g_ss.rect.left; h = g_ss.rect.bottom - g_ss.rect.top;
    }
    HWND r = o_SsCreateWindowExW(ex, cls, title, style, x, y, w, h, parent, menu, inst, param);
    if (r && !g_ss.hwnd && !parent && (view || SsIsViewportWindow(r))) SsTakeWindow(r);
    return r;
}

static HWND WINAPI H_SsCreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR title, DWORD style, int x, int y, int w, int h,
                                       HWND parent, HMENU menu, HINSTANCE inst, LPVOID param) {
    HWND r = o_SsCreateWindowExA(ex, cls, title, style, x, y, w, h, parent, menu, inst, param);
    if (r && !g_ss.hwnd && !parent && SsIsViewportWindow(r)) SsTakeWindow(r);
    return r;
}

static LONG SsWindowLong(HWND h, int idx, LONG v) {
    if (!g_ss.layoutOn || !h || h != g_ss.hwnd) return v;
    if (idx == GWL_STYLE) return WS_POPUP | (v & (WS_VISIBLE | WS_DISABLED | WS_CLIPCHILDREN | WS_CLIPSIBLINGS));
    if (idx == GWL_EXSTYLE) return (v & ~WS_EX_APPWINDOW) | WS_EX_NOACTIVATE;
    return v;
}

static LONG WINAPI H_SsSetWindowLongW(HWND h, int idx, LONG v) {
    return o_SsSetWindowLongW(h, idx, SsWindowLong(h, idx, v));
}

static LONG WINAPI H_SsSetWindowLongA(HWND h, int idx, LONG v) {
    return o_SsSetWindowLongA(h, idx, SsWindowLong(h, idx, v));
}

static BOOL WINAPI H_SsMoveWindow(HWND h, int x, int y, int w, int hh, BOOL repaint) {
    if (g_ss.layoutOn && h && h == g_ss.hwnd) {
        x = g_ss.rect.left; y = g_ss.rect.top;
        w = g_ss.rect.right - g_ss.rect.left; hh = g_ss.rect.bottom - g_ss.rect.top;
    }
    return o_SsMoveWindow(h, x, y, w, hh, repaint);
}

// The splash picture: a dialog without a parent, made before the game's window (UE2 InitSplash). Made
// but kept hidden (it came over player 1's placeholder for player 2's half).
static void SsHideSplash(HWND h, HWND parent) {
    if (!h || parent || g_ss.hwnd || g_ssSplash) return;
    g_ssSplash = h;
    (o_SsShowWindow ? o_SsShowWindow : ShowWindow)(h, SW_HIDE);
    RLog("split screen: player 2's splash picture %p hidden", (void*)h);
}

static HWND WINAPI H_SsCreateDialogW(HINSTANCE hi, LPCWSTR t, HWND parent, DLGPROC fn, LPARAM lp) {
    HWND h = o_SsCreateDialogW(hi, t, parent, fn, lp);
    SsHideSplash(h, parent);
    return h;
}

static HWND WINAPI H_SsCreateDialogA(HINSTANCE hi, LPCSTR t, HWND parent, DLGPROC fn, LPARAM lp) {
    HWND h = o_SsCreateDialogA(hi, t, parent, fn, lp);
    SsHideSplash(h, parent);
    return h;
}

static BOOL WINAPI H_SsShowWindow(HWND h, int cmd) {
    if (h && h == g_ssSplash) cmd = SW_HIDE;
    switch (cmd) {
        case SW_SHOWNORMAL: case SW_SHOW: case SW_RESTORE: case SW_SHOWMAXIMIZED: case SW_SHOWDEFAULT: cmd = SW_SHOWNA; break;
        case SW_SHOWMINIMIZED: case SW_MINIMIZE: cmd = SW_SHOWMINNOACTIVE; break;
        default: break;
    }
    return o_SsShowWindow(h, cmd);
}

static BOOL WINAPI H_SsSetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags) {
    flags |= SWP_NOACTIVATE;
    if (h && h == g_ssSplash) { flags &= ~SWP_SHOWWINDOW; flags |= SWP_NOZORDER; }
    if (g_ss.layoutOn && h && h == g_ss.hwnd) {
        if (!(flags & SWP_NOMOVE)) { x = g_ss.rect.left; y = g_ss.rect.top; }
        if (!(flags & SWP_NOSIZE)) { cx = g_ss.rect.right - g_ss.rect.left; cy = g_ss.rect.bottom - g_ss.rect.top; }
        // (already on top: its place kept, not over the other window or the subtitles)
        if (!(flags & SWP_NOZORDER)) {
            if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOPMOST) flags |= SWP_NOZORDER;
            else after = HWND_TOPMOST;
        }
    }
    return o_SsSetWindowPos(h, after, x, y, cx, cy, flags);
}

// Sound buffers play while the window is not in front (DSBCAPS_GLOBALFOCUS; DSOAL ignores focus anyway).
static HRESULT WINAPI H_SsDSCreateBuffer(void* ds, const void* desc, void** out, void* outer) {
    if (desc && ReadableMem(desc, 8)) {
        BYTE copy[64] = {};
        DWORD size = *(const DWORD*)desc;
        const DWORD flags = ((const DWORD*)desc)[1];
        if (size >= 20 && size <= sizeof copy && !(flags & (1 /* primary */ | 0x4000 /* sticky focus */ | 0x8000))) {
            memcpy(copy, desc, size);
            ((DWORD*)copy)[1] |= 0x8000;   // DSBCAPS_GLOBALFOCUS
            const HRESULT hr = o_SsDSCreateBuffer(ds, copy, out, outer);
            if (SUCCEEDED(hr)) return hr;
            static int s_logged;
            if (!s_logged++) RLog("split screen: a sound buffer refused GLOBALFOCUS (%08lX), made as asked", (unsigned long)hr);
        }
    }
    return o_SsDSCreateBuffer(ds, desc, out, outer);
}

static HRESULT WINAPI H_SsDSCreate8(const GUID* dev, void** out, void* outer) {
    const HRESULT hr = o_SsDSCreate8(dev, out, outer);
    if (SUCCEEDED(hr) && out && *out) {
        DWORD* vt = *(DWORD**)*out;
        void* orig = 0;
        if (SsHookSlot(vt + 3, (void*)H_SsDSCreateBuffer, &orig) && orig && orig != (void*)H_SsDSCreateBuffer)
            o_SsDSCreateBuffer = (HRESULT (WINAPI*)(void*, const void*, void**, void*))orig;
        RLog("split screen: sound buffers play in the background");
    }
    return hr;
}

// Player 2's game takes no mouse or keyboard (player 1's, read in the background: Enhanced SCCT's
// BackgroundInput, for the controller): DirectInput's system mouse and keyboard give nothing, the
// cursor stands still in the middle of its window, and no key or button reads as down (the game's
// and Enhanced SCCT's GetCursorPos / GetAsyncKeyState / GetKeyState). The controller (SDL) is left.
static const GUID SS_GUID_SYSMOUSE = {0x6F1D2B60, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static const GUID SS_GUID_SYSKEYBOARD = {0x6F1D2B61, 0xD5A0, 0x11CF, {0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00}};
static HRESULT (WINAPI* o_SsDI8Create)(HINSTANCE, DWORD, const IID*, void**, void*);
static HRESULT (__stdcall* o_SsDICreateDevice)(void*, const GUID*, void**, void*);
static HRESULT (__stdcall* o_SsDIGetState)(void*, DWORD, void*);
static HRESULT (__stdcall* o_SsDIGetData)(void*, DWORD, void*, DWORD*, DWORD);
static void* g_ssDIBlocked[8];   // player 1's mouse and keyboard as player 2's game opened them
static BOOL (WINAPI* o_SsGetCursorPos)(POINT*);
static SHORT (WINAPI* o_SsGetAsyncKeyState)(int);
static SHORT (WINAPI* o_SsGetKeyState)(int);

static bool SsDIBlocked(void* dev) {
    for (void* b : g_ssDIBlocked)
        if (b && b == dev) return true;
    return false;
}

static HRESULT __stdcall H_SsDIGetState(void* dev, DWORD n, void* data) {
    if (!SsDIBlocked(dev)) return o_SsDIGetState(dev, n, data);
    if (data && n) memset(data, 0, n);
    return 0;
}

static HRESULT __stdcall H_SsDIGetData(void* dev, DWORD size, void* data, DWORD* inOut, DWORD flags) {
    if (!SsDIBlocked(dev)) return o_SsDIGetData(dev, size, data, inOut, flags);
    if (inOut) *inOut = 0;
    return 0;
}

static HRESULT __stdcall H_SsDICreateDevice(void* di, const GUID* g, void** dev, void* outer) {
    const HRESULT hr = o_SsDICreateDevice(di, g, dev, outer);
    if (hr < 0 || !g || !dev || !*dev) return hr;
    if (memcmp(g, &SS_GUID_SYSMOUSE, sizeof(GUID)) && memcmp(g, &SS_GUID_SYSKEYBOARD, sizeof(GUID))) return hr;
    for (void*& b : g_ssDIBlocked)
        if (!b) { b = *dev; break; }
    DWORD* vt = *(DWORD**)*dev;   // IDirectInputDevice8: +24h GetDeviceState, +28h GetDeviceData
    void* orig = 0;
    if (SsHookSlot(vt + 9, (void*)H_SsDIGetState, &orig) && orig && orig != (void*)H_SsDIGetState)
        o_SsDIGetState = (HRESULT (__stdcall*)(void*, DWORD, void*))orig;
    orig = 0;
    if (SsHookSlot(vt + 10, (void*)H_SsDIGetData, &orig) && orig && orig != (void*)H_SsDIGetData)
        o_SsDIGetData = (HRESULT (__stdcall*)(void*, DWORD, void*, DWORD*, DWORD))orig;
    RLog("split screen: player 2's game reads no %s", memcmp(g, &SS_GUID_SYSMOUSE, sizeof(GUID)) ? "keyboard" : "mouse");
    return hr;
}

static HRESULT WINAPI H_SsDI8Create(HINSTANCE hi, DWORD ver, const IID* iid, void** out, void* outer) {
    const HRESULT hr = o_SsDI8Create(hi, ver, iid, out, outer);
    if (hr >= 0 && out && *out) {
        void* orig = 0;
        DWORD* vt = *(DWORD**)*out;   // IDirectInput8: +0Ch CreateDevice
        if (SsHookSlot(vt + 3, (void*)H_SsDICreateDevice, &orig) && orig && orig != (void*)H_SsDICreateDevice)
            o_SsDICreateDevice = (HRESULT (__stdcall*)(void*, const GUID*, void**, void*))orig;
    }
    return hr;
}

static BOOL WINAPI H_SsGetCursorPos(POINT* p) {
    if (!p) return FALSE;
    p->x = (g_ss.rect.left + g_ss.rect.right) / 2;
    p->y = (g_ss.rect.top + g_ss.rect.bottom) / 2;
    return TRUE;
}

static SHORT WINAPI H_SsGetAsyncKeyState(int) { return 0; }
static SHORT WINAPI H_SsGetKeyState(int) { return 0; }

// Enhanced SCCT's own reads (EnhancedSCCT.asi, loaded after this DLL: player 2's first tick).
static void SsNoInputForEnhanced() {
    static bool done;
    if (done) return;
    done = true;
    HMODULE enh = GetModuleHandleA("EnhancedSCCT.asi");
    if (!enh) return;
    void* o = 0;
    SsHookImport(enh, "USER32.dll", "GetCursorPos", 0, (void*)H_SsGetCursorPos, &o);
    SsHookImport(enh, "USER32.dll", "GetAsyncKeyState", 0, (void*)H_SsGetAsyncKeyState, &o);
    SsHookImport(enh, "USER32.dll", "GetKeyState", 0, (void*)H_SsGetKeyState, &o);
}

// Player 1's game: its window is in front again when player 2's would take it.
static LRESULT CALLBACK SsWndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATEANDEAT;
        case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP: case WM_CHAR: case WM_SYSCHAR:
        case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK: case WM_MBUTTONDOWN: case WM_MBUTTONUP:
        case WM_MBUTTONDBLCLK: case WM_MOUSEWHEEL: case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_XBUTTONDBLCLK:
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(w) != WA_INACTIVE && g_ss.parentHwnd && IsWindow(g_ss.parentHwnd)) {
                const LRESULT r = CallWindowProcW(g_ss.wndOrig, h, m, w, l);
                SetForegroundWindow(g_ss.parentHwnd);
                return r;
            }
            break;
        default: break;
    }
    return CallWindowProcW(g_ss.wndOrig, h, m, w, l);
}

// The profile: always "Player 2" (made when missing), in its own save folder.
static void SsOwnSaveFolder() {
    static int s_done;
    if (s_done) return;
    BYTE* holder = *(BYTE**)VA(SS_SAVE_BASE);
    if (!holder) return;   // (not made yet)
    s_done = 1;
    if (!ReadableMem(holder + 0x58, 12)) { RLog("split screen: no save folder; player 2 uses player 1's"); return; }
    SsFString* base = (SsFString*)(holder + 0x58);
    const wchar_t* cur = SsFStrText(base);
    if (!cur) { RLog("split screen: empty save folder; player 2 uses player 1's"); return; }
    wchar_t path[MAX_PATH];
    _snwprintf(path, MAX_PATH, L"%ls", cur);
    path[MAX_PATH - 1] = 0;
    // (as long as the game's: its paths may go through fixed-size buffers) Profiles -> Profile2
    size_t n = wcslen(path);
    const bool slash = n && (path[n - 1] == L'\\' || path[n - 1] == L'/');
    if (slash) path[--n] = 0;
    if (n < 2 || path[n - 1] == L':' || path[n - 1] == L'\\') return;
    path[n - 1] = path[n - 1] == L'2' ? L'3' : L'2';
    CreateDirectoryW(path, 0);
    if (slash) wcscat(path, L"\\");
    SsFString tmp = {};
    ((SsFStrCtorFn)VA(SS_FSTRING_CTOR))(&tmp, path);
    ((SsFStrAssignFn)VA(SS_FSTRING_ASSIGN))(base, &tmp);
    ((SsFStrDtorFn)VA(SS_FSTRING_DTOR))(&tmp);
    char b[MAX_PATH * 2];
    WideCharToMultiByte(CP_UTF8, 0, path, -1, b, sizeof b, 0, 0);
    RLog("split screen: player 2's save folder %s", b);
}

// Made only when a mode is picked (GameMode's profile load: SOLO / COOP, Enhanced SCCT's join walks
// through it), not while the menus start (no profile then, as on a first run).
static const DWORD SS_LOAD_PROFILE_RET = 0x10B57C22;   // after GameMode's call (0x10B57BE0)

static char __attribute__((thiscall)) H_SsLastProfile(void* mgr, SsFString* out) {
    const DWORD ret = (DWORD)__builtin_return_address(0);
    SsOwnSaveFolder();
    SsFString name = {};
    ((SsFStrCtorFn)VA(SS_FSTRING_CTOR))(&name, L"Player 2");
    int ok = 1;
    if (!((SsProfileFn)VA(SS_PROFILE_EXISTS))(mgr, &name)) {
        if (ret != VA(SS_LOAD_PROFILE_RET)) {
            ((SsFStrDtorFn)VA(SS_FSTRING_DTOR))(&name);
            return 0;
        }
        RLog("split screen: making the profile Player 2");
        ok = ((SsProfileFn)VA(SS_PROFILE_CREATE))(mgr, &name) != 0;
        RLog("split screen: profile Player 2 %s", ok ? "made" : "could NOT be made");
    }
    if (ok && out) ((SsFStrAssignFn)VA(SS_FSTRING_ASSIGN))(out, &name);
    ((SsFStrDtorFn)VA(SS_FSTRING_DTOR))(&name);
    static int s_logged;
    if (ok && !s_logged) { s_logged = 1; RLog("split screen: profile Player 2 loaded"); }
    return ok ? 1 : 0;
}

// No music in player 2's game.
static void __attribute__((thiscall)) H_SsVolume(void* audio, float music, float ambient, float sfx) {
    (void)music;
    g_ss.volumeOrig(audio, 0.f, ambient, sfx);
}

static void SsChildMusic(BYTE* engine) {
    void* audio = SsAt<void*>(engine, 0x48);
    if (!audio || ((DWORD)audio & 3) || !ReadableMem(audio, 4)) return;
    DWORD* vt = *(DWORD**)audio;
    if (!vt || !ReadableMem(vt + SS_AUDIO_VOLUME_SLOT, 4)) return;
    DWORD* slot = vt + SS_AUDIO_VOLUME_SLOT;
    if ((void*)*slot == (void*)H_SsVolume) return;
    if (!SsHookSlot(slot, (void*)H_SsVolume, (void**)&g_ss.volumeOrig)) return;
    g_ss.volumeSlot = slot;
    BYTE* opt = *(BYTE**)VA(SS_GAME_OPTIONS);
    if (opt && ReadableMem(opt + 0x2B, 3)) H_SsVolume(audio, 0.f, (float)opt[0x2C], (float)opt[0x2D]);
    RLog("split screen: music off in player 2's game");
}

// Enhanced SCCT's join (-escctjoin): its IpJoin walks the menus to the Games List and joins from its
// pump (0x100734E0 in EnhancedSCCT.asi, thiscall(menus)), which only its Steam invites' hook on the
// menus' tick (0x10A0DAE0) calls: without Steam running (Ubisoft Connect, Steam closed) that hook is
// not made and player 2's game stays in the main menu. Then player 2's game hooks the menus' tick
// itself and calls the pump (both checked: the game's bytes, that build of Enhanced SCCT).
static const DWORD SS_MENUS_TICK = 0x10A0DAE0;          // thiscall(menus, float), ret 4
static const DWORD SS_ENH_IPJOIN_PUMP_RVA = 0x734E0;    // EnhancedSCCT.asi (image base 10000000h)
typedef void(__attribute__((thiscall)) * SsMenusTickFn)(void*, float);
typedef void(__attribute__((thiscall)) * SsIpJoinPumpFn)(void*);
static SsMenusTickFn o_SsMenusTick;
static SsIpJoinPumpFn g_ssIpJoinPump;

static void __attribute__((thiscall)) H_SsMenusTick(void* menus, float dt) {
    g_ssIpJoinPump(menus);
    o_SsMenusTick(menus, dt);
}

static void SsJoinWithoutSteam() {
    static bool done;
    if (done) return;
    done = true;
    const BYTE stock[6] = {0x56, 0x8B, 0x71, 0x40, 0x85, 0xF6};   // push esi; mov esi, [ecx+40h]; test esi, esi
    BYTE* tick = (BYTE*)VA(SS_MENUS_TICK);
    if (memcmp(tick, stock, 6)) return;   // (hooked: Enhanced SCCT's Steam invites run the join)
    HMODULE enh = GetModuleHandleA("EnhancedSCCT.asi");
    const BYTE pumpHead[24] = {0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08, 0x83, 0xE4, 0xF8, 0x83, 0xC4, 0x04,
                               0x55, 0x8B, 0x6B, 0x04, 0x89, 0x6C, 0x24, 0x04, 0x8B, 0xEC, 0x6A, 0xFF};
    BYTE* pump = enh ? (BYTE*)enh + SS_ENH_IPJOIN_PUMP_RVA : 0;
    if (!pump || !ReadableMem(pump, 24) || memcmp(pump, pumpHead, 24)) {
        RLog("split screen: Steam not running and this Enhanced SCCT's join not known: join 127.0.0.1 from the LAN games list");
        return;
    }
    BYTE* tramp = (BYTE*)VirtualAlloc(0, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) return;
    memcpy(tramp, stock, 6);
    tramp[6] = 0xE9;
    *(DWORD*)(tramp + 7) = (DWORD)(tick + 6) - (DWORD)(tramp + 11);
    o_SsMenusTick = (SsMenusTickFn)tramp;
    g_ssIpJoinPump = (SsIpJoinPumpFn)pump;
    PatchRel32(SS_MENUS_TICK, 0xE9, (void*)H_SsMenusTick);
    const BYTE nop = 0x90;
    WriteMem(VA(SS_MENUS_TICK) + 5, &nop, 1);
    RLog("split screen: Steam not running: Enhanced SCCT's join to 127.0.0.1 run by player 2's menus");
}

static void SsChildTick(BYTE* engine) {
    SsOwnSaveFolder();
    BYTE *client, *rd;
    HWND hwnd;
    BYTE* vp = SsViewport(engine, &client, &rd, &hwnd);
    if (rd && !g_ss.setResSlot && SsHookSetRes(rd)) RLog("split screen: player 2's resolution kept to its half");
    if (hwnd && hwnd != g_ss.hwnd) SsTakeWindow(hwnd);
    if (hwnd && !g_ss.windowSeen) {
        g_ss.windowSeen = 1;
        if (!g_ss.subclassed) {
            g_ss.wndOrig = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)SsWndProc);
            g_ss.subclassed = 1;
        }
        SsApplyWindow(hwnd);
        AllowSetForegroundWindow(g_ss.parentPid);
        if (g_ss.parentHwnd && IsWindow(g_ss.parentHwnd)) SetForegroundWindow(g_ss.parentHwnd);
        RLog("split screen: player 2's window %p at %ld,%ld %ldx%ld", (void*)hwnd, g_ss.rect.left, g_ss.rect.top,
             g_ss.rect.right - g_ss.rect.left, g_ss.rect.bottom - g_ss.rect.top);
    }
    SsKeepWindow(vp);
    SsJoinWithoutSteam();
    SsNoInputForEnhanced();
    if (client) {   // the controller is player 2's
        BYTE* joy = SsAt<BYTE*>(client, 0xD4);
        if (joy && !((DWORD)joy & 3) && ReadableMem(joy, 0x2C) && !SsAt<int>(joy, 0x28)) {
            SsAt<int>(joy, 0x28) = 1;
            static int s_logged;
            if (s_logged++ < 3) RLog("split screen: controller turned on in player 2's game");
        }
    }
    SsChildMusic(engine);
    if (g_ss.sh && g_ss.sh->quit) {
        RLog("split screen: player 1's game ended the split");
        TerminateProcess(GetCurrentProcess(), 0);
    }
}

// Player 2's game ends with player 1's (or when asked to).
static DWORD WINAPI SsWatchParent(LPVOID) {
    for (;;) {
        if (WaitForSingleObject(g_ss.parent, 250) != WAIT_TIMEOUT) break;
        if (g_ss.sh && g_ss.sh->quit) break;
    }
    TerminateProcess(GetCurrentProcess(), 0);
    return 0;
}

// -remastersplit=x,y,w,h,pid,hwnd,layout
static void Ss_Early(const char* dir) {
    InitializeCriticalSection(&g_ss.cs);
    g_ss.csInit = 1;
    snprintf(g_ss.dir, sizeof g_ss.dir, "%s", dir);
    MultiByteToWideChar(CP_ACP, 0, dir, -1, g_ss.dirW, MAX_PATH);
    const char* a = strstr(GetCommandLineA(), "-remastersplit=");
    if (!a) {   // (an ini set for player 2 left from a split screen that ended with the game)
        SsRestoreIni("left from the last split screen");
        return;
    }
    long x, y, w, h;
    unsigned long pid, hw;
    int layout;
    if (sscanf(a + 15, "%ld,%ld,%ld,%ld,%lu,%lu,%d", &x, &y, &w, &h, &pid, &hw, &layout) != 7 || w <= 0 || h <= 0) {
        RLog("split screen: bad -remastersplit= (%.60s)", a);
        return;
    }
    g_ss.child = 1;
    g_ss.layout = layout;
    SetRect(&g_ss.rect, x, y, x + w, y + h);
    g_ss.parentPid = pid;
    g_ss.parentHwnd = (HWND)(UINT_PTR)hw;
    RLog("split screen: player 2's game (%s), %ldx%ld at %ld,%ld; player 1's game %lu", layout == 2 ? "horizontal" : "vertical",
         w, h, x, y, pid);
    char name[64];
    snprintf(name, sizeof name, "Local\\SCCTRemasterSplit%lu", pid);
    g_ss.map = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, name);
    g_ss.sh = g_ss.map ? (SsShared*)MapViewOfFile(g_ss.map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SsShared)) : 0;
    if (g_ss.sh && g_ss.sh->magic != SS_MAGIC) g_ss.sh = 0;
    if (!g_ss.sh) RLog("split screen: no shared memory with player 1's game (sounds heard by both play twice)");
    g_ss.audio = 1;
    g_ss.parent = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (g_ss.parent) CloseHandle(CreateThread(0, 0, SsWatchParent, 0, 0, 0));
    else RLog("split screen: player 1's game not found (%lu)", GetLastError());
    HMODULE exe = GetModuleHandleA(NULL);
    struct { const char* dll; const char* fn; WORD ord; void* hook; void** orig; } imp[] = {
        {"USER32.dll", "ClipCursor", 0, (void*)H_SsClipCursor, (void**)&o_SsClipCursor},
        {"USER32.dll", "SetCursorPos", 0, (void*)H_SsSetCursorPos, (void**)&o_SsSetCursorPos},
        {"USER32.dll", "SetCapture", 0, (void*)H_SsSetCapture, (void**)&o_SsSetCapture},
        {"USER32.dll", "SetForegroundWindow", 0, (void*)H_SsSetForeground, (void**)&o_SsSetForeground},
        {"USER32.dll", "SetFocus", 0, (void*)H_SsSetFocus, (void**)&o_SsSetFocus},
        {"USER32.dll", "SetActiveWindow", 0, (void*)H_SsSetActive, (void**)&o_SsSetActive},
        {"USER32.dll", "ShowWindow", 0, (void*)H_SsShowWindow, (void**)&o_SsShowWindow},
        {"USER32.dll", "CreateDialogParamW", 0, (void*)H_SsCreateDialogW, (void**)&o_SsCreateDialogW},
        {"USER32.dll", "CreateDialogParamA", 0, (void*)H_SsCreateDialogA, (void**)&o_SsCreateDialogA},
        {"USER32.dll", "SetWindowPos", 0, (void*)H_SsSetWindowPos, (void**)&o_SsSetWindowPos},
        {"USER32.dll", "CreateWindowExW", 0, (void*)H_SsCreateWindowExW, (void**)&o_SsCreateWindowExW},
        {"USER32.dll", "CreateWindowExA", 0, (void*)H_SsCreateWindowExA, (void**)&o_SsCreateWindowExA},
        {"USER32.dll", "SetWindowLongW", 0, (void*)H_SsSetWindowLongW, (void**)&o_SsSetWindowLongW},
        {"USER32.dll", "SetWindowLongA", 0, (void*)H_SsSetWindowLongA, (void**)&o_SsSetWindowLongA},
        {"USER32.dll", "MoveWindow", 0, (void*)H_SsMoveWindow, (void**)&o_SsMoveWindow},
        {"DSOUND.dll", 0, 11, (void*)H_SsDSCreate8, (void**)&o_SsDSCreate8},
        {"DINPUT8.dll", "DirectInput8Create", 0, (void*)H_SsDI8Create, (void**)&o_SsDI8Create},
        {"USER32.dll", "GetCursorPos", 0, (void*)H_SsGetCursorPos, (void**)&o_SsGetCursorPos},
        {"USER32.dll", "GetAsyncKeyState", 0, (void*)H_SsGetAsyncKeyState, (void**)&o_SsGetAsyncKeyState},
        {"USER32.dll", "GetKeyState", 0, (void*)H_SsGetKeyState, (void**)&o_SsGetKeyState},
    };
    for (auto& i : imp)
        if (!SsHookImport(exe, i.dll, i.fn, i.ord, i.hook, i.orig))
            RLog("split screen: %s %s (%u) import not found", i.dll, i.fn ? i.fn : "#", i.ord);
}

// ---------------------------------------------------------------------------- player 1's game
static bool SsWriteFile(const char* path, const std::string& text) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    fclose(f);
    return ok;
}

static bool SsReadFile(const char* path, std::string& out) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    fclose(f);
    return true;
}

static std::string SsTrim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) b--;
    return s.substr(a, b - a);
}

struct SsIniSet { const char* sec; const char* key; std::string value; bool done; };

// Enhanced SCCT's ini with some values changed (or added to their section), comments kept.
static std::string SsEditIni(const std::string& text, std::vector<SsIniSet>& sets) {
    std::vector<std::string> lines;
    size_t at = 0;
    while (at <= text.size()) {
        size_t e = text.find('\n', at);
        if (e == std::string::npos) { if (at < text.size()) lines.push_back(text.substr(at)); break; }
        lines.push_back(text.substr(at, e - at));
        at = e + 1;
    }
    const bool crlf = text.find("\r\n") != std::string::npos;
    const char* nl = crlf ? "\r\n" : "\n";
    std::string section;
    std::vector<std::pair<std::string, size_t>> heads;   // section, line index
    for (size_t i = 0; i < lines.size(); i++) {
        const std::string t = SsTrim(lines[i]);
        if (t.size() > 2 && t[0] == '[' && t.find(']') != std::string::npos) {
            section = t.substr(1, t.find(']') - 1);
            heads.push_back({section, i});
            continue;
        }
        const size_t eq = t.find('=');
        if (eq == std::string::npos || t[0] == ';' || t[0] == '/') continue;
        const std::string key = SsTrim(t.substr(0, eq));
        for (auto& s : sets)
            if (!s.done && !_stricmp(section.c_str(), s.sec) && !_stricmp(key.c_str(), s.key)) {
                lines[i] = std::string(s.key) + " = " + s.value + (crlf ? "\r" : "");
                s.done = true;
            }
    }
    std::string out;
    for (size_t i = 0; i < lines.size(); i++) {
        out += lines[i];
        out += (crlf && !lines[i].empty() && lines[i].back() == '\r') ? "\n" : nl;
        for (auto& h : heads)
            if (h.second == i)
                for (auto& s : sets)
                    if (!s.done && !_stricmp(h.first.c_str(), s.sec)) {
                        out += std::string(s.key) + " = " + s.value + nl;
                        s.done = true;
                    }
    }
    for (auto& s : sets)
        if (!s.done) {
            out += std::string(nl) + "[" + s.sec + "]" + nl + s.key + " = " + s.value + nl;
            s.done = true;
        }
    return out;
}


// Enhanced SCCT reads its ini once, when the game starts. Player 2's settings (windowed, controller
// input in the background, DirectConnect 127.0.0.1, push-to-talk voice, no UPnP) are put in it just
// before player 2's game starts and the ini is put back as it was once that game's window is up (it
// has read it by then): the file is kept meanwhile as plugins\EnhancedSCCT.ini.remaster.bak, which
// also puts it back the next time the game starts if the game ended in between. (Player 2's game shares
// the game's own ini files: it never saves them, being closed by player 1's.)
static char g_ssIni[MAX_PATH], g_ssIniBak[MAX_PATH];
static int g_ssIniSwapped;

static void SsIniPaths() {
    snprintf(g_ssIni, sizeof g_ssIni, "%splugins\\EnhancedSCCT.ini", g_ss.dir);
    snprintf(g_ssIniBak, sizeof g_ssIniBak, "%s.remaster.bak", g_ssIni);
}

static void SsRestoreIni(const char* why) {
    if (!g_ssIniBak[0]) SsIniPaths();
    if (GetFileAttributesA(g_ssIniBak) == INVALID_FILE_ATTRIBUTES) { g_ssIniSwapped = 0; return; }
    if (MoveFileExA(g_ssIniBak, g_ssIni, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        RLog("split screen: plugins\\EnhancedSCCT.ini back as it was (%s)", why);
    else RLog("split screen: plugins\\EnhancedSCCT.ini NOT put back (%lu); its copy is EnhancedSCCT.ini.remaster.bak",
              GetLastError());
    g_ssIniSwapped = 0;
}

static bool SsSwapIni() {
    SsIniPaths();
    std::string text;
    if (!SsReadFile(g_ssIni, text)) {
        RLog("split screen: plugins\\EnhancedSCCT.ini not read");
        return false;
    }
    if (!SsWriteFile(g_ssIniBak, text)) {
        RLog("split screen: plugins\\EnhancedSCCT.ini.remaster.bak not written");
        return false;
    }
    std::vector<SsIniSet> sets = {
        {"General", "SkipIntro", "1", false},
        {"Display", "DisplayMode", "2", false},
        {"Controller", "BackgroundInput", "1", false},
        {"Coop", "UPnP", "0", false},
        {"Coop", "DirectConnect", "127.0.0.1", false},
        {"VoiceChat", "PushToTalk", "1", false},
        {"Debug", "AllowMultipleInstances", "1", false},
    };
    char tmp[MAX_PATH];
    snprintf(tmp, sizeof tmp, "%s.split", g_ssIni);
    if (!SsWriteFile(tmp, SsEditIni(text, sets)) || !MoveFileExA(tmp, g_ssIni, MOVEFILE_REPLACE_EXISTING)) {
        RLog("split screen: plugins\\EnhancedSCCT.ini not set for player 2 (%lu)", GetLastError());
        DeleteFileA(tmp);
        DeleteFileA(g_ssIniBak);
        return false;
    }
    g_ssIniSwapped = 1;
    RLog("split screen: plugins\\EnhancedSCCT.ini set for player 2's game (until its window is up)");
    return true;
}

static void SsStop(BYTE* engine, const char* why);

// ---------------------------------------------------------------------------- subtitles
// Split screen: player 2's game shows none; player 1's shows them (dialog.inc, video transcripts too)
// in a window of its own over the whole screen, at the bottom middle of both halves: one line, the
// same for both players. A layered window the size of the line, on top, clicks going through.
// The present (dialog.inc) only says what to show (Ss_SubtitleShow / Hide); the window is made and
// changed in player 1's engine tick (SsSubtitleTick): window calls inside the present froze the game.
static HWND g_ssSub;
static unsigned g_ssSubVer;          // shown (the window's)
static POINT g_ssSubAt;
static DWORD g_ssSubTopAt;
static CRITICAL_SECTION g_ssSubLock;
static struct {
    int show;
    std::vector<unsigned> px;        // ARGB, premultiplied when shown
    int w, h;
    unsigned ver;
    POINT at;
} g_ssSubWant;                       // (g_ssSubLock)

static void SsSubLockInit() {
    static bool done;
    if (!done) { InitializeCriticalSection(&g_ssSubLock); done = true; }
}

static int Ss_IsChild() { return g_ss.child; }
// A co-op game (first_person.inc: first person never in one; co-op is lockstep, both games simulate
// both players from their inputs, and first person changes this game's player only: a desync): in a
// session (+B0h: 1 host, 2 joined) or in a mission played online (+A4h / +A8h: bOnline, bMultiplayer).
static int Ss_InCoop() {
    BYTE* engine = SsEngine();
    if (!engine) return 0;
    const int role = SsAt<int>(engine, 0xB0);
    return role == 1 || role == 2 || (SsAt<int>(engine, 0xA4) && SsAt<int>(engine, 0xA8));
}
// Split screen running, or any co-op session (screenshot.inc: no screenshot mode then: it stops this
// game's co-op ticks and breaks the session): the engine's network role (+B0h: 1 host, 2 joined).
static int Ss_Running() {
    if (g_ss.child || g_ss.active) return 1;
    BYTE* engine = SsEngine();
    return engine && SsAt<int>(engine, 0xB0) != 0;
}

static int Ss_SubtitleArea(RECT* area) {
    if (g_ss.child || !g_ss.active || !g_ss.layoutOn) return 0;
    if (g_ss.area.right <= g_ss.area.left || g_ss.area.bottom <= g_ss.area.top) return 0;
    *area = g_ss.area;
    return 1;
}

static void Ss_SubtitleHide() {
    if (g_ss.child || !g_ssSubWant.show) return;
    SsSubLockInit();
    EnterCriticalSection(&g_ssSubLock);
    g_ssSubWant.show = 0;
    LeaveCriticalSection(&g_ssSubLock);
}

static void Ss_SubtitleShow(const RECT& area, const unsigned* px, int w, int h, unsigned ver, int pad) {
    if (!px || w <= 0 || h <= 0) { Ss_SubtitleHide(); return; }
    SsSubLockInit();
    const POINT at = {area.left + ((area.right - area.left) - w) / 2, area.bottom - pad - h};
    EnterCriticalSection(&g_ssSubLock);
    if (g_ssSubWant.ver != ver || g_ssSubWant.px.empty() || g_ssSubWant.w != w || g_ssSubWant.h != h) {
        g_ssSubWant.px.resize((size_t)w * h);
        for (int i = 0; i < w * h; i++) {   // (premultiplied, as layered windows take them)
            const unsigned c = px[i], a = c >> 24;
            const unsigned r = ((c >> 16) & 255) * a / 255, g = ((c >> 8) & 255) * a / 255, b = (c & 255) * a / 255;
            g_ssSubWant.px[i] = (a << 24) | (r << 16) | (g << 8) | b;
        }
        g_ssSubWant.w = w;
        g_ssSubWant.h = h;
        g_ssSubWant.ver = ver;
    }
    g_ssSubWant.at = at;
    g_ssSubWant.show = 1;
    LeaveCriticalSection(&g_ssSubLock);
}

static void SsSubtitleWindowHide() {
    if (g_ssSub && IsWindowVisible(g_ssSub)) ShowWindow(g_ssSub, SW_HIDE);
}

// Player 1's engine tick (and the end of split screen: gone).
static void SsSubtitleTick(bool end) {
    if (end) {
        if (g_ssSub) { DestroyWindow(g_ssSub); g_ssSub = 0; }
        SsSubLockInit();
        EnterCriticalSection(&g_ssSubLock);
        g_ssSubWant.show = 0;
        LeaveCriticalSection(&g_ssSubLock);
        return;
    }
    if (!g_ssSubWant.show) { SsSubtitleWindowHide(); return; }
    {   // another program in front (alt-tab): not over it
        HWND fg = GetForegroundWindow();
        if (fg && fg != g_ss.hwnd && !(g_ss.sh && fg == (HWND)(UINT_PTR)g_ss.sh->hwnd[1])) {
            SsSubtitleWindowHide();
            return;
        }
    }
    HINSTANCE hi = GetModuleHandleW(0);
    if (!g_ssSub) {
        static bool reg;
        if (!reg) {
            WNDCLASSW wc = {};
            wc.lpfnWndProc = DefWindowProcW;
            wc.hInstance = hi;
            wc.lpszClassName = L"SCCTRemasterSplitSubtitles";
            reg = RegisterClassW(&wc) != 0;
        }
        g_ssSub = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE |
                                      WS_EX_TOOLWINDOW,
                                  L"SCCTRemasterSplitSubtitles", L"", WS_POPUP, 0, 0, 1, 1, 0, 0, hi, 0);
        if (!g_ssSub) {
            static int s_logged;
            if (!s_logged++) RLog("split screen: subtitles' window not made (%lu)", GetLastError());
            return;
        }
        g_ssSubVer = g_ssSubWant.ver - 1;
        RLog("split screen: subtitles over the whole screen (%ldx%ld), player 1's game", g_ss.area.right - g_ss.area.left,
             g_ss.area.bottom - g_ss.area.top);
    }
    const DWORD now = GetTickCount();
    EnterCriticalSection(&g_ssSubLock);
    const int w = g_ssSubWant.w, h = g_ssSubWant.h;
    const POINT at = g_ssSubWant.at;
    const bool change = g_ssSubWant.ver != g_ssSubVer || at.x != g_ssSubAt.x || at.y != g_ssSubAt.y;
    if (change && w > 0 && h > 0 && g_ssSubWant.px.size() >= (size_t)w * h) {
        HDC screen = GetDC(0);
        HDC dc = CreateCompatibleDC(screen);
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof bi.bmiHeader;
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = 0;
        HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, 0, 0) : 0;
        if (bmp && bits) memcpy(bits, g_ssSubWant.px.data(), (size_t)w * h * 4);
        g_ssSubVer = g_ssSubWant.ver;
        LeaveCriticalSection(&g_ssSubLock);
        if (bmp && bits) {
            HGDIOBJ old = SelectObject(dc, bmp);
            POINT src = {0, 0}, dst = at;
            SIZE sz = {w, h};
            BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            UpdateLayeredWindow(g_ssSub, screen, &dst, &sz, dc, &src, 0, &bf, ULW_ALPHA);
            SelectObject(dc, old);
        }
        if (bmp) DeleteObject(bmp);
        if (dc) DeleteDC(dc);
        ReleaseDC(0, screen);
        g_ssSubAt = at;
        g_ssSubTopAt = 0;
    } else {
        LeaveCriticalSection(&g_ssSubLock);
    }
    if (!IsWindowVisible(g_ssSub)) {
        ShowWindow(g_ssSub, SW_SHOWNA);
        g_ssSubTopAt = 0;
    }
    // over both games' windows (both topmost; player 2's put on top by its own game, when that one
    // gets to it): put over them again as soon as either is above them (looked at every tick), and
    // every 500 ms
    bool under = false;
    {
        const HWND p2 = g_ss.sh ? (HWND)(UINT_PTR)g_ss.sh->hwnd[1] : 0;
        HWND w = GetWindow(g_ssSub, GW_HWNDPREV);
        for (int n = 0; w && n < 64 && !under; n++, w = GetWindow(w, GW_HWNDPREV))
            under = w == g_ss.hwnd || (p2 && w == p2);
    }
    if (under || !g_ssSubTopAt || (int)(now - g_ssSubTopAt) > 500) {
        SetWindowPos(g_ssSub, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        g_ssSubTopAt = now ? now : 1;
    }
}

// ---------------------------------------------------------------------------- player 2's half, waiting
// Until player 2's game shows its first frames, its half is black with "Coop window is starting." /
// "Please wait..." in the Echelon comms box's font. A window of player 1's game, never active.
static HWND g_ssWait;
static HFONT g_ssWaitFont[2];

static const wchar_t* SsWaitText(int line) {
    const wchar_t* t = LoKeyText(line ? "SplitWait" : "SplitStarting");
    if (!t || !t[0]) t = line ? L"Please wait..." : L"Coop window is starting.";
    return t;
}

// Tahoma, as the Echelon comms box (MakeOverlayFont): the first line bold.
static void SsWaitFonts(int h) {
    for (int i = 0; i < 2; i++) {
        if (g_ssWaitFont[i]) DeleteObject(g_ssWaitFont[i]);
        g_ssWaitFont[i] = CreateFontW(-(i ? h * 3 / 4 : h), 0, 0, 0, i ? FW_NORMAL : FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
                                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                      DEFAULT_PITCH | FF_DONTCARE, L"Tahoma");
    }
}

static LRESULT CALLBACK SsWaitProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        RECT r;
        GetClientRect(w, &r);
        FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
        const wchar_t* t1 = SsWaitText(0);
        const wchar_t* t2 = SsWaitText(1);
        SetBkMode(dc, TRANSPARENT);
        SIZE s1 = {}, s2 = {};
        HGDIOBJ old = SelectObject(dc, g_ssWaitFont[0]);
        GetTextExtentPoint32W(dc, t1, (int)wcslen(t1), &s1);
        SelectObject(dc, g_ssWaitFont[1]);
        GetTextExtentPoint32W(dc, t2, (int)wcslen(t2), &s2);
        const int gap = s1.cy / 2, top = (r.bottom - (s1.cy + gap + s2.cy)) / 2;
        SelectObject(dc, g_ssWaitFont[0]);
        SetTextColor(dc, RGB(232, 236, 228));
        TextOutW(dc, (r.right - s1.cx) / 2, top, t1, (int)wcslen(t1));
        SelectObject(dc, g_ssWaitFont[1]);
        SetTextColor(dc, RGB(170, 190, 160));
        TextOutW(dc, (r.right - s2.cx) / 2, top + s1.cy + gap, t2, (int)wcslen(t2));
        SelectObject(dc, old);
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static void SsWaitShow(const RECT& r) {
    static bool reg;
    HINSTANCE hi = GetModuleHandleW(0);
    if (!reg) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = SsWaitProc;
        wc.hInstance = hi;
        wc.hCursor = LoadCursorW(0, (LPCWSTR)IDC_ARROW);
        wc.lpszClassName = L"SCCTRemasterSplitWait";
        reg = RegisterClassW(&wc) != 0;
    }
    if (!reg || g_ssWait) return;
    const int w = r.right - r.left, h = r.bottom - r.top;
    SsWaitFonts((w < h ? w : h) / 18);
    // (on top of everything, player 2's window too, until that one shows its first frames: SsWaitTop)
    g_ssWait = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"SCCTRemasterSplitWait", L"",
                               WS_POPUP, r.left, r.top, w, h, 0, 0, hi, 0);
    if (!g_ssWait) { RLog("split screen: placeholder not made (%lu)", GetLastError()); return; }
    ShowWindow(g_ssWait, SW_SHOWNOACTIVATE);
    UpdateWindow(g_ssWait);
}

// The split ending: a black backdrop over the whole screen, under player 1's window, from player 2's
// game closing till player 1's window has been back (fullscreen) SS_BLACK_MS: the desktop not seen
// meanwhile.
static const DWORD SS_BLACK_MS = 1500;
static HWND g_ssBlack;
static DWORD g_ssBlackAt;   // when player 1's window was put back (0: not yet)

static void SsBlackShow(HWND p1) {
    static bool reg;
    HINSTANCE hi = GetModuleHandleW(0);
    if (!reg) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = hi;
        wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        wc.lpszClassName = L"SCCTRemasterSplitBlack";
        reg = RegisterClassW(&wc) != 0;
    }
    const RECT& r = g_ss.area;
    if (!reg || g_ssBlack || r.right <= r.left || r.bottom <= r.top) return;
    g_ssBlack = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"SCCTRemasterSplitBlack", L"",
                                WS_POPUP, r.left, r.top, r.right - r.left, r.bottom - r.top, 0, 0, hi, 0);
    if (!g_ssBlack) return;
    g_ssBlackAt = 0;
    SetWindowPos(g_ssBlack, p1 ? p1 : HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    UpdateWindow(g_ssBlack);
}

// Every tick of player 1's game: the backdrop gone SS_BLACK_MS after its window was put back.
static void SsBlackTick() {
    if (g_ssBlack && g_ssBlackAt && (int)(GetTickCount() - g_ssBlackAt) > (int)SS_BLACK_MS) {
        DestroyWindow(g_ssBlack);
        g_ssBlack = 0;
    }
}

// Player 1's engine tick: the placeholder kept over player 2's window (made topmost by its game) and
// its splash, except while player 2's game makes its device (its window in front then).
static void SsWaitTop() {
    static DWORD s_at;
    const DWORD now = GetTickCount();
    if (!g_ssWait || (g_ss.sh && g_ss.sh->p2Front) || (s_at && (int)(now - s_at) < 250)) return;
    s_at = now;
    SetWindowPos(g_ssWait, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

// Behind player 1's window, over the whole screen: black from the moment the split starts (player 1's
// window leaving fullscreen) until player 2's game shows its window, so the desktop never shows.
static HWND g_ssBack;

static void SsBackShow(const RECT& area, HWND p1) {
    static bool reg;
    HINSTANCE hi = GetModuleHandleW(0);
    if (!reg) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = hi;
        wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        wc.lpszClassName = L"SCCTRemasterSplitBack";
        reg = RegisterClassW(&wc) != 0;
    }
    if (!reg || g_ssBack) return;
    g_ssBack = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"SCCTRemasterSplitBack", L"", WS_POPUP, area.left,
                               area.top, area.right - area.left, area.bottom - area.top, 0, 0, hi, 0);
    if (!g_ssBack) return;
    SetWindowPos(g_ssBack, p1, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void SsWaitHide() {
    if (g_ssBack) { DestroyWindow(g_ssBack); g_ssBack = 0; }
    if (!g_ssWait) return;
    DestroyWindow(g_ssWait);
    g_ssWait = 0;
    for (HFONT& f : g_ssWaitFont)
        if (f) { DeleteObject(f); f = 0; }
}

static bool SsStart(BYTE* engine) {
    BYTE *client, *rd;
    HWND hwnd;
    BYTE* vp = SsViewport(engine, &client, &rd, &hwnd);
    if (!vp || !rd || !hwnd || !client) { RLog("split screen: no game window; not started"); return false; }
    RECT area;
    if (!SsDesktopArea(hwnd, &area)) { RLog("split screen: no monitor; not started"); return false; }
    g_ss.area = area;
    const int layout = g_cfg.splitLayout;
    const LONG W = area.right - area.left, H = area.bottom - area.top;
    RECT p1, p2;
    if (layout == 2) {
        const LONG half = (H / 2) & ~1L;
        SetRect(&p1, area.left, area.top, area.right, area.top + half);
        SetRect(&p2, area.left, area.top + half, area.right, area.bottom);
    } else {
        const LONG half = (W / 2) & ~1L;
        SetRect(&p1, area.left, area.top, area.left + half, area.bottom);
        SetRect(&p2, area.left + half, area.top, area.right, area.bottom);
    }

    char name[64];
    snprintf(name, sizeof name, "Local\\SCCTRemasterSplit%lu", GetCurrentProcessId());
    if (!g_ss.map) {
        g_ss.map = CreateFileMappingA(INVALID_HANDLE_VALUE, 0, PAGE_READWRITE, 0, sizeof(SsShared), name);
        g_ss.sh = g_ss.map ? (SsShared*)MapViewOfFile(g_ss.map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SsShared)) : 0;
    }
    if (g_ss.sh) {
        memset((void*)g_ss.sh, 0, sizeof(SsShared));
        g_ss.sh->magic = SS_MAGIC;
        g_ss.sh->hwnd[0] = (DWORD)hwnd;
    }

    // player 1's window as it is now
    g_ss.savedStyle = GetWindowLongW(hwnd, GWL_STYLE);
    g_ss.savedExStyle = GetWindowLongW(hwnd, GWL_EXSTYLE);
    GetWindowRect(hwnd, &g_ss.savedRect);
    for (int i = 0; i < 4; i++) g_ss.savedSizes[i] = SsAt<int>(client, 0x50 + 4 * i);
    g_ss.savedMode = (SsAt<DWORD>(vp, 0x204) & 1) ? 0 : (g_ss.savedStyle & WS_POPUP) ? 1 : 2;

    char exe[MAX_PATH];
    GetModuleFileNameA(NULL, exe, MAX_PATH);
    char cmd[1024];
    snprintf(cmd, sizeof cmd,
             "\"%s\" -escctjoin=127.0.0.1 -windowed -res=%ldx%ld -remastersplit=%ld,%ld,%ld,%ld,%lu,%lu,%d",
             exe, p2.right - p2.left, p2.bottom - p2.top, p2.left, p2.top, p2.right - p2.left, p2.bottom - p2.top,
             GetCurrentProcessId(), (unsigned long)(UINT_PTR)hwnd, layout);

    // player 1's half
    g_ss.rect = p1;
    g_ss.hwnd = hwnd;
    if (!SsHookSetRes(rd)) { RLog("split screen: SetRes not hooked; not started"); return false; }
    SsBackShow(area, hwnd);
    g_ss.layoutOn = 1;
    g_ss.windowFixes = 0;
    g_ss.lastWindowFix = 0;
    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    // From fullscreen the device is made again, not reset (Enhanced SCCT's DeviceReset resets it in
    // place): a reset device keeps the monitor exclusive, and player 2's then can't be made
    // (D3DERR_DEVICELOST). SetRes's choice (je on GIsEditor, nop'ed by Enhanced SCCT) is put back for it.
    BYTE* gate = (BYTE*)VA(SS_SETRES_GATE);
    const BYTE gateHead[8] = {0x39, 0x1D, 0, 0, 0, 0, 0x8B, 0xCE};
    const bool nopped = g_ss.savedMode == 0 && !memcmp(gate, gateHead, 2) && !memcmp(gate + 6, gateHead + 6, 2) &&
                        gate[8] == 0x90 && gate[9] == 0x90;
    if (nopped) { const BYTE je[2] = {0x74, 0x0E}; WriteMem((DWORD)(gate + 8), je, 2); }
    H_SsSetRes(rd, vp, p1.right - p1.left, p1.bottom - p1.top, 0, 0);
    if (nopped) {
        const BYTE nop[2] = {0x90, 0x90};
        WriteMem((DWORD)(gate + 8), nop, 2);
        RLog("split screen: player 1's device made again for the window (not reset: the monitor is no longer exclusive)");
    }
    if (SsAt<int>(vp, 0x210)) ((SsCaptureFn)(*(DWORD**)vp)[SS_CAPTURE_SLOT])(vp, 1, 1, 1);
    if (SsAt<int>(vp, 0x218) != -1) {   // (the cursor put back in player 1's half when the game lets it go)
        SsAt<int>(vp, 0x218) = (p1.left + p1.right) / 2;
        SsAt<int>(vp, 0x21C) = (p1.top + p1.bottom) / 2;
    }
    BYTE* joy = SsAt<BYTE*>(client, 0xD4);
    g_ss.joySaved = 0;
    if (joy && !((DWORD)joy & 3) && ReadableMem(joy, 0x2C)) {
        g_ss.savedJoy = SsAt<int>(joy, 0x28);
        g_ss.joySaved = 1;
        SsAt<int>(joy, 0x28) = 0;
    }

    // Enhanced SCCT's Steam join (-escctjoin) needs Steam to know the game (the game started outside Steam)
    char appId[32];
    if (!GetEnvironmentVariableA("SteamAppId", appId, sizeof appId)) {
        SetEnvironmentVariableA("SteamAppId", "13570");
        SetEnvironmentVariableA("SteamGameId", "13570");
    }
    if (!SsSwapIni()) {
        g_ss.active = 1;   // (SsStop puts the window back)
        SsStop(engine, "Enhanced SCCT's ini could not be set for player 2");
        return false;
    }
    STARTUPINFOA si = {};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWNOACTIVATE;
    PROCESS_INFORMATION pi = {};
    RLog("split screen: starting player 2's game: %s", cmd);
    if (!CreateProcessA(0, cmd, 0, 0, FALSE, 0, 0, g_ss.dir, &si, &pi)) {
        RLog("split screen: player 2's game NOT started (%lu)", GetLastError());
        SsRestoreIni("player 2's game not started");
        g_ss.active = 1;   // (SsStop puts the window back)
        SsStop(engine, "player 2's game did not start");
        return false;
    }
    CloseHandle(pi.hThread);
    g_ss.proc = pi.hProcess;
    g_ss.pid = pi.dwProcessId;
    g_ss.active = 1;
    SsWaitShow(p2);
    if (!SsMarkFullscreen(hwnd, true))
        RLog("split screen: player 1's window not marked fullscreen for the taskbar (it may show over the halves)");
    g_ss.startedAt = GetTickCount();
    g_ss.endSeenAt = 0;
    g_ss.fgFixes = 0;
    SsInstallAudio();
    g_ss.audio = g_ss.sh != 0;
    RLog("split screen: started (%s): player 1 %ldx%ld at %ld,%ld, player 2 %ldx%ld at %ld,%ld (process %lu); player 1's window was %s",
         layout == 2 ? "horizontal" : "vertical", p1.right - p1.left, p1.bottom - p1.top, p1.left, p1.top,
         p2.right - p2.left, p2.bottom - p2.top, p2.left, p2.top, pi.dwProcessId,
         g_ss.savedMode == 0 ? "fullscreen" : g_ss.savedMode == 1 ? "borderless" : "windowed");
    return true;
}

static void SsStop(BYTE* engine, const char* why) {
    if (!g_ss.active) return;
    g_ss.active = 0;
    SsBlackShow(g_ss.hwnd && IsWindow(g_ss.hwnd) ? g_ss.hwnd : 0);
    if (g_ss.hwnd && IsWindow(g_ss.hwnd)) SsMarkFullscreen(g_ss.hwnd, false);
    SsWaitHide();
    SsSubtitleTick(true);
    if (g_ss.clipped) { ClipCursor(0); g_ss.clipped = 0; }
    if (g_ssIniSwapped) SsRestoreIni("split screen ended");
    g_ss.audio = 0;
    SsClearMuted();
    SsSharedClear();
    if (g_ss.sh) g_ss.sh->quit = 1;
    if (g_ss.proc) {
        if (WaitForSingleObject(g_ss.proc, 2000) == WAIT_TIMEOUT) TerminateProcess(g_ss.proc, 0);
        CloseHandle(g_ss.proc);
        g_ss.proc = 0;
    }
    g_ss.layoutOn = 0;
    BYTE *client, *rd;
    HWND hwnd;
    BYTE* vp = SsViewport(engine, &client, &rd, &hwnd);
    SsSetResFn setRes = g_ss.setResOrig;
    SsUnhookSetRes();
    if (vp && rd && hwnd) {
        SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (!setRes) setRes = (SsSetResFn)(*(DWORD**)rd)[SS_SETRES_SLOT];
        int r;
        if (g_ss.savedMode == 0) r = setRes(rd, vp, g_ss.savedSizes[2], g_ss.savedSizes[3], 1, 0);
        else if (g_ss.savedMode == 1) r = setRes(rd, vp, g_ss.savedSizes[2], g_ss.savedSizes[3], 0, 0);
        else {
            SetWindowLongW(hwnd, GWL_STYLE, g_ss.savedStyle);
            r = setRes(rd, vp, g_ss.savedSizes[0], g_ss.savedSizes[1], 0, 0);
            SetWindowPos(hwnd, HWND_NOTOPMOST, g_ss.savedRect.left, g_ss.savedRect.top, 0, 0,
                         SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
        if (client) for (int i = 0; i < 4; i++) SsAt<int>(client, 0x50 + 4 * i) = g_ss.savedSizes[i];
        if (SsAt<int>(vp, 0x210)) ((SsCaptureFn)(*(DWORD**)vp)[SS_CAPTURE_SLOT])(vp, 1, 1, 1);
        RLog("split screen: player 1's window back to %s (%d)",
             g_ss.savedMode == 0 ? "fullscreen" : g_ss.savedMode == 1 ? "borderless" : "windowed", r);
    }
    if (client && g_ss.joySaved) {
        BYTE* joy = SsAt<BYTE*>(client, 0xD4);
        if (joy && !((DWORD)joy & 3) && ReadableMem(joy, 0x2C)) SsAt<int>(joy, 0x28) = g_ss.savedJoy;
        g_ss.joySaved = 0;
    }
    g_ss.createShown = 1;   // (backing out of the lobby goes back to Create Game, without its Show)
    g_ssBlackAt = GetTickCount() | 1;
    RLog("split screen: ended (%s)", why);
}

// Both halves over the taskbar: a window not covering the whole monitor does not hide it, so player
// 1's window is marked fullscreen for the taskbar (SsMarkFullscreen, at the start: the taskbar goes
// under the game while that window is in front). Player 2's is not (never active: marked too, player
// 1's window lost the front again and again). Both windows are topmost and put on top of the topmost
// ones: player 2's once its window is up (the placeholder gone, its device made), both again each
// time one of the games comes back in front from another program; not over and over (player 2's
// posted change came over the subtitles each time: their half over it blinked).
// Player 2's window belongs to the other game: a plain SetWindowPos on it waits until that game's
// window thread takes the change, and player 2's game does not read its messages while it waits for
// player 1's (loading a map, co-op ready): both games stopped. Its change is posted instead
// (SWP_ASYNCWINDOWPOS).
static void SsOverTaskbar(HWND hwnd, HWND fg) {
    static bool s_ours;      // one of the games in front at the last look
    static HWND s_p2Done;    // player 2's window put on top
    if (!hwnd) return;
    HWND p2 = g_ss.sh ? (HWND)(UINT_PTR)g_ss.sh->hwnd[1] : 0;
    if (fg != hwnd && (!p2 || fg != p2)) {   // (another program in front: left alone)
        s_ours = false;
        return;
    }
    const bool back = !s_ours;
    s_ours = true;
    const UINT f = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    bool did = false;
    if (p2 && IsWindow(p2) && !g_ssWait && !(g_ss.sh && g_ss.sh->p2Front) && (back || s_p2Done != p2)) {
        SetWindowPos(p2, HWND_TOPMOST, 0, 0, 0, 0, f | SWP_ASYNCWINDOWPOS);
        s_p2Done = p2;
        did = true;
    }
    if (back) {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, f);
        did = true;
    }
    if (did) g_ssSubTopAt = 0;   // (the subtitles over them again)
}

// Player 1's mouse kept in its window (half of the screen) while that window is in front (the client
// area in screen coordinates; 0: not in front).
static void SsClipMouse(const RECT* c) {
    if (!c) {
        if (g_ss.clipped) { ClipCursor(0); g_ss.clipped = 0; }
        return;
    }
    RECT now;
    if (g_ss.clipped && GetClipCursor(&now) && EqualRect(&now, c)) return;
    if (!ClipCursor(c)) return;
    if (!g_ss.clipped)
        RLog("split screen: mouse kept in player 1's window (%ld,%ld %ldx%ld)", c->left, c->top, c->right - c->left, c->bottom - c->top);
    g_ss.clipped = 1;
}

// Player 1's mouse kept off other programs' windows over its half (an always-on-top one over the
// middle of the screen: a Chromium program's, Chrome_WidgetWin_1). The game's capture holds the mouse
// only while the cursor is over its window (SetCapture: over another thread's window, only with a
// button pressed over ours first): over that window the cursor is that one's (shown) and a click goes
// to it. So, with another program's window under the middle of the half (where the game and Enhanced
// SCCT put the cursor), the mouse is kept in a part of the half where the game's window is the one
// under it (the closest to the middle, looked for on a grid; a square SS_SAFE_DIV of the half): the
// game reads the mouse from the raw mouse there, so where the cursor stands does not matter. Looked
// at again every SS_SAFE_MS; no such part: the whole half (and player 1's window put on top again).
static const DWORD SS_SAFE_MS = 250;
static const int SS_SAFE_DIV = 8;

static bool SsOursAt(HWND hwnd, int x, int y) {
    const POINT p = {x, y};
    HWND w = WindowFromPoint(p);
    return w && GetAncestor(w, GA_ROOT) == hwnd;
}

static const RECT* SsSafeClip(HWND hwnd, const RECT* c, DWORD now) {
    static DWORD s_at;
    static RECT s_rect, s_for;
    static bool s_part;
    static int s_logged;
    if (!c) { s_at = 0; s_part = false; return 0; }
    if (s_at && (int)(now - s_at) < (int)SS_SAFE_MS && EqualRect(&s_for, c)) return s_part ? &s_rect : c;
    s_at = now;
    s_for = *c;
    const int w = c->right - c->left, h = c->bottom - c->top, cx = c->left + w / 2, cy = c->top + h / 2;
    const bool was = s_part;
    s_part = false;
    if (w <= 0 || h <= 0 || SsOursAt(hwnd, cx, cy)) return c;
    // the closest grid point (16 x 16) whose square is all the game's (its corners and middle)
    const int sw = std::max(w / SS_SAFE_DIV, 16), sh = std::max(h / SS_SAFE_DIV, 16);
    long best = -1;
    RECT pick = {};
    for (int j = 0; j < 16; j++)
        for (int i = 0; i < 16; i++) {
            const int x = c->left + sw / 2 + (w - sw) * i / 15, y = c->top + sh / 2 + (h - sh) * j / 15;
            const long d = (long)(x - cx) * (x - cx) + (long)(y - cy) * (y - cy);
            if (best >= 0 && d >= best) continue;
            const RECT r = {x - sw / 2, y - sh / 2, x - sw / 2 + sw, y - sh / 2 + sh};
            if (!SsOursAt(hwnd, x, y) || !SsOursAt(hwnd, r.left, r.top) || !SsOursAt(hwnd, r.right - 1, r.top) ||
                !SsOursAt(hwnd, r.left, r.bottom - 1) || !SsOursAt(hwnd, r.right - 1, r.bottom - 1))
                continue;
            best = d;
            pick = r;
        }
    if (best < 0) {   // (covered all over: player 1's window on top again, the whole half)
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        g_ssSubTopAt = 0;
        return c;
    }
    s_rect = pick;
    s_part = true;
    if (!was && s_logged < 4) {
        s_logged++;
        const POINT mid = {cx, cy};
        HWND o = WindowFromPoint(mid);
        char cls[64] = "";
        if (o) GetClassNameA(GetAncestor(o, GA_ROOT), cls, sizeof cls);
        RLog("split screen: another program's window (%s) over the middle of player 1's half: the mouse kept at "
             "%ld,%ld %ldx%ld", cls, pick.left, pick.top, pick.right - pick.left, pick.bottom - pick.top);
    }
    return &s_rect;
}

// The game's mouse capture kept while the game has it (SetMouseCapture, viewport slot 59: SetCapture
// on its window, the cursor hidden (ShowCursor till below 0), clipped; +210h set, +218h the cursor's
// place before; with +218h set, a capture again skips SetCapture and the hiding).
// Whether the Windows cursor shows goes by the cursor count of the thread the mouse was last handed
// to (ShowCursor counts for its own thread only), and Windows hands the mouse to a thread with its
// legacy mouse messages. Enhanced SCCT's raw mouse (while the game has the mouse, and always in
// fullscreen in front) turns them off (RIDEV_NOLEGACY): the mouse stays with the thread that had it
// before (at the game's start the desktop's or the launcher's), whose cursor shows over the game
// whatever the game does.
// So, the window in front with the game holding the mouse and the Windows cursor showing over it:
// the window's capture taken back if lost, the game thread's count below 0, and the mouse handed to
// the game's thread (SsHandMouse: the raw mouse registered for SS_LEGACY_MS with legacy messages, the
// mouse moved a pixel and back (a move of 0 is dropped: nothing handed), whose legacy messages go to
// the game's window; the registration put back as it was after, unless changed meanwhile). With no
// raw mouse to hand it through, the game's capture is let go and taken again from the second try. A
// cursor that no try hides (another program showing it on purpose: an overlay) is left alone after
// FIXES_MAX tries in a row, till it is gone.
static const DWORD SS_LEGACY_MS = 100;
static struct {
    DWORD fixAt, hiddenAt;
    int fixes, leftAlone, logged;
    RAWINPUTDEVICE raw;      // the raw mouse's registration while it has the legacy messages
    DWORD rawAt;             // (0: not)
} g_ssHold;

static bool SsCursorShowsIn(const RECT* c) {
    CURSORINFO ci = {sizeof ci};
    return GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING) && PtInRect(c, ci.ptScreenPos);
}

// The process's raw mouse registration (usage page 1, usage 2), if any.
static bool SsRawMouse(RAWINPUTDEVICE* out) {
    RAWINPUTDEVICE list[16];
    UINT n = 16;
    const UINT got = GetRegisteredRawInputDevices(list, &n, sizeof(RAWINPUTDEVICE));
    if (got == (UINT)-1) return false;
    for (UINT i = 0; i < got; i++)
        if (list[i].usUsagePage == 1 && list[i].usUsage == 2) { *out = list[i]; return true; }
    return false;
}

// The raw mouse's registration put back once SS_LEGACY_MS is over (every tick).
static void SsLegacyBack(DWORD now) {
    if (!g_ssHold.rawAt || (int)(now - g_ssHold.rawAt) < (int)SS_LEGACY_MS) return;
    g_ssHold.rawAt = 0;
    RAWINPUTDEVICE cur;
    if (!SsRawMouse(&cur) || cur.hwndTarget != g_ssHold.raw.hwndTarget ||
        cur.dwFlags != (g_ssHold.raw.dwFlags & ~(DWORD)RIDEV_NOLEGACY))
        return;   // (changed meanwhile: left as it is)
    RegisterRawInputDevices(&g_ssHold.raw, 1, sizeof(RAWINPUTDEVICE));
}

// The mouse handed to the game's thread: true when done (a raw mouse without legacy messages).
static bool SsHandMouse(DWORD now) {
    RAWINPUTDEVICE cur;
    if (!SsRawMouse(&cur) || !(cur.dwFlags & RIDEV_NOLEGACY)) return false;
    RAWINPUTDEVICE lent = cur;
    lent.dwFlags &= ~(DWORD)RIDEV_NOLEGACY;
    if (!RegisterRawInputDevices(&lent, 1, sizeof(RAWINPUTDEVICE))) return false;
    g_ssHold.raw = cur;
    g_ssHold.rawAt = now | 1;
    INPUT in[2] = {};
    for (int i = 0; i < 2; i++) {   // (a pixel and back: the raw mouse's deltas add to 0)
        in[i].type = INPUT_MOUSE;
        in[i].mi.dx = i ? -1 : 1;
        in[i].mi.dwFlags = MOUSEEVENTF_MOVE | 0x2000;   // MOUSEEVENTF_MOVE_NOCOALESCE
    }
    SendInput(2, in, sizeof(INPUT));
    return true;
}

// Every tick the game does not hold the mouse in front (the raw mouse's registration still put back).
static void SsHoldReset() {
    g_ssHold.fixes = 0;
    g_ssHold.leftAlone = 0;
    g_ssHold.fixAt = 0;
    SsLegacyBack(GetTickCount());
}

static void SsHoldCapture(BYTE* vp, HWND hwnd, const RECT* c, DWORD now, const char* who) {
    enum { FIXES_MAX = 20 };
    SsLegacyBack(now);
    if (!SsCursorShowsIn(c)) {
        if (g_ssHold.fixes && !g_ssHold.hiddenAt && g_ssHold.logged < 8) {
            g_ssHold.logged++;
            RLog("mouse: %s: the Windows cursor showed over the game while it had the mouse; hidden (%d %s)", who,
                 g_ssHold.fixes, g_ssHold.fixes == 1 ? "try" : "tries");
        }
        if (!g_ssHold.hiddenAt) g_ssHold.hiddenAt = now | 1;
        if (!g_ssHold.leftAlone || (int)(now - g_ssHold.hiddenAt) > 1000) { g_ssHold.fixes = 0; g_ssHold.leftAlone = 0; }
        return;
    }
    g_ssHold.hiddenAt = 0;
    if (g_ssHold.leftAlone || g_ssHold.rawAt || (g_ssHold.fixAt && (int)(now - g_ssHold.fixAt) < 150)) return;
    g_ssHold.fixAt = now;
    if (++g_ssHold.fixes > FIXES_MAX) {
        g_ssHold.leftAlone = 1;
        if (g_ssHold.logged < 8) {
            g_ssHold.logged++;
            RLog("mouse: %s: the Windows cursor keeps showing over the game; left to it (another program's)", who);
        }
        return;
    }
    if (GetCapture() != hwnd) SetCapture(hwnd);
    int level = ShowCursor(FALSE);
    for (int n = 0; level >= 0 && n < 64; n++) level = ShowCursor(FALSE);
    if (level < -1) ShowCursor(TRUE);   // (kept at -1, as the game's capture leaves it)
    if (!SsHandMouse(now) && g_ssHold.fixes > 1) {
        if (GetFocus() != hwnd) SetFocus(hwnd);
        ((SsCaptureFn)(*(DWORD**)vp)[SS_CAPTURE_SLOT])(vp, 0, 0, 0);
        ((SsCaptureFn)(*(DWORD**)vp)[SS_CAPTURE_SLOT])(vp, 1, 1, 0);
    }
}

// Player 1's mouse while its window is in front: the game's own capture (as a click in its window
// takes it: the Windows cursor hidden, the mouse clipped and read by the game).
//  - Taken when it is not (it is let go whenever another window comes in front: player 2's while it
//    starts, its device made), at most every 250 ms.
//  - The cursor place the game keeps to put the cursor back when it lets go (the place at its capture)
//    kept inside player 1's window: taken in fullscreen it was the middle of the screen, which is
//    player 2's half now; let go there, the Windows cursor showed over player 2's window beside the
//    game's own, and it jumped between the two middles at each capture.
//  - Kept while the game has it (SsHoldCapture).
static void SsKeepCapture(BYTE* vp, HWND hwnd, const RECT* c, DWORD now) {
    static DWORD s_triedAt;
    if (!vp) return;
    int& savedX = SsAt<int>(vp, 0x218);
    int& savedY = SsAt<int>(vp, 0x21C);
    if (savedX != -1 && g_ss.rect.right > g_ss.rect.left) {
        const RECT& r = c ? *c : g_ss.rect;
        const POINT pt = {savedX, savedY};
        if (!PtInRect(&r, pt)) { savedX = (r.left + r.right) / 2; savedY = (r.top + r.bottom) / 2; }
    }
    if (!c) { SsHoldReset(); return; }
    if (!SsAt<int>(vp, 0x210)) {
        SsHoldReset();
        if (s_triedAt && (int)(now - s_triedAt) < 250) return;
        s_triedAt = now;
        if (GetFocus() != hwnd) SetFocus(hwnd);
        ((SsCaptureFn)(*(DWORD**)vp)[SS_CAPTURE_SLOT])(vp, 1, 1, 0);
        static int s_logged;
        if (s_logged < 3) {
            s_logged++;
            RLog("split screen: player 1's mouse captured by the game%s", SsAt<int>(vp, 0x210) ? "" : " - NOT taken (trying again)");
        }
        return;
    }
    SsHoldCapture(vp, hwnd, c, now, "player 1");
}

// The game's mouse capture, not split, while its window is in front (Enhanced SCCT takes it when the
// window comes to the front, once: FocusCapture; that one is made only with the window focused, and
// at the game's start the window comes to the front before it is: nothing taken):
//  - fullscreen and not taken: taken, every 250 ms (the mouse was not clipped to the game: it went
//    onto another monitor);
//  - taken (fullscreen or windowed): kept clipped to the window and kept (SsHoldCapture).
static void SsSoloCapture(BYTE* engine) {
    static DWORD s_triedAt;
    static int s_logged;
    BYTE *client, *rd;
    HWND hwnd;
    BYTE* vp = SsViewport(engine, &client, &rd, &hwnd);
    RECT c;
    if (!vp || !hwnd || GetForegroundWindow() != hwnd || IsIconic(hwnd) || !GetClientRect(hwnd, &c) || c.right <= 0 ||
        c.bottom <= 0) {
        SsHoldReset();
        return;
    }
    MapWindowPoints(hwnd, 0, (POINT*)&c, 2);
    const DWORD now = GetTickCount();
    if (!SsAt<int>(vp, 0x210)) {
        SsHoldReset();
        if (!(SsAt<DWORD>(vp, 0x204) & 1) || (s_triedAt && (int)(now - s_triedAt) < 250)) return;
        s_triedAt = now;
        if (GetFocus() != hwnd) SetFocus(hwnd);
        ((SsCaptureFn)(*(DWORD**)vp)[SS_CAPTURE_SLOT])(vp, 1, 1, 0);
        if (s_logged < 3) {
            s_logged++;
            RLog("mouse: the game in front in fullscreen without the mouse: captured%s",
                 SsAt<int>(vp, 0x210) ? "" : " - not taken (trying again)");
        }
        return;
    }
    RECT clip;
    if (!GetClipCursor(&clip) || !EqualRect(&clip, &c)) ClipCursor(&c);
    SsHoldCapture(vp, hwnd, &c, now, (SsAt<DWORD>(vp, 0x204) & 1) ? "fullscreen" : "windowed");
}

static void SsParentTick(BYTE* engine) {
    const int role = SsAt<int>(engine, 0xB0);
    if (!g_ss.active) {
        SsBlackTick();
        if (role == 1 && g_ss.prevRole != 1 && g_cfg.splitLayout && g_ss.createShown) {
            g_ss.createShown = 0;
            SsStart(engine);
        }
        g_ss.prevRole = role;
        SsSoloCapture(engine);
        return;
    }
    g_ss.prevRole = role;
    if (g_ss.proc && WaitForSingleObject(g_ss.proc, 0) != WAIT_TIMEOUT) {
        DWORD code = 0;
        GetExitCodeProcess(g_ss.proc, &code);
        char why[64];
        snprintf(why, sizeof why, "player 2's game closed, exit code %lu", code);
        SsStop(engine, why);
        return;
    }
    // Enhanced SCCT's ini back once player 2's game has read it (its window is up)
    if (g_ssIniSwapped && ((g_ss.sh && g_ss.sh->hwnd[1]) || (int)(GetTickCount() - g_ss.startedAt) > 30000))
        SsRestoreIni(g_ss.sh && g_ss.sh->hwnd[1] ? "player 2's game has read it" : "30 s");
    if (role != 1) {   // the session ended (back out of the lobby)
        if (!g_ss.endSeenAt) g_ss.endSeenAt = GetTickCount() | 1;
        else if ((int)(GetTickCount() - g_ss.endSeenAt) > 1500) { SsStop(engine, "the co-op session ended"); return; }
    } else g_ss.endSeenAt = 0;
    BYTE *client, *rd;
    HWND hwnd;
    BYTE* vp = SsViewport(engine, &client, &rd, &hwnd);
    if (hwnd) g_ss.hwnd = hwnd;
    if (rd && rd != g_ss.rd) { g_ss.setResSlot = 0; SsHookSetRes(rd); }   // (a new render device)
    SsKeepWindow(vp);
    // one look at the windows for this tick: which is in front, player 1's client area on the screen
    const DWORD now = GetTickCount();
    const HWND fg = GetForegroundWindow();
    const int p2Front = g_ss.sh && g_ss.sh->p2Front;
    RECT client1;
    const RECT* front = 0;   // player 1's client area while its window is in front
    if (hwnd && fg == hwnd && !p2Front && !IsIconic(hwnd) && GetClientRect(hwnd, &client1) && client1.right > 0 &&
        client1.bottom > 0) {
        MapWindowPoints(hwnd, 0, (POINT*)&client1, 2);
        front = &client1;
    }
    SsClipMouse(SsSafeClip(hwnd, front, now));
    SsKeepCapture(vp, hwnd, front, now);
    SsOverTaskbar(hwnd, fg);
    SsSubtitleTick(false);
    SsWaitTop();
    if (g_ssWait && ((g_ss.sh && g_ss.sh->p2Drawn) || (int)(GetTickCount() - g_ss.startedAt) > 90000)) {
        SsWaitHide();
        RLog("split screen: player 2's game shows its window; placeholder gone");
    }
    if (client && g_ss.joySaved) {   // player 1's game takes no controller input
        BYTE* joy = SsAt<BYTE*>(client, 0xD4);
        if (joy && !((DWORD)joy & 3) && ReadableMem(joy, 0x2C)) SsAt<int>(joy, 0x28) = 0;
    }
    // player 2's game making its device: its window in front (D3DERR_DEVICELOST otherwise)
    if (p2Front && g_ss.sh->hwnd[1]) {
        HWND p2 = (HWND)(UINT_PTR)g_ss.sh->hwnd[1];
        if (fg != p2) {
            AllowSetForegroundWindow(g_ss.pid);
            const BOOL ok = SetForegroundWindow(p2);
            static int s_logged;
            if (!s_logged++ && !ok) RLog("split screen: player 2's window NOT brought in front for its device");
        }
        return;
    }
    // player 2's window came to the front while starting: player 1's again
    if (g_ss.fgFixes < 20 && (int)(now - g_ss.startedAt) < 30000 && hwnd) {
        DWORD fgPid = 0;
        if (fg) GetWindowThreadProcessId(fg, &fgPid);
        if (fg && fgPid == g_ss.pid) {
            g_ss.fgFixes++;
            const BOOL ok = SetForegroundWindow(hwnd);
            RLog("split screen: player 2's window was in front; player 1's back in front (%d)", ok);
        }
    }
}

// ---------------------------------------------------------------------------- the engine tick
static void __attribute__((thiscall)) H_SsTick(void* engine, float dt) {
    g_ss.tickOrig(engine, dt);
    BYTE* e = (BYTE*)engine;
    if (g_ss.child) SsChildTick(e);
    else SsParentTick(e);
    if (g_ss.audio) {
        SsPublishView();
        SsKeepMuted();
        SsSharedTick();
    }
}

// Player 1's game while split: a device made or reset fullscreen past its SetRes (the game's own
// lost-device path, Enhanced SCCT's DeviceReset making it again) is windowed in its half instead (it
// was left fullscreen over both halves). Player 2's: always windowed.
static void Ss_FixPresent(D3DPRESENT_PARAMETERS* pp) {
    if (!pp || pp->Windowed || !g_ss.layoutOn || (!g_ss.child && !g_ss.active)) return;
    const UINT w = (UINT)(g_ss.rect.right - g_ss.rect.left), h = (UINT)(g_ss.rect.bottom - g_ss.rect.top);
    static int s_logged;
    if (s_logged++ < 3)
        RLog("split screen: a fullscreen %ux%u device asked for; made windowed %ux%u in %s half", pp->BackBufferWidth,
             pp->BackBufferHeight, w, h, g_ss.child ? "player 2's" : "player 1's");
    pp->Windowed = TRUE;
    pp->FullScreen_RefreshRateInHz = 0;
    if (pp->PresentationInterval != D3DPRESENT_INTERVAL_DEFAULT && pp->PresentationInterval != D3DPRESENT_INTERVAL_ONE &&
        pp->PresentationInterval != D3DPRESENT_INTERVAL_IMMEDIATE)
        pp->PresentationInterval = D3DPRESENT_INTERVAL_ONE;
    if (w && h) { pp->BackBufferWidth = w; pp->BackBufferHeight = h; }
    if (g_ss.hwnd) g_ss.lastWindowFix = 0;   // (the window: borderless in its half again, SsKeepWindow)
}

// The game's D3D device not made: logged (in any game). Player 2's game tries again for 10 s: its first
// try fails (D3DERR_DEVICELOST) until its window has been in front; from the 4th try without MSAA
// (video memory).
static bool Ss_RetryCreateDevice(HRESULT hr, HWND w, D3DPRESENT_PARAMETERS* pp, int tries) {
    RECT r = {};
    if (w) GetClientRect(w, &r);
    if (!g_ss.child || (tries > 0 && (tries < 3 || tries % 5 == 0)))
        RLog("CreateDevice FAILED (%08lX): %ux%u %s, MSAA %d, window %p %ldx%ld%s", (unsigned long)hr,
             pp ? pp->BackBufferWidth : 0, pp ? pp->BackBufferHeight : 0, pp && pp->Windowed ? "windowed" : "fullscreen",
             pp ? (int)pp->MultiSampleType : 0, (void*)w, r.right, r.bottom, g_ss.child && tries < 20 ? "; trying again" : "");
    if (!g_ss.child || tries >= 20) return false;
    // D3DERR_DEVICELOST: player 2's window in front for it (player 1's game brings it there, SsParentTick)
    if (tries == 0 && g_ss.sh && w) {
        SetWindowLongW(w, GWL_EXSTYLE, GetWindowLongW(w, GWL_EXSTYLE) & ~WS_EX_NOACTIVATE);
        g_ss.sh->p2Front = 1;
        RLog("split screen: player 2's window in front for its device");
    }
    if (tries == 3 && pp && pp->MultiSampleType != D3DMULTISAMPLE_NONE) {
        pp->MultiSampleType = D3DMULTISAMPLE_NONE;
        pp->MultiSampleQuality = 0;
        RLog("split screen: player 2's device tried without MSAA");
    }
    Sleep(500);
    return true;
}

// After CreateDevice (made or not): player 1's window in front again if player 2's was brought there.
static void Ss_DeviceDone(HRESULT hr, HWND w) {
    if (!g_ss.child || !g_ss.sh || !g_ss.sh->p2Front) return;
    g_ss.sh->p2Front = 0;
    if (w) SetWindowLongW(w, GWL_EXSTYLE, GetWindowLongW(w, GWL_EXSTYLE) | WS_EX_NOACTIVATE);
    AllowSetForegroundWindow(g_ss.parentPid);
    const BOOL ok = g_ss.parentHwnd && IsWindow(g_ss.parentHwnd) ? SetForegroundWindow(g_ss.parentHwnd) : FALSE;
    RLog("split screen: player 2's device %s; player 1's window back in front (%d)", SUCCEEDED(hr) ? "made" : "NOT made", ok);
}

static void Ss_OnPresent() {
    if (g_ss.child && g_ss.sh && !g_ss.sh->p2Drawn) {   // (player 1's placeholder goes)
        static int s_frames;
        if (++s_frames >= 5) g_ss.sh->p2Drawn = 1;
    }
    if (g_ss.tickHooked || (!g_ss.child && !g_ss.available)) return;
    BYTE* engine = SsEngine();
    if (!engine) return;
    DWORD* vt = *(DWORD**)engine;
    if (!vt || !ReadableMem(vt + SS_ENGINE_TICK_SLOT, 4)) return;
    g_ss.tickHooked = 1;
    if (!SsHookSlot(vt + SS_ENGINE_TICK_SLOT, (void*)H_SsTick, (void**)&g_ss.tickOrig))
        RLog("split screen: engine tick not hooked; split screen off");
}

// ---------------------------------------------------------------------------- Create Game's row
struct SsRow { const DWORD* vt; DWORD unused; BYTE* rows; };
static SsRow g_ssRow;

static void SsRowText(int v, wchar_t* out, int n) {
    if (v == 1) RsMenuText("SplitVertical", "VERTICAL", out, n);
    else if (v == 2) RsMenuText("SplitHorizontal", "HORIZONTAL", out, n);
    else { _snwprintf(out, n, L"%ls", RsOnOff(false)); out[n - 1] = 0; }
}

static void SsSetLayout(int v) {
    g_cfg.splitLayout = (v % 3 + 3) % 3;
    char t[8];
    snprintf(t, sizeof t, "%d", g_cfg.splitLayout);
    WritePrivateProfileStringA("SplitScreen", "Layout", t, g_iniPath);
    RLog("split screen: SPLIT SCREEN %s", g_cfg.splitLayout == 1 ? "VERTICAL" : g_cfg.splitLayout == 2 ? "HORIZONTAL" : "OFF");
}

static void __attribute__((thiscall)) SsRowPick(SsRow* row, int idx, int, int) {
    if (idx >= 0 && idx < 3) SsSetLayout(idx);
    if (row->rows) ((SsRowsFn)VA(SS_ROWS_CLOSE))(row->rows);
}
static void __attribute__((thiscall)) SsRowIgnore3(SsRow*, int, int, int) {}
static SsRow* __attribute__((thiscall)) SsRowDestroy(SsRow* row, DWORD) { row->rows = 0; return row; }
static void __attribute__((thiscall)) SsRowNext(SsRow*) { SsSetLayout(g_cfg.splitLayout + 1); }
static void __attribute__((thiscall)) SsRowPrevious(SsRow*) { SsSetLayout(g_cfg.splitLayout + 2); }
static void __attribute__((thiscall)) SsRowOpen(SsRow* row) {
    if (!row->rows) return;
    static wchar_t texts[3][64];
    static SsFString items[3];
    for (int i = 0; i < 3; i++) {
        SsRowText(i, texts[i], 64);
        items[i].data = texts[i];
        items[i].num = items[i].max = (int)wcslen(texts[i]) + 1;
    }
    const SsGameArray list = {items, 3, 3};
    BYTE* menus = SsAt<BYTE*>(row->rows, 0x18);
    if (!menus) return;
    ((SsOpenPopupFn)VA(SS_OPEN_POPUP))(menus + 0x7C, &list, g_cfg.splitLayout, row);
}
static void __attribute__((thiscall)) SsRowIgnore1(SsRow*, void*) {}
static char __attribute__((thiscall)) SsRowStore(SsRow*, void*) { return 1; }
static SsFString* __attribute__((thiscall)) SsRowLabel(SsRow*, SsFString* out) {
    wchar_t t[64];
    RsMenuText("SplitScreen", "SPLIT SCREEN", t, 64);
    ((SsFStrCtorFn)VA(SS_FSTRING_CTOR))(out, t);
    return out;
}
static SsFString* __attribute__((thiscall)) SsRowValue(SsRow*, SsFString* out) {
    wchar_t t[64];
    SsRowText(g_cfg.splitLayout, t, 64);
    ((SsFStrCtorFn)VA(SS_FSTRING_CTOR))(out, t);
    return out;
}

static const DWORD g_ssRowVt[14] = {
    (DWORD)(void*)SsRowPick, (DWORD)(void*)SsRowIgnore3, (DWORD)(void*)SsRowIgnore3, (DWORD)(void*)SsRowDestroy,
    (DWORD)(void*)SsRowNext, (DWORD)(void*)SsRowPrevious, (DWORD)(void*)SsRowOpen,
    (DWORD)(void*)SsRowIgnore1, (DWORD)(void*)SsRowIgnore1, (DWORD)(void*)SsRowIgnore1, (DWORD)(void*)SsRowIgnore1,
    (DWORD)(void*)SsRowStore, (DWORD)(void*)SsRowLabel, (DWORD)(void*)SsRowValue,
};

static void __attribute__((thiscall)) H_SsCreateShow(BYTE* page, DWORD show) {
    g_ss.createOptions = SsAt<BYTE*>(page, 0x914);
    if (show & 0xFF) g_ss.createShown = 1;
    g_ss.showOrig(page, show);
}

static DWORD __attribute__((thiscall)) H_SsCreateOptions(BYTE* options, DWORD password, DWORD name, DWORD host) {
    const DWORD r = g_ss.optionsOrig(options, password, name, host);
    if (options && options == g_ss.createOptions) {
        g_ssRow.vt = g_ssRowVt;
        g_ssRow.rows = 0;
        ((SsAddRowFn)VA(SS_ROWS_ADD))(options + 0x14, &g_ssRow);
    }
    return r;
}

// ---------------------------------------------------------------------------- the menus' video
// The game fits a Bink video in the screen (0x10C8641C: margins at the sides or above and below). A
// game in half of the screen is narrower than the menus' background video (back_menu_*.bik): that one
// fills its window instead (cut at the sides), not a band across the middle.
static const DWORD SS_BINK_FIT = 0x10C8641C;        // fld [1.0] (6 bytes): the fit's start
static const DWORD SS_BINK_FIT_ONE = 0x110BA240;
static const DWORD SS_BINK_FIT_DONE = 0x10C8646B;   // margins set ([esp+1Ch] sides, [esp+10h] above)
static void* g_ssMenuBinks[4];
extern "C" { DWORD g_ssBinkFitCont; }

static void Ss_OnBinkOpen(void* bink, const char* name) {
    if (!bink || !name) return;
    char low[MAX_PATH];
    int n = 0;
    for (; name[n] && n < MAX_PATH - 1; n++) low[n] = (char)tolower((unsigned char)name[n]);
    low[n] = 0;
    if (!strstr(low, "back_menu")) return;
    for (void*& b : g_ssMenuBinks)
        if (!b || b == bink) { b = bink; return; }
    g_ssMenuBinks[0] = bink;
}

static void Ss_OnBinkClose(void* bink) {
    for (void*& b : g_ssMenuBinks)
        if (b == bink) b = 0;
}

// frame: the game's stack ([2] video height, [4] margin above, [5] [6] screen size, [7] margin at a side)
extern "C" void SsBinkFit(BYTE* bink, float* frame) {
    const float vw = bink && ReadableMem(bink, 8) ? (float)*(unsigned*)bink : 0.f;
    const float vh = frame[2], W = frame[5], H = frame[6];
    frame[4] = frame[7] = 0.f;
    if (vw <= 0.f || vh <= 0.f || W <= 0.f || H <= 0.f) return;
    const float va = vw / vh, sa = W / H;
    bool cover = false;
    if (va > sa && (g_ss.child || g_ss.active))
        for (void* b : g_ssMenuBinks) cover = cover || (b && b == bink);
    if (va >= sa && !cover) frame[4] = (H - W * vh / vw) * 0.5f;   // (the game's: above and below)
    else frame[7] = (W - H * va) * 0.5f;                            // (at the sides; cut when below 0)
    static int s_logged;
    if (cover && !s_logged) {
        s_logged++;
        RLog("split screen: the menus' video fills the window (%.0fx%.0f, video %.0fx%.0f, cut %.0f at each side)",
             W, H, vw, vh, -frame[7]);
    }
}

extern "C" void SsBinkFit_Hook();
asm(".globl _SsBinkFit_Hook\n"
    "_SsBinkFit_Hook:\n"
    "    pushal\n"
    "    leal 32(%esp), %eax\n"
    "    pushl %eax\n"
    "    pushl %esi\n"
    "    call _SsBinkFit\n"
    "    addl $8, %esp\n"
    "    popal\n"
    "    jmpl *_g_ssBinkFitCont\n");

static void SsHookBinkFit() {
    const BYTE* at = (const BYTE*)VA(SS_BINK_FIT);
    if (at[0] != 0xD9 || at[1] != 0x05 || *(const DWORD*)(at + 2) != VA(SS_BINK_FIT_ONE)) {
        RLog("split screen: the video fit not matching; the menus' video keeps its bands");
        return;
    }
    g_ssBinkFitCont = VA(SS_BINK_FIT_DONE);
    PatchRel32(SS_BINK_FIT, 0xE9, (void*)SsBinkFit_Hook);
    const BYTE nop = 0x90;
    WriteMem(VA(SS_BINK_FIT) + 5, &nop, 1);
}

// InstallGameHooks (first Direct3DCreate9; Enhanced SCCT's hooks are in place).
static void ApplySplitScreen() {
    SsHookBinkFit();
    if (g_ss.child) {
        const BYTE last[5] = {0xA1, 0xA4, 0x88, 0x1C, 0x11};
        BYTE want[5];
        memcpy(want, last, 5);
        *(DWORD*)(want + 1) += g_delta;
        if (!memcmp((void*)VA(SS_LAST_PROFILE), want, 5)) {
            PatchRel32(SS_LAST_PROFILE, 0xE9, (void*)H_SsLastProfile);
            RLog("split screen: player 2's game uses the profile Player 2");
        } else RLog("split screen: profile choice not matching; player 2's game loads its newest profile");
        SsInstallAudio();
        SsOwnSaveFolder();
        return;
    }
    if (!GetModuleHandleA("EnhancedSCCT.asi")) {
        RLog("split screen: Enhanced SCCT not loaded; no SPLIT SCREEN on Create Game");
        return;
    }
    void* show = SsChainE9(SS_CREATE_SHOW, (void*)H_SsCreateShow);
    if (!show) { RLog("split screen: Create Game not hooked by Enhanced SCCT; no SPLIT SCREEN row"); return; }
    g_ss.showOrig = (SsShowFn)show;
    void* opts = SsChainE9(SS_CREATE_OPTIONS, (void*)H_SsCreateOptions);
    if (!opts) {
        PatchRel32(SS_CREATE_SHOW, 0xE9, show);   // (back to Enhanced SCCT's hook alone)
        RLog("split screen: Create Game's options not hooked by Enhanced SCCT; no SPLIT SCREEN row");
        return;
    }
    g_ss.optionsOrig = (SsOptionsFn)opts;
    g_ss.available = 1;
    RLog("split screen: SPLIT SCREEN on Create Game (%s)",
         g_cfg.splitLayout == 1 ? "VERTICAL" : g_cfg.splitLayout == 2 ? "HORIZONTAL" : "OFF");
}
