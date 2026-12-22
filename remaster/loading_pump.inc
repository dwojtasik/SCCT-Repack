// ------------------------------------------------------------------------------------------------
// loading_pump.inc - loading videos that keep playing while the map loads
// (with Enhanced SCCT installed and EnhancedSCCT.asi loaded; no setting of its own).
//
// Enhanced SCCT (LoadingVideo) plays "<map>_loading.bik" in the loading screen's picture box, but
// the map load presents only at each load-bar step: with a large UMD (4K textures) the video stood
// still for seconds. While the loading screen is up, the main thread's file reads (the EXE's
// ReadFile import) and the textures it makes (precache) now present again at up to 60 Hz: the page
// as the game last drew it is put back on the back buffer, the current video frame is drawn on it,
// then the renderer presents.
//
// Presents also come from a timer thread (LpWatch): the load has long stretches of plain game code
// with no file read or texture made (e.g. the mission menus loaded between the two loading
// screens), and the picture stood still there. Every 1/60 s without a present, the game's thread
// is paused for the one extra present, only while it is in the EXE's own code or waiting for the
// disk / a sleep in ntdll, or in this DLL's own code (not in Direct3D, the driver, the rest of
// Windows or another DLL), outside a scene and outside the presents here.
//
// The video itself is played here (same file, box, sound and loop as Enhanced SCCT's, which is
// bypassed: its Present hook, the only place it opens and draws the video, is skipped; another mod
// hooked in front of it, such as SCCTMinimap.asi or SCCTLiveStats.asi, stays: LpPresentNext). Its own
// player closes the video whenever the screen object goes away or is hidden for a present, which
// the game does between the front end's loading screen and the mission's (several seconds of load
// with no screen at all) and again when a save is loaded: the picture froze there, then the video
// started over from frame 1. Here one video plays through the whole load:
//   - the same map's next loading screen carries it on (no restart);
//   - with no loading screen (the front end's one gone, the mission's not yet shown) the last page
//     is held and the extra presents go on with the video, until a loading screen is shown again or
//     the game draws something else;
//   - the sound is muted while the video is not on screen; the video is closed 1 s after it was
//     last on screen, at a new map's loading screen, or when the game opens a movie;
//   - the game still draws the page for a moment after the screen stops counting as shown (at the
//     key that ends the load, and for single frames during it): the video stays on it while the
//     frame still has the page's text panel (LpLooksLikePage).
// Enhanced SCCT's [Display] LoadingVideos (EnhancedSCCT.ini) is still what turns the videos on.
//   - loading screen (its vtable): [0] destructor, [3] visible, [5] display(map)
//   - the page is copied from the back buffer at each of the game's own presents of that screen
//     (before the video is drawn over it), into a render target of the back buffer size
// ------------------------------------------------------------------------------------------------

static bool ExeFileBytes(DWORD va, BYTE* out, int n);

static const DWORD LP_VT_SCREEN_DTOR    = 0x110E5F40;   // loading screen vtable slot 0
static const DWORD LP_VT_SCREEN_DISPLAY = 0x110E5F54;   // slot 5: Display(map FString*), thiscall
static const DWORD LP_FUNC_SCREEN_VISIBLE = 0x10B64A20; // slot 3: page on screen, thiscall bool()
static const DWORD LP_VT_RENDEV_PRESENT = 0x11110A68;   // UD3DRenderDevice vtable slot 60
static const DWORD LP_IAT_READFILE      = 0x110B72CC;   // KERNEL32 ReadFile import of the EXE
static const DWORD LP_IAT_BINKOPEN      = 0x110B770C;   // binkw32 _BinkOpen@8 import of the EXE
static const int   LP_RENDEV_D3D        = 0x4D3C;       // IDirect3DDevice9*
static const int   LP_RENDEV_SIZEX      = 0x46C0;       // screen size (the device's, not a viewport's)
static const int   LP_RENDEV_SIZEY      = 0x46C4;
static const double LP_STEP             = 1.0 / 60.0;   // at most one extra present per 1/60 s
static const double LP_HOLD_MAX         = 30.0;         // a held page (no loading screen) at most this long
static const double LV_CLOSE_AFTER      = 1.0;          // video closed this long after it was last on screen
static const double LV_MUTE_AFTER       = 0.2;          // sound muted this long after it was last on screen

typedef void  (__attribute__((thiscall)) *LpDisplayFn)(void*, const void*);
typedef void* (__attribute__((thiscall)) *LpDtorFn)(void*, BYTE);
typedef char  (__attribute__((thiscall)) *LpVisibleFn)(void*);
typedef void  (__attribute__((thiscall)) *LpPresentFn)(void*, void*, int);
typedef BOOL  (WINAPI *LpReadFileFn)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);

static LpDisplayFn  o_LpDisplay;
static LpDtorFn     o_LpDtor;
static LpPresentFn  o_LpPresent;   // the next Present: the game's, or another mod's hook (LpPresentNext)
static LpReadFileFn o_LpReadFile;

static void*  g_lpScreen;          // the loading screen being shown
static BYTE* volatile g_lpRenDev;
static void*  g_lpViewport;
static int    g_lpForce;
static volatile DWORD g_lpThread;          // the thread that presents (the game's main thread)
static volatile double g_lpLast;            // last present (the game's or ours)
static volatile int g_lpBusy;
static volatile LONG g_lpUp;       // the game's thread saw the loading screen up (timer presents allowed)
static volatile int g_lpHold;            // no loading screen, but the load goes on: the last page is held
static volatile double g_lpHoldAt;
static IDirect3DTexture9* g_lpPage;   // the page as the game last presented it
static IDirect3DSurface9* g_lpPageSurf;
static IDirect3DDevice9*  g_lpPageDev;
static volatile int g_lpHavePage;
// The game's thread inside the code here that changes the load's state (screen, page, video): the
// timer thread leaves it alone then.
static volatile int g_lpGuard;
struct LpGuard { LpGuard() { g_lpGuard++; } ~LpGuard() { g_lpGuard--; } };

