#include "engine/ui/editor_widgets/editor_gizmo.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_gizmo.h"

#include <string>

namespace duct::editor_widgets {

auto Gizmo::Draw(const GizmoDrawDesc& desc) -> Result<GizmoResult> {
    if (desc.canvas == nullptr) {
        return Result<GizmoResult>::Err(ErrorCode::InvalidData,
                                        "EditorGizmo::Draw: DGUI canvas is required",
                                        duct::ErrorSubsystem::Editor);
    }
    if (desc.dguiContext == nullptr) {
        return Result<GizmoResult>::Err(ErrorCode::InvalidData,
                                        "EditorGizmo::Draw: DGUI context is required",
                                        duct::ErrorSubsystem::Editor);
    }

    auto result = dgui::DrawGizmo(
        *desc.canvas, *desc.dguiContext,
        dgui::GizmoDesc{
            .view = desc.view,
            .projection = desc.projection,
            .objectMatrix = desc.objectMatrix,
            .orthographic = desc.orthographic,
            .operation = static_cast<dgui::GizmoOperation>(desc.operation),
            .mode = static_cast<dgui::GizmoMode>(desc.mode),
            .viewportRect =
                dgui::Rect{
                    .min = dgui::Vec2{.x = desc.viewportRect.x, .y = desc.viewportRect.y},
                    .max = dgui::Vec2{.x = desc.viewportRect.x + desc.viewportRect.width,
                                      .y = desc.viewportRect.y + desc.viewportRect.height},
                },
            .snapEnabled = desc.snapEnabled,
            .snapValue = desc.snapValue,
            .activationAllowed = desc.activationAllowed,
        });
    if (result.IsErr()) {
        return Result<GizmoResult>::Err(std::move(result).TakeError());
    }

    const auto& dguiResult = result.Unwrap();
    const bool started = dguiResult.active && !wasActive_;
    const bool ended = !dguiResult.active && wasActive_;
    wasActive_ = dguiResult.active;
    return Result<GizmoResult>::Ok(GizmoResult{
        .objectMatrix = dguiResult.objectMatrix,
        .scaleDelta = dguiResult.scaleDelta,
        .uniformScale = dguiResult.uniformScale,
        .hovered = dguiResult.hovered,
        .active = dguiResult.active,
        .started = started,
        .changed = dguiResult.changed,
        .ended = ended,
    });
}

} // namespace duct::editor_widgets
