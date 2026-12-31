// ------------------------------------------------------------------------------------------------
// reflections.inc - flat reflections ([Effects] ReflectionQuality: their size, 100 / 75 / 50 / 25 %
// of the scene's; 0: off, the game's cubemaps; the REMASTERED settings tab sets it while playing).
//
// The surfaces the game gives a reflection (its environment map pass, the shader dumped as
// ps_7535637C: wet ground, puddles, pools, polished floors...) that face up reflect the scene
// instead of their baked cubemap, from up to RF_PLANES reflections a frame, of the floors in view:
//   - the floors: each draw of that pass is drawn again into a small target of ours (RF_PROBE_W x
//     RF_PROBE_H, with its own depth: the nearest surface's height at each point and whether it
//     faces up; Refl_ProbeBegin / Refl_ProbeEnd),
//     read back two frames later (Refl_OnPresent); the planes are the flat floors in view
//     (ReflReadPlanes: many points at one height; slopes and uneven ground never are), kept while
//     seen;
//   - each plane's reflection: the game's own mirror (0x10AF4050: a mirror scene node, the parent
//     camera reflected through the material's ReflectionPlane at +5Ch, an oblique near plane on it,
//     the zone at +6Ch) made for it once a frame before the level's surfaces are drawn
//     (0x10AFBE10: they read this frame's, made from this frame's view), its sky drawn as the
//     camera's (the game draws none in a mirror: ReflSkyThunk / ReflSky2Thunk), and drawn at
//     ReflectionQuality % of the scene's size into a target of ours (multisampled as the game's own
//     scene, its anti-aliasing setting, resolved into the plane's texture): the game's scene target and
//     depth-stencil are swapped for ours while it draws (H_SetRenderTarget /
//     H_SetDepthStencilSurface), its viewports and scissor rectangles scaled to it
//     (H_SetViewport / H_SetScissorRect), its copies of the scene made into textures of ours
//     (Refl_MapCopy / Refl_MapTex), no soft shadows in it (glow_fix.inc), its lights' glow added
//     (ReflGlow);
//   - the pass's shader reads them (RfPatch) for every surface facing up ON a plane (within
//     RF_ON_PLANE of its height, faded out by RF_OFF_PLANE), at the pixel's own place: the
//     reflection as it is; a slope, uneven ground, a surface at no plane's height keeps the game's
//     cubemap; the material's strength, specular mask and fresnel kept. As glossy as the material is:
//     its gloss (Gloss Level + the normal map's alpha x Gloss Strength, from its lit pass: Refl_OnDraw)
//     against the glossiest reflecting material's: a rough one (stone around a pool, a broad
//     highlight) keeps its cubemap, and is no floor for a plane either (the probe weighs it alike).
// The heights and points are the world's: from the eye the game's shaders see (the view actor's
// Location: in the screenshot mode Sam's view, not the free camera's) and the view's own
// projection, so the reflections stay in place as the camera moves.
// ------------------------------------------------------------------------------------------------

static const DWORD RF_SITE          = 0x10AFBE10;   // level draw: RI->SetPassMode(0) before its surfaces are drawn
static const DWORD RF_FUNC_MIRROR   = 0x10AF4050;   // cdecl FMirrorSceneNode* (drawList, material, flag)
static const DWORD RF_FUNC_CUBECAST = 0x109A9CE0;   // cdecl Cast<ACubemapSampleInfo>(actor)
static const DWORD RF_VT_CAMERA     = 0x110DA704;   // FCameraSceneNode vtable
static const BYTE  RF_SITE_BYTES[12] = {0x8B, 0x16, 0x6A, 0x00, 0x8B, 0xCE, 0xFF, 0x92, 0x10, 0x01, 0x00, 0x00};
static const DWORD RF_VT_MIRROR     = 0x110DA794;   // FMirrorSceneNode vtable (+1Ch: 1, a mirror)
static const DWORD RF_SITE_SKY      = 0x10AFBCE0;   // level draw: scene node +1Ch before its sky pass 2 (0x10AFBCF0 - 0x10AFBD4E)
static const BYTE  RF_SITE_SKY_BYTES[8] = {0x8B, 0x45, 0x00, 0x8B, 0xCD, 0xFF, 0x50, 0x1C};
static const DWORD RF_SITE_SKY2     = 0x10AFBE35;   // the same after its surfaces (its mirrors, sky pass 1)
static const BYTE  RF_SITE_SKY2_BYTES[11] = {0x8B, 0x45, 0x00, 0x83, 0xC4, 0x18, 0x8B, 0xCD, 0xFF, 0x50, 0x1C};
static const DWORD RF_FUNC_SKY      = 0x10AEF360;   // cdecl draw the list's sky nodes (list, ri, pass, flag)
static const int   RF_PLANES = 2;
static const UINT  RF_PROBE_W = 128, RF_PROBE_H = 72;
static const int   RF_PROBE_RING = 3;               // (read two frames after it is drawn)

typedef void* (__cdecl *RfMirrorFn)(void*, void*, int);
typedef void* (__cdecl *RfCastFn)(void*);
typedef void (__attribute__((thiscall)) *RfRiIntFn)(void*, int);
typedef void (__attribute__((thiscall)) *RfRiTransformFn)(void*, int, void*, float, float);

struct RfPlane {
    float z = 0;                     // its height (FPlane 0, 0, 1, z)
    int ok = 0;
    DWORD seen = 0;                  // g_frameNo it was last found in
    IDirect3DTexture9* tex = 0;      // its reflection (ReflectionQuality % of the scene's size, its format)
    IDirect3DSurface9* surf = 0;
    DWORD drawnFrame = 0;            // g_frameNo of its last reflection (0: none)
    float drawnZ = 0;
};

static struct RfState {
    IDirect3DDevice9*  dev = 0;
    int failed = 0;                  // targets not made: not tried again till the device is released
    RfPlane plane[RF_PLANES];
    IDirect3DSurface9* ds = 0;       // the reflections' depth-stencil
    IDirect3DSurface9* msRT = 0;     // the multisampled target they are drawn into (0: straight into theirs)
    D3DMULTISAMPLE_TYPE ms = D3DMULTISAMPLE_NONE;
    D3DMULTISAMPLE_TYPE gameMs = D3DMULTISAMPLE_NONE;   // the game's scene target's (they were made for)
    DWORD gameMsQ = 0;
    UINT w = 0, h = 0; D3DFORMAT fmt = D3DFMT_UNKNOWN;
    // their glow: 1/2, 1/4, 1/8 of their size down, 1/4 and 1/2 up (ReflGlow)
    Level glow[5];
    IDirect3DPixelShader9* brightPS = 0;
    int glowFailed = 0;
    // the probe
    IDirect3DTexture9* probeTex[RF_PROBE_RING] = {};
    IDirect3DSurface9* probeSurf[RF_PROBE_RING] = {};
    IDirect3DSurface9* probeSys = 0;
    IDirect3DSurface9* probeDepth = 0;      // its depth (the nearest surface is the one kept)
    std::map<std::vector<DWORD>, IDirect3DPixelShader9*> probePS;   // the probe's shader of each variant (by its code; 0: not made)
    int probeFailed = 0;
    DWORD probeFrame[RF_PROBE_RING] = {};   // g_frameNo drawn in (0: not)
    float probeEyeZ[RF_PROBE_RING] = {};
    float eyeZ = 0;                  // the view's height (the last level draw's)
    // while a reflection draws
    int redirect = 0;                // the game's scene target / depth-stencil are swapped for ours
    int onOurs = 0;                  // ours is bound: viewports and scissors fitted
    IDirect3DSurface9* gameRT = 0;   // the game's scene target and depth-stencil (its own view)
    IDirect3DSurface9* gameDS = 0;
    UINT gameW = 0, gameH = 0;
    IDirect3DSurface9* ourRT = 0;
    IDirect3DSurface9* ourDS = 0;
    UINT ourW = 0, ourH = 0;
    int busy = 0;
    int drawn = 0;                   // the frame's done (shown at the present)
    UINT drawnW = 0, drawnH = 0;     // the scene target they were drawn for
} g_rf;

// The game's copies of its scene (StretchRect into a texture: refraction...) made
// while our view draws: copies of ours, into textures of ours of our size (RfCopy), read
// in their place while it draws; the game's copies keep the frame's.
struct RfCopy { IDirect3DTexture9* game; UINT w, h; IDirect3DTexture9* tex; IDirect3DSurface9* surf; };
static RfCopy g_rfCopy[8];
static int g_rfCopyN;

static void ReflCopiesRelease() {
    for (int i = 0; i < g_rfCopyN; i++) { REL(g_rfCopy[i].surf); REL(g_rfCopy[i].tex); }
    g_rfCopyN = 0;
}

static void ReflProbeRelease() {
    for (int i = 0; i < RF_PROBE_RING; i++) { REL(g_rf.probeSurf[i]); REL(g_rf.probeTex[i]); g_rf.probeFrame[i] = 0; }
    REL(g_rf.probeSys);
    REL(g_rf.probeDepth);
    for (auto& k : g_rf.probePS) REL(k.second);
    g_rf.probePS.clear();
    g_rf.probeFailed = 0;
}

static void ReflPlanesRelease() {
    for (RfPlane& p : g_rf.plane) { REL(p.surf); REL(p.tex); p.drawnFrame = 0; }
    REL(g_rf.ds);
    REL(g_rf.msRT);
    for (Level& L : g_rf.glow) FreeLevel(L);
    REL(g_rf.brightPS);
    g_rf.glowFailed = 0;
}

static void Refl_Release() {
    ReflCopiesRelease();
    ReflPlanesRelease();
    ReflProbeRelease();
    g_rf.gameMs = D3DMULTISAMPLE_NONE;                    // (the setting read anew from the scene)
    g_rf.gameMsQ = 0;
    g_rf.failed = 0;
    g_rf.drawn = 0;
}