static double LpNow() {
    static double freq;
    LARGE_INTEGER t;
    if (!freq) { QueryPerformanceFrequency(&t); freq = (double)t.QuadPart; }
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / freq;
}

// ---------------------------------------------------------------------------- the video (Bink)
// Played as Enhanced SCCT plays it: preloaded, decoded on its own thread (the only thread calling
// Bink between the open and the close), its newest frame copied into a 512x256 texture at each
// present and drawn over the picture box.
struct LvBink { DWORD width, height, frames, frameNum; };
typedef LvBink* (__stdcall *LvOpenFn)(const char*, DWORD);
typedef void  (__stdcall *LvBinkFn)(LvBink*);
typedef int   (__stdcall *LvBinkIntFn)(LvBink*);
typedef int   (__stdcall *LvCopyFn)(LvBink*, void*, int, DWORD, DWORD, DWORD, DWORD);
typedef void  (__stdcall *LvTrackFn)(DWORD, DWORD*);
typedef DWORD (__stdcall *LvSurfTypeFn)(IDirect3DSurface9*);
typedef void  (__stdcall *LvVolumeFn)(LvBink*, DWORD, int);
typedef void  (__stdcall *LvGotoFn)(LvBink*, DWORD, DWORD);

static const DWORD LV_SOUNDTRACK = 0x00004000, LV_PRELOADALL = 0x00002000, LV_COPYALL = 0x80000000;
static const int   LV_VOLUME = 0x4000;
static const UINT  LV_TEXW = 512, LV_TEXH = 256, LV_PITCH = LV_TEXW * 4;
// the picture box (I_MapImage of P_LoadingScreen) in 640x480 page units, the page 4:3 centered
static const float LV_BOX_L = 52.0f, LV_BOX_T = 140.0f, LV_BOX_R = 318.0f, LV_BOX_B = 338.0f;

static LvOpenFn     lv_Open;
static LvBinkFn     lv_Close, lv_NextFrame;
static LvBinkIntFn  lv_DoFrame, lv_Wait;
static LvCopyFn     lv_Copy;
static LvTrackFn    lv_SetTrack;
static LvSurfTypeFn lv_SurfType;
static LvVolumeFn   lv_SetVolume;
static LvGotoFn     lv_Goto;
static LvOpenFn     o_LvGameBinkOpen;

static char    g_ldvPath[MAX_PATH];  // the video of the load being shown ("" = none)
static int     g_ldvFailed;          // it would not open: not tried again for this path
static LvBink* g_ldvBink;
static HANDLE  g_ldvThread;
static volatile LONG g_ldvStop;
static volatile LONG g_ldvSurfType = -1;
static CRITICAL_SECTION g_ldvLock;
static BYTE*   g_ldvFrame;           // newest decoded frame (LV_PITCH x height)
static int     g_ldvFrameNew;
static volatile double g_ldvLastShown;   // last time the video was drawn
static IDirect3DTexture9* g_ldvTex;
static IDirect3DDevice9*  g_ldvTexDev;   // the device it was made with (no GetDevice: ReShade)
static int     g_ldvDecoded;

static DWORD WINAPI LvDecodeLoop(void* param) {
    LvBink* b = (LvBink*)param;
    // the first jump back to frame 1 pauses the sound briefly, later ones do not: made once, muted
    lv_Goto(b, b->frames, 0);
    lv_Goto(b, 1, 0);
    int vol = 0;
    while (!g_ldvStop) {
        const int want = LpNow() - g_ldvLastShown < LV_MUTE_AFTER ? LV_VOLUME : 0;   // muted off screen
        if (want != vol) { lv_SetVolume(b, 0, want); vol = want; }
        if (lv_Wait(b)) { Sleep(1); continue; }
        lv_DoFrame(b);
        const LONG type = g_ldvSurfType;
        if (type >= 0) {
            EnterCriticalSection(&g_ldvLock);
            lv_Copy(b, g_ldvFrame, LV_PITCH, b->height, 0, 0, (DWORD)type | LV_COPYALL);
            g_ldvFrameNew = 1;
            LeaveCriticalSection(&g_ldvLock);
        }
        lv_NextFrame(b);
    }
    return 0;
}

static void LvStop() {
    if (g_ldvThread) {
        g_ldvStop = 1;
        WaitForSingleObject(g_ldvThread, INFINITE);
        CloseHandle(g_ldvThread);
        g_ldvThread = 0;
    }
    if (g_ldvBink) lv_Close(g_ldvBink);
    g_ldvBink = 0;
    free(g_ldvFrame);
    g_ldvFrame = 0;
    g_ldvFrameNew = 0;
    g_ldvDecoded = 0;
}

static void LvClose() {
    LvStop();
    g_ldvPath[0] = 0;
    g_ldvFailed = 0;
}

static bool LvOpen() {
    DWORD track = 0;
    lv_SetTrack(1, &track);
    g_ldvBink = lv_Open(g_ldvPath, LV_SOUNDTRACK | LV_PRELOADALL);
    if (!g_ldvBink || g_ldvBink->width > LV_TEXW || g_ldvBink->height > LV_TEXH) {
        RLog("loading video: %s would not open or is larger than %ux%u", g_ldvPath, LV_TEXW, LV_TEXH);
        LvStop();
        g_ldvFailed = 1;
        return false;
    }
    lv_SetVolume(g_ldvBink, 0, 0);   // silent until the decode thread has primed the loop
    g_ldvFrame = (BYTE*)calloc(LV_PITCH, g_ldvBink->height);
    g_ldvStop = 0;
    g_ldvLastShown = LpNow();
    g_ldvThread = g_ldvFrame ? CreateThread(0, 0, LvDecodeLoop, g_ldvBink, 0, 0) : 0;
    if (!g_ldvThread) {
        RLog("loading video: decode thread not started");
        LvStop();
        g_ldvFailed = 1;
        return false;
    }
    return true;
}

