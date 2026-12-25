// ------------------------------------------------------------------------------------------------
// color_correction.inc - [ColorCorrection]: exposure, gamma, contrast, saturation and white balance
// (temperature) of the 3D view (always on), for each view on its own.
//
// At the end of the 3D scene (dof.inc H_DofScene: after the depth of field, before the HUD, the
// menus and the subtitles), the scene is copied (StretchRect: resolved where the game draws with
// MSAA) and drawn back over itself through the colour pass, with the values of the view drawn (the
// controller's RendMap: normal, night vision, thermal, EMF; any other view is not corrected). Off
// when the view's values are all neutral (no pass at all). The values: Remaster.ini (the normal
// view's keys, NightVision*, ThermalVision*, EMFVision*), also the REMASTERED tab's COLOR
// CORRECTION page (settings_page.inc: in effect from the next frame).
// ------------------------------------------------------------------------------------------------

static const int CC_RENDMAP[4] = {5, 11, 10, 42};   // PlayerController.RendMap of the CC_VIEW_* views

static const char* HLSL_COLOR_CORRECTION =
    // s0 = the scene. c0 = (exposure gain, contrast, saturation, gamma exponent), c1 = (temperature, -, -, -).
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float3 col = tex2D(s0, uv).rgb;\n"
    "  float3 lin = pow(max(col, 0.0), 2.2) * c0.x;\n"
    "  lin *= float3(1.0 + c1.x * 0.25, 1.0, 1.0 - c1.x * 0.25);\n"
    "  col = pow(max(lin, 0.0), 1.0 / 2.2);\n"
    "  col = pow(saturate(col), c0.w) + max(col - 1.0, 0.0);\n"
    "  col = (col - 0.5) * c0.y + 0.5;\n"
    "  float l = dot(col, float3(0.2126, 0.7152, 0.0722));\n"
    "  col = lerp(l.xxx, col, c0.z);\n"
    "  return float4(saturate(col), 1.0);\n"
    "}\n";

static struct {
    IDirect3DDevice9* dev;
    IDirect3DPixelShader9* ps;
    IDirect3DTexture9* preview[4];   // the settings page's pictures (managed: kept through a reset)
    int previewFailed[4];
    IDirect3DTexture9* copy;
    IDirect3DSurface9* copySurf;
    UINT w, h;
    D3DFORMAT fmt;
    int view;                // CC_VIEW_* of the view drawn now (Cc_OnView); -1: another, not corrected
    int failed;              // the shader could not be made: off
} g_cc;

static bool CcNeutral(int v) {
    return g_cfg.ccExposure[v] == 0 && g_cfg.ccGamma[v] == 0 && g_cfg.ccContrast[v] == 100 &&
           g_cfg.ccSaturation[v] == 100 && g_cfg.ccTemperature[v] == 0;
}

// H_FpCalcView site 0 (first_person.inc): every drawn frame, before the scene.
static void Cc_OnView(void* ctrl) {
    static void* s_cls;
    static int s_rendOff = -1;
    g_cc.view = CC_VIEW_NORMAL;
    if (!ctrl || !ObjPtrOk(ctrl)) return;
    void* cls = *(void**)((BYTE*)ctrl + 0x24);
    if (cls != s_cls) { s_cls = cls; s_rendOff = BhPropOffset(ctrl, L"RendMap", L"IntProperty"); }
    if (s_rendOff <= 0) return;
    const int rm = *(int*)((BYTE*)ctrl + s_rendOff);
    g_cc.view = -1;
    for (int v = 0; v < 4; v++)
        if (rm == CC_RENDMAP[v]) g_cc.view = v;
    static int s_seen[8], s_seenN;                     // (each such view logged once)
    if (g_cc.view >= 0 || s_seenN >= 8) return;
    for (int i = 0; i < s_seenN; i++)
        if (s_seen[i] == rm) return;
    s_seen[s_seenN++] = rm;
    RLog("color correction: view RendMap %d not corrected", rm);
}

static void Cc_OnRelease(bool keepShaders) {
    REL(g_cc.copySurf);
    REL(g_cc.copy);
    if (!keepShaders) {
        REL(g_cc.ps);
        for (IDirect3DTexture9*& t : g_cc.preview) REL(t);
        g_cc.dev = 0;
    }
}

// The pass's constants for these values (EV x 10, gamma x 10, contrast %, saturation %, temperature).
static void CcConstants(float* c, int exposure, int gamma, int contrast, int saturation, int temperature) {
    c[0] = powf(2.0f, exposure / 10.0f);
    c[1] = contrast / 100.0f;
    c[2] = saturation / 100.0f;
    c[3] = powf(2.0f, -gamma / 10.0f);
    c[4] = temperature / 100.0f;
    c[5] = c[6] = c[7] = 0.0f;
}

