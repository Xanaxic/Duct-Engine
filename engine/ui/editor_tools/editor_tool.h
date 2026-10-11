#pragma once

// ITool — abstract interface for all viewport tools.
//
// Tools receive per-frame viewport/gizmo state and produce observations.
// Scene mutation is owned by the product coordinator, not by the tool.
// Tool switching is resolved from native events before Tick.

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/transform.h"
#include "engine/ui/editor_widgets/editor_gizmo.h"

#include <string_view>

namespace duct::editor_framework {
struct EditContext;
} // namespace duct::editor_framework

namespace duct::dgui {
class Canvas;
class Context;
} // namespace duct::dgui

namespace duct::editor_widgets {
struct ViewportRect;
} // namespace duct::editor_widgets

namespace duct::editor {

/// This-tick gizmo pointer claim used by viewport LMB arbitration.
struct ViewportGizmoClaim {
    bool hovered = false;
    bool active = false;
};

/// This-tick gizmo observation. Source/candidate are world-space pivot TRS, not entity local TRS.
/// Tools fill this; they do not mutate Scene.
struct GizmoObservation {
    core::SceneEntityId entityId{};
    editor_widgets::GizmoOperation operation = editor_widgets::GizmoOperation::Translate;
    scene::Transform source{};
    scene::Transform candidate{};
    math::float3 scaleDelta{};
    bool uniformScale = false;
    bool available = false;
    bool hovered = false;
    bool usingGizmo = false;
    bool changed = false;
    bool started = false;
    bool ended = false;
};

struct GizmoSettings {
    editor_widgets::GizmoMode space = editor_widgets::GizmoMode::World;
    // Zero disables snapping. Distances are in meters; angles are in degrees.
    float translationStep = 0.0F;
    float angleStepDegrees = 0.0F;
};

/// Per-frame descriptor passed to ITool::Tick.
struct ToolFrameDesc {
    /// Editor mutable context (selection + scene world + command stack).
    editor_framework::EditContext* editContext = nullptr;
    /// Viewport rectangle in screen space (for gizmo placement).
    const editor_widgets::ViewportRect* viewportRect = nullptr;
    /// Camera view matrix (column-major float4x4 raw pointer — 16 floats).
    const float* viewMatrix = nullptr;
    /// Camera projection matrix (column-major float4x4 raw pointer — 16 floats).
    const float* projMatrix = nullptr;
    bool orthographic = false;
    /// Borrowed Viewport pane canvas for gizmo drawing.
    dgui::Canvas* canvas = nullptr;
    /// Borrowed DGUI context for viewport gizmo drawing.
    const dgui::Context* dguiContext = nullptr;
    /// Delta time in seconds for this frame.
    float deltaTimeSeconds = 0.0F;
    /// Duct activation ownership for this frame, decided by the editor viewport input arbiter.
    bool activationAllowed = false;
    GizmoSettings gizmoSettings{};
    // World-space pivot transform, projected by the scene interaction owner.
    scene::Transform gizmoTransform{};
    /// Borrowed this-tick gizmo claim. ToolManager clears it before Tick.
    ViewportGizmoClaim* gizmoClaim = nullptr;
    /// Borrowed this-tick gizmo observation. ToolManager clears it before Tick.
    GizmoObservation* gizmoObservation = nullptr;
};

class ITool {
  public:
    virtual ~ITool() = default;

    /// Called each frame while this tool is active.
    [[nodiscard]] virtual auto Tick(const ToolFrameDesc& desc) -> Result<void> = 0;

    /// Called when this tool is deactivated (another tool is selected).
    virtual void OnDeactivate() noexcept {}

    /// Human-readable tool name.
    [[nodiscard]] virtual auto Name() const noexcept -> std::string_view = 0;
};

} // namespace duct::editor
