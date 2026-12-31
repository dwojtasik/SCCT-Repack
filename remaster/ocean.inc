// ------------------------------------------------------------------------------------------------
// ocean.inc - the sea (Lighthouse, Cargo Ship, Battery) ([Effects] ImprovedOcean).
//
// The game draws its sea as a flat mesh with a glass (Lighthouse: OceanWave_LGH) or basic material
// (Cargo Ship: WaterOcean-01_CAR, Battery: skyboxOcean_BAT) in two passes: the material's base (alpha
// blended, or a lit pass) and its environment map pass (the cubemap reflected by a scrolled normal
// map, added).
//
// Here the sea is drawn by ours in their place (also switched on the REMASTER tab's GRAPHICS page:
// from the next drawn frame):
//  - The waves: Tessendorf's FFT ocean (ocean_sim.h), two cascades (250 m and 37 m patches, 128 x
//    128 points each) stepped about 60 times a second on a thread of their own: each point's sideways
//    displacement and height, the surface's slopes, and foam where the crests fold over (built up
//    and fading, so it trails behind them). Their textures: the displacement (read by the vertex
//    shader) and the slopes and foam (the pixel shader's), each with its mips. Held while the
//    screenshot mode is on (screenshot.inc) or the pause menu up: the frozen moment's waves and
//    caustics kept still, going on from it after.
//  - The surface: a grid of ours (rings around the eye, finer close to it, out to a few km), laid on
//    the sea mesh and kept within its rectangle (read from its vertices) at its height; Lighthouse's
//    discs level within circles (OcFoot: as far as their raised rims are seen), its squares by the
//    lighthouse left out when seen from high up), its
//    points moved by the waves (the waves fading out with distance and at the mesh's edges), drawn
//    with the game's own matrices of the sea (so it sits where the game's sea was, in the world or
//    in a sky box: the waves' metres from the eye's height above it, as in the sky boxes the eye
//    stands a few units above the water; which of the two a sea is, and its scale, told once). The
//    game's base pass of the sea is then not drawn (each mesh its own: Lighthouse's world sea and
//    sky box sea are one material; the environment map pass known by its shader, the reflections'
//    or any reading a cubemap at s3). As the game's sea it writes no depth (its rings
//    drawn far to near), and it clears the frame's alpha under it (the game's glow mask: what was
//    drawn under the sea not glowing through it). In the reflections' views the game's sea is kept.
//    The waves are turned to run square to the light (their tilts then widen its glitter's path,
//    straight below it).
//  - The shading: the water's body (the sky's colour, a little blue-green; lit by its horizon and by
//    the light in the sky's colour, lighter on the crests and where the light shines through them),
//    the sky reflected with a water fresnel (the game's cubemap, blurred with distance: the waves too
//    small to be drawn there make a rougher mirror; the sky box mirrored in its sea's plane (Ocean_Site:
//    its mountains, clouds, lightning, as in flat water); where reflections.inc draws the sea as a plane,
//    its planar reflection), the light's glitter (a normalized Blinn-Phong lobe widening with
//    distance, in the colour of the sky around the light), foam (whitecaps and a lace that drifts
//    with the waves and thins as it fades; further away the lace's average), the game's fog and a
//    haze towards the horizon's colour. The cubemap's horizon, its upper sky, its brightest place
//    and the sky around it are read from it once (its small mip, on the CPU). The light: in a sky
//    box the level's moon or sun (its static mesh actor, by name: the cubemap's own may stand
//    elsewhere; the cubemap turned around the vertical to it), else the cubemap's brightest place.
//  - The caustics (Lighthouse: Light77's spot texture Caustic_LGH_02, one still frame): the texture is
//    swapped for one of ours, made from the small waves' slopes each step (light refracted down
//    through them, gathered where it lands: seamless, it tiles as the waves do), its dark border kept.
//
// What was found in a level (its seas, their rectangles and circles, materials, skies, lights, the
// caustics' texture) is forgotten when another level is drawn.
//
// The material drawn: the render interface's material slots (FD3DRenderInterface vtable 0x11110D98:
// +60h water, +8Ch glass, +A4h basic), wrapped; a material of the sea is known by its name.
// ------------------------------------------------------------------------------------------------
#include <unordered_map>
#include <algorithm>
#include "ocean_sim.h"

static const DWORD OC_VT = 0x11110D98;
struct OcSlot { DWORD off, func; };
static const OcSlot OC_SLOTS[3] = {{0x60, 0x10CBC450}, {0x8C, 0x10CB3BA0}, {0xA4, 0x10CADAB0}};
typedef void (__attribute__((thiscall)) *OcMatFn)(void*, void*, void*);
static OcMatFn o_OcMat[3];

// the seas: their names; where they are (0: by their size, a sky box's small; 1: the world's; 2: a
// sky box's); their waves' height (a cave's lower); the water's tint (a little blue-green on the sky's
// own colour: the water takes the colour of its sky and light) and brightness (Lighthouse's darker
// and greyer, as the game's waves on its beach); in a sky box, where its waves fade out (m: 0, as in
// the world, from 600 m; Lighthouse's sky box sea is the far sea around the island, seen from its
// heights: its waves gone towards its horizon, and over a wider band at its edge) and in the world
// (Lighthouse's world sea); a sea drawn level within a circle (Lighthouse's discs, in the world and
// in its sky box: their rims and outlines not kept, so the far edge is a smooth line where their
// raised rims' tops are seen from the eye); a sea left out while such a sea of ours is drawn
// (Lighthouse's Ocean_LGH by the lighthouse, seen from high up: no environment map pass ours could
// draw it in; ours under it, the sky box's sea seen there as all around it; at the sea's level (the
// beach) the game's, its waves on the shore); its foam (x the waves' own: Lighthouse's
// calmer)
struct OcSeaName { const wchar_t* name; int where; float amp; float tint[3]; float bright; float skyFade, worldFade; int circle, under; float foam; };
static const OcSeaName OC_NAMES[] = {
    {L"OceanWave_LGH", 0, 1.0f, {0.42f, 0.45f, 0.5f}, 0.6f, 40.0f, 150.0f, 1, 0, 0.35f},
    {L"OceanWaveCave_LGH", 1, 0.25f, {0.42f, 0.45f, 0.5f}, 0.6f, 0.0f, 0.0f, 0, 0, 1.0f},
    {L"Ocean_LGH", 1, 1.0f, {0.42f, 0.45f, 0.5f}, 0.6f, 0.0f, 0.0f, 0, 1, 1.0f},
    {L"WaterOcean-01_CAR", 2, 1.0f, {0.44f, 0.47f, 0.53f}, 1.0f, 0.0f, 0.0f, 0, 0, 1.0f},
    {L"skyboxOcean_BAT", 2, 1.0f, {0.5f, 0.47f, 0.44f}, 1.0f, 0.0f, 0.0f, 0, 0, 1.0f},
};
// the sea meshes' rectangles when their vertices cannot be read (by the number drawn): x, y half sizes
struct OcKnownMesh { UINT verts; float hx, hy; };
static const OcKnownMesh OC_MESHES[] = {
    {56, 19700.1f, 19700.1f},     // OceanWave_LGH
    {43, 214.6f, 214.6f},         // OceanWaveSky_LGH
    {4, 224.0f, 224.0f},          // WaterOcean-01_CAR
    {44, 222.2f, 224.5f},         // skyboxOcean_BAT
};

static const int OC_N = 128;                     // the cascades' points a side
static const float OC_S0 = 250.0f, OC_S1 = 37.0f;  // their sizes (m)
static const int OC_LEVELS = 8;                  // 128 .. 1
// our pixel samplers (the game's sea uses s0 - s8, s12; reflections.inc s13, s14)
static const int OC_PS_S0 = 9, OC_PS_S1 = 10, OC_PS_LACE = 11;
static const DWORD OC_VS_S0 = D3DVERTEXTEXTURESAMPLER0, OC_VS_S1 = D3DVERTEXTEXTURESAMPLER1;
static const int OC_VC = 240, OC_VNC = 13;       // our vertex constants (the game's: up to c123)
static const int OC_PC = 210, OC_PNC = 14;        // (ps_3_0: c0..c223; the reflections' c200..c205)
       // our pixel constants (reflections.inc: c200 - c205)
static const int OC_SEGS = 256, OC_RINGS = 240;  // the grid: around the eye, rings out
static const float OC_R0 = 0.1f, OC_RG = 1.03f;  // (the rings: the first's spacing (m), each next's x)
static const UINT OC_LACE = 256;
static const DWORD OC_CAUSTIC_CRC = 0x21F2D716;  // Caustic_LGH_02's first level (DXT1 128 x 128)

static std::map<void*, int> g_ocKnown;           // material -> its OC_NAMES index + 1, 0 not the sea (this level's)
static int g_ocSea;                              // the material drawn is the sea's (its OC_NAMES index + 1)
static void* g_ocMatPtr;
static int g_ocSeaLevel;                         // a sea seen since the level was loaded
// a mesh drawn with a sea's material (the same material may be a world's sea and a sky box's: each
// mesh its own): ours draws it (1), the game (0), not known yet (-1); in the material's draw now:
// its base pass left out, ours drawn, its environment map pass seen; drawn with none (OcSeaName.under)
struct OcMatState { int ours; int skipped, drawn, env; DWORD call; UINT verts; int noEnv; };
static std::map<std::pair<void*, std::pair<void*, UINT64>>, OcMatState> g_ocMats;   // (material, (vertex buffer, its draw))
static std::vector<OcMatState*> g_ocTouched;     // the meshes drawn in the material draws now under way
static DWORD g_ocCall;                           // (each material draw's own number)
static DWORD g_ocCircleFrame;                    // g_frameNo of the last sea within a circle drawn by ours
static float g_ocWorldSeaZ, g_ocWorldUpm;        // that sea's world's disc: its height, units per metre (0: not seen)
static float g_ocEyeZ;                           // the player's eye's height (the camera's origin: Ocean_Site)
static DWORD g_ocEyeFrame;
static std::set<void*> g_ocCubePS;               // pixel shaders reading a cubemap at s3 (the environment map pass's)
struct OcRect {
    float x0, x1, y0, y1, z;
    int sky;                                     // a sky box's sea (-1: not known yet)
    float upm;                                   // its units per metre (kept: the sky box's eye does not move)
    int footTried;
    float circR, circZ;                          // its covered texels' furthest from its middle, their highest (OcFoot; 0: not read)
};
static std::map<std::pair<void*, UINT64>, OcRect> g_ocRects;
static float g_ocOpacity = 1.0f;
struct OcTexSeen { int caustic; DWORD frame; };
static std::unordered_map<void*, OcTexSeen> g_ocTexSeen;   // texture -> the game's caustics (looked at in its frame)

// ---------------------------------------------------------------------------- the waves' thread
// Each step's textures: the displacement (x, y, height, 0: floats) and the slopes (dh/dx, dh/dy, foam,
// Jacobian: halves), every level one after the other; the caustics (A8R8G8B8).
static int OcLevelTexels() { int t = 0; for (int l = 0; l < OC_LEVELS; l++) t += (OC_N >> l) * (OC_N >> l); return t; }
struct OcFrame {
    std::vector<float> disp[2];
    std::vector<uint16_t> slope[2];
    std::vector<DWORD> caustic;
    LONG seq;
    double t;                                    // its waves' time (s)
};
static CRITICAL_SECTION g_ocLock;
static OcFrame g_ocReady;                        // (the thread's last, under g_ocLock)
static volatile LONG g_ocUsed;                   // GetTickCount of the last sea drawn
static volatile LONG g_ocWantCaustic;            // the caustics' texture was found
static volatile LONG g_ocThread;
static volatile LONG g_ocFrozen;                 // the screenshot mode or the pause menu on: the waves held (their time stopped)
static int Shot_Active();                        // screenshot.inc
static int GameIsPaused();                       // dialog.inc: the pause menu up

static uint16_t OcHalf(float f) {
    union { float f; uint32_t u; } v = {f};
    const uint32_t s = (v.u >> 16) & 0x8000;
    int e = (int)((v.u >> 23) & 0xFF) - 127 + 15;
    uint32_t m = v.u & 0x7FFFFF;
    if (e <= 0) return (uint16_t)s;              // (tiny: 0)
    if (e >= 31) return (uint16_t)(s | 0x7BFF);  // (huge: the largest)
    m += 0x1000;                                 // (rounded)
    if (m & 0x800000) { m = 0; if (++e >= 31) return (uint16_t)(s | 0x7BFF); }
    return (uint16_t)(s | e << 10 | m >> 13);
}

// a level's 4-channel texels, the next levels the average of four
static void OcMips(std::vector<float>& all) {
    int at = 0;
    for (int l = 0; l + 1 < OC_LEVELS; l++) {
        const int n = OC_N >> l, h = n / 2, next = at + n * n * 4;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < h; x++)
                for (int c = 0; c < 4; c++) {
                    const float* a = &all[at + ((2 * y) * n + 2 * x) * 4 + c];
                    all[next + (y * h + x) * 4 + c] = 0.25f * (a[0] + a[4] + a[n * 4] + a[n * 4 + 4]);
                }
        at = next;
    }
}

// The caustics: the light, straight down, bent by the small waves (their slopes, the smallest
// blurred out) and gathered where it lands a few metres below (each texel's light split in four,
// each spread over the four texels around where it lands; wrapping: the texture tiles); brighter where
// it is gathered, a dark border as the game's own texture has.
static void OcCaustics(const OcCascade& c, std::vector<DWORD>& out) {
    const int n = OC_N;
    std::vector<float> sx(n * n), sy(n * n), t(n * n), acc(n * n, 0.0f);
    for (int i = 0; i < n * n; i++) { sx[i] = c.slope[i * 4]; sy[i] = c.slope[i * 4 + 1]; }
    auto blur = [&t](std::vector<float>& v) {
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++)
                t[y * n + x] = 0.25f * (v[y * n + (x + n - 1) % n] + 2 * v[y * n + x] + v[y * n + (x + 1) % n]);
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++)
                v[y * n + x] = 0.25f * (t[((y + n - 1) % n) * n + x] + 2 * t[y * n + x] + t[((y + 1) % n) * n + x]);
    };
    for (int k = 0; k < 3; k++) { blur(sx); blur(sy); }
    const float D = 45.0f;                       // (texels: how far below the light lands)
    auto at = [](const std::vector<float>& v, float x, float y) {
        const int x0 = (int)floorf(x), y0 = (int)floorf(y);
        const float fx = x - x0, fy = y - y0;
        const int a = ((x0 % n) + n) % n, b = ((y0 % n) + n) % n, a1 = (a + 1) % n, b1 = (b + 1) % n;
        return v[b * n + a] * (1 - fx) * (1 - fy) + v[b * n + a1] * fx * (1 - fy) + v[b1 * n + a] * (1 - fx) * fy +
               v[b1 * n + a1] * fx * fy;
    };
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++)
            for (int s = 0; s < 4; s++) {
                const float px = x + 0.25f + 0.5f * (s & 1), py = y + 0.25f + 0.5f * (s >> 1);
                const float qx = px + D * at(sx, px - 0.5f, py - 0.5f) - 0.5f, qy = py + D * at(sy, px - 0.5f, py - 0.5f) - 0.5f;
                const int ix = (int)floorf(qx), iy = (int)floorf(qy);
                const float gx = qx - ix, gy = qy - iy;
                const int a = ((ix % n) + n) % n, b = ((iy % n) + n) % n, a1 = (a + 1) % n, b1 = (b + 1) % n;
                acc[b * n + a] += (1 - gx) * (1 - gy) * 0.25f;
                acc[b * n + a1] += gx * (1 - gy) * 0.25f;
                acc[b1 * n + a] += (1 - gx) * gy * 0.25f;
                acc[b1 * n + a1] += gx * gy * 0.25f;
            }
    blur(acc);
    std::vector<float> lv(OcLevelTexels() * 4);
    for (int y = 0; y < n; y++) {
        const float v = std::min((y + 0.5f) / n, 1 - (y + 0.5f) / n) / 0.16f;
        const float by = v >= 1 ? 1 : v * v * (3 - 2 * v);
        for (int x = 0; x < n; x++) {
            const float u = std::min((x + 0.5f) / n, 1 - (x + 0.5f) / n) / 0.16f;
            const float bx = u >= 1 ? 1 : u * u * (3 - 2 * u);
            const float i = std::min(powf(std::max(acc[y * n + x], 0.0f), 1.4f) * 0.085f, 1.0f) * bx * by;
            for (int ch = 0; ch < 4; ch++) lv[(y * n + x) * 4 + ch] = i;
        }
    }
    OcMips(lv);
    out.resize(OcLevelTexels());
    for (size_t i = 0; i < out.size(); i++) {
        const DWORD b = (DWORD)(lv[i * 4] * 255.0f + 0.5f);
        out[i] = 0xFF000000 | b << 16 | b << 8 | b;
    }
}