// --------------------------------------------------------------------------------- the targets
static bool ReflTargets(IDirect3DDevice9* d) {
    if (g_rf.dev != d) { Refl_Release(); g_rf.dev = d; }
    if (g_rf.failed || !g_curRT || g_curRTw < 64 || g_curRTh < 64) return false;
    D3DSURFACE_DESC gd;
    if (FAILED(g_curRT->GetDesc(&gd))) return false;
    UINT w = (gd.Width * g_cfg.reflQuality + 50) / 100, h = (gd.Height * g_cfg.reflQuality + 50) / 100;
    if (w < 16) w = 16;
    if (h < 16) h = 16;
    // (a frame drawn without the game's multisampling for a while, dof.inc's: kept as they are; a
    // change of the setting resets the device: made anew)
    const bool msChanged = gd.MultiSampleType != D3DMULTISAMPLE_NONE &&
                           (g_rf.gameMs != gd.MultiSampleType || g_rf.gameMsQ != gd.MultiSampleQuality);
    if (g_rf.ds && (g_rf.w != w || g_rf.h != h || g_rf.fmt != gd.Format || msChanged)) ReflPlanesRelease();
    if (g_rf.ds) return true;
    g_internal = true;
    // drawn with the game's own multisampling (its scene target's: its anti-aliasing setting),
    // resolved into the plane's texture: no crawling edges in the reflection as the camera moves;
    // none (or not made): straight into it
    if (gd.MultiSampleType != D3DMULTISAMPLE_NONE) { g_rf.gameMs = gd.MultiSampleType; g_rf.gameMsQ = gd.MultiSampleQuality; }
    g_rf.ms = g_rf.gameMs;
    if (g_rf.ms != D3DMULTISAMPLE_NONE &&
        (FAILED(d->CreateRenderTarget(w, h, gd.Format, g_rf.ms, g_rf.gameMsQ, FALSE, &g_rf.msRT, 0)) ||
         FAILED(d->CreateDepthStencilSurface(w, h, D3DFMT_D24S8, g_rf.ms, g_rf.gameMsQ, TRUE, &g_rf.ds, 0)))) {
        REL(g_rf.msRT); REL(g_rf.ds);
        g_rf.ms = D3DMULTISAMPLE_NONE;
    }
    bool ok = g_rf.ds || SUCCEEDED(d->CreateDepthStencilSurface(w, h, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &g_rf.ds, 0));
    for (RfPlane& p : g_rf.plane)
        ok = ok && SUCCEEDED(d->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, gd.Format, D3DPOOL_DEFAULT, &p.tex, 0)) &&
             SUCCEEDED(p.tex->GetSurfaceLevel(0, &p.surf));
    g_internal = false;
    if (!ok) {
        ReflPlanesRelease();
        g_rf.failed = 1;
        RLog("reflections: targets %ux%u (format %d) not made", w, h, (int)gd.Format);
        return false;
    }
    g_rf.w = w; g_rf.h = h; g_rf.fmt = gd.Format;
    return true;
}

// H_SetRenderTarget / H_SetDepthStencilSurface while ours draws: the game's scene target and
// depth-stencil are ours (0: not one of them).
static IDirect3DSurface9* Refl_MapRT(IDirect3DSurface9* s) {
    if (!g_rf.redirect) return 0;
    g_rf.onOurs = s && s == g_rf.gameRT;
    return g_rf.onOurs ? g_rf.ourRT : 0;
}

static IDirect3DSurface9* Refl_MapDS(IDirect3DSurface9* s) {
    return g_rf.redirect && s && s == g_rf.gameDS ? g_rf.ourDS : 0;
}

static LONG ReflScale(LONG v, UINT ours, UINT game) { return game ? (LONG)(((LONGLONG)v * ours + game / 2) / game) : v; }

// Ours bound: a viewport larger than it (the game's scene's) scaled to it; one that fits kept.
static HRESULT __stdcall H_SetViewport(IDirect3DDevice9* d, const D3DVIEWPORT9* vp) {
    if (g_internal || !g_rf.onOurs || !vp || (vp->X + vp->Width <= g_rf.ourW && vp->Y + vp->Height <= g_rf.ourH))
        return o_SetViewport(d, vp);
    D3DVIEWPORT9 v = *vp;
    v.X = (DWORD)ReflScale(vp->X, g_rf.ourW, g_rf.gameW);
    v.Y = (DWORD)ReflScale(vp->Y, g_rf.ourH, g_rf.gameH);
    v.Width = (DWORD)ReflScale(vp->Width, g_rf.ourW, g_rf.gameW);
    v.Height = (DWORD)ReflScale(vp->Height, g_rf.ourH, g_rf.gameH);
    if (v.X >= g_rf.ourW) v.X = g_rf.ourW - 1;
    if (v.Y >= g_rf.ourH) v.Y = g_rf.ourH - 1;
    if (v.Width < 1) v.Width = 1;
    if (v.Height < 1) v.Height = 1;
    if (v.X + v.Width > g_rf.ourW) v.Width = g_rf.ourW - v.X;
    if (v.Y + v.Height > g_rf.ourH) v.Height = g_rf.ourH - v.Y;
    return o_SetViewport(d, &v);
}

static HRESULT __stdcall H_SetScissorRect(IDirect3DDevice9* d, const RECT* r) {
    if (g_internal || !g_rf.onOurs || !r || (r->right <= (LONG)g_rf.ourW && r->bottom <= (LONG)g_rf.ourH))
        return o_SetScissorRect(d, r);
    RECT s = {ReflScale(r->left, g_rf.ourW, g_rf.gameW), ReflScale(r->top, g_rf.ourH, g_rf.gameH),
              ReflScale(r->right, g_rf.ourW, g_rf.gameW), ReflScale(r->bottom, g_rf.ourH, g_rf.gameH)};
    return o_SetScissorRect(d, &s);
}

static int Refl_Drawing() { return g_rf.redirect; }

static const GUID RF_IID_TEXTURE = {0x85c31227, 0x3de5, 0x4f00, {0x9b, 0x3a, 0xf1, 0x1a, 0xc3, 0x8c, 0x18, 0xb5}};   // IDirect3DTexture9

// glow_fix.inc H_StretchRect: true when it is ours (s / ds changed to ours).
static bool Refl_MapCopy(IDirect3DDevice9* d, IDirect3DSurface9** s, IDirect3DSurface9** ds) {
    if (!g_rf.redirect || !*s || *s != g_rf.gameRT) return false;
    *s = g_rf.ourRT;
    if (!*ds || *ds == g_rf.ourRT) return true;
    IDirect3DTexture9* tex = 0;
    if (FAILED((*ds)->GetContainer(RF_IID_TEXTURE, (void**)&tex)) || !tex) return true;
    tex->Release();                                       // (the game keeps it)
    for (int i = 0; i < g_rfCopyN; i++)
        if (g_rfCopy[i].game == tex && g_rfCopy[i].w == g_rf.ourW && g_rfCopy[i].h == g_rf.ourH) { *ds = g_rfCopy[i].surf; return true; }
    D3DSURFACE_DESC dd;
    if (g_rfCopyN >= 8 || FAILED((*ds)->GetDesc(&dd))) return true;
    RfCopy c = {tex, g_rf.ourW, g_rf.ourH, 0, 0};
    g_internal = true;
    const bool ok = SUCCEEDED(d->CreateTexture(c.w, c.h, 1, D3DUSAGE_RENDERTARGET, dd.Format, D3DPOOL_DEFAULT, &c.tex, 0)) &&
                    SUCCEEDED(c.tex->GetSurfaceLevel(0, &c.surf));
    g_internal = false;
    if (!ok) { REL(c.surf); REL(c.tex); return true; }
    g_rfCopy[g_rfCopyN++] = c;
    *ds = c.surf;
    return true;
}

// glow_fix.inc H_SetTexture: in our views, the game's scene copy read as ours. The stages given
// ours get the game's back when the view is done (ReflEnd): the game keeps what it bound and does
// not bind it again.
static IDirect3DBaseTexture9* g_rfStageGame[16];
static DWORD g_rfStageMapped;
static IDirect3DBaseTexture9* Refl_MapTex(DWORD st, IDirect3DBaseTexture9* t) {
    if (!g_rf.redirect || st >= 16) return t;
    g_rfStageMapped &= ~(1u << st);
    if (!t) return t;
    for (int i = 0; i < g_rfCopyN; i++)
        if (g_rfCopy[i].game == t && g_rfCopy[i].w == g_rf.ourW && g_rfCopy[i].h == g_rf.ourH) {
            g_rfStageGame[st] = t;
            g_rfStageMapped |= 1u << st;
            return g_rfCopy[i].tex;
        }
    return t;
}

// --------------------------------------------------------------------------------- the shader
// The game's environment map pass (ps_3_0; found by its code, any variant):
//     dcl_texcoord1-3 vT0-vT2               (the tangent space's rows, world space)
//     nrm rE.xyz, vK                       (the view: the eye - the point, world space)
//     ...  nrm rN.xyz, ...                 (the normal, normal map included)
//     mad rB.xyz, rW.w, rN, -rE            (the reflected view)
//     texld rA, rB, s3                     (the cubemap)
// It gets (r20-r24, c200-c203, s13, s14 and vPos are checked free):
//     mov r22.x, vT0.z / mov r22.y, vT1.z / mov r22.z, vT2.z / nrm r23.xyz, r22
//     add r22.y, r23.z, -c202.y            (before the mad: how much the surface faces up; its
//                                          geometry's normal: a normal map's bumps keep it. A variant
//                                          without those rows: add r22.y, rN.z, -c202.y)
//     texld rA, rB, s3                     (the game's)
//     mad r20.xy, vPos, c201, c201.zwzw    (the pixel's own place: the reflections are the view's
//                                          own, mirrored, so a flat surface reads them where it is)
//     texld r21, r20, s14 / texld r24, r20, s13 / add r21, r21, -rA / add r24, r24, -rA
//     add r22.x, c200.x, -vK.z             (the point's height: the eye's - the view's)
//     add r22.z, r22.x, -c200.z / add r22.x, r22.x, -c200.y / mul r22.xz, r22, r22
//     mad_sat r25.xz, r22, -c204.x, c204.y (on each plane: 1 within RF_ON_PLANE, 0 from RF_OFF_PLANE)
//     add r22.w, r22.z, -r22.x / add r22.w, r22.w, c200.w     (>= 0: plane 0 the nearer; one plane
//                                          only: its own, by the bias)
//     mul_sat r22.y, r22.y, c202.z         (facing up: 0 at the least normal Z, 1 a little above)
//     mul r23.x, r22.y, c202.x / mul r23.z, r22.y, c203.x     (x on)
//     mul r23.x, r23.x, r25.x / mul r23.z, r23.z, r25.z       (x on that plane: else the cubemap)
//     cmp r22.x, r22.w, r23.x, c202.w / cmp r22.z, r22.w, c203.y, r23.z   (the nearer one's only)
//     max r23.y, vS.x, vS.y / max r23.y, r23.y, vS.z / add r23.y, r23.y, -c204.z
//     mul_sat r23.y, r23.y, c204.w / mul r22.xz, r22, r23.y   (x its strength: the game's mul rX, rA, vS
//                                          after the cubemap; none up to RF_WEAK, whole from RF_STRONG)
//     mad_sat r26.x, rG.w, c205.y, c205.x / mul r22.xz, r22, r26.x   (x its gloss: rG the normal map,
//                                          its alpha unpacked as the normal; without one mov_sat
//                                          r26.x, c205.x)
//     mad rA, r22.x, r21, rA / mad rA, r22.z, r24, rA   (in place of the game's cubemap)
// A surface on a plane reads that plane's reflection exactly where it is drawn (to the pixel, to the
// screen's edges); one off every plane (a slope, uneven ground) keeps the game's cubemap.
// (One constant register read per instruction.)
// c200 = the eye's Z (the view the pass sees), plane 0's Z, plane 1's Z, the bias (+: plane 0 only,
// -: plane 1 only); c201 = 1 / width, 1 / height, 0.5 / width, 0.5 / height of the scene target;
// c202 = plane 0 on (1 / 0), the least normal Z, 1 / the normal Z blend range, 0; c203 = plane 1 on,
// 0, 0, 0; c204 = the on-plane ramp (RF_ON_PLANE / RF_OFF_PLANE), RF_WEAK, 1 / (RF_STRONG - RF_WEAK);
// c205 = the gloss weight's ramp (Refl_OnDraw).
static const int RF_C = 200, RF_NC = 6, RF_SAMPLER0 = 14, RF_SAMPLER1 = 13, RF_T = 20;
// Facing up: none below normal Z 0.996 (5 degrees off), whole from 0.999 (2.5 degrees): floors and
// water are level; the rolling ground of a lawn, where it crosses a plane's height, is not.
static const float RF_LEAST_Z = 0.996f, RF_FULL_Z_RANGE = 0.003f;
// On a plane: whole within RF_ON_PLANE of its height, none from RF_OFF_PLANE (c204 = 1 / (off^2 -
// on^2), off^2 / (off^2 - on^2): of the height's distance squared).
static const float RF_ON_PLANE = 2.0f, RF_OFF_PLANE = 4.0f;
// The cubemap's strength (its colour's largest part) a material shows a reflection from: none up to
// RF_WEAK (grass, a faint sheen: its cubemap kept), whole from RF_STRONG.
static const float RF_WEAK = 0.05f, RF_STRONG = 0.15f;
// The probe's floors: at least this far below the eye (something facing up moves with the camera
// about 26 units under it: taken as a floor, the reflection slid with every move of the camera).
static const float RF_BELOW_EYE = 48.0f;

