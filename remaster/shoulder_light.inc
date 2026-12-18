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

extern "C" { BYTE* g_slHsvMat; DWORD g_slHsvFn; }
extern "C" void SlHsvThunk();
asm(
    ".text\n"
    ".globl _SlHsvThunk\n"
    "_SlHsvThunk:\n"                    // cdecl FGetHSV(out, hue, sat, value); ebx = the material
    "    movl %ebx, _g_slHsvMat\n"
    "    jmp *_g_slHsvFn\n"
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

// At start-up, or later when the settings page turns the light on (settings_page.inc).
static void ApplyShoulderLightHooks() {
    static int s_hooked;
    if (!g_cfg.reactiveShoulderLight || s_hooked) return;
    s_hooked = 1;
    const BYTE call[1] = {0xE8};
    for (int k = 0; k < 2; k++)
        if (!Check(SL_SITE_HSV[k], call, 1) || Rel32Target(SL_SITE_HSV[k]) != VA(SL_FUNC_HSV)) {
            RLog("light: glow colour sites not matching (SamC light stays original)");
            return;
        }
    g_slHsvFn = VA(SL_FUNC_HSV);
    for (int k = 0; k < 2; k++) PatchRel32(SL_SITE_HSV[k], 0xE8, (void*)SlHsvThunk);
}