static double OcNow() {
    static LARGE_INTEGER f;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

static DWORD WINAPI OcSimThread(void*) {
    OcSimParams p;                               // (a rough sea: Hs ~ 4 m, crests breaking)
    p.wind = 15.0f; p.rmsHeight = 1.0f; p.choppy = 1.6f; p.foamThreshold = 0.8f;
    static OcCascade c0, c1;
    const float kc = 2 * ocsim::PI * 6 / OC_S1;  // (the big patch's waves longer than a sixth of the small's)
    ocsim::Init(c0, OC_N, OC_S0, 0.0f, kc, p, 0x1234567);
    ocsim::Init(c1, OC_N, OC_S1, kc, 1e9f, p, 0x7654321);
    OcCascade* cs[2] = {&c0, &c1};
    const float gains[2] = {1.0f, 1.8f};         // (the wind's ripples on top of the spectrum's)
    ocsim::Normalize(cs, gains, 2, p);
    double last = OcNow(), t = 0;                // (the waves' own time: stopped while idle or held)
    OcFrame f;
    for (int k = 0; k < 2; k++) { f.disp[k].resize(OcLevelTexels() * 4); f.slope[k].resize(OcLevelTexels() * 4); }
    std::vector<float> sl(OcLevelTexels() * 4);
    for (;;) {
        if ((LONG)GetTickCount() - g_ocUsed > 3000) { Sleep(50); last = OcNow(); continue; }   // (no sea drawn: idle)
        if (g_ocFrozen) { Sleep(10); last = OcNow(); continue; }   // (the screenshot mode, the pause menu: the last step kept)
        const double start = OcNow();
        const float dt = (float)std::min(std::max(start - last, 0.001), 0.1);
        last = start;
        t += dt;
        for (int k = 0; k < 2; k++) {
            OcCascade& c = *cs[k];
            ocsim::Step(c, t, dt, p);
            std::copy(c.disp.begin(), c.disp.end(), f.disp[k].begin());
            OcMips(f.disp[k]);
            std::copy(c.slope.begin(), c.slope.end(), sl.begin());
            OcMips(sl);
            for (size_t i = 0; i < sl.size(); i++) f.slope[k][i] = OcHalf(sl[i]);
        }
        if (g_ocWantCaustic) OcCaustics(c1, f.caustic);
        EnterCriticalSection(&g_ocLock);
        for (int k = 0; k < 2; k++) { g_ocReady.disp[k].swap(f.disp[k]); g_ocReady.slope[k].swap(f.slope[k]); }
        if (!f.caustic.empty()) g_ocReady.caustic.swap(f.caustic);
        g_ocReady.seq++;
        g_ocReady.t = t;
        LeaveCriticalSection(&g_ocLock);
        for (int k = 0; k < 2; k++) {            // (the swapped-out buffers: sized again if they came back empty)
            f.disp[k].resize(OcLevelTexels() * 4);
            f.slope[k].resize(OcLevelTexels() * 4);
        }
        const double took = OcNow() - start;     // (about 60 a second)
        const int wait = (int)((1.0 / 60 - took) * 1000);
        Sleep(wait > 1 ? wait : 1);
    }
    return 0;
}

// ---------------------------------------------------------------------------- the device's resources
struct OcRes {
    IDirect3DDevice9* dev;
    IDirect3DTexture9 *disp[2], *slope[2], *lace, *caustic;
    IDirect3DVertexBuffer9* vb;
    IDirect3DIndexBuffer9* ib;
    IDirect3DVertexDeclaration9* decl;
    IDirect3DVertexShader9* vs;
    IDirect3DPixelShader9* ps;
    IDirect3DVertexShader9* footVS;              // (the meshes' circles: OcFoot)
    IDirect3DPixelShader9* footPS;
    int footFailed;
    D3DFORMAT dispFmt;                           // D3DFMT_UNKNOWN: no displacement (no vertex textures)
    int alphaOff;                                // the frame's alpha (the glow's mask) cleared under the sea (separate alpha blending)
    LONG seq, causSeq;
    double t;                                    // the waves' time of the step taken (s)
    int ready;                                   // (the thread's first step taken: ours drawn from then on)
    int failed;
};
static OcRes g_oc;

// the foam's lace: bright lines along the edges of cells (a seamless Voronoi pattern: points jittered
// in a grid of cells x cells, a pixel's nearest two compared), times 'gain'
static void OcLace(std::vector<float>& out, unsigned seed, int cells, float gain) {
    const int n = OC_LACE;
    auto rnd = [&seed]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0f; };
    std::vector<float> px(cells * cells), py(cells * cells);
    const float cs = (float)n / cells;
    for (int i = 0; i < cells * cells; i++) { px[i] = ((i % cells) + rnd()) * cs; py[i] = ((i / cells) + rnd()) * cs; }
    out.assign(n * n, 0.0f);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            const int cx = (int)(x / cs), cy = (int)(y / cs);
            float d1 = 1e30f, d2 = 1e30f;
            for (int oy = -1; oy <= 1; oy++)
                for (int ox = -1; ox <= 1; ox++) {
                    const int gx = cx + ox, gy = cy + oy;
                    const int wx = (gx + cells) % cells, wy = (gy + cells) % cells;
                    const float qx = px[wy * cells + wx] + (gx - wx) * cs, qy = py[wy * cells + wx] + (gy - wy) * cs;
                    const float dd = sqrtf((qx - x) * (qx - x) + (qy - y) * (qy - y));
                    if (dd < d1) { d2 = d1; d1 = dd; } else if (dd < d2) d2 = dd;
                }
            const float e = (d2 - d1) / cs;
            out[y * n + x] = gain * expf(-e * e / (2.0f * 0.05f * 0.05f));
        }
}
static IDirect3DTexture9* OcLaceTexture(IDirect3DDevice9* d) {
    const int n = OC_LACE;
    std::vector<float> a, b;
    OcLace(a, 0xF0A3, 6, 1.0f);
    OcLace(b, 0x77F1, 13, 0.75f);
    for (int i = 0; i < n * n; i++) a[i] = std::max(a[i], b[i]);
    IDirect3DTexture9* tex = 0;
    if (FAILED(d->CreateTexture(n, n, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, 0)) || !tex) return 0;
    int sz = n;
    for (DWORD lv = 0; lv < tex->GetLevelCount(); lv++) {
        if (lv) {
            const int hs = sz / 2;
            std::vector<float> o(hs * hs);
            for (int y = 0; y < hs; y++)
                for (int x = 0; x < hs; x++) {
                    const int i = 2 * y * sz + 2 * x;
                    o[y * hs + x] = 0.25f * (a[i] + a[i + 1] + a[i + sz] + a[i + sz + 1]);
                }
            a.swap(o);
            sz = hs;
        }
        D3DLOCKED_RECT lr;
        if (FAILED(tex->LockRect(lv, &lr, 0, 0))) continue;
        for (int y = 0; y < sz; y++) {
            DWORD* row = (DWORD*)((BYTE*)lr.pBits + y * lr.Pitch);
            for (int x = 0; x < sz; x++) {
                const DWORD b8 = (DWORD)std::min(std::max(a[y * sz + x], 0.0f) * 255.0f + 0.5f, 255.0f);
                row[x] = 0xFF000000 | b8 << 16 | b8 << 8 | b8;
            }
        }
        tex->UnlockRect(lv);
    }
    return tex;
}

// The grid: rings around the eye (x, y in metres), the first at the eye, each next further by 3 % of
// its distance (as the segments around: 2 pi / 256), out to about 4 km.
static bool OcMakeGrid(IDirect3DDevice9* d) {
    const int cols = OC_SEGS + 1, verts = cols * OC_RINGS, tris = OC_SEGS * (OC_RINGS - 1) * 2;
    if (FAILED(d->CreateVertexBuffer(verts * 8, D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &g_oc.vb, 0)) ||
        FAILED(d->CreateIndexBuffer(tris * 3 * 2, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &g_oc.ib, 0)))
        return false;
    float* v;
    if (FAILED(g_oc.vb->Lock(0, 0, (void**)&v, 0))) return false;
    for (int r = 0; r < OC_RINGS; r++) {
        const float rad = OC_R0 * (powf(OC_RG, (float)r) - 1) / (OC_RG - 1);
        for (int s = 0; s < cols; s++) {
            const float a = 6.2831853f * s / OC_SEGS;
            *v++ = rad * cosf(a);
            *v++ = rad * sinf(a);
        }
    }
    g_oc.vb->Unlock();
    WORD* ix;
    if (FAILED(g_oc.ib->Lock(0, 0, (void**)&ix, 0))) return false;
    for (int r = OC_RINGS - 2; r >= 0; r--)      // (the outer rings first: drawn far to near, no depth written)
        for (int s = 0; s < OC_SEGS; s++) {
            const WORD a = (WORD)(r * cols + s), b = (WORD)(a + 1), c = (WORD)(a + cols), e = (WORD)(c + 1);
            *ix++ = a; *ix++ = c; *ix++ = b;
            *ix++ = b; *ix++ = c; *ix++ = e;
        }
    g_oc.ib->Unlock();
    const D3DVERTEXELEMENT9 el[] = {{0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0}, D3DDECL_END()};
    return SUCCEEDED(d->CreateVertexDeclaration(el, &g_oc.decl));
}

// ---------------------------------------------------------------------------- the shaders
// The vertex shader: a point of the grid laid on the sea mesh's plane (in its object's space: its
// rectangle, its height), into the world (the game's c24 - c26), moved by the waves (in metres:
// c245's tiles; each cascade fading out with distance, both at the mesh's edges), back into the
// object's space (c240 - c242) and drawn with the game's matrix (c8 - c11); the game's fog (its plane
// in the object's space: c118).
// c243 = the rectangle (x min, x max, y min, y max); c244 = its plane's height, the grid's metres in
// object units, units per metre, the edges' fade (object units); c245 = 1 / the tiles' sizes (m),
// the waves' height, -; c246 = the cascades' fades (from, 1 / over: m); c247 = texels per metre
// (each cascade's: the level read by the grid's spacing), the waves' turn in the world (cos, sin);
// c248 = (OcSeaName.circle) the circle's middle (x, y), 1 (0: none, the rectangle), its radius (level
// at its height within it); outside it the pixels are cut (misc.w: the distance in).
// c249 - c251 = the point's place in the mirrored sky box's image (Ocean_Site, drawn this frame or
// the last: the sky box's view x projection it was drawn with, its x, y, w columns), from c252.x 1:
// the point in the world (the sky box's sea), 0: the draw's clip space (the world's sea: the image
// as the frame, its view the sky box's).
static const char* const HLSL_OCEAN_VS =
    "sampler2D sD0 : register(s0);\n"
    "sampler2D sD1 : register(s1);\n"
    "float4 eye : register(c6);\n"
    "float4 oeye : register(c7);\n"
    "float4 wvp0 : register(c8);\n"
    "float4 wvp1 : register(c9);\n"
    "float4 wvp2 : register(c10);\n"
    "float4 wvp3 : register(c11);\n"
    "float4 ow0 : register(c24);\n"
    "float4 ow1 : register(c25);\n"
    "float4 ow2 : register(c26);\n"
    "float4 fogp : register(c118);\n"
    "float4 wo0 : register(c240);\n"
    "float4 wo1 : register(c241);\n"
    "float4 wo2 : register(c242);\n"
    "float4 rect : register(c243);\n"
    "float4 g0 : register(c244);\n"
    "float4 g1 : register(c245);\n"
    "float4 g2 : register(c246);\n"
    "float4 g3 : register(c247);\n"
    "float4 g4 : register(c248);\n"
    "float4 mr0 : register(c249);\n"
    "float4 mr1 : register(c250);\n"
    "float4 mr2 : register(c251);\n"
    "float4 mrw : register(c252);\n"
    "struct O { float4 pos : POSITION; float4 uv : TEXCOORD0; float3 view : TEXCOORD1; float4 misc : TEXCOORD2; float3 mir : TEXCOORD3; };\n"
    "O main(float2 g : POSITION) {\n"
    "  O o;\n"
    "  float2 c = clamp(oeye.xy + g * g0.y, rect.xz, rect.yw);\n"
    "  float edge = saturate(min(min(c.x - rect.x, rect.y - c.x), min(c.y - rect.z, rect.w - c.y)) / g0.w);\n"
    "  float zb = g0.x, fin = 1;\n"
    "  if (g4.z > 0.5) {\n"                     // (within a circle)
    "    c = oeye.xy + g * g0.y;\n"
    "    fin = g4.w - length(c - g4.xy);\n"
    "    edge = saturate(fin / g0.w);\n"
    "  }\n"
    "  float4 p = float4(c, zb, 1);\n"
    "  float3 w = float3(dot(p, ow0), dot(p, ow1), dot(p, ow2));\n"
    "  float2 m = float2(w.x * g3.z + w.y * g3.w, w.y * g3.z - w.x * g3.w) / g0.z;\n"
    "  float r = length(w.xy - eye.xy) / g0.z;\n"
    "  float a0 = saturate(1 - (r - g2.x) * g2.y) * edge * g1.z;\n"
    "  float a1 = saturate(1 - (r - g2.z) * g2.w) * edge * g1.z;\n"
    "  float sp = max(length(g) * 0.03, 0.01);\n"
    "  float2 uv0 = m * g1.x, uv1 = m * g1.y;\n"
    "  float3 d = 0;\n"
    "  if (a0 > 0) d += tex2Dlod(sD0, float4(uv0, 0, max(log2(sp * g3.x), 0))).xyz * a0;\n"
    "  if (a1 > 0) d += tex2Dlod(sD1, float4(uv1, 0, max(log2(sp * g3.y), 0))).xyz * a1;\n"
    "  w += float3(d.x * g3.z - d.y * g3.w, d.x * g3.w + d.y * g3.z, d.z) * g0.z;\n"
    "  float4 q = float4(dot(float4(w, 1), wo0), dot(float4(w, 1), wo1), dot(float4(w, 1), wo2), 1);\n"
    "  o.pos = float4(dot(q, wvp0), dot(q, wvp1), dot(q, wvp2), dot(q, wvp3));\n"
    "  float4 mp = lerp(o.pos, float4(w, 1), mrw.x);\n"
    "  o.mir = float3(dot(mp, mr0), dot(mp, mr1), dot(mp, mr2));\n"
    // (a crest coming nearer the eye than the near plane (the sky boxes' eye a few units above the
    // water): held on it, not cut away)
    "  if (o.pos.w > 0) o.pos.z = max(o.pos.z, o.pos.w * 0.000001);\n"
    "  o.uv = float4(uv0, uv1);\n"
    "  o.view = eye.xyz - w;\n"
    "  o.misc = float4(dot(q, fogp), d.z * g0.z, d.z, fin);\n"
    "  return o;\n"
    "}\n";

