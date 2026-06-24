#pragma once

// Shows the current camera orientation in the top-right corner of the viewport.
// Public API exposes no ImGuizmo types.

#include "engine/core/error/result.h"
#include "engine/core/math/mat4.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"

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
    /// Draw-only orientation widget. Returns Err if no active ImGui context exists.
    [[nodiscard]] auto Draw(const EditorViewGizmoDrawDesc& desc) -> Result<void>;
};

} // namespace duct::editor_widgets
