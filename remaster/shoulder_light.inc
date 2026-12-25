// Reactive shoulder light ([Gameplay] EnableReactiveShoulderLight), as in Double Agent v1.
// Sam's radio light on the shoulder is an SCX_glow_material of his skin (Sam_R_Glow,
// Sam_B_RGlow, Sam_D_Glow_Radio, SamC_Glow_Radio and the mission variants). Its Hue /
// Saturation / Brightness are set every tick from the player's state:
//   default - hidden and not identified: the material's own values
//   orange  - visible: pawn visibility (+264h, the stealth meter value) above one of the
//             GameInfo thresholds VisBarely / VisPartially / VisMostly / VisFullyThreshold
//             ([Gameplay] ShoulderLightVisibleLevel 1-4)
//   red     - detected in this level: mission statistics STAT_PlayerIdentified (7, TIMES
//             IDENTIFIED AS INTRUDER), STAT_AlarmTriggered (8, ALARMS TRIGGERED) or
//             STAT_EnemyKnockedDeadFound (6, BODIES FOUND) above 0
//             (Core.Object.eMMStatAction). The statistics only grow within a level, so red stays
//             until the level ends; they come back with a loaded save, so a load (LOADGAME /
//             QUICKLOAD) shows the loaded game's state.
// Unreal colours: Hue 0-255 (0 red, ~20 orange, ~40 yellow), Saturation 0 = full colour .. 255 = white.
// Off on I AM A SPLINTER CELL (hardcore.inc g_hcSplinter): the light keeps its own colour there.
//
// SamC (SamC_Glow_Radio) draws the goggle lenses and the shoulder light with one glow material,
// so its colour cannot be changed there. The glow is the base texture (SamC_D) times the material
// colour: the texels the shoulder light quad samples (UV 0.636-0.667 x 0.278-0.293, nothing else
// of the glow uses them) are recoloured in the Direct3D texture instead. The texture is the one
// bound for the draw that follows the glow colour of SamC_Glow_Radio (0x10CB42A2 / 0x10CB4325,
// FGetHSV with the material in ebx).

static const int   SL_MM_STATS        = 0x88;         // EMissionManager: TArray of 8-byte stat events
static const int   SL_STAT_IDENTIFIED = 7;          // STAT_PlayerIdentified
static const int   SL_STAT_ALARM      = 8;          // STAT_AlarmTriggered
static const int   SL_STAT_BODY_FOUND = 6;          // STAT_EnemyKnockedDeadFound
static const int   SL_PAWN_VISIBILITY = 0x264;        // float, the stealth meter value
static const int   SL_PC_MISSION_MGR  = 0x5C0;        // EPlayerController: EMissionManager

enum { SL_DEFAULT, SL_YELLOW, SL_RED };
enum { SL_MAX_MATS = 32 };

struct SlMat {
    BYTE* obj;
    wchar_t name[48];
    BYTE orig[3];        // hue, saturation, brightness as loaded
};

static SlMat g_slMats[SL_MAX_MATS];
static int   g_slMatN;
static void* g_slLevelInfo;      // level the material list and the red latch belong to
static void* g_slPawn;
static int   g_slRed;
static int   g_slLoadPending;    // LOADGAME / QUICKLOAD issued: start over when it is done
static int   g_slState = -1;
static int   g_slHueOff = -2, g_slSatOff = -2, g_slBriOff = -2;
static int   g_slOffGame = -2;
static DWORD* g_slObjArr;        // GObjObjects: TArray {Data, Num, Max}; Data moves when it grows

// GObjObjects is found from any live object: UObject::Index (+4) indexes it.
static int SlFindObjects(void* known) {
    if (g_slObjArr) return 1;
    if (!known || !ObjPtrOk(known)) return 0;
    int idx = *(int*)((BYTE*)known + 4);
    if (idx <= 0 || idx > 0x200000) return 0;
    BYTE* base = (BYTE*)GetModuleHandleA(NULL);
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (int s = 0; s < nt->FileHeader.NumberOfSections; s++, sec++) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_WRITE)) continue;
        DWORD* p = (DWORD*)(base + sec->VirtualAddress);
        DWORD* e = (DWORD*)(base + sec->VirtualAddress + sec->Misc.VirtualSize) - 3;
        for (; p < e; p++) {
            DWORD data = p[0];
            int num = (int)p[1], max = (int)p[2];
            if (!data || (data & 3) || num <= idx || num > 0x200000 || max < num) continue;
            DWORD* slot = (DWORD*)data + idx;
            if (!ObjPtrOk(slot) || *slot != (DWORD)known) continue;
            g_slObjArr = p;
            return 1;
        }
    }
    RLog("light: GObjObjects not found (pawn index %d)", idx);
    return 0;
}

// Skins whose shoulder light has a material of its own. SamC_Glow_Radio also draws the goggle
// lights: that suit is recoloured through its texture (below).
static BYTE* g_slSamC;           // SamC_Glow_Radio of the current level (texture recolour)

static int SlIsRadioGlow(const wchar_t* n) {
    if (wcsncmp(n, L"Sam", 3) != 0 || !wcscmp(n, L"SamC_Glow_Radio")) return 0;
    return wcsstr(n, L"RGlow") || wcsstr(n, L"R_Glow") || wcsstr(n, L"Glow_Radio");
}