// The pixel shader (see the top). c210 = the light's direction (to it), the horizon's haze towards
// it; c211 = the light's colour, its glitter's gain (0: no light); c212 = the horizon's colour, the
// fresnel at normal incidence; c213 = the sky's light on the water (its horizon mostly), the body's
// gain; c214 = the deep water's tint, the crests' lightening; c215 = metres per unit, 1 / the waves'
// height (Hs), the glitter's roughness (m^2) and its growth per metre; c216 = the foam's gain, its
// most, the lace everywhere, the light's diffuse on the water; c217 = the reflection's least towards
// the horizon (x the horizon's colour), the cubemap's gain, the opacity, the planar reflection
// allowed; c218 = the wind's direction (xy), the planar reflection's ripple, the foam's distance (m);
// c219 = the big tile's size (m: the lace's metres), the haze per metre, the cubemap's turn (cos, sin);
// c220 = the waves' turn in the world (cos, sin), the lace's drift (m); c221 = the light on the
// water's body and foam (the light's brightness in the sky's colour); c222 = 1 / the band its
// ripples fade out over at its circle's edge (object units; 0: none); c223 = the mirrored sky box
// (Ocean_Site, s15: 1, 0: none), the ripples' shift in it, half its texel (x, y).
static const char* const HLSL_OCEAN_PS =
    "sampler2D sS0 : register(s9);\n"
    "sampler2D sS1 : register(s10);\n"
    "sampler2D sLace : register(s11);\n"
    "samplerCUBE sEnv : register(s3);\n"
    "sampler2D sRefl0 : register(s14);\n"
    "sampler2D sRefl1 : register(s13);\n"
    "float4 c2 : register(c2);\n"
    "bool b3 : register(b3);\n"
    "float4 r200 : register(c200);\n"
    "float4 r201 : register(c201);\n"
    "float4 r202 : register(c202);\n"
    "float4 r203 : register(c203);\n"
    "float4 r204 : register(c204);\n"
    "float4 k0 : register(c210);\n"
    "float4 k1 : register(c211);\n"
    "float4 k2 : register(c212);\n"
    "float4 k3 : register(c213);\n"
    "float4 k4 : register(c214);\n"
    "float4 k5 : register(c215);\n"
    "float4 k6 : register(c216);\n"
    "float4 k7 : register(c217);\n"
    "float4 k8 : register(c218);\n"
    "float4 k9 : register(c219);\n"
    "float4 k10 : register(c220);\n"
    "float4 k11 : register(c221);\n"
    "float4 k12 : register(c222);\n"
    "float4 kl : register(c223);\n"
    "sampler2D sSky : register(s15);\n"
    "float pow5(float x) { float y = x * x; return y * y * x; }\n"
    "float4 main(float4 uv : TEXCOORD0, float3 view : TEXCOORD1, float4 misc : TEXCOORD2, float3 mir : TEXCOORD3, float2 vpos : VPOS) : COLOR0 {\n"
    "  clip(misc.w);\n"                         // (outside the circle)
    "  float dist = length(view) * k5.x;\n"
    "  float3 V = normalize(view);\n"
    "  float4 a = tex2D(sS0, uv.xy);\n"
    "  float4 b = tex2D(sS1, uv.zw);\n"
    "  float2 sl = a.xy + b.xy;\n"
    "  if (k12.x > 0) sl *= saturate(misc.w * k12.x);\n"   // (a level edge: no ripples at its very rim)
    "  float3 N = normalize(float3(-(sl.x * k10.x - sl.y * k10.y), -(sl.x * k10.y + sl.y * k10.x), 1));\n"
    "  float nv = dot(N, V);\n"
    "  if (nv < 0.02) { N = normalize(N + V * (0.02 - nv)); nv = 0.02; }\n"   // (no faces turned away)
    "  float3 R = 2 * nv * N - V;\n"
    "  R.z = abs(R.z);\n"
    "  float rl = clamp(log2(1 + dist * 0.004), 0, 2.5);\n"
    "  float hr = 1 - saturate(R.z);\n"
    "  float3 Rc = float3(R.x * k9.z - R.y * k9.w, R.x * k9.w + R.y * k9.z, R.z);\n"
    "  float3 refl = max(texCUBElod(sEnv, float4(Rc, rl)).rgb * k7.y, k2.rgb * k7.x * hr * hr);\n"
    // the background: the sky box mirrored in its sea's plane (Ocean_Site), where the sea is on the
    // screen, moved a little by the ripples (as flat water; not fogged again below: its own mist
    // drawn in it)
    "  float4 skr = 0;\n"
    "  if (kl.x > 0) {\n"
    "    float2 mu = mir.xy / max(mir.z, 1e-6) * float2(0.5, -0.5) + 0.5 + kl.zw;\n"
    "    float2 off = N.xy * kl.y * (30 / (dist + 30));\n"   // (the ripples' shift, less far off (as seen))
    "    float3 sk = tex2D(sSky, mu + off).rgb;\n"
    "    float3 sk0 = tex2D(sSky, mu).rgb;\n"     // (shifted over the mirrored horizon, nothing there: unshifted)
    "    sk = lerp(sk0, sk, saturate(dot(sk, 1) / max(dot(sk0, 1) * 0.5, 1e-4)));\n"
    "    refl = sk;\n"
    "    skr = float4(sk, 1);\n"
    "  }\n"
    // the planar reflection (the sea's plane: its undisplaced height)
    "  float h = r200.x - view.z - misc.y;\n"
    "  float2 sp = vpos * r201.xy + r201.zw + N.xy * k8.z;\n"
    "  float d0 = h - r200.y, d1 = h - r200.z;\n"
    "  float on0 = k7.w * r202.x * saturate(d0 * d0 * -r204.x + r204.y);\n"
    "  float on1 = k7.w * r203.x * saturate(d1 * d1 * -r204.x + r204.y) * (1 - on0);\n"
    "  refl = lerp(refl, tex2D(sRefl0, sp).rgb, on0);\n"
    "  refl = lerp(refl, tex2D(sRefl1, sp).rgb, on1);\n"
    "  skr.a *= 1 - on0 - on1;\n"
    "  float F = k2.w + (1 - k2.w) * pow5(1 - nv);\n"
    // the body: lit by the sky, lighter on the crests; the light through the crests, on the faces
    "  float3 L = k0.xyz;\n"
    "  float crest = clamp(misc.z * k5.y + 0.3, 0, 1.3);\n"
    "  float wr = saturate(dot(N, L) * 0.5 + 0.5);\n"
    "  float3 body = k3.rgb * k4.rgb * k3.w * (1 + k4.w * crest);\n"
    "  float sss = pow(saturate(dot(-V, L)), 4) * saturate(misc.z * k5.y + 0.2) * 0.6;\n"
    "  body += k11.rgb * k4.rgb * (sss * 0.3 + wr * wr * k6.w);\n"
    // the light's glitter: a normalized Blinn-Phong lobe, rougher with distance
    "  float3 H = normalize(V + L);\n"
    "  float m2 = k5.z + k5.w * dist;\n"
    "  float ex = 2 / m2 - 2;\n"
    "  float Fh = k2.w + (1 - k2.w) * pow5(1 - saturate(dot(V, H)));\n"
    "  float spec = min((ex + 8) * 0.0398 * pow(saturate(dot(N, H)), ex) * Fh * k1.w * 0.04, 1.0);\n"
    "  float3 col = body * (1 - F) + refl * F + k1.rgb * spec;\n"
    // foam: the big waves' whitecaps, the small waves' where the big are folding too; a lace (along
    // the wind) that thins as the foam fades, faintly everywhere
    // (the lace's lines near only: further, their average, no pattern)
    "  float cap = saturate(a.z * 1.6 * k6.x);\n"
    "  float fine = b.z * saturate((0.95 - a.w) * 3);\n"
    "  float2 pm = uv.xy * k9.x;\n"
    "  float al = dot(pm, k8.xy), ac = dot(pm, float2(-k8.y, k8.x));\n"
    "  al -= k10.z;\n"
    "  float lc = tex2D(sLace, float2(al / 9, ac / 4.5)).r;\n"
    "  float lc2 = tex2D(sLace, float2(al / 3.2 + 0.37, ac / 1.7 + 0.61)).r;\n"
    "  float nl = saturate(1 - dist / 120);\n"
    "  float lace = lerp(0.3, saturate(max(lc, lc2 * 0.85)), nl);\n"
    "  float fa = saturate((cap * cap * 0.8 + lace * saturate(cap * 2.5 + fine * 1.5) * 0.85 + lace * k6.z * nl) *\n"
    "                      clamp(1 - dist / k8.w, 0.05, 1) * k6.y);\n"
    "  float3 foamc = k3.rgb * 2.0 + k11.rgb * 0.3 * wr;\n"
    "  col = lerp(col, max(foamc, col * 1.15), fa);\n"
    "  float bgw = skr.a * F * (1 - fa);\n"      // (the backdrop's share: already as far and misty as it is)
    // the game's fog and a haze, towards the horizon's colour (lighter towards the light)
    "  float2 vh = normalize(-view.xy + 0.0001), lh = normalize(L.xy + 0.0001);\n"
    "  float3 hz = k2.rgb + k1.rgb * pow(saturate(dot(vh, lh)), 6) * k0.w;\n"
    "  float fog = 1 - exp(-dist * k9.y);\n"
    "  if (b3) fog = max(fog, saturate(saturate(misc.x) * c2.x + c2.y));\n"
    "  col = lerp(col - skr.rgb * bgw, hz * (1 - bgw), fog) + skr.rgb * bgw;\n"   // (the backdrop's reflection not fogged again)
    "  return float4(col, k7.z);\n"
    "}\n";

// ---------------------------------------------------------------------------- the sky's light
// The cubemap's horizon (its band a few degrees up, all around), its upper sky and its brightest place
// (the moon, the sun: kept as the light when it stands out), from a small level of it (DXT1 decoded).
struct OcSky { float hz[3], sky[3], light[3], dir[3]; int hasLight; float halo[3]; };
static std::map<void*, OcSky> g_ocSkies;

static void OcDxt1(const BYTE* b, float out[16][3]) {
    const WORD c0 = b[0] | b[1] << 8, c1 = b[2] | b[3] << 8;
    float p[4][3];
    auto rgb = [](WORD c, float* o) { o[0] = ((c >> 11) & 31) / 31.0f; o[1] = ((c >> 5) & 63) / 63.0f; o[2] = (c & 31) / 31.0f; };
    rgb(c0, p[0]);
    rgb(c1, p[1]);
    for (int k = 0; k < 3; k++) {
        if (c0 > c1) { p[2][k] = (2 * p[0][k] + p[1][k]) / 3; p[3][k] = (p[0][k] + 2 * p[1][k]) / 3; }
        else { p[2][k] = (p[0][k] + p[1][k]) / 2; p[3][k] = 0; }
    }
    const DWORD idx = b[4] | b[5] << 8 | b[6] << 16 | (DWORD)b[7] << 24;
    for (int i = 0; i < 16; i++)
        for (int k = 0; k < 3; k++) out[i][k] = p[(idx >> (2 * i)) & 3][k];
}

static OcSky OcReadSky(IDirect3DCubeTexture9* cube) {
    OcSky s = {{0.1f, 0.1f, 0.12f}, {0.05f, 0.05f, 0.06f}, {0, 0, 0}, {0, 0, 1}, 0, {0, 0, 0}};
    D3DSURFACE_DESC dd;
    if (!cube || FAILED(cube->GetLevelDesc(0, &dd))) return s;
    DWORD lv = 0;
    while (lv + 1 < cube->GetLevelCount() && (dd.Width >> lv) > 16) lv++;
    const int n = (int)std::max(dd.Width >> lv, 4u);
    const bool dxt = dd.Format == D3DFMT_DXT1 || dd.Format == D3DFMT_DXT3 || dd.Format == D3DFMT_DXT5;
    const bool argb = dd.Format == D3DFMT_A8R8G8B8 || dd.Format == D3DFMT_X8R8G8B8;
    if (!dxt && !argb) return s;
    double hz[3] = {}, sk[3] = {}, hzN = 0, skN = 0, all = 0;
    std::vector<float> texels;                   // (direction, colour: the light's halo found after)
    float best = -1, bestC[3] = {}, bestD[3] = {};
    std::vector<float> px(n * n * 3);
    for (int face = 0; face < 6; face++) {
        D3DLOCKED_RECT lr;
        if (FAILED(cube->LockRect((D3DCUBEMAP_FACES)face, lv, &lr, 0, D3DLOCK_READONLY))) return s;
        if (argb) {
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++) {
                    const DWORD c = ((const DWORD*)((const BYTE*)lr.pBits + y * lr.Pitch))[x];
                    px[(y * n + x) * 3] = ((c >> 16) & 255) / 255.0f;
                    px[(y * n + x) * 3 + 1] = ((c >> 8) & 255) / 255.0f;
                    px[(y * n + x) * 3 + 2] = (c & 255) / 255.0f;
                }
        } else {
            const int bs = dd.Format == D3DFMT_DXT1 ? 8 : 16;
            for (int by = 0; by < n / 4; by++)
                for (int bx = 0; bx < n / 4; bx++) {
                    float t[16][3];
                    OcDxt1((const BYTE*)lr.pBits + by * lr.Pitch + bx * bs + (bs - 8), t);
                    for (int i = 0; i < 16; i++)
                        for (int k = 0; k < 3; k++) px[((by * 4 + i / 4) * n + bx * 4 + i % 4) * 3 + k] = t[i][k];
                }
        }
        cube->UnlockRect((D3DCUBEMAP_FACES)face, lv);
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                const float sc = (x + 0.5f) / n * 2 - 1, tc = (y + 0.5f) / n * 2 - 1;
                float d[3];
                switch (face) {               // (Direct3D's faces: the direction of a texel)
                case 0: d[0] = 1; d[1] = -tc; d[2] = -sc; break;
                case 1: d[0] = -1; d[1] = -tc; d[2] = sc; break;
                case 2: d[0] = sc; d[1] = 1; d[2] = tc; break;
                case 3: d[0] = sc; d[1] = -1; d[2] = -tc; break;
                case 4: d[0] = sc; d[1] = -tc; d[2] = 1; break;
                default: d[0] = -sc; d[1] = -tc; d[2] = -1; break;
                }
                const float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                for (float& v : d) v /= l;
                const float* c = &px[(y * n + x) * 3];
                const float lum = c[0] * 0.3f + c[1] * 0.55f + c[2] * 0.15f;
                all += lum;
                texels.insert(texels.end(), {d[0], d[1], d[2], c[0], c[1], c[2]});
                if (d[2] >= 0 && d[2] < 0.22f) { for (int k = 0; k < 3; k++) hz[k] += c[k]; hzN++; }
                if (d[2] > 0.4f) { for (int k = 0; k < 3; k++) sk[k] += c[k]; skN++; }
                if (d[2] > -0.05f && lum > best) {
                    best = lum;
                    for (int k = 0; k < 3; k++) { bestC[k] = c[k]; bestD[k] = d[k]; }
                }
            }
    }
    for (int k = 0; k < 3; k++) {
        if (hzN) s.hz[k] = (float)(hz[k] / hzN);
        if (skN) s.sky[k] = (float)(sk[k] / skN);
    }
    const float mean = (float)(all / (6.0 * n * n));
    if (best > 0.3f && best > 3 * mean) {
        s.hasLight = 1;
        for (int k = 0; k < 3; k++) { s.light[k] = bestC[k]; s.dir[k] = bestD[k]; }
        // its halo: the sky within 20 degrees of it (its middle is white, the sky around it has the
        // colour it lights the sea with)
        double h[3] = {}, hn = 0;
        for (size_t i = 0; i + 5 < texels.size(); i += 6) {
            const float* t = &texels[i];
            if (t[0] * bestD[0] + t[1] * bestD[1] + t[2] * bestD[2] < 0.94f) continue;
            for (int k = 0; k < 3; k++) h[k] += t[3 + k];
            hn++;
        }
        for (int k = 0; k < 3; k++) s.halo[k] = hn ? (float)(h[k] / hn) : bestC[k];
        // (on the horizon: a little above it, its glitter seen)
        const float el = 0.03f;
        if (s.dir[2] < sinf(el)) {
            const float h = sqrtf(s.dir[0] * s.dir[0] + s.dir[1] * s.dir[1]);
            if (h > 1e-4f) { s.dir[0] *= cosf(el) / h; s.dir[1] *= cosf(el) / h; }
            s.dir[2] = sinf(el);
        }
    }
    return s;
}

