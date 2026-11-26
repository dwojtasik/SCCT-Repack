// device_reset.inc - keeps the Direct3D device (and every shader) across alt-tab / mode changes.
//
// The game destroys the device when it is lost (alt-tab in fullscreen) or the resolution changes,
// creates a new one, creates all its shaders again and, with Shader Model 3, runs the shader
// precache ("Caching shaders") once more. The editor build of the same renderer resets the device
// instead (UD3D9RenderDevice::SetRes 0x10C8BDBE: GIsEditor ? reset 0x10C8A870 : destroy 0x10C8A8B0).
// The destroy calls of SetRes are redirected to the reset:
//   - the release of the shaders and vertex declarations (0x10C83270, called by the device release
//     0x10C8A2E0) is skipped: they survive IDirect3DDevice9::Reset;
//   - after the reset, SetRes does not create them again (0x10C83060 and the pixel shader loops
//     that follow it), and the precache flag (+4CC8h, set again by 0x10C82BE0) gets back the value
//     it had before: a precache still pending (first start) runs, a finished one is not repeated;
//   - the FPU is set back to 53-bit precision, as SetRes does after CreateDevice (0x10C8BE05):
//     Direct3D (no D3DCREATE_FPU_PRESERVE) leaves it at 24 bits, and the game timer loses its
//     precision with it;
//   - if Reset fails, the game has released the device: the kept shaders are released then, and
//     SetRes creates a new device exactly as before.

static const DWORD SR_FUNC_RESET       = 0x10C8A870;   // thiscall(D3DPRESENT_PARAMETERS*): release, Reset
static const DWORD SR_FUNC_DESTROY     = 0x10C8A8B0;   // thiscall: release, IDirect3DDevice9::Release
static const DWORD SR_FUNC_REL_SHADERS = 0x10C83270;   // thiscall: shaders, declarations, fragment caches
static const DWORD SR_FUNC_CREATE      = 0x10C83060;   // thiscall: vertex shaders and declarations
static const DWORD SR_SITE_REL_SHADERS = 0x10C8A3B5;
static const DWORD SR_SITE_DESTROY[2]  = {0x10C8BDDF, 0x10CA3F1C};
static const DWORD SR_SITE_CREATE[2]   = {0x10C8BE3C, 0x10CA3F7B};
static const DWORD SR_SKIP_TO[2]       = {0x10C8BF25, 0x10CA405A};   // after the pixel shader loops
static const DWORD SR_PP_SETRES        = 0x1122FF48;   // present parameters of the first SetRes
static const int   SR_DEV              = 0x4D3C;       // IDirect3DDevice9*

extern "C" {
    DWORD g_srResetFn, g_srRelShFn, g_srCreateFn, g_srPP1;
    DWORD g_srRet[2], g_srSkip[2];
    int   g_srInReset;     // inside the redirected reset: keep shaders
    int   g_srKept;        // the game's shaders were kept: SetRes must not create them
    int   g_srPrecache;    // the precache flag before the reset
    void  SrDestroy1Thunk();
    void  SrDestroy2Thunk();
    void  SrRelShThunk();
    void  SrCreateThunk();
}

typedef void (__attribute__((thiscall)) *SrThisFn)(void*);

// Called after the reset (successful or not). this = render device.
extern "C" void __stdcall SrAfterReset_C(BYTE* self) {
    g_srInReset = 0;
    if (*(void**)(self + SR_DEV)) {                  // Reset succeeded: shaders stay
        _controlfp(_PC_53, _MCW_PC);
        return;
    }
    RLog("device: Reset failed, creating a new device");
    if (g_srKept) { g_srKept = 0; ((SrThisFn)g_srRelShFn)(self); }
    Common_Release();                                // own shaders belong to the released device
}

