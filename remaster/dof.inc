// ------------------------------------------------------------------------------------------------
// dof.inc - depth of field while aiming ([Effects] ApplyDoFToAiming), in the camera views
// (ApplyDoFToCameras: the EEV, sticky cameras, the optic cable: the controller in s_EEV, S_Camera
// or s_OpticCable) and all the time in first person (ApplyDoFToFirstPersonMode: while the view is
// drawn from Sam's eyes, first_person.inc g_fpEyesView).
//
// Aiming (the player controller in an aiming state: FpStateKind 6 but swapping the SC-20K's grip
// (s_SwitchAttachment), or aiming a throw (s_Throw), read at every drawn frame in H_FpCalcView; not
// with thermal vision or EMF: PlayerController.RendMap 10 / 42), the depth the reticle sits on (the
// middle of the screen) is in focus and the rest of the 3D scene is blurred the further it is from
// it, in front and behind. It is drawn when the
// 3D scene (with its glow and vision modes: 0x10AC3AE0 ends with them) is done, before the HUD and
// the menus are drawn (the camera's scene, after its level at 0x10AC3EA7; scenes drawn inside the
// level, as the sky, call 0x10AC3AE0 from elsewhere): nothing of the UI is blurred.
//
// The scene's depth: Direct3D 9 shaders can read a depth buffer only as an INTZ texture, and only
// a single-sampled one. With the game's MSAA on, its multisampled depth is resolved into one at the
// scene's end, where the driver can (DofResolveDepth: NVIDIA through NvAPI_D3D9_StretchRectEx, AMD /
// Intel through RESZ but AMD's amdxn32.dll; checked on its first use), and the frame is drawn as
// ever, with its MSAA.
// Elsewhere (and with MSAA off), for the frames it is drawn in, every depth-stencil surface of the
// screen's size the game binds is replaced by an INTZ texture of its own (z: the one the scene is
// drawn with, the blur reads it), and every multisampled render target
// of the screen's size by a single-sampled copy of its own (its "twin"): those frames are drawn
// without multisample anti-aliasing: there the scene gets SMAA (smaa.inc) before it is blurred. The
// game keeps its own surfaces (SetRenderTarget, SetDepthStencilSurface and StretchRect take ours in
// their place); once the blur is drawn into the game's own target, the rest of the frame (HUD,
// menus) is drawn as ever.
//
// Night vision and the camera views warp the scene (Magma's fisheye mesh, 0x10C83E5D) before the
// scene's end: the depth is not warped. There the scene is blurred right before it is warped (the
// warp then draws our blurred copy), and the scene's end only hands it over. The normal view draws
// that mesh too (no warp, the glow is added after it): there the blur is the last pass, at the
// scene's end.
//
// The blur (half the screen's size, two passes): each pixel's circle of confusion is the distance of
// its linearized depth (as ReShade's: d / (F - d (F - 1)), F = 1000) from the focus', linearly up to
// the largest at a distance of 1 (in front or behind). The focus eases to a new depth.
// ------------------------------------------------------------------------------------------------

static const DWORD DOF_FUNC_SCENE  = 0x10AC3AE0;   // thiscall(3 args), ret 0Ch: a scene, glow and vision modes
static const DWORD DOF_SITE_SCENE  = 0x10AC3EA7;   // ... the camera's (the view's) one
static const DWORD DOF_SITE_WARP   = 0x10C83E5D;   // the goggles' fisheye mesh draw (gameplay.inc SITE_FISHEYE_DIP)
static const int   DOF_MAGMA_DEV   = 0x4D3C;       // render device: IDirect3DDevice9*
static const int   DOF_MAGMA_VB    = 0x56D8;       // ... the fisheye mesh's base vertex
static const float DOF_RADIUS     = 0.006f;  // largest blur radius, half-size pixels: screen height x this
// [Effects] DepthOfFieldStrength: the radius x this; DepthOfFieldFocusTime: ms for the focus to
// ease most of the way to a new depth, for a step of DepthOfFieldFocusEndDepth or more (linearized
// depth 0..1); steps up to DepthOfFieldFocusStartDepth at once, linear in between
static const float DOF_LINEAR_FAR      = 1000.0f;   // far plane of the focus step's depth (ReShade's default)
static const int   DOF_RENDMAP_NORMAL  = 5;    // PlayerController.RendMap: the normal view
static const int   DOF_RENDMAP_THERMAL = 10;   // PlayerController.RendMap: thermal vision
static const int   DOF_RENDMAP_EMF     = 42;   // ... EMF vision (night vision: 11, kept)
static const DWORD DOF_HAND_HOLD_MS = 700;   // ms the focus is held when Sam changes hands
static const DWORD DOF_REFOCUS_MS   = 1500;  // ms without the blur after which the focus jumps anew
static const float DOF_IN_TIME    = 0.2f;    // s to bring the blur in when aiming starts ...
static const float DOF_OUT_TIME   = 0.25f;   // ... and to take it away after

static const D3DFORMAT DOF_FMT_INTZ = (D3DFORMAT)MAKEFOURCC('I', 'N', 'T', 'Z');

struct DofTwin { IDirect3DSurface9* real; IDirect3DTexture9* tex; IDirect3DSurface9* surf; };
struct DofTex  { IDirect3DTexture9* tex; IDirect3DSurface9* surf; };

static struct {
    IDirect3DDevice9* dev;
    UINT   w, h;                 // the back buffer (the screen)
    DofTex z;                    // INTZ: the scene's depth
    DofTex half[2];              // half size, RGBA16F: colour in linear light, alpha distance ratio
    DofTex focus[2];             // 1x1 R32F: log2(1 - focus depth), eased
    int    focusCur;             // focus[] holding the last value
    DofTex copy;                 // the scene's colour when its target is not one of the twins
    D3DFORMAT copyFmt;
    DofTex out;                  // the blurred scene the goggles' warp draws
    D3DFORMAT outFmt;
    int    blurred;              // this frame's scene already blurred (before the warp)
    int    fishOff;              // the warp is DisableFishEyeVision's plain blit
    DofTwin twin[3];
    int    nTwin;
    IDirect3DPixelShader9 *psFocus, *psDown, *psBlur, *psComp, *psCopy, *psBlurHq;
    IDirect3DSurface9* realDS;   // the game's depth-stencil replaced by z
    DofTex zx[3];                // INTZ: the game's other depth-stencils of the screen's size, each its own
    IDirect3DSurface9* zxReal[3];
    int    nZx;
    int    zCur;                 // bound now: 0 z, 1.. zx[n - 1], -1 none of them
    int    zDraws[4];            // this frame's draws with each (the most: the scene's, z at its end)
    int    on;                   // this frame is drawn into twins and z
    int    done;                 // ... and the blur is drawn: the rest of the frame on the game's own
    int    zUsed;                // z was bound this frame
    int    failed;               // resources, shaders or a draw failed: tried again 5 s later
    DWORD  failedAt;
    int    snap;                 // the focus jumps to the next depth (aiming just started)
    float  strength;             // 0..1: blur brought in / taken away
    float  dt;                   // s since the last drawn frame
    int    logged;
    int    missed;               // frames in a row that never reached the scene's end ...
    int    hold;                 // ... 3: not again until the 3D view is drawn again or it is not wanted
    int    warpView;             // a goggles / camera view: the fisheye warp's draw is where it is blurred
    DWORD  holdFocusUntil;       // changing hands: the view sweeps past Sam, the focus stays till then
    DWORD  lastActive;           // the blur was last on (a break shorter than DOF_REFOCUS_MS keeps the focus)
    int    viewSeen;             // the view was set up (H_FpCalcView) since the last present
    int    twinUsed;             // this frame was drawn into a twin (without the game's MSAA): SMAA
    int    resolve;              // DOF_RESOLVE_*: how the game's multisampled depth is read
    int    resolveChecked;       // ... found out for this device; its first resolve checked (DofCheckResolve)
    IDirect3DSurface9* msDS;     // this frame's multisampled depth-stencil of the screen's size (kept, resolved)
    IDirect3DSurface9* msRT;     // ... and a multisampled target of the screen's size (RESZ draws with it)
    float  fx, fy;               // the focus point (screen 0..1): the reticle, or the screenshot mode's
    float  radiusMul;            // the largest radius x this (DepthOfFieldStrength, or the screenshot mode's)
    float  coc;                  // the circle of confusion x this (1, or the screenshot mode's aperture)
    int    shot;                 // the screenshot mode's depth of field is drawn
    int    fppOnly;              // drawn only for first person (not aiming, not a camera view)
    float  fppW;                 // ... eased 0..1: the strength x FPPDoFStrengthMultiplier
    float  shotFx, shotFy;       // ... its last focus point (a new one: the focus jumps there)
} g_dof;