// The sky boxes' moons and suns: the level's static mesh actors named for one (SM_SkyBoxMoon-01_CAR_4,
// SM_SkyBox_SunGlow_BAT_..., not a moon's fade), their places; looked up once a level.
struct OcSkyLight { float p[3]; };
static std::vector<OcSkyLight> g_ocSkyLights;
static int g_ocSkyLightsFound;                   // (looked up this level)

static const std::vector<OcSkyLight>& OcSkyLights() {
    if (g_ocSkyLightsFound || !g_getFullName || !g_ocMatPtr || !SlFindObjects(g_ocMatPtr)) return g_ocSkyLights;
    g_ocSkyLightsFound = 1;
    g_ocSkyLights.clear();
    DWORD* objects = (DWORD*)g_slObjArr[0];
    const int num = (int)g_slObjArr[1];
    if (!objects || num <= 0 || num > 0x200000 || !ObjPtrOk(objects) || !ObjPtrOk(objects + num - 1)) return g_ocSkyLights;
    std::map<void*, char> isMeshActor;
    wchar_t buf[1024];
    for (int i = 0; i < num; i++) {
        BYTE* o = (BYTE*)objects[i];
        if (!o || ((DWORD)o & 3) || !ObjPtrOk(o)) continue;
        void* cls = *(void**)(o + 0x24);
        if (!cls) continue;
        auto it = isMeshActor.find(cls);
        if (it == isMeshActor.end()) {
            buf[0] = 0;
            g_getFullName(cls, buf);
            buf[1023] = 0;
            it = isMeshActor.emplace(cls, !wcscmp(NameLeaf(buf), L"StaticMeshActor")).first;
        }
        if (!it->second) continue;
        buf[0] = 0;
        g_getFullName(o, buf);
        buf[1023] = 0;
        wchar_t leaf[256];
        wcsncpy(leaf, NameLeaf(buf), 255);
        leaf[255] = 0;
        _wcslwr(leaf);
        if ((!wcsstr(leaf, L"moon") || wcsstr(leaf, L"fade")) && !wcsstr(leaf, L"sun")) continue;
        OcSkyLight l;
        if (!BhLocation(o, l.p)) continue;
        g_ocSkyLights.push_back(l);
        RLog("ocean: the sky box's light %ls at %.0f %.0f %.0f", NameLeaf(buf), l.p[0], l.p[1], l.p[2]);
    }
    return g_ocSkyLights;
}

// ---------------------------------------------------------------------------- the materials
static int OcIsSea(void* mat) {
    const auto it = g_ocKnown.find(mat);
    if (it != g_ocKnown.end()) return it->second;
    wchar_t buf[256];
    int sea = 0;
    if (const wchar_t* n = ObjName(mat, buf, 256)) {
        const wchar_t* leaf = NameLeaf(n);
        for (int k = 0; k < (int)(sizeof(OC_NAMES) / sizeof(OC_NAMES[0])); k++)
            if (!wcscmp(leaf, OC_NAMES[k].name)) sea = k + 1;
    }
    g_ocKnown[mat] = sea;
    if (sea) g_ocSeaLevel = 1;
    return sea;
}

// A new level (its LevelInfo, looked at once a frame): what was found in the last one forgotten (its
// objects and textures gone, their addresses reused); also while loading.
static void OcMirForget();
static void OcForgetLevel() {
    g_ocCircleFrame = 0;
    g_ocWorldSeaZ = g_ocWorldUpm = 0;
    g_ocEyeFrame = 0;
    OcMirForget();                               // (the mirrored sky box: this level's own, checked again)
    g_ocKnown.clear(); g_ocMats.clear(); g_ocTouched.clear(); g_ocSkies.clear(); g_ocTexSeen.clear(); g_ocRects.clear();
    g_ocSeaLevel = 0; g_ocSkyLightsFound = 0;
}
static void OcLevelCheck() {
    static DWORD s_frame;
    static void* s_level;
    if (g_frameNo == s_frame) return;
    s_frame = g_frameNo;
    void* lv = LoLevelInfo();
    if (lv != s_level || GameIsLoading()) { s_level = lv; OcForgetLevel(); }
}

static void OcMat(int k, void* ri, void* mat, void* prim) {
    OcLevelCheck();
    const int was = g_ocSea;
    void* wasMat = g_ocMatPtr;
    g_ocSea = g_cfg.ocean && mat ? OcIsSea(mat) : 0;
    g_ocMatPtr = mat;
    const size_t touched = g_ocTouched.size();
    const DWORD wasCall = g_ocCall;
    static DWORD s_calls;
    g_ocCall = ++s_calls;
    if (g_ocSea) g_ocOpacity = k == 1 ? 0.95f : 1.0f;   // (the glass sea: a little of the game's shallows through)
    o_OcMat[k](ri, mat, prim);
    for (size_t i = touched; i < g_ocTouched.size(); i++) {
        OcMatState& st = *g_ocTouched[i];
        // (its base pass left out, but its environment map pass not drawn by ours: the game's again
        // from now on)
        if (Refl_Drawing()) continue;
        if (st.skipped && !st.drawn) st.ours = 0;
        if (st.env) st.noEnv = 0;
        else if (!st.noEnv && g_ocSea) {
            st.noEnv = 1;
            RLog("ocean: %ls: a mesh of it (%u vertices) drawn with no environment map pass ours reads: %s",
                 OC_NAMES[g_ocSea - 1].name, st.verts, OC_NAMES[g_ocSea - 1].under ? "left out over the sea of ours" :
                                                       "the game's sea there");
        }
    }
    g_ocTouched.resize(touched);
    g_ocCall = wasCall;
    g_ocSea = was;
    g_ocMatPtr = wasMat;
}
#define OC_WRAP(k) static void __attribute__((thiscall)) H_OcMat##k(void* ri, void* mat, void* prim) { OcMat(k, ri, mat, prim); }
OC_WRAP(0) OC_WRAP(1) OC_WRAP(2)
static void* const OC_HOOKS[3] = {(void*)H_OcMat0, (void*)H_OcMat1, (void*)H_OcMat2};

// ---------------------------------------------------------------------------- the resources made
static bool OcEnsure(IDirect3DDevice9* d) {
    if (g_oc.dev != d) {                         // (a new device: the old one is gone with ours)
        memset(&g_oc, 0, sizeof(g_oc));
        g_oc.dev = d;
        g_oc.seq = g_oc.causSeq = -1;
    }
    if (g_oc.failed) return false;
    if (g_oc.ps) return true;
    const char* what = 0;
    IDirect3D9* d3d = 0;
    D3DDEVICE_CREATION_PARAMETERS cp;
    D3DDISPLAYMODE dm;
    g_oc.dispFmt = D3DFMT_UNKNOWN;
    if (SUCCEEDED(d->GetDirect3D(&d3d)) && d3d && SUCCEEDED(d->GetCreationParameters(&cp)) &&
        SUCCEEDED(d->GetDisplayMode(0, &dm))) {
        if (SUCCEEDED(d3d->CheckDeviceFormat(cp.AdapterOrdinal, cp.DeviceType, dm.Format, D3DUSAGE_QUERY_VERTEXTEXTURE,
                                             D3DRTYPE_TEXTURE, D3DFMT_A32B32G32R32F)))
            g_oc.dispFmt = D3DFMT_A32B32G32R32F;
    }
    if (d3d) d3d->Release();
    D3DCAPS9 caps;
    g_oc.alphaOff = SUCCEEDED(d->GetDeviceCaps(&caps)) && (caps.PrimitiveMiscCaps & D3DPMISCCAPS_SEPARATEALPHABLEND);
    g_internal = true;
    for (int k = 0; k < 2 && !what; k++) {
        if (g_oc.dispFmt != D3DFMT_UNKNOWN &&
            FAILED(d->CreateTexture(OC_N, OC_N, OC_LEVELS, 0, g_oc.dispFmt, D3DPOOL_MANAGED, &g_oc.disp[k], 0)))
            g_oc.dispFmt = D3DFMT_UNKNOWN;
        if (FAILED(d->CreateTexture(OC_N, OC_N, OC_LEVELS, 0, D3DFMT_A16B16G16R16F, D3DPOOL_MANAGED, &g_oc.slope[k], 0)))
            what = "wave textures";
    }
    if (!what && !(g_oc.lace = OcLaceTexture(d))) what = "foam texture";
    if (!what && !OcMakeGrid(d)) what = "grid";
    g_internal = false;
    if (!what) {
        static ID3DBlob *s_vs, *s_ps;
        static int s_tried;
        if (!s_tried) {
            s_tried = 1;
            s_vs = CompileHLSL(HLSL_OCEAN_VS, "vs_3_0");
            s_ps = CompileHLSL(HLSL_OCEAN_PS, "ps_3_0");
        }
        if (!s_vs || FAILED(d->CreateVertexShader((const DWORD*)s_vs->GetBufferPointer(), &g_oc.vs))) what = "vertex shader";
        else if (!s_ps || FAILED(d->CreatePixelShader((const DWORD*)s_ps->GetBufferPointer(), &g_oc.ps))) what = "pixel shader";
    }
    if (what) {
        g_oc.failed = 1;
        g_oc.ps = 0;
        RLog("ocean: its %s not made, the game's sea kept", what);
        return false;
    }
    if (!g_ocThread) {
        g_ocThread = 1;
        InitializeCriticalSection(&g_ocLock);
        g_ocUsed = (LONG)GetTickCount();
        if (HANDLE t = CreateThread(0, 0, OcSimThread, 0, 0, 0)) {
            SetThreadPriority(t, THREAD_PRIORITY_BELOW_NORMAL);
            CloseHandle(t);
        }
    }
    RLog("ocean: the waves' grid and shaders made (%s)", g_oc.dispFmt != D3DFMT_UNKNOWN ? "its points moved by the waves" :
         "no vertex textures here: a level grid, the waves only in its shading");
    return true;
}

template <class T>
static void OcUpload(IDirect3DTexture9* tex, const std::vector<T>& src, int perTexel) {
    if (!tex || src.empty()) return;
    int at = 0;
    for (int l = 0; l < OC_LEVELS && l < (int)tex->GetLevelCount(); l++) {
        const int n = OC_N >> l;
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(tex->LockRect(l, &lr, 0, 0))) {
            for (int y = 0; y < n; y++)
                memcpy((BYTE*)lr.pBits + y * lr.Pitch, &src[at + y * n * perTexel], n * perTexel * sizeof(T));
            tex->UnlockRect(l);
        }
        at += n * n * perTexel;
    }
}

// the thread's newest step into our textures (once a frame at most)
static void OcTakeFrame(IDirect3DDevice9* d) {
    g_ocUsed = (LONG)GetTickCount();
    g_ocFrozen = Shot_Active() || GameIsPaused();
    if (g_ocReady.seq == g_oc.seq) return;
    EnterCriticalSection(&g_ocLock);
    g_oc.seq = g_ocReady.seq;
    g_oc.t = g_ocReady.t;
    if (!g_ocReady.slope[0].empty()) {
        for (int k = 0; k < 2; k++) {
            if (g_oc.dispFmt != D3DFMT_UNKNOWN) OcUpload(g_oc.disp[k], g_ocReady.disp[k], 4);
            OcUpload(g_oc.slope[k], g_ocReady.slope[k], 4);
        }
        g_oc.ready = 1;
    }
    LeaveCriticalSection(&g_ocLock);
}

// ---------------------------------------------------------------------------- the sea's rectangle
// the drawn mesh's positions in its vertices (stream 0, three floats; -1: not so)
static int OcPosAt(IDirect3DDevice9* d) {
    IDirect3DVertexDeclaration9* decl = 0;
    int posAt = -1;
    if (SUCCEEDED(d->GetVertexDeclaration(&decl)) && decl) {
        D3DVERTEXELEMENT9 el[MAXD3DDECLLENGTH + 1];
        UINT ne = MAXD3DDECLLENGTH + 1;
        if (SUCCEEDED(decl->GetDeclaration(el, &ne)))
            for (UINT i = 0; i < ne && el[i].Stream != 0xFF; i++)
                if (el[i].Stream == 0 && el[i].Usage == D3DDECLUSAGE_POSITION && el[i].UsageIndex == 0 && el[i].Type == D3DDECLTYPE_FLOAT3)
                    posAt = el[i].Offset;
        decl->Release();
    }
    return posAt;
}

static OcRect* OcBounds(IDirect3DDevice9* d, INT base, UINT minIdx, UINT nv) {
    IDirect3DVertexBuffer9* vb = 0;
    UINT off = 0, stride = 0;
    if (FAILED(d->GetStreamSource(0, &vb, &off, &stride)) || !vb) return 0;
    const auto key = std::make_pair((void*)vb, (UINT64)(UINT)base << 40 | (UINT64)minIdx << 20 | nv);
    auto it = g_ocRects.find(key);
    if (it != g_ocRects.end()) { vb->Release(); return it->second.x1 > it->second.x0 ? &it->second : 0; }
    bool ok = false;
    OcRect r;
    // its vertices' positions (stream 0, floats) when they can be read
    D3DVERTEXBUFFER_DESC vd;
    const int posAt = OcPosAt(d);
    if (posAt >= 0 && stride && SUCCEEDED(vb->GetDesc(&vd)) && vd.Pool != D3DPOOL_DEFAULT) {
        const BYTE* p = 0;
        if (SUCCEEDED(vb->Lock(0, 0, (void**)&p, D3DLOCK_READONLY)) && p) {
            const UINT first = (UINT)(base + (INT)minIdx);
            if ((UINT64)off + (UINT64)(first + nv) * stride <= vd.Size) {
                r = {1e30f, -1e30f, 1e30f, -1e30f, 1e30f, -1, 0};
                for (UINT i = 0; i < nv; i++) {
                    const float* v = (const float*)(p + off + (first + i) * stride + posAt);
                    r.x0 = std::min(r.x0, v[0]); r.x1 = std::max(r.x1, v[0]);
                    r.y0 = std::min(r.y0, v[1]); r.y1 = std::max(r.y1, v[1]);
                    r.z = std::min(r.z, v[2]);
                }
                ok = nv && r.x1 > r.x0 && r.y1 > r.y0 && r.x1 - r.x0 < 1e7f && fabsf(r.z) < 1e7f;
            }
            vb->Unlock();
        }
    }
    if (!ok)                                     // (the meshes known)
        for (const OcKnownMesh& k : OC_MESHES)
            if (k.verts == nv) { r = {-k.hx, k.hx, -k.hy, k.hy, 0.0f, -1, 0}; ok = true; break; }
    vb->Release();
    if (!ok) {                                   // (none: the game's sea there, not tried again)
        RLog("ocean: %ls: a mesh of it (%u vertices) whose vertices could not be read: the game's sea there", OC_NAMES[g_ocSea - 1].name, nv);
        g_ocRects[key] = OcRect{0, -1, 0, -1, 0, -1, 0, 0, 0, 0};
        return 0;
    }
    return &(g_ocRects[key] = r);
}