// Any offset (FindProperty skips fields in the last 4 bytes of the object: Hue / Saturation /
// Brightness are the last bytes of SCX_glow_material).
static int SlByteOff(void* obj, const wchar_t* name, int* cache) {
    if (*cache < 0) *cache = BhPropOffset(obj, name, L"ByteProperty");
    return *cache;
}

// The first values seen for a material name are its originals (a material that stays loaded
// into the next level still carries the colour set here).
static void SlOriginal(SlMat& m) {
    static struct { wchar_t name[48]; BYTE v[3]; } seen[SL_MAX_MATS];
    static int seenN;
    for (int i = 0; i < seenN; i++)
        if (!wcscmp(seen[i].name, m.name)) { memcpy(m.orig, seen[i].v, 3); return; }
    m.orig[0] = m.obj[g_slHueOff];
    m.orig[1] = m.obj[g_slSatOff];
    m.orig[2] = m.obj[g_slBriOff];
    if (seenN < SL_MAX_MATS) {
        wcscpy(seen[seenN].name, m.name);
        memcpy(seen[seenN].v, m.orig, 3);
        seenN++;
    }
}

// Names come from UObject::GetFullName ("Class Package.Group.Name"); a class is checked once.
static void SlCollect(void* known) {
    g_slMatN = 0;
    g_slSamC = 0;
    if (!SlFindObjects(known)) return;
    DWORD* objects = (DWORD*)g_slObjArr[0];
    int num = (int)g_slObjArr[1];
    if (!objects || num <= 0 || num > 0x200000 || !ObjPtrOk(objects) || !ObjPtrOk(objects + num - 1)) {
        RLog("light: GObjObjects data %p num %d unusable", objects, num);
        return;
    }
    std::map<void*, char> isGlowClass;
    wchar_t buf[1024];
    for (int i = 0; i < num && g_slMatN < SL_MAX_MATS; i++) {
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
        if (!wcscmp(n, L"SamC_Glow_Radio")) g_slSamC = o;
        if (!SlIsRadioGlow(n)) continue;
        if (SlByteOff(o, L"Hue", &g_slHueOff) < 0 || SlByteOff(o, L"Saturation", &g_slSatOff) < 0 ||
            SlByteOff(o, L"Brightness", &g_slBriOff) < 0) {
            RLog("light: Hue / Saturation / Brightness not found on %ls", n);
            return;
        }
        SlMat& m = g_slMats[g_slMatN++];
        m.obj = o;
        wcsncpy(m.name, n, 47);
        m.name[47] = 0;
        SlOriginal(m);
    }
}

// ---------------------------------------------------------------- SamC: shoulder light texels
static const DWORD SL_SITE_HSV[2] = {0x10CB42A2, 0x10CB4325};   // call FGetHSV (glow material in ebx)
static const DWORD SL_FUNC_HSV    = 0x109752D0;
static const float SL_LED_U0 = 0.636f, SL_LED_U1 = 0.6675f, SL_LED_V0 = 0.278f, SL_LED_V1 = 0.2935f;

static const DWORD SL_SITE_HSV_GLOW = 0x10CB4798;  // call FGetHSV, the glow buffer pass (material in ebp)

// cdecl FGetHSV(out, hue, sat, value) -> out, through SlHsvC (the suit lights' colour, below)
extern "C" { BYTE* g_slHsvMat; BYTE* g_slHsvCur; DWORD g_slHsvFn; }
extern "C" void SlHsvThunk();
extern "C" void SlHsvGlowThunk();
extern "C" float* SlHsvC(float* out, DWORD hue, DWORD sat, DWORD value);
asm(
    ".text\n"
    ".globl _SlHsvThunk\n"
    "_SlHsvThunk:\n"                    // ebx = the material
    "    movl %ebx, _g_slHsvMat\n"
    "    movl %ebx, _g_slHsvCur\n"
    "    jmp _SlHsvC\n"
    ".globl _SlHsvGlowThunk\n"
    "_SlHsvGlowThunk:\n"                // ebp = the material
    "    movl %ebp, _g_slHsvCur\n"
    "    jmp _SlHsvC\n"
);

struct SlTexLevel { int level; RECT rc; int rowBytes, rows; BYTE* orig; };
static IDirect3DTexture9* g_slTex;      // SamC_D as bound for the glow (held with a reference)
static SlTexLevel g_slTexLv[16];
static int g_slTexLvN;
static int g_slTexState = -1;
static int g_slTexBad;                  // the texture cannot be recoloured (pool / format)

static int SlBlockBytes(D3DFORMAT f) {
    if (f == D3DFMT_DXT1) return 8;
    if (f == D3DFMT_DXT2 || f == D3DFMT_DXT3 || f == D3DFMT_DXT4 || f == D3DFMT_DXT5) return 16;
    if (f == D3DFMT_A8R8G8B8 || f == D3DFMT_X8R8G8B8) return -4;   // 4 bytes per pixel
    return 0;
}

static void SlUnpack565(WORD c, int* rgb) {
    rgb[0] = ((c >> 11) & 31) * 255 / 31;
    rgb[1] = ((c >> 5) & 63) * 255 / 63;
    rgb[2] = (c & 31) * 255 / 31;
}

static WORD SlPack565(const int* rgb) {
    return (WORD)(((rgb[0] * 31 + 127) / 255) << 11 | ((rgb[1] * 63 + 127) / 255) << 5 | ((rgb[2] * 31 + 127) / 255));
}

