// freecam_render_tweaker.cpp - Sleeping Dogs RenderTweaker & Camera-Mod ports for Triad Wars.
//
// Ports compatible renderer, HUD, and gameplay camera features from
// sneakyevil/SD-RenderTweaker and SDmodding/Camera-Mod onto retail TriadWars.exe (x64,
// SHA-256 6bd58dbdea8f8acb4d76c24eccff77c14cdd8652408f25c38f7ab8bcb832cf7b).
#define WIN32_LEAN_AND_MEAN
#include "freecam_render_tweaker.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "log.h"

namespace tw {
namespace game {
namespace {

// ---- Verified TriadWars.exe RVAs --------------------------------------------
// Render::gRenderFrameFeatures (13 consecutive bools at 0x2282d90):
//   +0  mWorld                       (init 1)
//   +1  mScenery                     (init 1)
//   +2  mWireframeScenery            (init 0)
//   +3  mLights                      (init 1)
//   +4  mAlternateGradientBackground (init 0)
//   +5  mPostFX                      (init 1)
//   +6  mUI                          (init 1)
//   +7  mDOF                         (init 1)
//   +8  mAO                          (init 1)
//   +9  mMotionBlur                  (init 1)
//   +10 mFullResolutionScale         (init 1)
//   +11 mForceSceneryDoubleSided     (init 0)
//   +12 mExtra                       (init 1)
constexpr uintptr_t kRvaRenderFeatures    = 0x2282d90;
constexpr uintptr_t kRvaRenderWater       = 0x228293e;  // uint8_t bool
constexpr uintptr_t kRvaRenderLodScale    = 0x2282944;  // float (default 30.0f)
constexpr uintptr_t kRvaRenderExterior    = 0x228294c;  // int32_t (default 1)

constexpr uintptr_t kRvaHudShouldRender   = 0x22f49d8;  // uint8_t bool
constexpr uintptr_t kRvaHudMinimap        = 0x22f49da;  // uint8_t bool
constexpr uintptr_t kRvaHudDamageInd      = 0x22f49db;  // uint8_t bool
constexpr uintptr_t kRvaHudHealthBarHide  = 0x25afd0c;  // uint8_t bool (1 = hidden)

constexpr uintptr_t kRvaGameCamTypeUid    = 0x22d45c4;  // uint32_t GameCameraComponent UID

// Functions:
constexpr uintptr_t kRvaGetRenderFeatures = 0x056310;
constexpr uintptr_t kRvaDirectorInstance  = 0x0cf9d0;
constexpr uintptr_t kRvaFindComponent     = 0x1c8ae0;
constexpr uintptr_t kRvaSetFovSpring      = 0x3ff620;
constexpr uintptr_t kRvaResetDof          = 0x401860;
constexpr uintptr_t kRvaSetMinimapVisible = 0x6bd690;

struct PrologueSig {
    uintptr_t rva;
    uint8_t bytes[8];
};

const PrologueSig kSignatures[] = {
    { kRvaGetRenderFeatures, { 0x48, 0x8d, 0x05, 0x79, 0xca, 0x22, 0x02, 0xc3 } },
    { kRvaDirectorInstance,  { 0x48, 0x8b, 0x05, 0x79, 0x07, 0x31, 0x02, 0xc3 } },
    { kRvaFindComponent,     { 0x44, 0x8b, 0x49, 0x60, 0x44, 0x8b, 0xda, 0x45 } },
    { kRvaSetFovSpring,      { 0x48, 0x83, 0xec, 0x38, 0xf3, 0x0f, 0x10, 0x05 } },
    { kRvaResetDof,          { 0xc6, 0x81, 0x50, 0x05, 0x00, 0x00, 0x01, 0xc7 } },
    { kRvaSetMinimapVisible, { 0x48, 0x83, 0xec, 0x68, 0x48, 0xc7, 0x44, 0x24 } },
};

uintptr_t Base() {
    return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
}

bool Readable(const void* ptr, size_t size) {
    if (!ptr || !size) return false;
    uintptr_t at = reinterpret_cast<uintptr_t>(ptr);
    uintptr_t end = at + size;
    if (end < at) return false;
    while (at < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(at), &mbi, sizeof mbi)) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= at) return false;
        at = next;
    }
    return true;
}