// The video's file for a map, as Enhanced SCCT names it ("" when off or not installed).
static void LvPathFor(const void* map, char* out) {
    out[0] = 0;
    struct FStr { const wchar_t* data; int count; int max; };
    const FStr* m = (const FStr*)map;
    if (!m || !ObjPtrOk((void*)m) || !m->data || m->count <= 1 || m->count > 256 || !ObjPtrOk((void*)m->data)) return;
    static char ini[MAX_PATH];
    if (!ini[0]) {
        HMODULE e = GetModuleHandleA("EnhancedSCCT.asi");
        if (!e || !GetModuleFileNameA(e, ini, MAX_PATH)) return;
        char* slash = strrchr(ini, '\\');
        strcpy(slash ? slash + 1 : ini, "EnhancedSCCT.ini");
    }
    if (!GetPrivateProfileIntA("Display", "LoadingVideos", 1, ini)) return;
    char name[128];
    int n = 0;
    for (int i = 0; i + 1 < m->count && m->data[i] && m->data[i] != L'.' && n < 127; i++)
        name[n++] = (char)m->data[i];
    name[n] = 0;
    const char* base = name;
    for (const char* c = name; *c; c++) if (*c == '\\' || *c == '/') base = c + 1;
    if (!*base) return;
    char path[MAX_PATH];
    _snprintf(path, MAX_PATH, "..\\Data\\Videos\\%s_loading.bik", base);
    path[MAX_PATH - 1] = 0;
    // the ASI loader's overload folder also serves this path from Enhanced\Data\Videos
    if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) strcpy(out, path);
}

// The picture box on the back buffer: the 640x480 page kept 4:3 and centered on a wider screen,
// stretched to fill a narrower one.
static bool LvBox(BYTE* rd, float& x0, float& y0, float& x1, float& y1) {
    const float w = (float)*(int*)(rd + LP_RENDEV_SIZEX), h = (float)*(int*)(rd + LP_RENDEV_SIZEY);
    if (w <= 0 || h <= 0) return false;
    float sx = w / 640.0f, sy = h / 480.0f, left = 0.0f;
    if (w * 480.0f > h * 640.0f) { sx = sy; left = (w - 640.0f * sy) * 0.5f; }
    x0 = left + LV_BOX_L * sx; x1 = left + LV_BOX_R * sx;
    y0 = LV_BOX_T * sy;        y1 = LV_BOX_B * sy;
    return true;
}

// The newest frame into the texture; false while there is none yet.
static bool LvDecode(IDirect3DDevice9* d) {
    if (g_ldvTex && g_ldvTexDev != d) { g_ldvTex->Release(); g_ldvTex = 0; g_ldvDecoded = 0; }
    if (!g_ldvTex) {
        if (FAILED(d->CreateTexture(LV_TEXW, LV_TEXH, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_MANAGED, &g_ldvTex, 0)) || !g_ldvTex) {
            g_ldvTex = 0;
            return false;
        }
        g_ldvTexDev = d;
        g_ldvDecoded = 0;
    }
    IDirect3DSurface9* surf = 0;
    if (FAILED(g_ldvTex->GetSurfaceLevel(0, &surf)) || !surf) return g_ldvDecoded;
    if (g_ldvSurfType < 0) g_ldvSurfType = (LONG)lv_SurfType(surf);
    EnterCriticalSection(&g_ldvLock);
    D3DLOCKED_RECT lr;
    if (g_ldvFrameNew && g_ldvFrame && SUCCEEDED(surf->LockRect(&lr, 0, 0))) {
        for (DWORD y = 0; y < g_ldvBink->height; y++)
            memcpy((BYTE*)lr.pBits + y * lr.Pitch, g_ldvFrame + y * LV_PITCH, g_ldvBink->width * 4);
        surf->UnlockRect();
        g_ldvFrameNew = 0;
        g_ldvDecoded = 1;
    }
    LeaveCriticalSection(&g_ldvLock);
    surf->Release();
    return g_ldvDecoded;
}

// The current frame over the picture box of the back buffer (black until the first frame).
static void LvDraw(IDirect3DDevice9* d, BYTE* rd, bool mayOpen) {
    if (!g_ldvPath[0] || g_ldvFailed) return;
    if (!g_ldvBink && (!mayOpen || !LvOpen())) return;   // opened on the game's thread only
    float x0, y0, x1, y1;
    if (!LvBox(rd, x0, y0, x1, y1) || d->TestCooperativeLevel() != D3D_OK) return;
    g_ldvLastShown = LpNow();
    IDirect3DSurface9* bb = 0;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
    IDirect3DSurface9* savedRT = 0;
    d->GetRenderTarget(0, &savedRT);
    if (!LvDecode(d)) {
        D3DVIEWPORT9 vp;
        d->GetViewport(&vp);
        d->SetRenderTarget(0, bb);
        const D3DRECT box = {(LONG)(x0 + 0.5f), (LONG)(y0 + 0.5f), (LONG)(x1 + 0.5f), (LONG)(y1 + 0.5f)};
        d->Clear(1, &box, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
        d->SetRenderTarget(0, savedRT ? savedRT : bb);
        d->SetViewport(&vp);
    } else {
        IDirect3DStateBlock9* saved = 0;
        if (SUCCEEDED(d->CreateStateBlock(D3DSBT_ALL, &saved)) && saved) {
            x0 -= 0.5f; y0 -= 0.5f; x1 -= 0.5f; y1 -= 0.5f;
            const float u1 = (float)g_ldvBink->width / LV_TEXW, v1 = (float)g_ldvBink->height / LV_TEXH;
            struct V { float x, y, z, rhw, u, v; };
            const V quad[4] = {{x0, y0, 0, 1, 0, 0}, {x1, y0, 0, 1, u1, 0}, {x0, y1, 0, 1, 0, v1}, {x1, y1, 0, 1, u1, v1}};
            d->SetRenderTarget(0, bb);
            d->SetVertexShader(0);
            d->SetPixelShader(0);
            d->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
            d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
            d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
            d->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
            d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
            d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
            d->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
            d->SetRenderState(D3DRS_FOGENABLE, FALSE);
            d->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
            d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
            d->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
            d->SetTexture(0, g_ldvTex);
            d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
            d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
            d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
            d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
            d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
            d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            d->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            d->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
            d->BeginScene();
            d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(V));
            d->EndScene();
            d->SetRenderTarget(0, savedRT ? savedRT : bb);   // first: it resets the viewport
            saved->Apply();
            saved->Release();
        }
    }
    if (savedRT) savedRT->Release();
    bb->Release();
}