// One 4x4 colour block: pixels with inside[i] become tint, the others keep their colour.
static void SlRecolourBlock(BYTE* blk, const BYTE* origBlk, const int* inside, const int* tint, int fourColour) {
    WORD c0 = *(const WORD*)origBlk, c1 = *(const WORD*)(origBlk + 2);
    DWORD idx = *(const DWORD*)(origBlk + 4);
    int pal[4][3];
    SlUnpack565(c0, pal[0]);
    SlUnpack565(c1, pal[1]);
    for (int k = 0; k < 3; k++) {
        if (fourColour || c0 > c1) {
            pal[2][k] = (2 * pal[0][k] + pal[1][k]) / 3;
            pal[3][k] = (pal[0][k] + 2 * pal[1][k]) / 3;
        } else {
            pal[2][k] = (pal[0][k] + pal[1][k]) / 2;
            pal[3][k] = 0;
        }
    }
    int want[16][3], nOut = 0, avg[3] = {0, 0, 0};
    for (int i = 0; i < 16; i++) {
        const int* src = inside[i] ? tint : pal[(idx >> (2 * i)) & 3];
        for (int k = 0; k < 3; k++) want[i][k] = src[k];
        if (!inside[i]) { nOut++; for (int k = 0; k < 3; k++) avg[k] += src[k]; }
    }
    WORD a = SlPack565(tint), b = a;
    if (nOut) { for (int k = 0; k < 3; k++) avg[k] /= nOut; b = SlPack565(avg); }
    if (a == b) b = a ^ 1;                         // keep two distinct ends
    if (a < b) { WORD s = a; a = b; b = s; }      // c0 > c1: four-colour block
    int np[4][3];
    SlUnpack565(a, np[0]);
    SlUnpack565(b, np[1]);
    for (int k = 0; k < 3; k++) {
        np[2][k] = (2 * np[0][k] + np[1][k]) / 3;
        np[3][k] = (np[0][k] + 2 * np[1][k]) / 3;
    }
    DWORD out = 0;
    for (int i = 0; i < 16; i++) {
        int best = 0, bestD = 0x7FFFFFFF;
        for (int p = 0; p < 4; p++) {
            int d = 0;
            for (int k = 0; k < 3; k++) { int e = want[i][k] - np[p][k]; d += e * e; }
            if (d < bestD) { bestD = d; best = p; }
        }
        out |= (DWORD)best << (2 * i);
    }
    *(WORD*)blk = a;
    *(WORD*)(blk + 2) = b;
    *(DWORD*)(blk + 4) = out;
}

static void SlTintRgb(int state, int* rgb) {
    int hue = state == SL_RED ? g_cfg.shoulderRedHue : g_cfg.shoulderYellowHue;
    float h = hue * 6.0f / 256.0f, s = 1.0f - g_cfg.shoulderSaturation / 255.0f;
    int i = (int)h;
    float f = h - i, p = 1.0f - s, q = 1.0f - s * f, u = 1.0f - s * (1.0f - f);
    float r, g, b;
    switch (i % 6) {
        case 0: r = 1; g = u; b = p; break;
        case 1: r = q; g = 1; b = p; break;
        case 2: r = p; g = 1; b = u; break;
        case 3: r = p; g = q; b = 1; break;
        case 4: r = u; g = p; b = 1; break;
        default: r = 1; g = p; b = q; break;
    }
    rgb[0] = (int)(r * 255); rgb[1] = (int)(g * 255); rgb[2] = (int)(b * 255);
}

// Writes the state into every mip level (default = the saved texels).
static void SlPaintTex(int state) {
    if (!g_slTex || state == g_slTexState) return;
    int tint[3];
    SlTintRgb(state, tint);
    for (int n = 0; n < g_slTexLvN; n++) {
        SlTexLevel& L = g_slTexLv[n];
        D3DSURFACE_DESC desc;
        D3DLOCKED_RECT lr;
        if (FAILED(g_slTex->GetLevelDesc(L.level, &desc))) continue;
        if (FAILED(g_slTex->LockRect(L.level, &lr, &L.rc, 0))) continue;
        int bb = SlBlockBytes(desc.Format);
        for (int r = 0; r < L.rows; r++) {
            BYTE* dst = (BYTE*)lr.pBits + r * lr.Pitch;
            const BYTE* src = L.orig + r * L.rowBytes;
            memcpy(dst, src, L.rowBytes);
            if (state == SL_DEFAULT) continue;
            float lu0 = SL_LED_U0 * desc.Width, lu1 = SL_LED_U1 * desc.Width;
            float lv0 = SL_LED_V0 * desc.Height, lv1 = SL_LED_V1 * desc.Height;
            if (bb < 0) {                          // A8R8G8B8: rows of pixels
                int y = L.rc.top + r;
                if (y + 0.5f < lv0 - 0.5f || y + 0.5f > lv1 + 0.5f) continue;
                for (int x = L.rc.left; x < L.rc.right; x++) {
                    if (x + 0.5f < lu0 - 0.5f || x + 0.5f > lu1 + 0.5f) continue;
                    BYTE* px = dst + (x - L.rc.left) * 4;
                    px[0] = (BYTE)tint[2]; px[1] = (BYTE)tint[1]; px[2] = (BYTE)tint[0];
                }
            } else {                               // DXT: rows of 4x4 blocks
                int by = L.rc.top + r * 4;
                for (int bx = L.rc.left; bx < L.rc.right; bx += 4) {
                    int inside[16], any = 0;
                    for (int i = 0; i < 16; i++) {
                        float cx = bx + (i & 3) + 0.5f, cy = by + (i >> 2) + 0.5f;
                        inside[i] = cx >= lu0 - 0.5f && cx <= lu1 + 0.5f && cy >= lv0 - 0.5f && cy <= lv1 + 0.5f;
                        any |= inside[i];
                    }
                    if (!any) continue;
                    int off = (bx - L.rc.left) / 4 * bb + (bb == 16 ? 8 : 0);
                    SlRecolourBlock(dst + off, src + off, inside, tint, bb == 16);
                }
            }
        }
        g_slTex->UnlockRect(L.level);
    }
    g_slTexState = state;
}