// ---------------------------------------------------------------------------- multisampled depth
// Resolved into z (single-sampled, INTZ): NVIDIA's NvAPI_D3D9_StretchRectEx (from a depth-stencil
// surface to a texture, both registered with NvAPI for it: DofNvResolve), or the RESZ hack (AMD,
// Intel: a point drawn with the depth-stencil bound and z on stage 0, then D3DRS_POINTSIZE set to
// RESZ's code).
enum { DOF_RESOLVE_NONE, DOF_RESOLVE_NVAPI, DOF_RESOLVE_RESZ };
static const D3DFORMAT DOF_FMT_RESZ  = (D3DFORMAT)MAKEFOURCC('R', 'E', 'S', 'Z');
static const DWORD     DOF_RESZ_CODE = 0x7FA05000;
static const DWORD NV_ID_INITIALIZE = 0x0150E828, NV_ID_D3D9_REGISTER = 0xA064BDFC, NV_ID_D3D9_UNREGISTER = 0xBB2B17AA,
                   NV_ID_D3D9_STRETCHRECTEX = 0x22DE03AA;   // nvapi_interface.h
typedef void* (__cdecl* NvQueryInterface_t)(unsigned);
typedef int (__cdecl* NvInitialize_t)();
typedef int (__cdecl* NvResource_t)(IDirect3DResource9*);
typedef int (__cdecl* NvStretchRectEx_t)(IDirect3DDevice9*, IDirect3DResource9*, const RECT*, IDirect3DResource9*,
                                         const RECT*, D3DTEXTUREFILTERTYPE);
static struct {
    NvResource_t reg, unreg;
    NvStretchRectEx_t stretch;
} g_nv;

static bool DofNvLoad() {
    static int s_state;                  // 0 not tried, 1 loaded, -1 not there
    if (s_state) return s_state > 0;
    s_state = -1;
    HMODULE m = LoadLibraryA("nvapi.dll");
    if (!m) return false;
    NvQueryInterface_t qi = (NvQueryInterface_t)GetProcAddress(m, "nvapi_QueryInterface");
    if (!qi) return false;
    NvInitialize_t init = (NvInitialize_t)qi(NV_ID_INITIALIZE);
    g_nv.reg = (NvResource_t)qi(NV_ID_D3D9_REGISTER);
    g_nv.unreg = (NvResource_t)qi(NV_ID_D3D9_UNREGISTER);
    g_nv.stretch = (NvStretchRectEx_t)qi(NV_ID_D3D9_STRETCHRECTEX);
    if (!init || !g_nv.reg || !g_nv.unreg || !g_nv.stretch || init() != 0) return false;
    s_state = 1;
    return true;
}

// NvAPI_D3D9_StretchRectEx from the depth-stencil 'ds' into z, both registered only for the call:
// a registration kept past it outlives the game's surfaces (released at a device reset or a
// resolution change; unregistered afterwards, the driver went down).
static bool DofNvResolve(IDirect3DDevice9* d, IDirect3DSurface9* ds) {
    if (g_nv.reg(ds) != 0) return false;
    bool ok = false;
    if (g_nv.reg(g_dof.z.tex) == 0) {
        ok = g_nv.stretch(d, ds, 0, g_dof.z.tex, 0, D3DTEXF_NONE) == 0;
        g_nv.unreg(g_dof.z.tex);
    }
    g_nv.unreg(ds);
    return ok;
}

static const char* HLSL_DOF_FOCUS =
    // s0 = scene depth (point), s1 = last focus (point). c0.xy = reticle, c0.zw = tap spread,
    // c1.x = 1: jump, c1.y = s since the last frame, c1.z = longest focus time (s), c1.w = 1: held
    // (Sam passing the reticle while changing hands); c2.x / c2.y =
    // depth step from which the focus time grows / reaches the longest, in ReShade's linearized
    // depth (far plane c2.z: d / (F - d (F - 1))). Nearest of five taps (a thin object under the
    // reticle wins). The focus time follows the depth still to go, linearly between the two.
    "float4 c2 : register(c2);\n"
    "float L(float d) { return d / (c2.z - d * (c2.z - 1.0)); }\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float2 c = c0.xy, o = c0.zw;\n"
    "  float d = tex2D(s0, c).r;\n"
    "  d = min(d, tex2D(s0, c + float2(o.x, 0)).r);\n"
    "  d = min(d, tex2D(s0, c - float2(o.x, 0)).r);\n"
    "  d = min(d, tex2D(s0, c + float2(0, o.y)).r);\n"
    "  d = min(d, tex2D(s0, c - float2(0, o.y)).r);\n"
    "  float f = log2(max(1.0 - d, 1e-5));\n"
    "  float p = tex2D(s1, float2(0.5, 0.5)).r;\n"
    "  if (c1.w > 0.5 && c1.x < 1.0) return float4(p, p, p, p);\n"
    "  float jump = abs(L(d) - L(1.0 - exp2(p)));\n"
    "  float k = c2.y > c2.x ? saturate((jump - c2.x) / (c2.y - c2.x)) : (jump > c2.x ? 1.0 : 0.0);\n"
    "  float T = c1.z * k;\n"
    "  float a = (c1.x >= 1.0 || T <= 0.0) ? 1.0 : 1.0 - exp(-c1.y / T);\n"
    "  float r = a >= 1.0 ? f : lerp(p, f, a);\n"
    "  return float4(r, r, r, r);\n"
    "}\n";

static const char* HLSL_DOF_DOWN =
    // half size. s0 = scene colour (linear: one tap = the 2x2 block), s1 = depth (point), s2 = focus.
    // c0.xy = full-size texel, c0.z = linearized depth's far plane, c0.w = circle of confusion x this. Alpha: the circle of confusion
    // (0..1) of the nearest of the block: its linearized depth's distance from the focus'.
    "sampler2D s2 : register(s2);\n"
    "float L(float d) { return d / (c0.z - d * (c0.z - 1.0)); }\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float3 col = pow(max(tex2D(s0, uv).rgb, 0.0), 2.2);\n"
    "  float2 t = c0.xy * 0.5;\n"
    "  float d = min(min(tex2D(s1, uv - t).r, tex2D(s1, uv + float2(t.x, -t.y)).r),\n"
    "                min(tex2D(s1, uv + float2(-t.x, t.y)).r, tex2D(s1, uv + t).r));\n"
    "  float df = 1.0 - exp2(tex2D(s2, float2(0.5, 0.5)).r);\n"
    "  return float4(col, saturate(abs(L(d) - L(df)) * c0.w));\n"
    "}\n";

