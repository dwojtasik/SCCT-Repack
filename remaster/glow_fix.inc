// ------------------------------------------------------------------------------------------------
// glow_fix.inc - Direct3D-level glow fix for every post-process path (SM3 HDR on / off, vision modes).
//
// The game's glow render targets are identified when they are created (return address of the
// CreateTexture call inside the render-target setup at 0x10C8ADE0):
//   SOURCE : full-res scene copies the glow is built from
//   TOP    : the 256x256 glow base levels and the 256x600 intermediate
//   CHAIN  : all glow levels
// Two fixes are applied on the fly:
//   PREFILTER   - a draw into a TOP target sampling a SOURCE texture (or a CHAIN level much larger than
//                 the target) gets an anti-aliased copy already reduced to the target size.
//   RECONSTRUCT - a draw into a large target (> 512 px) sampling a CHAIN texture gets a cubic B-spline
//                 upsampled copy at half the target resolution.
//   THERMAL     - in the thermal vision sum, the stock 64 / 32 levels are replaced by levels rebuilt
//                 from its Size/2 level at Size/4 and Size/8 (see GetThermalLevel).
// The game's own glow shaders keep running on the replaced textures.
// ------------------------------------------------------------------------------------------------
#include <map>
#include <set>
#include <algorithm>

typedef IDirect3D9* (WINAPI* Direct3DCreate9_t)(UINT);
typedef HRESULT (__stdcall* CreateDevice_t)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
typedef HRESULT (__stdcall* Present_t)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
typedef HRESULT (__stdcall* CreateTexture_t)(IDirect3DDevice9*, UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, IDirect3DTexture9**, HANDLE*);
typedef HRESULT (__stdcall* StretchRect_t)(IDirect3DDevice9*, IDirect3DSurface9*, const RECT*, IDirect3DSurface9*, const RECT*, D3DTEXTUREFILTERTYPE);
typedef HRESULT (__stdcall* SetRenderTarget_t)(IDirect3DDevice9*, DWORD, IDirect3DSurface9*);
typedef HRESULT (__stdcall* SetDepthStencil_t)(IDirect3DDevice9*, IDirect3DSurface9*);
typedef HRESULT (__stdcall* SetTexture_t)(IDirect3DDevice9*, DWORD, IDirect3DBaseTexture9*);
typedef HRESULT (__stdcall* DrawPrimitive_t)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT);
typedef HRESULT (__stdcall* DrawIndexedPrimitive_t)(IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
typedef HRESULT (__stdcall* DrawPrimitiveUP_t)(IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, const void*, UINT);
typedef HRESULT (__stdcall* CreatePS_t)(IDirect3DDevice9*, const DWORD*, IDirect3DPixelShader9**);
typedef HRESULT (__stdcall* SetPS_t)(IDirect3DDevice9*, IDirect3DPixelShader9*);

static Direct3DCreate9_t      o_Direct3DCreate9;
static CreateDevice_t         o_CreateDevice;
static Present_t              o_Present;
static CreateTexture_t        o_CreateTexture;
static StretchRect_t          o_StretchRect;
static SetRenderTarget_t      o_SetRenderTarget;
static SetDepthStencil_t      o_SetDepthStencilSurface;
static SetTexture_t           o_SetTexture;
static DrawPrimitive_t        o_DrawPrimitive;
static DrawIndexedPrimitive_t o_DrawIndexedPrimitive;
static DrawPrimitiveUP_t      o_DrawPrimitiveUP;
static CreatePS_t             o_CreatePS;
static SetPS_t                o_SetPS;
typedef HRESULT (__stdcall* SetViewport_t)(IDirect3DDevice9*, const D3DVIEWPORT9*);
typedef HRESULT (__stdcall* SetScissorRect_t)(IDirect3DDevice9*, const RECT*);
static SetViewport_t          o_SetViewport;
static SetScissorRect_t       o_SetScissorRect;
// reflections.inc: the floor reflection drawn into its own target
static HRESULT __stdcall H_SetViewport(IDirect3DDevice9* d, const D3DVIEWPORT9* vp);
static HRESULT __stdcall H_SetScissorRect(IDirect3DDevice9* d, const RECT* r);
static IDirect3DSurface9* Refl_MapRT(IDirect3DSurface9* s);
static IDirect3DSurface9* Refl_MapDS(IDirect3DSurface9* s);
static void Refl_OnPresent(IDirect3DDevice9* d);
static HRESULT Refl_CreatePS(IDirect3DDevice9* d, const DWORD* f, IDirect3DPixelShader9** p,
                             HRESULT (__stdcall* create)(IDirect3DDevice9*, const DWORD*, IDirect3DPixelShader9**));
static void Refl_OnSetPS(IDirect3DDevice9* d, void* p);
static int  Refl_Drawing();
static bool Refl_MapCopy(IDirect3DDevice9* d, IDirect3DSurface9** s, IDirect3DSurface9** ds);
static IDirect3DBaseTexture9* Refl_MapTex(DWORD st, IDirect3DBaseTexture9* t);
static bool Refl_ProbeBegin(IDirect3DDevice9* d);
static void Refl_OnDraw(IDirect3DDevice9* d);
static void Refl_ProbeEnd(IDirect3DDevice9* d);
// ocean.inc: the sea drawn by ours in place of the game's; the caustics' texture swapped for ours
static bool Ocean_Draw(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT base, UINT minIdx, UINT nv, UINT si, UINT pc);
static bool Ocean_MirrorBegin(IDirect3DDevice9* d);   // (ocean.inc: the mirrored sky box's draws)
static void Ocean_MirrorEnd(IDirect3DDevice9* d);
static void Ocean_OnCreatePS(void* p, const DWORD* f);
static IDirect3DBaseTexture9* Ocean_MapTex(IDirect3DDevice9* d, IDirect3DBaseTexture9* t);
static void Dof_OnDraw();   // dof.inc: the draws a depth-stencil of ours is drawn with

// ---------------------------------------------------------------------------- render target roles
enum Role { R_SOURCE = 1, R_TOP = 2, R_CHAIN = 4 };

struct RTInfo {
    DWORD caller; int role;
    IDirect3DTexture9* tex; IDirect3DSurface9* surf; UINT w, h; D3DFORMAT fmt; DWORD version;
};

static RTInfo g_rts[] = {
    {0x10C8B2D8, R_SOURCE},            // scene copy
    {0x10C8AFE8, R_SOURCE},            // HDR scene
    {0x10C8B046, R_SOURCE},            // SM2 scene copies
    {0x10C8B078, R_SOURCE},
    {0x10C8B385, R_TOP},               // 256x600 intermediate
    {0x10C8B3BD, R_TOP | R_CHAIN},     // chain A: 256, 128, 64, 32, 16
    {0x10C8B3E4, R_CHAIN},
    {0x10C8B405, R_CHAIN},
    {0x10C8B426, R_CHAIN},
    {0x10C8B447, R_CHAIN},
    {0x10C8B46E, R_TOP | R_CHAIN},     // chain B: 256, 128, 64, 32
    {0x10C8B495, R_CHAIN},
    {0x10C8B4B6, R_CHAIN},
    {0x10C8B4D7, R_CHAIN},
    {0x10C8B339, R_TOP | R_CHAIN},     // 256x256 FP16 target: vision modes, SM3 soft shadows (+4C04, see below)
};
enum { NRT = sizeof(g_rts) / sizeof(g_rts[0]) };

static RTInfo* RTByTex(IDirect3DBaseTexture9* t) {
    if (!t) return 0;
    for (RTInfo& r : g_rts) if (r.tex == (IDirect3DTexture9*)t) return &r;
    return 0;
}

static RTInfo* RTBySurf(IDirect3DSurface9* s) {
    if (!s) return 0;
    for (RTInfo& r : g_rts) if (r.surf == s) return &r;
    return 0;
}

// ---------------------------------------------------------------------------- caches
struct PrefOut { RTInfo* src; UINT tw, th; DWORD frame, ver; Level L; };
struct Pyramid { RTInfo* src; DWORD frame, ver; int n; Level P[MAXL]; };
struct UpCache { RTInfo* src; UINT tw, th; DWORD frame, ver; Level L; };
enum { MAXPYR = 4, MAXPREF = 8, MAXUP = 16 };
static Pyramid g_pyr[MAXPYR];
static PrefOut g_pref[MAXPREF];
static UpCache g_up[MAXUP];
struct ThermalLevel { RTInfo* src; DWORD frame, ver; UINT tw, th; Level D, U; };   // GetThermalLevel
static ThermalLevel g_thLv[2];
static Level g_ssH, g_ssV;                      // soft shadows: the frame's shadow term blurred across, then down
static IDirect3DPixelShader9 *g_psSoftH, *g_psSoftV, *g_psSoftComp;
static bool g_psSoftFailed;
static IDirect3DTexture9* g_softTarget;         // the soft shadow target (+4C04) at any size, and its
static IDirect3DSurface9* g_softTargetSurf;     // surface: only compared, set whenever the game makes it

static DWORD                  g_frameNo;
static IDirect3DSurface9*     g_curDS;   // depth-stencil the game bound (dof.inc may bind its own)
static bool                   g_thermalSum;   // inside the thermal vision sum draw (pyramid.inc)
static IDirect3DSurface9*     g_curRT;
static UINT                   g_curRTw, g_curRTh;
static IDirect3DBaseTexture9* g_curTex[8];
static void*                  g_curPS;
static bool                   g_upFp16Failed;
static std::map<void*, DWORD> g_psSamplers;   // pixel shader -> mask of sampler stages it reads

// Smoke over lights ([Fixes] FixParticleSorting): the glow is built from the lights alone, before
// the level's translucent things are drawn, and added over the whole frame at the end, so smoke
// did not hide a light's glow. Each smoke draw (particles, alpha blended, normal view: flagged by
// particle_sort.inc) is drawn again into a mask of the frame's size, its alpha building up as
// layers of smoke do (a + m - a m, depth tested as the smoke itself). The next glow reduction from
// the scene copy (GetPrefiltered) takes the mask off its source: the glow of a light behind smoke
// is dimmed as the light is (one frame late: the glow is built before the smoke is drawn). With
// MSAA the mask is drawn multisampled, as the frame and its depth are, and resolved for the glow.
static Level  g_smokeMask;
static DWORD  g_smokeMaskFrame;            // frame the mask was drawn in (0: none)
static IDirect3DSurface9* g_smokeMaskMS;   // a multisampled frame (MSAA): the mask drawn here (its depth-
static D3DMULTISAMPLE_TYPE g_smokeMaskMST; //   stencil is multisampled too), resolved into g_smokeMask
static DWORD  g_smokeMaskMSQ;
static bool   g_smokeMaskResolve;          // drawn into since it was last resolved
static IDirect3DPixelShader9* g_psDownSmoke;
static bool   g_psDownSmokeFailed;

static void FreeLevel(Level& L) { REL(L.surf); REL(L.tex); L.w = L.h = 0; }

static void GlowFix_Release() {
    for (Pyramid& p : g_pyr) { for (Level& L : p.P) FreeLevel(L); p.src = 0; p.n = 0; }
    for (PrefOut& p : g_pref) { FreeLevel(p.L); p.src = 0; }
    for (UpCache& u : g_up) { FreeLevel(u.L); u.src = 0; }
    for (ThermalLevel& t : g_thLv) { FreeLevel(t.D); FreeLevel(t.U); t.src = 0; }
    FreeLevel(g_ssH); FreeLevel(g_ssV);
    REL(g_psSoftH); REL(g_psSoftV); REL(g_psSoftComp);
    FreeLevel(g_smokeMask); REL(g_smokeMaskMS); REL(g_psDownSmoke); g_smokeMaskFrame = 0;
    g_smokeMaskResolve = false;
}

static bool EnsureLevel(Level& L, UINT w, UINT h, D3DFORMAT fmt) {
    if (L.tex && L.w == w && L.h == h) {
        D3DSURFACE_DESC d;
        L.tex->GetLevelDesc(0, &d);
        if (d.Format == fmt) return true;
    }
    FreeLevel(L);
    if (FAILED(g_b.dev->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, fmt, D3DPOOL_DEFAULT, &L.tex, 0))) { L.tex = 0; return false; }
    L.tex->GetSurfaceLevel(0, &L.surf);
    L.w = w; L.h = h;
    return true;
}