static void SlReleaseTex() {
    if (g_slTex) {
        SlPaintTex(SL_DEFAULT);
        g_slTex->Release();
    }
    for (int n = 0; n < g_slTexLvN; n++) free(g_slTexLv[n].orig);
    g_slTex = 0;
    g_slTexLvN = 0;
    g_slTexState = -1;
}

// Saves the texels around the shoulder light in every mip level.
static int SlTakeTex(IDirect3DTexture9* tex) {
    int levels = (int)tex->GetLevelCount();
    for (int lv = 0; lv < levels && g_slTexLvN < 16; lv++) {
        D3DSURFACE_DESC desc;
        if (FAILED(tex->GetLevelDesc(lv, &desc))) return 0;
        int bb = SlBlockBytes(desc.Format);
        if (!bb || desc.Pool == D3DPOOL_DEFAULT) {
            RLog("light: SamC texture format %d pool %d cannot be recoloured", desc.Format, desc.Pool);
            return 0;
        }
        int W = desc.Width, H = desc.Height, step = bb < 0 ? 1 : 4;
        if (W < step || H < step) break;
        int x0 = (int)(SL_LED_U0 * W) - 1, x1 = (int)(SL_LED_U1 * W) + 2;
        int y0 = (int)(SL_LED_V0 * H) - 1, y1 = (int)(SL_LED_V1 * H) + 2;
        x0 = x0 < 0 ? 0 : x0 / step * step;
        y0 = y0 < 0 ? 0 : y0 / step * step;
        x1 = (x1 + step - 1) / step * step; if (x1 > W) x1 = W;
        y1 = (y1 + step - 1) / step * step; if (y1 > H) y1 = H;
        if (x1 <= x0 || y1 <= y0) break;
        SlTexLevel& L = g_slTexLv[g_slTexLvN];
        L.level = lv;
        L.rc = {x0, y0, x1, y1};
        L.rowBytes = bb < 0 ? (x1 - x0) * 4 : (x1 - x0) / 4 * bb;
        L.rows = bb < 0 ? (y1 - y0) : (y1 - y0) / 4;
        L.orig = (BYTE*)malloc(L.rowBytes * L.rows);
        if (!L.orig) return 0;
        D3DLOCKED_RECT lr;
        if (FAILED(tex->LockRect(lv, &lr, &L.rc, D3DLOCK_READONLY))) { free(L.orig); return 0; }
        for (int r = 0; r < L.rows; r++) memcpy(L.orig + r * L.rowBytes, (BYTE*)lr.pBits + r * lr.Pitch, L.rowBytes);
        tex->UnlockRect(lv);
        g_slTexLvN++;
    }
    return g_slTexLvN > 0;
}

// glow_fix.inc H_DrawIndexedPrimitive: the draw after the SamC glow colour uses SamC_D.
static void Shoulder_OnDraw(IDirect3DDevice9* d) {
    BYTE* mat = g_slHsvMat;
    if (!mat) return;
    g_slHsvMat = 0;
    if (mat != g_slSamC || g_slTex || g_slTexBad || !g_cfg.reactiveShoulderLight || g_hcSplinter) return;
    IDirect3DBaseTexture9* bt = 0;
    if (FAILED(d->GetTexture(0, &bt)) || !bt) return;
    if (bt->GetType() != D3DRTYPE_TEXTURE) { bt->Release(); return; }
    g_slTex = (IDirect3DTexture9*)bt;              // keeps the reference from GetTexture
    if (!SlTakeTex(g_slTex)) { g_slTexBad = 1; SlReleaseTex(); return; }
    SlPaintTex(g_slState < 0 ? SL_DEFAULT : g_slState);
}

// remaster.cpp OnRelease_C: the device is reset or destroyed. The game creates its textures
// again, so SamC_D is taken again (and recoloured with the current state) at its next draw.
static void Shoulder_OnDeviceRelease() {
    SlReleaseTex();
    g_slTexBad = 0;
}

static void SlPaint(int state) {
    for (int i = 0; i < g_slMatN; i++) {
        SlMat& m = g_slMats[i];
        if (!ObjPtrOk(m.obj)) continue;
        BYTE h = m.orig[0], s = m.orig[1], b = m.orig[2];
        if (state == SL_YELLOW) { h = (BYTE)g_cfg.shoulderYellowHue; s = (BYTE)g_cfg.shoulderSaturation; b = 255; }
        if (state == SL_RED)    { h = (BYTE)g_cfg.shoulderRedHue;    s = (BYTE)g_cfg.shoulderSaturation; b = 255; }
        m.obj[g_slHueOff] = h;
        m.obj[g_slSatOff] = s;
        m.obj[g_slBriOff] = b;
    }
}