static const char* HLSL_DOF_BLUR =
    // half size, one direction. s0 = half-size scene (linear, alpha its circle of confusion).
    // c0.xy = texel x direction, c1.x = largest radius (texels). A sample spreads only as far
    // as its own circle reaches: a sharp object in front stays out of the blur behind, a sharp
    // light behind a blurred object in front stays out of it.
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float4 cc = tex2Dlod(s0, float4(uv, 0, 0));\n"
    "  float R = c1.x * cc.a;\n"
    "  [branch] if (R < 0.5) return cc;\n"
    "  float sg = R * 0.45;\n"
    "  float3 acc = cc.rgb; float ws = 1.0;\n"
    "  for (int i = 1; i <= 10; i++) {\n"
    "    float x = R * i / 10.0;\n"
    "    float g = exp(-0.5 * (x / sg) * (x / sg));\n"
    "    float4 a = tex2Dlod(s0, float4(uv + c0.xy * x, 0, 0)), b = tex2Dlod(s0, float4(uv - c0.xy * x, 0, 0));\n"
    "    float ra = c1.x * a.a, rb = c1.x * b.a;\n"
    "    float wa = g * saturate(ra - x + 1.0), wb = g * saturate(rb - x + 1.0);\n"
    "    acc += a.rgb * wa + b.rgb * wb; ws += wa + wb;\n"
    "  }\n"
    "  return float4(acc / ws, cc.a);\n"
    "}\n";

// The screenshot mode's (screenshot.inc) blur: as HLSL_DOF_BLUR with 24 taps a side (its wide
// apertures: 10 taps over a large radius left visible steps), drawn twice at the radius / sqrt 2.
static const char* HLSL_DOF_BLUR_HQ =
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float4 cc = tex2Dlod(s0, float4(uv, 0, 0));\n"
    "  float R = c1.x * cc.a;\n"
    "  [branch] if (R < 0.5) return cc;\n"
    "  float sg = R * 0.45;\n"
    "  float3 acc = cc.rgb; float ws = 1.0;\n"
    "  for (int i = 1; i <= 24; i++) {\n"
    "    float x = R * i / 24.0;\n"
    "    float g = exp(-0.5 * (x / sg) * (x / sg));\n"
    "    float4 a = tex2Dlod(s0, float4(uv + c0.xy * x, 0, 0)), b = tex2Dlod(s0, float4(uv - c0.xy * x, 0, 0));\n"
    "    float ra = c1.x * a.a, rb = c1.x * b.a;\n"
    "    float wa = g * saturate(ra - x + 1.0), wb = g * saturate(rb - x + 1.0);\n"
    "    acc += a.rgb * wa + b.rgb * wb; ws += wa + wb;\n"
    "  }\n"
    "  return float4(acc / ws, cc.a);\n"
    "}\n";

static const char* HLSL_DOF_COMP =
    // full size, into the game's target. s0 = scene (point), s1 = blurred half size (linear),
    // s2 = depth (point), s3 = focus. c0.x = linearized depth's far plane, c0.y = largest radius
    // (half-size texels), c0.z = circle of confusion x this. The blurred scene comes in from a radius of half a half-size texel, all of
    // it from two: below that the half-size scene is hardly blurred and would only bring in its
    // coarser (aliased) edges.
    "sampler2D s2 : register(s2);\n"
    "sampler2D s3 : register(s3);\n"
    "float L(float d) { return d / (c0.x - d * (c0.x - 1.0)); }\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float4 sh = tex2D(s0, uv);\n"
    "  float df = 1.0 - exp2(tex2D(s3, float2(0.5, 0.5)).r);\n"
    "  float coc = saturate(abs(L(tex2D(s2, uv).r) - L(df)) * c0.z);\n"
    "  float t = saturate((c0.y * coc - 0.5) / 1.5);\n"
    "  float3 bl = pow(max(tex2D(s1, uv).rgb, 0.0), 1.0 / 2.2);\n"
    "  return float4(lerp(sh.rgb, bl, t), sh.a);\n"
    "}\n";

static const char* HLSL_DOF_COPY =
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 { return tex2D(s0, uv); }\n";

static void DofFree(DofTex& t) { REL(t.surf); REL(t.tex); }

static bool DofMake(IDirect3DDevice9* d, DofTex& t, UINT w, UINT h, DWORD usage, D3DFORMAT fmt) {
    if (t.tex) return true;
    if (FAILED(d->CreateTexture(w, h, 1, usage, fmt, D3DPOOL_DEFAULT, &t.tex, 0))) { t.tex = 0; return false; }
    if (FAILED(t.tex->GetSurfaceLevel(0, &t.surf))) { DofFree(t); return false; }
    return true;
}

static void DofFreeTargets() {
    DofFree(g_dof.z);
    for (int k = 0; k < g_dof.nZx; k++) { DofFree(g_dof.zx[k]); g_dof.zxReal[k] = 0; }
    g_dof.nZx = 0;
    for (DofTex& t : g_dof.half) DofFree(t);
    for (DofTex& t : g_dof.focus) DofFree(t);
    DofFree(g_dof.copy);
    DofFree(g_dof.out);
    for (int i = 0; i < g_dof.nTwin; i++) { REL(g_dof.twin[i].surf); REL(g_dof.twin[i].tex); }
    g_dof.nTwin = 0;
    g_dof.w = g_dof.h = 0;
    g_dof.realDS = 0;
    g_dof.msDS = g_dof.msRT = 0;
}

static DofTwin* DofTwinOf(IDirect3DSurface9* s) {
    for (int i = 0; i < g_dof.nTwin; i++) if (g_dof.twin[i].real == s) return &g_dof.twin[i];
    return 0;
}

static DofTwin* DofTwinSurf(IDirect3DSurface9* s) {
    for (int i = 0; i < g_dof.nTwin; i++) if (g_dof.twin[i].surf == s) return &g_dof.twin[i];
    return 0;
}

static bool DofScreenSize(IDirect3DSurface9* s, D3DSURFACE_DESC* out) {
    D3DSURFACE_DESC dd;
    if (!s || FAILED(s->GetDesc(&dd))) return false;
    if (out) *out = dd;
    return dd.Width == g_dof.w && dd.Height == g_dof.h;
}

// ---------------------------------------------------------------------------- device slots
// SetRenderTarget(0): while the frame is drawn for the blur, a multisampled target of the
// screen's size is drawn into its twin; afterwards a twin the game was handed back is its own.
static IDirect3DSurface9* Dof_MapRT(IDirect3DDevice9* d, IDirect3DSurface9* s) {
    if (!s || (!g_dof.on && !g_dof.nTwin)) return s;
    if (g_dof.on && !g_dof.done) {
        if (DofTwin* t = DofTwinOf(s)) { g_dof.twinUsed = 1; return t->surf; }
        if (DofTwinSurf(s)) { g_dof.twinUsed = 1; return s; }
        D3DSURFACE_DESC dd;
        if (!DofScreenSize(s, &dd) || dd.MultiSampleType == D3DMULTISAMPLE_NONE) return s;
        if (g_dof.resolve) { g_dof.msRT = s; return s; }    // (its depth resolved at the scene's end)
        if (g_dof.nTwin >= 3) return s;
        DofTwin& t = g_dof.twin[g_dof.nTwin];
        DofTex x = {};
        const bool was = g_internal;
        g_internal = true;
        const bool ok = DofMake(d, x, dd.Width, dd.Height, D3DUSAGE_RENDERTARGET, dd.Format);
        g_internal = was;
        if (!ok) return s;
        t.real = s; t.tex = x.tex; t.surf = x.surf;
        g_dof.nTwin++;
        g_dof.twinUsed = 1;
        return t.surf;
    }
    if (DofTwin* t = DofTwinSurf(s)) return t->real;
    return s;
}

// The game's own depth-stencil for one of ours (z or zx[]), else 's' itself.
static IDirect3DSurface9* DofRealDS(IDirect3DSurface9* s) {
    if (!s) return s;
    if (s == g_dof.z.surf) return g_dof.realDS ? g_dof.realDS : s;
    for (int k = 0; k < g_dof.nZx; k++) if (s == g_dof.zx[k].surf) return g_dof.zxReal[k] ? g_dof.zxReal[k] : s;
    return s;
}
static bool DofOurDS(IDirect3DSurface9* s) { return s && DofRealDS(s) != s; }