static int RfType(DWORD t) { return (int)(((t >> 28) & 7) | ((t >> 8) & 0x18)); }
static int RfNum(DWORD t) { return (int)(t & 0x7FF); }
static DWORD RfReg(int type, int num) { return 0x80000000u | ((DWORD)(type & 7) << 28) | ((DWORD)(type & 0x18) << 8) | (DWORD)num; }
static DWORD RfDst(int type, int num, int mask) { return RfReg(type, num) | ((DWORD)mask << 16); }
static DWORD RfSrc(int type, int num, int swz, bool neg = false) { return RfReg(type, num) | ((DWORD)swz << 16) | (neg ? 1u << 24 : 0); }
enum { RF_XYZW = 0xE4, RF_XXXX = 0x00, RF_YYYY = 0x55, RF_ZZZZ = 0xAA, RF_WWWW = 0xFF, RF_ZWZW = 0xEE, RF_XYYY = 0x54,
       RF_XYZZ = 0xA4, RF_ZWWW = 0xFE };

struct RfIns { size_t at; int op, len; };

// A patched shader's inputs (their texcoord usage indices), for its probe: the view (eye - point),
// and the geometry's normal: the tangent space's rows (texcoord1-3, their Z) or the normal itself
// (-1: neither, not probed).
// The material's gloss (RfGlossWeight): its specular mask's sampler (maskS), its normal map's
// (glossS, its alpha the gloss map; -1: none) and the texture coordinates' input it is read at
// (glossIn: its usage index, glossSwz the swizzle; -1: not known, the probe reads no map).
struct RfVar {
    int view = -1, rows = 0, normal = -1;
    int maskS = -1, glossS = -1, glossIn = -1, hasGloss = 0;
    float glossX = 0, glossY = 0;          // the map's unpacking: its value = alpha x glossX - glossY
    DWORD glossInDcl = 0, glossInReg = 0, glossSwz = 0, glossSDcl = 0;
};

