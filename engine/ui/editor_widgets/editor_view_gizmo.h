#pragma once

// Shows the current camera orientation in the top-right corner of the viewport.

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"

namespace duct::dgui {
class DguiCanvas;
class DguiContext;
} // namespace duct::dgui

namespace duct::editor_widgets {

struct EditorViewGizmoDrawDesc {
    /// The current camera view matrix (column-major float4x4).
    duct::math::float4x4 view{};
    /// Viewport rectangle — the gizmo is drawn in the top-right corner.
    EditorViewportRect viewportRect{};
    /// Size in pixels of the orientation cube widget (default 90 px).
    float widgetSize = 90.0F;
    /// Background color (RGBA packed — 0 = transparent).
    unsigned int backgroundColor = 0x00000000u;
    /// Borrowed pane canvas. Native drawing stays inside DGUI.
    dgui::DguiCanvas* canvas = nullptr;
    /// Borrowed DGUI frame context. Native drawing stays inside DGUI.
    const dgui::DguiContext* dguiContext = nullptr;
};

class EditorViewGizmo {
  public:
    EditorViewGizmo() = default;
    ~EditorViewGizmo() = default;

    EditorViewGizmo(const EditorViewGizmo&) = delete;
    auto operator=(const EditorViewGizmo&) -> EditorViewGizmo& = delete;
    EditorViewGizmo(EditorViewGizmo&&) = default;
    auto operator=(EditorViewGizmo&&) -> EditorViewGizmo& = default;

    /// Draw the orientation cube widget.
    ///
    /// Draw-only orientation widget owned by the DGUI viewport contract.
    [[nodiscard]] auto Draw(const EditorViewGizmoDrawDesc& desc) -> Result<void>;
};

} // namespace duct::editor_widgets