static void* SlLocalController(void* info) {
    void* ctrl = ReadObjectProp(info, L"CurrentController", &g_offCurCtrl);
    if (!ctrl) ctrl = ReadObjectProp(info, L"ControllerList", &g_offCtrlList);
    for (int n = 0; ctrl && n < 64; n++) {
        if (IsLocalPlayerController(ctrl)) return ctrl;
        void* next = ReadObjectProp(ctrl, L"nextController", &g_offNextCtrl);
        if (!next || next == ctrl) break;
        ctrl = next;
    }
    return 0;
}

static float SlThreshold(BYTE* game) {
    static const wchar_t* kNames[4] = {L"VisBarelyThreshold", L"VisPartiallyThreshold",
                                       L"VisMostlyThreshold", L"VisFullyThreshold"};
    static int offs[4] = {-2, -2, -2, -2};
    int lvl = g_cfg.shoulderVisibleLevel;
    if (lvl < 1 || lvl > 4) lvl = 1;
    for (int k = 0; k < 4; k++)
        if (offs[k] == -2) offs[k] = BhPropOffset(game, kNames[k], L"FloatProperty");
    int off = offs[lvl - 1];
    return off >= 0 ? *(float*)(game + off) : -1.0f;
}

static int SlVisible(void* info, BYTE* pawn) {
    BYTE* game = (BYTE*)ReadObjectProp(info, L"Game", &g_slOffGame);
    if (!game || !ObjPtrOk(pawn + SL_PAWN_VISIBILITY)) return 0;
    float vis = *(float*)(pawn + SL_PAWN_VISIBILITY);
    float thr = SlThreshold(game);
    if (!(vis >= 0.0f && vis < 10000.0f) || !(thr >= 0.0f && thr < 10000.0f)) return 0;
    return vis > thr;
}

// Identified as intruder, an alarm raised or a body found. As EMissionManager 0x10C27ED0 counts them: events {BYTE type; ...; reference}, 8 bytes each.
static int SlIdentified(BYTE* ctrl) {
    if (!ObjPtrOk(ctrl + SL_PC_MISSION_MGR)) return 0;
    BYTE* mm = *(BYTE**)(ctrl + SL_PC_MISSION_MGR);
    if (!mm || !ObjPtrOk(mm) || !ObjPtrOk(mm + SL_MM_STATS + 8)) return 0;
    BYTE* ev = *(BYTE**)(mm + SL_MM_STATS);
    int n = *(int*)(mm + SL_MM_STATS + 4);
    if (!ev || n <= 0 || n > 100000 || !ObjPtrOk(ev) || !ObjPtrOk(ev + (n - 1) * 8)) return 0;
    for (int i = 0; i < n; i++)
        if (ev[i * 8] == SL_STAT_IDENTIFIED || ev[i * 8] == SL_STAT_ALARM || ev[i * 8] == SL_STAT_BODY_FOUND)
            return 1;
    return 0;
}

// hardcore.inc H_HcGameExec: a save is being loaded.
static void SlOnLoadCommand() { g_slLoadPending = 1; }

// The light turned off (the settings page, I AM A SPLINTER CELL): the materials and SamC_D get
// their own colours back.
static void Shoulder_Off() {
    SlPaint(SL_DEFAULT);
    SlPaintTex(SL_DEFAULT);
    g_slState = -1;
    g_slLevelInfo = 0;   // (on again: the materials are collected anew)
}

// Called after every level tick (gameplay.inc LevelTick_C).
static void ApplyShoulderLight(void* level) {
    if (!g_cfg.reactiveShoulderLight || !g_getFullName) return;
    if (GameIsLoading()) {                     // the materials go with the old level
        g_slLevelInfo = 0;
        g_slMatN = 0;
        g_slSamC = 0;
        SlReleaseTex();
        g_slTexBad = 0;
        return;
    }
    if (g_hcSplinter) {                        // I AM A SPLINTER CELL: the light's own colour
        if (g_slState >= 0) Shoulder_Off();
        return;
    }
    void* info = LevelInfoOf(level);
    if (!info) return;
    BYTE* ctrl = (BYTE*)SlLocalController(info);
    BYTE* pawn = ctrl ? (BYTE*)ReadObjectProp(ctrl, L"Pawn", &g_offPawn) : 0;
    if (!pawn) return;
    if (g_slLoadPending) {                     // a save was loaded into this level: state from it
        g_slLoadPending = 0;
        g_slRed = 0;
        g_slState = -1;
    }
    if (info != g_slLevelInfo || pawn != g_slPawn) {   // new level, or a save loaded: start over
        g_slLevelInfo = info;
        g_slPawn = pawn;
        g_slRed = 0;
        g_slState = -1;
        SlReleaseTex();
        g_slTexBad = 0;
        SlCollect(pawn);
    }
    if (!g_slMatN && !g_slSamC) return;
    g_slRed = SlIdentified(ctrl);              // the statistics come back with a loaded save
    int state = g_slRed ? SL_RED : SlVisible(info, pawn) ? SL_YELLOW : SL_DEFAULT;
    if (state != g_slState) {
        g_slState = state;
        SlPaint(state);
        SlPaintTex(state);
    }
}

