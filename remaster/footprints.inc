// ------------------------------------------------------------------------------------------------
// footprints.inc - footprints in sand, gravel, mud, snow and grass ([Effects] Footprints, the
// REMASTER tab's GRAPHICS page), seen for FT_LIFE seconds.
//
// The game has footprints of its own (EPawn.ProcessFootPrint at every step: a decal where the
// ground's material says bLeaveFootStep and the level's FootStepSurfaceToSubTexLink has its
// surface type), but no level gives them (no table, no texture): none are ever made. Ours:
//   - a step: a foot planted, watched after every level tick for the players' pawns (co-op: both
//     agents) and the NPCs nearest them within FT_FAR (FT_PAWNS in all; Displace has over 20
//     NPCs), their bones posed now (the pose kept from the last frame drawn can be an old one: the
//     feet held in it, moving along with the pawn, never planted): its toe bone, lifted (moving
//     fast or raised), slows down to nearly still, on the ground (the game's own footstep calls,
//     EPawn.CurrentFoot, miss steps in a sprint); printed once the foot lies flat (FT_PLACE_LIE),
//     one print a step (FT_SAME);
//   - which ground: the last step's, as the game found it (EPawn.LastMaterial: Core ESurfaceType,
//     the step's sound and noise go by it): sand, gravel, mud, snow, grass (FtSurface) a print;
//     any other ground the boots' residue (below), or (Footprints 2, ON WITH HEAT) only a warm
//     one, seen in thermal vision; in water (a fountain, a pool, a puddle: FtInWater) none at all;
//     the pawn walking (PHYS_Walking) on a floor not steeper than FT_MIN_UP, the toe close above it;
//   - where: the planted foot: its toe and ankle bones (EPawn ToeRightBoneName / ToeLeftBoneName,
//     "B R Foot" / "B L Foot", Actor.GetBoneCoords); the print along the foot (ankle to toe), its
//     tip just before the toe, flat on the floor Sam walks on (Pawn.Floor: its normal, through the
//     bottom of his collision) or the sole where the ground as drawn stands higher. (No trace:
//     Actor.Trace is a numbered native, which ProcessEvent doesn't run.)
//   - drawn after the level's surfaces, actors and projectors in every view of the camera's
//     (FT_SITE_NORMAL, FT_SITE_THERMAL: the game's own depth there), with the camera's own
//     matrices (its scene node +0Ch WorldToCamera, +8Ch CameraToScreen), pressed into the ground
//     as drawn: the scene's depth read (FtDrawDent: the game's multisampled depth resolved as
//     dof.inc does, or the depth of field's own INTZ) and its colour so far copied; every pixel of
//     the ground in a print's box (its world point from the depth, the print's plane FT_BOX_DOWN
//     below to FT_BOX_UP above, facing as it does: FT_FACING) shows a boot's sole pressed FT_DENT
//     deep (FtTexture: its heel and tread, the alpha how deep): the ground seen at the print's
//     floor (the eye's ray goes on below the surface), its stones pressed smoother (FT_FLAT), its
//     walls lit and shaded by a light from above (FT_LIGHT, FT_AMBIENT: the normal tilted by the
//     sole's slope) and shining (FT_SPEC), its floor darker (FT_AO).
//   - residue (FtStep): off footprint ground the boots leave what they carry, less at each step
//     (FT_DIRT_DECAY, FT_WET_DECAY): soil (the last footprint ground's: FT_SOIL, the ground
//     darkened to its hue, patchy) or water, out of a pool, a fountain, a puddle (FtInWater: the
//     ground darker, a sharp shine); water before soil.
//     Fading out over the last FT_FADE seconds and with distance (FT_NEAR - FT_FAR). In thermal
//     vision only the sole's warmth left on the ground: a fresh print a little hotter than the
//     ground (FT_HEAT: brightened, as the vision's palette shows heat; fresh, a little hotter
//     still: FT_HEAT_FRESH), cooled to it in FT_HEAT_TIME seconds. Where the depth can't be read
//     (MSAA on without a way to resolve it): the same look on the print's plane (FT_FLAT: no
//     ground looked for under it; a quad FT_PLANE_LIFT above it, drawn with the depth test);
//     without those shaders flat prints (FtDrawFlat), the ground darkened (FT_DARK). The game's
//     time: held in the screenshot mode and the pause menu; a game loaded (the level's time set
//     back): none kept.
// Nothing of the game's is changed: it is only read (co-op stays in step).
// ------------------------------------------------------------------------------------------------

static const int   FT_MAX = 256;             // prints kept (the oldest given up first)
static const int   FT_PAWNS = 12;            // pawns watched: the players first, then the NPCs nearest them
static const int   FT_NPCS = 64;             // NPCs within FT_FAR weighed (the nearest watched)
static const float FT_LIFE = 12.0f;          // seconds a print is seen
static const float FT_FADE = 5.0f;           // its last seconds: fading out
static const float FT_LEN = 22.0f;           // a print's size: Sam's boot (units: 52.5 a metre; the ankle 12.5 behind the toe bone)
static const float FT_WIDE = 9.0f;
static const float FT_FLAT_LEN = 11.0f;      // the ankle this far from the toe bone along the ground: the foot flat
static const float FT_TOE_FRONT = 5.5f;      // its tip in front of the toe bone (the ball of the foot: the toes before it)
static const float FT_TOE_SOLE = 4.0f;       // the toe bone above the ground under it (its sole)
static const float FT_FLOOR_GAP = 2.0f;      // the collision's bottom above the floor (a walking pawn hovers over it)
static const float FT_PLANT_SPEED = 25.0f;   // a foot planted: its toe slower than this (units a second) or than 0.6 of the pawn's speed
static const float FT_LIFT_SPEED = 60.0f;    // ... lifted again: faster than this and the pawn ...
static const float FT_LIFT_UP = 3.0f;        // ... or raised this much (above its lowest since it was planted)
static const float FT_REPLANT = 0.3f;        // planted again sooner (seconds): the same step (a sprint's foot rolling off)
static const float FT_PLACE_LIE = 7.0f;      // printed once the planted foot lies this flat (ankle to toe along the
                                             // ground; on its toes, its heel up: its direction not sure, even reversed)
static const float FT_PLACE_WAIT = 0.6f;     // ... within this long of being planted (seconds), else none
static const float FT_SETTLE = 0.2f;         // its print follows the foot settling only this long (seconds) ...
static const float FT_SETTLE_DIST = 5.0f;    // ... and this near: then it stays (a crouched walk's planted foot slides on)
static const float FT_LIFT = 0.25f;          // flat prints: this far above the ground ...
static const float FT_PLANE_LIFT = 4.0f;     // ... prints on their plane (no depth): drawn this far above it, showing the
                                             // ground below (their look read from the scene): not lost in its bumps
static const float FT_DEPTH_BIAS = -0.00003f;    // ... and their depth this much nearer (the depth test: not lost in
static const float FT_SLOPE_BIAS = -2.0f;        // the ground's bumps), without moving them off where the foot was
static const float FT_TOE_MAX = 6.0f;        // the toe at most this high above the floor: on it
static const float FT_MIN_UP = 0.6f;         // the ground's normal at least this upward
static const float FT_LEVEL = 0.985f;        // ... more upward than this: level ground (the collision's bottom on it)
static const float FT_SAME = 12.0f;          // a step with the toe closer than this to the foot's last print's: none
                                             // (the same step: a sprint's back foot rolling off its toes, its
                                             // heel ahead, once planted it again, reversed)
static const float FT_NEAR = 1200.0f;        // seen fully up to (units), gone at FT_FAR
static const float FT_FAR = 2600.0f;
static const float FT_DENT = 1.6f;           // pressed in: the sole's deepest (units)
static const float FT_BOX_UP = 3.5f;         // the ground this far above the print's plane takes it (not a boot on it) ...
static const float FT_BOX_DOWN = 9.0f;       // ... and this far below
static const float FT_FACING = 0.8f;         // ... and only facing up as the print does (cos): not a ledge's side below it
static const float FT_AO = 0.45f;            // the print's floor darkened by this (all of the sole, its shallow parts too)
static const float FT_SPEC = 0.35f;          // its walls' (and pressed floor's) shine: strength ...
static const float FT_SPEC_POW = 20.0f;      // ... and tightness (Blinn-Phong, FT_LIGHT)
static const float FT_FLAT = 0.55f;          // ... smoothed (the stones pressed flat) by this
static const float FT_AMBIENT = 0.4f;        // the light on its walls: this much from all around, the rest from FT_LIGHT
static const float FT_LIGHT[3] = {-0.45f, 0.30f, 0.84f};   // (world, from above: the walls' light and shade)
static const float FT_HEAT = 1.4f;           // thermal vision: a fresh print this much hotter (the ground brightened) ...
static const float FT_HEAT_MAX = 0.42f;      // ... its colour at most this bright
static const float FT_HEAT_TIME = 8.0f;      // ... cooling to the ground's own in this many seconds (evenly)
static const float FT_HEAT_FRESH = 0.12f;    // ... fresh, at most this much brighter still (gone as it cools)
static const float FT_HEAT_FLAT = 0.8f;      // ... (flat prints: lightened by this)
static const float FT_DARK = 0.7f;           // the ground under the print's middle: at most this much darker
// Residue: off footprint ground, the boots leave what they carry, less at each step: soil (sand,
// gravel, mud, snow: the last footprint ground's) and water (out of a pool, a fountain, a puddle)
static const float FT_DIRT_DECAY = 0.65f;    // soil: each step this much of the last one's (about 5 steps)
static const float FT_WET_DECAY = 0.75f;     // water: each step this much of the last one's (about 8 steps)
static const float FT_RESIDUE_MIN = 0.1f;    // less left on the boots: none
static const float FT_DIRT = 0.85f;          // soil: at most this much of the ground covered
static const float FT_WET_DARK = 0.45f;      // water: the ground darkened this much (wet, its colour deeper) ...
static const float FT_WET_SPEC_POW = 60.0f;  // ... its shine sharp (water) ...
static const float FT_WET_SHEEN = 0.5f;      // ... and glossier at a grazing angle
static const float FT_WET_FLAT = 0.35f;      // flat prints (no depth): residue darkening this much of FT_DARK (water) ...
static const float FT_DIRT_FLAT = 0.8f;      // ... (soil)
// the soil's colour (sRGB, its hue: the ground under it darkened to it): sand, gravel, mud, snow (lightened),
// earth (grass)
static const float FT_SOIL[5][3] = {{0.56f, 0.45f, 0.30f}, {0.45f, 0.40f, 0.34f}, {0.36f, 0.25f, 0.15f},
                                    {0.88f, 0.90f, 0.94f}, {0.33f, 0.25f, 0.16f}};