// ---------------------------------------------------------------------------- the sea mesh's circle
// A sea within a circle (Lighthouse's discs: the world's around the island, out to 19150 units, its
// rim raised 499 units at the edge out to 19700; the sky box's 215 units across, its rim raised a
// little; beyond them the sky box's far shores and the land): the mesh drawn once from above by
// the GPU (its own buffers, as the game draws it) into a float target of ours (OC_FOOT x OC_FOOT
// over its rectangle: its height, 1), read back: its covered texels' furthest from its middle (the
// circle's radius) and their highest (its rim's top). Once a mesh, as long as the level.
static const int OC_FOOT = 256;
static const char* const HLSL_OCEAN_FOOT_VS =
    "float4 r : register(c240);\n"               // (the rectangle's x, y min, 1 / its sizes)
    "float4 k : register(c241);\n"               // (half a texel)
    "struct O { float4 pos : POSITION; float z : TEXCOORD0; };\n"
    "O main(float3 p : POSITION) {\n"
    "  O o;\n"
    "  float2 u = (p.xy - r.xy) * r.zw;\n"
    "  o.pos = float4(u.x * 2 - 1 - k.x, 1 - u.y * 2 + k.x, 0.5, 1);\n"
    "  o.z = p.z;\n"
    "  return o;\n"
    "}\n";
static const char* const HLSL_OCEAN_FOOT_PS =
    "float4 main(float z : TEXCOORD0) : COLOR0 { return float4(z, 1, 0, 1); }\n";

// the mesh's texels (height, covered) -> (height, distance in from its outer edge, 0, 0); false: none covered
static bool OcFootShaders(IDirect3DDevice9* d) {
    if (g_oc.footFailed) return false;
    if (g_oc.footVS) return true;
    static ID3DBlob *s_vs, *s_ps;
    static int s_tried;
    if (!s_tried) {
        s_tried = 1;
        s_vs = CompileHLSL(HLSL_OCEAN_FOOT_VS, "vs_3_0");
        s_ps = CompileHLSL(HLSL_OCEAN_FOOT_PS, "ps_3_0");
    }
    if (!s_vs || !s_ps || FAILED(d->CreateVertexShader((const DWORD*)s_vs->GetBufferPointer(), &g_oc.footVS)) ||
        FAILED(d->CreatePixelShader((const DWORD*)s_ps->GetBufferPointer(), &g_oc.footPS))) {
        if (g_oc.footVS) g_oc.footVS->Release();
        g_oc.footVS = 0;
        g_oc.footFailed = 1;
        RLog("ocean: the shaders reading the sea meshes' circles not made: their rectangles");
        return false;
    }
    return true;
}

// The drawn mesh from above over x0..x1, y0..y1 (object units) into OC_FOOT x OC_FOOT texels: each
// texel's height and whether the mesh covers it.
static bool OcFootRender(IDirect3DDevice9* d, float x0, float y0, float x1, float y1, D3DPRIMITIVETYPE t, INT base, UINT minIdx,
                         UINT nv, UINT si, UINT pc, std::vector<float>& z, std::vector<char>& cov) {
    if (OcPosAt(d) < 0 || !OcFootShaders(d)) return false;
    const int N = OC_FOOT;
    IDirect3DTexture9* rtTex = 0;
    IDirect3DSurface9 *rt = 0, *sys = 0;
    g_internal = true;
    bool ok = SUCCEEDED(d->CreateTexture(N, N, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A32B32G32R32F, D3DPOOL_DEFAULT, &rtTex, 0)) &&
              SUCCEEDED(rtTex->GetSurfaceLevel(0, &rt)) &&
              SUCCEEDED(d->CreateOffscreenPlainSurface(N, N, D3DFMT_A32B32G32R32F, D3DPOOL_SYSTEMMEM, &sys, 0));
    if (ok) {
        static const D3DRENDERSTATETYPE RS[11] = {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_ALPHATESTENABLE,
                                                  D3DRS_CULLMODE, D3DRS_COLORWRITEENABLE, D3DRS_STENCILENABLE,
                                                  D3DRS_SCISSORTESTENABLE, D3DRS_SRGBWRITEENABLE, D3DRS_CLIPPLANEENABLE, D3DRS_FILLMODE};
        static const DWORD SET[11] = {D3DZB_FALSE, FALSE, FALSE, FALSE, D3DCULL_NONE, 0xF, FALSE, FALSE, FALSE, 0, D3DFILL_SOLID};
        DWORD rs[11];
        IDirect3DSurface9 *oRT = 0, *oDS = 0;
        IDirect3DVertexShader9* oVS = 0;
        D3DVIEWPORT9 oVP;
        float oC[8];
        d->GetRenderTarget(0, &oRT);
        d->GetDepthStencilSurface(&oDS);
        d->GetViewport(&oVP);
        d->GetVertexShader(&oVS);
        d->GetVertexShaderConstantF(240, oC, 2);
        for (int k = 0; k < 11; k++) { d->GetRenderState(RS[k], &rs[k]); d->SetRenderState(RS[k], SET[k]); }
        o_SetRenderTarget(d, 0, rt);
        o_SetDepthStencilSurface(d, 0);
        D3DVIEWPORT9 vp = {0, 0, (DWORD)N, (DWORD)N, 0.0f, 1.0f};
        o_SetViewport(d, &vp);
        d->Clear(0, 0, D3DCLEAR_TARGET, 0, 1.0f, 0);
        const float c[8] = {x0, y0, 1 / (x1 - x0), 1 / (y1 - y0), 1.0f / N, 0, 0, 0};
        d->SetVertexShaderConstantF(240, c, 2);
        d->SetVertexShader(g_oc.footVS);
        o_SetPS(d, g_oc.footPS);
        ok = SUCCEEDED(o_DrawIndexedPrimitive(d, t, base, minIdx, nv, si, pc));
        o_SetPS(d, (IDirect3DPixelShader9*)g_curPS);
        d->SetVertexShader(oVS);
        d->SetVertexShaderConstantF(240, oC, 2);
        for (int k = 0; k < 11; k++) d->SetRenderState(RS[k], rs[k]);
        o_SetRenderTarget(d, 0, oRT);                // (first: it resets the viewport)
        o_SetDepthStencilSurface(d, oDS);
        o_SetViewport(d, &oVP);
        if (oRT) oRT->Release();
        if (oDS) oDS->Release();
        if (oVS) oVS->Release();
        ok = ok && SUCCEEDED(d->GetRenderTargetData(rt, sys));
    }
    z.assign(N * N, 0.0f);
    cov.assign(N * N, 0);
    D3DLOCKED_RECT lr;
    if (ok && SUCCEEDED(sys->LockRect(&lr, 0, D3DLOCK_READONLY))) {
        for (int y = 0; y < N; y++) {
            const float* row = (const float*)((const BYTE*)lr.pBits + y * lr.Pitch);
            for (int x = 0; x < N; x++) {
                z[y * N + x] = row[x * 4];
                cov[y * N + x] = row[x * 4 + 1] > 0.5f;
            }
        }
        sys->UnlockRect();
    } else {
        ok = false;
    }
    if (sys) sys->Release();
    if (rt) rt->Release();
    if (rtTex) rtTex->Release();
    g_internal = false;
    return ok;
}

static void OcFoot(IDirect3DDevice9* d, OcRect& rc, D3DPRIMITIVETYPE t, INT base, UINT minIdx, UINT nv, UINT si, UINT pc) {
    rc.footTried = 1;
    if (g_oc.dispFmt == D3DFMT_UNKNOWN) return;
    const OcSeaName& sea = OC_NAMES[g_ocSea - 1];
    const int N = OC_FOOT;
    std::vector<float> z;
    std::vector<char> cov;
    bool ok = OcFootRender(d, rc.x0, rc.y0, rc.x1, rc.y1, t, base, minIdx, nv, si, pc, z, cov);
    int inside = 0;
    for (char v : cov) inside += v;
    if (ok) {                                    // (its covered texels' furthest from the middle, their highest)
        const float sx = (rc.x1 - rc.x0) / N, sy = (rc.y1 - rc.y0) / N;
        float r2 = 0, zt = -1e30f;
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++)
                if (cov[y * N + x]) {
                    const float dx = (x + 0.5f - N * 0.5f) * sx, dy = (y + 0.5f - N * 0.5f) * sy;
                    r2 = std::max(r2, dx * dx + dy * dy);
                    zt = std::max(zt, z[y * N + x]);
                }
        if (inside) { rc.circR = sqrtf(r2) + 0.5f * std::max(sx, sy); rc.circZ = zt; }
    }
    if (rc.circR > 0) RLog("ocean: %ls: drawn within a circle (%.0f units across)", sea.name, 2 * rc.circR);
    else RLog("ocean: %ls: its mesh's circle not read, drawn over its rectangle", sea.name);
}

// ---------------------------------------------------------------------------- the draw
// the state ours changes, kept and put back
static const int OC_NSAMP = 6;                   // (ours, and the background's)
struct OcSaved {
    IDirect3DVertexShader9* vs;
    IDirect3DVertexDeclaration9* decl;
    IDirect3DVertexBuffer9* vb;
    UINT vbOff, vbStride;
    IDirect3DIndexBuffer9* ib;
    IDirect3DBaseTexture9* tex[OC_NSAMP];
    DWORD samp[OC_NSAMP][7];
    DWORD rs[11];
    float vc[OC_VNC * 4], pc[OC_PNC * 4];
};
static const DWORD OC_SAMP_STATES[7] = {D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_MAGFILTER, D3DSAMP_MINFILTER,
                                        D3DSAMP_MIPFILTER, D3DSAMP_MAXANISOTROPY, D3DSAMP_SRGBTEXTURE};
static const DWORD OC_RS[11] = {D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_BLENDOP,
                                D3DRS_ZWRITEENABLE, D3DRS_CULLMODE, D3DRS_COLORWRITEENABLE,
                                D3DRS_SEPARATEALPHABLENDENABLE, D3DRS_SRCBLENDALPHA, D3DRS_DESTBLENDALPHA,
                                D3DRS_BLENDOPALPHA};
static const DWORD OC_SAMPLERS[OC_NSAMP] = {OC_PS_S0, OC_PS_S1, OC_PS_LACE, OC_VS_S0, OC_VS_S1, 15};

static void OcSave(IDirect3DDevice9* d, OcSaved& s) {
    memset(&s, 0, sizeof(s));
    d->GetVertexShader(&s.vs);
    d->GetVertexDeclaration(&s.decl);
    d->GetStreamSource(0, &s.vb, &s.vbOff, &s.vbStride);
    d->GetIndices(&s.ib);
    for (int i = 0; i < OC_NSAMP; i++) {
        d->GetTexture(OC_SAMPLERS[i], &s.tex[i]);
        for (int k = 0; k < (OC_SAMPLERS[i] < 16 ? 7 : 6); k++)
            d->GetSamplerState(OC_SAMPLERS[i], (D3DSAMPLERSTATETYPE)OC_SAMP_STATES[k], &s.samp[i][k]);
    }
    for (int k = 0; k < 11; k++) d->GetRenderState((D3DRENDERSTATETYPE)OC_RS[k], &s.rs[k]);
    d->GetVertexShaderConstantF(OC_VC, s.vc, OC_VNC);
    d->GetPixelShaderConstantF(OC_PC, s.pc, OC_PNC);
}

static void OcRestore(IDirect3DDevice9* d, OcSaved& s) {
    d->SetVertexShader(s.vs);
    d->SetVertexDeclaration(s.decl);
    d->SetStreamSource(0, s.vb, s.vbOff, s.vbStride);
    d->SetIndices(s.ib);
    o_SetPS(d, (IDirect3DPixelShader9*)g_curPS);
    for (int i = 0; i < OC_NSAMP; i++) {
        o_SetTexture(d, OC_SAMPLERS[i], s.tex[i]);
        for (int k = 0; k < (OC_SAMPLERS[i] < 16 ? 7 : 6); k++)
            d->SetSamplerState(OC_SAMPLERS[i], (D3DSAMPLERSTATETYPE)OC_SAMP_STATES[k], s.samp[i][k]);
    }
    for (int k = 0; k < 11; k++) d->SetRenderState((D3DRENDERSTATETYPE)OC_RS[k], s.rs[k]);
    d->SetVertexShaderConstantF(OC_VC, s.vc, OC_VNC);
    d->SetPixelShaderConstantF(OC_PC, s.pc, OC_PNC);
    if (s.vs) s.vs->Release();
    if (s.decl) s.decl->Release();
    if (s.vb) s.vb->Release();
    if (s.ib) s.ib->Release();
    for (IDirect3DBaseTexture9* t : s.tex) if (t) t->Release();
}

