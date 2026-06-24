#include "engine/ui/editor_widgets/editor_view_gizmo.h"

#include <imgui.h>

#include "ImGuizmo.h" // NOLINT(build/include_subdir) — vendored header

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_widgets/gizmo_matrix_adapter.h"

namespace duct::editor_widgets {

auto EditorViewGizmo::Draw(const EditorViewGizmoDrawDesc& desc) -> Result<void> {
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorViewGizmo::Draw: no active ImGui context");
    }

    float viewMat[16];
    gizmo_matrix_adapter::ToImGuizmoMatrix(desc.view, viewMat);

    const float gizmoPosX = desc.viewportRect.x + desc.viewportRect.width - desc.widgetSize;
    const float gizmoPosY = desc.viewportRect.y;

    ImGuizmo::ViewManipulate(viewMat, 8.0F, ImVec2{gizmoPosX, gizmoPosY},
                             ImVec2{desc.widgetSize, desc.widgetSize}, desc.backgroundColor);

    return Result<void>::Ok();
}

} // namespace duct::editor_widgets