// ---------------------------------------------------------------- goggles light colour, Blacklist indicators
// [Gameplay] GogglesLightColor and BlacklistIndicators, as in ThirteenAG's Widescreen Fix (FusionFix).
// Sam's goggle and suit lights are the SCX_glow_materials of ESam_TEX: the skin's base texture (its
// lenses painted green) times the colour FGetHSV makes of the material's Hue / Saturation /
// Brightness, in a surface pass (projected or not: SL_SITE_HSV, material in ebx) and a pass into
// the glow buffer (SL_SITE_HSV_GLOW, material in ebp).
//   colour (RRGGBB): the material's colour is the chosen one (times its brightness), and the draws' pixel
//     shaders (the game's ps_1_1: texel x colour) ours, which keep the texel's brightness and take
//     the colour's hue: a multiply cannot turn the green texels red or blue.
//   indicators: the colour times how hidden Sam is (1: bright in the shadows, dark when seen;
//     2: the other way), from the stealth meter's value (pawn +264h, 0..128). Off on I AM A
//     SPLINTER CELL, as the reactive shoulder light.
// The reactive shoulder light's orange and red stay as they are: Sam_R_Glow and the others of its
// own are left alone while it shows them, and SamC_Glow_Radio (the goggles and the shoulder light in
// one material) keeps the painted shoulder light texels (SL_LED_*) in our shaders.

static const DWORD SL_VT_GLOW   = 0x11110E20;   // FD3DRenderInterface vtable: SetGlowMaterial(mat, prim)
static const DWORD SL_FUNC_GLOW = 0x10CB3D60;   //   thiscall, ret 8 (seoul_moon.inc hooks it too)

enum { SK_NONE, SK_SUIT, SK_RADIO, SK_SAMC };
static std::map<BYTE*, char> g_skKind;          // glow material -> SK_* (this level's)
static void* g_skLevel;
static float g_skVisible = -1.0f;               // 0 hidden .. 1 fully visible; < 0: not known (full light)
static BYTE* g_skDrawMat;                       // the glow material being drawn

static bool  SuitColorOn()  { return g_cfg.gogglesCustom != 0; }   // (else the game's own lights)
static DWORD SuitColorRgb() { return g_cfg.gogglesLightColor & 0xFFFFFF; }

// The Widescreen Fix's colours: the settings page's presets (Remastered.<lang> keys), its colour set
// from them.
struct SuitColor { const char* key; const char* label; DWORD rgb; };
static const SuitColor kSuitColors[] = {
    {"ColorTopaz", "TOPAZ", 0xFFD437},     {"ColorVoronRed", "VORON RED", 0xFF3737}, {"ColorNavy", "NAVY", 0x3766FF},
    {"ColorPink", "PINK", 0xFF3795},       {"ColorViolet", "VIOLET", 0xB137FF},      {"ColorWhite", "WHITE", 0xFFFFFF},
    {"ColorGold", "GOLD", 0xF3FF37},       {"ColorAmber", "AMBER", 0xFF9937},        {"ColorGhostBlue", "GHOST BLUE", 0x37E0FF},
};
static const int SUIT_COLOR_N = (int)(sizeof kSuitColors / sizeof kSuitColors[0]);
static const DWORD SUIT_OWN_COLOR = 0x37FF4F;   // (the game's lenses' green: DEFAULT's sliders and picture)

static float SuitDim() {
    if (!g_cfg.blacklistIndicators || g_hcSplinter || g_skVisible < 0.0f) return 1.0f;
    return g_cfg.blacklistIndicators == 2 ? g_skVisible : 1.0f - g_skVisible;
}

static int SuitKind(BYTE* mat) {
    if (!mat || !g_getFullName) return SK_NONE;
    auto it = g_skKind.find(mat);
    if (it != g_skKind.end()) return it->second;
    wchar_t buf[1024];
    buf[0] = 0;
    g_getFullName(mat, buf);
    buf[1023] = 0;
    const wchar_t* pkg = wcschr(buf, L' ');      // "SCX_glow_material ESam_TEX.Group.Name"
    int k = SK_NONE;
    if (pkg && !_wcsnicmp(pkg + 1, L"ESam_TEX.", 9)) {
        const wchar_t* n = NameLeaf(buf);
        k = !wcscmp(n, L"SamC_Glow_Radio") ? SK_SAMC : SlIsRadioGlow(n) ? SK_RADIO : SK_SUIT;
        static int s_logged;
        if (s_logged < 24) {
            s_logged++;
            RLog("light: suit light %ls (%s)", n, k == SK_SAMC ? "goggles and shoulder" : k == SK_RADIO ? "shoulder" : "suit");
        }
    }
    g_skKind[mat] = (char)k;
    return k;
}

// The reactive shoulder light showing orange or red: in its own materials / in SamC_D's texels.
static int SuitShoulderLit(int kind) {
    if (kind == SK_RADIO) return g_cfg.reactiveShoulderLight && !g_hcSplinter && g_slState > SL_DEFAULT;
    if (kind == SK_SAMC) return g_slTex && g_slTexState > SL_DEFAULT;
    return 0;
}