static void OcSampler(IDirect3DDevice9* d, DWORD s, IDirect3DBaseTexture9* t, bool aniso) {
    o_SetTexture(d, s, t);
    d->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
    d->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
    d->SetSamplerState(s, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(s, D3DSAMP_MINFILTER, aniso ? D3DTEXF_ANISOTROPIC : D3DTEXF_LINEAR);
    d->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(s, D3DSAMP_MAXANISOTROPY, aniso ? 8 : 1);
    if (s < 16) d->SetSamplerState(s, D3DSAMP_SRGBTEXTURE, FALSE);
}

// ---------------------------------------------------------------------------- the background's reflection
// The sky box's backdrop (its mountains, clouds, lightning: textures on its meshes, in no cubemap)
// mirrored in the sea as in flat water, whatever the reflections' setting: a planar reflection of
// the sky box about its own sea's plane.
//  - Each frame, just before the level's surfaces (reflections.inc's site: Ocean_Site), for the
//    player's view only, the sky box is drawn again into a target of ours (half the frame's size,
//    its own depth-stencil): the camera's sky passes (2, then 1: 0x10AEF360) with the frame's target
//    and depth-stencil redirected to ours (reflections.inc ReflBegin / ReflEnd), its sea left out;
//  - mirrored by its own camera: each sky node's view mirrored in the sea's plane and its projection's
//    near plane laid on that plane (OcMirrorCamera), so the game makes every draw's constants itself;
//    the sky nodes with different views (the sky seen through more portals) each into a slot of
//    their own; the draws with no stencil or scissor test (the portals' marks: none here), no culling
//    (the mirror turns the faces' winding) (glow_fix.inc's draws: Ocean_MirrorBegin / End);
//  - the plane: the sky box's sea's height in its world (from its draw), halfway up to its raised
//    rim for a sea within a circle (Lighthouse's);
//  - the seas read it where they are on the screen (the sky box's: its points into the slot of its
//    own draw's view), moved by the ripples (a little: as flat water), the cubemap where it has
//    nothing.
// The sky box's view and projection are checked once against its sea's draw (theirs times the
// sea's place: its projection): not matching, no mirror (the cubemap). Drawn while a sea of ours
// is (in the last frames); its targets in video memory: released with the device's
// (Ocean_OnRelease).
static const DWORD OC_PS_BG = 15;

static const int OC_BG_SLOTS = 3;                // (a mirrored sky box for each view of it: the sky nodes' own)
static struct OcBg {
    IDirect3DTexture9* tex;                      // (the slot drawn into: one of these)
    IDirect3DSurface9 *rt, *ds;
    IDirect3DTexture9* slotTex[OC_BG_SLOTS];
    IDirect3DSurface9* slotRt[OC_BG_SLOTS];
    float slotVp[OC_BG_SLOTS][16];               // the sky node's view x projection it was drawn with
    DWORD slotFrame[OC_BG_SLOTS];                // g_frameNo it was drawn for (0: none)
    UINT w, h;                                   // (half the frame's)
    D3DFORMAT fmt;
    IDirect3DDevice9* dev;
    int failed, logged;
    DWORD frame;                                 // g_frameNo it was drawn for (0: none)
    DWORD want;                                  // g_frameNo a sea of ours was last drawn
} g_ocBg;

static struct OcMir {
    int on;                                      // the mirrored sky box being drawn
    float vp[16];                                // the sky box's view x projection (row vectors)
    float seaZ;                                  // the mirror's plane's height (the sky box's world)
    int seaOk;
    int check;                                   // 0: not checked yet, 1: the view matches its sea's draw, -1: not
    float seaW[16], seaC[16];                    // the sea's place (its world), its draw's projection (c8..c11)
    DWORD seaFrame, vpFrame;                     // g_frameNo they, vp were read for
} g_ocMir;

static void OcMirForget() {
    g_ocMir.seaOk = g_ocMir.check = 0;
    g_ocBg.want = g_ocBg.frame = 0;
}

static void OcMul4(const float* a, const float* b, float* o) {
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) o[i * 4 + j] = a[i * 4] * b[j] + a[i * 4 + 1] * b[4 + j] + a[i * 4 + 2] * b[8 + j] + a[i * 4 + 3] * b[12 + j];
}

static bool OcInv4(const float* mf, float* o) {   // (a general 4x4's inverse, by cofactors, in doubles: a
    double m[16];                                    // projection's terms cancel in floats)
    for (int i = 0; i < 16; i++) m[i] = mf[i];
    double inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    const double det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (fabs(det) < 1e-30) return false;
    for (int i = 0; i < 16; i++) o[i] = (float)(inv[i] / det);
    return true;
}

// glow_fix.inc's draws: while the mirrored sky box is drawn, each drawn into ours, whole: begun
// (true: to be ended after the draw), ended
static struct OcMirSaved {
    IDirect3DVertexShader9* vs;
    DWORD cull, stencil, scissor;
} g_ocMirSaved;

// The mirrored sky box's camera (Ocean_Site): each sky node's own view and projection, as the game
// hands them to its render interface for every draw of the node (0x10AFB877: its projection +8Ch,
// its view +0Ch), changed while it is drawn:
//   - its view mirrored in the sea's plane (the world mirrored first: V' = Mr x V), so every shader
//     constant the game makes from it (each object's projection, its eye) is the mirror's, with no
//     constant of the game's changed here;
//   - its projection's depth (z) the distance beyond the sea's plane (an oblique near plane: what is
//     under the sea, mirrored over it, cut away) x 0.5 (within its far plane), in view space: made in
//     doubles here, a few small terms the GPU meets as they are (a plane in clip space out of the
//     inverse of an infinite projection is two large near-equal terms cancelled in floats).
static void OcInv4d(const double* m, double* o) {   // (an affine or general 4x4's inverse, in doubles)
    double a[16];
    for (int i = 0; i < 16; i++) a[i] = m[i];
    // (Gauss-Jordan in doubles)
    double b[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int c = 0; c < 4; c++) {
        int pr = c;
        for (int r = c + 1; r < 4; r++) if (fabs(a[r * 4 + c]) > fabs(a[pr * 4 + c])) pr = r;
        if (fabs(a[pr * 4 + c]) < 1e-300) { memcpy(o, b, sizeof b); return; }
        if (pr != c)
            for (int k = 0; k < 4; k++) { std::swap(a[c * 4 + k], a[pr * 4 + k]); std::swap(b[c * 4 + k], b[pr * 4 + k]); }
        const double iv = 1 / a[c * 4 + c];
        for (int k = 0; k < 4; k++) { a[c * 4 + k] *= iv; b[c * 4 + k] *= iv; }
        for (int r = 0; r < 4; r++) {
            if (r == c) continue;
            const double f = a[r * 4 + c];
            for (int k = 0; k < 4; k++) { a[r * 4 + k] -= f * a[c * 4 + k]; b[r * 4 + k] -= f * b[c * 4 + k]; }
        }
    }
    memcpy(o, b, sizeof b);
}

static void OcMirrorCamera(BYTE* node, float zs, float saved[32]) {
    float* V = (float*)(node + 0x0C);
    float* P = (float*)(node + 0x8C);
    memcpy(saved, V, 64);
    memcpy(saved + 16, P, 64);
    double Vd[16], Vi[16];
    for (int i = 0; i < 16; i++) Vd[i] = V[i];
    OcInv4d(Vd, Vi);
    // the mirrored view: (p x Mr) x V; Mr = 1, 1, -1 with z' = 2 zs - z (rows: x, y, z, w)
    double Vm[16];
    for (int k = 0; k < 4; k++) {
        Vm[0 * 4 + k] = Vd[0 * 4 + k];
        Vm[1 * 4 + k] = Vd[1 * 4 + k];
        Vm[2 * 4 + k] = -Vd[2 * 4 + k];
        Vm[3 * 4 + k] = 2 * zs * Vd[2 * 4 + k] + Vd[3 * 4 + k];
    }
    // the sea's plane in the mirrored view's space: q = (p x Mr) x V, kept where p x Mr is under the
    // plane (zs - z >= 0): pi = inv(V) x (0, 0, -1, zs) (a column)
    double pi[4];
    for (int r = 0; r < 4; r++) pi[r] = Vi[r * 4 + 2] * -1.0 + Vi[r * 4 + 3] * zs;
    for (int i = 0; i < 16; i++) V[i] = (float)Vm[i];
    for (int r = 0; r < 4; r++) P[r * 4 + 2] = (float)(0.5 * pi[r]);
}

static void OcMirrorCameraBack(BYTE* node, const float saved[32]) {
    memcpy(node + 0x0C, saved, 64);
    memcpy(node + 0x8C, saved + 16, 64);
}

static bool Ocean_MirrorBegin(IDirect3DDevice9* d) {
    if (!g_ocMir.on || g_internal) return false;
    OcMirSaved& s = g_ocMirSaved;
    d->GetRenderState(D3DRS_CULLMODE, &s.cull);
    d->GetRenderState(D3DRS_STENCILENABLE, &s.stencil);
    d->GetRenderState(D3DRS_SCISSORTESTENABLE, &s.scissor);
    // (ours, whatever the game set meanwhile: its own target or depth-stencil set again (its
    // multisampled one, the frame's size) would leave the sky box's draws undrawn)
    IDirect3DSurface9 *rt = 0, *ds = 0, *rt1 = 0;
    d->GetRenderTarget(0, &rt);
    d->GetDepthStencilSurface(&ds);
    d->GetRenderTarget(1, &rt1);
    if (rt && rt != g_ocBg.rt) o_SetRenderTarget(d, 0, g_ocBg.rt);
    if (ds != g_ocBg.ds) o_SetDepthStencilSurface(d, g_ocBg.ds);
    if (rt1) d->SetRenderTarget(1, 0);
    if (rt) rt->Release();
    if (ds) ds->Release();
    if (rt1) rt1->Release();
    // (the sky seen through the level's portals: each drawn within its portal's stencil mark and
    // rectangle on the frame, the game's; ours has none (its stencil cleared): the whole sky box)
    d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    // (the mirrored view turns each face's winding: none culled (the sky box seen from within it;
    // its depth keeps what is nearest))
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    return true;
}

static void Ocean_MirrorEnd(IDirect3DDevice9* d) {
    const OcMirSaved& s = g_ocMirSaved;
    d->SetRenderState(D3DRS_CULLMODE, s.cull);
    d->SetRenderState(D3DRS_STENCILENABLE, s.stencil);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE, s.scissor);
}

static void OcBgReleaseTargets() {
    for (int i = 0; i < OC_BG_SLOTS; i++) {
        if (g_ocBg.slotRt[i]) g_ocBg.slotRt[i]->Release();
        if (g_ocBg.slotTex[i]) g_ocBg.slotTex[i]->Release();
        g_ocBg.slotRt[i] = 0;
        g_ocBg.slotTex[i] = 0;
        g_ocBg.slotFrame[i] = 0;
    }
    if (g_ocBg.ds) g_ocBg.ds->Release();
    g_ocBg.rt = g_ocBg.ds = 0;
    g_ocBg.tex = 0;
    g_ocBg.frame = 0;
}

// remaster.cpp OnRelease_C: the device's video memory released (a reset, or the device gone)
static void Ocean_OnRelease() { OcBgReleaseTargets(); }

static bool OcBgMake(IDirect3DDevice9* d) {
    if (g_ocBg.dev != d) {                       // (a new device: the old one's are gone with it)
        memset(&g_ocBg, 0, sizeof(g_ocBg));
        g_ocBg.dev = d;
    }
    if (g_ocBg.failed || !g_curRT || g_curRTw < 64 || g_curRTh < 64) return false;
    D3DSURFACE_DESC rd;
    if (FAILED(g_curRT->GetDesc(&rd))) return false;
    const UINT w = std::max(rd.Width / 2, 16u), h = std::max(rd.Height / 2, 16u);
    if (g_ocBg.slotTex[0] && (g_ocBg.w != w || g_ocBg.h != h || g_ocBg.fmt != rd.Format)) OcBgReleaseTargets();
    if (g_ocBg.slotTex[0]) return true;
    g_internal = true;
    bool ok = SUCCEEDED(d->CreateDepthStencilSurface(w, h, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &g_ocBg.ds, 0));
    for (int i = 0; ok && i < OC_BG_SLOTS; i++)
        ok = SUCCEEDED(d->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, rd.Format, D3DPOOL_DEFAULT, &g_ocBg.slotTex[i], 0)) &&
             SUCCEEDED(g_ocBg.slotTex[i]->GetSurfaceLevel(0, &g_ocBg.slotRt[i]));
    g_ocBg.tex = g_ocBg.slotTex[0];
    g_ocBg.rt = g_ocBg.slotRt[0];
    g_internal = false;
    if (!ok) {
        OcBgReleaseTargets();
        g_ocBg.failed = 1;
        RLog("ocean: the mirrored sky box's target (%ux%u) not made: the cubemap only in the sea", w, h);
        return false;
    }
    g_ocBg.w = w; g_ocBg.h = h; g_ocBg.fmt = rd.Format;
    if (!g_ocBg.logged++) RLog("ocean: the sky box mirrored in its sea's plane (%ux%u) for the sea's reflection", w, h);
    return true;
}

// the player's view (as reflections.inc's Refl_Site: a viewport's actor, in a view's render mode)
// drawn into the frame's own size: no other camera of the game's (the lantern's light, a texture's
// view) the mirrored sky box made from
static bool OcPlayersView(BYTE* node, BYTE* ri) {
    BYTE* viewport = *(BYTE**)(node + 4);
    BYTE* actor = viewport ? *(BYTE**)(viewport + 0x30) : 0;
    if (!actor) return false;
    const int rendMap = *(int*)(actor + 0x428);
    if (rendMap != 5 && rendMap != 0xB && rendMap != 0xC && rendMap != 0x25) return false;
    BYTE* rdev = *(BYTE**)(ri + 0x1A4);
    IDirect3DDevice9* d = rdev ? *(IDirect3DDevice9**)(rdev + 0x4D3C) : 0;
    if (!d) return false;
    static DWORD s_frame;
    static UINT s_w, s_h;
    if (s_frame != g_frameNo || !s_w) {
        s_frame = g_frameNo;
        IDirect3DSurface9* bb = 0;
        D3DSURFACE_DESC sd;
        if (SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
            if (SUCCEEDED(bb->GetDesc(&sd))) { s_w = sd.Width; s_h = sd.Height; }
            bb->Release();
        }
    }
    // (the game's scene target may be its own, scaled: the frame's shape, half its size or more)
    return s_w && s_h && g_curRTw * 2 >= s_w && g_curRTh * 2 >= s_h &&
           fabsf((float)g_curRTw / std::max(g_curRTh, 1u) - (float)s_w / s_h) < 0.05f;
}

// once, when both were read in one frame (Ocean_Site, the sea's draw: in either order): the sky
// box's view and projection x the sea's place = the sea's projection (the mirror built on them)
static void OcMirrorCheck() {
    const DWORD fr = g_frameNo ? g_frameNo : 1;
    if (g_ocMir.check || g_ocMir.seaFrame != fr || g_ocMir.vpFrame != fr) return;
    float M[16];
    const float* c = g_ocMir.seaC;
    OcMul4(g_ocMir.seaW, g_ocMir.vp, M);
    float err = 0, mag = 0;
    for (int j = 0; j < 4; j++)
        for (int k = 0; k < 4; k++) {
            err = std::max(err, fabsf(M[k * 4 + j] - c[j * 4 + k]));
            mag = std::max(mag, fabsf(c[j * 4 + k]));
        }
    g_ocMir.check = err <= mag * 0.01f + 1e-4f ? 1 : -1;
    if (g_ocMir.check < 0) RLog("ocean: the sky box's view and projection do not match its sea's draw: no mirror, the cubemap only in the sea");
}

// at the sky box's sea's draw: the mirror's plane's height in its world kept, and the sea's place
// and projection for the check (OcMirrorCheck)
static void OcMirrorSea(IDirect3DDevice9* d, const float ow[12], float planeZ) {
    g_ocMir.seaZ = planeZ;
    g_ocMir.seaOk = 1;
    if (g_ocMir.check) return;
    const float W[16] = {ow[0], ow[4], ow[8], 0, ow[1], ow[5], ow[9], 0, ow[2], ow[6], ow[10], 0, ow[3], ow[7], ow[11], 1};
    memcpy(g_ocMir.seaW, W, sizeof W);
    d->GetVertexShaderConstantF(8, g_ocMir.seaC, 4);   // (c8 + j: the projection's column j)
    g_ocMir.seaFrame = g_frameNo ? g_frameNo : 1;
    OcMirrorCheck();                             // (the sea drawn in the sky's pass 1: after Ocean_Site)
}