static int FtSoil(int s) { return s == 19 ? 0 : s == 18 ? 1 : s == 22 ? 2 : s == 4 ? 4 : 3; }
static const float FT_DIRT_DARK = 0.45f;     // soil on the ground: it darkened to this (wet earth), lighter crumbs in it

// Core ESurfaceType: 3 SnowPowder, 4 Grass, 12 Snow, 18 Gravel, 19 Sand, 22 Mud
static bool FtSurface(int s) { return s == 3 || s == 4 || s == 12 || s == 18 || s == 19 || s == 22; }
static const char* FtSurfaceName(int s) {
    switch (s) { case 3: return "powder snow"; case 12: return "snow"; case 18: return "gravel"; case 19: return "sand";
                 case 22: return "mud"; case 4: return "grass"; case 11: return "water puddle"; case 16: return "water"; default: return "other"; }
}

struct FtPrint {
    float c[3], f[3], r[3];   // its middle, forward (heel to toe), right: on the ground
    float born;               // g_ft.time when made
    int left;                 // a left foot (its texture mirrored)
    int mark;                 // seen on the ground (footprint ground, residue); else only warm in thermal vision
    int style;                // 0 pressed in, 1 soil left, 2 water left
    float strength;           // residue: how much (1 the first step off)
    int soil;                 // ... soil: FT_SOIL's
};

struct FtFoot { float toe[3], ankle[3], n[3], floorZ; };

struct FtFootState { int hasPrev, planted, print, kind; float prev[3], lowZ, flat, at, placedAt; };

static struct {
    FtPrint print[FT_MAX];
    int next, count;
    float time;               // the game's seconds (level ticks, not while paused)
    void* level;
    float levelTime;          // its LevelInfo.TimeSeconds at the last tick (a game loaded: set back)
    struct {
        void* pawn;
        int seen;
        float last[2][3];     // each foot's last print's tip
        int hasLast[2];
        FtFootState foot[2];
        float dirt, wet;      // on its boots: soil (FT_SOIL[soil]), water (1: just stepped off)
        int soil;
    } pawn[FT_PAWNS];
    // the device's
    IDirect3DDevice9* dev;
    IDirect3DTexture9* tex;
    IDirect3DVertexShader9* vs;
    IDirect3DPixelShader9* ps;
    IDirect3DStateBlock9* sb;
    // pressed into the ground (the scene's depth read)
    IDirect3DVertexShader9* vsDent;
    IDirect3DPixelShader9* psDent;
    IDirect3DVertexShader9* vsFlat;   // ... on the print's plane (the depth not read)
    IDirect3DPixelShader9* psFlat;
    IDirect3DTexture9* z;     // INTZ: the game's multisampled depth resolved
    IDirect3DTexture9* copy;  // the scene's colour so far (the ground under the prints)
    IDirect3DSurface9* copySurf;
    UINT zW, zH, copyW, copyH;
    D3DFORMAT copyFmt;
    int how;                  // the last frame's way to the depth (FT_DEPTH_*), logged when it changes
    int failed;
    int logged;               // surfaces logged this level (bit per surface type)
} g_ft;

// ---------------------------------------------------------------------------- steps

// The ground of a pawn's last step (EPawn.LastMaterial: Core ESurfaceType): footprint ground.
static int FtStepSurface(void* pawn) {
    static int s_last = -2;
    if (s_last == -2) {
        s_last = BhPropOffset(pawn, L"LastMaterial", L"ByteProperty");
        if (s_last < 0) RLog("footprints: EPawn.LastMaterial not found, none made");
    }
    if (s_last < 0) return -1;
    const int surf = *((BYTE*)pawn + s_last);
    if (surf < 32 && !(g_ft.logged & (1u << surf))) {
        g_ft.logged |= 1u << surf;
        RLog("footprints: a step on surface %d (%s)%s", surf, FtSurfaceName(surf), FtSurface(surf) ? ": prints" : "");
    }
    return surf;
}

// A pawn in water (Core ESurfaceType 11 WaterPuddle, 16 MediumWater stepped on; its PhysicsVolume a
// water volume, or an EVolume of liquid: a fountain, a pool): no print at all, not even a warm one.
static bool FtInWater(void* pawn, int surf) {
    if (surf == 11 || surf == 16) return true;
    static int s_offVol = -2;
    void* vol = ReadObjectProp(pawn, L"PhysicsVolume", &s_offVol);
    if (!vol || !ObjPtrOk(vol)) return false;
    struct VolCls { void* cls; int wOff, lOff; DWORD wMask, lMask; };   // (each volume class: its flags)
    static VolCls s_cls[32];
    static int s_n;
    void* cls = *(void**)((BYTE*)vol + 0x24);
    VolCls* c = 0;
    for (int i = 0; i < s_n && !c; i++)
        if (s_cls[i].cls == cls) c = &s_cls[i];
    if (!c) {
        static VolCls s_spare;
        c = s_n < 32 ? &s_cls[s_n++] : &s_spare;
        c->cls = cls;
        void* w = FindProperty(vol, L"bWaterVolume", L"BoolProperty");
        void* l = FindProperty(vol, L"bLiquid", L"BoolProperty");
        c->wOff = w ? *(unsigned short*)((BYTE*)w + 68) : -1;
        c->wMask = w ? *(DWORD*)((BYTE*)w + 84) : 0;
        c->lOff = l ? *(unsigned short*)((BYTE*)l + 68) : -1;
        c->lMask = l ? *(DWORD*)((BYTE*)l + 84) : 0;
    }
    return (c->wOff > 0 && (*(DWORD*)((BYTE*)vol + c->wOff) & c->wMask)) ||
           (c->lOff > 0 && (*(DWORD*)((BYTE*)vol + c->lOff) & c->lMask));
}

// A pawn's foot: its toe and ankle bones (EPawn ToeRightBoneName / ToeLeftBoneName, "B R Foot" /
// "B L Foot"), posed now (the toe's read posing the skeleton, at most once a frame; the ankle's the
// same pose); the floor Sam walks on (Pawn.Floor: its normal; through the bottom of
// his collision, Location - CollisionHeight) under the toe. 0: not read, Sam not walking or the
// floor too steep.
static int FtReadFoot(void* pawn, int right, FtFoot& ft) {
    static int s_toeR = -2, s_toeL = -2, s_floor = -2, s_height = -2, s_phys = -2, s_footR, s_footL;
    if (s_toeR == -2) {
        s_toeR = BhPropOffset(pawn, L"ToeRightBoneName", L"NameProperty");
        s_toeL = BhPropOffset(pawn, L"ToeLeftBoneName", L"NameProperty");
        s_floor = BhPropOffset(pawn, L"Floor", L"StructProperty");
        s_height = BhPropOffset(pawn, L"CollisionHeight", L"FloatProperty");
        s_phys = BhPropOffset(pawn, L"Physics", L"ByteProperty");
        s_footR = FpNameIndex(L"B R Foot");
        s_footL = FpNameIndex(L"B L Foot");
        if (s_toeR < 0 || s_toeL < 0 || s_floor < 0 || s_height < 0 || s_phys < 0 || s_footR <= 0 || s_footL <= 0)
            RLog("footprints: EPawn's foot bones / Floor not found (%d %d %d %d %d, %d %d), none made", s_toeR, s_toeL,
                 s_floor, s_height, s_phys, s_footR, s_footL);
    }
    if (s_toeR < 0 || s_toeL < 0 || s_floor < 0 || s_height < 0 || s_phys < 0 || s_footR <= 0 || s_footL <= 0 ||
        !FpBoneInit(pawn))
        return 0;
    if (*((BYTE*)pawn + s_phys) != 1) return 0;   // (PHYS_Walking)
    const float* floor = (const float*)((BYTE*)pawn + s_floor);
    const float nl = sqrtf(floor[0] * floor[0] + floor[1] * floor[1] + floor[2] * floor[2]);
    if (nl < 0.5f) { ft.n[0] = ft.n[1] = 0; ft.n[2] = 1; }
    else for (int k = 0; k < 3; k++) ft.n[k] = floor[k] / nl;
    if (ft.n[2] < FT_MIN_UP) return 0;
    const int toe = *(int*)((BYTE*)pawn + (right ? s_toeR : s_toeL));
    FpCoords t, a;
    float loc[3];
    if (!toe || !FpBone(pawn, toe, t, 1) || !FpBone(pawn, right ? s_footR : s_footL, a, 0) || !BhLocation(pawn, loc))
        return 0;
    memcpy(ft.toe, t.o, 12);
    memcpy(ft.ankle, a.o, 12);
    const float base = loc[2] - *(const float*)((BYTE*)pawn + s_height);
    ft.floorZ = base - (ft.n[0] * (t.o[0] - loc[0]) + ft.n[1] * (t.o[1] - loc[1])) / ft.n[2];
    return 1;
}

