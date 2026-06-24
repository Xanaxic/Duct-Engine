#pragma once

// Editor viewport camera data types for duct_editor_framework.
//
// EditorViewportCameraState: per-session runtime transform (NOT serialized).
// EditorViewportCameraTuning: user preferences (serialized to editor_settings.json).
//
// Both live here so ViewportNavigationTool and EditorSettings (both in
// duct_editor_framework) can depend on them without a reverse dependency
// on duct_editor_app.
//
// editor-app/app/editor_viewport_camera.h includes this header to re-export
// both types and adds BuildEditorSceneCameraView (which needs duct_scene).

#include "engine/core/math/angle.h"
#include "engine/core/math/vec3.h"

namespace duct::editor {

/// Per-session viewport camera transform.  Editor runtime state; NOT serialized.
/// Only tuning is persisted (to editor_settings.json).
struct EditorViewportCameraState {
    math::float3 position{0.0F, 2.0F, -6.0F};
    float yawRadians          = 0.0F;
    float pitchRadians        = 0.0F;
    float verticalFovRadians  = math::DegreesToRadians(60.0F);  // set by viewport FOV slider
    float nearPlane           = 0.1F;
    float farPlane            = 1000.0F;
};

/// Clamp camera state fields to their legal domains (in-place).
/// Pitch → [-89°, +89°]; FOV → [20°, 90°]; nearPlane > 0; farPlane > nearPlane.
/// Non-finite fields are reset to their default values.
void ClampCameraState(EditorViewportCameraState& camera) noexcept;

/// User-tunable fly-camera preferences.  Persisted to editor_settings.json.
struct EditorViewportCameraTuning {
    float moveSpeed         = 5.0F;      // base fly speed (m/s); RMB+wheel adjusts + writes back
    float boostMultiplier   = 4.0F;      // Shift held: temporary sprint multiplier (>= 1)
    float mouseSensitivity  = 0.0025F;   // yaw/pitch radians per pixel
    float minMoveSpeed      = 0.05F;     // wheel-adjust lower clamp
    float maxMoveSpeed      = 500.0F;    // wheel-adjust upper clamp
    float speedAdjustFactor = 1.15F;     // geometric factor per wheel notch (> 1)
};

/// Clamp tuning fields to their legal domains (in-place).
/// moveSpeed → [min, max], finite positive; boostMultiplier → finite >= 1;
/// speedAdjustFactor → finite > 1.
void ClampCameraTuning(EditorViewportCameraTuning& tuning) noexcept;

} // namespace duct::editor
