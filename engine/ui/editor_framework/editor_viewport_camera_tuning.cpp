#include "editor_viewport_camera_tuning.h"

#include "engine/core/math/angle.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/math_utils.h"

namespace duct::editor {

void ClampCameraState(EditorViewportCameraState& camera) noexcept {
    constexpr float kPitchMax = math::DegreesToRadians(89.0F);
    constexpr float kPitchMin = -kPitchMax;
    constexpr float kFovMin   = math::DegreesToRadians(20.0F);
    constexpr float kFovMax   = math::DegreesToRadians(90.0F);
    constexpr float kNearMin  = 1e-4F;

    // Reset non-finite position components to defaults.
    if (!math::IsFinite(camera.position.x)) { camera.position.x = 0.0F; }
    if (!math::IsFinite(camera.position.y)) { camera.position.y = 2.0F; }
    if (!math::IsFinite(camera.position.z)) { camera.position.z = -6.0F; }

    if (!math::IsFinite(camera.yawRadians))   { camera.yawRadians   = 0.0F; }
    if (!math::IsFinite(camera.pitchRadians)) { camera.pitchRadians = 0.0F; }
    camera.pitchRadians = math::Clamp(camera.pitchRadians, kPitchMin, kPitchMax);

    if (!math::IsFinite(camera.verticalFovRadians)) {
        camera.verticalFovRadians = math::DegreesToRadians(60.0F);
    }
    camera.verticalFovRadians = math::Clamp(camera.verticalFovRadians, kFovMin, kFovMax);

    if (!math::IsFinite(camera.nearPlane) || camera.nearPlane <= 0.0F) {
        camera.nearPlane = kNearMin;
    }
    if (!math::IsFinite(camera.farPlane) || camera.farPlane <= camera.nearPlane) {
        camera.farPlane = camera.nearPlane + 1.0F;
    }
}

void ClampCameraTuning(EditorViewportCameraTuning& tuning) noexcept {
    // boostMultiplier: finite, >= 1.
    if (!math::IsFinite(tuning.boostMultiplier) || tuning.boostMultiplier < 1.0F) {
        tuning.boostMultiplier = 1.0F;
    }

    // Bounds themselves must be sane first.
    if (!math::IsFinite(tuning.minMoveSpeed) || tuning.minMoveSpeed <= 0.0F) {
        tuning.minMoveSpeed = 0.05F;
    }
    if (!math::IsFinite(tuning.maxMoveSpeed) || tuning.maxMoveSpeed <= tuning.minMoveSpeed) {
        tuning.maxMoveSpeed = tuning.minMoveSpeed * 100.0F;
    }

    // moveSpeed: finite positive, clamped to [min, max].
    if (!math::IsFinite(tuning.moveSpeed) || tuning.moveSpeed <= 0.0F) {
        tuning.moveSpeed = tuning.minMoveSpeed;
    }
    tuning.moveSpeed = math::Clamp(tuning.moveSpeed, tuning.minMoveSpeed, tuning.maxMoveSpeed);

    // mouseSensitivity: finite positive.
    if (!math::IsFinite(tuning.mouseSensitivity) || tuning.mouseSensitivity <= 0.0F) {
        tuning.mouseSensitivity = 0.0025F;
    }

    // speedAdjustFactor: finite > 1.
    if (!math::IsFinite(tuning.speedAdjustFactor) || tuning.speedAdjustFactor <= 1.0F) {
        tuning.speedAdjustFactor = 1.15F;
    }
}

} // namespace duct::editor
