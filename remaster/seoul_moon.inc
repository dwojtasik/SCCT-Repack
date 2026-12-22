// Seoul 2's moon in night vision ([Fixes] FixMoonInNightVision).
// The moon of Seoul 2's sky (09_SeoulTwo_OBJ SkyBox_Moon_SE2, a static mesh in the sky zone, in
// the translucent pass only) has one material, 09_SeoulTwo_TEX SkyBox_Moon_SE2: an
// SCX_glow_material with bRenderBase off, so it is only drawn for the glow. Night vision has no
// glow (the post process is given glow off while PlayerController.RendMap is 11), so the moon was
// gone. In night vision its translucent draw goes to the render device's base path instead (the
// one bRenderBase gives in the opaque pass, which binds the moon texture), drawn with a shader of
// our own: the moon softened and added onto the sky (the texture is the moon on black), without
// depth. Right after it a halo is added around it on the screen, where the moon's vertex shader
// puts it (the glow of the normal view spreads past the moon's own square, its mesh does not).

static const int   MOON_RENDMAP_NV = 11;          // PlayerController.RendMap: night vision
static const DWORD MOON_VT_GLOW    = 0x11110E20;  // FD3DRenderInterface vtable: SetGlowMaterial(mat, prim)
static const DWORD MOON_FUNC_GLOW  = 0x10CB3D60;  //   thiscall, ret 8
static const int   MOON_RI_PASS    = 0x4C;        // RI: 1 opaque, 2 translucent (the base needs 1)
static const int   MOON_RI_MODE    = 0x50;        // RI: render mode (11: night vision glow objects pass)
static const int   MOON_RI_MODE_NV = 11;
static const float MOON_HALF_SIZE  = 33.57f;      // SkyBox_Moon_SE2: a square of +-33.57 on X and Y

typedef void (__attribute__((thiscall)) *MoonGlowFn)(void*, void*, void*);
static MoonGlowFn o_MoonGlow;

static struct {
    void*  level;         // LevelInfo the lookup below was made for
    BYTE*  mat;           // the moon's material on that level (0: not this level / not found)
    HcBool renderBase;    // SCX_glow_material.bRenderBase
    int    nv;            // night vision on in the frame being drawn
} g_moon = {0, 0, {-2, 0}, 0};

static int g_moonDraw;                  // the moon's base is being drawn (glow_fix.inc's draw hooks)
static DWORD g_moonSaved[9];
static const D3DRENDERSTATETYPE kMoonStates[9] = {
    D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_BLENDOP, D3DRS_ZWRITEENABLE,
    D3DRS_ALPHATESTENABLE, D3DRS_SEPARATEALPHABLENDENABLE, D3DRS_COLORWRITEENABLE, D3DRS_ZENABLE};

// The moon texture (stage 0, the base path's) added softened: blurred on two small rings
// (16 taps), dimmed (night vision brightens it a lot) and faded out towards its rim (the disc
// fills the texture). c0 = colour, c1.xy = the rings' radii (texture coordinates),
// c1.z = brightness, c1.w = width of the fade (of the radius). The base path's own shader gives
// nothing visible here.
static const char* HLSL_MOON =
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float3 core = tex2D(s0, uv).rgb;\n"
    "  const float2 d[8] = { float2(1, 0), float2(0.7071, 0.7071), float2(0, 1), float2(-0.7071, 0.7071),\n"
    "                        float2(-1, 0), float2(-0.7071, -0.7071), float2(0, -1), float2(0.7071, -0.7071) };\n"
    "  float3 a = 0, b = 0;\n"
    "  for (int i = 0; i < 8; i++) {\n"
    "    a += tex2D(s0, uv + d[i] * c1.x).rgb;\n"
    "    b += tex2D(s0, uv + d[i] * c1.y).rgb;\n"
    "  }\n"
    "  float3 soft = (core + a) / 9.0 * 0.6 + b / 8.0 * 0.4;\n"
    "  float r = length(frac(uv) - 0.5) * 2.0;\n"
    "  float fade = saturate((1.0 - r) / c1.w);\n"
    "  return float4(soft * c0.xyz * (c1.z * fade * fade), 1);\n"
    "}\n";
static const float kMoonConst[8] = {
    1.0f, 0.93f, 0.8f, 1.0f,          // the warm white of the normal view
    0.012f, 0.03f, 0.6f, 0.3f};       // blur rings; brightness; rim fade

