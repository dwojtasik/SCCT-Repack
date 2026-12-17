// ------------------------------------------------------------------------------------------------
// pyramid.inc - [Pyramid] Size: scales the game's coarse glow pyramid (the 256x256 / 128x128 levels
// used by bloom and the vision modes) by Size / 256. Patched in memory when Direct3D is created;
// sites already changed by another mod (e.g. the widescreen fix) are left untouched.
// ------------------------------------------------------------------------------------------------
#include "pyramid_sites.h"

// [Pyramid] ReduceThermalBlooming=1: the thermal vision sum (0x10C96C60, called at 0x10C9C31E from 0x10C9C1C0) is marked so its two
// stock coarse levels can be rebuilt at the pyramid size (GetThermalLevel, glow_fix.inc). Left alone
// when another mod (Enhanced SCCT without OverrideBloomAndPyramid) owns the call.
static const DWORD SITE_THERMAL_SUM = 0x10C9C31E, FUNC_THERMAL_SUM = 0x10C96C60;
typedef void (__thiscall* ThermalSum_t)(void*);

static void __fastcall H_ThermalSum(void* ri, void*) {
    g_thermalSum = true;
    ((ThermalSum_t)VA(FUNC_THERMAL_SUM))(ri);
    g_thermalSum = false;
}

static void ApplyThermalSumHook() {
    const BYTE call[1] = {0xE8};
    if (Check(SITE_THERMAL_SUM, call, 1) && Rel32Target(SITE_THERMAL_SUM) == (DWORD)(void*)H_ThermalSum) return;
    if (!g_cfg.reduceThermalBloom || !g_cfg.enabled || !g_cfg.smoothUpsample || g_cfg.pyramidSize <= 256) return;
    if (!Check(SITE_THERMAL_SUM, call, 1) || Rel32Target(SITE_THERMAL_SUM) != VA(FUNC_THERMAL_SUM)) {
        RLog("pyramid: thermal vision sum call changed by another mod, its glow levels left stock");
        return;
    }
    PatchRel32(SITE_THERMAL_SUM, 0xE8, (void*)H_ThermalSum);
    RLog("pyramid: thermal vision coarse glow levels at %d / %d", g_cfg.pyramidSize / 4, g_cfg.pyramidSize / 8);
}

// A site's value at a pyramid size (256: stock).
static DWORD PyramidValue(const PyrSite& s, int size) {
    const float k = size / 256.0f;
    DWORD v = s.stock;
    float f;
    memcpy(&f, &v, 4);
    switch (s.cls) {
        case 0: v = (DWORD)size; break;
        case 1: v = (DWORD)(size / 2); break;
        case 2: f = f * k; memcpy(&v, &f, 4); break;
        case 3: f = f / k; memcpy(&v, &f, 4); break;
        case 4: f = (f - 1.0f) / k + 1.0f; memcpy(&v, &f, 4); break;
    }
    return size == 256 ? s.stock : v;
}

static int g_pyrApplied = 256;   // the size the sites are at
static bool g_pyrReady;          // the glow is ours (the sites set at start-up)

static void ApplyPyramidSize(int size) {
    if (size < 16 || size > 8192 || size == g_pyrApplied) return;
    int done = 0, left = 0;
    char leftAt[160] = "";
    for (const PyrSite& s : g_pyrSites) {
        const DWORD cur = *(DWORD*)VA(s.va);
        if (cur != s.stock && cur != PyramidValue(s, g_pyrApplied)) {   // changed by another mod (e.g. widescreen fix): leave it
            if (left++ < 8) {
                size_t l = strlen(leftAt);
                _snprintf(leftAt + l, sizeof leftAt - l, " %08lX", (unsigned long)s.va);
                leftAt[sizeof leftAt - 1] = 0;
            }
            continue;
        }
        done++;
        const DWORD v = PyramidValue(s, size);
        WriteMem(VA(s.va), &v, 4);
    }
    g_pyrApplied = size;
    RLog("pyramid: size %d, %d sites set, %d changed by another mod and left%s", size, done, left, leftAt);
}