// SetDepthStencilSurface: the same frames, a depth-stencil of the screen's size is an INTZ one of
// ours, each of the game's its own (with HDR and MSAA it has three: drawn into one, the passes after
// the HDR scene took its depth and stencil from the ones before them: the EEV's hacking screen black);
// a multisampled one is kept where it can be resolved into it.
static IDirect3DSurface9* Dof_MapDS(IDirect3DDevice9* d, IDirect3DSurface9* s) {
    if (!s || !g_dof.z.surf) { g_dof.zCur = -1; return s; }
    if (g_dof.on && !g_dof.done) {
        g_dof.zCur = -1;
        if (s == g_dof.z.surf) { g_dof.zUsed = 1; g_dof.zCur = 0; return s; }
        for (int k = 0; k < g_dof.nZx; k++)
            if (s == g_dof.zx[k].surf) { g_dof.zUsed = 1; g_dof.zCur = k + 1; return s; }
        D3DSURFACE_DESC dd;
        if (!DofScreenSize(s, &dd)) return s;
        if (dd.MultiSampleType != D3DMULTISAMPLE_NONE && g_dof.resolve) {
            g_dof.msDS = s;
            g_dof.zUsed = 1;
            return s;
        }
        g_dof.zUsed = 1;
        if (!g_dof.realDS || g_dof.realDS == s) { g_dof.realDS = s; g_dof.zCur = 0; return g_dof.z.surf; }
        for (int k = 0; k < g_dof.nZx; k++)
            if (g_dof.zxReal[k] == s) { g_dof.zCur = k + 1; return g_dof.zx[k].surf; }
        if (g_dof.nZx < 3) {
            const bool was = g_internal;
            g_internal = true;
            const bool ok = DofMake(d, g_dof.zx[g_dof.nZx], dd.Width, dd.Height, D3DUSAGE_DEPTHSTENCIL, DOF_FMT_INTZ);
            g_internal = was;
            if (ok) {
                g_dof.zxReal[g_dof.nZx] = s;
                g_dof.zCur = ++g_dof.nZx;
                return g_dof.zx[g_dof.nZx - 1].surf;
            }
        }
        g_dof.zCur = 0;                                 // (no room for its own: shares z)
        return g_dof.z.surf;
    }
    return DofRealDS(s);
}

// A draw (glow_fix.inc): counted for the depth-stencil it is drawn with.
static void Dof_OnDraw() {
    if (g_dof.on && !g_dof.done && g_dof.zCur >= 0 && g_dof.zCur < 4) g_dof.zDraws[g_dof.zCur]++;
}

// Before the blur: the depth the scene was drawn with (the most draws this frame) made z (its pair
// with the game's own swapped with z's).
static void DofPickSceneDepth() {
    int best = 0;
    for (int k = 1; k <= g_dof.nZx; k++) if (g_dof.zDraws[k] > g_dof.zDraws[best]) best = k;
    if (!best) return;
    std::swap(g_dof.z, g_dof.zx[best - 1]);
    std::swap(g_dof.realDS, g_dof.zxReal[best - 1]);
    std::swap(g_dof.zDraws[0], g_dof.zDraws[best]);
    if (g_dof.zCur == 0) g_dof.zCur = best;
    else if (g_dof.zCur == best) g_dof.zCur = 0;
}

// StretchRect source / destination: a target that has a twin is copied from / into it.
static IDirect3DSurface9* Dof_MapCopy(IDirect3DSurface9* s) {
    if (!s || !g_dof.nTwin) return s;
    if (g_dof.on && !g_dof.done) {
        DofTwin* t = DofTwinOf(s);
        return t ? t->surf : s;
    }
    DofTwin* t = DofTwinSurf(s);
    return t ? t->real : s;
}

// ---------------------------------------------------------------------------- resources
static bool DofShaders(IDirect3DDevice9* d) {
    if (g_dof.psComp) return true;
    const bool was = g_internal;
    g_internal = true;
    const bool ok = MakePS(d, HLSL_DOF_FOCUS, &g_dof.psFocus) && MakePS(d, HLSL_DOF_DOWN, &g_dof.psDown) &&
                    MakePS(d, HLSL_DOF_BLUR, &g_dof.psBlur) && MakePS(d, HLSL_DOF_COPY, &g_dof.psCopy) &&
                    MakePS(d, HLSL_DOF_COMP, &g_dof.psComp);
    if (ok && g_cfg.screenshotMode) MakePS(d, HLSL_DOF_BLUR_HQ, &g_dof.psBlurHq);   // (else the usual one)
    g_internal = was;
    if (!ok) { REL(g_dof.psFocus); REL(g_dof.psDown); REL(g_dof.psBlur); REL(g_dof.psCopy); REL(g_dof.psComp); }
    return ok;
}

static bool DofTargets(IDirect3DDevice9* d, UINT w, UINT h) {
    if (g_dof.w != w || g_dof.h != h) DofFreeTargets();
    g_dof.w = w; g_dof.h = h;
    const bool was = g_internal;
    g_internal = true;
    bool ok = DofMake(d, g_dof.z, w, h, D3DUSAGE_DEPTHSTENCIL, DOF_FMT_INTZ);
    for (DofTex& t : g_dof.half) ok = ok && DofMake(d, t, (w + 1) / 2, (h + 1) / 2, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F);
    for (int i = 0; i < 2 && ok; i++) {
        const bool fresh = !g_dof.focus[i].tex;
        ok = DofMake(d, g_dof.focus[i], 1, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F);
        if (ok && fresh) g_dof.snap = 1;
    }
    g_internal = was;
    if (!ok) DofFreeTargets();
    return ok;
}

// The device's targets go back to the game's own (release, a frame that never reached its end).
static void DofRebindReal(IDirect3DDevice9* d) {
    IDirect3DSurface9* rt = g_curRT;
    if (DofTwin* t = DofTwinSurf(rt)) rt = t->real;
    if (rt) o_SetRenderTarget(d, 0, rt);
    IDirect3DSurface9* ds = DofRealDS(g_curDS);
    if (!DofOurDS(ds)) o_SetDepthStencilSurface(d, ds);
}

// A device reset / release: our surfaces unbound (the back buffer and no depth-stencil in their
// place: the game's own may be released already).
static void DofUnbindOurs(IDirect3DDevice9* d) {
    IDirect3DSurface9 *rt = 0, *ds = 0;
    d->GetRenderTarget(0, &rt);
    d->GetDepthStencilSurface(&ds);
    if (rt && DofTwinSurf(rt)) {
        IDirect3DSurface9* bb = 0;
        if (SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
            o_SetRenderTarget(d, 0, bb);
            bb->Release();
        }
    }
    if (DofOurDS(ds)) o_SetDepthStencilSurface(d, 0);
    REL(rt); REL(ds);
}

// OnRelease_C (remaster.cpp): the device is reset or released.
static void Dof_Release(bool keepShaders) {
    if (g_dof.dev) DofUnbindOurs(g_dof.dev);
    g_dof.on = g_dof.done = 0;
    g_curDS = 0;
    DofFreeTargets();
    Smaa_Release(keepShaders);
    if (!keepShaders) g_dof.resolveChecked = 0;
    if (!keepShaders) {
        REL(g_dof.psFocus); REL(g_dof.psDown); REL(g_dof.psBlur); REL(g_dof.psCopy); REL(g_dof.psComp);
        REL(g_dof.psBlurHq);
        g_dof.failed = 0;
    }
}

// glow_fix.inc H_CreateDevice
static void Dof_OnCreateDevice(IDirect3DDevice9* d) {
    g_dof.dev = d;
    g_dof.failed = 0;
    g_dof.missed = 0;
}

// ---------------------------------------------------------------------------- frame
static void DofSampler(IDirect3DDevice9* d, DWORD s, bool linear) {
    const DWORD f = linear ? D3DTEXF_LINEAR : D3DTEXF_POINT;
    d->SetSamplerState(s, D3DSAMP_MINFILTER, f);
    d->SetSamplerState(s, D3DSAMP_MAGFILTER, f);
    d->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    d->SetSamplerState(s, D3DSAMP_SRGBTEXTURE, FALSE);
}