// ---------------------------------------------------------------------------- own passes
static IDirect3DSurface9 *g_saveRT, *g_saveDS;

static bool BeginOwnPasses(IDirect3DDevice9* d) {
    if (!Common_Ensure(d)) return false;
    g_internal = true;
    d->GetRenderTarget(0, &g_saveRT);
    d->GetDepthStencilSurface(&g_saveDS);
    g_b.sb->Capture();
    SetCommonState(d);
    return true;
}

static void EndOwnPasses(IDirect3DDevice9* d) {
    d->SetRenderTarget(0, g_saveRT);
    d->SetDepthStencilSurface(g_saveDS);
    g_b.sb->Apply();
    REL(g_saveRT); REL(g_saveDS);
    g_internal = false;
}

// The smoke mask to take off a reduction of 'src' (a scene copy of its size, drawn in this frame or
// the last one), with its shader made.
static IDirect3DTexture9* SmokeMaskFor(IDirect3DDevice9* d, RTInfo* src) {
    if (!g_smokeMaskFrame || g_frameNo - g_smokeMaskFrame > 1 || !g_smokeMask.tex || !(src->role & R_SOURCE) ||
        g_smokeMask.w != src->w || g_smokeMask.h != src->h)
        return 0;
    if (!g_psDownSmoke && !g_psDownSmokeFailed) {
        g_psDownSmokeFailed = !MakePS(d, HLSL_DOWN_SMOKE, &g_psDownSmoke);
        if (g_psDownSmokeFailed) { g_psDownSmoke = 0; RLog("smoke: mask shader not made (smoke leaves the glow)"); }
    }
    if (g_smokeMaskResolve && g_smokeMaskMS) {
        const bool wasInternal = g_internal;
        g_internal = true;
        d->StretchRect(g_smokeMaskMS, 0, g_smokeMask.surf, 0, D3DTEXF_NONE);
        g_internal = wasInternal;
    }
    g_smokeMaskResolve = false;
    return g_psDownSmoke ? g_smokeMask.tex : 0;
}

