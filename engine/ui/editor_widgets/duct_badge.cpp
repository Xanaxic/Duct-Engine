#include "engine/ui/editor_widgets/duct_badge.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <imgui.h>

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
    return Result<void>::Err(ErrorCode::InvalidData, "DuctBadge kind is invalid");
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

auto DuctBadge(const ui_runtime::UiDrawContext& ui, const DuctBadgeDesc& desc) -> Result<void> {
    auto kind = ValidateBadgeKind(desc.kind);
    if (kind.IsErr()) {
        return kind;
    }
    auto label = detail::ValidateStableLabel(desc.label, "DuctBadge");
    if (label.IsErr()) {
        return label;
    }

    auto context = detail::MakeDguiContext(ui, "DuctBadge");
    if (context.IsErr()) {
        return Result<void>::Err(context.GetError(), std::string(context.GetMessage()));
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctBadge requires a live ImGui context");
    }
    if (ImGui::GetWindowDrawList() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctBadge requires an active ImGui window");
    }

    const dgui::DguiContext ctx = context.Unwrap();
    const float padX = ctx.style.metrics.padSm;
    const float padY = ctx.style.metrics.padXs;
    auto textSize = dgui::MeasureText(ctx, desc.label, imgui_theme::EditorFontRole::Small);
    if (textSize.IsErr()) {
        return Result<void>::Err(textSize.GetError(), std::string(textSize.GetMessage()));
    }
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    const dgui::DguiRect rect{
        .min = dgui::DguiVec2{.x = cursor.x, .y = cursor.y},
        .max = dgui::DguiVec2{.x = cursor.x + textSize.Unwrap().x + padX * 2.0F,
                              .y = cursor.y + textSize.Unwrap().y + padY * 2.0F},
    };
    ImGui::Dummy(ImVec2{rect.Width(), rect.Height()});

    auto surface = dgui::DrawSurface(ctx, dgui::DguiSurfaceDesc{
                                              .rect = rect,
                                              .surface = dgui::DguiSurfaceRole::Inset,
                                              .stroke = StrokeForKind(desc.kind),
                                              .radius = ctx.style.metrics.radiusXs,
                                          });
    if (surface.IsErr()) {
        return surface;
    }
    return dgui::DrawTextClipped(ctx,
                                 dgui::DguiRect{
                                     .min = dgui::DguiVec2{.x = rect.min.x + padX, .y = rect.min.y},
                                     .max = dgui::DguiVec2{.x = rect.max.x - padX, .y = rect.max.y},
                                 },
                                 TextForKind(desc.kind), desc.label, dgui::DguiTextAlign::Center,
                                 imgui_theme::EditorFontRole::Small);
}

} // namespace duct::editor_widgets