// A movie the game opens (e.g. the mission intro, started by a key at the loading screen).
static LvBink* __stdcall H_LvGameBinkOpen(const char* name, DWORD flags) {
    LpGuard guard;
    if (g_ldvPath[0]) LvClose();
    return o_LvGameBinkOpen(name, flags);
}

// ---------------------------------------------------------------------------- extra presents
// The game's scenes (device BeginScene / EndScene, slots 41 / 42): no extra present inside one.
typedef HRESULT (__stdcall *LpSceneFn)(IDirect3DDevice9*);
static LpSceneFn o_LpBeginScene, o_LpEndScene;
static volatile int g_lpInScene;

// (the flag covers the calls themselves: set before BeginScene, cleared after EndScene)
static HRESULT __stdcall H_LpBeginScene(IDirect3DDevice9* d) {
    const int mine = g_lpBusy;
    if (!mine) g_lpInScene = 1;
    HRESULT hr = o_LpBeginScene(d);
    if (FAILED(hr) && !mine) g_lpInScene = 0;
    return hr;
}

static HRESULT __stdcall H_LpEndScene(IDirect3DDevice9* d) {
    const int mine = g_lpBusy;
    HRESULT hr = o_LpEndScene(d);
    if (!mine) g_lpInScene = 0;
    return hr;
}

static void LpSigRelease();

static void LoadingPump_Release() {
    LpGuard guard;
    LpSigRelease();
    if (g_lpPageSurf) { g_lpPageSurf->Release(); g_lpPageSurf = 0; }
    if (g_lpPage) { g_lpPage->Release(); g_lpPage = 0; }
    g_lpPageDev = 0;
    g_lpHavePage = 0;
    if (g_ldvTex) { g_ldvTex->Release(); g_ldvTex = 0; }
    g_ldvTexDev = 0;
    g_ldvDecoded = 0;
}

// The loading screen's page is the top page of its Magma screen (the screen's own test, slot 3).
static double g_lpTopAt;   // when it last was

static int LpScreenUp() {
    if (!g_lpScreen || !ObjPtrOk(g_lpScreen) || !((LpVisibleFn)VA(LP_FUNC_SCREEN_VISIBLE))(g_lpScreen)) return 0;
    g_lpTopAt = LpNow();
    return 1;
}

static void LpEnd() {
    g_lpUp = 0;
    g_lpHavePage = 0;
    g_lpHold = 0;
}
// The page drawn by the game, kept for the extra presents (a resolve when the back buffer is
// multisampled: StretchRect into a single-sample render target).
static void LpCapture(IDirect3DDevice9* d) {
    IDirect3DSurface9* bb = 0;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
    D3DSURFACE_DESC bd;
    bb->GetDesc(&bd);
    D3DSURFACE_DESC pd = {};
    if (g_lpPageSurf) g_lpPageSurf->GetDesc(&pd);
    if (!g_lpPage || g_lpPageDev != d || pd.Width != bd.Width || pd.Height != bd.Height || pd.Format != bd.Format) {
        LoadingPump_Release();
        if (FAILED(d->CreateTexture(bd.Width, bd.Height, 1, D3DUSAGE_RENDERTARGET, bd.Format, D3DPOOL_DEFAULT,
                                    &g_lpPage, 0)) || !g_lpPage) {
            g_lpPage = 0;
            bb->Release();
            return;
        }
        g_lpPage->GetSurfaceLevel(0, &g_lpPageSurf);
        g_lpPageDev = d;
    }
    g_lpHavePage = g_lpPageSurf && SUCCEEDED(d->StretchRect(bb, 0, g_lpPageSurf, 0, D3DTEXF_NONE));
    bb->Release();
}

// The kept page over the whole back buffer (pre-transformed quad, fixed function).
static void LpRestore(IDirect3DDevice9* d) {
    IDirect3DSurface9* bb = 0;
    IDirect3DSurface9* savedRT = 0;
    IDirect3DStateBlock9* saved = 0;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
    if (FAILED(d->CreateStateBlock(D3DSBT_ALL, &saved)) || !saved) { bb->Release(); return; }
    D3DSURFACE_DESC bd;
    bb->GetDesc(&bd);
    d->GetRenderTarget(0, &savedRT);
    d->SetRenderTarget(0, bb);
    const float w = (float)bd.Width - 0.5f, h = (float)bd.Height - 0.5f;
    struct V { float x, y, z, rhw, u, v; };
    const V quad[4] = {{-0.5f, -0.5f, 0, 1, 0, 0}, {w, -0.5f, 0, 1, 1, 0}, {-0.5f, h, 0, 1, 0, 1}, {w, h, 0, 1, 1, 1}};
    d->SetVertexShader(0);
    d->SetPixelShader(0);
    d->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    d->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    d->SetRenderState(D3DRS_FOGENABLE, FALSE);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    d->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    d->SetTexture(0, g_lpPage);
    d->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    d->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    d->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    d->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    d->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    d->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    d->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    d->BeginScene();
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(V));
    d->EndScene();
    d->SetRenderTarget(0, savedRT ? savedRT : bb);
    saved->Apply();
    saved->Release();
    if (savedRT) savedRT->Release();
    bb->Release();
}

