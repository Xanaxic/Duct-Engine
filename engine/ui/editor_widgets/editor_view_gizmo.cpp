// EditorViewGizmo — ImViewGizmo adapter implementation.
//
// IMPORTANT: ImGuizmo.h MUST be included ONLY in this .cpp.
// ImViewGizmo is distributed as part of the ImGuizmo repository.
// See docs/engineering/ui-vendor-matrix.md rule R1 and spec §19.4.

#include "engine/ui/editor_widgets/editor_view_gizmo.h"

// ImGuizmo.h — PRIVATE to this translation unit (ImViewGizmo is in the same header).
#include "ImGuizmo.h" // NOLINT(build/include_subdir) — vendored header

#include "engine/core/error/error_code.h"

#include <imgui.h>

namespace duct::editor_widgets {

namespace {

void ToImGuizmoMatrix(const math::float4x4& mat, float out[16]) {
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            out[row * 4 + col] = mat.m[col][row];
        }
    }
}

} // namespace

auto EditorViewGizmo::Draw(const EditorViewGizmoDrawDesc& desc) -> Result<void> {
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorViewGizmo::Draw: no active ImGui context");
    }

    float viewMat[16];
    ToImGuizmoMatrix(desc.view, viewMat);

    // Position the view gizmo in the top-right corner of the viewport.
    const float gizmoPosX = desc.viewportRect.x + desc.viewportRect.width  - desc.widgetSize;
    const float gizmoPosY = desc.viewportRect.y;

    // E6 draw-only: we call ViewManipulate but discard the return value
    // (click-to-switch-view is post-E6).  Cast to (void) to silence
    // [[nodiscard]] on bool return.
    (void)ImGuizmo::ViewManipulate(
        viewMat,
        8.0F, // length: approximate world-space distance for the cube arm length
        gizmoPosX,
        gizmoPosY,
        desc.widgetSize,
        desc.widgetSize,
        desc.backgroundColor);

    return Result<void>::Ok();
}

} // namespace duct::editor_widgets
