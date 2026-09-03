#pragma once

// IEditorTool — abstract interface for all viewport tools.
//
// Tools receive per-frame state (viewport render context, action states,
// borrowed services) and produce gizmo observations. Scene mutation is owned
// by the product coordinator, not by the tool.

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/transform.h"
#include "engine/ui/editor_widgets/editor_gizmo.h"

#include <span>
#include <string_view>

namespace duct::editor_framework {
struct EditorActionState;
struct EditContext;
} // namespace duct::editor_framework

namespace duct::dgui {
class DguiCanvas;
class DguiContext;
} // namespace duct::dgui

namespace duct::editor_widgets {
struct EditorViewportRect;
} // namespace duct::editor_widgets

namespace duct::editor {

/// This-tick gizmo pointer claim used by viewport LMB arbitration.
struct EditorViewportGizmoClaim {
    bool hovered = false;
    bool active = false;
};

/// This-tick gizmo observation. Tools fill this; they do not mutate Scene.
struct EditorGizmoObservation {
    core::SceneEntityId entityId{};
    editor_widgets::EditorGizmoOperation operation =
        editor_widgets::EditorGizmoOperation::Translate;
    scene::Transform source{};
    scene::Transform candidate{};
    bool available = false;
    bool hovered = false;
    bool usingGizmo = false;
    bool changed = false;
    bool started = false;
    bool ended = false;
};

/// Per-frame descriptor passed to IEditorTool::Tick.
struct EditorToolFrameDesc {
    /// Resolved input action states from EditorInputSystem::ResolveFrame().
    std::span<const editor_framework::EditorActionState> actionStates;
    /// Editor mutable context (selection + scene world + command stack).
    editor_framework::EditContext* editContext = nullptr;
    /// Viewport rectangle in screen space (for gizmo placement).
    const editor_widgets::EditorViewportRect* viewportRect = nullptr;
    /// Camera view matrix (column-major float4x4 raw pointer — 16 floats).
    const float* viewMatrix = nullptr;
    /// Camera projection matrix (column-major float4x4 raw pointer — 16 floats).
    const float* projMatrix = nullptr;
    /// Borrowed Viewport pane canvas for gizmo drawing.
    dgui::DguiCanvas* canvas = nullptr;
    /// Borrowed DGUI context for viewport gizmo drawing.
    const dgui::DguiContext* dguiContext = nullptr;
    /// Delta time in seconds for this frame.
    float deltaTimeSeconds = 0.0F;
    /// Duct activation ownership for this frame, decided by the editor viewport input arbiter.
    bool activationAllowed = false;
    /// Borrowed this-tick gizmo claim. ToolManager clears it before Tick.
    EditorViewportGizmoClaim* gizmoClaim = nullptr;
    /// Borrowed this-tick gizmo observation. ToolManager clears it before Tick.
    EditorGizmoObservation* gizmoObservation = nullptr;
};

class IEditorTool {
  public:
    virtual ~IEditorTool() = default;

    /// Called each frame while this tool is active.
    [[nodiscard]] virtual auto Tick(const EditorToolFrameDesc& desc) -> Result<void> = 0;

    /// Called when this tool is deactivated (another tool is selected).
    virtual void OnDeactivate() noexcept {}

    /// Human-readable tool name.
    [[nodiscard]] virtual auto Name() const noexcept -> std::string_view = 0;
};

} // namespace duct::editor