// A planted foot's print: along the foot (ankle to toe, on the ground), its tip FT_TOE_FRONT in
// front of the toe bone, at the higher of the floor's plane (FT_FLOOR_GAP below the collision's
// bottom; level ground only) and the sole (the toe's height less FT_TOE_SOLE): the ground as drawn
// (gravel's stones) stands above the collision's. 'redo': that print (its index) placed again, the foot settled lower (its direction kept unless the foot lies
// flatter now: '*flat', the longest ankle to toe on the ground so far); returns the print's index,
// -1: none.
static int FtPlace(int slot, int right, const FtFoot& ft, int redo, float* flat, int mark) {
    const float* n = ft.n;
    float f[3] = {ft.toe[0] - ft.ankle[0], ft.toe[1] - ft.ankle[1], ft.toe[2] - ft.ankle[2]};
    float d = f[0] * n[0] + f[1] * n[1] + f[2] * n[2];
    for (int k = 0; k < 3; k++) f[k] -= n[k] * d;
    float fl = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (redo >= 0 && fl < *flat * 0.8f) return redo;   // (rising on its toes, pushing off: the print stays)
    if (redo >= 0 && fl < *flat) {   // (the foot steeper than before: its direction less sure)
        memcpy(f, g_ft.print[redo].f, 12);
    } else {
        if (fl < 1.0f) return redo;   // (the foot standing on its toes)
        for (float& v : f) v /= fl;
        *flat = fl;
    }
    const float r[3] = {n[1] * f[2] - n[2] * f[1], n[2] * f[0] - n[0] * f[2], n[0] * f[1] - n[1] * f[0]};   // n x f
    // (on a slope the collision's bottom is no floor: the cylinder stands on its uphill edge, its
    // middle above the slope: the sole only)
    float tip[3] = {ft.toe[0], ft.toe[1], ft.n[2] > FT_LEVEL ? ft.floorZ - FT_FLOOR_GAP : -1e9f};
    if (ft.toe[2] - FT_TOE_SOLE > tip[2]) tip[2] = ft.toe[2] - FT_TOE_SOLE;
    // its middle behind the toe as far as the foot lies flat (on its toes: the sole's front only on
    // the ground, not a whole flat foot's length behind the toe)
    const float lie = fminf(fmaxf((redo >= 0 ? *flat : fl) / FT_FLAT_LEN, 0.3f), 1.0f);
    float c[3];
    for (int k = 0; k < 3; k++) c[k] = tip[k] + f[k] * (FT_TOE_FRONT - FT_LEN * 0.5f) * lie;
    auto& p = g_ft.pawn[slot];
    if (redo < 0 && p.hasLast[right]) {
        const float dx = tip[0] - p.last[right][0], dy = tip[1] - p.last[right][1], dz = tip[2] - p.last[right][2];
        if (dx * dx + dy * dy + dz * dz < FT_SAME * FT_SAME) return -1;   // (the same step, or stepping in place)
    }
    memcpy(p.last[right], tip, 12);
    p.hasLast[right] = 1;
    const int i = redo >= 0 ? redo : g_ft.next;
    FtPrint& pr = g_ft.print[i];
    memcpy(pr.c, c, 12);
    memcpy(pr.f, f, 12);
    memcpy(pr.r, r, 12);
    pr.left = !right;
    if (redo < 0) {
        pr.mark = mark;
        pr.born = g_ft.time;
        g_ft.next = (g_ft.next + 1) % FT_MAX;
        if (g_ft.count < FT_MAX) g_ft.count++;
    }
    return i;
}

// How flat a foot lies: its ankle to toe along the ground (FT_FLAT_LEN: flat).
static float FtLie(const FtFoot& ft) {
    float f[3] = {ft.toe[0] - ft.ankle[0], ft.toe[1] - ft.ankle[1], ft.toe[2] - ft.ankle[2]};
    const float d = f[0] * ft.n[0] + f[1] * ft.n[1] + f[2] * ft.n[2];
    for (int k = 0; k < 3; k++) f[k] -= ft.n[k] * d;
    return sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
}

// A step's print (the foot planted, lying flat): footprint ground (st.kind 2) pressed in; elsewhere
// the boots' residue (water before soil), less at each step; else only warm (ON WITH HEAT). -1: none.
static int FtStep(int slot, int right, const FtFoot& ft, FtFootState& st) {
    auto& p = g_ft.pawn[slot];
    int style = 0, mark = 1;
    float str = 1;
    if (st.kind != 2) {
        if (p.wet >= FT_RESIDUE_MIN) { style = 2; str = p.wet; }
        else if (p.dirt >= FT_RESIDUE_MIN) { style = 1; str = p.dirt; }
        else if (g_cfg.footprints >= 2) mark = 0;
        else return -1;
    }
    const int i = FtPlace(slot, right, ft, -1, &st.flat, mark);
    if (i < 0) return i;
    FtPrint& pr = g_ft.print[i];
    pr.style = style;
    pr.strength = str;
    pr.soil = p.soil;
    if (style == 2) p.wet *= FT_WET_DECAY;
    else if (style == 1) p.dirt *= FT_DIRT_DECAY;
    return i;
}

// A foot, each tick: printed when it is planted (lifted before: its toe faster than FT_LIFT_SPEED
// and the pawn, or raised FT_LIFT_UP above its lowest; planted: slower than FT_PLANT_SPEED or 0.6
// of the pawn's speed, at most FT_TOE_MAX above the floor: a crouched walk's planted foot slides
// along), on footprint
// ground, once it lies flat (FT_PLACE_LIE). While it settles lower (a sprint's foot planted still
// coming down) or lies flatter, for FT_SETTLE seconds and within FT_SETTLE_DIST, its print follows
// it (placed where the foot lies flattest, not where it pushes off on its toes); then it stays;
// planted again within FT_REPLANT seconds (a foot rolling off), the same step goes on. 'kind': 2
// footprint ground, 1 any other (warm only), 0 none (water).
static void FtTrackFoot(void* pawn, int slot, int right, float dt, int kind) {
    FtFootState& st = g_ft.pawn[slot].foot[right];
    FtFoot ft;
    if (!FtReadFoot(pawn, right, ft)) {   // (not walking: jumping, climbing; planted again on landing)
        st.hasPrev = st.planted = 0;
        return;
    }
    if (!st.hasPrev || dt <= 0) {
        memcpy(st.prev, ft.toe, 12);
        st.hasPrev = 1;
        return;
    }
    static int s_vel = -2;
    if (s_vel == -2) s_vel = BhPropOffset(pawn, L"Velocity", L"StructProperty");
    const float* v = s_vel >= 0 ? (const float*)((BYTE*)pawn + s_vel) : 0;
    const float ps = v ? sqrtf(v[0] * v[0] + v[1] * v[1]) : 0;
    const float dx = ft.toe[0] - st.prev[0], dy = ft.toe[1] - st.prev[1];
    const float speed = sqrtf(dx * dx + dy * dy) / dt;
    memcpy(st.prev, ft.toe, 12);
    if (st.planted) {
        if ((speed > FT_LIFT_SPEED && speed > ps) || ft.toe[2] > st.lowZ + FT_LIFT_UP) {
            st.planted = 0;
        } else if (st.print < 0) {   // (not printed yet: once it lies flat)
            if (st.kind && g_ft.time - st.at < FT_PLACE_WAIT && FtLie(ft) >= FT_PLACE_LIE) {
                st.print = FtStep(slot, right, ft, st);
                st.placedAt = g_ft.time;
                if (st.print < 0) st.kind = 0;   // (the same step: not tried again)
            }
        } else if (g_ft.time - st.placedAt < FT_SETTLE &&
                   (ft.toe[2] < st.lowZ - 0.1f || FtLie(ft) > st.flat + 0.5f)) {   // (lower, or lying flatter)
            if (ft.toe[2] < st.lowZ) st.lowZ = ft.toe[2];
            const float* tip = g_ft.pawn[slot].last[right];
            const float ex = ft.toe[0] - tip[0], ey = ft.toe[1] - tip[1];
            if (ex * ex + ey * ey < FT_SETTLE_DIST * FT_SETTLE_DIST) FtPlace(slot, right, ft, st.print, &st.flat, 0);
        }
    } else if (ft.toe[2] - ft.floorZ <= FT_TOE_MAX && (speed < FT_PLANT_SPEED || speed < ps * 0.6f)) {
        st.planted = 1;
        if (st.at > 0 && g_ft.time - st.at < FT_REPLANT) {   // (the same step)
            if (ft.toe[2] < st.lowZ) st.lowZ = ft.toe[2];
            return;
        }
        st.at = g_ft.time;
        st.lowZ = ft.toe[2];
        st.flat = 0;
        // footprint ground: a print (ON WITH HEAT: warm too); any other ground: the boots' residue, or
        // only warm; water: none. Printed now if the foot lies flat, else once it does (above)
        st.kind = kind;
        st.print = -1;
        if (st.kind && FtLie(ft) >= FT_PLACE_LIE) {
            st.print = FtStep(slot, right, ft, st);
            st.placedAt = g_ft.time;
            if (st.print < 0) st.kind = 0;
        }
    }
}

// A controller of a player's (EPlayerController; co-op: ECoopPlayerController), by its class (kept).
static int FtPlayerCtrl(void* ctrl) {
    static void* s_cls[64];
    static char s_is[64];
    static int s_n;
    void* cls = *(void**)((BYTE*)ctrl + 0x24);
    for (int i = 0; i < s_n; i++)
        if (s_cls[i] == cls) return s_is[i];
    const int is = ClassIsA(ctrl, L"EPlayerController");
    if (s_n < 64) { s_cls[s_n] = cls; s_is[s_n] = (char)is; s_n++; }
    return is;
}

// An EPawn (Sam, the NPCs), by its class (kept).
static int FtIsEPawn(void* pawn) {
    static void* s_cls[128];
    static char s_is[128];
    static int s_n;
    void* cls = *(void**)((BYTE*)pawn + 0x24);
    for (int i = 0; i < s_n; i++)
        if (s_cls[i] == cls) return s_is[i];
    const int is = ClassIsA(pawn, L"EPawn");
    if (s_n < 128) { s_cls[s_n] = cls; s_is[s_n] = (char)is; s_n++; }
    return is;
}

// No prints: the list emptied from its start (the next print its first: the prints drawn are the
// first g_ft.count; left where it was, the next ones went past them and were drawn only once as
// many more had been made: two steps late, a stride behind Sam), no step under way.
static void FtClear() {
    g_ft.count = g_ft.next = 0;
    memset(g_ft.pawn, 0, sizeof g_ft.pawn);
}

