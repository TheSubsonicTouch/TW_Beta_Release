// freecam_render_tweaker.h - Sleeping Dogs RenderTweaker & Camera-Mod ports for Triad Wars.
//
// Ports compatible renderer, HUD, and gameplay camera features from
// sneakyevil/SD-RenderTweaker and SDmodding/Camera-Mod onto retail TriadWars.exe (x64,
// SHA-256 6bd58dbdea8f8acb4d76c24eccff77c14cdd8652408f25c38f7ab8bcb832cf7b).
//
// Backed by Render::gRenderFrameFeatures (0x2282d90), UIHKScreenHud / UIHKTweakables
// (0x22f49d8..0x22f49db, 0x25afd0c, 0x6bd690), Render globals (0x228293e, 0x2282944,
// 0x228294c), and GameCameraComponent FOV/DOF (0xcf9d0, 0x1c8ae0, 0x3ff620, 0x401860).
#pragma once

#include <string>

namespace tw {
namespace game {

enum class RenderFeature {
    PostFX = 0,
    DepthOfField,
    AmbientOcclusion,
    MotionBlur,
    DynamicLights,
    Scenery,
    WireframeScenery,
    DoubleSidedScenery,
    FullResolutionScale,
    WaterSurface,
    ExteriorWorld,
    Count
};

bool RenderTweakerVerified();

// Per-frame tick on the game/render thread (hkPresent). Captures initial engine defaults
// once, sustains Gameplay FOV override when enabled, and refreshes cached states.
void RenderTweakerTick();

// ---- Gameplay Camera (On-Foot / Vehicle native camera) ----------------------
bool RenderGameplayFovOverride();
std::string RenderSetGameplayFovOverride(bool on);

float RenderGameplayFov();
std::string RenderSetGameplayFov(float degrees);
std::string RenderResetGameplayFov();

// ---- HUD Toggles ------------------------------------------------------------
bool RenderHudVisible();
std::string RenderSetHudVisible(bool visible);

bool RenderMinimapVisible();
std::string RenderSetMinimapVisible(bool visible);

bool RenderHealthBarVisible();
std::string RenderSetHealthBarVisible(bool visible);

bool RenderDamageIndicators();
std::string RenderSetDamageIndicators(bool visible);

// ---- Renderer Feature Toggles & LOD -----------------------------------------
bool RenderFeatureEnabled(RenderFeature feat);
std::string RenderSetFeatureEnabled(RenderFeature feat, bool enabled);

float RenderLodScale();
std::string RenderSetLodScale(float scale);

// Restores every HUD, renderer, and gameplay FOV setting back to startup defaults.
std::string RenderResetAll();

}  // namespace game
}  // namespace tw