static bool RfPatch(const DWORD* f, std::vector<DWORD>& out, RfVar* var = 0) {
    if (!f || f[0] != 0xFFFF0300) return false;
    std::vector<RfIns> ins;
    size_t i = 1, end = 0;
    while (i < 65536) {
        const DWORD t = f[i];
        if (t == 0x0000FFFF) { end = i; break; }
        if ((t & 0xFFFF) == 0xFFFE) { i += 1 + ((t >> 16) & 0x7FFF); continue; }
        const int len = (int)((t >> 24) & 0xF);
        ins.push_back({i, (int)(t & 0xFFFF), len});
        i += 1 + len;
    }
    if (!end) return false;
    bool cube3 = false;
    int usage[16];                                        // input register -> its texcoord usage index
    for (int& u : usage) u = -1;
    int rows[3] = {-1, -1, -1};                           // the inputs dcl_texcoord1-3 (with .z)
    DWORD dclOf[16] = {}, dclReg[16] = {}, samplerDcl[16] = {};
    std::map<int, size_t> defs;                           // the constants the shader defines -> their def
    for (const RfIns& k : ins) {
        if (k.op == 0x51 && k.len == 5) defs[RfNum(f[k.at + 1])] = k.at;
        if (k.op == 0x1F && k.len == 2) {
            const DWORD u = f[k.at + 1], r = f[k.at + 2];
            if (RfType(r) == 1 && RfNum(r) < 16) { dclOf[RfNum(r)] = u; dclReg[RfNum(r)] = r; }
            if (RfType(r) == 10 && RfNum(r) < 16) samplerDcl[RfNum(r)] = u;
            if (RfType(r) == 10 && RfNum(r) == 3 && ((u >> 27) & 0xF) == 3) cube3 = true;
            if (RfType(r) == 10 && (RfNum(r) == RF_SAMPLER0 || RfNum(r) == RF_SAMPLER1)) return false;
            if (RfType(r) == 17) return false;
            const int ui = (int)((u >> 16) & 0xF);
            if (RfType(r) == 1 && (u & 0x1F) == 5 && ui >= 1 && ui <= 3 && (r & 0x40000)) rows[ui - 1] = RfNum(r);
            if (RfType(r) == 1 && (u & 0x1F) == 5 && RfNum(r) < 16) usage[RfNum(r)] = ui;
        }
        if (k.op == 0x51 && RfNum(f[k.at + 1]) >= RF_C && RfNum(f[k.at + 1]) < RF_C + RF_NC) return false;
        for (int a = 1; a <= k.len && k.op != 0x51 && k.op != 0x1F; a++) {
            const DWORD r = f[k.at + a];
            if (RfType(r) == 0 && RfNum(r) >= RF_T) return false;
            if (RfType(r) == 2 && RfNum(r) >= RF_C && RfNum(r) < RF_C + RF_NC) return false;
        }
    }
    if (!cube3) return false;
    const bool geo = rows[0] >= 0 && rows[1] >= 0 && rows[2] >= 0;
    for (size_t n = 1; n < ins.size(); n++) {
        const RfIns& t = ins[n];
        if (t.op != 0x42 || t.len != 3) continue;
        const DWORD dA = f[t.at + 1], sB = f[t.at + 2], sS = f[t.at + 3];
        if (RfType(sS) != 10 || RfNum(sS) != 3 || RfType(dA) != 0 || RfType(sB) != 0) continue;
        const RfIns& m = ins[n - 1];
        if (m.op != 4 || m.len != 4) continue;
        const DWORD md = f[m.at + 1], mN = f[m.at + 3], mE = f[m.at + 4];
        if (RfType(md) != 0 || RfNum(md) != RfNum(sB) || RfType(mN) != 0 || RfType(mE) != 0 || ((mE >> 24) & 0xF) != 1) continue;
        const int N = RfNum(mN), E = RfNum(mE);
        int K = -1;
        for (size_t q = 0; q < n - 1; q++)
            if (ins[q].op == 0x24 && ins[q].len == 2 && RfType(f[ins[q].at + 1]) == 0 && RfNum(f[ins[q].at + 1]) == E &&
                RfType(f[ins[q].at + 2]) == 1)
                K = RfNum(f[ins[q].at + 2]);
        if (K < 0) continue;
        if (var) {
            *var = RfVar();
            var->view = K < 16 ? usage[K] : -1;
            if (geo) var->rows = 1;
            else
                for (size_t q = 0; q < n - 1; q++)                 // rN = nrm(v): the normal itself
                    if (ins[q].op == 0x24 && ins[q].len == 2 && RfType(f[ins[q].at + 1]) == 0 &&
                        RfNum(f[ins[q].at + 1]) == N && RfType(f[ins[q].at + 2]) == 1 && RfNum(f[ins[q].at + 2]) < 16)
                        var->normal = usage[RfNum(f[ins[q].at + 2])];
        }
        const int A = RfNum(dA), maskA = (int)((dA >> 16) & 0xF);
        // the material's gloss map: the normal map's alpha (the game's "texld rG, rC, sG / mad rG, rG,
        // cD.x, -cD.y": its alpha unpacked as the normal, rG.w = alpha x D.x - D.y, rG kept up to here)
        int G = -1, GS = -1;
        float gX = 0, gY = 0;
        for (size_t q = 0; q + 1 < n && G < 0; q++) {
            if (ins[q].op != 0x42 || ins[q].len != 3) continue;
            const DWORD td = f[ins[q].at + 1], tc = f[ins[q].at + 2], ts = f[ins[q].at + 3];
            if (RfType(td) != 0 || ((td >> 16) & 0xF) != 0xF || RfType(ts) != 10 || RfNum(ts) >= 16) continue;
            const RfIns& u = ins[q + 1];
            if (u.op != 4 || u.len != 4) continue;
            const DWORD ud = f[u.at + 1], u1 = f[u.at + 2], u2 = f[u.at + 3], u3 = f[u.at + 4];
            if (RfType(ud) != 0 || RfNum(ud) != RfNum(td) || ((ud >> 16) & 0xF) != 0xF || (ud & (1u << 20)) ||
                RfType(u1) != 0 || RfNum(u1) != RfNum(td) || ((u1 >> 16) & 0xFF) != RF_XYZW || (u1 >> 24) & 0xF ||
                RfType(u2) != 2 || RfType(u3) != 2 || RfNum(u2) != RfNum(u3) || ((u2 >> 24) & 0xF) != 0 ||
                ((u3 >> 24) & 0xF) != 1 || !defs.count(RfNum(u2)))
                continue;
            bool kept = true;                                // (not written again before the cubemap)
            for (size_t w = q + 2; w < n && kept; w++)
                if (ins[w].len >= 1 && ins[w].op != 0x28 && ins[w].op != 0x29 && ins[w].op != 0x2A && ins[w].op != 0x2B &&
                    RfType(f[ins[w].at + 1]) == 0 && RfNum(f[ins[w].at + 1]) == RfNum(td) && ((f[ins[w].at + 1] >> 19) & 1))
                    kept = false;
            if (!kept) continue;
            const size_t d = defs[RfNum(u2)];
            memcpy(&gX, &f[d + 2 + ((u2 >> 16) & 3)], 4);
            memcpy(&gY, &f[d + 2 + ((u3 >> 16) & 3)], 4);
            if (gX == 0) continue;
            G = RfNum(td);
            GS = RfNum(ts);
            if (var) {
                var->glossS = GS;
                var->glossSDcl = samplerDcl[GS];
                int in = RfType(tc) == 1 ? RfNum(tc) : -1;       // its coordinates: an input, or rC = vI
                for (size_t w = 0; w < q && in < 0 && RfType(tc) == 0; w++)
                    if (ins[w].op == 1 && RfType(f[ins[w].at + 1]) == 0 && RfNum(f[ins[w].at + 1]) == RfNum(tc) &&
                        RfType(f[ins[w].at + 2]) == 1 && RfNum(f[ins[w].at + 2]) < 16 && ((f[ins[w].at + 2] >> 16) & 0xFF) == RF_XYZW)
                        in = RfNum(f[ins[w].at + 2]);
                if (in >= 0 && in < 16 && dclOf[in]) {
                    var->glossIn = in;
                    var->glossInDcl = dclOf[in];
                    var->glossInReg = dclReg[in];
                    var->glossSwz = (tc >> 16) & 0xFF;
                }
            }
        }
        // its specular mask's sampler (the first "texld rM.w" after the cubemap): the material's key
        for (size_t q = n + 1; q < ins.size() && var && var->maskS < 0; q++)
            if (ins[q].op == 0x42 && ins[q].len == 3 && RfType(f[ins[q].at + 1]) == 0 && ((f[ins[q].at + 1] >> 16) & 0xF) == 8 &&
                RfType(f[ins[q].at + 3]) == 10)
                var->maskS = RfNum(f[ins[q].at + 3]);
        // the reflection's strength (the game's: mul rX, rA, vS right after the cubemap; its colour):
        // a material that showed its cubemap faintly (grass) gets no planar one
        int S = -1;
        if (n + 1 < ins.size() && ins[n + 1].op == 5 && ins[n + 1].len == 3) {
            const DWORD a = f[ins[n + 1].at + 2], b = f[ins[n + 1].at + 3];
            if (RfType(a) == 0 && RfNum(a) == A && RfType(b) == 1 && ((b >> 24) & 0xF) == 0) S = RfNum(b);
        }
        const int T0 = RF_T, T1 = RF_T + 1, T2 = RF_T + 2, T3 = RF_T + 3, T4 = RF_T + 4;
        const DWORD SAT = 1u << 20;
        const int C0 = RF_C, C1 = RF_C + 1, C2 = RF_C + 2, C3 = RF_C + 3, C4 = RF_C + 4, C5 = RF_C + 5;
        const int T5 = RF_T + 5, T6 = RF_T + 6;
        std::vector<DWORD> pre;
        if (geo)
            pre = {
                0x02000001, RfDst(0, T2, 1), RfSrc(1, rows[0], RF_ZZZZ),
                0x02000001, RfDst(0, T2, 2), RfSrc(1, rows[1], RF_ZZZZ),
                0x02000001, RfDst(0, T2, 4), RfSrc(1, rows[2], RF_ZZZZ),
                0x02000024, RfDst(0, T3, 7), RfSrc(0, T2, RF_XYZZ),
                0x03000002, RfDst(0, T2, 2), RfSrc(0, T3, RF_ZZZZ), RfSrc(2, C2, RF_YYYY, true),
            };
        else
            pre = {0x03000002, RfDst(0, T2, 2), RfSrc(0, N, RF_ZZZZ), RfSrc(2, C2, RF_YYYY, true)};
        std::vector<DWORD> post = {
            0x04000004, RfDst(0, T0, 3), RfSrc(17, 0, RF_XYYY), RfSrc(2, C1, RF_XYZW), RfSrc(2, C1, RF_ZWZW),
            0x03000042, RfDst(0, T1, 0xF), RfSrc(0, T0, RF_XYZW), RfSrc(10, RF_SAMPLER0, RF_XYZW),
            0x03000042, RfDst(0, T4, 0xF), RfSrc(0, T0, RF_XYZW), RfSrc(10, RF_SAMPLER1, RF_XYZW),
            0x03000002, RfDst(0, T1, 0xF), RfSrc(0, T1, RF_XYZW), RfSrc(0, A, RF_XYZW, true),
            0x03000002, RfDst(0, T4, 0xF), RfSrc(0, T4, RF_XYZW), RfSrc(0, A, RF_XYZW, true),
            0x03000002, RfDst(0, T2, 1), RfSrc(2, C0, RF_XXXX), RfSrc(1, K, RF_ZZZZ, true),
            0x03000002, RfDst(0, T2, 4), RfSrc(0, T2, RF_XXXX), RfSrc(2, C0, RF_ZZZZ, true),
            0x03000002, RfDst(0, T2, 1), RfSrc(0, T2, RF_XXXX), RfSrc(2, C0, RF_YYYY, true),
            0x03000005, RfDst(0, T2, 5), RfSrc(0, T2, RF_XYZW), RfSrc(0, T2, RF_XYZW),
            0x04000004, RfDst(0, T5, 5) | SAT, RfSrc(0, T2, RF_XYZW), RfSrc(2, C4, RF_XXXX, true), RfSrc(2, C4, RF_YYYY),
            0x03000002, RfDst(0, T2, 8), RfSrc(0, T2, RF_ZZZZ), RfSrc(0, T2, RF_XXXX, true),
            0x03000002, RfDst(0, T2, 8), RfSrc(0, T2, RF_WWWW), RfSrc(2, C0, RF_WWWW),
            0x03000005, RfDst(0, T2, 2) | SAT, RfSrc(0, T2, RF_YYYY), RfSrc(2, C2, RF_ZZZZ),
            0x03000005, RfDst(0, T3, 1), RfSrc(0, T2, RF_YYYY), RfSrc(2, C2, RF_XXXX),
            0x03000005, RfDst(0, T3, 4), RfSrc(0, T2, RF_YYYY), RfSrc(2, C3, RF_XXXX),
            0x03000005, RfDst(0, T3, 1), RfSrc(0, T3, RF_XXXX), RfSrc(0, T5, RF_XXXX),
            0x03000005, RfDst(0, T3, 4), RfSrc(0, T3, RF_ZZZZ), RfSrc(0, T5, RF_ZZZZ),
            0x04000058, RfDst(0, T2, 1), RfSrc(0, T2, RF_WWWW), RfSrc(0, T3, RF_XXXX), RfSrc(2, C2, RF_WWWW),
            0x04000058, RfDst(0, T2, 4), RfSrc(0, T2, RF_WWWW), RfSrc(2, C3, RF_YYYY), RfSrc(0, T3, RF_ZZZZ),
        };
        if (S >= 0) {
            const std::vector<DWORD> strength = {
                0x0300000B, RfDst(0, T3, 2), RfSrc(1, S, RF_XXXX), RfSrc(1, S, RF_YYYY),
                0x0300000B, RfDst(0, T3, 2), RfSrc(0, T3, RF_YYYY), RfSrc(1, S, RF_ZZZZ),
                0x03000002, RfDst(0, T3, 2), RfSrc(0, T3, RF_YYYY), RfSrc(2, C4, RF_ZZZZ, true),
                0x03000005, RfDst(0, T3, 2) | SAT, RfSrc(0, T3, RF_YYYY), RfSrc(2, C4, RF_WWWW),
                0x03000005, RfDst(0, T2, 5), RfSrc(0, T2, RF_XYZW), RfSrc(0, T3, RF_YYYY),
            };
            post.insert(post.end(), strength.begin(), strength.end());
        }
        // x its gloss: rough (a broad highlight, its cubemap seen as a sheen) none, glossy whole
        // (c205: RfGlossWeight's ramp for the gloss map's unpacked value; without one c205.x)
        std::vector<DWORD> gloss;
        if (G >= 0) gloss = {0x04000004, RfDst(0, T6, 1) | SAT, RfSrc(0, G, RF_WWWW), RfSrc(2, C5, RF_YYYY), RfSrc(2, C5, RF_XXXX)};
        else gloss = {0x02000001, RfDst(0, T6, 1) | SAT, RfSrc(2, C5, RF_XXXX)};
        gloss.insert(gloss.end(), {0x03000005, RfDst(0, T2, 5), RfSrc(0, T2, RF_XYZW), RfSrc(0, T6, RF_XXXX)});
        post.insert(post.end(), gloss.begin(), gloss.end());
        if (var) { var->glossX = gX; var->glossY = gY; var->hasGloss = G >= 0; }
        const std::vector<DWORD> blend = {
            0x04000004, RfDst(0, A, maskA), RfSrc(0, T2, RF_XXXX), RfSrc(0, T1, RF_XYZW), RfSrc(0, A, RF_XYZW),
            0x04000004, RfDst(0, A, maskA), RfSrc(0, T2, RF_ZZZZ), RfSrc(0, T4, RF_XYZW), RfSrc(0, A, RF_XYZW),
        };
        post.insert(post.end(), blend.begin(), blend.end());
        const size_t after = t.at + 1 + t.len;
        out.clear();
        out.push_back(f[0]);
        out.push_back(0x0200001F); out.push_back(0x90000000); out.push_back(RfDst(10, RF_SAMPLER0, 0xF));   // dcl_2d s14
        out.push_back(0x0200001F); out.push_back(0x90000000); out.push_back(RfDst(10, RF_SAMPLER1, 0xF));   // dcl_2d s13
        out.push_back(0x0200001F); out.push_back(0x80000000); out.push_back(RfDst(17, 0, 3));              // dcl vPos.xy
        out.insert(out.end(), f + 1, f + m.at);
        out.insert(out.end(), pre.begin(), pre.end());
        out.insert(out.end(), f + m.at, f + after);
        out.insert(out.end(), post.begin(), post.end());
        out.insert(out.end(), f + after, f + end + 1);
        return true;
    }
    return false;
}

// The materials' gloss, from the game's lit passes (their specular highlight: pow(.., exponent),
// the exponent = the normal map's alpha x cK.z + cK.w: the material's Gloss Strength and Gloss
// Level); RfLitScan finds them in a shader: K, the normal map's sampler, the specular mask's.
struct RfLit { int k = -1, normS = -1, maskS = -1; };
static bool RfLitScan(const DWORD* f, RfLit& lit) {
    if (!f || f[0] != 0xFFFF0300) return false;
    std::vector<RfIns> ins;
    for (size_t i = 1; i < 65536;) {
        const DWORD t = f[i];
        if (t == 0x0000FFFF) break;
        if ((t & 0xFFFF) == 0xFFFE) { i += 1 + ((t >> 16) & 0x7FFF); continue; }
        ins.push_back({i, (int)(t & 0xFFFF), (int)((t >> 24) & 0xF)});
        i += 1 + ins.back().len;
    }
    for (size_t n = 0; n < ins.size() && lit.k < 0; n++) {
        if (ins[n].op != 0x20 || ins[n].len != 3) continue;                 // pow rX, rY, rE.w
        const DWORD e = f[ins[n].at + 3];
        if (RfType(e) != 0 || ((e >> 16) & 0xFF) != RF_WWWW) continue;
        for (size_t q = n; q-- > 0;) {                                       // mad rE.w, rA.w, cK.z, cK.w
            if (ins[q].op != 4 || ins[q].len != 4) continue;
            const DWORD d = f[ins[q].at + 1], a = f[ins[q].at + 2], b = f[ins[q].at + 3], c = f[ins[q].at + 4];
            if (RfType(d) != 0 || RfNum(d) != RfNum(e) || !((d >> 19) & 1)) continue;
            if (RfType(a) == 0 && ((a >> 16) & 0xFF) == RF_WWWW && RfType(b) == 2 && RfType(c) == 2 && RfNum(b) == RfNum(c) &&
                ((b >> 16) & 0xFF) == RF_ZZZZ && ((c >> 16) & 0xFF) == RF_WWWW && !((b | c) & 0x0F000000))
                for (size_t t = q; t-- > 0;)                                 // texld rA, .., sN
                    if (ins[t].op == 0x42 && ins[t].len == 3 && RfType(f[ins[t].at + 1]) == 0 && RfNum(f[ins[t].at + 1]) == RfNum(a)) {
                        if (((f[ins[t].at + 1] >> 19) & 1) && RfType(f[ins[t].at + 3]) == 10) {
                            lit.k = RfNum(b);
                            lit.normS = RfNum(f[ins[t].at + 3]);
                        }
                        break;
                    }
            break;
        }
    }
    if (lit.k < 0) return false;
    for (size_t q = 0; q + 1 < ins.size(); q++)                              // texld rM.w, .., sM / mad_sat .., rM.w
        if (ins[q].op == 0x42 && ins[q].len == 3 && RfType(f[ins[q].at + 1]) == 0 && ((f[ins[q].at + 1] >> 16) & 0xF) == 8 &&
            RfType(f[ins[q].at + 3]) == 10 && ins[q + 1].op == 4 && (f[ins[q + 1].at + 1] & (1u << 20)) &&
            RfType(f[ins[q + 1].at + 2]) == 0 && RfNum(f[ins[q + 1].at + 2]) == RfNum(f[ins[q].at + 1])) {
            lit.maskS = RfNum(f[ins[q].at + 3]);
            break;
        }
    return lit.maskS >= 0 && lit.normS < 8 && lit.maskS < 8;
}
static std::map<void*, RfLit> g_rfLit;
struct RfGloss { float level = 0, strength = 0; };
static std::map<std::pair<void*, void*>, RfGloss> g_rfGloss;     // (specular mask, normal map) -> its gloss
static std::map<void*, RfGloss> g_rfGlossByMask;                  // specular mask -> the last one's
static float g_rfGlossMax;                                        // the glossiest reflecting material's (its map at 1)