// After every level tick (gameplay.inc LevelTick_C): the pawns' steps (the players', the NPCs').
static void Footprints_OnLevelTick(void* level, float dt) {
    if (!g_cfg.footprints || !level) { if (g_ft.count) FtClear(); return; }
    if (level != g_ft.level) {   // (another level: its own)
        g_ft.level = level;
        g_ft.logged = 0;
        FtClear();
    }
    if (!GameIsPaused() && dt > 0 && dt < 1.0f) g_ft.time += dt;
    static int s_offList = -2, s_offNext = -2, s_offPawn = -2;
    void* info = LevelInfoOf(level);
    // a game loaded (a quick load: the same level, its time set back, or jumped ahead): none kept
    static void* s_infoCls;
    static int s_offTime = -1;
    if (info && *(void**)((BYTE*)info + 0x24) != s_infoCls) {
        s_infoCls = *(void**)((BYTE*)info + 0x24);
        s_offTime = BhPropOffset(info, L"TimeSeconds", L"FloatProperty");
    }
    if (info && s_offTime >= 0) {
        const float now = *(const float*)((BYTE*)info + s_offTime);
        if (now < g_ft.levelTime - 0.01f || now > g_ft.levelTime + 2.0f) FtClear();
        g_ft.levelTime = now;
    }
    void* ctrl = info ? ReadObjectProp(info, L"ControllerList", &s_offList) : 0;
    int found = 0;
    // the players' pawns, then the NPCs nearest them
    void* seen[FT_PAWNS] = {};
    float plLoc[4][3];
    int nPl = 0;
    struct { void* pawn; float d2; } npc[FT_NPCS];
    int nNpc = 0;
    for (int pass = 0; pass < 2; pass++) {
        void* c = ctrl;
        for (int k = 0; c && k < 512 && (pass ? nNpc < FT_NPCS : found < FT_PAWNS); k++) {
            if (ObjPtrOk(c) && (FtPlayerCtrl(c) ? 1 : 0) == (pass == 0 ? 1 : 0)) {
                void* pawn = ReadObjectProp(c, L"Pawn", &s_offPawn);
                float loc[3];
                if (pawn && ObjPtrOk(pawn) && FpLive(pawn) && FtIsEPawn(pawn) && BhLocation(pawn, loc)) {
                    if (pass == 0) {
                        if (nPl < 4) memcpy(plLoc[nPl++], loc, 12);
                        seen[found++] = pawn;
                    } else {
                        float d2 = FT_FAR * FT_FAR;   // (to the nearest player)
                        for (int j = 0; j < nPl; j++) {
                            const float dx = loc[0] - plLoc[j][0], dy = loc[1] - plLoc[j][1], dz = loc[2] - plLoc[j][2];
                            d2 = std::min(d2, dx * dx + dy * dy + dz * dz);
                        }
                        if (d2 < FT_FAR * FT_FAR) npc[nNpc++] = {pawn, d2};
                    }
                }
            }
            void* next = ReadObjectProp(c, L"nextController", &s_offNext);
            if (!next || next == c) break;
            c = next;
        }
    }
    while (found < FT_PAWNS && nNpc > 0) {   // (the nearest NPCs)
        int best = 0;
        for (int j = 1; j < nNpc; j++)
            if (npc[j].d2 < npc[best].d2) best = j;
        seen[found++] = npc[best].pawn;
        npc[best] = npc[--nNpc];
    }
    for (auto& p : g_ft.pawn) p.seen = 0;
    for (int k = 0; k < found; k++) {   // (each pawn its slot: kept while it is seen)
        int s = -1, spare = -1;
        for (int j = 0; j < FT_PAWNS && s < 0; j++)
            if (g_ft.pawn[j].pawn == seen[k]) s = j;
            else if (spare < 0 && !g_ft.pawn[j].pawn) spare = j;
        if (s < 0) {
            for (int j = 0; spare < 0 && j < FT_PAWNS; j++)
                if (!g_ft.pawn[j].seen) spare = j;   // (one not seen this tick: given up)
            if (spare < 0) continue;
            s = spare;
            memset(&g_ft.pawn[s], 0, sizeof g_ft.pawn[s]);
            g_ft.pawn[s].pawn = seen[k];
        }
        g_ft.pawn[s].seen = 1;
        if (GameIsPaused()) continue;
        const int surf = FtStepSurface(seen[k]);   // (-1: not read, as any other ground)
        const int kind = FtInWater(seen[k], surf) ? 0 : FtSurface(surf) ? 2 : 1;
        auto& pw = g_ft.pawn[s];
        if (kind == 0) { pw.wet = 1; pw.dirt = 0; }                          // (in water: wet, washed)
        else if (kind == 2) { pw.dirt = 1; pw.soil = FtSoil(surf); pw.wet = 0; }   // (on soil: its soil)
        FtTrackFoot(seen[k], s, 0, dt, kind);
        FtTrackFoot(seen[k], s, 1, dt, kind);
    }
    for (auto& p : g_ft.pawn)
        if (!p.seen) p.pawn = 0;
}

// The REMASTER tab: Footprints changed.
static void Footprints_Set(int v) {   // (0 off, 1 on, 2 on and warm in thermal vision)
    g_cfg.footprints = v < 0 ? 0 : v > 2 ? 2 : v;
    if (!g_cfg.footprints) FtClear();
}

// ---------------------------------------------------------------------------- drawing

// A boot's print, heel (v 0) to toe (v 1), right foot (the big toe's side at u < 0.5): its alpha,
// how deep it is pressed into the ground. The sole's outline along its length (FT_SOLE: its half
// width, its middle, its depth: the heel and the ball deep, the instep shallow), the tread's bars
// across it, a groove down its middle, a plain rim.
static const int FT_SOLE_N = 11;
static const float FT_SOLE[4][FT_SOLE_N] = {
    {0.00f, 0.03f, 0.10f, 0.26f, 0.36f, 0.48f, 0.60f, 0.72f, 0.84f, 0.93f, 0.985f},   // v
    {0.10f, 0.25f, 0.32f, 0.33f, 0.27f, 0.28f, 0.37f, 0.42f, 0.39f, 0.30f, 0.12f},    // half width
    {0.02f, 0.02f, 0.02f, 0.03f, 0.07f, 0.05f, 0.00f, -0.03f, -0.03f, -0.02f, -0.02f},  // middle
    {0.90f, 1.00f, 1.00f, 0.95f, 0.35f, 0.45f, 0.90f, 1.00f, 1.00f, 0.95f, 0.90f}};   // depth

static float FtSmooth(float e0, float e1, float x) {
    float t = (x - e0) / (e1 - e0);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return t * t * (3 - 2 * t);
}

static float FtSole(int row, float v) {
    const float* kv = FT_SOLE[0];
    if (v <= kv[0]) return FT_SOLE[row][0];
    for (int i = 0; i + 1 < FT_SOLE_N; i++)
        if (v <= kv[i + 1]) {
            const float t = FtSmooth(kv[i], kv[i + 1], v);
            return FT_SOLE[row][i] + (FT_SOLE[row][i + 1] - FT_SOLE[row][i]) * t;
        }
    return FT_SOLE[row][FT_SOLE_N - 1];
}

static float FtPrintAlpha(float u, float v) {
    const float hw = FtSole(1, v), x = fabsf(u - 0.5f - FtSole(2, v));
    const float a = FtSole(3, v) * (1 - FtSmooth(hw - 0.05f, hw, x)) * FtSmooth(0.0f, 0.03f, v) * FtSmooth(0.0f, 0.03f, 1 - v);
    const float bars = 0.5f + 0.5f * cosf(v * 6.2831853f * 12.0f);
    const float lug = bars * FtSmooth(0.0f, 0.05f, x) * (1 - FtSmooth(hw - 0.09f, hw - 0.06f, x));
    return a * (0.66f + 0.34f * lug);
}

static IDirect3DTexture9* FtTexture(IDirect3DDevice9* d) {
    const UINT W = 64, H = 128;
    IDirect3DTexture9* t = 0;
    if (FAILED(d->CreateTexture(W, H, 0, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, 0))) return 0;
    std::vector<float> a(W * H);
    for (UINT y = 0; y < H; y++)
        for (UINT x = 0; x < W; x++) {   // (4 samples a texel)
            float s = 0;
            for (int k = 0; k < 4; k++)
                s += FtPrintAlpha((x + 0.25f + 0.5f * (k & 1)) / W, (y + 0.25f + 0.5f * (k >> 1)) / H);
            a[y * W + x] = s * 0.25f;
        }
    UINT w = W, h = H;
    for (DWORD l = 0; l < t->GetLevelCount(); l++) {
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(t->LockRect(l, &lr, 0, 0))) {
            for (UINT y = 0; y < h; y++) {
                DWORD* row = (DWORD*)((BYTE*)lr.pBits + y * lr.Pitch);
                for (UINT x = 0; x < w; x++) {
                    const int v = (int)(a[y * w + x] * 255.0f + 0.5f);
                    row[x] = (DWORD)(v < 0 ? 0 : v > 255 ? 255 : v) << 24 | 0xFFFFFF;
                }
            }
            t->UnlockRect(l);
        }
        if (w == 1 && h == 1) break;
        const UINT nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;   // (the next level: a box filter)
        std::vector<float> b(nw * nh);
        for (UINT y = 0; y < nh; y++)
            for (UINT x = 0; x < nw; x++) {
                const UINT x0 = x * 2 < w ? x * 2 : w - 1, x1 = x * 2 + 1 < w ? x * 2 + 1 : w - 1;
                const UINT y0 = y * 2 < h ? y * 2 : h - 1, y1 = y * 2 + 1 < h ? y * 2 + 1 : h - 1;
                b[y * nw + x] = 0.25f * (a[y0 * w + x0] + a[y0 * w + x1] + a[y1 * w + x0] + a[y1 * w + x1]);
            }
        a.swap(b);
        w = nw;
        h = nh;
    }
    return t;
}

// c0 - c3: world to screen (its columns), c4.xyz: the eye
static const char* HLSL_FT_VS =
    "float4 c0 : register(c0); float4 c1 : register(c1); float4 c2 : register(c2); float4 c3 : register(c3);\n"
    "struct O { float4 p : POSITION; float2 t : TEXCOORD0; float2 a : TEXCOORD1; };\n"
    "O main(float3 p : POSITION, float2 t : TEXCOORD0, float2 a : TEXCOORD1) {\n"
    "  O o; float4 w = float4(p, 1);\n"
    "  o.p = float4(dot(w, c0), dot(w, c1), dot(w, c2), dot(w, c3));\n"
    "  o.t = t; o.a = a; return o;\n"
    "}\n";

// the ground darkened as much as the print is pressed in, faded by c0.x (FT_DARK): black, blended by
// its alpha (the ground times 1 - k); thermal vision: lightened (its colour a.y: FT_HEAT_MAX, fresh a
// little more; c0.x FT_HEAT_FLAT).
static const char* HLSL_FT_PS =
    "float4 main(float2 t : TEXCOORD0, float2 a : TEXCOORD1) : COLOR0 {\n"
    "  return float4(a.yyy, saturate(tex2D(s0, t).a * a.x * c0.x));\n"
    "}\n";

