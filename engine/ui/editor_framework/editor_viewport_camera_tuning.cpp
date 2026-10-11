#include "editor_viewport_camera_tuning.h"

#include "engine/core/math/angle.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/math_utils.h"
#include "engine/core/math/quat.h"

#include <algorithm>

namespace duct::editor {

auto BuildViewportCameraAxes(const ViewportCameraState& camera) noexcept -> ViewportCameraAxes {
    switch (camera.projection) {
    case ViewportProjection::Top:
        return {{0, -1, 0}, {0, 0, -1}, {1, 0, 0}};
    case ViewportProjection::Front:
        return {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}};
    case ViewportProjection::Left:
        return {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    case ViewportProjection::Right:
        return {{-1, 0, 0}, {0, 1, 0}, {0, 0, -1}};
    case ViewportProjection::Perspective:
        break;
    }
    const auto rotation = duct::math::Quat::FromEuler(camera.pitchRadians, camera.yawRadians, 0);
    return {rotation.RotateVector({0, 0, -1}), rotation.RotateVector({0, 1, 0}),
            rotation.RotateVector({1, 0, 0})};
}

void ClampCameraState(ViewportCameraState& camera) noexcept {
    constexpr float kPitchMax = duct::math::DegreesToRadians(89.0F);
    constexpr float kPitchMin = -kPitchMax;
    constexpr float kFovMin = duct::math::DegreesToRadians(20.0F);
    constexpr float kFovMax = duct::math::DegreesToRadians(120.0F);
    constexpr float kNearMin = 1e-4F;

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

    if (!duct::math::IsFinite(camera.horizontalFovRadians)) {
        camera.horizontalFovRadians = duct::math::DegreesToRadians(90.0F);
    }
    camera.horizontalFovRadians = duct::math::Clamp(camera.horizontalFovRadians, kFovMin, kFovMax);

    if (!duct::math::IsFinite(camera.nearPlane) || camera.nearPlane <= 0.0F) {
        camera.nearPlane = kNearMin;
    }
    if (!duct::math::IsFinite(camera.farPlane) || camera.farPlane <= camera.nearPlane) {
        camera.farPlane = camera.nearPlane + 1.0F;
    }
    if (!duct::math::IsFinite(camera.orthographicHeight) || camera.orthographicHeight <= 0.0F) {
        camera.orthographicHeight = 20.0F;
    }
    // Non-finite focus is rejected at camera/codec entry, rather than replaced during navigation.
    if (duct::math::IsFinite(camera.focusDistance)) {
        camera.focusDistance = std::max(camera.focusDistance, kMinimumViewportFocusDistance);
    }
}

void ClampCameraTuning(ViewportCameraTuning& tuning) noexcept {
    if (!duct::math::IsFinite(tuning.boostMultiplier) || tuning.boostMultiplier < 1.0F) {
        tuning.boostMultiplier = 1.0F;
    }

    if (!duct::math::IsFinite(tuning.minMoveSpeed) || tuning.minMoveSpeed <= 0.0F) {
        tuning.minMoveSpeed = 0.05F;
    }
    if (!duct::math::IsFinite(tuning.maxMoveSpeed) || tuning.maxMoveSpeed <= tuning.minMoveSpeed) {
        tuning.maxMoveSpeed = tuning.minMoveSpeed * 100.0F;
    }

    if (!duct::math::IsFinite(tuning.moveSpeed) || tuning.moveSpeed <= 0.0F) {
        tuning.moveSpeed = tuning.minMoveSpeed;
    }
    tuning.moveSpeed =
        duct::math::Clamp(tuning.moveSpeed, tuning.minMoveSpeed, tuning.maxMoveSpeed);

    if (!duct::math::IsFinite(tuning.mouseSensitivity) || tuning.mouseSensitivity <= 0.0F) {
        tuning.mouseSensitivity = 0.0025F;
    }

    if (!duct::math::IsFinite(tuning.speedAdjustFactor) || tuning.speedAdjustFactor <= 1.0F) {
        tuning.speedAdjustFactor = 1.15F;
    }
}

} // namespace duct::editor