// glow_fix.inc H_CreatePS: the game's environment map pass is made with our reflections.
static std::map<void*, RfVar> g_rfShaders;
static HRESULT Refl_CreatePS(IDirect3DDevice9* d, const DWORD* f, IDirect3DPixelShader9** p,
                             HRESULT (__stdcall* create)(IDirect3DDevice9*, const DWORD*, IDirect3DPixelShader9**)) {
    if (!g_internal && f) {                                 // (always: the setting may be turned on later)
        std::vector<DWORD> code;
        RfVar var;
        if (RfPatch(f, code, &var)) {
            const HRESULT hr = create(d, code.data(), p);
            if (SUCCEEDED(hr)) {
                g_rfShaders[*p] = var;
                return hr;
            }
            static int s_logged;
            if (!s_logged++) RLog("reflections: the environment map shader not made with them (%08lX), the game's kept", (unsigned long)hr);
        }
    }
    const HRESULT hr = create(d, f, p);
    if (SUCCEEDED(hr) && !g_rfShaders.empty()) g_rfShaders.erase(*p);
    if (SUCCEEDED(hr)) {
        RfLit lit;
        if (!g_internal && RfLitScan(f, lit)) g_rfLit[*p] = lit;
        else g_rfLit.erase(*p);
    }
    return hr;
}