// The halo: a screen square MOON_HALO_SIZE x the moon's radius, t = -1..1 across it. c0 = colour,
// c1.x = brightness, c1.y = falloff (exp(-falloff * r^2)), c1.z = the moon's radius in t (inside
// it the halo is held at its rim value, the moon itself is drawn above).
static const char* HLSL_MOON_HALO =
    "float4 main(float2 t : TEXCOORD0) : COLOR0 {\n"
    "  float r = max(length(t), c1.z);\n"
    "  float g = exp(-c1.y * r * r) - exp(-c1.y);\n"
    "  return float4(c0.xyz * (c1.x * max(g, 0)), 1);\n"
    "}\n";
static const float MOON_HALO_SIZE = 4.0f;        // the halo's half size, in moon radii
static const float kMoonHaloConst[8] = {
    1.0f, 0.93f, 0.8f, 1.0f,
    0.55f, 5.0f, 1.0f / MOON_HALO_SIZE, 0.0f};   // brightness; falloff; the moon's radius

static IDirect3DPixelShader9* g_moonPS[2];      // ps_2_0, ps_3_0 (with a vs_3_0 vertex shader)
static IDirect3DPixelShader9* g_moonHaloPS;     // ps_2_0 (fixed function vertices)
static IDirect3DDevice9*      g_moonPSDev;
static IDirect3DPixelShader9* g_moonSavedPS;
static float                  g_moonSavedC[8];

// The moon on the screen, from its vertex shader: the constant rows its dp4 / m4x4 into oPos read.
static struct {
    int   ok;
    float x, y, r;        // centre and radius, in pixels
} g_moonScreen;

static int Moon_Drawing() { return g_moonDraw; }

static int MoonRegType(DWORD tok) { return (int)(((tok >> 28) & 7) | ((tok >> 8) & 0x18)); }

// The vertex shader bound: its version (0: none, fixed function) and the constant rows giving
// oPos.x / .y / .w (-1: not found).
static int MoonVSInfo(IDirect3DDevice9* d, int rows[3]) {
    rows[0] = rows[1] = rows[2] = -1;
    IDirect3DVertexShader9* vs = 0;
    if (FAILED(d->GetVertexShader(&vs)) || !vs) return 0;
    int major = 1;
    UINT size = 0;
    if (SUCCEEDED(vs->GetFunction(0, &size)) && size >= 8) {
        DWORD* code = (DWORD*)malloc(size);
        if (code && SUCCEEDED(vs->GetFunction(code, &size))) {
            major = (code[0] >> 8) & 0xFF;
            const int n = (int)(size / 4);
            for (int i = 1; i + 3 < n; i++) {
                if (code[i] & 0x80000000) continue;                             // (a parameter token)
                const DWORD op = code[i] & 0xFFFF;
                if (op == 0xFFFE) { i += (code[i] >> 16) & 0x7FFF; continue; }   // a comment
                if (op != 0x09 && op != 0x14) continue;                          // dp4, m4x4
                const DWORD dst = code[i + 1], src1 = code[i + 3];
                if (!(dst & 0x80000000) || MoonRegType(dst) != 4 || (dst & 0x7FF) != 0) continue;   // oPos
                if (!(src1 & 0x80000000) || MoonRegType(src1) != 2 || (src1 & 0x2000)) continue;    // c#
                const int c = (int)(src1 & 0x7FF);
                if (op == 0x14) { rows[0] = c; rows[1] = c + 1; rows[2] = c + 3; break; }
                const DWORD mask = (dst >> 16) & 0xF;
                if (mask == 1) rows[0] = c;
                if (mask == 2) rows[1] = c;
                if (mask == 8) rows[2] = c;
            }
        }
        free(code);
    }
    vs->Release();
    return major;
}

static void MoonProject(const float m[3][4], float px, float py, float* cx, float* cy, float* cw) {
    *cx = m[0][0] * px + m[0][1] * py + m[0][3];
    *cy = m[1][0] * px + m[1][1] * py + m[1][3];
    *cw = m[2][0] * px + m[2][1] * py + m[2][3];
}