// reflections.inc ReflSiteThunk: the level is about to draw its surfaces (as Refl_Site): the sky box
// mirrored into ours, once a frame
extern "C" void __cdecl Ocean_Site(BYTE* node, BYTE* ri, BYTE* list, int flag) {
    if (!g_cfg.ocean || g_internal || g_rf.busy || Refl_Drawing() || g_lpPumping) return;
    if (!node || !ri || !list || *(DWORD*)node != VA(RF_VT_CAMERA) || !*(void**)(list + 0x868)) return;
    if (((RfCastFn)VA(RF_FUNC_CUBECAST))(*(void**)(node + 0x224))) return;   // (a cubemap being captured)
    BYTE* sky = **(BYTE***)(list + 0x868);       // (the first sky node: {node, next})
    if (!sky || !OcPlayersView(node, ri)) return;
    g_ocEyeZ = *(const float*)(node + 0x1CC + 8);   // (the camera's origin in the world)
    g_ocEyeFrame = g_frameNo ? g_frameNo : 1;
    // the sky box's view x projection, for the check (the sea drawn in the sky's pass 2: before here)
    if (!g_ocMir.check) {
        OcMul4((const float*)(sky + 0x0C), (const float*)(sky + 0x8C), g_ocMir.vp);
        g_ocMir.vpFrame = g_frameNo ? g_frameNo : 1;
        OcMirrorCheck();
    }
    if (!g_ocBg.want || g_frameNo - g_ocBg.want > 8 || g_ocBg.frame == g_frameNo) return;
    if (!g_ocMir.seaOk || g_ocMir.check <= 0) return;
    BYTE* rdev = *(BYTE**)(ri + 0x1A4);
    IDirect3DDevice9* d = rdev ? *(IDirect3DDevice9**)(rdev + 0x4D3C) : 0;
    if (!d || !OcBgMake(d)) return;
    const float zs = g_ocMir.seaZ;
    // the sky nodes (the sky box seen through each of the level's sky portals: each its own view and
    // projection, drawn by the game within its portal's stencil mark): grouped by their view, each
    // group mirrored into a slot of its own; the seas find theirs by their own draw's view
    // (OcDrawGrid)
    struct Entry { BYTE* node; Entry* next; };
    Entry** head = (Entry**)(list + 0x868);
    Entry* const first = *head;
    Entry ent[8];
    int groupOf[8], nn = 0, ng = 0;
    float gvp[OC_BG_SLOTS][16];
    for (Entry* e = first; e && nn < 8; e = e->next) {
        if (!e->node) continue;
        float vp[16];
        OcMul4((const float*)(e->node + 0x0C), (const float*)(e->node + 0x8C), vp);
        int g = -1;
        for (int k = 0; k < ng && g < 0; k++) {
            float err = 0, mag = 0;
            for (int q = 0; q < 16; q++) { err = std::max(err, fabsf(vp[q] - gvp[k][q])); mag = std::max(mag, fabsf(vp[q])); }
            if (err <= mag * 1e-4f) g = k;
        }
        if (g < 0) {
            if (ng == OC_BG_SLOTS) continue;     // (more views than slots: theirs left out)
            g = ng++;
            memcpy(gvp[g], vp, sizeof vp);
        }
        ent[nn].node = e->node;
        groupOf[nn++] = g;
    }
    RfSaved sv;
    static float s_saved[8][32];
    for (int g = 0; g < ng; g++) {
        // this view's nodes alone in the list while drawn, each with its camera mirrored
        Entry* h0 = 0;
        for (int k = nn - 1; k >= 0; k--)
            if (groupOf[k] == g) { ent[k].next = h0; h0 = &ent[k]; }
        if (!h0) continue;
        for (int k = 0; k < nn; k++)
            if (groupOf[k] == g) OcMirrorCamera(ent[k].node, zs, s_saved[k]);
        g_ocBg.tex = g_ocBg.slotTex[g];
        g_ocBg.rt = g_ocBg.slotRt[g];
        *head = h0;
        ReflBegin(d, sv, g_ocBg.rt, g_ocBg.ds, g_ocBg.w, g_ocBg.h);
        g_ocMir.on = 1;
        Refl_SkyPass2(ri, list, flag);           // (pass 2, as the camera's)
        void** vt = *(void***)ri;
        ((RfRiIntFn)vt[0x110 / 4])(ri, 0);       // (pass 1, as the level draw calls it after its surfaces)
        ((RfRiIntFn)vt[0x4C / 4])(ri, 0);
        ((RfSkyFn)VA(RF_FUNC_SKY))(list, ri, 1, flag);
        g_ocMir.on = 0;
        ReflEnd(d, sv);
        *head = first;
        for (int k = 0; k < nn; k++)
            if (groupOf[k] == g) OcMirrorCameraBack(ent[k].node, s_saved[k]);
        memcpy(g_ocBg.slotVp[g], gvp[g], sizeof gvp[g]);   // (the view, unmirrored: the seas' points into it)
        g_ocBg.slotFrame[g] = g_frameNo ? g_frameNo : 1;
    }
    *head = first;
    for (int g = ng; g < OC_BG_SLOTS; g++) g_ocBg.slotFrame[g] = 0;
    g_ocBg.tex = g_ocBg.slotTex[0];
    g_ocBg.rt = g_ocBg.slotRt[0];
    if (ng) g_ocBg.frame = g_frameNo ? g_frameNo : 1;
}