static void ReflSampler(IDirect3DDevice9* d, int s) {
    d->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    d->SetSamplerState(s, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(s, D3DSAMP_SRGBTEXTURE, FALSE);
}

static bool ReflPlaneOn(const RfPlane& p) { return p.tex && p.drawnFrame && g_frameNo - p.drawnFrame <= 1; }

// glow_fix.inc H_SetPS: that shader bound: the reflections and their constants (none drawn: the
// game's cubemap).
static void Refl_OnSetPS(IDirect3DDevice9* d, void* p) {
    if (g_internal || !p || !g_rfShaders.count(p)) return;
    const bool ours = g_cfg.reflQuality && !g_rf.redirect && d == g_rf.dev && g_rf.drawnW && g_rf.drawnH;
    const bool on0 = ours && ReflPlaneOn(g_rf.plane[0]), on1 = ours && ReflPlaneOn(g_rf.plane[1]);
    const float w = ours ? (float)g_rf.drawnW : 1.0f, h = ours ? (float)g_rf.drawnH : 1.0f;
    const float c[RF_NC * 4] = {
        g_rf.eyeZ, g_rf.plane[0].drawnZ, g_rf.plane[1].drawnZ, on0 && !on1 ? 1e20f : on1 && !on0 ? -1e20f : 0.0f,
        1.0f / w, 1.0f / h, 0.5f / w, 0.5f / h,
        on0 ? 1.0f : 0.0f, RF_LEAST_Z, 1.0f / RF_FULL_Z_RANGE, 0.0f,
        on1 ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f,
        1.0f / (RF_OFF_PLANE * RF_OFF_PLANE - RF_ON_PLANE * RF_ON_PLANE),
        RF_OFF_PLANE * RF_OFF_PLANE / (RF_OFF_PLANE * RF_OFF_PLANE - RF_ON_PLANE * RF_ON_PLANE),
        RF_WEAK, 1.0f / (RF_STRONG - RF_WEAK),
        1.0f, 0.0f, 1.0f, 0.0f,                         // (the gloss weight: Refl_OnDraw)
    };
    d->SetPixelShaderConstantF(RF_C, c, RF_NC);
    o_SetTexture(d, RF_SAMPLER0, on0 ? g_rf.plane[0].tex : 0);
    o_SetTexture(d, RF_SAMPLER1, on1 ? g_rf.plane[1].tex : 0);
    if (on0) ReflSampler(d, RF_SAMPLER0);
    if (on1) ReflSampler(d, RF_SAMPLER1);
}

// A material reflects the scene as glossy as it is (its specular highlight's exponent: Gloss Level +
// the normal map's alpha x Gloss Strength): none up to RF_GLOSS_LOW of the glossiest reflecting
// material's seen (its map at 1), whole from RF_GLOSS_HIGH. A rough one (a broad highlight: stone
// around a pool) keeps its cubemap, seen as a sheen; not known (no lit pass seen for it): whole.
static const float RF_GLOSS_LOW = 0.5f, RF_GLOSS_HIGH = 0.75f;

// glow_fix.inc H_DrawPrimitive / H_DrawIndexedPrimitive, before the game's draw: a lit pass: its
// material's gloss kept (by its specular mask and normal map); the environment map pass: its gloss
// weight's ramp (c205: x, y for the shader's unpacked map value, z, w for the probe's alpha).
static void Refl_OnDraw(IDirect3DDevice9* d) {
    if (g_internal || !g_curPS) return;
    const auto lit = g_rfLit.find(g_curPS);
    if (lit != g_rfLit.end()) {
        float c[4];
        if (SUCCEEDED(d->GetPixelShaderConstantF(lit->second.k, c, 1))) {
            void* mask = g_curTex[lit->second.maskS];
            g_rfGloss[{mask, (void*)g_curTex[lit->second.normS]}] = {c[3], c[2]};
            g_rfGlossByMask[mask] = {c[3], c[2]};
        }
        return;
    }
    const auto env = g_rfShaders.find(g_curPS);
    if (env == g_rfShaders.end()) return;
    const RfVar& v = env->second;
    void* mask = v.maskS >= 0 && v.maskS < 8 ? (void*)g_curTex[v.maskS] : 0;
    void* norm = v.glossS >= 0 && v.glossS < 8 ? (void*)g_curTex[v.glossS] : 0;
    const RfGloss* g = 0;
    const auto a = g_rfGloss.find({mask, norm});
    if (a != g_rfGloss.end()) g = &a->second;
    else {
        const auto b = g_rfGlossByMask.find(mask);
        if (b != g_rfGlossByMask.end()) g = &b->second;
    }
    float lv = 1.0f, st = 0.0f;                           // (not known: whole)
    if (g) {
        const float top = g->level + std::max(g->strength, 0.0f);
        if (top > g_rfGlossMax) g_rfGlossMax = top;
        const float lo = RF_GLOSS_LOW * g_rfGlossMax, range = (RF_GLOSS_HIGH - RF_GLOSS_LOW) * g_rfGlossMax;
        if (range > 0.0f) { lv = (g->level - lo) / range; st = g->strength / range; }
    }
    float c[4];
    if (v.hasGloss) { c[0] = lv + st * v.glossY / v.glossX; c[1] = st / v.glossX; }
    else { c[0] = lv + 0.5f * st; c[1] = 0.0f; }
    if (v.glossS >= 0 && v.glossIn >= 0) { c[2] = lv; c[3] = st; }
    else { c[2] = lv + 0.5f * st; c[3] = 0.0f; }
    d->SetPixelShaderConstantF(RF_C + 5, c, 1);
}

// --------------------------------------------------------------------------------- the planes
// The probe's shader (ps_3_0), of a patched shader's variant (its inputs: RfVar), v4 its view (the eye
// - the point), v1-v3 its tangent space's rows (their Z: the geometry's normal) or v1 the normal:
//     def c0, 0, 1, -0.95, 0
//     mov r0.x, v1.z / mov r0.y, v2.z / mov r0.z, v3.z  (or mov r0.xyz, v1)   (the surface's normal)
//     nrm r1.xyz, r0
//     add r2.y, r1.z, c0.z
//     cmp r3.y, r2.y, c0.y, c0.x                         (facing up: 1)
//     mov r3.x, -v4.z                                    (the point's height - the eye's)
//     texld r5, v6.<its swizzle>, sG / mad_sat r4.y, r5.w, c205.w, c205.z   (its gloss: the normal
//                                          map's alpha, v6 its coordinates; without them mov_sat r4.y,
//                                          c205.z)
//     mul r3.y, r3.y, r4.y                               (y: facing up and glossy)
//     mov r3.zw, c0.x
//     mov oC0, r3
static bool RfProbeable(const RfVar& v) { return v.view >= 0 && (v.rows || v.normal >= 0); }

static std::vector<DWORD> RfProbeCode(const RfVar& v) {
    auto f = [](float x) { DWORD u; memcpy(&u, &x, 4); return u; };
    auto dcl = [](int idx) { return 0x80000005u | ((DWORD)idx << 16); };
    std::vector<DWORD> c = {0xFFFF0300};
    if (v.rows) {
        const DWORD d[] = {0x0200001F, dcl(1), RfDst(1, 1, 7), 0x0200001F, dcl(2), RfDst(1, 2, 7),
                           0x0200001F, dcl(3), RfDst(1, 3, 7)};
        c.insert(c.end(), d, d + sizeof d / sizeof(DWORD));
    } else {
        const DWORD d[] = {0x0200001F, dcl(v.normal), RfDst(1, 1, 7)};
        c.insert(c.end(), d, d + sizeof d / sizeof(DWORD));
    }
    if (v.glossS >= 0 && v.glossIn >= 0) {                // the gloss map's coordinates (v6), its sampler
        const DWORD d[] = {0x0200001F, v.glossInDcl, (v.glossInReg & ~0x7FFu) | 6u,
                           0x0200001F, v.glossSDcl | 0x80000000u, RfDst(10, v.glossS, 0xF)};
        c.insert(c.end(), d, d + sizeof d / sizeof(DWORD));
    }
    const DWORD view[] = {0x0200001F, dcl(v.view), RfDst(1, 4, 7),
                          0x05000051, RfDst(2, 0, 0xF), f(0.0f), f(1.0f), f(-0.95f), f(0.0f)};
    c.insert(c.end(), view, view + sizeof view / sizeof(DWORD));
    if (v.rows) {
        const DWORD n[] = {0x02000001, RfDst(0, 0, 1), RfSrc(1, 1, RF_ZZZZ), 0x02000001, RfDst(0, 0, 2), RfSrc(1, 2, RF_ZZZZ),
                           0x02000001, RfDst(0, 0, 4), RfSrc(1, 3, RF_ZZZZ)};
        c.insert(c.end(), n, n + sizeof n / sizeof(DWORD));
    } else {
        const DWORD n[] = {0x02000001, RfDst(0, 0, 7), RfSrc(1, 1, RF_XYZZ)};
        c.insert(c.end(), n, n + sizeof n / sizeof(DWORD));
    }
    const DWORD rest[] = {
        0x02000024, RfDst(0, 1, 7), RfSrc(0, 0, RF_XYZZ),             // (.xyzz: w never written)
        0x03000002, RfDst(0, 2, 2), RfSrc(0, 1, RF_ZZZZ), RfSrc(2, 0, RF_ZZZZ),
        0x04000058, RfDst(0, 3, 2), RfSrc(0, 2, RF_YYYY), RfSrc(2, 0, RF_YYYY), RfSrc(2, 0, RF_XXXX),
        0x02000001, RfDst(0, 3, 1), RfSrc(1, 4, RF_ZZZZ, true),
    };
    c.insert(c.end(), rest, rest + sizeof rest / sizeof(DWORD));
    if (v.glossS >= 0 && v.glossIn >= 0) {
        const DWORD g[] = {
            0x03000042, RfDst(0, 5, 0xF), RfSrc(1, 6, (int)v.glossSwz), RfSrc(10, v.glossS, RF_XYZW),
            0x04000004, RfDst(0, 4, 2) | (1u << 20), RfSrc(0, 5, RF_WWWW), RfSrc(2, RF_C + 5, RF_WWWW), RfSrc(2, RF_C + 5, RF_ZZZZ),
        };
        c.insert(c.end(), g, g + sizeof g / sizeof(DWORD));
    } else {
        const DWORD g[] = {0x02000001, RfDst(0, 4, 2) | (1u << 20), RfSrc(2, RF_C + 5, RF_ZZZZ)};
        c.insert(c.end(), g, g + sizeof g / sizeof(DWORD));
    }
    const DWORD out[] = {
        0x03000005, RfDst(0, 3, 2), RfSrc(0, 3, RF_YYYY), RfSrc(0, 4, RF_YYYY),
        0x02000001, RfDst(0, 3, 12), RfSrc(2, 0, RF_XXXX),
        0x02000001, RfDst(8, 0, 0xF), RfSrc(0, 3, RF_XYZW),
        0x0000FFFF,
    };
    c.insert(c.end(), out, out + sizeof out / sizeof(DWORD));
    return c;
}

static bool ReflProbeTargets(IDirect3DDevice9* d) {
    if (g_rf.probeFailed) return false;
    if (g_rf.probeSys) return true;
    g_internal = true;
    bool ok = SUCCEEDED(d->CreateOffscreenPlainSurface(RF_PROBE_W, RF_PROBE_H, D3DFMT_G32R32F, D3DPOOL_SYSTEMMEM, &g_rf.probeSys, 0)) &&
              SUCCEEDED(d->CreateDepthStencilSurface(RF_PROBE_W, RF_PROBE_H, D3DFMT_D24X8, D3DMULTISAMPLE_NONE, 0, FALSE,
                                                     &g_rf.probeDepth, 0));
    for (int i = 0; i < RF_PROBE_RING && ok; i++)
        ok = SUCCEEDED(d->CreateTexture(RF_PROBE_W, RF_PROBE_H, 1, D3DUSAGE_RENDERTARGET, D3DFMT_G32R32F, D3DPOOL_DEFAULT,
                                        &g_rf.probeTex[i], 0)) &&
             SUCCEEDED(g_rf.probeTex[i]->GetSurfaceLevel(0, &g_rf.probeSurf[i]));
    g_internal = false;
    if (!ok) {
        ReflProbeRelease();
        g_rf.probeFailed = 1;
        RLog("reflections: the probe (%ux%u) not made", RF_PROBE_W, RF_PROBE_H);
        return false;
    }
    return true;
}

// The probe's shader of a variant (made at its first draw; 0: not made).
static IDirect3DPixelShader9* ReflProbePS(IDirect3DDevice9* d, const RfVar& v) {
    if (!RfProbeable(v)) return 0;
    const std::vector<DWORD> code = RfProbeCode(v);
    auto it = g_rf.probePS.find(code);
    if (it != g_rf.probePS.end()) return it->second;
    IDirect3DPixelShader9* ps = 0;
    g_internal = true;
    const HRESULT hr = o_CreatePS(d, code.data(), &ps);
    g_internal = false;
    if (FAILED(hr)) ps = 0;
    g_rf.probePS[code] = ps;
    if (!ps) RLog("reflections: a probe shader not made (%08lX)", (unsigned long)hr);
    return ps;
}

// glow_fix.inc H_DrawPrimitive / H_DrawIndexedPrimitive: a draw of the environment map pass (the
// game's own view) drawn again into the probe; true: draw it, then Refl_ProbeEnd.
static struct {
    IDirect3DSurface9 *rt, *ds;
    D3DVIEWPORT9 vp;
    DWORD rs[9];
} g_rfProbeSaved;
// (its own depth tested and written: a surface hidden under the floor in view and drawn after it,
// such as the sea below a cliff top, does not replace it)
static const D3DRENDERSTATETYPE RF_PROBE_RS[9] = {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ZFUNC, D3DRS_ALPHABLENDENABLE,
    D3DRS_ALPHATESTENABLE, D3DRS_STENCILENABLE, D3DRS_COLORWRITEENABLE, D3DRS_SRGBWRITEENABLE, D3DRS_SCISSORTESTENABLE};
static const DWORD RF_PROBE_RS_SET[9] = {D3DZB_TRUE, TRUE, D3DCMP_LESSEQUAL, FALSE, FALSE, FALSE, 0xF, FALSE, FALSE};

static bool Refl_ProbeBegin(IDirect3DDevice9* d) {
    if (!g_cfg.reflQuality || g_internal || g_rf.redirect || !g_curPS || d != g_rf.dev) return false;
    const auto var = g_rfShaders.find(g_curPS);
    if (var == g_rfShaders.end() || !ReflProbeTargets(d)) return false;
    IDirect3DPixelShader9* const probe = ReflProbePS(d, var->second);
    if (!probe) return false;
    const int slot = (int)(g_frameNo % RF_PROBE_RING);
    IDirect3DSurface9* rt = 0;
    D3DSURFACE_DESC rd;
    if (FAILED(d->GetRenderTarget(0, &rt)) || !rt || FAILED(rt->GetDesc(&rd))) { REL(rt); return false; }
    g_rfProbeSaved.rt = rt;
    g_rfProbeSaved.ds = 0;
    d->GetDepthStencilSurface(&g_rfProbeSaved.ds);
    d->GetViewport(&g_rfProbeSaved.vp);
    for (int i = 0; i < 9; i++) d->GetRenderState(RF_PROBE_RS[i], &g_rfProbeSaved.rs[i]);
    g_internal = true;
    o_SetRenderTarget(d, 0, g_rf.probeSurf[slot]);
    o_SetDepthStencilSurface(d, g_rf.probeDepth);
    for (int i = 0; i < 9; i++) d->SetRenderState(RF_PROBE_RS[i], RF_PROBE_RS_SET[i]);
    if (g_rf.probeFrame[slot] != g_frameNo) {             // the frame's first: empty
        d->Clear(0, 0, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
        g_rf.probeFrame[slot] = g_frameNo;
        g_rf.probeEyeZ[slot] = g_rf.eyeZ;
    }
    const D3DVIEWPORT9& v = g_rfProbeSaved.vp;              // (the game's viewport, scaled to the probe)
    D3DVIEWPORT9 pv = {(DWORD)((ULONGLONG)v.X * RF_PROBE_W / rd.Width), (DWORD)((ULONGLONG)v.Y * RF_PROBE_H / rd.Height),
                       (DWORD)((ULONGLONG)v.Width * RF_PROBE_W / rd.Width), (DWORD)((ULONGLONG)v.Height * RF_PROBE_H / rd.Height),
                       0.0f, 1.0f};
    if (pv.Width < 1) pv.Width = 1;
    if (pv.Height < 1) pv.Height = 1;
    if (pv.X + pv.Width > RF_PROBE_W) pv.Width = RF_PROBE_W - pv.X;
    if (pv.Y + pv.Height > RF_PROBE_H) pv.Height = RF_PROBE_H - pv.Y;
    o_SetViewport(d, &pv);
    o_SetPS(d, probe);
    return true;
}

static void Refl_ProbeEnd(IDirect3DDevice9* d) {
    o_SetPS(d, (IDirect3DPixelShader9*)g_curPS);
    for (int i = 0; i < 9; i++) d->SetRenderState(RF_PROBE_RS[i], g_rfProbeSaved.rs[i]);
    o_SetRenderTarget(d, 0, g_rfProbeSaved.rt);
    o_SetDepthStencilSurface(d, g_rfProbeSaved.ds);
    o_SetViewport(d, &g_rfProbeSaved.vp);
    REL(g_rfProbeSaved.rt);
    REL(g_rfProbeSaved.ds);
    g_internal = false;
}

// The probe drawn two frames ago read back: its points facing up, well below the eye (a surface
// seen from under it, a roof's top drawn both sides, and what moves with the camera just under the
// eye are no floors), by height. A flat floor: at least RF_FLAT_MIN points within RF_FLAT of one
// height, at least a quarter of those within 24 units of it (a slope, a hillside, uneven ground never
// is: their heights spread); within 24 units of a floor found before, its points not counted and
// four fifths of the rest within RF_FLAT (water a little below the floor around it is, the grass
// beside a path is not). Up to RF_PLANES of them, RF_APART apart, the most points first: a
// plane keeps its floor while it is seen (RF_SEEN_MIN points within 2 x RF_FLAT), a new floor takes
// a free plane, or one whose floor was not seen for RF_STALE frames.
static const int RF_STALE = 30, RF_FLAT_MIN = 64, RF_SEEN_MIN = 16;
static const float RF_FLAT = 2.0f, RF_APART = 8.0f;
static void ReflReadPlanes(IDirect3DDevice9* d) {
    if (!g_rf.probeSys) return;
    const int slot = (int)((g_frameNo + 1) % RF_PROBE_RING);   // (the oldest)
    const DWORD drawn = g_rf.probeFrame[slot];
    if (!drawn || g_frameNo - drawn > RF_PROBE_RING) return;
    g_internal = true;
    const bool got = SUCCEEDED(d->GetRenderTargetData(g_rf.probeSurf[slot], g_rf.probeSys));
    g_internal = false;
    g_rf.probeFrame[slot] = 0;
    if (!got) return;
    D3DLOCKED_RECT lr;
    if (FAILED(g_rf.probeSys->LockRect(&lr, 0, D3DLOCK_READONLY))) return;
    static std::vector<float> zs;
    zs.clear();
    const float eye = g_rf.probeEyeZ[slot];
    for (UINT y = 0; y < RF_PROBE_H; y++) {
        const float* row = (const float*)((const BYTE*)lr.pBits + y * lr.Pitch);
        for (UINT x = 0; x < RF_PROBE_W; x++)
            if (row[x * 2 + 1] > 0.5f && row[x * 2] == row[x * 2] && row[x * 2] < -RF_BELOW_EYE) zs.push_back(row[x * 2] + eye);
    }
    g_rf.probeSys->UnlockRect();
    std::sort(zs.begin(), zs.end());
    // the planes whose floors are still seen
    for (RfPlane& p : g_rf.plane) {
        if (!p.ok) continue;
        const auto a = std::lower_bound(zs.begin(), zs.end(), p.z - 2.0f * RF_FLAT);
        const auto b = std::upper_bound(zs.begin(), zs.end(), p.z + 2.0f * RF_FLAT);
        if (b - a >= RF_SEEN_MIN) p.seen = g_frameNo;
    }
    // the flat floors in view, the most points first
    float found[RF_PLANES];
    int nFound = 0;
    for (int k = 0; k < RF_PLANES; k++) {
        float bestZ = 0;
        size_t bestN = 0, lo = 0, lo24 = 0, hi24 = 0;
        for (size_t i = 0; i < zs.size(); i++) {
            while (zs[i] - zs[lo] > 2.0f * RF_FLAT) lo++;
            const size_t n = i + 1 - lo;
            if (n < (size_t)RF_FLAT_MIN || n <= bestN) continue;
            const float mid = 0.5f * (zs[i] + zs[lo]);
            bool taken = false;
            for (int j = 0; j < nFound; j++) taken = taken || fabsf(mid - found[j]) < RF_APART;
            if (taken) continue;
            while (lo24 < zs.size() && zs[lo24] < mid - 24.0f) lo24++;
            while (hi24 < zs.size() && zs[hi24] <= mid + 24.0f) hi24++;
            if (hi24 < lo24) hi24 = lo24;
            size_t around = hi24 - lo24;
            bool beside = false;                             // (by a floor found before)
            for (int j = 0; j < nFound; j++) {               // (a floor found before is no spread)
                const float a = std::max(found[j] - 2.0f * RF_FLAT, mid - 24.0f);
                const float b = std::min(found[j] + 2.0f * RF_FLAT, mid + 24.0f);
                if (a > b) continue;
                const size_t on = (size_t)(std::upper_bound(zs.begin(), zs.end(), b) - std::lower_bound(zs.begin(), zs.end(), a));
                around = on < around ? around - on : 0;
                beside = beside || on > 0;
            }
            // (spread: uneven ground; by another floor only what is flat as water: grass beside a
            // path is not)
            if (beside ? 5 * n < 4 * around : 4 * n < around) continue;
            bestN = n; bestZ = zs[(lo + i) / 2];
        }
        if (!bestN) break;
        found[nFound++] = bestZ;
    }
    // each one a plane unless one has it already: a free plane, or one not seen for a while
    for (int k = 0; k < nFound; k++) {
        bool has = false;
        for (const RfPlane& p : g_rf.plane) has = has || (p.ok && fabsf(p.z - found[k]) < RF_APART);
        if (has) continue;
        RfPlane* to = 0;
        for (RfPlane& p : g_rf.plane)
            if (!p.ok || g_frameNo - p.seen > (DWORD)RF_STALE)
                if (!to || (to->ok && (!p.ok || p.seen < to->seen))) to = &p;
        if (!to) continue;
        to->z = found[k]; to->ok = 1; to->seen = g_frameNo;
    }
}

// --------------------------------------------------------------------------------- the draws
// Our target and depth-stencil in place of the game's scene ones (Refl_MapRT / Refl_MapDS),
// cleared; the device's own bindings back after (ReflEnd).
struct RfSaved { IDirect3DSurface9 *rt, *ds; D3DVIEWPORT9 vp; };

static void ReflBegin(IDirect3DDevice9* d, RfSaved& s, IDirect3DSurface9* rt, IDirect3DSurface9* ds, UINT w, UINT h) {
    s.rt = s.ds = 0;
    d->GetRenderTarget(0, &s.rt);
    d->GetDepthStencilSurface(&s.ds);
    d->GetViewport(&s.vp);
    g_rf.gameRT = g_curRT; g_rf.gameDS = g_curDS;
    g_rf.gameW = g_curRTw; g_rf.gameH = g_curRTh;
    g_rf.ourRT = rt; g_rf.ourDS = ds; g_rf.ourW = w; g_rf.ourH = h;
    o_SetTexture(d, RF_SAMPLER0, 0);                    // (not read while drawn into)
    o_SetTexture(d, RF_SAMPLER1, 0);
    o_SetRenderTarget(d, 0, rt);
    o_SetDepthStencilSurface(d, ds);
    g_rf.redirect = 1;
    g_rf.onOurs = 1;
    d->Clear(0, 0, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.0f, 0);
}

static void ReflEnd(IDirect3DDevice9* d, RfSaved& s) {
    g_rf.redirect = 0;
    g_rf.onOurs = 0;
    for (DWORD st = 0; st < 16; st++)
        if (g_rfStageMapped & (1u << st)) o_SetTexture(d, st, g_rfStageGame[st]);
    g_rfStageMapped = 0;
    o_SetRenderTarget(d, 0, s.rt);                      // first: it resets the viewport
    o_SetDepthStencilSurface(d, s.ds);
    o_SetViewport(d, &s.vp);
    if (s.rt) s.rt->Release();
    if (s.ds) s.ds->Release();
}

// The sky in a reflection: the game draws no sky in a mirror's level (its scene node's +1Ch says
// it is a mirror: the level draw skips both sky passes, 0x10AEF360, the sky zones its surfaces
// see left black), as its mirrors are walls; ours look up, so ours (the mirror nodes drawn while
// g_rfSkyMirrorVt is their vtable) have both, drawn here, and the rest of their level stays a
// mirror's (+1Ch read as 1: no mirrors in it):
//   - pass 2, before the level's surfaces (0x10AFBCE0): Refl_SkyPass2, as the camera's (pass mode
//     0Bh, the render interface's +4Ch 4, its +190h the level's fog while it draws) but alone: the
//     camera's branch there draws more (0x10AF5110's lists, its render mode changed meanwhile),
//     which left the main view's glow broken afterwards (goggle lights, glowing text);
//   - pass 1, after them (0x10AFBE35).
extern "C" { DWORD g_rfSkyMirrorVt, g_rfSkyFunc, g_ftCameraVt; }

typedef void (__cdecl* RfSkyFn)(BYTE*, BYTE*, int, int);
extern "C" void __cdecl Refl_SkyPass2(BYTE* ri, BYTE* list, int flag) {
    if (!*(void**)(list + 0x868)) return;                 // (no sky zone seen)
    void** vt = *(void***)ri;
    ((RfRiIntFn)vt[0x110 / 4])(ri, 0xB);
    const DWORD fog = *(DWORD*)(ri + 0x190);
    *(int*)(ri + 0x4C) = 4;
    BYTE* node = *(BYTE**)list;
    BYTE* level = *(BYTE**)(list + 8);
    BYTE** actors = level ? *(BYTE***)(level + 0x28) : 0;
    if (node && *(int*)(node + 0x20C) && actors && actors[0]) *(DWORD*)(ri + 0x190) = *(DWORD*)(actors[0] + 0x7A4);
    ((RfSkyFn)g_rfSkyFunc)(list, ri, 2, flag);
    *(DWORD*)(ri + 0x190) = fog;
}

// A plane's reflection: the game's mirror for it.
static void ReflDrawPlane(IDirect3DDevice9* d, BYTE* node, BYTE* ri, BYTE* list, int flag, BYTE* actor, int k) {
    RfPlane& p = g_rf.plane[k];
    RfSaved sv;
    ReflBegin(d, sv, g_rf.msRT ? g_rf.msRT : p.surf, g_rf.ds, g_rf.w, g_rf.h);
    void** vt = *(void***)ri;
    ((RfRiIntFn)vt[0x4C / 4])(ri, 0);                     // no stencil
    ((RfRiIntFn)vt[0x110 / 4])(ri, 0);                    // normal draws
    float actorLoc[3];
    memcpy(actorLoc, actor + 0xE8, 12);                   // (the mirror node moves it to the reflected view)
    alignas(16) static BYTE s_material[0x80];             // the mirror node's material: its plane and zone only
    memset(s_material, 0, sizeof s_material);
    const float plane[4] = {0.0f, 0.0f, 1.0f, p.z};
    memcpy(s_material + 0x5C, plane, 16);
    *(int*)(s_material + 0x6C) = *(int*)(node + 0x228);
    // the draw list's mirror surfaces to leave out (+8A4h, copied to the mirror's own list): set by
    // the game's mirror loop only (0x10AF6070), left over from an earlier frame otherwise
    void* const skipList = *(void**)(list + 0x8A4);
    *(void**)(list + 0x8A4) = 0;
    g_rfSkyMirrorVt = VA(RF_VT_MIRROR);                   // its sky drawn (ReflSkyThunk / ReflSky2Thunk)
    ((RfMirrorFn)VA(RF_FUNC_MIRROR))(list, s_material, flag);
    g_rfSkyMirrorVt = 0;
    *(void**)(list + 0x8A4) = skipList;
    memcpy(actor + 0xE8, actorLoc, 12);
    ReflEnd(d, sv);
    if (g_rf.msRT) o_StretchRect(d, g_rf.msRT, 0, p.surf, 0, D3DTEXF_NONE);   // (resolved)
    p.drawnFrame = g_frameNo ? g_frameNo : 1;
    p.drawnZ = p.z;
}

// A reflection's glow: the game adds its glow over the frame from the lights it sees, so a light
// seen in a reflection had none. Its bright parts (over RF_GLOW_FROM) are taken down to 1/2, 1/4,
// 1/8 of its size (13-tap), brought back up (tent, as the bloom) and added to it (x RF_GLOW): the
// material then dims the light and its glow alike.
static const float RF_GLOW_FROM = 0.7f, RF_GLOW = 0.8f;
static const char* HLSL_REFL_BRIGHT =
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float2 t = c0.xy;\n"
    "  float4 e = tex2D(s0, uv);\n"
    "  float4 a = tex2D(s0, uv + t * float2(-2,-2)), b = tex2D(s0, uv + t * float2(0,-2)), c = tex2D(s0, uv + t * float2(2,-2));\n"
    "  float4 d = tex2D(s0, uv + t * float2(-2, 0)), f = tex2D(s0, uv + t * float2(2, 0));\n"
    "  float4 g = tex2D(s0, uv + t * float2(-2, 2)), h = tex2D(s0, uv + t * float2(0, 2)), i = tex2D(s0, uv + t * float2(2, 2));\n"
    "  float4 j = tex2D(s0, uv + t * float2(-1,-1)), k = tex2D(s0, uv + t * float2(1,-1));\n"
    "  float4 l = tex2D(s0, uv + t * float2(-1, 1)), m = tex2D(s0, uv + t * float2(1, 1));\n"
    "  float4 s = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;\n"
    "  return float4(max(s.rgb - c0.z, 0.0) * c0.w, 0.0);\n"
    "}\n";

static bool ReflGlowTargets(IDirect3DDevice9* d) {
    if (g_rf.glowFailed) return false;
    if (g_rf.brightPS) return true;
    if (!Common_Ensure(d)) return false;
    const UINT sz[5][2] = {{(g_rf.w + 1) / 2, (g_rf.h + 1) / 2}, {(g_rf.w + 3) / 4, (g_rf.h + 3) / 4},
                           {(g_rf.w + 7) / 8, (g_rf.h + 7) / 8}, {(g_rf.w + 3) / 4, (g_rf.h + 3) / 4},
                           {(g_rf.w + 1) / 2, (g_rf.h + 1) / 2}};
    g_internal = true;
    bool ok = MakePS(d, HLSL_REFL_BRIGHT, &g_rf.brightPS);
    for (int i = 0; i < 5 && ok; i++) {
        Level& L = g_rf.glow[i];
        L.w = sz[i][0]; L.h = sz[i][1];
        ok = SUCCEEDED(d->CreateTexture(L.w, L.h, 1, D3DUSAGE_RENDERTARGET, g_rf.fmt, D3DPOOL_DEFAULT, &L.tex, 0)) &&
             SUCCEEDED(L.tex->GetSurfaceLevel(0, &L.surf));
    }
    g_internal = false;
    if (!ok) {
        for (Level& L : g_rf.glow) FreeLevel(L);
        REL(g_rf.brightPS);
        g_rf.glowFailed = 1;
        RLog("reflections: their glow not made");
        return false;
    }
    return true;
}

static void ReflGlow(IDirect3DDevice9* d, RfPlane& p) {
    if (!ReflGlowTargets(d)) return;
    g_internal = true;
    IDirect3DSurface9 *rt = 0, *ds = 0;
    d->GetRenderTarget(0, &rt);
    d->GetDepthStencilSurface(&ds);
    g_b.sb->Capture();
    SetCommonState(d);
    Level* G = g_rf.glow;
    const float bright[4] = {1.0f / g_rf.w, 1.0f / g_rf.h, RF_GLOW_FROM, 1.0f / (1.0f - RF_GLOW_FROM)};
    Pass(G[0].surf, G[0].w, G[0].h, g_rf.brightPS, p.tex, 0, bright, 1);
    for (int i = 1; i <= 2; i++) {
        const float c[4] = {1.0f / G[i - 1].w, 1.0f / G[i - 1].h, 0.0f, 0.0f};
        Pass(G[i].surf, G[i].w, G[i].h, g_b.psDown, G[i - 1].tex, 0, c, 1);
    }
    const float up1[8] = {1.0f / G[2].w, 1.0f / G[2].h, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f};
    Pass(G[3].surf, G[3].w, G[3].h, g_b.psUp, G[2].tex, G[1].tex, up1, 2);
    const float up0[8] = {1.0f / G[3].w, 1.0f / G[3].h, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f};
    Pass(G[4].surf, G[4].w, G[4].h, g_b.psUp, G[3].tex, G[0].tex, up0, 2);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);          // added to the reflection
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 7);
    const float add[8] = {1.0f / G[4].w, 1.0f / G[4].h, 0.0f, 0.0f, RF_GLOW, 0.0f, 0.0f, 0.0f};
    Pass(p.surf, g_rf.w, g_rf.h, g_b.psUp, G[4].tex, 0, add, 2);
    d->SetTexture(0, 0);
    d->SetTexture(1, 0);
    o_SetRenderTarget(d, 0, rt);                          // first: it resets the viewport
    o_SetDepthStencilSurface(d, ds);
    REL(rt);
    REL(ds);
    g_b.sb->Apply();
    g_internal = false;
}