template <typename Fn>
Fn FnAt(uintptr_t rva) {
    return reinterpret_cast<Fn>(Base() + rva);
}

int g_verifiedState = 0;

bool Verified() {
    if (g_verifiedState != 0) return g_verifiedState > 0;
    const uintptr_t b = Base();
    if (!b) return false;
    for (const auto& sig : kSignatures) {
        const void* addr = reinterpret_cast<const void*>(b + sig.rva);
        if (!Readable(addr, sizeof sig.bytes) ||
            std::memcmp(addr, sig.bytes, sizeof sig.bytes) != 0) {
            g_verifiedState = -1;
            TW_Log("RenderTweaker: signature mismatch at RVA 0x%llX",
                   static_cast<unsigned long long>(sig.rva));
            return false;
        }
    }
    g_verifiedState = 1;
    return true;
}

// ---- Startup snapshot + live cached state -----------------------------------
struct DefaultsSnapshot {
    bool captured = false;
    uint8_t features[13] = { 1, 1, 0, 1, 0, 1, 1, 1, 1, 1, 1, 0, 1 };
    uint8_t water = 1;
    float lodScale = 30.0f;
    int32_t exterior = 1;
    uint8_t hudRender = 1;
    uint8_t minimap = 1;
    uint8_t damageInd = 1;
    uint8_t healthBarHide = 0;
};

DefaultsSnapshot g_defaults;

bool  g_fovOverride = false;
float g_gameplayFov = 55.0f;
float g_defaultGameplayFov = 55.0f;
bool  g_capturedFov = false;

bool  g_cachedHud = true;
bool  g_cachedMinimap = true;
bool  g_cachedHealthBar = true;
bool  g_cachedDamageInd = true;
float g_cachedLodScale = 30.0f;
bool  g_cachedFeatures[static_cast<int>(RenderFeature::Count)] = {
    true,   // PostFX
    true,   // DepthOfField
    true,   // AmbientOcclusion
    true,   // MotionBlur
    true,   // DynamicLights
    true,   // Scenery
    false,  // WireframeScenery
    false,  // DoubleSidedScenery
    true,   // FullResolutionScale
    true,   // WaterSurface
    true,   // ExteriorWorld
};

uint8_t* ResolveGameCameraComponent(uintptr_t b) {
    using DirFn = uint8_t*(__fastcall*)();
    uint8_t* dir = FnAt<DirFn>(kRvaDirectorInstance)();
    if (!Readable(dir, 0x58)) return nullptr;
    auto* cur = *reinterpret_cast<uint8_t**>(dir + 0x50);
    if (!Readable(cur, 0x30)) return nullptr;
    void* camObj = *reinterpret_cast<void**>(cur + 0x28);
    if (!Readable(camObj, 0x70)) return nullptr;
    if (!Readable(reinterpret_cast<const void*>(b + kRvaGameCamTypeUid), 4)) return nullptr;
    const uint32_t uid = *reinterpret_cast<uint32_t*>(b + kRvaGameCamTypeUid);
    using FindFn = uint8_t*(__fastcall*)(void*, uint32_t);
    uint8_t* comp = FnAt<FindFn>(kRvaFindComponent)(camObj, uid);
    return Readable(comp, 0x5a0) ? comp : nullptr;
}

