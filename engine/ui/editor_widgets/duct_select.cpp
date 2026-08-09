#include "engine/ui/editor_widgets/duct_select.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <ranges>
#include <string>
#include <utility>

namespace duct::editor_widgets {

namespace {

struct ResolvedSelectStyle {
    ui_theme::UiFontBinding font{};
    dgui::DguiColor surface = 0;
    dgui::DguiColor surfaceHover = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textDisabled = 0;
    dgui::DguiColor popup = 0;
    dgui::DguiColor popupBorder = 0;
};

[[nodiscard]] auto IsFiniteOrdered(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.max.x > rect.min.x && rect.max.y > rect.min.y;
}

[[nodiscard]] auto ValidateDesc(const DuctSelectDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctSelect requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!IsFiniteOrdered(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctSelect requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.options.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctSelect requires at least one option",
                                 ErrorSubsystem::Editor);
    }
    if (!desc.selectedOption.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctSelect requires a selected option identity",
                                 ErrorSubsystem::Editor);
    }
    if (static_cast<std::size_t>(desc.fontRole) >= ui_theme::kUiFontRoleCount) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctSelect font role is out of range",
                                 ErrorSubsystem::Editor);
    }

    bool selectedFound = false;
    for (std::size_t index = 0; index < desc.options.size(); ++index) {
        const auto& option = desc.options[index];
        if (!option.id.IsValid() || option.label.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctSelect options require stable identities and labels",
                                     ErrorSubsystem::Editor);
        }
        selectedFound = selectedFound || option.id.value == desc.selectedOption.value;
        for (std::size_t other = index + 1; other < desc.options.size(); ++other) {
            if (option.id.value == desc.options[other].id.value) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "DuctSelect option identities must be unique",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    if (!selectedFound) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctSelect selected option is not present in its options",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const ui_theme::UiThemeRuntimeStore& theme,
                                ui_theme::UiColorRole role) -> Result<dgui::DguiColor> {
    DUCT_TRY_ASSIGN(auto color, ui_theme::TryColor(theme, role));
    return Result<dgui::DguiColor>::Ok(dgui::PackColor(color));
}

[[nodiscard]] auto ResolveStyle(const dgui::DguiContext& context, ui_theme::UiFontRole fontRole)
    -> Result<ResolvedSelectStyle> {
    DUCT_TRY(detail::ValidateContext(context, "DuctSelect"));
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<ResolvedSelectStyle>::Err(
            ErrorCode::InvalidData, "DuctSelect requires an active theme", ErrorSubsystem::Editor);
    }
    DUCT_TRY(detail::ValidateIconRole(context, ui_theme::EditorIconRole::EditorChevronDown,
                                      "DuctSelect"));
    DUCT_TRY_ASSIGN(auto font, ui_theme::TryFont(*context.Ui()->theme, fontRole));
    DUCT_TRY_ASSIGN(auto surface,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::SurfaceControl));
    DUCT_TRY_ASSIGN(auto surfaceHover,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::SurfaceControlHover));
    DUCT_TRY_ASSIGN(auto border, ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::Border));
    DUCT_TRY_ASSIGN(auto borderStrong,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::BorderStrong));
    DUCT_TRY_ASSIGN(auto text,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto textSecondary,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto textDisabled,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::TextDisabled));
    DUCT_TRY_ASSIGN(auto popup,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::SurfacePopup));
    DUCT_TRY_ASSIGN(auto popupBorder,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::SurfacePopupBorder));
    return Result<ResolvedSelectStyle>::Ok({
        .font = font,
        .surface = surface,
        .surfaceHover = surfaceHover,
        .border = border,
        .borderStrong = borderStrong,
        .text = text,
        .textSecondary = textSecondary,
        .textDisabled = textDisabled,
        .popup = popup,
        .popupBorder = popupBorder,
    });
}

[[nodiscard]] auto SelectedLabel(const DuctSelectDesc& desc) noexcept -> std::string_view {
    const auto selected = std::ranges::find(desc.options, desc.selectedOption.value,
                                            [](const auto& option) { return option.id.value; });
    return selected->label;
}