// ------------------------------------------------------------------------------ settings preview
// The REMASTERED tab's COLOR CORRECTION page shows a picture of the game in one of its views
// (normal, night vision, thermal, EMF: JPEGs built into the DLL, remaster.rc CC_NORMAL ... CC_EMF,
// decoded by OLE's OleLoadPicture as each is first needed) through the colour pass with the page's
// values as they are being set (settings_page.inc RsColorPreview).
#include <olectl.h>

static const char* const CC_PREVIEW_RES[4] = {"CC_NORMAL", "CC_NIGHT", "CC_THERMAL", "CC_EMF"};

static bool CcLoadPreview(IDirect3DDevice9* d, int view) {
    if (g_cc.preview[view]) return true;
    if (g_cc.previewFailed[view]) return false;
    g_cc.previewFailed[view] = 1;
    HMODULE self = 0;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)(void*)CcLoadPreview, &self);
    HRSRC r = self ? FindResourceA(self, CC_PREVIEW_RES[view], MAKEINTRESOURCEA(10)) : 0;   // RT_RCDATA
    HGLOBAL g = r ? LoadResource(self, r) : 0;
    const void* data = g ? LockResource(g) : 0;
    const DWORD size = r ? SizeofResource(self, r) : 0;
    typedef HRESULT (WINAPI *StreamFn)(HGLOBAL, BOOL, IStream**);
    typedef HRESULT (WINAPI *PictureFn)(IStream*, LONG, BOOL, REFIID, void**);
    HMODULE ole32 = LoadLibraryA("ole32.dll"), oleaut = LoadLibraryA("oleaut32.dll");
    StreamFn stream = ole32 ? (StreamFn)(void*)GetProcAddress(ole32, "CreateStreamOnHGlobal") : 0;
    PictureFn picture = oleaut ? (PictureFn)(void*)GetProcAddress(oleaut, "OleLoadPicture") : 0;
    if (!data || !size || !stream || !picture) { RLog("color correction: no preview picture %s", CC_PREVIEW_RES[view]); return false; }
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!mem) return false;
    memcpy(GlobalLock(mem), data, size);
    GlobalUnlock(mem);
    IStream* st = 0;
    if (FAILED(stream(mem, TRUE, &st)) || !st) { GlobalFree(mem); return false; }
    static const GUID iidPicture = {0x7BF80980, 0xBF32, 0x101A, {0x8B, 0xBB, 0x00, 0xAA, 0x00, 0x30, 0x0C, 0xAB}};
    IPicture* pic = 0;
    const HRESULT hr = picture(st, (LONG)size, FALSE, iidPicture, (void**)&pic);
    st->Release();
    OLE_HANDLE handle = 0;
    BITMAP bm = {};
    if (FAILED(hr) || !pic || FAILED(pic->get_Handle(&handle)) || !handle ||
        !GetObjectA((HBITMAP)(UINT_PTR)handle, sizeof bm, &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0) {
        if (pic) pic->Release();
        RLog("color correction: preview picture %s not decoded (%08lX)", CC_PREVIEW_RES[view], (unsigned long)hr);
        return false;
    }
    const int w = bm.bmWidth, h = bm.bmHeight;
    std::vector<DWORD> px((size_t)w * h);
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;                          // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC dc = GetDC(0);
    const int lines = GetDIBits(dc, (HBITMAP)(UINT_PTR)handle, 0, h, px.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(0, dc);
    pic->Release();
    if (lines != h) return false;
    IDirect3DTexture9* tex = 0;
    D3DLOCKED_RECT lr;
    if (FAILED(d->CreateTexture(w, h, 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_MANAGED, &tex, 0)) || !tex) return false;
    if (FAILED(tex->LockRect(0, &lr, 0, 0))) { tex->Release(); return false; }
    for (int y = 0; y < h; y++) {
        DWORD* row = (DWORD*)((BYTE*)lr.pBits + y * lr.Pitch);
        for (int x = 0; x < w; x++) row[x] = px[(size_t)y * w + x] | 0xFF000000;
    }
    tex->UnlockRect(0);
    g_cc.preview[view] = tex;
    g_cc.previewFailed[view] = 0;
    return true;
}

// The picture of a view (0..3: normal, night vision, thermal, EMF) at x0, y0 - x1, y1 (pixels of
// the back buffer, sw x sh) through the colour pass.
static void Cc_DrawPreview(IDirect3DDevice9* d, UINT sw, UINT sh, int view, float x0, float y0, float x1, float y1,
                           int exposure, int gamma, int contrast, int saturation, int temperature) {
    if (view < 0 || view > 3) return;
    if (!d || g_internal || !Common_Ensure(d)) return;
    if (g_cc.dev != d) { Cc_OnRelease(false); g_cc.dev = d; }
    g_internal = true;
    if (!g_cc.ps && !MakePS(d, HLSL_COLOR_CORRECTION, &g_cc.ps)) { g_internal = false; return; }
    if (!CcLoadPreview(d, view)) { g_internal = false; return; }
    IDirect3DSurface9 *rt = 0, *ds = 0;
    d->GetRenderTarget(0, &rt);
    d->GetDepthStencilSurface(&ds);
    g_b.sb->Capture();
    SetCommonState(d);
    D3DVIEWPORT9 vp = {0, 0, sw, sh, 0.0f, 1.0f};
    d->SetViewport(&vp);
    float c[8];
    CcConstants(c, exposure, gamma, contrast, saturation, temperature);
    d->SetPixelShader(g_cc.ps);
    d->SetPixelShaderConstantF(0, c, 2);
    d->SetTexture(0, g_cc.preview[view]);
    d->SetTexture(1, g_cc.preview[view]);
    // clip space (D3D9: pixel centres half a pixel in)
    const float cx0 = (x0 - 0.5f) / sw * 2.0f - 1.0f, cx1 = (x1 - 0.5f) / sw * 2.0f - 1.0f;
    const float cy0 = 1.0f - (y0 - 0.5f) / sh * 2.0f, cy1 = 1.0f - (y1 - 0.5f) / sh * 2.0f;
    Vtx v[4] = {{cx0, cy0, 0, 1, 0, 0}, {cx1, cy0, 0, 1, 1, 0}, {cx0, cy1, 0, 1, 0, 1}, {cx1, cy1, 0, 1, 1, 1}};
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vtx));
    d->SetTexture(0, 0);
    d->SetTexture(1, 0);
    if (rt) { o_SetRenderTarget(d, 0, rt); rt->Release(); }
    o_SetDepthStencilSurface(d, ds);
    if (ds) ds->Release();
    g_b.sb->Apply();
    g_internal = false;
}