// The sea drawn by ours with the game's matrices of its draw (the environment map pass: its
// constants are the ones ours reads).
static bool OcDrawGrid(IDirect3DDevice9* d, OcRect& rc) {
    float eye[4], oeye[4], ow[12];
    d->GetVertexShaderConstantF(6, eye, 1);
    d->GetVertexShaderConstantF(7, oeye, 1);
    d->GetVertexShaderConstantF(24, ow, 3);
    // the object's matrix inverted (world -> object)
    const float a = ow[0], b = ow[1], c = ow[2], e = ow[4], f = ow[5], g = ow[6], h = ow[8], i = ow[9], j = ow[10];
    const float det = a * (f * j - g * i) - b * (e * j - g * h) + c * (e * i - f * h);
    if (fabsf(det) < 1e-12f) return false;
    const float id = 1 / det;
    float m[3][3] = {{(f * j - g * i) * id, (c * i - b * j) * id, (b * g - c * f) * id},
                     {(g * h - e * j) * id, (a * j - c * h) * id, (c * e - a * g) * id},
                     {(e * i - f * h) * id, (b * h - a * i) * id, (a * f - b * e) * id}};
    const float t[3] = {ow[3], ow[7], ow[11]};
    float wo[12];
    for (int r = 0; r < 3; r++) {
        wo[r * 4] = m[r][0]; wo[r * 4 + 1] = m[r][1]; wo[r * 4 + 2] = m[r][2];
        wo[r * 4 + 3] = -(m[r][0] * t[0] + m[r][1] * t[1] + m[r][2] * t[2]);
    }
    const float scale = sqrtf(a * a + e * e + h * h);            // (the object's x axis in the world)
    // the plane's height in the world (its rectangle's middle), the eye above it
    const float cx = (rc.x0 + rc.x1) / 2, cy = (rc.y0 + rc.y1) / 2;
    const float planeZ = ow[8] * cx + ow[9] * cy + ow[10] * rc.z + ow[11];
    const float above = eye[2] - planeZ;
    const OcSeaName& sea = OC_NAMES[g_ocSea - 1];
    if (rc.sky < 0) {                            // (once: the world's sea or a sky box's, its units per metre)
        const float ext = std::max(rc.x1 - rc.x0, rc.y1 - rc.y0) * scale;
        rc.sky = sea.where == 2 || (sea.where == 0 && ext < 8000.0f);
        rc.upm = rc.sky ? std::max(above, 0.5f) / 20.0f : 52.5f;   // (a sky box: as if 20 m above the water)
        RLog("ocean: %ls: %s sea (%.0f x %.0f units), %.2f units per metre", sea.name, rc.sky ? "a sky box's" : "the world's",
             rc.x1 - rc.x0, rc.y1 - rc.y0, rc.upm);
    }
    const bool world = !rc.sky;
    const float upm = rc.upm;
    const float amp = (world ? 0.45f : 1.0f) * sea.amp;
    const float skyFade = world ? sea.worldFade : sea.skyFade;   // (where the waves fade out: m)
    // within a circle (its mesh read: OcFoot): as far as its rim's top is seen from the eye (the eye's
    // height over it in the object's units, the rim's over its middle), level at its middle's height
    const bool circle = sea.circle && rc.circR > 0;
    float circR = 0;
    if (circle) {
        const float H = oeye[2] - rc.z, dz = rc.circZ - rc.z;
        circR = H > 1e-3f ? std::min(rc.circR * H / std::max(H - dz, H * 0.05f), rc.circR * 20) : rc.circR;
        g_ocCircleFrame = g_frameNo ? g_frameNo : 1;
        if (world && !Refl_Drawing()) { g_ocWorldSeaZ = planeZ; g_ocWorldUpm = upm; }
    }
    const float S0 = OC_S0, S1 = OC_S1;
    // the sky's light (its cubemap's)
    OcSky sky = {{0.1f, 0.1f, 0.12f}, {0.05f, 0.05f, 0.06f}, {0, 0, 0}, {0, 0, 1}, 0, {0, 0, 0}};
    IDirect3DBaseTexture9* env = 0;
    d->GetTexture(3, &env);
    if (env) {
        auto it = g_ocSkies.find(env);
        if (it == g_ocSkies.end()) {
            OcSky s = sky;
            if (env->GetType() == D3DRTYPE_CUBETEXTURE) s = OcReadSky((IDirect3DCubeTexture9*)env);
            it = g_ocSkies.insert({env, s}).first;
        }
        sky = it->second;
        env->Release();
    }
    // in a sky box its moon or sun (the light drawn there: the cubemap's own may stand elsewhere; the
    // cubemap turned around the vertical to it, its own moon reflected under the one drawn)
    float turn[2] = {1, 0};
    if (!world) {
        const float* best = 0;
        float bd = 8000.0f * 8000.0f;
        for (const auto& l : OcSkyLights()) {
            const float dx = l.p[0] - eye[0], dy = l.p[1] - eye[1], dz = l.p[2] - eye[2], dd = dx * dx + dy * dy + dz * dz;
            if (dd > 1.0f && dd < bd) { bd = dd; best = l.p; }
        }
        if (best) {
            float v[3] = {best[0] - eye[0], best[1] - eye[1], best[2] - eye[2]};
            const float h = sqrtf(v[0] * v[0] + v[1] * v[1]), el = 0.03f;
            if (h > 1e-3f && v[2] < h * tanf(el)) v[2] = h * tanf(el);   // (on the horizon: a little above it, its glitter seen)
            const float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (sky.hasLight) {
                const float a = atan2f(sky.dir[1], sky.dir[0]) - atan2f(v[1], v[0]);
                turn[0] = cosf(a);
                turn[1] = sinf(a);
            }
            for (int k = 0; k < 3; k++) sky.dir[k] = v[k] / l;
            if (!sky.hasLight)
                for (int k = 0; k < 3; k++) sky.light[k] = std::min(sky.hz[k] * 4.0f, 1.0f);
            sky.hasLight = 1;
        }
    }
    const float skyGain = 1.6f * sea.bright;
    float hz[3], amb[3], lc[3];
    const float lumH = (sky.hz[0] * 0.3f + sky.hz[1] * 0.55f + sky.hz[2] * 0.15f) * skyGain;
    const float ag = std::max(1.0f, 0.12f / std::max(lumH, 1e-4f));   // (a dark sky's horizon brought up to the least the water is lit by)
    float hzSky[3];                                                    // (the horizon as it is: the haze's colour, the reflection's least)
    for (int k = 0; k < 3; k++) {
        hzSky[k] = sky.hz[k] * 1.6f;
        hz[k] = hzSky[k] * ag;                                             // (brought up: the water's light)
        amb[k] = (hz[k] * 0.9f + sky.sky[k] * 1.6f * ag * 0.1f) * sea.bright;
        lc[k] = sky.light[k] * 1.6f;
    }
    // the glitter's colour: the light's brightness in its halo's colour, a little of its white middle
    float lg[3];
    {
        const float lumHalo = std::max(sky.halo[0] * 0.3f + sky.halo[1] * 0.55f + sky.halo[2] * 0.15f, 1e-4f);
        const float lumL = lc[0] * 0.3f + lc[1] * 0.55f + lc[2] * 0.15f;
        for (int k = 0; k < 3; k++) {
            const float tinted = sky.halo[0] + sky.halo[1] + sky.halo[2] > 0 ? sky.halo[k] / lumHalo * lumL : lc[k];
            lg[k] = tinted * 0.7f + lc[k] * 0.3f;
        }
    }
    // the light on the water's body and its foam: the light's brightness in the sky's own colour (the
    // sun's or moon's middle white in the cubemap: the water lit by it as the sky around it is)
    float lb[3];
    {
        const float lumHz = std::max(hz[0] * 0.3f + hz[1] * 0.55f + hz[2] * 0.15f, 1e-4f);
        const float lumL = lc[0] * 0.3f + lc[1] * 0.55f + lc[2] * 0.15f;
        for (int k = 0; k < 3; k++) lb[k] = hz[k] / lumHz * lumL * 0.6f * sea.bright;
    }
    const float wind[2] = {cosf(0.35f), sinf(0.35f)};   // (the waves' own: their wind)
    // the waves turned to run square to the light (the waves tilt most along their wind: a wind at a
    // slant to the view skewed the glitter's path aside, one towards the light made it a thin line;
    // square to it, the path straight below the light and wide)
    float wturn[2] = {1, 0};
    if (sky.hasLight && (sky.dir[0] != 0 || sky.dir[1] != 0)) {
        const float a = atan2f(sky.dir[1], sky.dir[0]) + 1.5707963f - 0.35f;
        wturn[0] = cosf(a);
        wturn[1] = sinf(a);
    }
    // (the planar reflection: only where the game drew the sea with the reflections' own shader,
    // their constants set for it)
    const bool planar = world && g_curPS && g_rfShaders.count(g_curPS) && fabsf(eye[2] - g_rf.eyeZ) < 1.0f && !Refl_Drawing();
    // the mirrored sky box (drawn this frame before the level's surfaces), for a sea within a circle
    // only (Lighthouse's: its sky box's backdrop; the other seas keep their cubemap): a sky box's sea's
    // height kept for it (and its view checked); read by the seas where they are on the screen
    if (sea.circle && !Refl_Drawing()) {
        g_ocBg.want = g_frameNo ? g_frameNo : 1;
        if (!world) {
            // (a sea within a circle: its rim, raised, is the horizon seen (what lies lower behind it
            // hidden); mirrored halfway up to its top (at its middle's height: what the rim hides
            // mirrored too, the reflection under the horizon seen; at its top: the mountains' feet
            // cut away), below the eye)
            float mz = planeZ;
            if (circle && rc.circZ > rc.z) {
                const float rimZ = ow[8] * cx + ow[9] * cy + ow[10] * rc.circZ + ow[11];
                mz = std::min(planeZ + 0.5f * (rimZ - planeZ), planeZ + 0.8f * (eye[2] - planeZ));
                mz = std::max(mz, planeZ);
            }
            OcMirrorSea(d, ow, mz);
        }
    }
    // (this frame's, drawn at Ocean_Site; a frame or more may pass with none: the last kept, the sky
    // box's sea's points into it as it was drawn)
    const DWORD fr = g_frameNo ? g_frameNo : 1;
    const bool mirOn = sea.circle && g_ocBg.tex && g_ocBg.frame && fr - g_ocBg.frame <= 8 && g_ocMir.check > 0 && !Refl_Drawing();
    // (the sky box's sea: its world's points into the image, no inverse taken; the world's sea
    // (drawn after Ocean_Site: the frame's own image): its clip space as the image's)
    float mr[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1};   // (the columns x, y, w)
    const float mrw = !world ? 1.0f : 0.0f;
    IDirect3DTexture9* mirTex = g_ocBg.slotTex[0];
    const float* V = g_ocBg.slotVp[0];
    if (mirOn && !world) {
        // (this draw's view: the sea's place out of its projection (c8 - c11 = its place x the view);
        // the slot drawn with the nearest)
        const float W[16] = {ow[0], ow[4], ow[8], 0, ow[1], ow[5], ow[9], 0, ow[2], ow[6], ow[10], 0, ow[3], ow[7], ow[11], 1};
        float Wi[16], C[16], cc[16], vpSea[16];
        d->GetVertexShaderConstantF(8, cc, 4);
        for (int jj = 0; jj < 4; jj++)
            for (int kk = 0; kk < 4; kk++) C[kk * 4 + jj] = cc[jj * 4 + kk];
        if (OcInv4(W, Wi)) {
            OcMul4(Wi, C, vpSea);
            float best = 1e30f;
            int bi = -1;
            for (int k = 0; k < OC_BG_SLOTS; k++) {
                if (!g_ocBg.slotFrame[k] || fr - g_ocBg.slotFrame[k] > 8) continue;
                float err = 0, mag = 0;
                for (int q = 0; q < 16; q++) {
                    err = std::max(err, fabsf(vpSea[q] - g_ocBg.slotVp[k][q]));
                    mag = std::max(mag, fabsf(vpSea[q]));
                }
                err /= std::max(mag, 1e-6f);
                if (err < best) { best = err; bi = k; }
            }
            if (bi >= 0) { mirTex = g_ocBg.slotTex[bi]; V = g_ocBg.slotVp[bi]; }
        }
    }
    if (mirOn && !world) {
        for (int k = 0; k < 4; k++) {
            mr[k] = V[k * 4 + 0];
            mr[4 + k] = V[k * 4 + 1];
            mr[8 + k] = V[k * 4 + 3];
        }
    }
    const float vc[OC_VNC * 4] = {
        wo[0], wo[1], wo[2], wo[3], wo[4], wo[5], wo[6], wo[7], wo[8], wo[9], wo[10], wo[11],
        rc.x0, rc.x1, rc.y0, rc.y1,
        rc.z, upm / std::max(scale, 1e-6f), upm, std::max(rc.x1 - rc.x0, rc.y1 - rc.y0) * (skyFade > 0 ? 0.2f : 0.08f),
        1 / S0, 1 / S1, g_oc.dispFmt != D3DFMT_UNKNOWN ? amp : 0.0f, 0,
        skyFade > 0 ? skyFade : 600.0f, skyFade > 0 ? 1 / (skyFade * 2) : 1 / 600.0f,
        skyFade > 0 ? skyFade * 0.5f : 60.0f, skyFade > 0 ? 1 / skyFade : 1 / 80.0f,
        OC_N / S0, OC_N / S1, wturn[0], wturn[1],
        circle ? (rc.x0 + rc.x1) * 0.5f : 0.0f, circle ? (rc.y0 + rc.y1) * 0.5f : 0.0f, circle ? 1.0f : 0.0f, circR,
        mr[0], mr[1], mr[2], mr[3], mr[4], mr[5], mr[6], mr[7], mr[8], mr[9], mr[10], mr[11],
        mrw, 0, 0, 0,
    };
    const float Hs = 4.0f * 1.0f * amp;          // (the sea's rms height x 4)
    const float pc[OC_PNC * 4] = {
        sky.dir[0], sky.dir[1], sky.dir[2], 0.25f,
        lg[0], lg[1], lg[2], sky.hasLight ? 2.2f : 0.0f,
        hzSky[0], hzSky[1], hzSky[2], 0.02f,
        amb[0], amb[1], amb[2], 0.6f,
        sea.tint[0], sea.tint[1], sea.tint[2], 0.5f,
        1 / upm, 1 / std::max(Hs, 0.05f), 0.008f, 0.0000035f,
        1.4f, 0.8f * sea.foam, 0.04f * sea.foam, 0.12f,
        sea.bright, skyGain, g_ocOpacity, planar ? 1.0f : 0.0f,
        wind[0], wind[1], 0.03f, 450.0f,
        S0, 0.0002f, turn[0], turn[1],
        wturn[0], wturn[1], (float)fmod(g_oc.t, 256.0) * 0.5625f, 0,   // (the lace drifting with the waves: 144 m a loop, whole tiles of both)
        lb[0], lb[1], lb[2], 0,
        skyFade > 0 && circle ? 1 / (std::max(rc.x1 - rc.x0, rc.y1 - rc.y0) * 0.05f) : 0.0f, 0, 0, 0,
        mirOn ? 1.0f : 0.0f, 0.012f, 0.5f / std::max(g_ocBg.w, 1u), 0.5f / std::max(g_ocBg.h, 1u),
    };
    OcSaved s;
    OcSave(d, s);
    d->SetVertexShaderConstantF(OC_VC, vc, OC_VNC);
    d->SetPixelShaderConstantF(OC_PC, pc, OC_PNC);
    d->SetVertexShader(g_oc.vs);
    o_SetPS(d, g_oc.ps);
    d->SetVertexDeclaration(g_oc.decl);
    d->SetStreamSource(0, g_oc.vb, 0, 8);
    d->SetIndices(g_oc.ib);
    OcSampler(d, OC_PS_S0, g_oc.slope[0], true);
    OcSampler(d, OC_PS_S1, g_oc.slope[1], true);
    OcSampler(d, OC_PS_LACE, g_oc.lace, true);
    OcSampler(d, OC_VS_S0, g_oc.dispFmt != D3DFMT_UNKNOWN ? g_oc.disp[0] : 0, false);
    OcSampler(d, OC_VS_S1, g_oc.dispFmt != D3DFMT_UNKNOWN ? g_oc.disp[1] : 0, false);
    o_SetTexture(d, OC_PS_BG, mirOn ? mirTex : 0);
    d->SetSamplerState(OC_PS_BG, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(OC_PS_BG, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    d->SetSamplerState(OC_PS_BG, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(OC_PS_BG, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(OC_PS_BG, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(OC_PS_BG, D3DSAMP_SRGBTEXTURE, FALSE);
    // (blended by its opacity; the frame's alpha, the game's glow mask, cleared: nothing under the sea
    // glowing through it. No depth written, as the game's sea: its rings drawn far to near, and the
    // foam and wakes drawn on it later not cut by its crests)
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    if (g_oc.alphaOff) {
        d->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
        d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
        d->SetRenderState(D3DRS_SRCBLENDALPHA, D3DBLEND_ZERO);
        d->SetRenderState(D3DRS_DESTBLENDALPHA, D3DBLEND_ZERO);
        d->SetRenderState(D3DRS_BLENDOPALPHA, D3DBLENDOP_ADD);
    }
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    const UINT verts = (OC_SEGS + 1) * OC_RINGS, tris = OC_SEGS * (OC_RINGS - 1) * 2;
    const HRESULT hr = o_DrawIndexedPrimitive(d, D3DPT_TRIANGLELIST, 0, 0, verts, 0, tris);
    OcRestore(d, s);
    return SUCCEEDED(hr);
}

// glow_fix.inc H_CreatePS: a pixel shader reading a cubemap at s3 (the game's environment map pass;
// its variants the reflections do not read too: Lighthouse's world sea's)
static void Ocean_OnCreatePS(void* p, const DWORD* f) {
    bool cube = false;
    if (f && (f[0] >> 16) == 0xFFFF && ((f[0] >> 8) & 0xFF) >= 2) {
        int at = 1;
        for (int guard = 0; guard < 8192; guard++) {
            const DWORD tok = f[at], op = tok & 0xFFFF;
            if (tok == 0x0000FFFF) break;
            if (op == 0xFFFE) { at += 1 + ((tok >> 16) & 0x7FFF); continue; }   // (a comment)
            const DWORD len = (tok >> 24) & 0xF;
            if (op == 31 && len >= 2) {                                      // dcl_cube s3
                const DWORD r = f[at + 2];
                if ((((r >> 28) & 7) | ((r >> 8) & 0x18)) == 10 && (r & 0x7FF) == 3 && ((f[at + 1] >> 27) & 0xF) == 3) cube = true;
            }
            at += 1 + len;
        }
    }
    if (cube) g_ocCubePS.insert(p);
    else g_ocCubePS.erase(p);
}

// the drawn mesh of the sea's material (its own: the material's may be a world's sea and a sky box's)
static OcMatState* OcMeshState(IDirect3DDevice9* d, INT base, UINT minIdx, UINT nv) {
    IDirect3DVertexBuffer9* vb = 0;
    UINT off = 0, stride = 0;
    if (FAILED(d->GetStreamSource(0, &vb, &off, &stride)) || !vb) return 0;
    vb->Release();                               // (its address only)
    const UINT64 draw = (UINT64)(UINT)base << 40 | (UINT64)minIdx << 20 | nv;
    auto it = g_ocMats.find({g_ocMatPtr, {(void*)vb, draw}});
    if (it == g_ocMats.end()) it = g_ocMats.insert({{g_ocMatPtr, {(void*)vb, draw}}, OcMatState{-1, 0, 0, 0, 0, nv, 0}}).first;
    OcMatState& st = it->second;
    if (st.call != g_ocCall) {                   // (its first draw in this material draw)
        st.call = g_ocCall;
        st.skipped = st.drawn = st.env = 0;
        g_ocTouched.push_back(&st);
    }
    return &st;
}

// glow_fix.inc H_DrawIndexedPrimitive: a draw of the sea's material. Its environment map pass:
// the sea drawn by ours in its place (true: the game's draw left out); its base pass: left out once
// ours has drawn this mesh's sea.
static bool Ocean_Draw(IDirect3DDevice9* d, D3DPRIMITIVETYPE t, INT base, UINT minIdx, UINT nv, UINT si, UINT pc) {
    // (the reflections' views: the game's sea, as drawn there (its environment map pass maybe not ours
    // to read), this mesh's choice left as it is)
    if (g_ocMir.on && g_ocSea) return true;      // (the mirrored sky box: its sea left out)
    if (!g_ocSea || g_internal || !g_ocMatPtr || !g_ocCall || Refl_Drawing()) return false;
    OcMatState* st = OcMeshState(d, base, minIdx, nv);
    if (!st) return false;
    // (the environment map pass: the reflections' shader; for a sea within a circle (Lighthouse's
    // world sea: a variant the reflections do not patch) a shader reading a cubemap at s3 too)
    if (!g_curPS || (!g_rfShaders.count(g_curPS) && !(OC_NAMES[g_ocSea - 1].circle && g_ocCubePS.count(g_curPS)))) {
        // (a mesh with no environment map pass, over a sea of ours within a circle: left out while that
        // is drawn)
        // (Lighthouse's darker square by the lantern, seen from high up; at the sea's own level (the
        // beach) the game's, with its waves on the shore, kept)
        const bool high = g_ocWorldUpm > 0 && g_ocEyeFrame && g_frameNo - g_ocEyeFrame <= 2 &&
                          g_ocEyeZ - g_ocWorldSeaZ > 10.0f * g_ocWorldUpm;
        if (st->noEnv && OC_NAMES[g_ocSea - 1].under && high && g_ocCircleFrame && g_frameNo - g_ocCircleFrame <= 2) {
            st->skipped = st->drawn = 1;
            static int s_logged;
            if (!s_logged++) RLog("ocean: %ls: left out over the sea of ours (first time)", OC_NAMES[g_ocSea - 1].name);
            return true;
        }
        if (st->ours != 1) return false;         // (its base pass: left out while ours draws its environment map pass)
        st->skipped = 1;
        return true;
    }
    st->env = 1;
    OcRect* rc = OcEnsure(d) ? OcBounds(d, base, minIdx, nv) : 0;
    if (!rc) { st->ours = 0; return false; }
    OcTakeFrame(d);
    if (!g_oc.ready) return false;               // (the waves' first step not taken yet: the game's sea meanwhile)
    if (!rc->footTried && OC_NAMES[g_ocSea - 1].circle) OcFoot(d, *rc, t, base, minIdx, nv, si, pc);   // (its circle)
    if (!OcDrawGrid(d, *rc)) { st->ours = 0; return false; }
    st->ours = 1;
    st->drawn = 1;
    return true;
}

// ---------------------------------------------------------------------------- the caustics
// glow_fix.inc H_SetTexture: the game's caustics texture (known by its first level) swapped for ours.

static int OcIsCaustic(IDirect3DTexture9* t) {
    D3DSURFACE_DESC dd;
    if (FAILED(t->GetLevelDesc(0, &dd)) || dd.Width != 128 || dd.Height != 128 || dd.Format != D3DFMT_DXT1 ||
        dd.Pool == D3DPOOL_DEFAULT)
        return 0;
    D3DLOCKED_RECT lr;
    if (FAILED(t->LockRect(0, &lr, 0, D3DLOCK_READONLY))) return 0;
    DWORD crc = 0xFFFFFFFF;
    for (int row = 0; row < 32; row++) {        // (32 rows of 32 blocks)
        const BYTE* p = (const BYTE*)lr.pBits + row * lr.Pitch;
        for (int i = 0; i < 256; i++) {
            crc ^= p[i];
            for (int k = 0; k < 8; k++) crc = crc >> 1 ^ (0xEDB88320 & (0 - (crc & 1)));
        }
    }
    t->UnlockRect(0);
    return (crc ^ 0xFFFFFFFF) == OC_CAUSTIC_CRC;
}

static IDirect3DBaseTexture9* Ocean_MapTex(IDirect3DDevice9* d, IDirect3DBaseTexture9* t) {
    if (!t || !g_cfg.ocean || !g_ocSeaLevel || g_oc.dev != d || !g_oc.ps) return t;
    auto it = g_ocTexSeen.find(t);
    if (it == g_ocTexSeen.end() || g_frameNo - it->second.frame > 600) {   // (looked at again now and then: a texture made again in its place)
        if (g_ocTexSeen.size() > 4096) g_ocTexSeen.clear();
        const int c = t->GetType() == D3DRTYPE_TEXTURE && OcIsCaustic((IDirect3DTexture9*)t);
        it = g_ocTexSeen.insert_or_assign(t, OcTexSeen{c, g_frameNo}).first;
        if (c && !g_oc.caustic) {
            g_internal = true;
            if (FAILED(d->CreateTexture(OC_N, OC_N, OC_LEVELS, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_oc.caustic, 0)))
                g_oc.caustic = 0;
            g_internal = false;
            if (g_oc.caustic) {
                g_ocWantCaustic = 1;
                RLog("ocean: the caustics' texture found, animated");
            }
        }
    }
    if (!it->second.caustic || !g_oc.caustic) return t;
    g_ocUsed = (LONG)GetTickCount();
    g_ocFrozen = Shot_Active() || GameIsPaused();
    if (g_ocReady.seq != g_oc.causSeq && !g_ocReady.caustic.empty()) {
        EnterCriticalSection(&g_ocLock);
        g_oc.causSeq = g_ocReady.seq;
        OcUpload(g_oc.caustic, g_ocReady.caustic, 1);
        LeaveCriticalSection(&g_ocLock);
    }
    return g_oc.caustic;
}

static void ApplyOceanHooks() {
    for (int k = 0; k < 3; k++) {
        const DWORD va = OC_VT + OC_SLOTS[k].off;
        const DWORD slot = *(DWORD*)VA(va);
        if (slot != VA(OC_SLOTS[k].func)) {
            RLog("ocean: material slot +%lXh of the render interface not the game's own, the sea there kept", (unsigned long)OC_SLOTS[k].off);
            continue;
        }
        o_OcMat[k] = (OcMatFn)slot;
        const DWORD ours = (DWORD)OC_HOOKS[k];
        WriteMem(VA(va), &ours, 4);
    }
}