// How the game's multisampled depth is read on this device (once): NvAPI on NVIDIA, RESZ where the
// driver has it, else not at all (twins). AMD's newer Direct3D 9 driver (amdxn32.dll) offers RESZ
// but crashes in it (AMDXN32.DLL+22BDDB, reading 288h, at the first resolve): not used there.
static void DofChooseResolve(IDirect3DDevice9* d) {
    g_dof.resolveChecked = 1;
    g_dof.resolve = DOF_RESOLVE_NONE;
    IDirect3D9* d3d = 0;
    D3DDEVICE_CREATION_PARAMETERS cp;
    D3DADAPTER_IDENTIFIER9 id;
    if (FAILED(d->GetDirect3D(&d3d)) || !d3d) return;
    if (SUCCEEDED(d->GetCreationParameters(&cp))) {
        if (SUCCEEDED(d3d->GetAdapterIdentifier(cp.AdapterOrdinal, 0, &id)) && id.VendorId == 0x10DE && DofNvLoad())
            g_dof.resolve = DOF_RESOLVE_NVAPI;
        else if (GetModuleHandleA("amdxn32.dll"))   // (the driver in use: loaded with the device)
            RLog("depth of field: AMD's driver amdxn32.dll: no RESZ (it crashes in it), the scene drawn without MSAA "
                 "while blurred (with SMAA)");
        else if (SUCCEEDED(d3d->CheckDeviceFormat(cp.AdapterOrdinal, cp.DeviceType, D3DFMT_X8R8G8B8, D3DUSAGE_RENDERTARGET,
                                                  D3DRTYPE_SURFACE, DOF_FMT_RESZ)))
            g_dof.resolve = DOF_RESOLVE_RESZ;
    }
    d3d->Release();
}

// The multisampled depth-stencil 'ds' resolved into z (RESZ: drawn with 'msRT', the target it goes
// with). Inside our own passes, before SetCommonState.
static bool DofResolveDepth(IDirect3DDevice9* d, IDirect3DSurface9* ds, IDirect3DSurface9* msRT) {
    if (g_dof.resolve == DOF_RESOLVE_NVAPI) return DofNvResolve(d, ds);
    if (g_dof.resolve != DOF_RESOLVE_RESZ || !msRT) return false;
    o_SetRenderTarget(d, 0, msRT);
    o_SetDepthStencilSurface(d, ds);
    d->SetVertexShader(0);
    d->SetPixelShader(0);
    d->SetFVF(D3DFVF_XYZ);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
    d->SetTexture(0, g_dof.z.tex);
    const float point[3] = {0.0f, 0.0f, 0.0f};
    const HRESULT hr = d->DrawPrimitiveUP(D3DPT_POINTLIST, 1, point, sizeof point);
    d->SetRenderState(D3DRS_POINTSIZE, DOF_RESZ_CODE);
    d->SetRenderState(D3DRS_POINTSIZE, 0x3F800000);     // (1.0f)
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    d->SetTexture(0, 0);
    return SUCCEEDED(hr);
}

// The first resolve on this device, checked: z cleared to a mark (with 'clearRT', single-sampled,
// of the screen's size), resolved, 16 points of it read back: some of them not the mark any more.
static const float DOF_RESOLVE_MARK = 0.123f;

static bool DofCheckResolve(IDirect3DDevice9* d, IDirect3DSurface9* ds, IDirect3DSurface9* msRT,
                            IDirect3DSurface9* clearRT) {
    o_SetRenderTarget(d, 0, clearRT);
    o_SetDepthStencilSurface(d, g_dof.z.surf);
    D3DVIEWPORT9 vp = {0, 0, g_dof.w, g_dof.h, 0.0f, 1.0f};
    d->SetViewport(&vp);
    if (FAILED(d->Clear(0, 0, D3DCLEAR_ZBUFFER, 0, DOF_RESOLVE_MARK, 0))) return false;
    o_SetDepthStencilSurface(d, 0);
    if (!DofResolveDepth(d, ds, msRT)) return false;
    IDirect3DTexture9* probe = 0;
    IDirect3DSurface9 *probeS = 0, *sys = 0;
    bool written = false;
    if (SUCCEEDED(d->CreateTexture(4, 4, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R32F, D3DPOOL_DEFAULT, &probe, 0)) &&
        SUCCEEDED(probe->GetSurfaceLevel(0, &probeS)) &&
        SUCCEEDED(d->CreateOffscreenPlainSurface(4, 4, D3DFMT_R32F, D3DPOOL_SYSTEMMEM, &sys, 0))) {
        SetCommonState(d);
        DofSampler(d, 0, false);
        float c[4] = {};
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(Pass(probeS, 4, 4, g_dof.psCopy, g_dof.z.tex, 0, c, 1)) &&
            SUCCEEDED(d->GetRenderTargetData(probeS, sys)) && SUCCEEDED(sys->LockRect(&lr, 0, D3DLOCK_READONLY))) {
            for (int y = 0; y < 4; y++) {
                const float* row = (const float*)((const BYTE*)lr.pBits + y * lr.Pitch);
                for (int x = 0; x < 4; x++)
                    if (fabsf(row[x] - DOF_RESOLVE_MARK) > 0.001f) written = true;
            }
            sys->UnlockRect();
        }
        d->SetTexture(0, 0);
        d->SetTexture(1, 0);
    }
    REL(sys); REL(probeS); REL(probe);
    return written;
}

// The game's multisampled depth-stencil resolved into z (its first time checked: not resolved, it
// is not tried again and the next frames are drawn into twins).
static bool DofResolveMultisampled(IDirect3DDevice9* d, IDirect3DSurface9* ds, IDirect3DSurface9* msRT,
                                   IDirect3DSurface9* clearRT) {
    if (g_dof.resolveChecked >= 2) return DofResolveDepth(d, ds, msRT);
    if (!clearRT) return false;
    const char* how = g_dof.resolve == DOF_RESOLVE_NVAPI ? "NvAPI" : "RESZ";
    const bool ok = DofCheckResolve(d, ds, msRT, clearRT);
    g_dof.resolveChecked = 2;
    if (ok) {
        static int s_logged;                            // (checked again on every new device)
        if (!s_logged++) RLog("depth of field: the game's multisampled depth resolved (%s): the scene keeps its MSAA", how);
    } else {
        RLog("depth of field: the game's multisampled depth could not be resolved (%s): "
             "the scene drawn without MSAA, with SMAA", how);
        g_dof.resolve = DOF_RESOLVE_NONE;
    }
    return ok;
}

