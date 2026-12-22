// ------------------------------------------------------------------------------------------------
// shaders.inc - HLSL sources of the bloom passes, compiled at runtime with d3dcompiler_47.dll
// (part of every Windows 10/11 install).
// ------------------------------------------------------------------------------------------------

#include <string>

static const char* HLSL_PS_COMMON =
    "sampler2D s0 : register(s0);\n"
    "sampler2D s1 : register(s1);\n"
    "float4 c0 : register(c0);\n"
    "float4 c1 : register(c1);\n";

// Full-screen quad, pre-transformed positions.
static const char* HLSL_VS =
    "struct O { float4 p : POSITION; float2 t : TEXCOORD0; };\n"
    "O main(float4 p : POSITION, float2 t : TEXCOORD0) { O o; o.p = p; o.t = t; return o; }\n";

// 13-tap downsample (Jimenez, CoD:AW). c0.xy = source texel size.
static const char* HLSL_DOWN =
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float2 t = c0.xy;\n"
    "  float4 e = tex2D(s0, uv);\n"
    "  float4 a = tex2D(s0, uv + t * float2(-2,-2)), b = tex2D(s0, uv + t * float2(0,-2)), c = tex2D(s0, uv + t * float2(2,-2));\n"
    "  float4 d = tex2D(s0, uv + t * float2(-2, 0)), f = tex2D(s0, uv + t * float2(2, 0));\n"
    "  float4 g = tex2D(s0, uv + t * float2(-2, 2)), h = tex2D(s0, uv + t * float2(0, 2)), i = tex2D(s0, uv + t * float2(2, 2));\n"
    "  float4 j = tex2D(s0, uv + t * float2(-1,-1)), k = tex2D(s0, uv + t * float2(1,-1));\n"
    "  float4 l = tex2D(s0, uv + t * float2(-1, 1)), m = tex2D(s0, uv + t * float2(1, 1));\n"
    "  return e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;\n"
    "}\n";

// HLSL_DOWN with the smoke mask (s1 alpha: how much smoke covers each pixel) taken off: the glow
// of a light behind smoke is dimmed as the light itself is (glow_fix.inc).
static const char* HLSL_DOWN_SMOKE =
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float2 t = c0.xy;\n"
    "  float4 e = tex2D(s0, uv);\n"
    "  float4 a = tex2D(s0, uv + t * float2(-2,-2)), b = tex2D(s0, uv + t * float2(0,-2)), c = tex2D(s0, uv + t * float2(2,-2));\n"
    "  float4 d = tex2D(s0, uv + t * float2(-2, 0)), f = tex2D(s0, uv + t * float2(2, 0));\n"
    "  float4 g = tex2D(s0, uv + t * float2(-2, 2)), h = tex2D(s0, uv + t * float2(0, 2)), i = tex2D(s0, uv + t * float2(2, 2));\n"
    "  float4 j = tex2D(s0, uv + t * float2(-1,-1)), k = tex2D(s0, uv + t * float2(1,-1));\n"
    "  float4 l = tex2D(s0, uv + t * float2(-1, 1)), m = tex2D(s0, uv + t * float2(1, 1));\n"
    "  float4 s = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 + (j + k + l + m) * 0.125;\n"
    "  return s * (1.0 - tex2D(s1, uv).a);\n"
    "}\n";

