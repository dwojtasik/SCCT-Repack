// Smoke in front of mirrors, glass and lights ([Fixes] FixParticleSorting).
// The level's translucent actors (actor +28h flag 2000000h: the smoke grenade's emitters, the
// fake mirrors and glass panes with their translucent materials...) are put in 17 groups (actor
// byte +236h) and drawn after everything else, each group far to near: sorted by the depth of the
// actor's origin (render info +48h, the actor at +0), then pushed one by one in front of the list.
// A mirror on a wall has its origin in its middle, the smoke its emitter at the grenade: seen at
// an angle the mirror's origin is the nearer one, so the mirror is drawn over the smoke in front
// of it. Particles and sprites now go after the meshes of their group (among themselves and among
// the meshes the depth order stays): smoke covers what is behind it whatever the angle.
// The glow of lights is built before the translucent things and added at the end: smoke did not
// hide it. Each particle actor drawn in the translucent pass in the normal view (thermal vision
// and EMF see through smoke, night vision has no glow) is flagged for glow_fix.inc, which draws its
// alpha blended draws into a smoke mask the glow is then dimmed by.

static const DWORD PS_SITE_SORT_CMP = 0x10AFB0AF;   // push the compare function of the group sort
static const DWORD PS_FUNC_DEPTH_CMP = 0x10AEF210;  // cdecl(const void*, const void*): by +48h
static const DWORD PS_SITE_DRAW_ITEM = 0x10AF5D6A;  // translucent pass: call DrawItem (the item in ecx)
static const DWORD PS_FUNC_DRAW_ITEM = 0x10ABFCA0;  //   thiscall, 8 arguments
static const int   PS_RENDMAP_NORMAL = 5;           // PlayerController.RendMap: the normal view

typedef void (__attribute__((thiscall)) *PsDrawItemFn)(void*, void*, void*, void*, void*, void*, void*, void*, void*);
static PsDrawItemFn o_PsDrawItem;
static int g_psNormalView;                          // the frame drawn is in the normal view

// DrawType (actor +4Dh): 1 sprite, 4 rope sprite, 5 vertical sprite, 7 sprite played once,
// 10 particles (Emitter).
static int PsIsParticle(const BYTE* item) {
    const BYTE* actor = item ? *(const BYTE* const*)item : 0;
    if (!actor) return 0;
    BYTE t = actor[0x4D];
    return t == 10 || t == 1 || t == 4 || t == 5 || t == 7;
}

// Ascending like the game's (the nearest first; the list is built from it in reverse, so it is
// drawn far to near): particles count as nearer than any mesh.
static int __cdecl PsCompare(const void* a, const void* b) {
    const BYTE* ia = *(const BYTE* const*)a;
    const BYTE* ib = *(const BYTE* const*)b;
    int pa = PsIsParticle(ia), pb = PsIsParticle(ib);
    if (pa != pb) return pa ? -1 : 1;
    float ka = *(const float*)(ia + 0x48), kb = *(const float*)(ib + 0x48);
    return ka > kb ? 1 : (ka < kb ? -1 : 0);
}

static void __attribute__((thiscall)) H_PsDrawItem(void* item, void* a1, void* a2, void* a3, void* a4, void* a5,
                                                    void* a6, void* a7, void* a8) {
    const BYTE* actor = item ? *(const BYTE* const*)item : 0;
    g_psSmokeDraw = g_psNormalView && actor && actor[0x4D] == 10;   // (DrawType: particles)
    o_PsDrawItem(item, a1, a2, a3, a4, a5, a6, a7, a8);
    g_psSmokeDraw = 0;
}

// H_FpCalcView site 0 (first_person.inc): every drawn frame, before the scene.
static void Smoke_OnView(void* ctrl) {
    static void* s_cls;
    static int s_rendOff = -1;
    g_psNormalView = 0;
    if (!g_cfg.fixParticleSorting || !ctrl || !ObjPtrOk(ctrl)) return;
    void* cls = *(void**)((BYTE*)ctrl + 0x24);
    if (cls != s_cls) { s_cls = cls; s_rendOff = BhPropOffset(ctrl, L"RendMap", L"IntProperty"); }
    g_psNormalView = s_rendOff > 0 && *(int*)((BYTE*)ctrl + s_rendOff) == PS_RENDMAP_NORMAL;
}

static void ApplyParticleSortHooks() {
    if (!g_cfg.fixParticleSorting) return;
    const BYTE call[1] = {0xE8};
    if (Check(PS_SITE_DRAW_ITEM, call, 1) && Rel32Target(PS_SITE_DRAW_ITEM) == VA(PS_FUNC_DRAW_ITEM)) {
        o_PsDrawItem = (PsDrawItemFn)VA(PS_FUNC_DRAW_ITEM);
        PatchRel32(PS_SITE_DRAW_ITEM, 0xE8, (void*)H_PsDrawItem);
    } else {
        RLog("Particle sorting: translucent draw at %08lX not the game's own (smoke leaves the glow)",
             (unsigned long)VA(PS_SITE_DRAW_ITEM));
    }
    BYTE stock[5] = {0x68};
    DWORD fn = VA(PS_FUNC_DEPTH_CMP);
    memcpy(stock + 1, &fn, 4);
    if (!Check(PS_SITE_SORT_CMP, stock, 5)) {
        RLog("Particle sorting: group sort at %08lX not the game's own, left as is",
             (unsigned long)VA(PS_SITE_SORT_CMP));
        return;
    }
    DWORD ours = (DWORD)(void*)PsCompare;
    WriteMem(VA(PS_SITE_SORT_CMP) + 1, &ours, 4);
}