// Pressed in: a box around each print, drawn over the scene; every pixel of the ground inside it
// (the scene's depth: its world point) shows the ground at the print's floor. The per-print data
// in the texture coordinates: t0 middle + strength (thermal vision: its warmth), t1 right / half
// width + mirror, t2 forward / half length, t3 up + 1 in thermal vision. c0-c3: world to clip columns.
static const char* HLSL_FT_DENT_VS =
    "float4 c0 : register(c0); float4 c1 : register(c1); float4 c2 : register(c2); float4 c3 : register(c3);\n"
    "struct O { float4 p : POSITION; float4 t0 : TEXCOORD0; float4 t1 : TEXCOORD1; float4 t2 : TEXCOORD2;"
    " float4 t3 : TEXCOORD3;\n"
    "#ifdef FT_FLAT\n"
    " float4 t4 : TEXCOORD4;\n"   // (on the print's plane: its world point)
    "#endif\n"
    " };\n"
    "O main(float3 p : POSITION, float4 t0 : TEXCOORD0, float4 t1 : TEXCOORD1, float4 t2 : TEXCOORD2,"
    " float4 t3 : TEXCOORD3) {\n"
    "  O o; float4 w = float4(p, 1);\n"
    "  o.p = float4(dot(w, c0), dot(w, c1), dot(w, c2), dot(w, c3));\n"
    "  o.t0 = t0; o.t1 = t1; o.t2 = t2; o.t3 = t3;\n"
    "#ifdef FT_FLAT\n"
    "  o.t4 = w;\n"
    "#endif\n"
    "  return o;\n"
    "}\n";

// s0 the sole (alpha: how deep), s1 the scene's depth (INTZ), s2 the scene's colour. c0 = 1 / target
// size, viewport x y; c1 = viewport size, FT_DENT, FT_BOX_UP; c12.y = FT_BOX_DOWN; c2-c5 clip to world rows; c6-c9 world
// to clip columns; c10 = FT_LIGHT, FT_AMBIENT; c11 = the eye, FT_AO; c12.x = FT_FLAT, c12.z =
// FT_SPEC, c12.w = FT_SPEC_POW; c13 = 1 / the depth's size (the depth-stencil's: thermal vision
// draws into a smaller target than it), FT_HEAT_MAX; c14 = FT_FACING, FT_DIRT,
// FT_WET_DARK, FT_WET_SPEC_POW; c15-c19 FT_SOIL (sRGB, as the scene), c15.w FT_DIRT_DARK, c16.w FT_WET_SHEEN,
// c17.w FT_PLANE_LIFT.
static const char* HLSL_FT_DENT_PS =
    "sampler2D s2 : register(s2);\n"
    "float4 c2 : register(c2); float4 c3 : register(c3); float4 c4 : register(c4); float4 c5 : register(c5);\n"
    "float4 c6 : register(c6); float4 c7 : register(c7); float4 c8 : register(c8); float4 c9 : register(c9);\n"
    "float4 c10 : register(c10); float4 c11 : register(c11); float4 c12 : register(c12); float4 c13 : register(c13);\n"
    "float4 c14 : register(c14); float4 c15 : register(c15); float4 c16 : register(c16); float4 c17 : register(c17);\n"
    "float4 c18 : register(c18); float4 c19 : register(c19);\n"
    "float Hash(float2 p) { return frac(sin(dot(floor(p), float2(12.9898, 78.233))) * 43758.5453); }\n"
    "float3 World(float2 px, float d) {\n"
    "  float2 nd = float2((px.x - c0.z) / c1.x * 2 - 1, 1 - (px.y - c0.w) / c1.y * 2);\n"
    "  float4 w = nd.x * c2 + nd.y * c3 + d * c4 + c5; return w.xyz / w.w;\n"
    "}\n"
    "float2 Px(float3 w) {\n"
    "  float4 p = float4(w, 1); float4 q = float4(dot(p, c6), dot(p, c7), dot(p, c8), dot(p, c9));\n"
    "  float2 nd = q.xy / max(q.w, 1e-3);\n"
    "  return float2((nd.x * 0.5 + 0.5) * c1.x + c0.z, (0.5 - nd.y * 0.5) * c1.y + c0.w);\n"
    "}\n"
    "float3 Col(float2 px) { return tex2Dlod(s2, float4((px + 0.5) * c0.xy, 0, 0)).rgb; }\n"
    "float3 At(float2 px) { return World(px, tex2Dlod(s1, float4((px + 0.5) * c13.xy, 0, 0)).r); }\n"
    "float4 main(float2 vp : VPOS, float4 t0 : TEXCOORD0, float4 t1 : TEXCOORD1, float4 t2 : TEXCOORD2,"
    " float4 t3 : TEXCOORD3\n"
    "#ifdef FT_FLAT\n"
    "  , float4 t4 : TEXCOORD4\n"
    "#endif\n"
    "  ) : COLOR0 {\n"
    "#ifdef FT_FLAT\n"
    // (the depth not read: the ground taken as the print's plane, drawn with the depth test)
    // (the quad FT_PLANE_LIFT (c17.w) above the ground: its ray on down to the print's plane, the ground
    // there: as the ground's own drawn, no print in the air nor z-fighting with the ground's bumps)
    "  float3 P = t4.xyz, ve = normalize(P - c11.xyz); P += ve * (c17.w / max(-dot(ve, t3.xyz), 0.1));\n"
    "  float3 q = P - t0.xyz;\n"
    "  float lx = dot(q, t1.xyz), ly = dot(q, t2.xyz);\n"
    "  clip(1 - abs(lx)); clip(1 - abs(ly));\n"
    "#else\n"
    "  float d = tex2Dlod(s1, float4((vp + 0.5) * c13.xy, 0, 0)).r;\n"
    "  float3 P = World(vp, d), q = P - t0.xyz;\n"
    "  float lx = dot(q, t1.xyz), ly = dot(q, t2.xyz), lz = dot(q, t3.xyz);\n"
    "  clip(1 - abs(lx)); clip(1 - abs(ly)); clip(c1.w - lz); clip(lz + c12.y);\n"
    "#endif\n"
    "  float2 uv = float2(0.5 + 0.5 * lx * t1.w, 0.5 + 0.5 * ly);\n"
    "  float h = tex2Dlod(s0, float4(uv, 0, 0)).a;\n"
    "  clip(h - 0.004);\n"
    // the ground's own normal (from its depth 2 pixels around, each way the nearer side: not across
    // an edge): only ground facing as the print does takes it (not a ledge's side: stretched down it)
    "#ifndef FT_FLAT\n"
    "  float3 pr = At(vp + float2(2, 0)) - P, pl = P - At(vp - float2(2, 0));\n"
    "  float3 pd = At(vp + float2(0, 2)) - P, pu = P - At(vp - float2(0, 2));\n"
    "  float3 gx = dot(pr, pr) < dot(pl, pl) ? pr : pl, gy = dot(pd, pd) < dot(pu, pu) ? pd : pu;\n"
    "  float3 gn = cross(gx, gy); float gl = length(gn);\n"
    "  clip(gl > 1e-6 ? abs(dot(gn, t3.xyz)) / gl - c14.x : -1);\n"
    "#endif\n"
    // thermal vision (t3.w): the sole's contact only warmer than the ground (t0.w: how warm, cooling),
    // at most t2.w (FT_HEAT_MAX, fresh a little more)
    "  if (t3.w > 0.5 && t3.w < 1.5) { float3 g = Col(vp); return float4(min(g + (g + 0.25) * t0.w * saturate(h * 2.5), max(g, t2.www)), 1); }\n"
    // residue (t3.w 2 soil, 3 water; t0.w how much): on the ground as it is, in the sole's shape
    "  if (t3.w > 1.5) {\n"
    "    float3 g = Col(vp); float m = t0.w * saturate(h * 2.5); float lum = dot(g, float3(0.3, 0.59, 0.11));\n"
    "    if (t3.w < 2.5) {\n"
    // soil (c15-c19: sand, gravel, mud, snow, earth; t2.w which): the ground darkened to its hue (as
    // wet earth), patchy, lighter crumbs in it; snow: the ground lightened
    "      float3 dc = t2.w < 0.5 ? c15.rgb : t2.w < 1.5 ? c16.rgb : t2.w < 2.5 ? c17.rgb : t2.w < 3.5 ? c18.rgb : c19.rgb;\n"
    "      float3 hue = dc / max(dot(dc, float3(0.3, 0.59, 0.11)), 0.05);\n"
    "      float patch = 0.35 + 0.65 * Hash(P.xy * 0.45), crumb = step(0.8, Hash(P.xy * 2.2 + 17));\n"
    "      float3 soil = t2.w > 2.5 && t2.w < 3.5 ? max(g, lum * 1.8 + 0.03) * hue\n"
    "                                            : g * hue * lerp(c15.w, c15.w * 2.2, crumb);\n"
    "      return float4(lerp(g, soil, saturate(m * patch * c14.y * 1.3)), 1);\n"
    "    }\n"
    // water: the ground darker and its colour deeper (wet), in drops at its edges; a sharp shine, glossier
    // at a grazing angle (as bright as the ground is lit)
    "    float3 v = normalize(P - c11.xyz), n = t3.xyz, H = normalize(c10.xyz - v);\n"
    "    float wm = m * lerp(0.55, 1, Hash(P.xy * 1.3));\n"
    "    float sp = pow(saturate(dot(n, H)), c14.w), fr = pow(1 - saturate(-dot(v, n)), 5);\n"
    "    float3 c = g * (1 - c14.z * wm); c = lerp(dot(c, float3(0.3, 0.59, 0.11)).xxx, c, 1 + 0.4 * wm);\n"
    "    c += wm * (sp * (lum * 2 + 0.02) + fr * c16.w * lum);\n"
    "    return float4(max(c, 0), 1);\n"
    "  }\n"
    "  float eu = 1.5 / 64, ev = 1.5 / 128;\n"
    "  float hu = (tex2Dlod(s0, float4(uv + float2(eu, 0), 0, 0)).a - tex2Dlod(s0, float4(uv - float2(eu, 0), 0, 0)).a) / (2 * eu);\n"
    "  float hv = (tex2Dlod(s0, float4(uv + float2(0, ev), 0, 0)).a - tex2Dlod(s0, float4(uv - float2(0, ev), 0, 0)).a) / (2 * ev);\n"
    "  float lr = length(t1.xyz), lf = length(t2.xyz);\n"
    "  float3 rN = t1.xyz / lr, fN = t2.xyz / lf, n = t3.xyz;\n"
    // its floor: -FT_DENT x h; its normal: tilted by the slope (h per world unit along right / forward)
    "  float3 N = normalize(n + c1.z * (hu * 0.5 * t1.w * lr * rN + hv * 0.5 * lf * fN));\n"
    // the eye's ray goes on below the ground to the floor: the ground seen there (parallax)
    "  float3 v = normalize(P - c11.xyz); float vn = max(-dot(v, n), 0.3);\n"
    "  float3 Q = P + (v - n * dot(v, n)) * (c1.z * h / vn);\n"
    "  float2 qp = Px(Q);\n"
    "#ifndef FT_FLAT\n"
    "  float dq = tex2Dlod(s1, float4((qp + 0.5) * c13.xy, 0, 0)).r;\n"
    "  if (abs(dot(World(qp, dq) - Q, n)) > 3) { Q = P; qp = vp; }\n"   // (not the ground there: a boot)
    "#endif\n"
    "  float3 c = Col(qp);\n"
    // pressed flat: the stones' detail smoothed
    "  float3 b = (Col(Px(Q + rN * 0.8)) + Col(Px(Q - rN * 0.8)) + Col(Px(Q + fN * 0.8)) + Col(Px(Q - fN * 0.8))) * 0.25;\n"
    "  c = lerp(c, b, c12.x * h);\n"
    // its walls lit and shaded (as the ground's flat light would light them), its floor darker
    "  float a = c10.w, ln = a + (1 - a) * saturate(dot(N, c10.xyz)), lf0 = a + (1 - a) * saturate(dot(n, c10.xyz));\n"
    "  c *= clamp(ln / max(lf0, 0.05), 0.2, 1.8) * (1 - c11.w * saturate(h * 1.8));\n"
    // shine: the walls' highlights beyond the flat ground's (none added there), a faint one on the
    // pressed floor; as bright as the ground around is lit
    "  float3 H = normalize(c10.xyz - v);\n"
    "  float sf = pow(saturate(dot(n, H)), c12.w);\n"
    "  float sp = max(pow(saturate(dot(N, H)), c12.w) - sf, 0) + 0.15 * h * pow(saturate(dot(n, H)), c12.w * 0.25);\n"
    "  c += c12.z * sp * (dot(Col(vp), float3(0.3, 0.59, 0.11)) * 2 + 0.02);\n"
    "  return float4(lerp(Col(vp), c, t0.w), 1);\n"
    "}\n";

