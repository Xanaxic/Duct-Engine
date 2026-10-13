#include "viewport_navigation_tool.h"

#include "engine/core/math/angle.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/math_utils.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/editor_framework/editor_input_system.h"

namespace duct::editor_framework {

namespace {

// Find an axis delta in the resolved state list (0 if absent).
[[nodiscard]] float FindAxisValue(std::span<const ActionState> states, ActionId id) noexcept {
    if (!id.IsValid()) {
        return 0.0F;
    }
    for (const auto& s : states) {
        if (s.action == id) {
            return s.axisValue;
        }
    }
    return 0.0F;
}

// True if the action is currently held (Continuous) or just pressed (Trigger).
[[nodiscard]] bool IsHeld(std::span<const ActionState> states, ActionId id) noexcept {
    if (!id.IsValid()) {
        return false;
    }
    for (const auto& s : states) {
        if (s.action == id) {
            return s.held || s.pressed;
        }
    }
    return false;
}

// True if a Continuous action was just released this frame.
[[nodiscard]] bool IsReleased(std::span<const ActionState> states, ActionId id) noexcept {
    if (!id.IsValid()) {
        return false;
    }
    for (const auto& s : states) {
        if (s.action == id) {
            return s.released;
        }
    }
    return false;
}

} // namespace

void ViewportNavigationTool::Reset() noexcept {
    navigating_ = false;
    speedDirty_ = false;
}

void ViewportNavigationTool::Tick(const ViewportNavFrameDesc& desc,
                                  duct::editor::ViewportCameraState& camera,
                                  duct::editor::ViewportCameraTuning& tuning) noexcept {
    speedDirty_ = false;

    if (desc.ids == nullptr) {
        navigating_ = false;
        return;
    }

    const auto& ids = *desc.ids;
    const auto& states = desc.actionStates;

    // ---- Navigation mode entry/exit ----------------------------------------
    const bool navHeld = desc.pointerCaptured || IsHeld(states, ids.navigate);
    const bool navReleased = IsReleased(states, ids.navigate);

    if (!navigating_ && navHeld) {
        navigating_ = true;
    }
    if (navigating_ && (navReleased || !navHeld)) {
        navigating_ = false;
    }

    if (camera.projection != duct::editor::ViewportProjection::Perspective) {
        if (duct::math::IsFinite(desc.wheelDelta) && desc.wheelDelta != 0.0F) {
            camera.orthographicHeight *=
                duct::math::Pow(tuning.speedAdjustFactor, -desc.wheelDelta);
            camera.orthographicHeight =
                duct::math::Clamp(camera.orthographicHeight, 0.001F, camera.farPlane * 2.0F);
        }
        if (navigating_ && desc.viewportHeight > 0.0F && duct::math::IsFinite(desc.mouseDeltaX) &&
            duct::math::IsFinite(desc.mouseDeltaY)) {
            const auto axes = duct::editor::BuildViewportCameraAxes(camera);
            const float unitsPerPixel = camera.orthographicHeight / desc.viewportHeight;
            camera.position +=
                (axes.up * desc.mouseDeltaY - axes.right * desc.mouseDeltaX) * unitsPerPixel;
        }
        duct::editor::ClampCameraState(camera);
        return;
    }

    if (!navigating_) {
        return;
    }

    // ---- Mouse look (yaw / pitch) ------------------------------------------
    // Right-handed Y-up: positive yaw turns toward -X (left). Mouse right must
    // look right, so subtract dx. Screen-space dy is down-positive; subtract so
    // mouse down looks down (negative pitch rotates -Z toward -Y).
    if (duct::math::IsFinite(desc.mouseDeltaX) && duct::math::IsFinite(desc.mouseDeltaY)) {
        camera.yawRadians -= desc.mouseDeltaX * tuning.mouseSensitivity;
        camera.pitchRadians -= desc.mouseDeltaY * tuning.mouseSensitivity;
    }

    // ---- Boost multiplier --------------------------------------------------
    const float boost = IsHeld(states, ids.speedBoost) ? tuning.boostMultiplier : 1.0F;

    // ---- Movement ----------------------------------------------------------
    const float dt = (desc.deltaTimeSeconds > 0.0F) ? desc.deltaTimeSeconds : 0.0F;
    const float speed = tuning.moveSpeed * boost * dt;

    const auto axes = duct::editor::BuildViewportCameraAxes(camera);

    if (IsHeld(states, ids.moveForward)) {
        camera.position += axes.forward * speed;
    }
    if (IsHeld(states, ids.moveBackward)) {
        camera.position -= axes.forward * speed;
    }
    if (IsHeld(states, ids.moveRight)) {
        camera.position += axes.right * speed;
    }
    if (IsHeld(states, ids.moveLeft)) {
        camera.position -= axes.right * speed;
    }
    if (IsHeld(states, ids.moveUp)) {
        camera.position += duct::math::float3{0.0F, 1.0F, 0.0F} * speed;
    }
    if (IsHeld(states, ids.moveDown)) {
        camera.position -= duct::math::float3{0.0F, 1.0F, 0.0F} * speed;
    }

    // ---- Geometric speed adjust (RMB + wheel) ------------------------------
    // dy > 0 => faster; dy < 0 => slower. Geometric: *= factor (spec §2.2).
    const float wheelDy = FindAxisValue(states, ids.adjustSpeed);
    if (wheelDy != 0.0F && duct::math::IsFinite(wheelDy)) {
        if (wheelDy > 0.0F) {
            tuning.moveSpeed *= tuning.speedAdjustFactor;
        } else {
            tuning.moveSpeed /= tuning.speedAdjustFactor;
        }
        tuning.moveSpeed =
            duct::math::Clamp(tuning.moveSpeed, tuning.minMoveSpeed, tuning.maxMoveSpeed);
        speedDirty_ = true;
    }

    // ---- Clamp camera state after mutation ---------------------------------
    duct::editor::ClampCameraState(camera);
}

// ---------------------------------------------------------------------------
// ResolveViewportNavIds
// ---------------------------------------------------------------------------
auto ResolveViewportNavIds(const ActionRegistry& registry) -> Result<ViewportNavIds> {
    ViewportNavIds ids{};

    const auto tryFind = [&](const char* name) -> Result<ActionId> {
        auto res = registry.Find(name);
        if (res.IsErr()) {
            return duct::PropagateError(std::move(res).TakeError(), "ResolveViewportNavIds");
        }
        return Result<ActionId>::Ok(res.Unwrap());
    };

    auto assign = [&](ActionId& slot, const char* name) -> Result<void> {
        auto found = tryFind(name);
        if (found.IsErr()) {
            return Result<void>::Err(std::move(found).TakeError());
        }
        slot = found.Unwrap();
        return Result<void>::Ok();
    };

    const auto liftError = [](Result<void>&& result) -> Result<ViewportNavIds> {
        return Result<ViewportNavIds>::Err(std::move(result).TakeError());
    };

    if (auto r = assign(ids.navigate, "duct.action.viewport.navigate"); r.IsErr()) {
        return liftError(std::move(r));
    }
    if (auto r = assign(ids.moveForward, "duct.action.viewport.move_forward"); r.IsErr()) {
        return liftError(std::move(r));
    }
    if (auto r = assign(ids.moveBackward, "duct.action.viewport.move_backward"); r.IsErr()) {
        return liftError(std::move(r));
    }
    if (auto r = assign(ids.moveLeft, "duct.action.viewport.move_left"); r.IsErr()) {
        return liftError(std::move(r));
    }
    if (auto r = assign(ids.moveRight, "duct.action.viewport.move_right"); r.IsErr()) {
        return liftError(std::move(r));
    }
    if (auto r = assign(ids.moveUp, "duct.action.viewport.move_up"); r.IsErr()) {
        return liftError(std::move(r));
    }
    if (auto r = assign(ids.moveDown, "duct.action.viewport.move_down"); r.IsErr()) {
        return liftError(std::move(r));
    }
    if (auto r = assign(ids.speedBoost, "duct.action.viewport.speed_boost"); r.IsErr()) {
        return liftError(std::move(r));
    }
    if (auto r = assign(ids.adjustSpeed, "duct.action.viewport.adjust_speed"); r.IsErr()) {
        return liftError(std::move(r));
    }

    return Result<ViewportNavIds>::Ok(ids);
}

} // namespace duct::editor_framework