// The level is about to draw its surfaces (0x10AF9F60, its view and draw list made): node = its
// scene node, ri = the render interface, list = its draw list, flag = its third argument. Once a
// frame: the planes' reflections.
extern "C" void __cdecl Refl_Site(BYTE* node, BYTE* ri, BYTE* list, int flag) {
    if (!g_cfg.reflQuality || g_rf.busy || g_rf.drawn || g_lpPumping) return;
    if (!node || !ri || !list || *(DWORD*)node != VA(RF_VT_CAMERA)) return;
    BYTE* viewport = *(BYTE**)(node + 4);
    BYTE* actor = viewport ? *(BYTE**)(viewport + 0x30) : 0;
    if (!actor) return;
    const int rendMap = *(int*)(actor + 0x428);
    if (rendMap != 5 && rendMap != 0xB && rendMap != 0xC && rendMap != 0x25) return;   // (the game's own mirrors: the same)
    if (((RfCastFn)VA(RF_FUNC_CUBECAST))(*(void**)(node + 0x224))) return;   // a cubemap being captured
    BYTE* rdev = *(BYTE**)(ri + 0x1A4);
    IDirect3DDevice9* d = rdev ? *(IDirect3DDevice9**)(rdev + 0x4D3C) : 0;
    if (!d || !ReflTargets(d)) return;
    // the eye's height the game's shaders see (the view in the pass's v4: eye - point): the view
    // actor's Location (+E8h; the game's mirrors move it to their reflected eye), the camera's own
    // place in the game; the scene node's origin (+1CCh) is the same but for a view moved from it
    g_rf.eyeZ = *(const float*)(actor + 0xE8 + 8);
    g_rf.drawn = 1;
    g_rf.drawnW = g_curRTw; g_rf.drawnH = g_curRTh;
    bool any = false;
    for (int k = 0; k < RF_PLANES; k++) {
        if (!g_rf.plane[k].ok) continue;
        g_rf.busy = 1;
        ReflDrawPlane(d, node, ri, list, flag, actor, k);
        ReflGlow(d, g_rf.plane[k]);
        g_rf.busy = 0;
        any = true;
    }
    if (!any) return;
    void** vt = *(void***)ri;
    ((RfRiTransformFn)vt[0x34 / 4])(ri, 2, node + 0x8C, 1.0f, 1.0f);   // the camera's transforms back (as 0x10AF632D)
    ((RfRiTransformFn)vt[0x34 / 4])(ri, 1, node + 0x0C, 1.0f, 1.0f);
}