// dof.inc H_DofScene: the 3D scene is done (after the depth of field) in the target bound now.
static void Cc_SceneEnd() {
    const int view = g_cc.view;
    if (g_internal || g_cc.failed || view < 0 || view > 3 || CcNeutral(view)) return;
    IDirect3DDevice9* d = g_dof.dev ? g_dof.dev : g_b.dev;
    if (!d || !Common_Ensure(d)) return;
    IDirect3DSurface9 *rt = 0, *bb = 0, *ds = 0;
    D3DSURFACE_DESC td, bd;
    const bool got = SUCCEEDED(d->GetRenderTarget(0, &rt)) && rt &&
                     SUCCEEDED(d->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb &&
                     SUCCEEDED(bb->GetDesc(&bd)) && SUCCEEDED(rt->GetDesc(&td));
    REL(bb);
    if (rt) rt->Release();                              // (the device keeps it alive)
    if (!got || td.Width != bd.Width || td.Height != bd.Height) return;   // (a scene drawn into a texture)
    g_internal = true;
    if (g_cc.dev != d) { Cc_OnRelease(false); g_cc.dev = d; }
    if (!g_cc.ps && !MakePS(d, HLSL_COLOR_CORRECTION, &g_cc.ps)) {
        g_cc.failed = 1;
        g_internal = false;
        RLog("color correction: shader not made, off");
        return;
    }
    if (g_cc.copy && (g_cc.w != td.Width || g_cc.h != td.Height || g_cc.fmt != td.Format)) { REL(g_cc.copySurf); REL(g_cc.copy); }
    if (!g_cc.copy) {
        if (FAILED(d->CreateTexture(td.Width, td.Height, 1, D3DUSAGE_RENDERTARGET, td.Format, D3DPOOL_DEFAULT,
                                    &g_cc.copy, 0)) ||
            FAILED(g_cc.copy->GetSurfaceLevel(0, &g_cc.copySurf))) {
            REL(g_cc.copy);
            g_internal = false;
            static int s_logged;
            if (!s_logged++) RLog("color correction: no copy of the scene (format %d)", (int)td.Format);
            return;
        }
        g_cc.w = td.Width; g_cc.h = td.Height; g_cc.fmt = td.Format;
    }
    if (FAILED(o_StretchRect(d, rt, 0, g_cc.copySurf, 0, D3DTEXF_NONE))) { g_internal = false; return; }
    d->GetDepthStencilSurface(&ds);
    g_b.sb->Capture();
    SetCommonState(d);
    float c[8];
    CcConstants(c, g_cfg.ccExposure[view], g_cfg.ccGamma[view], g_cfg.ccContrast[view], g_cfg.ccSaturation[view],
                g_cfg.ccTemperature[view]);
    d->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
    d->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    const HRESULT hr = Pass(rt, td.Width, td.Height, g_cc.ps, g_cc.copy, 0, c, 2);
    d->SetTexture(0, 0);
    d->SetTexture(1, 0);
    o_SetRenderTarget(d, 0, rt);                        // first: it resets the viewport
    o_SetDepthStencilSurface(d, ds);
    if (ds) ds->Release();
    g_b.sb->Apply();
    g_internal = false;
    if (FAILED(hr)) {
        static int s_logged;
        if (!s_logged++) RLog("color correction: drawing it failed (%08lX)", (unsigned long)hr);
    }
}