extern "C" float* SlHsvC(float* out, DWORD hue, DWORD sat, DWORD value) {
    typedef float* (__cdecl* HsvFn)(float*, DWORD, DWORD, DWORD);
    float* r = ((HsvFn)g_slHsvFn)(out, hue, sat, value);
    BYTE* mat = g_slHsvCur;
    g_slHsvCur = 0;
    const bool on = SuitColorOn();
    const DWORD rgb = SuitColorRgb();
    const float dim = SuitDim();
    if ((!on && dim >= 1.0f) || !out) return r;
    const int kind = SuitKind(mat);
    if (kind == SK_NONE) return r;
    const int lit = SuitShoulderLit(kind);
    if (kind == SK_RADIO && lit) return r;
    if (on) {
        const float b = (value & 0xFF) / 255.0f;
        out[0] = (rgb >> 16 & 0xFF) / 255.0f * b;
        out[1] = (rgb >> 8 & 0xFF) / 255.0f * b;
        out[2] = (rgb & 0xFF) / 255.0f * b;
    }
    if (!lit)                                    // (SamC lit: dimmed in our shader, but its shoulder light)
        for (int i = 0; i < 4; i++) out[i] *= dim;
    return r;
}

typedef void (__attribute__((thiscall)) *SuitGlowFn)(void*, void*, void*);
static SuitGlowFn o_SuitGlow;
static void __attribute__((thiscall)) H_MoonGlow(void* ri, void* mat, void* prim);   // seoul_moon.inc

static void __attribute__((thiscall)) H_SuitGlow(void* ri, void* mat, void* prim) {
    BYTE* was = g_skDrawMat;
    g_skDrawMat = (BYTE*)mat;
    o_SuitGlow(ri, mat, prim);
    g_skDrawMat = was;
}

// The game's glow material shaders (ps_1_1). Surface pass: tex t0; mul r0, t0, v0; mul_x4 r0, r0, c0.w.
// Glow buffer pass: tex t0; mul r0, t0, c0.
static const DWORD SK_SURFACE_PS[] = {0xFFFF0101, 0x00000042, 0xB00F0000, 0x00000005, 0x800F0000, 0xB0E40000,
    0x90E40000, 0x00000005, 0x820F0000, 0x80E40000, 0xA0FF0000, 0x0000FFFF};
static const DWORD SK_GLOW_PS[] = {0xFFFF0101, 0x00000042, 0xB00F0000, 0x00000005, 0x800F0000, 0xB0E40000,
    0xA0E40000, 0x0000FFFF};

// Ours: hi / lo = the texel's brightest / darkest channel, peak = the colour's brightest; the colour
// times (hi - lo / 2) plus lo / 2 times peak (the lens's white core). c1: the texels kept as painted
// (u0 v0 u1 v1: the shoulder light's; else none), times the colour's peak; c2.x: the rest dimmed by
// it; c2.y: 1 = recoloured, 0 = texel x colour (as the game's).
#define SK_HLSL_LIGHT \
    "float4 c2 : register(c2);\n" \
    "float4 SuitLight(float4 t, float4 col, float2 uv) {\n" \
    "  float hi = max(t.r, max(t.g, t.b)), lo = min(t.r, min(t.g, t.b));\n" \
    "  float peak = max(col.r, max(col.g, col.b)), white = lo * 0.5;\n" \
    "  float3 rgb = lerp(t.rgb * col.rgb, col.rgb * (hi - white) + white * peak, c2.y);\n" \
    "  float2 in2 = step(c1.xy, uv) * step(uv, c1.zw);\n" \
    "  float4 led = float4(t.rgb * lerp(col.rgb, peak.xxx, c2.y), t.a * col.a);\n" \
    "  return lerp(float4(rgb, t.a * col.a) * c2.x, led, in2.x * in2.y);\n" \
    "}\n"
static const char* const HLSL_SUIT_SURFACE = SK_HLSL_LIGHT
    "float4 main(float2 uv : TEXCOORD0, float4 v : COLOR0) : COLOR0 {\n"
    "  return SuitLight(tex2D(s0, uv), v, uv) * (4.0 * c0.w);\n"
    "}\n";
static const char* const HLSL_SUIT_GLOW = SK_HLSL_LIGHT
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 { return SuitLight(tex2D(s0, uv), c0, uv); }\n";

static IDirect3DDevice9*      g_skDev;
static IDirect3DPixelShader9* g_skPS[2];         // surface, glow buffer
static std::map<IDirect3DPixelShader9*, int> g_skPSKind;   // the game's shaders: 0 / 1 as above, -1 other
static IDirect3DPixelShader9* g_skSavedPS;
static float g_skSavedC[2][4];

static int SuitShaderKind(IDirect3DPixelShader9* ps) {
    auto it = g_skPSKind.find(ps);
    if (it != g_skPSKind.end()) return it->second;
    DWORD fn[16];
    UINT size = 0;
    int k = -1;
    if (SUCCEEDED(ps->GetFunction(0, &size)) && size <= sizeof fn && SUCCEEDED(ps->GetFunction(fn, &size))) {
        if (size == sizeof SK_SURFACE_PS && !memcmp(fn, SK_SURFACE_PS, size)) k = 0;
        if (size == sizeof SK_GLOW_PS && !memcmp(fn, SK_GLOW_PS, size)) k = 1;
    }
    g_skPSKind[ps] = k;
    return k;
}

