#include "editor_viewport_camera_tuning.h"

#include "engine/core/math/angle.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/math_utils.h"

namespace duct::editor {

void ClampCameraState(EditorViewportCameraState& camera) noexcept {
    constexpr float kPitchMax = duct::math::DegreesToRadians(89.0F);
    constexpr float kPitchMin = -kPitchMax;
    constexpr float kFovMin = duct::math::DegreesToRadians(20.0F);
    constexpr float kFovMax = duct::math::DegreesToRadians(90.0F);
    constexpr float kNearMin = 1e-4F;

    // Reset non-finite position components to defaults.
    if (!duct::math::IsFinite(camera.position.x)) {
        camera.position.x = 0.0F;
    }
    if (!duct::math::IsFinite(camera.position.y)) {
        camera.position.y = 2.0F;
    }
    if (!duct::math::IsFinite(camera.position.z)) {
        camera.position.z = -6.0F;
    }

    if (!duct::math::IsFinite(camera.yawRadians)) {
        camera.yawRadians = 0.0F;
    }
    if (!duct::math::IsFinite(camera.pitchRadians)) {
        camera.pitchRadians = 0.0F;
    }
    camera.pitchRadians = duct::math::Clamp(camera.pitchRadians, kPitchMin, kPitchMax);

    if (!duct::math::IsFinite(camera.verticalFovRadians)) {
        camera.verticalFovRadians = duct::math::DegreesToRadians(60.0F);
    }
    camera.verticalFovRadians = duct::math::Clamp(camera.verticalFovRadians, kFovMin, kFovMax);

    if (!duct::math::IsFinite(camera.nearPlane) || camera.nearPlane <= 0.0F) {
        camera.nearPlane = kNearMin;
    }
    if (!duct::math::IsFinite(camera.farPlane) || camera.farPlane <= camera.nearPlane) {
        camera.farPlane = camera.nearPlane + 1.0F;
    }
}

void ClampCameraTuning(EditorViewportCameraTuning& tuning) noexcept {
    // boostMultiplier: finite, >= 1.
    if (!duct::math::IsFinite(tuning.boostMultiplier) || tuning.boostMultiplier < 1.0F) {
        tuning.boostMultiplier = 1.0F;
    }

    // Bounds themselves must be sane first.
    if (!duct::math::IsFinite(tuning.minMoveSpeed) || tuning.minMoveSpeed <= 0.0F) {
        tuning.minMoveSpeed = 0.05F;
    }
    if (!duct::math::IsFinite(tuning.maxMoveSpeed) || tuning.maxMoveSpeed <= tuning.minMoveSpeed) {
        tuning.maxMoveSpeed = tuning.minMoveSpeed * 100.0F;
    }

    // moveSpeed: finite positive, clamped to [min, max].
    if (!duct::math::IsFinite(tuning.moveSpeed) || tuning.moveSpeed <= 0.0F) {
        tuning.moveSpeed = tuning.minMoveSpeed;
    }
    tuning.moveSpeed =
        duct::math::Clamp(tuning.moveSpeed, tuning.minMoveSpeed, tuning.maxMoveSpeed);

    // mouseSensitivity: finite positive.
    if (!duct::math::IsFinite(tuning.mouseSensitivity) || tuning.mouseSensitivity <= 0.0F) {
        tuning.mouseSensitivity = 0.0025F;
    }

    // speedAdjustFactor: finite > 1.
    if (!duct::math::IsFinite(tuning.speedAdjustFactor) || tuning.speedAdjustFactor <= 1.0F) {
        tuning.speedAdjustFactor = 1.15F;
    }
}

} // namespace duct::editor