// The present: the planes from the probe.
static void Refl_OnPresent(IDirect3DDevice9* d) {
    g_rf.drawn = 0;
    if (GameIsLoading())                                  // (a new level: its own planes)
        for (RfPlane& p : g_rf.plane) p.ok = 0;
    if (g_cfg.reflQuality && d == g_rf.dev) ReflReadPlanes(d);
}

// The REMASTERED settings tab: ReflectionQuality changed (its targets made again at the next frame;
// off: freed, the game's cubemaps).
static void Refl_SetQuality(int q) {
    g_cfg.reflQuality = q;
    ReflPlanesRelease();
    g_rf.failed = 0;
    if (!q) {
        ReflProbeRelease();
        for (RfPlane& p : g_rf.plane) p.ok = 0;
    }
    RLog("reflections: quality %d%%", q);
}

extern "C" void ReflSiteThunk();
asm(
    ".text\n"
    ".globl _ReflSiteThunk\n"
    "_ReflSiteThunk:\n"
    "    pushal\n"
    "    pushl %edi\n"                  // flag
    "    pushl %ebx\n"                  // draw list
    "    pushl %esi\n"                  // render interface
    "    pushl %ebp\n"                  // scene node
    "    call _Ocean_Site\n"            // (ocean.inc: the sky box alone, for the sea's reflection)
    "    addl $16, %esp\n"
    "    pushl %edi\n"                  // (again: a cdecl callee may change its arguments)
    "    pushl %ebx\n"
    "    pushl %esi\n"
    "    pushl %ebp\n"
    "    call _Refl_Site\n"
    "    addl $16, %esp\n"
    "    popal\n"
    "    movl (%esi), %edx\n"           // the replaced RI->SetPassMode(0)
    "    pushl $0\n"
    "    movl %esi, %ecx\n"
    "    call *0x110(%edx)\n"
    "    ret\n"
);

// (in place of the scene node's +1Ch calls: eax, ecx as they leave them; ebx: the draw list, esi:
// the render interface, edi: the flag). g_ftCameraVt: a camera's view, where footprints.inc draws
// its prints (after the projectors: its own site).
extern "C" void ReflSkyThunk();
extern "C" void ReflSky2Thunk();
asm(
    ".text\n"
    ".globl _ReflSkyThunk\n"
    "_ReflSkyThunk:\n"
    "    movl 0(%ebp), %eax\n"           // the scene node's vtable
    "    movl %ebp, %ecx\n"
    "    cmpl $0, _g_rfSkyMirrorVt\n"
    "    je 1f\n"
    "    cmpl _g_rfSkyMirrorVt, %eax\n"
    "    jne 1f\n"
    "    pushl %edi\n"                   // ours: its sky (pass 2), then a mirror's level
    "    pushl %ebx\n"
    "    pushl %esi\n"
    "    call _Refl_SkyPass2\n"
    "    addl $12, %esp\n"
    "    movl $1, %eax\n"
    "    ret\n"
    "1:  jmp *0x1c(%eax)\n"
    // after the surfaces (its add esp left in place before the call); ours: their sky as the
    // camera's (pass 1, as 0x10AFBE76), then 1
    ".globl _ReflSky2Thunk\n"
    "_ReflSky2Thunk:\n"
    "    movl 0(%ebp), %eax\n"
    "    movl %ebp, %ecx\n"
    "    cmpl $0, _g_rfSkyMirrorVt\n"
    "    je 2f\n"
    "    cmpl _g_rfSkyMirrorVt, %eax\n"
    "    jne 2f\n"
    "    pushl %edi\n"
    "    pushl $1\n"
    "    pushl %esi\n"
    "    pushl %ebx\n"
    "    call *_g_rfSkyFunc\n"
    "    addl $16, %esp\n"
    "    movl $1, %eax\n"
    "    ret\n"
    "2:  jmp *0x1c(%eax)\n"
);

static void ApplyReflectionHooks() {
    if (!Check(RF_SITE, RF_SITE_BYTES, sizeof RF_SITE_BYTES)) {
        RLog("reflections: level draw site not matching, off");
        return;
    }
    BYTE b[12] = {0xE8, 0, 0, 0, 0, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
    *(DWORD*)(b + 1) = (DWORD)ReflSiteThunk - (VA(RF_SITE) + 5);
    WriteMem(VA(RF_SITE), b, sizeof b);
    if (Check(RF_SITE_SKY, RF_SITE_SKY_BYTES, sizeof RF_SITE_SKY_BYTES) &&
        Check(RF_SITE_SKY2, RF_SITE_SKY2_BYTES, sizeof RF_SITE_SKY2_BYTES)) {
        g_rfSkyFunc = VA(RF_FUNC_SKY);
        BYTE k[8] = {0xE8, 0, 0, 0, 0, 0x90, 0x90, 0x90};
        *(DWORD*)(k + 1) = (DWORD)ReflSkyThunk - (VA(RF_SITE_SKY) + 5);
        WriteMem(VA(RF_SITE_SKY), k, sizeof k);
        BYTE k2[11] = {0x83, 0xC4, 0x18, 0xE8, 0, 0, 0, 0, 0x90, 0x90, 0x90};   // (its add esp kept first)
        *(DWORD*)(k2 + 4) = (DWORD)ReflSky2Thunk - (VA(RF_SITE_SKY2) + 8);
        WriteMem(VA(RF_SITE_SKY2), k2, sizeof k2);
        g_ftCameraVt = VA(RF_VT_CAMERA);   // (footprints.inc: its prints drawn in a camera's view)
    } else {
        RLog("reflections: sky sites not matching, no sky in them (and no footprints drawn)");
    }
    RLog("reflections: %d%%", g_cfg.reflQuality);
}