// ... drawn on the print's plane where the depth can't be read (FT_FLAT: the same look, no ground
// found under it: a quad at the foot's place, with the depth test)
static const std::string g_ftFlatVsSrc = std::string("#define FT_FLAT 1\n") + HLSL_FT_DENT_VS;
static const std::string g_ftFlatPsSrc = std::string("#define FT_FLAT 1\n") + HLSL_FT_DENT_PS;

static void FtReleaseTargets() {
    REL(g_ft.copySurf);
    REL(g_ft.copy);
    REL(g_ft.z);
    g_ft.zW = g_ft.zH = g_ft.copyW = g_ft.copyH = 0;
}

// remaster.cpp OnRelease_C: the device reset or released (its default pool's textures given up).
static void Footprints_OnRelease() { FtReleaseTargets(); }

static void FtRelease() {
    FtReleaseTargets();
    REL(g_ft.psDent);
    REL(g_ft.vsDent);
    REL(g_ft.psFlat);
    REL(g_ft.vsFlat);
    REL(g_ft.sb);
    REL(g_ft.ps);
    REL(g_ft.vs);
    REL(g_ft.tex);
    g_ft.dev = 0;
}

static bool FtEnsure(IDirect3DDevice9* d) {
    if (g_ft.dev == d && g_ft.sb) return true;
    if (g_ft.dev != d) { FtRelease(); g_ft.failed = 0; }
    if (g_ft.failed) return false;
    g_ft.dev = d;
    g_internal = true;
    const char* what = 0;
    if (!(g_ft.tex = FtTexture(d))) what = "texture";
    else if (!MakeVS(d, HLSL_FT_VS, &g_ft.vs)) what = "vertex shader";
    else if (!MakePS(d, HLSL_FT_PS, &g_ft.ps)) what = "pixel shader";
    else if (FAILED(d->CreateStateBlock(D3DSBT_ALL, &g_ft.sb))) what = "state block";
    if (!what && (!MakeVS(d, HLSL_FT_DENT_VS, &g_ft.vsDent) || !MakePS(d, HLSL_FT_DENT_PS, &g_ft.psDent))) {
        REL(g_ft.vsDent);
        REL(g_ft.psDent);
        RLog("footprints: the shaders pressing them into the ground not made: flat prints");
    }
    if (!what && g_ft.psDent &&
        (!MakeVS(d, g_ftFlatVsSrc.c_str(), &g_ft.vsFlat) || !MakePS(d, g_ftFlatPsSrc.c_str(), &g_ft.psFlat))) {
        REL(g_ft.vsFlat);
        REL(g_ft.psFlat);
    }
    g_internal = false;
    if (what) {
        RLog("footprints: their %s not made, none drawn", what);
        g_ft.failed = 1;
        FtRelease();
        g_ft.dev = d;
        return false;
    }
    return true;
}

// A 4x4 matrix's inverse (row-major); false: none.
static bool FtInvert(const float* m, float* out) {
    float inv[16];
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
    const double det = (double)m[0] * inv[0] + (double)m[1] * inv[4] + (double)m[2] * inv[8] + (double)m[3] * inv[12];
    if (det == 0 || det != det) return false;
    for (int i = 0; i < 16; i++) out[i] = (float)(inv[i] / det);
    return true;
}

// The ways to the scene's depth: the depth-stencil bound an INTZ texture already (dof.inc's, its
// frames without MSAA: unbound while it is read), or the game's multisampled one resolved into
// ours (dof.inc's way for this device: NvAPI_D3D9_StretchRectEx or RESZ); none (MSAA off and no
// depth of field: the game's depth can't be read): flat prints.
enum { FT_DEPTH_UNSET, FT_DEPTH_NONE, FT_DEPTH_INTZ, FT_DEPTH_NVAPI, FT_DEPTH_RESZ };

static IDirect3DTexture9* FtMakeTex(IDirect3DDevice9* d, UINT w, UINT h, DWORD usage, D3DFORMAT fmt) {
    IDirect3DTexture9* t = 0;
    return SUCCEEDED(d->CreateTexture(w, h, 1, usage, fmt, D3DPOOL_DEFAULT, &t, 0)) ? t : 0;
}

struct FtVis { int i; float a, hot; };   // (hot: thermal vision: its colour at most this bright)

static const GUID FT_IID_TEXTURE9 = {0x85C31227, 0x3DE5, 0x4F00, {0x9B, 0x3A, 0xF1, 0x1A, 0xC3, 0x8C, 0x18, 0xB5}};   // IID_IDirect3DTexture9

// The prints pressed into the ground (HLSL_FT_DENT_*; the depth not read: on their plane, the same look,
// FT_FLAT); false: neither (drawn flat, darkened: FtDrawFlat).
// RESZ only where the driver has a resolve for it: 'ds' multisampled 2x, 4x or 8x, drawn with a
// target 'rt' of its size and its very MSAA, into a texture 'z' of its size. Any other (another
// sample count, another quality) and AMD's driver (amdxn32: its resolve shader picked by the sample
// count, none but for 2, 4, 8) reads through a null pointer: the game crashed.
static bool FtReszOk(IDirect3DSurface9* ds, IDirect3DSurface9* rt, IDirect3DTexture9* z) {
    D3DSURFACE_DESC a = {}, b = {}, c = {};
    if (!ds || !rt || !z || FAILED(ds->GetDesc(&a)) || FAILED(rt->GetDesc(&b)) || FAILED(z->GetLevelDesc(0, &c))) return false;
    const bool ok = (a.MultiSampleType == D3DMULTISAMPLE_2_SAMPLES || a.MultiSampleType == D3DMULTISAMPLE_4_SAMPLES ||
                     a.MultiSampleType == D3DMULTISAMPLE_8_SAMPLES) &&
                    b.MultiSampleType == a.MultiSampleType && b.MultiSampleQuality == a.MultiSampleQuality &&
                    b.Width == a.Width && b.Height == a.Height && c.Width == a.Width && c.Height == a.Height;
    static int s_logged;
    if (!ok && s_logged < 3) {
        s_logged++;
        RLog("footprints: RESZ not used (its depth %ux%u, %d samples, quality %lu; the target %ux%u, %d samples, "
             "quality %lu; into %ux%u)", a.Width, a.Height, (int)a.MultiSampleType, (unsigned long)a.MultiSampleQuality,
             b.Width, b.Height, (int)b.MultiSampleType, (unsigned long)b.MultiSampleQuality, c.Width, c.Height);
    }
    return ok;
}

static DWORD FtFloatBits(float f) { DWORD v; memcpy(&v, &f, 4); return v; }