asm(
    ".text\n"
    ".globl _SrDestroy1Thunk\n"
    "_SrDestroy1Thunk:\n"                 // replaces call destroy (thiscall, no args)
    "    pushl _g_srPP1\n"
    "    call _SrResetCall\n"
    "    ret\n"
    ".globl _SrDestroy2Thunk\n"
    "_SrDestroy2Thunk:\n"                 // present parameters at this + 4CFCh
    "    leal 0x4CFC(%ecx), %eax\n"
    "    pushl %eax\n"
    "    call _SrResetCall\n"
    "    ret\n"
    "_SrResetCall:\n"                     // thiscall(pp), ret 4
    "    movl $1, _g_srInReset\n"
    "    pushl %ecx\n"
    "    pushl 8(%esp)\n"
    "    call *_g_srResetFn\n"
    "    call _SrAfterReset_C@4\n"        // takes the saved this
    "    ret $4\n"
    ".globl _SrRelShThunk\n"
    "_SrRelShThunk:\n"                    // replaces call 0x10C83270 in the device release
    "    cmpl $0, _g_srInReset\n"
    "    jne 1f\n"
    "    jmp *_g_srRelShFn\n"
    "1:  movl $1, _g_srKept\n"
    "    movzbl 0x4CC8(%ecx), %eax\n"
    "    movl %eax, _g_srPrecache\n"
    "    movl $0, 0x74D4(%ecx)\n"        // current fragment shader state, cleared as 0x10C832E2 does
    "    movl $0, 0x74D8(%ecx)\n"
    "    ret\n"
    ".globl _SrCreateThunk\n"
    "_SrCreateThunk:\n"                   // replaces call 0x10C83060 in SetRes
    "    cmpl $0, _g_srKept\n"
    "    jne 1f\n"
    "    jmp *_g_srCreateFn\n"
    "1:  movl $0, _g_srKept\n"
    "    movl _g_srPrecache, %eax\n"
    "    movb %al, 0x4CC8(%ecx)\n"        // precache flag as before the reset
    "    movl (%esp), %eax\n"
    "    cmpl _g_srRet, %eax\n"
    "    jne 2f\n"
    "    movl _g_srSkip, %eax\n"
    "    movl %eax, (%esp)\n"
    "    ret\n"
    "2:  cmpl _g_srRet+4, %eax\n"
    "    jne 3f\n"
    "    movl _g_srSkip+4, %eax\n"
    "    movl %eax, (%esp)\n"
    "3:  ret\n"
);

// glow_fix.inc H_CreateDevice: a new device needs every shader.
static void DeviceReset_OnCreateDevice() { g_srKept = 0; g_srInReset = 0; }

static void ApplyDeviceResetHooks() {
    const BYTE call[1] = {0xE8};
    const BYTE ret0[2] = {0x8B, 0xFD};                     // mov edi, ebp
    const BYTE ret1[5] = {0xBF, 0x01, 0x00, 0x00, 0x00};   // mov edi, 1
    const BYTE skip0[3] = {0x8B, 0xCE, 0xE8};              // mov ecx, esi; call
    const BYTE skip1[4] = {0x8B, 0x5C, 0x24, 0x7C};        // mov ebx, [esp+7Ch]
    bool ok = Check(SR_SITE_REL_SHADERS, call, 1) && Rel32Target(SR_SITE_REL_SHADERS) == VA(SR_FUNC_REL_SHADERS);
    for (int k = 0; k < 2; k++) {
        ok = ok && Check(SR_SITE_DESTROY[k], call, 1) && Rel32Target(SR_SITE_DESTROY[k]) == VA(SR_FUNC_DESTROY);
        ok = ok && Check(SR_SITE_CREATE[k], call, 1) && Rel32Target(SR_SITE_CREATE[k]) == VA(SR_FUNC_CREATE);
    }
    ok = ok && Check(SR_SITE_CREATE[0] + 5, ret0, 2) && Check(SR_SITE_CREATE[1] + 5, ret1, 5) &&
         Check(SR_SKIP_TO[0], skip0, 3) && Check(SR_SKIP_TO[1], skip1, 4);
    if (!ok) { RLog("device: reset sites not matching (alt-tab recreates the device)"); return; }
    g_srResetFn = VA(SR_FUNC_RESET);
    g_srRelShFn = VA(SR_FUNC_REL_SHADERS);
    g_srCreateFn = VA(SR_FUNC_CREATE);
    g_srPP1 = VA(SR_PP_SETRES);
    for (int k = 0; k < 2; k++) {
        g_srRet[k] = VA(SR_SITE_CREATE[k] + 5);
        g_srSkip[k] = VA(SR_SKIP_TO[k]);
    }
    PatchRel32(SR_SITE_REL_SHADERS, 0xE8, (void*)SrRelShThunk);
    PatchRel32(SR_SITE_DESTROY[0], 0xE8, (void*)SrDestroy1Thunk);
    PatchRel32(SR_SITE_DESTROY[1], 0xE8, (void*)SrDestroy2Thunk);
    PatchRel32(SR_SITE_CREATE[0], 0xE8, (void*)SrCreateThunk);
    PatchRel32(SR_SITE_CREATE[1], 0xE8, (void*)SrCreateThunk);
}
