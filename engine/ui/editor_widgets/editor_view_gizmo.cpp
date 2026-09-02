#include "engine/ui/editor_widgets/editor_view_gizmo.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_gizmo.h"

namespace duct::editor_widgets {

auto EditorViewGizmo::Draw(const EditorViewGizmoDrawDesc& desc) -> Result<void> {
    if (desc.canvas == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorViewGizmo::Draw: DGUI canvas is required",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.dguiContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorViewGizmo::Draw: DGUI context is required",
                                 duct::ErrorSubsystem::Editor);
    }
    return dgui::DrawViewGizmo(
        *desc.canvas, *desc.dguiContext,
        dgui::DguiViewGizmoDesc{
            .view = desc.view,
            .viewportRect =
                dgui::DguiRect{
                    .min = dgui::DguiVec2{.x = desc.viewportRect.x, .y = desc.viewportRect.y},
                    .max = dgui::DguiVec2{.x = desc.viewportRect.x + desc.viewportRect.width,
                                          .y = desc.viewportRect.y + desc.viewportRect.height},
                },
            .widgetSize = desc.widgetSize,
            .backgroundColor = desc.backgroundColor,
        });
}

} // namespace duct::editor_widgets