// One extra present: the held page, the video frame on it, the present (the renderer's on the
// game's thread; the device's on the timer thread, with no game code run from there).
static void LpPresentPage(BYTE* rd, IDirect3DDevice9* d, bool timer) {
    g_lpBusy = 1;
    const bool wasInternal = g_internal;
    g_internal = true;            // glow hooks pass our draws through
    LpRestore(d);
    LvDraw(d, rd, !timer);
    g_internal = wasInternal;
    g_lpPumping = 1;
    if (timer) d->Present(0, 0, 0, 0);
    else o_LpPresent(rd, g_lpViewport, g_lpForce);
    g_lpPumping = 0;
    g_lpBusy = 0;
    g_lpLast = LpNow();
}

static void LpPump() {
    LpGuard guard;
    const double now = LpNow();
    if (now - g_lpLast < LP_STEP) return;
    if (!g_lpHold && !LpScreenUp()) { LpEnd(); return; }
    if (g_lpHold && now - g_lpHoldAt > LP_HOLD_MAX) { LpEnd(); return; }
    if (!g_lpHold) g_lpUp = 1;
    BYTE* rd = g_lpRenDev;
    IDirect3DDevice9* d = rd ? *(IDirect3DDevice9**)(rd + LP_RENDEV_D3D) : 0;
    if (!d || d != g_lpPageDev || g_lpInScene || d->TestCooperativeLevel() != D3D_OK) return;
    LpPresentPage(rd, d, false);
}

// The timer thread: while a load is shown and the game's thread has not presented for 1/60 s, that
// thread is paused and, when it is in the EXE's own code, outside a scene and outside the presents
// here, the extra present is made from this thread.
static const BYTE* g_lpExeLo;
static const BYTE* g_lpExeHi;

static const BYTE* g_lpSelfLo;    // this DLL (its own code: no Direct3D call in progress there)
static const BYTE* g_lpSelfHi;
static const BYTE* g_lpNtRead;    // ntdll NtReadFile / NtDelayExecution: waiting for the disk or a sleep
static const BYTE* g_lpNtDelay;

// The game's thread may get the extra present here: in the EXE's or this DLL's own code (outside a
// scene and the presents here), or waiting in ntdll's NtReadFile / NtDelayExecution (no user-mode
// lock is held there).
static bool LpSafeSpot(const BYTE* eip) {
    if (eip >= g_lpExeLo && eip < g_lpExeHi) return true;
    if (eip >= g_lpSelfLo && eip < g_lpSelfHi) return true;
    if (g_lpNtRead && eip >= g_lpNtRead && eip < g_lpNtRead + 24) return true;
    if (g_lpNtDelay && eip >= g_lpNtDelay && eip < g_lpNtDelay + 24) return true;
    return false;
}

static DWORD WINAPI LpWatch(void*) {
    HANDLE main = 0;
    DWORD mainId = 0;
    for (;;) {
        Sleep(1);
        if (!g_lpHavePage || !(g_lpUp || g_lpHold) || g_lpBusy || g_lpGuard) continue;
        const double now = LpNow();
        if (now - g_lpLast < LP_STEP) continue;
        if (g_lpHold && now - g_lpHoldAt > LP_HOLD_MAX) continue;
        const DWORD id = g_lpThread;
        if (!id) continue;
        if (id != mainId) {
            if (main) CloseHandle(main);
            main = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id);
            mainId = id;
        }
        if (!main || SuspendThread(main) == (DWORD)-1) continue;
        CONTEXT c;
        memset(&c, 0, sizeof c);
        c.ContextFlags = CONTEXT_CONTROL;
        BYTE* rd = g_lpRenDev;
        IDirect3DDevice9* d = rd ? *(IDirect3DDevice9**)(rd + LP_RENDEV_D3D) : 0;
        if (GetThreadContext(main, &c) && LpSafeSpot((const BYTE*)c.Eip) && !g_lpBusy && !g_lpGuard && !g_lpInScene &&
            g_lpHavePage && (g_lpUp || g_lpHold) && d && d == g_lpPageDev && d->TestCooperativeLevel() == D3D_OK)
            LpPresentPage(rd, d, true);
        ResumeThread(main);
    }
    return 0;
}

static void LoadingPump_Tick() {
    if (g_lpHavePage && !g_lpBusy && GetCurrentThreadId() == g_lpThread) LpPump();
}

static void __attribute__((thiscall)) H_LpDisplay(void* screen, const void* map) {
    LpGuard guard;
    if (g_lpScreen && screen != g_lpScreen) LpEnd();
    o_LpDisplay(screen, map);   // Enhanced SCCT's hook (it only notes the video), then the game's
    char path[MAX_PATH];
    LvPathFor(map, path);
    if (!path[0]) {
        if (g_ldvPath[0]) LvClose();
    } else if (_stricmp(path, g_ldvPath)) {
        if (g_ldvPath[0]) LvClose();
        strcpy(g_ldvPath, path);   // opened at the first present that shows it
        g_ldvFailed = 0;
    }   // the same map's video: carried on
    if (!g_lpHold) g_lpHavePage = 0;   // its page is taken from the game's next present (a held one stays)
    g_lpScreen = screen;
}