static bool FtDrawDent(IDirect3DDevice9* d, const float* m, const float* eye, const FtVis* vis, int nvis, int thermal) {
    if (!g_ft.psDent) return false;
    IDirect3DSurface9 *rt = 0, *ds = 0;
    d->GetRenderTarget(0, &rt);
    d->GetDepthStencilSurface(&ds);
    D3DSURFACE_DESC rd = {}, zd = {};
    int how = FT_DEPTH_NONE;
    IDirect3DTexture9* ztex = 0;   // (a reference held)
    if (rt && ds && SUCCEEDED(rt->GetDesc(&rd)) && SUCCEEDED(ds->GetDesc(&zd))) {
        if (zd.Format == DOF_FMT_INTZ) {
            if (o_SetDepthStencilSurface && SUCCEEDED(ds->GetContainer(FT_IID_TEXTURE9, (void**)&ztex)) && ztex) how = FT_DEPTH_INTZ;
        } else if (zd.MultiSampleType != D3DMULTISAMPLE_NONE && rd.MultiSampleType == zd.MultiSampleType) {
            if (!g_dof.resolveChecked) DofChooseResolve(d);
            if (g_dof.resolve != DOF_RESOLVE_NONE) {
                if (g_ft.z && (g_ft.zW != zd.Width || g_ft.zH != zd.Height)) REL(g_ft.z);
                if (!g_ft.z && (g_ft.z = FtMakeTex(d, zd.Width, zd.Height, D3DUSAGE_DEPTHSTENCIL, DOF_FMT_INTZ))) {
                    g_ft.zW = zd.Width;
                    g_ft.zH = zd.Height;
                }
                bool ok = false;
                if (g_ft.z && g_dof.resolve == DOF_RESOLVE_NVAPI) {
                    if (g_nv.reg(ds) == 0) {
                        if (g_nv.reg(g_ft.z) == 0) {
                            ok = g_nv.stretch(d, ds, 0, g_ft.z, 0, D3DTEXF_NONE) == 0;
                            g_nv.unreg(g_ft.z);
                        }
                        g_nv.unreg(ds);
                    }
                    how = FT_DEPTH_NVAPI;
                } else if (g_ft.z && FtReszOk(ds, rt, g_ft.z)) {   // RESZ: a point drawn with the game's depth-stencil bound, ours on stage 0
                    d->SetVertexShader(0);
                    d->SetPixelShader(0);
                    d->SetFVF(D3DFVF_XYZ);
                    d->SetRenderState(D3DRS_ZENABLE, FALSE);
                    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
                    d->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
                    d->SetTexture(0, g_ft.z);
                    const float point[3] = {0.0f, 0.0f, 0.0f};
                    ok = SUCCEEDED(d->DrawPrimitiveUP(D3DPT_POINTLIST, 1, point, sizeof point));
                    d->SetRenderState(D3DRS_POINTSIZE, DOF_RESZ_CODE);
                    d->SetRenderState(D3DRS_POINTSIZE, 0x3F800000);   // (1.0f)
                    d->SetTexture(0, 0);
                    how = FT_DEPTH_RESZ;
                }
                if (ok) { ztex = g_ft.z; ztex->AddRef(); }
                else how = FT_DEPTH_NONE;
            }
        }
    }
    // no depth: drawn on the print's plane with the same look (FT_FLAT), its shaders made
    const bool flat = !ztex && g_ft.psFlat && rt && SUCCEEDED(rt->GetDesc(&rd));
    // the scene's colour so far
    bool copied = false;
    if (ztex || flat) {
        if (g_ft.copy && (g_ft.copyW != rd.Width || g_ft.copyH != rd.Height || g_ft.copyFmt != rd.Format)) {
            REL(g_ft.copySurf);
            REL(g_ft.copy);
        }
        if (!g_ft.copy && (g_ft.copy = FtMakeTex(d, rd.Width, rd.Height, D3DUSAGE_RENDERTARGET, rd.Format))) {
            if (FAILED(g_ft.copy->GetSurfaceLevel(0, &g_ft.copySurf))) REL(g_ft.copy);
            g_ft.copyW = rd.Width;
            g_ft.copyH = rd.Height;
            g_ft.copyFmt = rd.Format;
        }
        copied = g_ft.copySurf && SUCCEEDED(d->StretchRect(rt, 0, g_ft.copySurf, 0, D3DTEXF_NONE));
        if (!copied && ztex) {
            REL(ztex);
            how = FT_DEPTH_NONE;
        }
    }
    if (how != g_ft.how) {
        static const char* const s_how[] = {"", "can't be read (no MSAA and no depth of field, or no way to resolve it): prints on their plane",
                                            "read from the depth of field's", "resolved through NvAPI", "resolved through RESZ"};
        if (g_ft.how == FT_DEPTH_UNSET || how == FT_DEPTH_NONE || g_ft.how == FT_DEPTH_NONE)
            RLog("footprints: the scene's depth %s", s_how[how]);
        g_ft.how = how;
    }
    if (!ztex && !(flat && copied)) { REL(rt); REL(ds); return false; }
    // a box around each print: its corners, its 12 triangles (flat: on its plane, a quad)
    struct V { float p[3], t0[4], t1[4], t2[4], t3[4]; };
    static V s_v[FT_MAX * 36];
    static const int s_quad[6] = {0, 1, 3, 0, 3, 2};
    static const int s_tri[36] = {0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1,
                                  2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3};
    int nv = 0;
    for (int k = 0; k < nvis; k++) {
        const FtPrint& p = g_ft.print[vis[k].i];
        const float hl = FT_LEN * 0.5f, hw = FT_WIDE * 0.5f;
        const float n[3] = {p.f[1] * p.r[2] - p.f[2] * p.r[1], p.f[2] * p.r[0] - p.f[0] * p.r[2],
                            p.f[0] * p.r[1] - p.f[1] * p.r[0]};   // (f x r: up)
        V base;
        for (int j = 0; j < 3; j++) {
            base.t0[j] = p.c[j];
            base.t1[j] = p.r[j] / hw;
            base.t2[j] = p.f[j] / hl;
            base.t3[j] = n[j];
        }
        base.t0[3] = vis[k].a;
        base.t1[3] = p.left ? -1.0f : 1.0f;   // (a left foot: mirrored)
        base.t2[3] = thermal ? vis[k].hot : (float)p.soil;
        base.t3[3] = thermal ? 1.0f : p.style == 1 ? 2.0f : p.style == 2 ? 3.0f : 0.0f;
        V corner[8];
        for (int c = 0; c < 8; c++) {
            const float sx = (c & 1) ? 1.08f : -1.08f, sy = (c & 2) ? 1.04f : -1.04f, sz = (c & 4) ? 1.0f : -1.0f;
            corner[c] = base;
            // (flat: FT_PLANE_LIFT above the ground, wider by as much again each way: the ground under
            // it seen through it, from any but a grazing angle)
            const float ex = flat ? FT_PLANE_LIFT * 2 : 0.0f;
            for (int j = 0; j < 3; j++)
                corner[c].p[j] = p.c[j] + p.r[j] * (hw * sx + ex * (sx > 0 ? 1 : -1)) + p.f[j] * (hl * sy + ex * (sy > 0 ? 1 : -1)) +
                                 n[j] * (flat ? FT_PLANE_LIFT : (sz > 0 ? FT_BOX_UP : FT_BOX_DOWN) * sz);
        }
        if (flat)
            for (int t : s_quad) s_v[nv++] = corner[t];
        else
            for (int t : s_tri) s_v[nv++] = corner[t];
    }
    D3DVIEWPORT9 vp;
    d->GetViewport(&vp);
    float inv[16];
    bool drawn = false;
    if (FtInvert(m, inv)) {
        if (how == FT_DEPTH_INTZ) o_SetDepthStencilSurface(d, 0);   // (read, not bound)
        float col[16];
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 4; j++) col[i * 4 + j] = m[j * 4 + i];
        d->SetVertexShader(flat ? g_ft.vsFlat : g_ft.vsDent);
        d->SetPixelShader(flat ? g_ft.psFlat : g_ft.psDent);
        d->SetVertexShaderConstantF(0, col, 4);
        float c[80] = {};
        c[0] = 1.0f / rd.Width; c[1] = 1.0f / rd.Height; c[2] = (float)vp.X; c[3] = (float)vp.Y;
        c[4] = (float)vp.Width; c[5] = (float)vp.Height; c[6] = FT_DENT; c[7] = FT_BOX_UP;
        memcpy(c + 8, inv, sizeof inv);
        memcpy(c + 24, col, sizeof col);
        const float ll = sqrtf(FT_LIGHT[0] * FT_LIGHT[0] + FT_LIGHT[1] * FT_LIGHT[1] + FT_LIGHT[2] * FT_LIGHT[2]);
        for (int j = 0; j < 3; j++) { c[40 + j] = FT_LIGHT[j] / ll; c[44 + j] = eye[j]; }
        c[43] = FT_AMBIENT;
        c[47] = FT_AO;
        c[48] = FT_FLAT;
        c[49] = FT_BOX_DOWN;
        c[50] = FT_SPEC;
        c[51] = FT_SPEC_POW;
        c[52] = zd.Width ? 1.0f / zd.Width : 0.0f;
        c[53] = zd.Height ? 1.0f / zd.Height : 0.0f;
        c[54] = FT_HEAT_MAX;
        c[56] = FT_FACING;
        c[57] = FT_DIRT;
        c[58] = FT_WET_DARK;
        c[59] = FT_WET_SPEC_POW;
        for (int k = 0; k < 5; k++)
            for (int j = 0; j < 3; j++) c[60 + k * 4 + j] = FT_SOIL[k][j];
        c[63] = FT_DIRT_DARK;
        c[67] = FT_WET_SHEEN;
        c[71] = FT_PLANE_LIFT;
        static UINT s_lw, s_lh;   // (logged once: a target smaller or larger than its depth-stencil)
        if ((rd.Width != zd.Width || rd.Height != zd.Height) && (s_lw != rd.Width || s_lh != rd.Height)) {
            s_lw = rd.Width;
            s_lh = rd.Height;
            RLog("footprints: drawn into a %ux%u target, its depth %ux%u", rd.Width, rd.Height, zd.Width, zd.Height);
        }
        d->SetPixelShaderConstantF(0, c, 20);
        d->SetFVF(D3DFVF_XYZ | D3DFVF_TEX4 | D3DFVF_TEXCOORDSIZE4(0) | D3DFVF_TEXCOORDSIZE4(1) | D3DFVF_TEXCOORDSIZE4(2) |
                  D3DFVF_TEXCOORDSIZE4(3));
        d->SetTexture(0, g_ft.tex);
        d->SetTexture(1, ztex);
        d->SetTexture(2, g_ft.copy);
        for (DWORD st = 0; st < 3; st++) {
            const DWORD f = st == 1 ? D3DTEXF_POINT : D3DTEXF_LINEAR;
            d->SetSamplerState(st, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            d->SetSamplerState(st, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            d->SetSamplerState(st, D3DSAMP_MINFILTER, f);
            d->SetSamplerState(st, D3DSAMP_MAGFILTER, f);
            d->SetSamplerState(st, D3DSAMP_MIPFILTER, st == 0 ? D3DTEXF_LINEAR : D3DTEXF_NONE);
            d->SetSamplerState(st, D3DSAMP_SRGBTEXTURE, FALSE);
        }
        d->SetRenderState(D3DRS_ZENABLE, flat ? D3DZB_TRUE : D3DZB_FALSE);
        d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        if (flat) {   // (on the ground's own depth, a little nearer: not lost in its bumps)
            d->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
            d->SetRenderState(D3DRS_DEPTHBIAS, FtFloatBits(FT_DEPTH_BIAS));
            d->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, FtFloatBits(FT_SLOPE_BIAS));
        }
        d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        d->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        d->SetRenderState(D3DRS_FOGENABLE, FALSE);
        d->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
                                                  D3DCOLORWRITEENABLE_BLUE);   // (the alpha: the glow's mask)
        d->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
        d->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        d->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
        drawn = SUCCEEDED(d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, nv / 3, s_v, sizeof(V)));
        for (DWORD st = 0; st < 3; st++) d->SetTexture(st, 0);
        if (how == FT_DEPTH_INTZ) o_SetDepthStencilSurface(d, ds);
    }
    REL(ztex);
    REL(rt);
    REL(ds);
    return drawn;
}