// A smoke draw, drawn again into the mask (after the game's own draw, in its own states but the
// target, the colour writes and the blend).
template <class F>
static void SmokeMirror(IDirect3DDevice9* d, F draw) {
    // (the mask is read only by the remastered glow's reduction of the scene; its targets are made
    // with the common passes' device. Not in reflections.inc's views: their smoke, mirrored and at
    // their size, took the glow off the view's lights where it lay on the screen.)
    if (!g_cfg.enabled || !g_cfg.fixDownsample || Refl_Drawing() || !Common_Ensure(d)) return;
    DWORD blend = 0, sb = 0, db = 0;
    d->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    d->GetRenderState(D3DRS_SRCBLEND, &sb);
    d->GetRenderState(D3DRS_DESTBLEND, &db);
    if (!blend || sb != D3DBLEND_SRCALPHA || db != D3DBLEND_INVSRCALPHA) return;   // (only smoke-like blends)
    IDirect3DSurface9* rt = 0;
    if (FAILED(d->GetRenderTarget(0, &rt)) || !rt) return;
    D3DSURFACE_DESC rd;
    rt->GetDesc(&rd);
    if (rd.Width <= 512 || !EnsureLevel(g_smokeMask, rd.Width, rd.Height, D3DFMT_A8R8G8B8)) { rt->Release(); return; }
    IDirect3DSurface9* target = g_smokeMask.surf;
    if (rd.MultiSampleType != D3DMULTISAMPLE_NONE) {
        if (g_smokeMaskMS) {                         // (made again for another size or MSAA level)
            D3DSURFACE_DESC md;
            g_smokeMaskMS->GetDesc(&md);
            if (md.Width != rd.Width || md.Height != rd.Height || g_smokeMaskMST != rd.MultiSampleType ||
                g_smokeMaskMSQ != rd.MultiSampleQuality)
                REL(g_smokeMaskMS);
        }
        if (!g_smokeMaskMS &&
            FAILED(d->CreateRenderTarget(rd.Width, rd.Height, D3DFMT_A8R8G8B8, rd.MultiSampleType, rd.MultiSampleQuality,
                                         FALSE, &g_smokeMaskMS, 0))) {
            g_smokeMaskMS = 0;
            rt->Release();
            return;
        }
        g_smokeMaskMST = rd.MultiSampleType;
        g_smokeMaskMSQ = rd.MultiSampleQuality;
        target = g_smokeMaskMS;
        g_smokeMaskResolve = true;
    }
    D3DVIEWPORT9 vp;
    d->GetViewport(&vp);
    DWORD cw = 0, sep = 0, op = 0;
    d->GetRenderState(D3DRS_COLORWRITEENABLE, &cw);
    d->GetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, &sep);
    d->GetRenderState(D3DRS_BLENDOP, &op);
    g_internal = true;
    o_SetRenderTarget(d, 0, target);
    d->SetViewport(&vp);
    if (g_smokeMaskFrame != g_frameNo) {             // the first smoke of the frame: an empty mask
        d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
        D3DRECT all = {0, 0, (LONG)rd.Width, (LONG)rd.Height};
        D3DVIEWPORT9 full = {0, 0, rd.Width, rd.Height, 0.0f, 1.0f};
        d->SetViewport(&full);
        d->Clear(1, &all, D3DCLEAR_TARGET, 0, 1.0f, 0);
        d->SetViewport(&vp);
        g_smokeMaskFrame = g_frameNo;
    }
    d->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_ALPHA);
    d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_INVDESTALPHA);  // m' = a (1 - m) + m
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    draw();
    d->SetRenderState(D3DRS_SRCBLEND, sb);
    d->SetRenderState(D3DRS_DESTBLEND, db);
    d->SetRenderState(D3DRS_BLENDOP, op);
    d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, sep);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, cw);
    o_SetRenderTarget(d, 0, rt);
    d->SetViewport(&vp);
    g_internal = false;
    rt->Release();
}

// Anti-aliased reduction of 'src' to exactly tw x th (progressive 13-tap).
static IDirect3DTexture9* GetPrefiltered(IDirect3DDevice9* d, RTInfo* src, UINT tw, UINT th, bool& begun) {
    for (PrefOut& p : g_pref)
        if (p.src == src && p.tw == tw && p.th == th && p.frame == g_frameNo && p.ver == src->version && p.L.tex) return p.L.tex;
    if (!begun) { if (!BeginOwnPasses(d)) return 0; begun = true; }

    IDirect3DTexture9* smoke = SmokeMaskFor(d, src);   // (0: no smoke in the last frames)
    Pyramid* py = 0;
    for (Pyramid& p : g_pyr) if (p.src == src) { py = &p; break; }
    if (!py) for (Pyramid& p : g_pyr) if (!p.src) { py = &p; break; }
    if (!py) py = &g_pyr[0];
    if (py->src != src || py->frame != g_frameNo || py->ver != src->version) {
        py->src = src; py->n = 0;
        UINT w = src->w, h = src->h, iw = w, ih = h;
        IDirect3DTexture9* in = src->tex;
        // halve while the next level is still >= 1.5x the target
        while (py->n < MAXL && (w + 1) / 2 * 2 >= tw * 3 && (h + 1) / 2 >= th / 2 && (w + 1) / 2 >= 2) {
            w = (w + 1) / 2; h = (h + 1) / 2;
            Level& L = py->P[py->n];
            if (!EnsureLevel(L, w, h, src->fmt)) { py->src = 0; return 0; }
            float c[4] = {1.0f / iw, 1.0f / ih, 1.0f / iw, 1.0f / ih};
            if (py->n == 0 && smoke) Pass(L.surf, w, h, g_psDownSmoke, in, smoke, c, 1);
            else Pass(L.surf, w, h, g_b.psDown, in, 0, c, 1);
            in = L.tex; iw = w; ih = h; py->n++;
        }
        py->frame = g_frameNo; py->ver = src->version;
    }

    PrefOut* po = 0;
    for (PrefOut& p : g_pref) if (p.src == src && p.tw == tw && p.th == th) { po = &p; break; }
    if (!po) for (PrefOut& p : g_pref) if (!p.src) { po = &p; break; }
    if (!po) po = &g_pref[0];
    if (!EnsureLevel(po->L, tw, th, src->fmt)) { po->src = 0; return 0; }
    IDirect3DTexture9* in = py->n ? py->P[py->n - 1].tex : src->tex;
    UINT iw = py->n ? py->P[py->n - 1].w : src->w, ih = py->n ? py->P[py->n - 1].h : src->h;
    float c[4] = {1.0f / iw, 1.0f / ih, 1.0f / iw, 1.0f / ih};
    if (!py->n && smoke) Pass(po->L.surf, tw, th, g_psDownSmoke, in, smoke, c, 1);
    else Pass(po->L.surf, tw, th, g_b.psDown, in, 0, c, 1);
    po->src = src; po->tw = tw; po->th = th; po->frame = g_frameNo; po->ver = src->version;
    return po->L.tex;
}

// Cubic B-spline upsample of a glow level to tw x th.
static IDirect3DTexture9* GetUpsampled(IDirect3DDevice9* d, RTInfo* src, UINT tw, UINT th, bool& begun) {
    for (UpCache& u : g_up)
        if (u.src == src && u.tw == tw && u.th == th && u.frame == g_frameNo && u.ver == src->version && u.L.tex) return u.L.tex;
    if (!begun) { if (!BeginOwnPasses(d)) return 0; begun = true; }

    UpCache* uc = 0;
    for (UpCache& u : g_up) if (u.src == src && u.tw == tw && u.th == th) { uc = &u; break; }
    if (!uc) for (UpCache& u : g_up) if (!u.src) { uc = &u; break; }
    if (!uc) uc = &g_up[0];
    D3DFORMAT uf = g_cfg.fp16 && !g_upFp16Failed ? D3DFMT_A16B16G16R16F : src->fmt;
    if (!EnsureLevel(uc->L, tw, th, uf)) {
        if (uf != src->fmt) g_upFp16Failed = true;
        if (uf == src->fmt || !EnsureLevel(uc->L, tw, th, src->fmt)) { uc->src = 0; return 0; }
    }
    float c[4] = {(float)src->w, (float)src->h, 1.0f / src->w, 1.0f / src->h};
    Pass(uc->L.surf, tw, th, g_b.psBicubic, src->tex, 0, c, 1);
    uc->src = src; uc->tw = tw; uc->th = th; uc->frame = g_frameNo; uc->ver = src->version;
    return uc->L.tex;
}

// Thermal vision sums four levels: Size, Size/2 and the stock 64 / 32 ones. Above Size 256 the last
// two keep the original game's wide reach around a much sharper image, so hot objects get a wide
// heat halo. They are rebuilt from the Size/2 level at Size/4 and Size/8 (13-tap reductions, as a
// stock chain would be at that size), then B-spline upsampled like every glow level: same shape and
// smoothness, but the halo's reach now follows Size like the first two levels.
// Alignment: the sum samples each level with an offset of its own (stock) texel size (vertex
// constants c20..c23 set in 0x10C96C60: 1/N, 1 + 1/N; the shift measured in game is one texel). A
// rebuilt level holds the Size/2 level's content, so its upsample is shifted by (one Size/2 texel -
// one stock texel) to land where that level does.