// 13-tap downsample with Karis average on rgb (anti-firefly); alpha uses the plain weights.
static const char* HLSL_DOWN_KARIS =
    "float W(float4 x) { return 1.0 / (1.0 + dot(x.rgb, float3(0.2126, 0.7152, 0.0722))); }\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float2 t = c0.xy;\n"
    "  float4 e = tex2D(s0, uv);\n"
    "  float4 a = tex2D(s0, uv + t * float2(-2,-2)), b = tex2D(s0, uv + t * float2(0,-2)), c = tex2D(s0, uv + t * float2(2,-2));\n"
    "  float4 d = tex2D(s0, uv + t * float2(-2, 0)), f = tex2D(s0, uv + t * float2(2, 0));\n"
    "  float4 g = tex2D(s0, uv + t * float2(-2, 2)), h = tex2D(s0, uv + t * float2(0, 2)), i = tex2D(s0, uv + t * float2(2, 2));\n"
    "  float4 j = tex2D(s0, uv + t * float2(-1,-1)), k = tex2D(s0, uv + t * float2(1,-1));\n"
    "  float4 l = tex2D(s0, uv + t * float2(-1, 1)), m = tex2D(s0, uv + t * float2(1, 1));\n"
    "  float4 B0 = (j + k + l + m) * 0.25, B1 = (a + b + d + e) * 0.25, B2 = (b + c + e + f) * 0.25;\n"
    "  float4 B3 = (d + e + g + h) * 0.25, B4 = (e + f + h + i) * 0.25;\n"
    "  float w0 = 0.5 * W(B0), w1 = 0.125 * W(B1), w2 = 0.125 * W(B2), w3 = 0.125 * W(B3), w4 = 0.125 * W(B4);\n"
    "  float3 rgb = (B0.rgb * w0 + B1.rgb * w1 + B2.rgb * w2 + B3.rgb * w3 + B4.rgb * w4) / (w0 + w1 + w2 + w3 + w4);\n"
    "  float al = B0.a * 0.5 + (B1.a + B2.a + B3.a + B4.a) * 0.125;\n"
    "  return float4(rgb, al);\n"
    "}\n";

// 9-tap tent upsample of s0 plus s1. c0.xy = s0 texel size * radius, c1.x = weight of s0, c1.y = weight of s1.
static const char* HLSL_UP =
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float2 t = c0.xy;\n"
    "  float4 s = tex2D(s0, uv) * 4.0;\n"
    "  s += (tex2D(s0, uv + float2(0, -t.y)) + tex2D(s0, uv + float2(-t.x, 0)) + tex2D(s0, uv + float2(t.x, 0)) + tex2D(s0, uv + float2(0, t.y))) * 2.0;\n"
    "  s += tex2D(s0, uv - t) + tex2D(s0, uv + float2(t.x, -t.y)) + tex2D(s0, uv + float2(-t.x, t.y)) + tex2D(s0, uv + t);\n"
    "  return s * (c1.x / 16.0) + tex2D(s1, uv) * c1.y;\n"
    "}\n";

// Cubic B-spline upsample with 4 bilinear taps. c0 = (srcW, srcH, 1/srcW, 1/srcH).
static const char* HLSL_BICUBIC =
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float2 p = uv * c0.xy - 0.5;\n"
    "  float2 f = frac(p), i = p - f;\n"
    "  float2 f2 = f * f, f3 = f2 * f;\n"
    "  float2 w0 = (1 - f) * (1 - f) * (1 - f) / 6.0;\n"
    "  float2 w1 = (3 * f3 - 6 * f2 + 4) / 6.0;\n"
    "  float2 w3 = f3 / 6.0;\n"
    "  float2 w2 = 1.0 - w0 - w1 - w3;\n"
    "  float2 g0 = w0 + w1, g1 = w2 + w3;\n"
    "  float2 h0 = (i + 0.5 - 1.0 + w1 / g0) * c0.zw;\n"
    "  float2 h1 = (i + 0.5 + 1.0 + w3 / g1) * c0.zw;\n"
    "  float4 r0 = tex2D(s0, h0) * g0.x + tex2D(s0, float2(h1.x, h0.y)) * g1.x;\n"
    "  float4 r1 = tex2D(s0, float2(h0.x, h1.y)) * g0.x + tex2D(s0, h1) * g1.x;\n"
    "  return r0 * g0.y + r1 * g1.y;\n"
    "}\n";

typedef HRESULT (WINAPI* D3DCompile_t)(LPCVOID, SIZE_T, LPCSTR, const void*, void*, LPCSTR, LPCSTR, UINT, UINT,
                                       ID3DBlob**, ID3DBlob**);
static D3DCompile_t volatile g_D3DCompile;

