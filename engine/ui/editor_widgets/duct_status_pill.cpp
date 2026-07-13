#include "engine/ui/editor_widgets/duct_status_pill.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <string>

namespace duct::editor_widgets {

auto DuctStatusPill(const dgui::DguiContext& context, const DuctStatusPillDesc& desc)
    -> Result<void> {
    if (desc.label == nullptr || desc.label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctStatusPill requires a label",
                                 duct::ErrorSubsystem::Editor);
    }

    if (!context.IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctStatusPill requires active DGUI",
                                 duct::ErrorSubsystem::Editor);
    }

    const float padding = context.Style().metrics.padSm;
    auto textSize = dgui::MeasureText(context, desc.label, ui_theme::UiFontRole::Small);
    if (textSize.IsErr()) {
        return Result<void>::Err(std::move(textSize).TakeError());
    }
    auto cursor = dgui::CursorScreenPosition(context);
    if (cursor.IsErr()) {
        return Result<void>::Err(std::move(cursor).TakeError());
    }
    const dgui::DguiRect rect{
        .min = cursor.Unwrap(),
        .max = dgui::DguiVec2{.x = cursor.Unwrap().x + textSize.Unwrap().x + padding * 2.0F,
                              .y = cursor.Unwrap().y + textSize.Unwrap().y + padding},
    };
    auto dummy = dgui::Dummy(context, dgui::DguiVec2{.x = rect.Width(), .y = rect.Height()});
    if (dummy.IsErr()) {
        return dummy;
    }

    auto surface = dgui::DrawThemeSurface(context, rect, desc.fillRole, desc.borderRole,
                                          context.Style().metrics.radiusXs);
    if (surface.IsErr()) {
        return surface;
    }
    return dgui::DrawThemeTextClipped(
        context,
        dgui::DguiRect{
            .min = dgui::DguiVec2{.x = rect.min.x + padding, .y = rect.min.y},
            .max = dgui::DguiVec2{.x = rect.max.x - padding, .y = rect.max.y},
        },
        desc.textRole, desc.label, dgui::DguiTextAlign::Center, ui_theme::UiFontRole::Small);
}

} // namespace duct::editor_widgets
