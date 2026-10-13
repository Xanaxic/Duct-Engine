#pragma once

// Behaviour:
//   RMB down inside Viewport     → enter navigation mode
//   RMB drag                     → mouse dx → yaw, mouse dy → pitch
//   RMB + W/S/A/D                → move forward/back/left/right
//   RMB + Q/E                    → move down/up
//   RMB + Shift                  → speed boost
//   RMB + Mouse wheel            → geometric speed adjust (writes back to tuning)
//   RMB up                       → exit navigation mode
//
// Ordinary text capture suppresses navigation through InputSystem. Play spectator capture
// resolves Viewport actions and enables Tick through pointerCaptured without a held RMB.
//
// The tool does NOT own the camera state or tuning; it mutates them in-place.
// Callers own the ViewportCameraTuning and must persist it after each
// frame via SaveSettingsAtomic when IsSpeedDirty() returns true.
//
// Pre-resolved action IDs are passed in ViewportNavIds at startup (resolved via
// ActionRegistry::Find). This avoids a registry dependency in Tick().

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"

#include <span>

namespace duct::editor_framework {

struct ActionState;

/// Pre-resolved action IDs for viewport navigation.
/// Fill these once at startup via ActionRegistry::Find.
struct ViewportNavIds {
    ActionId navigate{};
    ActionId moveForward{};
    ActionId moveBackward{};
    ActionId moveLeft{};
    ActionId moveRight{};
    ActionId moveUp{};
    ActionId moveDown{};
    ActionId speedBoost{};
    ActionId adjustSpeed{};
};

/// Per-frame navigation descriptor.
struct ViewportNavFrameDesc {
    /// Pre-resolved action IDs (from ResolveViewportNavIds).
    const ViewportNavIds* ids = nullptr;
    /// Resolved action states from InputSystem::ResolveFrame().
    std::span<const ActionState> actionStates;
    /// Raw mouse delta in screen pixels (from platform::Input::GetMouseDelta).
    float mouseDeltaX = 0.0F;
    float mouseDeltaY = 0.0F;
    /// Delta time in seconds for movement integration.
    float deltaTimeSeconds = 0.0F;
    float wheelDelta = 0.0F;
    float viewportHeight = 1.0F;
    // Play capture: navigate without holding the navigate action.
    bool pointerCaptured = false;
};

/// Editor fly-camera navigation tool.
///
/// Lifetime: owned separately by each editor or Play spectator camera controller.
/// Thread safety: main-thread only.
class ViewportNavigationTool {
  public:
    ViewportNavigationTool() = default;
    ~ViewportNavigationTool() = default;

    ViewportNavigationTool(const ViewportNavigationTool&) = delete;
    auto operator=(const ViewportNavigationTool&) -> ViewportNavigationTool& = delete;
    ViewportNavigationTool(ViewportNavigationTool&&) = default;
    auto operator=(ViewportNavigationTool&&) -> ViewportNavigationTool& = default;

    /// Apply one frame of navigation input.
    /// Mutates camera and tuning in-place. Safe to call every frame.
    void Tick(const ViewportNavFrameDesc& desc, duct::editor::ViewportCameraState& camera,
              duct::editor::ViewportCameraTuning& tuning) noexcept;

    /// True when moveSpeed was adjusted this frame (wheel input).
    /// Caller should persist tuning via SaveSettingsAtomic.
    [[nodiscard]] bool IsSpeedDirty() const noexcept { return speedDirty_; }

    /// True while RMB is held and navigation mode is active.
    [[nodiscard]] bool IsNavigating() const noexcept { return navigating_; }

    /// Reset navigation state (e.g. on focus loss).
    void Reset() noexcept;

  private:
    bool navigating_ = false;
    bool speedDirty_ = false;
};

/// Resolve ViewportNavIds from a registry.
/// Missing action names return Err so startup cannot silently disable navigation.
[[nodiscard]] auto ResolveViewportNavIds(const ActionRegistry& registry) -> Result<ViewportNavIds>;

} // namespace duct::editor_framework
