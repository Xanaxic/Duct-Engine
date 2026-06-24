#pragma once

// ViewportNavigationTool (PR 8, E6.6) — RMB fly camera for the editor viewport.
//
// Behaviour:
//   RMB down inside Viewport     → enter navigation mode
//   RMB drag                     → mouse dx → yaw, mouse dy → pitch
//   RMB + W/S/A/D                → move forward/back/left/right
//   RMB + Q/E                    → move down/up
//   RMB + Shift                  → speed boost (temporary)
//   RMB + Mouse wheel            → geometric speed adjust (writes back to tuning)
//   RMB up                       → exit navigation mode
//
// ImGui text-capture active → EditorInputSystem already suppresses non-TextEditing
// actions, so navigation naturally stops.
//
// The tool does NOT own the camera state or tuning; it mutates them in-place.
// Callers own the EditorViewportCameraTuning and must persist it after each
// frame via SaveEditorSettingsAtomic when IsSpeedDirty() returns true.
//
// Pre-resolved action IDs are passed in ViewportNavIds at startup (resolved via
// EditorActionRegistry::Find). This avoids a registry dependency in Tick().

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"

#include <span>

namespace duct::editor_framework {
struct EditorActionState;
} // namespace duct::editor_framework

namespace duct::editor {

/// Pre-resolved action IDs for viewport navigation.
/// Fill these once at startup via EditorActionRegistry::Find.
struct ViewportNavIds {
    editor_framework::EditorActionId navigate{};
    editor_framework::EditorActionId moveForward{};
    editor_framework::EditorActionId moveBackward{};
    editor_framework::EditorActionId moveLeft{};
    editor_framework::EditorActionId moveRight{};
    editor_framework::EditorActionId moveUp{};
    editor_framework::EditorActionId moveDown{};
    editor_framework::EditorActionId speedBoost{};
    editor_framework::EditorActionId adjustSpeed{};
};

/// Per-frame navigation descriptor.
struct ViewportNavFrameDesc {
    /// Pre-resolved action IDs (from ResolveViewportNavIds).
    const ViewportNavIds* ids = nullptr;
    /// Resolved action states from EditorInputSystem::ResolveFrame().
    std::span<const editor_framework::EditorActionState> actionStates;
    /// Raw mouse delta in screen pixels (from platform::Input::GetMouseDelta).
    float mouseDeltaX = 0.0F;
    float mouseDeltaY = 0.0F;
    /// Delta time in seconds for movement integration.
    float deltaTimeSeconds = 0.0F;
};

/// Editor fly-camera navigation tool.
///
/// Lifetime: one instance per editor session.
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
    void Tick(const ViewportNavFrameDesc& desc,
              EditorViewportCameraState& camera,
              EditorViewportCameraTuning& tuning) noexcept;

    /// True when moveSpeed was adjusted this frame (wheel input).
    /// Caller should persist tuning via SaveEditorSettingsAtomic.
    [[nodiscard]] bool IsSpeedDirty() const noexcept { return speedDirty_; }

    /// True while RMB is held and navigation mode is active.
    [[nodiscard]] bool IsNavigating() const noexcept { return navigating_; }

    /// Reset navigation state (e.g. on focus loss).
    void Reset() noexcept;

private:
    bool navigating_  = false;
    bool speedDirty_  = false;
};

/// Resolve ViewportNavIds from a registry.
/// Missing action names return an invalid (zero) EditorActionId.
[[nodiscard]] auto ResolveViewportNavIds(const editor_framework::EditorActionRegistry& registry)
    -> ViewportNavIds;

} // namespace duct::editor