// The frame starts drawn into the twins and z (Dof_AfterPresent: before anything of it is drawn).
static void DofBegin(IDirect3DDevice9* d) {
    if (g_dof.on || (g_dof.failed && GetTickCount() - g_dof.failedAt < 5000)) return;
    if (d->TestCooperativeLevel() != D3D_OK) return;    // (lost: alt-tab; reset before it is drawn again)
    IDirect3DSurface9* bb = 0;
    D3DSURFACE_DESC bd;
    if (FAILED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return;
    const bool got = SUCCEEDED(bb->GetDesc(&bd));
    bb->Release();
    if (!got) return;
    if (!g_dof.resolveChecked) DofChooseResolve(d);
    if (!DofTargets(d, bd.Width, bd.Height) || !Common_Ensure(d) || !DofShaders(d)) {
        g_dof.failed = 1;
        g_dof.failedAt = GetTickCount();
        static int s_logged;
        if (!s_logged++) RLog("depth of field: %s not available (%ux%u), tried again later",
                              g_dof.psComp ? "INTZ depth texture" : "its shaders", bd.Width, bd.Height);
        return;
    }
    g_dof.failed = 0;
    g_dof.on = 1;
    g_dof.done = 0;
    g_dof.zUsed = 0;
    g_dof.zCur = -1;
    for (int& n : g_dof.zDraws) n = 0;
    g_dof.blurred = 0;
    g_dof.twinUsed = 0;
    g_dof.msDS = g_dof.msRT = 0;
    // what the game has bound now (the device asked: the game's, the frame not drawn into ours
    // yet) is drawn into ours from here; they start cleared (the game may have cleared its own
    // already this frame)
    IDirect3DSurface9 *curRT = 0, *curDS = 0;
    d->GetRenderTarget(0, &curRT);
    d->GetDepthStencilSurface(&curDS);
    g_curRT = curRT;                                    // (the device keeps them alive)
    g_curDS = curDS;
    if (curRT) curRT->Release();
    if (curDS) curDS->Release();
    D3DVIEWPORT9 vp;
    d->GetViewport(&vp);
    IDirect3DSurface9* rt = Dof_MapRT(d, curRT);
    IDirect3DSurface9* ds = Dof_MapDS(d, curDS);
    DWORD clear = 0;
    if (rt && rt != curRT) { o_SetRenderTarget(d, 0, rt); clear |= D3DCLEAR_TARGET; }
    if (ds && ds != curDS) { o_SetDepthStencilSurface(d, ds); clear |= D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL; }
    if (clear) {
        D3DVIEWPORT9 full = {0, 0, g_dof.w, g_dof.h, 0.0f, 1.0f};
        d->SetViewport(&full);
        d->Clear(0, 0, clear, 0, 1.0f, 0);
        d->SetViewport(&vp);
    }
    if (!g_dof.logged++)
        RLog("depth of field: on (%ux%u; the game's MSAA %s)", bd.Width, bd.Height,
             g_dof.resolve == DOF_RESOLVE_NVAPI ? "kept, its depth resolved through NvAPI (checked at the first resolve)"
             : g_dof.resolve == DOF_RESOLVE_RESZ ? "kept, its depth resolved through RESZ (checked at the first resolve)"
             : "dropped while it is on, SMAA in its place");
}

// The blur, from the scene in 'src' and z, drawn into the game's own target.
static HRESULT DofDraw(IDirect3DDevice9* d, IDirect3DSurface9* target, IDirect3DTexture9* src) {
    const UINT w = g_dof.w, h = g_dof.h, hw = (w + 1) / 2, hh = (h + 1) / 2;
    const int prev = g_dof.focusCur, cur = prev ^ 1;
    float c[12];
    // focus: the reticle's depth, eased
    DofSampler(d, 0, false); DofSampler(d, 1, false);
    if (!g_dof.shot) {
        g_dof.fx = g_dof.fy = 0.5f;
        g_dof.coc = 1.0f;
        g_dof.radiusMul = g_cfg.aimingDofStrength * (1.0f + (g_cfg.dofFppMult - 1.0f) * g_dof.fppW);
    }
    c[0] = g_dof.fx; c[1] = g_dof.fy; c[2] = 0.004f; c[3] = 0.004f * w / h;
    c[4] = g_dof.snap ? 1.0f : 0.0f; c[5] = g_dof.dt; c[6] = g_cfg.aimingDofFocusMs * 0.001f;
    c[7] = (int)(g_dof.holdFocusUntil - GetTickCount()) > 0 ? 1.0f : 0.0f;
    c[8] = g_cfg.dofFocusStart; c[9] = g_cfg.dofFocusEnd; c[10] = DOF_LINEAR_FAR; c[11] = 0.0f;
    HRESULT hr[5];
    hr[0] = Pass(g_dof.focus[cur].surf, 1, 1, g_dof.psFocus, g_dof.z.tex, g_dof.focus[prev].tex, c, 3);
    g_dof.focusCur = cur;
    g_dof.snap = 0;
    // half size
    DofSampler(d, 0, true); DofSampler(d, 1, false); DofSampler(d, 2, false);
    d->SetTexture(2, g_dof.focus[cur].tex);
    c[0] = 1.0f / w; c[1] = 1.0f / h; c[2] = DOF_LINEAR_FAR; c[3] = g_dof.coc;
    hr[1] = Pass(g_dof.half[0].surf, hw, hh, g_dof.psDown, src, g_dof.z.tex, c, 1);
    // blur across, then down
    const float radius = DOF_RADIUS * h * g_dof.strength * g_dof.radiusMul;
    // the screenshot mode: the finer blur, twice (two Gaussians of r / sqrt 2 make one of r)
    const bool hq = g_dof.shot && g_dof.psBlurHq;
    IDirect3DPixelShader9* blur = hq ? g_dof.psBlurHq : g_dof.psBlur;
    DofSampler(d, 0, true);
    hr[2] = hr[3] = S_OK;
    for (int it = 0; it < (hq ? 2 : 1); it++) {
        c[4] = hq ? radius * 0.7071f : radius; c[5] = c[6] = c[7] = 0.0f;
        c[0] = 1.0f / hw; c[1] = 0.0f; c[2] = c[3] = 0.0f;
        if (FAILED(Pass(g_dof.half[1].surf, hw, hh, blur, g_dof.half[0].tex, 0, c, 2))) hr[2] = E_FAIL;
        c[0] = 0.0f; c[1] = 1.0f / hh;
        if (FAILED(Pass(g_dof.half[0].surf, hw, hh, blur, g_dof.half[1].tex, 0, c, 2))) hr[3] = E_FAIL;
    }
    // into the game's target
    DofSampler(d, 0, false); DofSampler(d, 1, true); DofSampler(d, 2, false); DofSampler(d, 3, false);
    d->SetTexture(2, g_dof.z.tex);
    d->SetTexture(3, g_dof.focus[cur].tex);
    c[0] = DOF_LINEAR_FAR; c[1] = radius; c[2] = g_dof.coc; c[3] = 0.0f;
    hr[4] = Pass(target, w, h, g_dof.psComp, src, g_dof.half[0].tex, c, 1);
    for (DWORD s = 0; s < 4; s++) d->SetTexture(s, 0);
    for (const HRESULT r : hr)
        if (FAILED(r)) return r;
    return S_OK;
}

// The 3D scene is done (DOF_FUNC_SCENE returned): blurred into the game's own target, then
// the rest of the frame goes there.
static void DofSceneEnd() {
    IDirect3DDevice9* d = g_dof.dev;
    if (!g_dof.on || g_dof.done || g_internal || !d) return;
    IDirect3DSurface9* target = g_curRT;
    if (DofTwin* t = DofTwinSurf(target)) target = t->real;
    D3DSURFACE_DESC td;
    if (!DofScreenSize(target, &td)) return;           // a scene drawn into a texture: not the view
    if (!g_dof.zUsed) {                                 // (its depth not the screen's size)
        static int s_logged;
        if (!s_logged++) RLog("depth of field: the view was drawn without a depth buffer of the screen's size");
        return;
    }
    if (!Common_Ensure(d)) return;                      // (Dof_OnPresent copies the twins then)
    if (g_dof.blurred) {                                // (before the goggles' warp): handed over
        g_dof.done = 1;
        g_internal = true;
        g_b.sb->Capture();
        SetCommonState(d);
        if (DofTwin* t = DofTwinOf(target)) {
            DofSampler(d, 0, false);
            float c[4] = {};
            Pass(target, td.Width, td.Height, g_dof.psCopy, t->tex, 0, c, 1);
            d->SetTexture(0, 0);
            d->SetTexture(1, 0);
        }
        o_SetRenderTarget(d, 0, target);
        o_SetDepthStencilSurface(d, DofRealDS(g_curDS));
        g_b.sb->Apply();
        g_internal = false;
        return;
    }
    DofPickSceneDepth();
    IDirect3DTexture9* src = 0;
    DofTwin* twin = DofTwinOf(target);
    if (twin) src = twin->tex;
    else {                                              // the game's own single-sampled target: copied
        if (g_dof.copy.tex && g_dof.copyFmt != td.Format) DofFree(g_dof.copy);
        g_internal = true;
        const bool ok = DofMake(d, g_dof.copy, td.Width, td.Height, D3DUSAGE_RENDERTARGET, td.Format);
        g_internal = false;
        if (ok) g_dof.copyFmt = td.Format;
        if (ok && SUCCEEDED(o_StretchRect(d, target, 0, g_dof.copy.surf, 0, D3DTEXF_NONE))) src = g_dof.copy.tex;
    }
    g_dof.done = 1;
    g_internal = true;
    g_b.sb->Capture();
    // drawn with the game's MSAA: its depth resolved (not: no blur this frame, the next in twins)
    const bool depth = !g_dof.msDS || DofResolveMultisampled(d, g_dof.msDS, target, src ? g_dof.copy.surf : 0);
    SetCommonState(d);
    if (twin)                                           // drawn without the game's MSAA
        if (IDirect3DTexture9* aa = Smaa_Apply(d, src, g_dof.z.tex)) src = aa;
    const HRESULT hr = !depth ? S_OK : src ? DofDraw(d, target, src) : E_FAIL;
    if (FAILED(hr)) {
        g_dof.failed = 1;
        g_dof.failedAt = GetTickCount();
        static int s_logged;
        if (!s_logged++) RLog("depth of field: drawing it failed (%08lX, %s), tried again later", (unsigned long)hr,
                              src ? "draw" : "no copy of the scene");
    } else {
        g_dof.missed = 0;
    }
    o_SetRenderTarget(d, 0, target);                    // first: it resets the viewport
    IDirect3DSurface9* ds = DofRealDS(g_curDS);
    o_SetDepthStencilSurface(d, ds);
    g_b.sb->Apply();
    g_internal = false;
}

// Present (glow_fix.inc): a frame drawn into the twins that never reached its scene's end (no 3D
// view drawn: a menu) gets what was drawn into them copied to the game's own; the frame ends.
static void Dof_OnPresent(IDirect3DDevice9* d) {
    if (!g_dof.on) return;
    if (!g_dof.done && ++g_dof.missed >= 3 && !g_dof.hold) {
        g_dof.hold = 1;
        g_dof.strength = 0.0f;
        static int s_logged;
        if (!s_logged++) RLog("depth of field: frames without the 3D view: held until it is drawn again");
    }
    if (!g_dof.done && g_dof.nTwin && Common_Ensure(d) && g_dof.psCopy) {
        g_internal = true;
        g_b.sb->Capture();
        SetCommonState(d);
        DofSampler(d, 0, false);
        for (int i = 0; i < g_dof.nTwin; i++) {
            D3DSURFACE_DESC dd;
            if (FAILED(g_dof.twin[i].real->GetDesc(&dd))) continue;
            float c[4] = {};
            Pass(g_dof.twin[i].real, dd.Width, dd.Height, g_dof.psCopy, g_dof.twin[i].tex, 0, c, 1);
        }
        d->SetTexture(0, 0);
        d->SetTexture(1, 0);
        g_b.sb->Apply();
        g_internal = false;
    }
    g_dof.on = 0;
    g_dof.done = 0;
    DofRebindReal(d);
}

// H_FpCalcView site 0 (UGameEngine::Draw, after first_person.inc's FpCalcView): aiming, in a camera
// view or in first person at Sam's eyes, or not.
static void Dof_OnView(void* ctrl) {
    if ((!g_cfg.dofOn && !Shot_Active()) || !g_dof.dev) return;
    static LARGE_INTEGER s_last, s_freq;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!s_freq.QuadPart) QueryPerformanceFrequency(&s_freq);
    float dt = s_last.QuadPart ? (float)((double)(now.QuadPart - s_last.QuadPart) / s_freq.QuadPart) : 0.0f;
    s_last = now;
    if (dt < 0.0f || dt > 0.25f) dt = 0.0f;             // (a pause, a load)
    g_dof.dt = dt;
    static void* s_cls;
    static int s_rendOff = -1;
    int vision = 0;                                     // thermal vision or EMF: no blur at all
    int rm = DOF_RENDMAP_NORMAL;
    if (ctrl && ObjPtrOk(ctrl)) {
        void* cls = *(void**)((BYTE*)ctrl + 0x24);
        if (cls != s_cls) { s_cls = cls; s_rendOff = BhPropOffset(ctrl, L"RendMap", L"IntProperty"); }
        if (s_rendOff > 0) rm = *(int*)((BYTE*)ctrl + s_rendOff);
        vision = rm == DOF_RENDMAP_THERMAL || rm == DOF_RENDMAP_EMF;
    }
    const int kind = ctrl && ObjPtrOk(ctrl) && !vision && !GameIsLoading() ? FpStateKind(ctrl) : -1;
    const int camera = kind >= 0 && g_cfg.dofCameras &&
                       (!_wcsicmp(g_fpState, L"s_EEV") || !_wcsicmp(g_fpState, L"S_Camera") ||
                        !_wcsicmp(g_fpState, L"s_OpticCable"));
    const int throwing = kind >= 0 && !_wcsicmp(g_fpState, L"s_Throw");   // aiming a throw
    const int firstPerson = kind >= 0 && g_cfg.dofFirstPerson && g_fpEyesView;
    int aiming = ((kind == 6 || throwing) && g_cfg.aimingDof && _wcsicmp(g_fpState, L"s_SwitchAttachment")) ||
                 camera || firstPerson;
    // the screenshot mode (screenshot.inc): its own depth of field, on its focus point, or none
    int shotWant = 0;
    float sfx, sfy, srad, scoc;
    g_dof.shot = Shot_Dof(&shotWant, &sfx, &sfy, &srad, &scoc);
    if (g_dof.shot) {
        aiming = shotWant && !vision && kind >= 0;
        if (aiming && (sfx != g_dof.shotFx || sfy != g_dof.shotFy || g_dof.strength <= 0.0f)) g_dof.snap = 1;
        g_dof.shotFx = g_dof.fx = sfx;
        g_dof.shotFy = g_dof.fy = sfy;
        g_dof.radiusMul = srad;
        g_dof.coc = scoc;
        g_dof.strength = aiming ? 1.0f : 0.0f;          // (the game held: at once)
        g_dof.warpView = rm != DOF_RENDMAP_NORMAL;
        if (g_dof.hold && aiming) { g_dof.hold = 0; g_dof.missed = 0; }
        g_dof.viewSeen = 1;
        if (aiming) g_dof.lastActive = GetTickCount();
        return;
    }
    g_dof.warpView = rm != DOF_RENDMAP_NORMAL || camera;
    // first person alone (not aiming, no camera view): FPPDoFStrengthMultiplier, eased in and out
    g_dof.fppOnly = firstPerson && !camera && !((kind == 6 || throwing) && g_cfg.aimingDof);
    g_dof.fppW += g_dof.fppOnly ? dt / DOF_IN_TIME : -dt / DOF_IN_TIME;
    if (g_dof.fppW > 1.0f || (g_dof.fppOnly && g_dof.strength <= 0.0f)) g_dof.fppW = g_dof.fppOnly ? 1.0f : 0.0f;
    if (g_dof.fppW < 0.0f) g_dof.fppW = 0.0f;
    static HcBool s_leftProp;                           // changing hands (Q): the focus is held meanwhile
    static int s_lastLeft = -1;
    const int left = kind >= 0 ? HcBoolProp(ctrl, L"bLeftHandness", s_leftProp) : s_lastLeft;
    if (s_lastLeft >= 0 && left != s_lastLeft) g_dof.holdFocusUntil = GetTickCount() + DOF_HAND_HOLD_MS;
    s_lastLeft = left;
    if (vision) g_dof.strength = 0.0f;
    if (g_dof.hold) {                                   // (Dof_OnPresent): till drawn again or not wanted
        if (!aiming) { g_dof.hold = 0; g_dof.missed = 0; }
        g_dof.strength = 0.0f;
        g_dof.viewSeen = 1;
        return;
    }
    if (aiming && g_dof.strength <= 0.0f) {
        // the focus jumps to the reticle's depth only after a break (a short one, as changing hands
        // or grips: from where it was)
        if (GetTickCount() - g_dof.lastActive > DOF_REFOCUS_MS) g_dof.snap = 1;
    }
    g_dof.strength += aiming ? dt / DOF_IN_TIME : -dt / DOF_OUT_TIME;
    if (g_dof.strength > 1.0f) g_dof.strength = 1.0f;
    if (g_dof.strength < 0.0f || (!aiming && !dt)) g_dof.strength = 0.0f;
    if (aiming && g_dof.strength <= 0.0f) g_dof.strength = 0.001f;   // (the first frame)
    if (g_dof.strength > 0.0f) g_dof.lastActive = GetTickCount();
    g_dof.viewSeen = 1;
}