static IDirect3DTexture9* GetThermalLevel(IDirect3DDevice9* d, RTInfo* l1, RTInfo* stock, int i, UINT tw, UINT th,
                                          bool& begun) {
    ThermalLevel& t = g_thLv[i];
    if (t.src == l1 && t.tw == tw && t.th == th && t.frame == g_frameNo && t.ver == l1->version && t.U.tex) return t.U.tex;
    const ThermalLevel& t0 = g_thLv[0];             // Size/8 is reduced from Size/4 (stage 2, drawn first)
    if (i == 1 && !(t0.src == l1 && t0.frame == g_frameNo && t0.ver == l1->version && t0.D.tex)) return 0;
    if (!begun) { if (!BeginOwnPasses(d)) return 0; begun = true; }

    IDirect3DTexture9* in = i ? g_thLv[0].D.tex : l1->tex;
    UINT iw = i ? g_thLv[0].D.w : l1->w, ih = i ? g_thLv[0].D.h : l1->h;
    UINT w = (iw + 1) / 2, h = (ih + 1) / 2;
    D3DFORMAT uf = g_cfg.fp16 && !g_upFp16Failed ? D3DFMT_A16B16G16R16F : l1->fmt;
    if (!EnsureLevel(t.D, w, h, l1->fmt)) { t.src = 0; return 0; }
    if (!EnsureLevel(t.U, tw, th, uf)) {
        if (uf != l1->fmt) g_upFp16Failed = true;
        if (uf == l1->fmt || !EnsureLevel(t.U, tw, th, l1->fmt)) { t.src = 0; return 0; }
    }
    float c[4] = {1.0f / iw, 1.0f / ih, 1.0f / iw, 1.0f / ih};
    Pass(t.D.surf, w, h, g_b.psDown, in, 0, c, 1);
    float u[4] = {(float)w, (float)h, 1.0f / w, 1.0f / h};
    Pass(t.U.surf, tw, th, g_b.psBicubic, t.D.tex, 0, u, 1,
         1.0f / l1->w - 1.0f / stock->w, 1.0f / l1->h - 1.0f / stock->h);
    t.src = l1; t.tw = tw; t.th = th; t.frame = g_frameNo; t.ver = l1->version;
    return t.U.tex;
}

// Which texture stages does a pixel shader sample? (stale bindings on unused stages are ignored)
static DWORD SamplerMask(const DWORD* f) {
    DWORD ver = f[0], major = (ver >> 8) & 0xFF, mask = 0;
    if ((ver >> 16) != 0xFFFF) return 0xFF;
    int p = 1;
    for (int guard = 0; guard < 8192; guard++) {
        DWORD tok = f[p], op = tok & 0xFFFF;
        if (tok == 0x0000FFFF) break;
        if (op == 0xFFFE) { p += 1 + ((tok >> 16) & 0x7FFF); continue; }   // comment
        if (major >= 2) {
            DWORD len = (tok >> 24) & 0xF;
            if (op == 31 && len >= 2) {                                    // dcl s#
                DWORD r = f[p + 2], type = ((r >> 28) & 7) | ((r >> 8) & 0x18);
                if (type == 10) mask |= 1u << (r & 0x7FF);
            }
            p += 1 + len;
        } else {
            if (op == 81) { p += 6; continue; }                            // def: 4 raw floats
            int q = p + 1;
            while (f[q] >> 31) q++;
            if (op >= 64 && op <= 89 && q > p + 1) mask |= 1u << (f[p + 1] & 0x7);   // tex* ops name their stage
            p = q;
        }
    }
    return mask;
}

// ---------------------------------------------------------------------------- soft shadows
// FD3DRenderInterface slot 89 draws the soft shadows; its default Shader Model 3 path is the one
// blurred here (the other paths and slot 88, the older one, are left to the game). The frame holds
// each pixel's hard shadow term (alpha, from the shadow map test) and depth (rg); it is grabbed and
//   1. reduced into the 256x256 target +4C04 (x depth, yzw shadow) from 4 taps around each texel's
//      centre (a 4x4 px sample of its 15x8 px footprint at 3840x2160; Enhanced SCCT above High: up
//      to 2048x2048, smoothed back to the 256 footprint),
//   2. turned into a coarse mask of where the shadow is partial (Enhanced SCCT fills it),
//   3. composited over the screen: where the mask is set, 8 disk taps of +4C04 weighted by depth
//      (sat(w - dz^2)), blended with the hard term by distance; elsewhere hard term x +4C04.
// So the softening comes from a 256x256 grid sampled 8 times a pixel: its few taps alias (edges
// flicker as the view moves), its texels span silhouettes (light or shadow bleeds a texel around
// characters: halos, blocky edges where they stand near a wall) and its depth weight hardly tells
// surfaces apart.
// Our step 3: the hard term is blurred at full resolution, across then down (SoftBlur: 25 taps each,
// Gaussian), each tap weighted by how far its depth is from the plane of the pixel's own surface
// (depth + slope x distance, the slope taken on the side of the same surface), then blended with the
// hard term. Blur radius and blend are the game's (its disk radius and distance terms, read from step
// 3's constants). Steps 1 and 2 still run (unread; the game's step 3 is the fallback). All draws in
// both slots are kept from our glow filters.
static const DWORD SL_VTBL_SLOT88 = 0x11110EF8, SL_FUNC_SLOT88 = 0x10C9C360;   // vtable 0x11110D98
static const DWORD SL_VTBL_SLOT89 = 0x11110EFC, SL_FUNC_SLOT89 = 0x10C9CAE0;
typedef void (__thiscall* SoftLight_t)(void*);
static SoftLight_t o_SoftLight88, o_SoftLight89;
enum { SOFT_NONE, SOFT_GAME, SOFT_OURS };
static int g_softSlot;   // while the game draws its soft shadows: SOFT_OURS on the path we blur, else SOFT_GAME

// reflections.inc's views draw no soft shadows: their passes would write the 256x256 target the
// glow shares (+4C04) with the view's depth (red) mid-frame.
static void __fastcall H_SoftLight88(void* ri, void*) {
    if (Refl_Drawing()) return;
    g_softSlot = SOFT_GAME; o_SoftLight88(ri); g_softSlot = SOFT_NONE;
}
// Slot 89 dispatches by the render device (+0x1A4): below Shader Model 3 (+0x4D48 < 4) 0x10C974B0;
// Shader Model 3 by a flag (+0x4D4E, set at device init, flipped only by a console toggle): set,
// 0x10C98E50 (its step 2 mask: the 128x128 edge map), the path blurred here; clear, 0x10C98460
static void __fastcall H_SoftLight89(void* ri, void*) {
    if (Refl_Drawing()) return;
    const BYTE* rd = *(BYTE**)((BYTE*)ri + 0x1A4);
    g_softSlot = rd && *(const int*)(rd + 0x4D48) >= 4 && rd[0x4D4E] ? SOFT_OURS : SOFT_GAME;
    static int logged;
    if (g_softSlot != logged)
        RLog("soft shadows: %s", (logged = g_softSlot) == SOFT_OURS ? "Shader Model 3 path, blurred here" : "another path, left to the game");
    o_SoftLight89(ri);
    g_softSlot = SOFT_NONE;
}

