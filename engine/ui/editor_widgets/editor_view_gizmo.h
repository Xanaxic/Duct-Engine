#pragma once

// EditorViewGizmo (PR 9 — E6.8) — viewport orientation cube (draw-only seam).
//
// Shows the current camera orientation in the top-right corner of the viewport.
// E6 only draws — click-to-switch-view (Front/Back/Left/Right/Top/Bottom) is
// post-E6. See spec §3.3 / §0.2 and docs/engineering/ui-vendor-matrix.md.
//
// Public API exposes no ImGuizmo / ImViewGizmo types (rule R1).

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
    /// E6: draw-only seam.  Returns Result<void>; Err if no active ImGui context.
    /// The returned bool via a future API may indicate "view changed by click" —
    /// reserved for post-E6.
    [[nodiscard]] auto Draw(const EditorViewGizmoDrawDesc& desc) -> Result<void>;
};

} // namespace duct::editor_widgets