// glow_fix.inc H_DrawIndexedPrimitive: a suit light's draw with our shader (true: Suit_EndDraw after it).
static bool Suit_BeginDraw(IDirect3DDevice9* d) {
    BYTE* mat = g_skDrawMat;
    if (!mat) return false;
    const bool on = SuitColorOn();
    const float dim = SuitDim();
    if (!on && dim >= 1.0f) return false;
    const int kind = SuitKind(mat);
    const int lit = SuitShoulderLit(kind);
    if (kind == SK_NONE || (kind == SK_RADIO && lit) || (!on && !lit)) return false;   // (dimmed by its colour)
    if (g_skDev != d) {                          // (a new device: the old one is gone with its shaders)
        g_skDev = d;
        g_skPSKind.clear();
        static ID3DBlob* s_code[2];
        static int s_failed;
        for (int k = 0; k < 2; k++) {
            g_skPS[k] = 0;
            if (!s_code[k] && !s_failed) s_code[k] = CompileHLSL(k ? HLSL_SUIT_GLOW : HLSL_SUIT_SURFACE, "ps_2_0");
            if (!s_code[k] || FAILED(d->CreatePixelShader((const DWORD*)s_code[k]->GetBufferPointer(), &g_skPS[k]))) {
                g_skPS[k] = 0;
                if (!s_failed++) RLog("light: suit light shader %d not made: goggles colour by the light's colour only", k);
            }
        }
    }
    IDirect3DPixelShader9* ps = 0;
    if (FAILED(d->GetPixelShader(&ps)) || !ps) return false;
    const int which = SuitShaderKind(ps);
    if (which < 0 || !g_skPS[which]) { ps->Release(); return false; }
    g_skSavedPS = ps;
    d->GetPixelShaderConstantF(1, g_skSavedC[0], 2);
    const float none[4] = {2.0f, 2.0f, -1.0f, -1.0f};
    const float led[4] = {SL_LED_U0, SL_LED_V0, SL_LED_U1, SL_LED_V1};
    const float c2[4] = {lit ? dim : 1.0f, on ? 1.0f : 0.0f, 0.0f, 0.0f};
    d->SetPixelShaderConstantF(1, lit ? led : none, 1);
    d->SetPixelShaderConstantF(2, c2, 1);
    d->SetPixelShader(g_skPS[which]);
    return true;
}

static void Suit_EndDraw(IDirect3DDevice9* d) {
    d->SetPixelShader(g_skSavedPS);
    d->SetPixelShaderConstantF(1, g_skSavedC[0], 2);
    g_skSavedPS->Release();
    g_skSavedPS = 0;
}

// Called after every level tick (gameplay.inc LevelTick_C): the materials of the level, Sam's
// visibility. Only the level with the player counts (the entry level ticks too, without him).
static void ApplySuitLights(void* level) {
    if (GameIsLoading()) {                     // the materials go with the old level
        g_skKind.clear();
        g_skLevel = 0;
        g_skVisible = -1.0f;
        return;
    }
    void* info = LevelInfoOf(level);
    BYTE* ctrl = info ? (BYTE*)SlLocalController(info) : 0;
    BYTE* pawn = ctrl ? (BYTE*)ReadObjectProp(ctrl, L"Pawn", &g_offPawn) : 0;
    if (!pawn) return;
    if (info != g_skLevel) {
        g_skKind.clear();
        g_skLevel = info;
    }
    if (!g_cfg.blacklistIndicators || !ObjPtrOk(pawn + SL_PAWN_VISIBILITY)) { g_skVisible = -1.0f; return; }
    const float v = *(float*)(pawn + SL_PAWN_VISIBILITY) / 128.0f;   // (the HUD's meter: 0..128)
    g_skVisible = v > 1.0f ? 1.0f : v >= 0.0f ? v : 0.0f;
}

// At start-up, or later when the settings page turns the shoulder light, the goggles colour or the
// indicators on (settings_page.inc).
static void ApplyShoulderLightHooks() {
    static int s_hooked;
    if (s_hooked || !(g_cfg.reactiveShoulderLight || SuitColorOn() || g_cfg.blacklistIndicators)) return;
    s_hooked = 1;
    const BYTE call[1] = {0xE8};
    const DWORD sites[3] = {SL_SITE_HSV[0], SL_SITE_HSV[1], SL_SITE_HSV_GLOW};
    for (int k = 0; k < 3; k++)
        if (!Check(sites[k], call, 1) || Rel32Target(sites[k]) != VA(SL_FUNC_HSV)) {
            RLog("light: glow colour sites not matching (suit lights stay original)");
            return;
        }
    g_slHsvFn = VA(SL_FUNC_HSV);
    for (int k = 0; k < 2; k++) PatchRel32(SL_SITE_HSV[k], 0xE8, (void*)SlHsvThunk);
    PatchRel32(SL_SITE_HSV_GLOW, 0xE8, (void*)SlHsvGlowThunk);
    // the glow material draws, for our shaders (seoul_moon.inc's hook kept: ours calls it)
    const DWORD slot = *(DWORD*)VA(SL_VT_GLOW);
    if (slot != VA(SL_FUNC_GLOW) && slot != (DWORD)(void*)H_MoonGlow) {
        RLog("light: glow material slot of the render interface not the game's own: goggles colour by the light's colour only");
        return;
    }
    o_SuitGlow = (SuitGlowFn)slot;
    const DWORD ours = (DWORD)(void*)H_SuitGlow;
    WriteMem(VA(SL_VT_GLOW), &ours, 4);
}