// Where the moon is drawn, from the vertex shader constants of its draw.
static void MoonLocate(IDirect3DDevice9* d, const int rows[3]) {
    g_moonScreen.ok = 0;
    if (rows[0] < 0 || rows[1] < 0 || rows[2] < 0) return;
    float m[3][4];
    for (int k = 0; k < 3; k++)
        if (FAILED(d->GetVertexShaderConstantF(rows[k], m[k], 1))) return;
    D3DVIEWPORT9 vp;
    if (FAILED(d->GetViewport(&vp)) || !vp.Width || !vp.Height) return;
    auto toScreen = [&](float px, float py, float* sx, float* sy) {
        float x, y, w;
        MoonProject(m, px, py, &x, &y, &w);
        if (w <= 0.001f) return false;
        *sx = vp.X + (x / w * 0.5f + 0.5f) * vp.Width;
        *sy = vp.Y + (-y / w * 0.5f + 0.5f) * vp.Height;
        return true;
    };
    float cx, cy, ax, ay, bx, by;
    if (!toScreen(0, 0, &cx, &cy) || !toScreen(MOON_HALF_SIZE, 0, &ax, &ay) || !toScreen(0, MOON_HALF_SIZE, &bx, &by))
        return;
    const float r = fmaxf(hypotf(ax - cx, ay - cy), hypotf(bx - cx, by - cy));
    if (!(r > 0.5f) || r > 4.0f * (vp.Width + vp.Height)) return;
    g_moonScreen.x = cx;
    g_moonScreen.y = cy;
    g_moonScreen.r = r;
    g_moonScreen.ok = 1;
}

static void Moon_BeginDraw(IDirect3DDevice9* d) {
    if (g_moonPSDev != d) {          // (a new device: the old one is gone with its shaders)
        g_moonPSDev = d;
        static ID3DBlob* s_code[3];
        static const char* kTarget[3] = {"ps_2_0", "ps_3_0", "ps_2_0"};
        for (int k = 0; k < 3; k++) {
            IDirect3DPixelShader9** out = k < 2 ? &g_moonPS[k] : &g_moonHaloPS;
            *out = 0;
            if (!s_code[k]) s_code[k] = CompileHLSL(k < 2 ? HLSL_MOON : HLSL_MOON_HALO, kTarget[k]);
            if (!s_code[k] || FAILED(d->CreatePixelShader((const DWORD*)s_code[k]->GetBufferPointer(), out))) {
                *out = 0;
                RLog("moon: its shader %d (%s) not made", k, kTarget[k]);
            }
        }
    }
    int rows[3];
    const int vsMajor = MoonVSInfo(d, rows);
    MoonLocate(d, rows);
    static int s_logged;
    if (!g_moonScreen.ok && !s_logged) {
        s_logged = 1;
        RLog("moon: not found on the screen (vertex shader %d.x, rows %d %d %d): no halo", vsMajor, rows[0], rows[1],
             rows[2]);
    }
    for (int i = 0; i < 9; i++) d->GetRenderState(kMoonStates[i], &g_moonSaved[i]);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    d->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
    d->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    d->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    d->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    d->SetRenderState(D3DRS_COLORWRITEENABLE, 7);
    d->SetRenderState(D3DRS_ZENABLE, FALSE);     // (the sky is drawn before the level: nothing of it in front)
    g_moonSavedPS = 0;
    d->GetPixelShader(&g_moonSavedPS);
    d->GetPixelShaderConstantF(0, g_moonSavedC, 2);
    if (IDirect3DPixelShader9* ours = g_moonPS[vsMajor >= 3 ? 1 : 0]) {
        d->SetPixelShader(ours);
        d->SetPixelShaderConstantF(0, kMoonConst, 2);
    }
}

// The halo, in the blend states of the moon's draw (added, no depth): a screen square of
// pre-transformed vertices, fixed function vertex processing.
static void MoonHalo(IDirect3DDevice9* d) {
    if (!g_moonScreen.ok || !g_moonHaloPS) return;
    IDirect3DVertexShader9* vs = 0;
    IDirect3DVertexDeclaration9* decl = 0;
    IDirect3DVertexBuffer9* vb = 0;
    UINT vbOff = 0, vbStride = 0;
    DWORD fvf = 0;
    d->GetVertexShader(&vs);
    d->GetVertexDeclaration(&decl);
    d->GetFVF(&fvf);
    d->GetStreamSource(0, &vb, &vbOff, &vbStride);
    const float h = g_moonScreen.r * MOON_HALO_SIZE;
    const float x = g_moonScreen.x - 0.5f, y = g_moonScreen.y - 0.5f;
    struct V { float x, y, z, w, u, v; } q[4] = {
        {x - h, y - h, 0, 1, -1, -1}, {x + h, y - h, 0, 1, 1, -1},
        {x - h, y + h, 0, 1, -1, 1},  {x + h, y + h, 0, 1, 1, 1}};
    d->SetVertexShader(0);
    d->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
    d->SetPixelShader(g_moonHaloPS);
    d->SetPixelShaderConstantF(0, kMoonHaloConst, 2);
    o_DrawPrimitiveUP(d, D3DPT_TRIANGLESTRIP, 2, q, sizeof(V));
    d->SetVertexShader(vs);
    if (decl) d->SetVertexDeclaration(decl);
    else d->SetFVF(fvf);
    d->SetStreamSource(0, vb, vbOff, vbStride);     // (DrawPrimitiveUP leaves stream 0 unset)
    if (vs) vs->Release();
    if (decl) decl->Release();
    if (vb) vb->Release();
}