// Flat prints (the scene's depth not read): the ground under each darkened, drawn where the foot
// was with the depth test, their depth biased a little nearer the eye (FT_DEPTH_BIAS, FT_SLOPE_BIAS:
// pulled nearer the eye instead, they showed off the ground, away from the foot).
static void FtDrawFlat(IDirect3DDevice9* d, const float* m, const float*, const FtVis* vis, int nvis, int thermal) {
    struct V { float p[3], t[2], a[2]; };
    static V s_v[FT_MAX * 6];
    int nv = 0;
    for (int k = 0; k < nvis; k++) {
        const FtPrint& p = g_ft.print[vis[k].i];
        const float hl = FT_LEN * 0.5f, hw = FT_WIDE * 0.5f;
        const float su = p.left ? -1.0f : 1.0f;   // (a left foot: mirrored)
        const float n[3] = {p.f[1] * p.r[2] - p.f[2] * p.r[1], p.f[2] * p.r[0] - p.f[0] * p.r[2],
                            p.f[0] * p.r[1] - p.f[1] * p.r[0]};   // (f x r: up)
        const float cu[4] = {-1, 1, 1, -1}, cv[4] = {-1, -1, 1, 1};
        V q[4];
        for (int c = 0; c < 4; c++) {
            for (int j = 0; j < 3; j++) q[c].p[j] = p.c[j] + p.f[j] * hl * cv[c] + p.r[j] * hw * cu[c] * su + n[j] * FT_LIFT;
            q[c].t[0] = 0.5f + 0.5f * cu[c];
            q[c].t[1] = 0.5f + 0.5f * cv[c];   // (v: the heel 0, the toe 1)
            q[c].a[0] = vis[k].a * (thermal ? 1.0f : p.style == 1 ? FT_DIRT_FLAT : p.style == 2 ? FT_WET_FLAT : 1.0f);
            q[c].a[1] = thermal ? vis[k].hot : 0.0f;
        }
        const int tri[6] = {0, 1, 2, 0, 2, 3};
        for (int t : tri) s_v[nv++] = q[t];
    }
    float col[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) col[i * 4 + j] = m[j * 4 + i];
    d->SetVertexShader(g_ft.vs);
    d->SetPixelShader(g_ft.ps);
    d->SetVertexShaderConstantF(0, col, 4);
    const float k[4] = {thermal ? FT_HEAT_FLAT : FT_DARK, 0, 0, 0};   // (thermal vision: its warmth per print, a.y)
    d->SetPixelShaderConstantF(0, k, 1);
    d->SetFVF(D3DFVF_XYZ | D3DFVF_TEX2);
    d->SetTexture(0, g_ft.tex);
    d->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
    d->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
    d->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    d->SetRenderState(D3DRS_DEPTHBIAS, FtFloatBits(FT_DEPTH_BIAS));
    d->SetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, FtFloatBits(FT_SLOPE_BIAS));
    d->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    d->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    d->SetRenderState(D3DRS_FOGENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN |
                                              D3DCOLORWRITEENABLE_BLUE);   // (the alpha: the glow's mask)
    d->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    d->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    d->DrawPrimitiveUP(D3DPT_TRIANGLELIST, nv / 3, s_v, sizeof(V));
    d->SetTexture(0, 0);
}

extern "C" void __cdecl Footprints_Draw(BYTE* node, BYTE* ri) {
    if (!g_cfg.footprints || g_internal || g_lpPumping || Refl_Drawing() || !node || !ri) return;
    if (((RfCastFn)VA(RF_FUNC_CUBECAST))(*(void**)(node + 0x224))) return;   // (a cubemap being captured)
    BYTE* rdev = *(BYTE**)(ri + 0x1A4);
    IDirect3DDevice9* d = rdev ? *(IDirect3DDevice9**)(rdev + 0x4D3C) : 0;
    if (!d || !FtEnsure(d)) return;   // (made before the first print: its shaders, its texture)
    if (!g_dof.resolveChecked) DofChooseResolve(d);   // (NvAPI loaded before it too)
    if (!g_ft.count) return;
    // world to screen: WorldToCamera x CameraToScreen (row vectors), and the eye
    const float* wc = (const float*)(node + 0x0C);
    const float* cs = (const float*)(node + 0x8C);
    float m[16];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            float s = 0;
            for (int k = 0; k < 4; k++) s += wc[i * 4 + k] * cs[k * 4 + j];
            m[i * 4 + j] = s;
        }
    float eye[3];   // (the rotation's inverse is its transpose)
    for (int k = 0; k < 3; k++) eye[k] = -(wc[12] * wc[k * 4 + 0] + wc[13] * wc[k * 4 + 1] + wc[14] * wc[k * 4 + 2]);
    const int thermal = g_cc.view == CC_VIEW_THERMAL;   // (color_correction.inc Cc_OnView: the view drawn now)
    if (thermal && g_cfg.footprints < 2) return;        // (ON: none warm in thermal vision)
    FtVis vis[FT_MAX];
    int nvis = 0;
    for (int i = 0; i < g_ft.count; i++) {
        const FtPrint& p = g_ft.print[i];
        const float age = g_ft.time - p.born;
        if (age < 0 || age > FT_LIFE || (!thermal && !p.mark)) continue;   // (only warm: thermal vision's)
        const float dx = p.c[0] - eye[0], dy = p.c[1] - eye[1], dz = p.c[2] - eye[2];
        const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        if (dist >= FT_FAR) continue;
        float a = age > FT_LIFE - FT_FADE ? (FT_LIFE - age) / FT_FADE : 1.0f, hot = FT_HEAT_MAX;
        if (thermal) {   // (its warmth, cooling evenly; fresh, a little hotter)
            const float w = age < FT_HEAT_TIME ? 1 - age / FT_HEAT_TIME : 0.0f;
            a = FT_HEAT * w;
            hot = FT_HEAT_MAX + FT_HEAT_FRESH * w;
        }
        if (dist > FT_NEAR) a *= 1 - (dist - FT_NEAR) / (FT_FAR - FT_NEAR);
        if (!thermal && p.style) a *= p.strength;   // (residue: as much as was left)
        if (a <= 0.004f) continue;
        vis[nvis].i = i;
        vis[nvis].a = a;
        vis[nvis].hot = hot;
        nvis++;
    }
    if (!nvis) return;
    g_internal = true;
    g_ft.sb->Capture();
    // pressed into the ground as drawn (only where there is ground: none in the air past an edge);
    // flat where its depth can't be read
    if (!FtDrawDent(d, m, eye, vis, nvis, thermal)) FtDrawFlat(d, m, eye, vis, nvis, thermal);
    g_ft.sb->Apply();
    g_internal = false;
}

// ---------------------------------------------------------------------------- hooks
// Where the prints are drawn: in a camera's view (g_ftCameraVt, reflections.inc), after the level's
// surfaces, its actors and its projectors (the ground pressed in as the frame shows it, Sam's shadow
// on it already). The normal view (night vision too): 0x10AFBEDA, mov dword [esi+4Ch], 2
// (after the projectors, 0x10AFBE82 - 0x10AFBEC8). Thermal vision draws the level in a path of its own
// (0x10AFB577 - 0x10AFB69B: pass mode 3, its surfaces and actors, pass mode 4, its actors again, the
// projectors, the list at +8B8h): 0x10AFB69B, mov dword [ebx+14h], 0. Each site's 7 bytes made a call
// to its thunk (ebp the scene node, esi the render interface), the instruction done there.
static const DWORD FT_SITE_NORMAL = 0x10AFBEDA;
static const BYTE  FT_SITE_NORMAL_BYTES[7] = {0xC7, 0x46, 0x4C, 0x02, 0x00, 0x00, 0x00};
static const DWORD FT_SITE_THERMAL = 0x10AFB69B;
static const BYTE  FT_SITE_THERMAL_BYTES[7] = {0xC7, 0x43, 0x14, 0x00, 0x00, 0x00, 0x00};

extern "C" void __cdecl Footprints_DrawCamera(BYTE* node, BYTE* ri, int thermalSite) {
    if (!g_ftCameraVt || !node || *(DWORD*)node != g_ftCameraVt) return;
    if ((g_cc.view == CC_VIEW_THERMAL) != (thermalSite != 0)) return;   // (each view at its own site only)
    Footprints_Draw(node, ri);
}

extern "C" void FtNormalThunk();
extern "C" void FtThermalThunk();
asm(".text\n"
    ".globl _FtNormalThunk\n"
    "_FtNormalThunk:\n"
    "    pushal\n"
    "    pushl $0\n"
    "    pushl %esi\n"
    "    pushl %ebp\n"
    "    call _Footprints_DrawCamera\n"
    "    addl $12, %esp\n"
    "    popal\n"
    "    movl $2, 0x4c(%esi)\n"   // (the instruction it took the place of)
    "    ret\n"
    ".globl _FtThermalThunk\n"
    "_FtThermalThunk:\n"
    "    pushal\n"
    "    pushl $1\n"
    "    pushl %esi\n"
    "    pushl %ebp\n"
    "    call _Footprints_DrawCamera\n"
    "    addl $12, %esp\n"
    "    popal\n"
    "    movl $0, 0x14(%ebx)\n"   // (the instruction it took the place of)
    "    ret\n");

// The shaders compiled ahead (their first print would wait for them: a long stall).
static DWORD WINAPI FtShaderWarm(void*) {
    HlslCode(HLSL_FT_VS, false);
    HlslCode(HLSL_FT_PS, true);
    HlslCode(HLSL_FT_DENT_VS, false);
    HlslCode(HLSL_FT_DENT_PS, true);
    HlslCode(g_ftFlatVsSrc.c_str(), false);
    HlslCode(g_ftFlatPsSrc.c_str(), true);
    return 0;
}

static void ApplyFootprintsHooks() {
    if (Check(FT_SITE_NORMAL, FT_SITE_NORMAL_BYTES, sizeof FT_SITE_NORMAL_BYTES)) {
        BYTE b[7] = {0xE8, 0, 0, 0, 0, 0x90, 0x90};
        *(DWORD*)(b + 1) = (DWORD)FtNormalThunk - (VA(FT_SITE_NORMAL) + 5);
        WriteMem(VA(FT_SITE_NORMAL), b, sizeof b);
    } else {
        RLog("footprints: the level draw not matching (none drawn)");
    }
    if (Check(FT_SITE_THERMAL, FT_SITE_THERMAL_BYTES, sizeof FT_SITE_THERMAL_BYTES)) {
        BYTE b[7] = {0xE8, 0, 0, 0, 0, 0x90, 0x90};
        *(DWORD*)(b + 1) = (DWORD)FtThermalThunk - (VA(FT_SITE_THERMAL) + 5);
        WriteMem(VA(FT_SITE_THERMAL), b, sizeof b);
    } else {
        RLog("footprints: thermal vision's level draw not matching (none in thermal vision)");
    }
    if (HANDLE t = CreateThread(0, 0, FtShaderWarm, 0, 0, 0)) CloseHandle(t);
}