// Right after the present (glow_fix.inc): aiming, the next frame is drawn into the twins and z
// from its start (the view's set-up, H_FpCalcView, comes after the game has drawn the scene).
static void Dof_AfterPresent(IDirect3DDevice9* d) {
    if (!g_dof.viewSeen) g_dof.strength = 0.0f;           // no view drawn (a menu, a load)
    g_dof.viewSeen = 0;
    if ((g_cfg.dofOn || g_dof.shot) && g_dof.strength > 0.0f) DofBegin(d);
}

// The goggles' fisheye warp is about to draw the scene (a texture of the screen's size on one of
// its stages): it gets the blurred scene instead.
extern "C" void __stdcall FishEyeBlit_C(void* magma);   // gameplay.inc
extern "C" void FishEyeDip_Hook();

extern "C" void __stdcall DofWarp_C(BYTE* magma) {
    IDirect3DDevice9* d = magma ? *(IDirect3DDevice9**)(magma + DOF_MAGMA_DEV) : 0;
    if (!d) return;
    int stage = -1;
    IDirect3DTexture9* scene = 0;
    D3DSURFACE_DESC sd;
    if (g_dof.on && !g_dof.done && !g_dof.blurred && g_dof.zUsed && g_dof.warpView && !g_internal && d == g_dof.dev)
        for (int s = 0; s < 8 && stage < 0; s++) {
            IDirect3DBaseTexture9* b = g_curTex[s];
            if (!b || b->GetType() != D3DRTYPE_TEXTURE) continue;
            if (SUCCEEDED(((IDirect3DTexture9*)b)->GetLevelDesc(0, &sd)) && sd.Width == g_dof.w && sd.Height == g_dof.h) {
                stage = s;
                scene = (IDirect3DTexture9*)b;
            }
        }
    bool swapped = false;
    if (scene && Common_Ensure(d)) {
        if (g_dof.out.tex && g_dof.outFmt != sd.Format) DofFree(g_dof.out);
        g_internal = true;
        const bool ok = DofMake(d, g_dof.out, sd.Width, sd.Height, D3DUSAGE_RENDERTARGET, sd.Format);
        if (ok) {
            g_dof.outFmt = sd.Format;
            IDirect3DSurface9 *rt = 0, *ds = 0;
            d->GetRenderTarget(0, &rt);
            d->GetDepthStencilSurface(&ds);
            g_b.sb->Capture();
            // drawn with the game's MSAA: its depth resolved (not: no blur this frame)
            const bool depth = !g_dof.msDS || DofResolveMultisampled(d, g_dof.msDS, g_dof.msRT, g_dof.out.surf);
            SetCommonState(d);
            DofPickSceneDepth();
            IDirect3DTexture9* src = scene;
            if (g_dof.twinUsed)                         // drawn without the game's MSAA
                if (IDirect3DTexture9* aa = Smaa_Apply(d, scene, g_dof.z.tex)) src = aa;
            const HRESULT hr = depth ? DofDraw(d, g_dof.out.surf, src) : E_FAIL;
            if (rt) o_SetRenderTarget(d, 0, rt);                // first: it resets the viewport
            o_SetDepthStencilSurface(d, ds);
            g_b.sb->Apply();
            REL(rt); REL(ds);
            if (SUCCEEDED(hr)) {
                g_dof.blurred = 1;
                o_SetTexture(d, stage, g_dof.out.tex);
                swapped = true;
            }
        }
        g_internal = false;
    }
    if (g_dof.fishOff) FishEyeBlit_C(magma);
    else d->DrawIndexedPrimitive(D3DPT_TRIANGLESTRIP, *(INT*)(magma + DOF_MAGMA_VB), 0, 0x1000, 0, 0x1F40);   // (as the game: 5)
    if (swapped) o_SetTexture(d, stage, scene);
}