bool SehApplyGameplayFov(float degrees) {
    const uintptr_t b = Base();
    __try {
        uint8_t* cam = ResolveGameCameraComponent(b);
        if (!cam) return false;
        uint8_t* spring = cam + 0x570;
        if (!g_capturedFov) {
            const float cur = *reinterpret_cast<float*>(spring + 0x1c);
            if (std::isfinite(cur) && cur >= 25.0f && cur <= 115.0f) {
                g_defaultGameplayFov = cur;
                g_capturedFov = true;
            }
        }
        using SpringFn = void(__fastcall*)(void*);
        *reinterpret_cast<float*>(spring + 0x1c) = degrees;
        FnAt<SpringFn>(kRvaSetFovSpring)(spring);
        *reinterpret_cast<uint32_t*>(spring + 0x04) = 0;
        *reinterpret_cast<float*>(spring + 0x18) = *reinterpret_cast<float*>(spring + 0x1c);
        *reinterpret_cast<float*>(spring + 0x20) = *reinterpret_cast<float*>(spring + 0x24);
        FnAt<SpringFn>(kRvaSetFovSpring)(spring);
        *reinterpret_cast<uint32_t*>(spring + 0x04) = 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void SehResetDof() {
    const uintptr_t b = Base();
    __try {
        uint8_t* cam = ResolveGameCameraComponent(b);
        if (!cam) return;
        using ResetDofFn = void(__fastcall*)(void*);
        FnAt<ResetDofFn>(kRvaResetDof)(cam);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void SehCaptureDefaultsOnce() {
    if (g_defaults.captured) return;
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaRenderFeatures), 13)) return;
        std::memcpy(g_defaults.features, reinterpret_cast<const void*>(b + kRvaRenderFeatures), 13);
        if (Readable(reinterpret_cast<const void*>(b + kRvaRenderWater), 1))
            g_defaults.water = *reinterpret_cast<uint8_t*>(b + kRvaRenderWater);
        if (Readable(reinterpret_cast<const void*>(b + kRvaRenderLodScale), 4))
            g_defaults.lodScale = *reinterpret_cast<float*>(b + kRvaRenderLodScale);
        if (Readable(reinterpret_cast<const void*>(b + kRvaRenderExterior), 4))
            g_defaults.exterior = *reinterpret_cast<int32_t*>(b + kRvaRenderExterior);
        if (Readable(reinterpret_cast<const void*>(b + kRvaHudShouldRender), 4)) {
            g_defaults.hudRender = *reinterpret_cast<uint8_t*>(b + kRvaHudShouldRender);
            g_defaults.minimap   = *reinterpret_cast<uint8_t*>(b + kRvaHudMinimap);
            g_defaults.damageInd = *reinterpret_cast<uint8_t*>(b + kRvaHudDamageInd);
        }
        if (Readable(reinterpret_cast<const void*>(b + kRvaHudHealthBarHide), 1))
            g_defaults.healthBarHide = *reinterpret_cast<uint8_t*>(b + kRvaHudHealthBarHide);
        g_defaults.captured = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void SehRefreshStates() {
    const uintptr_t b = Base();
    __try {
        if (Readable(reinterpret_cast<const void*>(b + kRvaRenderFeatures), 13)) {
            const auto* rf = reinterpret_cast<const uint8_t*>(b + kRvaRenderFeatures);
            g_cachedFeatures[static_cast<int>(RenderFeature::Scenery)]             = (rf[1] != 0);
            g_cachedFeatures[static_cast<int>(RenderFeature::WireframeScenery)]    = (rf[2] != 0);
            g_cachedFeatures[static_cast<int>(RenderFeature::DynamicLights)]       = (rf[3] != 0);
            g_cachedFeatures[static_cast<int>(RenderFeature::PostFX)]              = (rf[5] != 0);
            g_cachedFeatures[static_cast<int>(RenderFeature::DepthOfField)]        = (rf[7] != 0);
            g_cachedFeatures[static_cast<int>(RenderFeature::AmbientOcclusion)]    = (rf[8] != 0);
            g_cachedFeatures[static_cast<int>(RenderFeature::MotionBlur)]          = (rf[9] != 0);
            g_cachedFeatures[static_cast<int>(RenderFeature::FullResolutionScale)] = (rf[10] != 0);
            g_cachedFeatures[static_cast<int>(RenderFeature::DoubleSidedScenery)]  = (rf[11] != 0);
        }
        if (Readable(reinterpret_cast<const void*>(b + kRvaRenderWater), 1)) {
            g_cachedFeatures[static_cast<int>(RenderFeature::WaterSurface)] =
                (*reinterpret_cast<const uint8_t*>(b + kRvaRenderWater) != 0);
        }
        if (Readable(reinterpret_cast<const void*>(b + kRvaRenderExterior), 4)) {
            g_cachedFeatures[static_cast<int>(RenderFeature::ExteriorWorld)] =
                (*reinterpret_cast<const int32_t*>(b + kRvaRenderExterior) != 0);
        }
        if (Readable(reinterpret_cast<const void*>(b + kRvaRenderLodScale), 4)) {
            const float lod = *reinterpret_cast<const float*>(b + kRvaRenderLodScale);
            if (std::isfinite(lod)) g_cachedLodScale = std::clamp(lod, 5.0f, 120.0f);
        }
        if (Readable(reinterpret_cast<const void*>(b + kRvaHudShouldRender), 4)) {
            const bool ui = Readable(reinterpret_cast<const void*>(b + kRvaRenderFeatures + 6), 1)
                                ? (*reinterpret_cast<const uint8_t*>(b + kRvaRenderFeatures + 6) != 0)
                                : true;
            g_cachedHud = (*reinterpret_cast<const uint8_t*>(b + kRvaHudShouldRender) != 0) && ui;
            g_cachedMinimap = (*reinterpret_cast<const uint8_t*>(b + kRvaHudMinimap) != 0);
            g_cachedDamageInd = (*reinterpret_cast<const uint8_t*>(b + kRvaHudDamageInd) != 0);
        }
        if (Readable(reinterpret_cast<const void*>(b + kRvaHudHealthBarHide), 1)) {
            g_cachedHealthBar = (*reinterpret_cast<const uint8_t*>(b + kRvaHudHealthBarHide) == 0);
        }
        if (!g_fovOverride) {
            if (uint8_t* cam = ResolveGameCameraComponent(b)) {
                const float cur = *reinterpret_cast<const float*>(cam + 0x570 + 0x1c);
                if (std::isfinite(cur) && cur >= 25.0f && cur <= 115.0f) {
                    if (!g_capturedFov) {
                        g_defaultGameplayFov = cur;
                        g_capturedFov = true;
                    }
                    g_gameplayFov = cur;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

bool SehWriteHud(bool visible) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaHudShouldRender), 1) ||
            !Readable(reinterpret_cast<const void*>(b + kRvaRenderFeatures + 6), 1))
            return false;
        *reinterpret_cast<uint8_t*>(b + kRvaHudShouldRender) = visible ? 1 : 0;
        *reinterpret_cast<uint8_t*>(b + kRvaRenderFeatures + 6) = visible ? 1 : 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehWriteMinimap(bool visible) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + kRvaHudMinimap), 1)) return false;
        using SetMinimapFn = void(__fastcall*)(bool);
        FnAt<SetMinimapFn>(kRvaSetMinimapVisible)(visible);
        *reinterpret_cast<uint8_t*>(b + kRvaHudMinimap) = visible ? 1 : 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehWriteByte(uintptr_t rva, uint8_t val) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + rva), 1)) return false;
        *reinterpret_cast<uint8_t*>(b + rva) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehWriteInt32(uintptr_t rva, int32_t val) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + rva), 4)) return false;
        *reinterpret_cast<int32_t*>(b + rva) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SehWriteFloat(uintptr_t rva, float val) {
    const uintptr_t b = Base();
    __try {
        if (!Readable(reinterpret_cast<const void*>(b + rva), 4)) return false;
        *reinterpret_cast<float*>(b + rva) = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

const char* FeatureLabel(RenderFeature feat) {
    switch (feat) {
    case RenderFeature::PostFX:              return "Post-processing (PostFX)";
    case RenderFeature::DepthOfField:        return "Depth of field (DOF)";
    case RenderFeature::AmbientOcclusion:    return "Ambient occlusion (AO)";
    case RenderFeature::MotionBlur:          return "Motion blur";
    case RenderFeature::DynamicLights:       return "Dynamic lights";
    case RenderFeature::Scenery:             return "World scenery";
    case RenderFeature::WireframeScenery:    return "Wireframe scenery";
    case RenderFeature::DoubleSidedScenery:  return "Double-sided scenery";
    case RenderFeature::FullResolutionScale: return "Native 100% render scale";
    case RenderFeature::WaterSurface:        return "Ocean & water surface";
    case RenderFeature::ExteriorWorld:       return "Exterior world";
    default:                                 return "Render feature";
    }
}

}  // namespace

bool RenderTweakerVerified() { return Verified(); }

void RenderTweakerTick() {
    if (!Verified()) return;
    SehCaptureDefaultsOnce();
    if (g_fovOverride) SehApplyGameplayFov(g_gameplayFov);
    SehRefreshStates();
}

// ---- Gameplay Camera --------------------------------------------------------

bool RenderGameplayFovOverride() { return g_fovOverride; }

std::string RenderSetGameplayFovOverride(bool on) {
    if (!Verified()) return "Gameplay FOV: executable mismatch";
    g_fovOverride = on;
    if (on) {
        SehApplyGameplayFov(g_gameplayFov);
        char buf[80];
        std::snprintf(buf, sizeof buf, "Gameplay FOV lock: ON (%.0f deg)",
                      static_cast<double>(g_gameplayFov));
        return buf;
    }
    SehApplyGameplayFov(g_defaultGameplayFov);
    return "Gameplay FOV lock: OFF - game controls FOV again";
}

float RenderGameplayFov() { return g_gameplayFov; }

std::string RenderSetGameplayFov(float degrees) {
    if (!Verified()) return "Gameplay FOV: executable mismatch";
    g_gameplayFov = std::clamp(degrees, 35.0f, 110.0f);
    g_fovOverride = true;
    const bool applied = SehApplyGameplayFov(g_gameplayFov);
    char buf[96];
    std::snprintf(buf, sizeof buf, "Gameplay FOV: %.0f deg%s",
                  static_cast<double>(g_gameplayFov),
                  applied ? " (locked)" : " (queued until in world)");
    return buf;
}

std::string RenderResetGameplayFov() {
    if (!Verified()) return "Gameplay FOV: executable mismatch";
    g_fovOverride = false;
    g_gameplayFov = g_defaultGameplayFov;
    SehApplyGameplayFov(g_defaultGameplayFov);
    char buf[80];
    std::snprintf(buf, sizeof buf, "Gameplay FOV: reset to default (%.0f deg)",
                  static_cast<double>(g_defaultGameplayFov));
    return buf;
}

// ---- HUD Toggles ------------------------------------------------------------

bool RenderHudVisible() { return g_cachedHud; }

std::string RenderSetHudVisible(bool visible) {
    if (!Verified()) return "HUD: executable mismatch";
    SehCaptureDefaultsOnce();
    if (!SehWriteHud(visible)) return "HUD: unavailable";
    g_cachedHud = visible;
    return visible ? "HUD overlay: visible" : "HUD overlay: hidden";
}

bool RenderMinimapVisible() { return g_cachedMinimap; }

std::string RenderSetMinimapVisible(bool visible) {
    if (!Verified()) return "Minimap: executable mismatch";
    SehCaptureDefaultsOnce();
    if (!SehWriteMinimap(visible)) return "Minimap: unavailable";
    g_cachedMinimap = visible;
    return visible ? "Minimap: visible" : "Minimap: hidden";
}

bool RenderHealthBarVisible() { return g_cachedHealthBar; }

std::string RenderSetHealthBarVisible(bool visible) {
    if (!Verified()) return "Health bar: executable mismatch";
    SehCaptureDefaultsOnce();
    if (!SehWriteByte(kRvaHudHealthBarHide, visible ? 0 : 1)) return "Health bar: unavailable";
    g_cachedHealthBar = visible;
    return visible ? "Health meter: visible" : "Health meter: hidden";
}

bool RenderDamageIndicators() { return g_cachedDamageInd; }

std::string RenderSetDamageIndicators(bool visible) {
    if (!Verified()) return "Damage indicators: executable mismatch";
    SehCaptureDefaultsOnce();
    if (!SehWriteByte(kRvaHudDamageInd, visible ? 1 : 0)) return "Damage indicators: unavailable";
    g_cachedDamageInd = visible;
    return visible ? "Damage indicators: visible" : "Damage indicators: hidden";
}

// ---- Renderer Feature Toggles & LOD -----------------------------------------

bool RenderFeatureEnabled(RenderFeature feat) {
    const int idx = static_cast<int>(feat);
    if (idx < 0 || idx >= static_cast<int>(RenderFeature::Count)) return false;
    return g_cachedFeatures[idx];
}

std::string RenderSetFeatureEnabled(RenderFeature feat, bool enabled) {
    if (!Verified()) return "Renderer: executable mismatch";
    SehCaptureDefaultsOnce();
    bool ok = false;
    const uint8_t bval = enabled ? 1 : 0;
    switch (feat) {
    case RenderFeature::Scenery:
        ok = SehWriteByte(kRvaRenderFeatures + 1, bval);
        break;
    case RenderFeature::WireframeScenery:
        ok = SehWriteByte(kRvaRenderFeatures + 2, bval);
        break;
    case RenderFeature::DynamicLights:
        ok = SehWriteByte(kRvaRenderFeatures + 3, bval);
        break;
    case RenderFeature::PostFX:
        ok = SehWriteByte(kRvaRenderFeatures + 5, bval);
        break;
    case RenderFeature::DepthOfField:
        ok = SehWriteByte(kRvaRenderFeatures + 7, bval);
        if (ok && !enabled) SehResetDof();
        break;
    case RenderFeature::AmbientOcclusion:
        ok = SehWriteByte(kRvaRenderFeatures + 8, bval);
        break;
    case RenderFeature::MotionBlur:
        ok = SehWriteByte(kRvaRenderFeatures + 9, bval);
        break;
    case RenderFeature::FullResolutionScale:
        ok = SehWriteByte(kRvaRenderFeatures + 10, bval);
        break;
    case RenderFeature::DoubleSidedScenery:
        ok = SehWriteByte(kRvaRenderFeatures + 11, bval);
        break;
    case RenderFeature::WaterSurface:
        ok = SehWriteByte(kRvaRenderWater, bval);
        break;
    case RenderFeature::ExteriorWorld:
        ok = SehWriteInt32(kRvaRenderExterior, enabled ? 1 : 0);
        break;
    default:
        break;
    }
    if (!ok) return std::string(FeatureLabel(feat)) + ": unavailable";
    g_cachedFeatures[static_cast<int>(feat)] = enabled;
    return std::string(FeatureLabel(feat)) + (enabled ? ": ON" : ": OFF");
}

float RenderLodScale() { return g_cachedLodScale; }

std::string RenderSetLodScale(float scale) {
    if (!Verified()) return "LOD distance: executable mismatch";
    SehCaptureDefaultsOnce();
    const float clamped = std::clamp(scale, 5.0f, 120.0f);
    if (!SehWriteFloat(kRvaRenderLodScale, clamped)) return "LOD distance: unavailable";
    g_cachedLodScale = clamped;
    char buf[80];
    std::snprintf(buf, sizeof buf, "LOD distance scale: %.0f (default %.0f)",
                  static_cast<double>(clamped), static_cast<double>(g_defaults.lodScale));
    return buf;
}

std::string RenderResetAll() {
    if (!Verified()) return "Render reset: executable mismatch";
    SehCaptureDefaultsOnce();
    const uintptr_t b = Base();
    __try {
        if (Readable(reinterpret_cast<const void*>(b + kRvaRenderFeatures), 13))
            std::memcpy(reinterpret_cast<void*>(b + kRvaRenderFeatures), g_defaults.features, 13);
        SehWriteByte(kRvaRenderWater, g_defaults.water);
        SehWriteFloat(kRvaRenderLodScale, g_defaults.lodScale);
        SehWriteInt32(kRvaRenderExterior, g_defaults.exterior);
        SehWriteByte(kRvaHudShouldRender, g_defaults.hudRender);
        SehWriteMinimap(g_defaults.minimap != 0);
        SehWriteByte(kRvaHudDamageInd, g_defaults.damageInd);
        SehWriteByte(kRvaHudHealthBarHide, g_defaults.healthBarHide);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    g_fovOverride = false;
    g_gameplayFov = g_defaultGameplayFov;
    SehApplyGameplayFov(g_defaultGameplayFov);
    SehRefreshStates();
    return "Render & HUD: all settings restored to defaults";
}

}  // namespace game
}  // namespace tw