[[nodiscard]] auto DrawTrigger(dgui::DguiCanvas& canvas, const dgui::DguiContext& context,
                               const DuctSelectDesc& desc, const ResolvedSelectStyle& style,
                               bool open) -> Result<dgui::DguiInteractionResult> {
    DUCT_TRY_ASSIGN(
        auto interaction,
        canvas.HitTarget({.id = desc.id, .rect = desc.rect, .disabled = desc.disabled}));
    const bool highlighted = !desc.disabled && (interaction.hovered || interaction.active || open);
    const auto fill = highlighted ? style.surfaceHover : style.surface;
    const auto stroke = interaction.focused || open ? style.borderStrong : style.border;
    const float radius = context.Style().metrics.radiusSm;
    DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, fill, radius));
    DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, stroke, radius,
                            context.Style().metrics.border));

    const float padding = context.Style().metrics.padSm;
    const float iconEdge =
        std::max(1.0F, std::min(style.font.sizePx,
                                desc.rect.Height() - context.Style().metrics.padXs * 2.0F));
    const dgui::DguiRect iconRect{
        .min = {.x = desc.rect.max.x - padding - iconEdge,
                .y = desc.rect.min.y + (desc.rect.Height() - iconEdge) * 0.5F},
        .max = {.x = desc.rect.max.x - padding,
                .y = desc.rect.min.y + (desc.rect.Height() + iconEdge) * 0.5F},
    };
    const dgui::DguiVec2 textMin{
        .x = desc.rect.min.x + padding,
        .y = desc.rect.min.y + (desc.rect.Height() - style.font.sizePx) * 0.5F,
    };
    const dgui::DguiVec2 textMax{.x = iconRect.min.x - context.Style().metrics.gapXs,
                                 .y = desc.rect.max.y};
    const auto textColor = desc.disabled ? style.textDisabled : style.text;
    const auto iconColor = desc.disabled ? style.textDisabled : style.textSecondary;
    DUCT_TRY(canvas.AddTextClipped(style.font, textMin, textColor, SelectedLabel(desc), textMin,
                                   textMax));
    DUCT_TRY(canvas.AddIcon(ui_theme::EditorIconRole::EditorChevronDown, iconRect.min, iconRect.max,
                            iconColor));
    return Result<dgui::DguiInteractionResult>::Ok(interaction);
}

} // namespace

auto DuctSelect(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                const DuctSelectDesc& desc) -> Result<DuctSelectResult> {
    DUCT_TRY(ValidateDesc(desc));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctSelectResult>::Err(
            ErrorCode::InvalidData, "DuctSelect requires a canvas from the active DGUI frame",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto style, ResolveStyle(context, desc.fontRole));

    const std::string popupId = std::string(desc.id.value) + ".popup";
    DUCT_TRY_ASSIGN(const bool wasOpen, dgui::IsPopupOpen(context, popupId));
    DUCT_TRY_ASSIGN(auto trigger, DrawTrigger(canvas, context, desc, style, wasOpen));
    const bool closeRequested = !desc.disabled && wasOpen && trigger.pressed;
    if (!desc.disabled && !wasOpen && trigger.pressed) {
        DUCT_TRY(dgui::OpenPopup(context, popupId));
    }

    DuctSelectResult result{.trigger = trigger, .popupVisible = wasOpen || trigger.pressed};
    DUCT_TRY(dgui::SetNextWindowPosition(
        context, {.x = desc.rect.min.x, .y = desc.rect.max.y + context.Style().metrics.gapXs}));
    DUCT_TRY(dgui::SetNextWindowSize(context, {.x = desc.rect.Width(), .y = 0.0F}));
    DUCT_TRY_ASSIGN(
        auto popupStyle,
        dgui::DguiStyleScope::Begin(context, {.preset = dgui::DguiStylePreset::Popup,
                                              .padding = {.x = context.Style().metrics.padXs,
                                                          .y = context.Style().metrics.padXs},
                                              .firstColor = style.popup,
                                              .secondColor = style.popupBorder,
                                              .popupRounding = context.Style().metrics.radiusSm}));
    DUCT_TRY_ASSIGN(auto popup, dgui::DguiPopupScope::Begin(
                                    context, {.stableId = popupId, .autoResize = true}));
    if (popup.IsVisible()) {
        result.popupVisible = !closeRequested && !desc.disabled;
        if (closeRequested || desc.disabled) {
            DUCT_TRY(dgui::CloseCurrentPopup(context));
        } else {
            for (const auto& option : desc.options) {
                const std::string optionId = popupId + ".option." + std::string(option.id.value);
                DUCT_TRY_ASSIGN(auto drawn,
                                dgui::SelectOption(context, {.id = {.value = optionId},
                                                             .label = option.label,
                                                             .selected = option.id.value ==
                                                                         desc.selectedOption.value,
                                                             .fontRole = desc.fontRole}));
                if (drawn.interaction.pressed) {
                    result.committedOption = option.id;
                    result.popupVisible = false;
                    DUCT_TRY(dgui::CloseCurrentPopup(context));
                }
            }
        }
        DUCT_TRY(popup.End());
    }
    DUCT_TRY(popupStyle.End());
    return Result<DuctSelectResult>::Ok(result);
}

} // namespace duct::editor_widgets