static void Moon_EndDraw(IDirect3DDevice9* d) {
    MoonHalo(d);
    for (int i = 0; i < 9; i++) d->SetRenderState(kMoonStates[i], g_moonSaved[i]);
    d->SetPixelShader(g_moonSavedPS);
    d->SetPixelShaderConstantF(0, g_moonSavedC, 2);
    if (g_moonSavedPS) g_moonSavedPS->Release();
    g_moonSavedPS = 0;
}

static void __attribute__((thiscall)) H_MoonGlow(void* ri, void* mat, void* prim) {
    BYTE* r = (BYTE*)ri;
    if (!g_moon.nv || !mat || mat != g_moon.mat || *(int*)(r + MOON_RI_PASS) != 2 ||
        *(int*)(r + MOON_RI_MODE) == MOON_RI_MODE_NV || g_moon.renderBase.off < 0) {
        o_MoonGlow(ri, mat, prim);
        return;
    }
    DWORD* bits = (DWORD*)((BYTE*)mat + g_moon.renderBase.off);
    const DWORD oldBits = *bits;
    *bits |= g_moon.renderBase.mask;
    *(int*)(r + MOON_RI_PASS) = 1;
    g_moonDraw = 1;
    o_MoonGlow(ri, mat, prim);
    g_moonDraw = 0;
    *(int*)(r + MOON_RI_PASS) = 2;
    *bits = oldBits;
}

static void ApplyMoonHooks() {
    if (!g_cfg.fixMoonNightVision) return;
    if (*(DWORD*)VA(MOON_VT_GLOW) != VA(MOON_FUNC_GLOW)) {
        RLog("moon: glow material slot of the render interface not the game's own, left as is");
        g_cfg.fixMoonNightVision = 0;
        return;
    }
    o_MoonGlow = (MoonGlowFn)VA(MOON_FUNC_GLOW);
    DWORD ours = (DWORD)(void*)H_MoonGlow;
    WriteMem(VA(MOON_VT_GLOW), &ours, 4);
}

static int MoonLevelIsSeoulTwo(void* info) {
    wchar_t buf[256];
    if (!info || !ObjName(info, buf, 256)) return 0;
    const wchar_t* a = wcschr(buf, L' ');
    return !_wcsnicmp(a ? a + 1 : buf, L"09_SeoulTwo.", 12);
}

static BYTE* MoonFind(void* known) {
    if (!SlFindObjects(known)) return 0;
    DWORD* objects = (DWORD*)g_slObjArr[0];
    int num = (int)g_slObjArr[1];
    if (!objects || num <= 0 || num > 0x200000 || !ObjPtrOk(objects) || !ObjPtrOk(objects + num - 1)) return 0;
    std::map<void*, char> isGlowClass;
    wchar_t buf[1024];
    for (int i = 0; i < num; i++) {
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
        if (!wcscmp(NameLeaf(buf), L"SkyBox_Moon_SE2")) return o;
    }
    return 0;
}

// H_FpCalcView site 0 (first_person.inc): every drawn frame, before the scene.
static void Moon_OnView(void* ctrl) {
    g_moon.nv = 0;
    if (!g_cfg.fixMoonNightVision || !ctrl || !ObjPtrOk(ctrl) || GameIsLoading()) return;
    void* info = LoLevelInfo();
    if (info != g_moon.level) {
        g_moon.level = info;
        g_moon.mat = 0;
        if (MoonLevelIsSeoulTwo(info)) {
            g_moon.mat = MoonFind(ctrl);
            if (g_moon.mat) HcBoolProp(g_moon.mat, L"bRenderBase", g_moon.renderBase);   // (looked up once)
            if (!g_moon.mat) RLog("moon: Seoul 2's moon material not found (not shown in night vision)");
            else if (g_moon.renderBase.off < 0) RLog("moon: bRenderBase not found (not shown in night vision)");
        }
    }
    if (!g_moon.mat || g_moon.renderBase.off < 0) return;
    static void* s_cls;
    static int s_rendOff = -1;
    void* cls = *(void**)((BYTE*)ctrl + 0x24);
    if (cls != s_cls) { s_cls = cls; s_rendOff = BhPropOffset(ctrl, L"RendMap", L"IntProperty"); }
    g_moon.nv = s_rendOff > 0 && *(int*)((BYTE*)ctrl + s_rendOff) == MOON_RENDMAP_NV;
}