// The screen goes, the load may not: its last page is held (with the video) until a loading
// screen is shown again or the game draws something else.
static void* __attribute__((thiscall)) H_LpDtor(void* screen, BYTE flags) {
    LpGuard guard;
    if (screen == g_lpScreen) {
        g_lpUp = 0;
        if (g_lpHavePage && g_ldvPath[0]) {
            if (!g_lpHold) { g_lpHold = 1; g_lpHoldAt = LpNow(); }
        } else {
            LpEnd();
        }
        g_lpScreen = 0;
    }
    return o_LpDtor(screen, flags);
}

// ---- is the loading page still what the game draws? A 32x32 average of the page's text panel
// (right of the picture box), taken from the game's presents of the loading screen a few times a
// second, compared with the same of the back buffer (mean difference per channel under 6 of 255;
// the game's frames differ by about 70). Only within LP_PAGE_AFTER of the screen last shown, so
// the cost (a small copy read back) is a few frames at most.
static const double LP_PAGE_AFTER = 0.5;
static const UINT LP_SIG = 32;
static const float LP_SIG_L = 330.0f, LP_SIG_T = 150.0f, LP_SIG_R = 620.0f, LP_SIG_B = 330.0f;   // 640x480 page units
static IDirect3DSurface9* g_lpSigPatch;   // the panel at back buffer size (a resolve when multisampled)
static IDirect3DSurface9* g_lpSigRT;      // 32x32
static IDirect3DSurface9* g_lpSigSys;     // 32x32, read back
static IDirect3DDevice9*  g_lpSigDev;
static RECT  g_lpSigRect;
static DWORD g_lpSigRef[LP_SIG * LP_SIG];
static int   g_lpSigHave;

static void LpSigRelease() {
    if (g_lpSigPatch) { g_lpSigPatch->Release(); g_lpSigPatch = 0; }
    if (g_lpSigRT) { g_lpSigRT->Release(); g_lpSigRT = 0; }
    if (g_lpSigSys) { g_lpSigSys->Release(); g_lpSigSys = 0; }
    g_lpSigDev = 0;
    g_lpSigHave = 0;
}

static bool LpSigTake(IDirect3DDevice9* d, BYTE* rd, DWORD* out) {
    float x0, y0, x1, y1;   // the picture box gives the page's scale and left edge
    if (!LvBox(rd, x0, y0, x1, y1)) return false;
    const float s = (x1 - x0) / (LV_BOX_R - LV_BOX_L), left = x0 - LV_BOX_L * s;
    IDirect3DSurface9* bb = 0;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return false;
    D3DSURFACE_DESC bd;
    bb->GetDesc(&bd);
    RECT r = {(LONG)(left + LP_SIG_L * s), (LONG)(LP_SIG_T * s), (LONG)(left + LP_SIG_R * s), (LONG)(LP_SIG_B * s)};
    if (r.left < 0) r.left = 0;
    if (r.top < 0) r.top = 0;
    if (r.right > (LONG)bd.Width) r.right = bd.Width;
    if (r.bottom > (LONG)bd.Height) r.bottom = bd.Height;
    bool ok = (bd.Format == D3DFMT_X8R8G8B8 || bd.Format == D3DFMT_A8R8G8B8) && r.right - r.left >= (LONG)LP_SIG &&
              r.bottom - r.top >= (LONG)LP_SIG;
    if (ok && (g_lpSigDev != d || memcmp(&r, &g_lpSigRect, sizeof r))) {
        LpSigRelease();
        ok = SUCCEEDED(d->CreateRenderTarget(r.right - r.left, r.bottom - r.top, bd.Format, D3DMULTISAMPLE_NONE, 0, FALSE,
                                             &g_lpSigPatch, 0)) &&
             SUCCEEDED(d->CreateRenderTarget(LP_SIG, LP_SIG, bd.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &g_lpSigRT, 0)) &&
             SUCCEEDED(d->CreateOffscreenPlainSurface(LP_SIG, LP_SIG, bd.Format, D3DPOOL_SYSTEMMEM, &g_lpSigSys, 0));
        if (ok) { g_lpSigDev = d; g_lpSigRect = r; }
        else LpSigRelease();
    }
    D3DLOCKED_RECT lr;
    ok = ok && SUCCEEDED(d->StretchRect(bb, &r, g_lpSigPatch, 0, D3DTEXF_NONE)) &&
         SUCCEEDED(d->StretchRect(g_lpSigPatch, 0, g_lpSigRT, 0, D3DTEXF_LINEAR)) &&
         SUCCEEDED(d->GetRenderTargetData(g_lpSigRT, g_lpSigSys)) && SUCCEEDED(g_lpSigSys->LockRect(&lr, 0, D3DLOCK_READONLY));
    if (ok) {
        for (UINT y = 0; y < LP_SIG; y++) memcpy(out + y * LP_SIG, (BYTE*)lr.pBits + y * lr.Pitch, LP_SIG * 4);
        g_lpSigSys->UnlockRect();
    }
    bb->Release();
    return ok;
}

// The back buffer's panel matches the loading page's (mean difference per channel under 6 of 255).
static bool LpLooksLikePage(IDirect3DDevice9* d, BYTE* rd) {
    static DWORD now[LP_SIG * LP_SIG];
    if (!g_lpSigHave || !LpSigTake(d, rd, now)) return false;
    double sum = 0;
    for (UINT i = 0; i < LP_SIG * LP_SIG; i++)
        for (int c = 0; c < 24; c += 8) sum += abs((int)((now[i] >> c) & 0xFF) - (int)((g_lpSigRef[i] >> c) & 0xFF));
    return sum / (LP_SIG * LP_SIG * 3) < 6.0;
}