// (several threads may ask at once: 'tried' set only once a load was tried through)
static bool LoadCompiler() {
    static volatile bool tried;
    if (g_D3DCompile) return true;
    if (tried) return false;
    const char* dlls[] = {"d3dcompiler_47.dll", "d3dcompiler_46.dll", "d3dcompiler_43.dll"};
    D3DCompile_t f = 0;
    for (const char* name : dlls) {
        HMODULE m = LoadLibraryA(name);
        if (!m) continue;
        f = (D3DCompile_t)GetProcAddress(m, "D3DCompile");
        if (f) break;
    }
    g_D3DCompile = f;
    tried = true;
    return f != 0;
}

// Returns compiled bytecode (caller releases) or 0 (the compiler's message logged).
static ID3DBlob* CompileHLSL(const char* body, const char* target) {
    if (!LoadCompiler()) return 0;
    std::string src = target[0] == 'p' ? HLSL_PS_COMMON : "";
    src += body;
    ID3DBlob *code = 0, *err = 0;
    HRESULT hr = g_D3DCompile(src.data(), src.size(), 0, 0, 0, "main", target, 1 << 15 /* OPTIMIZATION_LEVEL3 */, 0,
                              &code, &err);
    if (FAILED(hr)) {
        RLog("shader not compiled (%s, %08lX): %.400s", target, (unsigned long)hr,
             err ? (const char*)err->GetBufferPointer() : "no message");
        if (code) code->Release();
        code = 0;
    }
    if (err) err->Release();
    return code;
}

// Bytecode is compiled once per process and kept: a new device (resolution change) creates the
// shaders from it without compiling again.
struct HlslBlob { const char* body; char ps; ID3DBlob* blob; };
static HlslBlob g_hlslBlobs[64];
static int      g_hlslBlobN;

// Compiles may also run on threads of their own (shaders compiled ahead: glow_fix.inc's soft
// shadows, dof.inc's depth of field and SMAA). The list is locked; compiles run outside the lock, so
// a long one does not hold up the others (the same source compiled twice at once: one kept). A
// source that failed is not compiled again (its blob 0).
static volatile LONG g_hlslLock;
struct HlslLock {
    HlslLock() { while (InterlockedExchange(&g_hlslLock, 1)) Sleep(0); }
    ~HlslLock() { InterlockedExchange(&g_hlslLock, 0); }
};

static HlslBlob* HlslFind(const char* body, bool ps) {
    for (int i = 0; i < g_hlslBlobN; i++)
        if (g_hlslBlobs[i].body == body && g_hlslBlobs[i].ps == ps) return &g_hlslBlobs[i];
    return 0;
}

static const DWORD* HlslCode(const char* body, bool ps) {
    {
        HlslLock lock;
        if (HlslBlob* h = HlslFind(body, ps)) return h->blob ? (const DWORD*)h->blob->GetBufferPointer() : 0;
    }
    ID3DBlob* b = CompileHLSL(body, ps ? "ps_3_0" : "vs_3_0");
    HlslLock lock;
    if (HlslBlob* h = HlslFind(body, ps)) {
        if (b) b->Release();
        return h->blob ? (const DWORD*)h->blob->GetBufferPointer() : 0;
    }
    if (g_hlslBlobN >= 64) { if (b) b->Release(); return 0; }
    g_hlslBlobs[g_hlslBlobN++] = {body, (char)ps, b};
    return b ? (const DWORD*)b->GetBufferPointer() : 0;
}

static bool MakePS(IDirect3DDevice9* dev, const char* hlsl, IDirect3DPixelShader9** out) {
    const DWORD* code = HlslCode(hlsl, true);
    return code && SUCCEEDED(dev->CreatePixelShader(code, out));
}

static bool MakeVS(IDirect3DDevice9* dev, const char* hlsl, IDirect3DVertexShader9** out) {
    const DWORD* code = HlslCode(hlsl, false);
    return code && SUCCEEDED(dev->CreateVertexShader(code, out));
}