extern "C" void DofWarpDip_Hook();
asm(
    ".text\n"
    ".globl _DofWarpDip_Hook\n"
    "_DofWarpDip_Hook:\n"                 // in place of the mesh draw: esi = render device
    "    pushl %esi\n"
    "    call _DofWarp_C@4\n"
    "    popl %esi\n"
    "    ret $4\n"
);

typedef void (__attribute__((thiscall)) *DofSceneFn)(void*, void*, int, void*);

static void __attribute__((thiscall)) H_DofScene(void* node, void* ri, int a, void* b) {
    if (!g_dof.on && g_dof.hold) { g_dof.hold = 0; g_dof.missed = 0; }   // the 3D view is drawn again
    ((DofSceneFn)VA(DOF_FUNC_SCENE))(node, ri, a, b);
    DofSceneEnd();
    Cc_SceneEnd();                      // colour correction (before the screenshot mode's copy)
    Shot_SceneEnd();                    // screenshot mode: the scene copied (no HUD, menus, subtitles)
}

// The shaders compiled ahead, on a thread of their own (compiled at the first blurred frame, they
// stalled it).
static DWORD WINAPI DofShaderWarm(void*) {
    for (const char* h : {HLSL_DOF_FOCUS, HLSL_DOF_DOWN, HLSL_DOF_BLUR, HLSL_DOF_COPY, HLSL_DOF_COMP}) HlslCode(h, true);
    if (g_cfg.screenshotMode) HlslCode(HLSL_DOF_BLUR_HQ, true);
    Smaa_Warm();
    return 0;
}

// At start-up (also for the colour correction and the screenshot mode: the scene's end).
static int g_dofHooked;   // the hooks are in

static void ApplyDofHooks() {
    if (g_dofHooked) return;                     // (always: the colour correction's scene end)
    const BYTE call[1] = {0xE8};
    if (!Check(DOF_SITE_SCENE, call, 1) || Rel32Target(DOF_SITE_SCENE) != VA(DOF_FUNC_SCENE)) {
        RLog("depth of field: scene site not matching, off (and the screenshot mode, the colour correction)");
        g_cfg.dofOn = 0;
        g_cfg.screenshotMode = 0;
        return;
    }
    PatchRel32(DOF_SITE_SCENE, 0xE8, (void*)H_DofScene);
    g_dofHooked = 1;
    const BYTE stock[6] = {0x8B, 0x8E, 0xD8, 0x56, 0x00, 0x00};   // mov ecx, [esi+56D8h]
    const BYTE jmp[1] = {0xE9};
    g_dof.fishOff = Check(DOF_SITE_WARP, jmp, 1) && Rel32Target(DOF_SITE_WARP) == (DWORD)FishEyeDip_Hook;
    if (g_dof.fishOff || Check(DOF_SITE_WARP, stock, 6)) PatchRel32(DOF_SITE_WARP, 0xE9, (void*)DofWarpDip_Hook);
    else RLog("depth of field: goggles warp site not matching (blur not lined up in night vision)");
    Smaa_Sources();
    if (HANDLE t = CreateThread(0, 0, DofShaderWarm, 0, 0, 0)) CloseHandle(t);
}