// The blur (one direction a pass). s0 = the grab (depth rg, hard shadow a), s1 = the first pass's
// result (second pass); c0 = (1/W, 1/H, W, H), c1 = (depth decode x, y, the game's c7.xy: distance
// terms), c2 = the game's c8, c3 = (disk radius in uv, depth tolerance abs, rel), c4.xy = direction.
// Out: the blurred shadow in all channels.
#define SOFT_BLUR_BODY \
    "float4 c2 : register(c2); float4 c3 : register(c3); float4 c4 : register(c4);\n" \
    "float Dep(float4 f) { return f.r * c1.x + f.g * c1.y; }\n" \
    "float Sh(float2 uv, float4 f) { return P2 ? tex2Dlod(s1, float4(uv, 0, 0)).r : f.a; }\n" \
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n" \
    "  float4 f = tex2Dlod(s0, float4(uv, 0, 0));\n" \
    "  float d0 = Dep(f), s = Sh(uv, f);\n" \
    "  if (d0 <= 0.005) return s;\n" \
    "  float2 rr = saturate(1.0 / (d0 * c1.z + c1.w) * c2.xz + c2.yw);\n" \
    "  float2 dir = c4.xy, px = dir * c0.xy;\n" \
    "  float rpx = rr.x * c3.x * dot(dir, c0.zw);\n" \
    "  if (rpx < 0.75) return s;\n" \
    "  float sl = (d0 - Dep(tex2Dlod(s0, float4(uv - 2 * px, 0, 0)))) * 0.5;\n" \
    "  float sr = (Dep(tex2Dlod(s0, float4(uv + 2 * px, 0, 0))) - d0) * 0.5;\n" \
    "  float slope = abs(sr) < abs(sl) ? sr : sl;\n" \
    "  float invT = 1.0 / (c3.y + c3.z * d0);\n" \
    "  float st = rpx / 12.0, k2 = -1.442695 * 2.0 / (rpx * rpx);\n" \
    "  float acc = s, ws = 1.0;\n" \
    "  [loop] for (int k = 1; k <= 12; k++) {\n" \
    "    float o = k * st, g = exp2(o * o * k2);\n" \
    "    float2 ua = uv + px * o, ub = uv - px * o;\n" \
    "    float4 fa = tex2Dlod(s0, float4(ua, 0, 0)), fb = tex2Dlod(s0, float4(ub, 0, 0));\n" \
    "    float da = Dep(fa), db = Dep(fb);\n" \
    "    float ea = (da - (d0 + slope * o)) * invT, eb = (db - (d0 - slope * o)) * invT;\n" \
    "    float wa = g * exp2(-1.442695 * ea * ea) * (da > 0.005), wb = g * exp2(-1.442695 * eb * eb) * (db > 0.005);\n" \
    "    acc += wa * Sh(ua, fa) + wb * Sh(ub, fb); ws += wa + wb;\n" \
    "  }\n" \
    "  return acc / ws;\n" \
    "}\n"
static const char* HLSL_SOFT_BLUR_H = "static const bool P2 = false;\n" SOFT_BLUR_BODY;
static const char* HLSL_SOFT_BLUR_V = "static const bool P2 = true;\n" SOFT_BLUR_BODY;
#undef SOFT_BLUR_BODY
static const float SOFT_TOL_ABS = 0.1f, SOFT_TOL_REL = 0.01f;   // depth units (~10 to 50 in a scene)

// Step 3's draw with this shader: s0 the grab, s3 the blurred shadow (ours, unfiltered); c7 - c9 the
// game's (distance terms, depth decode). Out: the hard term blended into the blurred one by distance,
// in all channels, as the game's.
static const char* HLSL_SOFT_COMPOSITE =
    "sampler2D s3 : register(s3);\n"
    "float4 c7 : register(c7); float4 c8 : register(c8); float4 c9 : register(c9);\n"
    "float4 main(float4 v0 : TEXCOORD0, float4 v1 : TEXCOORD1) : COLOR0 {\n"
    "  float4 g = tex2Dlod(s0, float4(v0.xy, 0, 0));\n"
    "  float dp = g.x * c9.x + g.y * (c9.y + c9.z);\n"
    "  if (dp <= 0.005) return g.w;\n"
    "  float2 rr = saturate(1.0 / (dp * c7.x + c7.y) * c8.xz + c8.yw);\n"
    "  return lerp(g.w, tex2Dlod(s3, float4(v0.xy, 0, 0)).r, rr.y);\n"
    "}\n";

static bool SoftShadersReady(IDirect3DDevice9* d) {
    if (g_psSoftH && g_psSoftV && g_psSoftComp) return true;
    if (g_psSoftFailed) return false;
    g_psSoftFailed = !MakePS(d, HLSL_SOFT_BLUR_H, &g_psSoftH) || !MakePS(d, HLSL_SOFT_BLUR_V, &g_psSoftV) ||
                     !MakePS(d, HLSL_SOFT_COMPOSITE, &g_psSoftComp);
    RLog("soft shadows: full resolution depth-aware blur %s", g_psSoftFailed ? "failed to compile" : "in place");
    return !g_psSoftFailed;
}