static double g_lpSigAt;   // the reference panel was last taken

// The game's own presents: the page is kept while the loading screen is up, and the video drawn on it.
static void __attribute__((thiscall)) H_LpPresent(void* renDev, void* viewport, int force) {
    LpGuard guard;
    if (g_lpBusy || !viewport) { o_LpPresent(renDev, viewport, force); return; }
    IDirect3DDevice9* d = *(IDirect3DDevice9**)((BYTE*)renDev + LP_RENDEV_D3D);
    if (g_lpScreen && LpScreenUp()) {
        g_lpHold = 0;
        if (d && d->TestCooperativeLevel() == D3D_OK) {
            HookVtbl(*(void***)d, 41, (void*)H_LpBeginScene, (void**)&o_LpBeginScene);
            HookVtbl(*(void***)d, 42, (void*)H_LpEndScene, (void**)&o_LpEndScene);
            g_lpRenDev = (BYTE*)renDev;
            g_lpViewport = viewport;
            g_lpForce = force;
            g_lpThread = GetCurrentThreadId();
            g_internal = true;
            LpCapture(d);
            if (LpNow() - g_lpSigAt > 0.25 && LpSigTake(d, (BYTE*)renDev, g_lpSigRef)) {   // a few times a second
                g_lpSigHave = 1;
                g_lpSigAt = LpNow();
            }
            LvDraw(d, (BYTE*)renDev, true);
            g_lpUp = 1;
            g_internal = false;
        }
        g_lpBusy = 1;   // the game's own present: no extra one from inside it
        o_LpPresent(renDev, viewport, force);
        g_lpBusy = 0;
        g_lpLast = LpNow();
        return;
    }
    // The screen no longer counts as shown (at the key that ends the load, and for single frames
    // during it), but the game still draws its page: the video goes on, only shortly after the
    // screen was last shown and only when the frame still has the loading page's text panel.
    if (g_ldvPath[0] && g_ldvBink && LpNow() - g_lpTopAt <= LP_PAGE_AFTER && d &&
        d->TestCooperativeLevel() == D3D_OK && LpLooksLikePage(d, (BYTE*)renDev)) {
        g_internal = true;
        LvDraw(d, (BYTE*)renDev, false);
        g_internal = false;
        o_LpPresent(renDev, viewport, force);
        return;
    }
    // the game draws something else: a held page ends, the video closes once off screen long enough
    g_lpUp = 0;
    if (g_lpHold) LpEnd();
    if (g_ldvPath[0] && g_ldvBink && LpNow() - g_ldvLastShown > LV_CLOSE_AFTER) LvClose();
    o_LpPresent(renDev, viewport, force);
}

static BOOL WINAPI H_LpReadFile(HANDLE f, LPVOID buf, DWORD n, LPDWORD got, LPOVERLAPPED ov) {
    BOOL r = o_LpReadFile(f, buf, n, got, ov);
    LoadingPump_Tick();
    return r;
}

template <class T> static bool LvExport(HMODULE m, const char* name, T& fn) {
    fn = (T)GetProcAddress(m, name);
    return fn != 0;
}

// A module's sections with all these characteristics (e.g. IMAGE_SCN_MEM_EXECUTE): their ranges.
static bool LpSections(HMODULE m, DWORD flags, std::vector<std::pair<BYTE*, BYTE*>>& out) {
    out.clear();
    if (!m) return false;
    BYTE* base = (BYTE*)m;
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++)
        if ((sec[i].Characteristics & flags) == flags && sec[i].Misc.VirtualSize)
            out.push_back({base + sec[i].VirtualAddress, base + sec[i].VirtualAddress + sec[i].Misc.VirtualSize});
    return !out.empty();
}

// The module a piece of code is in (0: not code of a module), and its file name.
static HMODULE LpCodeModule(DWORD a, char* name = 0, int n = 0) {
    MEMORY_BASIC_INFORMATION mi;
    if (!a || !VirtualQuery((void*)a, &mi, sizeof mi) || mi.State != MEM_COMMIT || mi.Type != MEM_IMAGE ||
        !(mi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
        return 0;
    HMODULE m = 0;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)a, &m) || !m)
        return 0;
    if (name) {
        char path[MAX_PATH];
        name[0] = 0;
        if (GetModuleFileNameA(m, path, MAX_PATH)) {
            const char* b = strrchr(path, '\\');
            snprintf(name, n, "%s", b ? b + 1 : path);
        }
    }
    return m;
}

static bool LpIsPlugin(HMODULE m) {                 // an .asi (the ASI loader's plugins)
    char path[MAX_PATH];
    const DWORD n = m ? GetModuleFileNameA(m, path, MAX_PATH) : 0;
    return n > 4 && !_stricmp(path + n - 4, ".asi");
}

