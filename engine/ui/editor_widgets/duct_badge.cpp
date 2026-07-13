#include "engine/ui/editor_widgets/duct_badge.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateBadgeKind(DuctBadgeKind kind) -> Result<void> {
    switch (kind) {
    case DuctBadgeKind::Tech:
    case DuctBadgeKind::Info:
    case DuctBadgeKind::Warning:
    case DuctBadgeKind::Error:
    case DuctBadgeKind::Neutral:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DuctBadge kind is invalid",
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto StrokeForKind(DuctBadgeKind kind) noexcept -> dgui::DguiStrokeRole {
    switch (kind) {
    case DuctBadgeKind::Tech:
    case DuctBadgeKind::Info:
        return dgui::DguiStrokeRole::Info;
    case DuctBadgeKind::Warning:
        return dgui::DguiStrokeRole::Warning;
    case DuctBadgeKind::Error:
        return dgui::DguiStrokeRole::Error;
    case DuctBadgeKind::Neutral:
        break;
    }
    return dgui::DguiStrokeRole::Subtle;
}

[[nodiscard]] auto TextForKind(DuctBadgeKind kind) noexcept -> dgui::DguiTextRole {
    switch (kind) {
    case DuctBadgeKind::Tech:
    case DuctBadgeKind::Info:
        return dgui::DguiTextRole::Info;
    case DuctBadgeKind::Warning:
        return dgui::DguiTextRole::Warning;
    case DuctBadgeKind::Error:
        return dgui::DguiTextRole::Error;
    case DuctBadgeKind::Neutral:
        break;
    }
    return dgui::DguiTextRole::Secondary;
}

} // namespace

auto DuctBadge(const dgui::DguiContext& context, const DuctBadgeDesc& desc) -> Result<void> {
    auto kind = ValidateBadgeKind(desc.kind);
    if (kind.IsErr()) {
        return kind;
    }
    auto label = detail::ValidateStableLabel(desc.label, "DuctBadge");
    if (label.IsErr()) {
        return label;
    }

    auto validContext = detail::ValidateContext(context, "DuctBadge");
    if (validContext.IsErr()) {
        return validContext;
    }

    const float padX = context.Style().metrics.padSm;
    const float padY = context.Style().metrics.padXs;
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
        .max = dgui::DguiVec2{.x = cursor.Unwrap().x + textSize.Unwrap().x + padX * 2.0F,
                              .y = cursor.Unwrap().y + textSize.Unwrap().y + padY * 2.0F},
    };
    auto dummy = dgui::Dummy(context, dgui::DguiVec2{.x = rect.Width(), .y = rect.Height()});
    if (dummy.IsErr()) {
        return dummy;
    }

    auto surface = dgui::DrawSurface(context, dgui::DguiSurfaceDesc{
                                                  .rect = rect,
                                                  .surface = dgui::DguiSurfaceRole::Inset,
                                                  .stroke = StrokeForKind(desc.kind),
                                                  .radius = context.Style().metrics.radiusXs,
                                              });
    if (surface.IsErr()) {
        return surface;
    }
    return dgui::DrawTextClipped(context,
                                 dgui::DguiRect{
                                     .min = dgui::DguiVec2{.x = rect.min.x + padX, .y = rect.min.y},
                                     .max = dgui::DguiVec2{.x = rect.max.x - padX, .y = rect.max.y},
                                 },
                                 TextForKind(desc.kind), desc.label, dgui::DguiTextAlign::Center,
                                 ui_theme::UiFontRole::Small);
}

} // namespace duct::editor_widgets