static void SoftPointSampling(IDirect3DDevice9* d, DWORD stage) {
    d->SetSamplerState(stage, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    d->SetSamplerState(stage, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    d->SetSamplerState(stage, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(stage, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(stage, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
}

// Blurs the grab's shadow term (its RTInfo) into g_ssV with step 3's constants; false: nothing done.
static bool SoftBlur(IDirect3DDevice9* d, RTInfo* frame) {
    float gc[40];
    if (FAILED(d->GetPixelShaderConstantF(0, gc, 10))) return false;
    float disk = 0.0f;   // the game's largest disk offset (c0 - c3: 8 offsets in uv)
    for (int i = 0; i < 8; i++) {
        const float r = sqrtf(gc[i * 2] * gc[i * 2] + gc[i * 2 + 1] * gc[i * 2 + 1]);
        if (r > disk) disk = r;
    }
    if (disk <= 0.0f || gc[36] <= 0.0f) return false;
    const UINT w = frame->w, h = frame->h;
    if (!BeginOwnPasses(d)) return false;
    bool ok = false;
    if (SoftShadersReady(d) && EnsureLevel(g_ssH, w, h, D3DFMT_A8R8G8B8) && EnsureLevel(g_ssV, w, h, D3DFMT_A8R8G8B8)) {
        float c[20] = {1.0f / w, 1.0f / h, (float)w, (float)h,
                       gc[36], gc[37] + gc[38], gc[28], gc[29],
                       gc[32], gc[33], gc[34], gc[35],
                       disk, SOFT_TOL_ABS, SOFT_TOL_REL, 0.0f,
                       1.0f, 0.0f, 0.0f, 0.0f};
        SoftPointSampling(d, 0);
        SoftPointSampling(d, 1);
        ok = SUCCEEDED(Pass(g_ssH.surf, w, h, g_psSoftH, frame->tex, 0, c, 5));
        c[16] = 0.0f; c[17] = 1.0f;
        ok = ok && SUCCEEDED(Pass(g_ssV.surf, w, h, g_psSoftV, frame->tex, g_ssH.tex, c, 5));
    }
    EndOwnPasses(d);
    return ok;
}

// A draw inside the soft shadow slots: step 3 of the path we blur (the grab on stage 0, the soft
// shadow target on stage 1, drawn to the screen) is drawn with our blur; every other draw is the
// game's.
template <class F>
static HRESULT SoftShadowDraw(IDirect3DDevice9* d, F draw) {
    if (!g_cfg.fixDownsample || g_softSlot != SOFT_OURS) return draw();
    RTInfo* frame = RTByTex(g_curTex[0]);
    if (!g_softTarget || g_curTex[1] != g_softTarget || g_curRT == g_softTargetSurf || !frame ||
        !(frame->role & R_SOURCE) || !frame->tex) return draw();
    if (!SoftBlur(d, frame)) return draw();
    IDirect3DBaseTexture9* old3 = g_curTex[3];
    DWORD st[5];
    const D3DSAMPLERSTATETYPE ss[5] = {D3DSAMP_MINFILTER, D3DSAMP_MAGFILTER, D3DSAMP_MIPFILTER, D3DSAMP_ADDRESSU,
                                       D3DSAMP_ADDRESSV};
    for (int i = 0; i < 5; i++) d->GetSamplerState(3, ss[i], &st[i]);
    SoftPointSampling(d, 3);
    o_SetTexture(d, 3, g_ssV.tex);
    o_SetPS(d, g_psSoftComp);
    HRESULT hr = draw();
    o_SetPS(d, (IDirect3DPixelShader9*)g_curPS);
    o_SetTexture(d, 3, old3);
    for (int i = 0; i < 5; i++) d->SetSamplerState(3, ss[i], st[i]);
    return hr;
}

static DWORD WINAPI SoftShaderWarm(void*) {
    HlslCode(HLSL_SOFT_BLUR_H, true);
    HlslCode(HLSL_SOFT_BLUR_V, true);
    HlslCode(HLSL_SOFT_COMPOSITE, true);
    return 0;
}

static void ApplySoftLightHooks() {
    if (*(DWORD*)VA(SL_VTBL_SLOT88) != VA(SL_FUNC_SLOT88) || *(DWORD*)VA(SL_VTBL_SLOT89) != VA(SL_FUNC_SLOT89)) {
        RLog("glow: soft shadow slots changed by another mod, left as they are");
        return;
    }
    o_SoftLight88 = (SoftLight_t)VA(SL_FUNC_SLOT88);
    o_SoftLight89 = (SoftLight_t)VA(SL_FUNC_SLOT89);
    const DWORD h88 = (DWORD)(void*)H_SoftLight88, h89 = (DWORD)(void*)H_SoftLight89;
    WriteMem(VA(SL_VTBL_SLOT88), &h88, 4);
    WriteMem(VA(SL_VTBL_SLOT89), &h89, 4);
    // their shaders are compiled now, on a thread of their own: compiled at the first soft shadow
    // draw they stalled the map's first frames
    if (HANDLE t = CreateThread(0, 0, SoftShaderWarm, 0, 0, 0)) CloseHandle(t);
}

// ---------------------------------------------------------------------------- draw interception
struct Swap { DWORD stage; IDirect3DBaseTexture9* orig; DWORD mn, mg, mp; bool samp; };

template <class F>
static HRESULT GlowDraw(IDirect3DDevice9* d, UINT prims, F draw) {
    if (g_internal) return draw();
    RTInfo* rt = RTBySurf(g_curRT);
    if (rt) rt->version++;   // contents of a tracked target change -> cached copies are stale
    if (Refl_Drawing()) return draw();   // (reflections.inc: the game's own passes in its views)
    // post-process passes are single quads; mesh / scene draws are never touched
    if (!g_cfg.enabled || prims > 4 || !(g_cfg.fixDownsample || g_cfg.smoothUpsample)) return draw();
    if (g_softSlot) return SoftShadowDraw(d, draw);
    Swap sw[8];
    IDirect3DBaseTexture9* repl[8];
    int ns = 0;
    bool begun = false;
    bool top = rt && (rt->role & R_TOP);
    bool large = (!rt && g_curRTw > 512) || (rt && (rt->role & R_SOURCE));
    DWORD used = 0xFF;
    if (g_curPS) { auto it = g_psSamplers.find(g_curPS); if (it != g_psSamplers.end()) used = it->second; }

    for (DWORD s = 0; s < 8; s++) {
        if (!(used & (1u << s))) continue;
        RTInfo* t = RTByTex(g_curTex[s]);
        if (!t || t == rt) continue;
        IDirect3DTexture9* rep = 0;
        bool samp = false;
        // big reductions: scene -> glow base, or glow level -> much smaller level (large Pyramid Size)
        bool bigStep = rt && (rt->role & (R_TOP | R_CHAIN)) && (t->role & R_CHAIN) &&
                       (t->w * 2 > rt->w * 5 || t->h * 2 > rt->h * 5);
        RTInfo* l1 = g_thermalSum && (s == 2 || s == 3) ? RTByTex(g_curTex[1]) : 0;
        if (l1 && large && g_cfg.smoothUpsample && (t->role & R_CHAIN) && (l1->role & R_CHAIN) && l1->w > 128 &&
            (l1->w >> (s - 1)) > t->w) {
            rep = GetThermalLevel(d, l1, t, s - 2, (g_curRTw + 1) / 2, (g_curRTh + 1) / 2, begun);
            samp = rep != 0;
        } else if (g_cfg.fixDownsample && ((top && (t->role & R_SOURCE)) || bigStep)) {
            rep = GetPrefiltered(d, t, g_curRTw, g_curRTh, begun);
        } else if (large && g_cfg.smoothUpsample && (t->role & R_CHAIN)) {
            UINT tw = (g_curRTw + 1) / 2, th = (g_curRTh + 1) / 2;
            if (tw > t->w || th > t->h) { rep = GetUpsampled(d, t, tw, th, begun); samp = true; }
        }
        if (rep) { sw[ns] = {s, g_curTex[s], 0, 0, 0, samp}; repl[ns] = rep; ns++; }
    }
    if (begun) EndOwnPasses(d);

    for (int i = 0; i < ns; i++) {
        if (sw[i].samp) {
            d->GetSamplerState(sw[i].stage, D3DSAMP_MINFILTER, &sw[i].mn);
            d->GetSamplerState(sw[i].stage, D3DSAMP_MAGFILTER, &sw[i].mg);
            d->GetSamplerState(sw[i].stage, D3DSAMP_MIPFILTER, &sw[i].mp);
            d->SetSamplerState(sw[i].stage, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            d->SetSamplerState(sw[i].stage, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            d->SetSamplerState(sw[i].stage, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        }
        o_SetTexture(d, sw[i].stage, repl[i]);
    }
    HRESULT hr = draw();
    for (int i = ns - 1; i >= 0; i--) {
        o_SetTexture(d, sw[i].stage, sw[i].orig);
        if (sw[i].samp) {
            d->SetSamplerState(sw[i].stage, D3DSAMP_MINFILTER, sw[i].mn);
            d->SetSamplerState(sw[i].stage, D3DSAMP_MAGFILTER, sw[i].mg);
            d->SetSamplerState(sw[i].stage, D3DSAMP_MIPFILTER, sw[i].mp);
        }
    }
    return hr;
}

// Seoul 2's moon in night vision (seoul_moon.inc): its draw added onto the sky.
template <class F>
static HRESULT MoonDraw(IDirect3DDevice9* d, F draw) {
    if (!Moon_Drawing()) return draw();
    Moon_BeginDraw(d);
    const HRESULT hr = draw();
    Moon_EndDraw(d);
    return hr;
}

static HRESULT __stdcall H_DrawPrimitive(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT s, UINT c) {
    Refl_OnDraw(d);           // (reflections.inc: the materials' gloss)
    if (!g_internal) Dof_OnDraw();   // (dof.inc: the depth-stencils of ours drawn with)
    const bool mir = Ocean_MirrorBegin(d);
    const HRESULT hr = MoonDraw(d, [&] { return GlowDraw(d, c, [&] { return o_DrawPrimitive(d, t, s, c); }); });
    if (mir) Ocean_MirrorEnd(d);
    if (g_psSmokeDraw && !g_internal) SmokeMirror(d, [&] { o_DrawPrimitive(d, t, s, c); });
    if (Refl_ProbeBegin(d)) { o_DrawPrimitive(d, t, s, c); Refl_ProbeEnd(d); }   // (reflections.inc: the planes)
    return hr;
}

static HRESULT __stdcall H_DrawIndexedPrimitive(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT b, UINT mi, UINT nv, UINT si, UINT pc) {
    Shoulder_OnDraw(d);
    Refl_OnDraw(d);           // (reflections.inc: the materials' gloss)
    if (!g_internal) Dof_OnDraw();   // (dof.inc: the depth-stencils of ours drawn with)
    const bool suit = Suit_BeginDraw(d);   // (shoulder_light.inc: the goggles colour)
    const bool ocean = !suit && Ocean_Draw(d, t, b, mi, nv, si, pc);   // (ocean.inc: the sea drawn by ours in its place)
    const bool mir = !ocean && Ocean_MirrorBegin(d);
    const HRESULT hr = ocean ? D3D_OK :
        MoonDraw(d, [&] { return GlowDraw(d, pc, [&] { return o_DrawIndexedPrimitive(d, t, b, mi, nv, si, pc); }); });
    if (mir) Ocean_MirrorEnd(d);
    if (suit) Suit_EndDraw(d);
    if (!ocean && g_psSmokeDraw && !g_internal) SmokeMirror(d, [&] { o_DrawIndexedPrimitive(d, t, b, mi, nv, si, pc); });
    if (Refl_ProbeBegin(d)) { o_DrawIndexedPrimitive(d, t, b, mi, nv, si, pc); Refl_ProbeEnd(d); }   // (reflections.inc: the planes)
    return hr;
}

static HRESULT __stdcall H_DrawPrimitiveUP(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, UINT c, const void* v, UINT st) {
    if (!g_internal) Dof_OnDraw();   // (dof.inc: the depth-stencils of ours drawn with)
    const bool mir = Ocean_MirrorBegin(d);
    const HRESULT hr = MoonDraw(d, [&] { return GlowDraw(d, c, [&] { return o_DrawPrimitiveUP(d, t, c, v, st); }); });
    if (mir) Ocean_MirrorEnd(d);
    if (g_psSmokeDraw && !g_internal) SmokeMirror(d, [&] { o_DrawPrimitiveUP(d, t, c, v, st); });
    return hr;
}

// ---------------------------------------------------------------------------- state tracking
static void GlowRehook(IDirect3DDevice9* d);

static HRESULT __stdcall H_Present(IDirect3DDevice9* d, const RECT* a, const RECT* b, HWND w, const RGNDATA* r) {
    GlowRehook(d);
    Dof_OnPresent(d);
    // the map is half loaded: nothing of the game's state is looked at (queued sounds, HUD, menus)
    if (g_lpPumping) return o_Present(d, a, b, w, r);
    g_frameNo++;
    Dialog_OnPresent(d);
    RsPreview_OnPresent(d);   // the subtitle settings' preview (settings_page.inc)
    Stats_OnPresent();
    Hardcore_OnPresent();
    Loadout_OnPresent();
    MinimalHud_Apply();
    FirstPerson_OnPresent();
    Shot_OnPresent(d);
    Refl_OnPresent(d);        // reflections.inc: the planes found
    Ss_OnPresent();           // split screen (split_screen.inc): its engine tick hook
    Fp_OnPresent();           // first_person.inc: the local player's controller (co-op)
    const HRESULT hr = o_Present(d, a, b, w, r);
    Dof_AfterPresent(d);
    return hr;
}

static HRESULT __stdcall H_CreateTexture(IDirect3DDevice9* d, UINT w, UINT h, UINT l, DWORD u, D3DFORMAT f, D3DPOOL p, IDirect3DTexture9** t, HANDLE* s) {
    HRESULT hr = o_CreateTexture(d, w, h, l, u, f, p, t, s);
    DWORD caller = (DWORD)__builtin_return_address(0);
    if (!g_internal) LoadingPump_Tick();   // textures made while the map loads (precache)
    if (SUCCEEDED(hr) && *t && (u & D3DUSAGE_RENDERTARGET) && !g_internal) {
        for (RTInfo& r : g_rts)
            if (VA(r.caller) == caller) {
                IDirect3DSurface9* sf = 0;
                (*t)->GetSurfaceLevel(0, &sf);
                if (sf) sf->Release();   // the texture keeps its level-0 surface alive
                if (r.caller == 0x10C8B339) {
                    g_softTarget = *t; g_softTargetSurf = sf;
                    // resized by another mod (Enhanced SCCT's ShadowResolution above High, up to
                    // 2048): left out of the glow filters
                    if (w != 256 || h != 256) { r.tex = 0; r.surf = 0; continue; }
                }
                r.tex = *t; r.surf = sf; r.w = w; r.h = h; r.fmt = f; r.version = 0;
            }
    }
    return hr;
}

static HRESULT __stdcall H_StretchRect(IDirect3DDevice9* d, IDirect3DSurface9* s, const RECT* sr, IDirect3DSurface9* ds, const RECT* dr, D3DTEXTUREFILTERTYPE f) {
    if (!g_internal) {
        if (Refl_MapCopy(d, &s, &ds)) return o_StretchRect(d, s, sr, ds, dr, f);   // (reflections.inc: in its views)
        RTInfo* r = RTBySurf(ds); if (r) r->version++;
        s = Dof_MapCopy(s);
        ds = Dof_MapCopy(ds);
    }
    return o_StretchRect(d, s, sr, ds, dr, f);
}

static HRESULT __stdcall H_SetRenderTarget(IDirect3DDevice9* d, DWORD i, IDirect3DSurface9* s) {
    if (!g_internal && i == 0) {
        g_curRT = s; g_curRTw = g_curRTh = 0;
        if (s) { D3DSURFACE_DESC dd; s->GetDesc(&dd); g_curRTw = dd.Width; g_curRTh = dd.Height; }
        if (s) FirstPerson_OnRenderTarget(d, g_curRTw, g_curRTh);
        if (IDirect3DSurface9* r = Refl_MapRT(s)) return o_SetRenderTarget(d, i, r);
        s = Dof_MapRT(d, s);
    }
    return o_SetRenderTarget(d, i, s);
}

static HRESULT __stdcall H_SetDepthStencilSurface(IDirect3DDevice9* d, IDirect3DSurface9* s) {
    if (!g_internal) {
        g_curDS = s;
        if (IDirect3DSurface9* r = Refl_MapDS(s)) return o_SetDepthStencilSurface(d, r);
        s = Dof_MapDS(d, s);
    }
    return o_SetDepthStencilSurface(d, s);
}

static HRESULT __stdcall H_SetTexture(IDirect3DDevice9* d, DWORD st, IDirect3DBaseTexture9* t) {
    if (!g_internal && st < 8) g_curTex[st] = t;
    if (!g_internal) t = Refl_MapTex(st, t);   // (reflections.inc: its views' own scene copies)
    if (!g_internal) t = Ocean_MapTex(d, t);   // (ocean.inc: the caustics, ours)
    return o_SetTexture(d, st, t);
}

static HRESULT __stdcall H_CreatePS(IDirect3DDevice9* d, const DWORD* f, IDirect3DPixelShader9** p) {
    HRESULT hr = Refl_CreatePS(d, f, p, o_CreatePS);
    if (SUCCEEDED(hr)) {
        g_psSamplers[*p] = SamplerMask(f);
        Ocean_OnCreatePS(*p, f);   // (ocean.inc: the environment map pass's shaders)
    }
    return hr;
}

static HRESULT __stdcall H_SetPS(IDirect3DDevice9* d, IDirect3DPixelShader9* p) {
    if (!g_internal) g_curPS = p;
    const HRESULT hr = o_SetPS(d, p);
    Refl_OnSetPS(d, p);       // reflections.inc: the floor reflection for the environment map pass
    return hr;
}

// ---------------------------------------------------------------------------- installation
static void HookVtbl(void** vt, int idx, void* fn, void** orig) {
    if (vt[idx] == fn) return;
    *orig = vt[idx];
    DWORD old;
    VirtualProtect(&vt[idx], 4, PAGE_EXECUTE_READWRITE, &old);
    vt[idx] = fn;
    VirtualProtect(&vt[idx], 4, old, &old);
}

typedef HRESULT (__stdcall* EndStateBlock_t)(IDirect3DDevice9*, IDirect3DStateBlock9**);
static EndStateBlock_t o_EndStateBlock;

static HRESULT __stdcall H_EndStateBlock(IDirect3DDevice9* d, IDirect3DStateBlock9** sb) {
    HRESULT hr = o_EndStateBlock(d, sb);
    GlowRehook(d);
    return hr;
}

// The device slots hooked here.
// Split screen (split_screen.inc): player 1's device stays windowed in its half (a fullscreen one asked
// for past the game's SetRes: a lost device made again, a reset).
static HRESULT (__stdcall* o_DevReset)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
static HRESULT __stdcall H_DevReset(IDirect3DDevice9* d, D3DPRESENT_PARAMETERS* pp) {
    Ss_FixPresent(pp);
    return o_DevReset(d, pp);
}

struct DevHook { int idx; void* fn; void** orig; };
static const DevHook kDevHooks[] = {
    {16, (void*)H_DevReset, (void**)&o_DevReset},
    {17, (void*)H_Present, (void**)&o_Present},
    {23, (void*)H_CreateTexture, (void**)&o_CreateTexture},
    {34, (void*)H_StretchRect, (void**)&o_StretchRect},
    {37, (void*)H_SetRenderTarget, (void**)&o_SetRenderTarget},
    {39, (void*)H_SetDepthStencilSurface, (void**)&o_SetDepthStencilSurface},
    {65, (void*)H_SetTexture, (void**)&o_SetTexture},
    {81, (void*)H_DrawPrimitive, (void**)&o_DrawPrimitive},
    {82, (void*)H_DrawIndexedPrimitive, (void**)&o_DrawIndexedPrimitive},
    {83, (void*)H_DrawPrimitiveUP, (void**)&o_DrawPrimitiveUP},
    {106, (void*)H_CreatePS, (void**)&o_CreatePS},
    {107, (void*)H_SetPS, (void**)&o_SetPS},
    {61, (void*)H_EndStateBlock, (void**)&o_EndStateBlock},
    {47, (void*)H_SetViewport, (void**)&o_SetViewport},
    {75, (void*)H_SetScissorRect, (void**)&o_SetScissorRect},
};

// Without ReShade the hooks sit on Direct3D's own device vtable, and SetTexture and SetPixelShader
// were found set back to d3d9.dll's own functions: the glow passes were then never seen and the
// game's blocky glow came back. Recording a state block (BeginStateBlock / EndStateBlock) is the
// likely cause: Direct3D swaps such Set* slots while it records and writes its own functions back
// at the end. The hooks are put back right after every EndStateBlock, and at every present in case
// something else did it. Only a slot holding a function of d3d9.dll (Direct3D's own, or ReShade's
// d3d9.dll) is hooked again: that function never calls back into a hook, so chaining to it is safe.
// A slot taken by another module's hook is left alone.
static void GlowRehook(IDirect3DDevice9* d) {
    static HMODULE d3d9;
    if (!d3d9) d3d9 = GetModuleHandleA("d3d9.dll");
    void** vt = d ? *(void***)d : 0;
    if (!vt || !d3d9) return;
    for (const DevHook& h : kDevHooks) {
        void* now = vt[h.idx];
        if (now == h.fn) continue;
        HMODULE m = 0;
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                (LPCSTR)now, &m) || m != d3d9)
            continue;
        HookVtbl(vt, h.idx, h.fn, h.orig);
        static int logged;
        if (!logged++) RLog("glow: device slot %d was set back to Direct3D's own function, hooked again", h.idx);
    }
}

static HRESULT __stdcall H_CreateDevice(IDirect3D9* d3d, UINT a, D3DDEVTYPE t, HWND w, DWORD flags, D3DPRESENT_PARAMETERS* pp, IDirect3DDevice9** dev) {
    Ss_FixPresent(pp);
    HRESULT hr = o_CreateDevice(d3d, a, t, w, flags, pp, dev);
    for (int k = 0; FAILED(hr) && Ss_RetryCreateDevice(hr, w, pp, k); k++)   // (split_screen.inc: logged; player 2's game tries again)
        hr = o_CreateDevice(d3d, a, t, w, flags, pp, dev);
    Ss_DeviceDone(hr, w);
    if (SUCCEEDED(hr) && *dev) {
        void** vt = *(void***)*dev;
        for (const DevHook& h : kDevHooks) HookVtbl(vt, h.idx, h.fn, h.orig);
        g_frameNo = 0;
        g_commonFailed = false;
        DeviceReset_OnCreateDevice();
        Dof_OnCreateDevice(*dev);
    }
    return hr;
}

// The game's full-screen passes (night vision...) draw a clip-space quad that leaves the top row and
// the left column of the screen partly uncovered under MSAA: their old samples stay, a green line
// at the top and at the left in night vision (spread by the depth of field in the screenshot mode).
// Without Enhanced SCCT (its ScreenQuadCoverage, MIT, Joshhhuaaa, does the same): the vertex shader
// of those passes (the render device's shader table, entry 47) is replaced, before the device makes
// it, by one drawing the quad three times larger with the same texture coordinates (the viewport
// clips it back to the screen):
//   def c95, 3, 3, 0, 0 / dcl_position v0
//   mad r0.xy, v0, c0.w, -c0.z (the game's position) / mul r0.xy, r0, c95 / mov oPos.xy, r0
//   mov oPos.zw, c0.z / rcp r1.x, c0.w / add r0.xy, r0, c0.z / mul r0.xy, r0, r1.x (v0 of it)
//   mad oTn.xy, r0, c(20 + n).xy, c(20 + n).zw (n = 0..3)
static const DWORD SQ_SHADER_ENTRY = 0x111C80B4;   // vertex shader table (0x111C7FF8) entry 47
static const DWORD SQ_STOCK[] = {
    0xFFFE0101,
    0x0000001F, 0x80000000, 0x900F0000,
    0x00000004, 0xC0030000, 0x90540000, 0xA0FF0000, 0xA1AA0000,
    0x00000001, 0xC00C0000, 0xA0AA0000,
    0x00000004, 0xE0030000, 0x90E40000, 0xA0540014, 0xA0FE0014,
    0x00000004, 0xE0030001, 0x90E40000, 0xA0540015, 0xA0FE0015,
    0x00000004, 0xE0030002, 0x90E40000, 0xA0540016, 0xA0FE0016,
    0x00000004, 0xE0030003, 0x90E40000, 0xA0540017, 0xA0FE0017,
    0x0000FFFF,
};
static const DWORD SQ_COVERING[] = {
    0xFFFE0101,
    0x00000051, 0xA00F005F, 0x40400000, 0x40400000, 0x00000000, 0x00000000,
    0x0000001F, 0x80000000, 0x900F0000,
    0x00000004, 0x80030000, 0x90540000, 0xA0FF0000, 0xA1AA0000,
    0x00000005, 0x80030000, 0x80540000, 0xA054005F,
    0x00000001, 0xC0030000, 0x80540000,
    0x00000001, 0xC00C0000, 0xA0AA0000,
    0x00000006, 0x80010001, 0xA0FF0000,
    0x00000002, 0x80030000, 0x80540000, 0xA0AA0000,
    0x00000005, 0x80030000, 0x80540000, 0x80000001,
    0x00000004, 0xE0030000, 0x80540000, 0xA0540014, 0xA0FE0014,
    0x00000004, 0xE0030001, 0x80540000, 0xA0540015, 0xA0FE0015,
    0x00000004, 0xE0030002, 0x80540000, 0xA0540016, 0xA0FE0016,
    0x00000004, 0xE0030003, 0x80540000, 0xA0540017, 0xA0FE0017,
    0x0000FFFF,
};

static void ApplyScreenQuadCoverage() {
    if (g_cfg.enhanced) return;                          // (Enhanced SCCT's own)
    const DWORD* entry = *(const DWORD**)VA(SQ_SHADER_ENTRY);
    if (entry == SQ_COVERING) return;
    if (!entry || memcmp(entry, SQ_STOCK, sizeof SQ_STOCK) != 0) {
        RLog("screen quad: the full-screen passes' vertex shader not the game's, left (edge lines in night vision)");
        return;
    }
    const DWORD p = (DWORD)SQ_COVERING;
    WriteMem(VA(SQ_SHADER_ENTRY), &p, 4);
}

static IDirect3D9* WINAPI H_Direct3DCreate9(UINT sdk) {
    // Game code is patched here, on the first Direct3DCreate9 call, never during process start-up.
    if (!g_gameHooksTried) { g_gameHooksTried = true; g_gameHooked = InstallGameHooks(); }
    IDirect3D9* d = o_Direct3DCreate9(sdk);
    if (d && g_gameHooked) HookVtbl(*(void***)d, 16, (void*)H_CreateDevice, (void**)&o_CreateDevice);
    return d;
}

// Redirects the game's import of d3d9!Direct3DCreate9 (keeps whatever the slot points to as target).
static void InstallD3DHook() {
    DWORD iat = VA(IAT_DIRECT3DCREATE9);
    HMODULE d3d9 = GetModuleHandleA("d3d9.dll");
    void* real = d3d9 ? (void*)GetProcAddress(d3d9, "Direct3DCreate9") : 0;
    if (!real || *(void**)iat == (void*)H_Direct3DCreate9) return;
    o_Direct3DCreate9 = *(Direct3DCreate9_t*)iat;
    DWORD p = (DWORD)H_Direct3DCreate9;
    WriteMem(iat, &p, 4);
}