// What H_LpPresent calls on to: the slot as found, without Enhanced SCCT's video hook (the video is
// played here).
//   - Enhanced SCCT's hook in the slot: the game's Present.
//   - other mods' hooks in front of it (SCCTMinimap.asi and SCCTLiveStats.asi draw there): the
//     first of them, so they all still draw. Each keeps the next hook in its own data: the chain is
//     followed through them (in each, the only pointer into another plugin's code, or into Enhanced
//     SCCT's), and the last one's pointer to Enhanced SCCT's hook is set to the game's Present. Not
//     found: the chain as it is (Enhanced SCCT's video then also drawn at the loading screen's own
//     presents).
static DWORD LpPresentNext(DWORD slot, DWORD stock) {
    HMODULE enh = GetModuleHandleA("EnhancedSCCT.asi");
    std::vector<std::pair<BYTE*, BYTE*>> code;
    LpSections(enh, IMAGE_SCN_MEM_EXECUTE, code);
    auto inEnh = [&](DWORD a) {
        for (const auto& c : code) if ((BYTE*)a >= c.first && (BYTE*)a < c.second) return true;
        return false;
    };
    if (slot == stock || inEnh(slot)) return stock;
    std::string names;
    bool cut = false;
    DWORD hook = slot;
    for (int depth = 0; depth < 8 && !cut; depth++) {
        char name[MAX_PATH];
        HMODULE mod = LpCodeModule(hook, name, sizeof name);
        if (!mod || mod == enh || !LpIsPlugin(mod)) break;
        names += names.empty() ? name : std::string(", ") + name;
        std::vector<std::pair<BYTE*, BYTE*>> data;
        DWORD *toEnh = 0, *toNext = 0;
        int nEnh = 0, nNext = 0;
        if (LpSections(mod, IMAGE_SCN_MEM_WRITE, data))
            for (const auto& s : data)
                for (DWORD* p = (DWORD*)(((DWORD)s.first + 3) & ~3u); (BYTE*)(p + 1) <= s.second; p++) {
                    if (inEnh(*p)) { toEnh = p; nEnh++; continue; }
                    HMODULE m = *p >= 0x10000 ? LpCodeModule(*p) : 0;
                    if (m && m != mod && m != enh && LpIsPlugin(m)) { toNext = p; nNext++; }
                }
        if (nEnh == 1 && nNext == 0) { WriteMem((DWORD)toEnh, &stock, 4); cut = true; }
        else if (nEnh == 0 && nNext == 1) hook = *toNext;
        else break;
    }
    RLog("loading video: hooked in front of Enhanced SCCT and kept: %s (Enhanced SCCT's video hook %s)",
         names.empty() ? "another module" : names.c_str(), cut ? "left out" : "kept too");
    return slot;
}

static void ApplyLoadingPump() {
    if (!g_cfg.enhanced || !GetModuleHandleA("EnhancedSCCT.asi")) return;
    DWORD* dtor = (DWORD*)VA(LP_VT_SCREEN_DTOR);
    DWORD* disp = (DWORD*)VA(LP_VT_SCREEN_DISPLAY);
    DWORD* pres = (DWORD*)VA(LP_VT_RENDEV_PRESENT);
    BYTE stock[4];
    HMODULE bink = GetModuleHandleA("binkw32.dll");
    if (!*dtor || !*disp || !*pres || !*(DWORD*)VA(LP_IAT_READFILE) || !*(DWORD*)VA(LP_IAT_BINKOPEN) ||
        !ExeFileBytes(LP_VT_RENDEV_PRESENT, stock, 4) || !bink ||
        !LvExport(bink, "_BinkOpen@8", lv_Open) || !LvExport(bink, "_BinkClose@4", lv_Close) ||
        !LvExport(bink, "_BinkDoFrame@4", lv_DoFrame) || !LvExport(bink, "_BinkNextFrame@4", lv_NextFrame) ||
        !LvExport(bink, "_BinkWait@4", lv_Wait) || !LvExport(bink, "_BinkCopyToBuffer@28", lv_Copy) ||
        !LvExport(bink, "_BinkSetSoundTrack@8", lv_SetTrack) || !LvExport(bink, "_BinkDX9SurfaceType@4", lv_SurfType) ||
        !LvExport(bink, "_BinkSetVolume@12", lv_SetVolume) || !LvExport(bink, "_BinkGoto@12", lv_Goto)) {
        RLog("loading video: slots or Bink not found, Enhanced SCCT plays the video only at the load steps");
        return;
    }
    InitializeCriticalSection(&g_ldvLock);
    o_LpDtor = (LpDtorFn)*dtor;
    o_LpDisplay = (LpDisplayFn)*disp;
    o_LpPresent = (LpPresentFn)LpPresentNext(*pres, VA(*(DWORD*)stock));   // (Enhanced SCCT's video hook skipped)
    DWORD f;
    f = (DWORD)H_LpDtor;    WriteMem((DWORD)dtor, &f, 4);
    f = (DWORD)H_LpDisplay; WriteMem((DWORD)disp, &f, 4);
    f = (DWORD)H_LpPresent; WriteMem((DWORD)pres, &f, 4);
    HookIat(LP_IAT_READFILE, (void*)H_LpReadFile, (void**)&o_LpReadFile);
    HookIat(LP_IAT_BINKOPEN, (void*)H_LvGameBinkOpen, (void**)&o_LvGameBinkOpen);
    const BYTE* exe = (const BYTE*)GetModuleHandleA(NULL);
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(exe + ((const IMAGE_DOS_HEADER*)exe)->e_lfanew);
    g_lpExeLo = exe;
    g_lpExeHi = exe + nt->OptionalHeader.SizeOfImage;
    HMODULE self = 0;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)&LpWatch, &self) && self) {
        const IMAGE_NT_HEADERS* snt =
            (const IMAGE_NT_HEADERS*)((const BYTE*)self + ((const IMAGE_DOS_HEADER*)self)->e_lfanew);
        g_lpSelfLo = (const BYTE*)self;
        g_lpSelfHi = (const BYTE*)self + snt->OptionalHeader.SizeOfImage;
    }
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    g_lpNtRead = ntdll ? (const BYTE*)GetProcAddress(ntdll, "NtReadFile") : 0;
    g_lpNtDelay = ntdll ? (const BYTE*)GetProcAddress(ntdll, "NtDelayExecution") : 0;
    HANDLE t = CreateThread(0, 0, LpWatch, 0, 0, 0);
    if (t) CloseHandle(t);
    RLog("loading video: played here through the whole load, with extra presents while the map loads%s",
         t ? "" : " (no timer thread: only at file reads and textures)");
}
