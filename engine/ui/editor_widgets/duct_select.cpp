#include "engine/ui/editor_widgets/duct_select.h"
#include "engine/ui/editor_widgets/duct_tooltip.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"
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
    ui_theme::FontBinding font{};
    dgui::Color surface = 0;
    dgui::Color surfaceHover = 0;
    dgui::Color border = 0;
    dgui::Color borderStrong = 0;
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textDisabled = 0;
};

[[nodiscard]] auto ValidateOptions(std::span<const SelectOptionDesc> options,
                                   dgui::Id selectedOption, ui_theme::FontRole fontRole)
    -> Result<void> {
    if (options.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Select requires at least one option",
                                 ErrorSubsystem::Editor);
    }
    if (static_cast<std::size_t>(fontRole) >= ui_theme::kFontRoleCount) {
        return Result<void>::Err(ErrorCode::InvalidData, "Select font role is out of range",
                                 ErrorSubsystem::Editor);
    }

    bool selectedFound = false;
    for (std::size_t index = 0; index < options.size(); ++index) {
        const auto& option = options[index];
        if (!option.id.IsValid() || option.label.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Select options require stable identities and labels",
                                     ErrorSubsystem::Editor);
        }
        if (option.iconOnly && !option.iconRole) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Select icon-only rows require a resource icon",
                                     ErrorSubsystem::Editor);
        }
        selectedFound = selectedFound || option.id.value == selectedOption.value;
        for (std::size_t other = index + 1; other < options.size(); ++other) {
            if (option.id.value == options[other].id.value) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Select option identities must be unique",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    if (selectedOption.IsValid() && !selectedFound) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Select selected option is not present in its options",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateDesc(const SelectDesc& desc) -> Result<void> {
    if (!desc.id.IsValid() || !dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Select requires a stable id and finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!desc.selectedOption.IsValid() && desc.placeholder.empty())
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Select requires a selected option or placeholder",
                                 ErrorSubsystem::Editor);
    return ValidateOptions(desc.options, desc.selectedOption, desc.fontRole);
}

[[nodiscard]] auto ResolveColor(const dgui::Context& context, ui_theme::ColorRole role)
    -> Result<dgui::Color> {
    return context.ResolveColor(role);
}

[[nodiscard]] auto ResolveStyle(const dgui::Context& context, ui_theme::FontRole fontRole)
    -> Result<ResolvedSelectStyle> {
    DUCT_TRY(detail::ValidateContext(context, "Select"));
    DUCT_TRY(
        detail::ValidateIconRole(context, ui_theme::EditorIconRole::EditorChevronDown, "Select"));
    DUCT_TRY_ASSIGN(auto font, context.ResolveFont(fontRole));
    DUCT_TRY_ASSIGN(auto surface, ResolveColor(context, ui_theme::ColorRole::SurfaceControl));
    DUCT_TRY_ASSIGN(auto surfaceHover,
                    ResolveColor(context, ui_theme::ColorRole::SurfaceControlHover));
    DUCT_TRY_ASSIGN(auto border, ResolveColor(context, ui_theme::ColorRole::Border));
    DUCT_TRY_ASSIGN(auto borderStrong, ResolveColor(context, ui_theme::ColorRole::BorderStrong));
    DUCT_TRY_ASSIGN(auto text, ResolveColor(context, ui_theme::ColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto textSecondary, ResolveColor(context, ui_theme::ColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto textDisabled, ResolveColor(context, ui_theme::ColorRole::TextDisabled));
    return Result<ResolvedSelectStyle>::Ok({
        .font = font,
        .surface = surface,
        .surfaceHover = surfaceHover,
        .border = border,
        .borderStrong = borderStrong,
        .text = text,
        .textSecondary = textSecondary,
        .textDisabled = textDisabled,
    });
}

} // namespace

auto DrawSelectTrigger(const dgui::Context& context, dgui::Canvas& canvas,
                       const SelectTriggerDesc& desc) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(desc.rect) ||
        static_cast<std::size_t>(desc.fontRole) >= ui_theme::kFontRoleCount) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Select trigger requires valid geometry and font role",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto style, ResolveStyle(context, desc.fontRole));
    const auto& interaction = desc.interaction;
    const bool highlighted =
        !desc.disabled && (interaction.hovered || interaction.active || desc.open);
    const bool chip = desc.triggerStyle == SelectTriggerStyle::LayerChip;
    const bool compact = desc.triggerStyle == SelectTriggerStyle::CompactInset;
    DUCT_TRY_ASSIGN(auto layoutScale, context.LayoutScale());
    const float scale = layoutScale.Value();
    float radius = context.Style().metrics.radiusSm;
    if (compact) {
        radius = 2 * scale;
        DUCT_TRY(DrawInsetSurface(context, canvas,
                                  {.rect = desc.rect, .rounding = radius, .scale = layoutScale}));
        if (!desc.disabled && (interaction.hovered || interaction.active))
            DUCT_TRY(
                canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.surfaceHover, radius));
        if (desc.open || interaction.focused)
            DUCT_TRY(
                canvas.AddRect(desc.rect.min, desc.rect.max, style.borderStrong, radius, scale));
    } else if (chip) {
        radius = 3 * scale;
        DUCT_TRY_ASSIGN(auto fill,
                        ResolveColor(context, highlighted ? ui_theme::ColorRole::SurfaceRaisedHover
                                                          : ui_theme::ColorRole::SurfaceRaised));
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, fill, radius));
        if (highlighted || interaction.focused)
            DUCT_TRY(
                canvas.AddRect(desc.rect.min, desc.rect.max,
                               desc.open || interaction.focused ? style.borderStrong : style.border,
                               radius, scale));
    } else if (desc.inset) {
        DUCT_TRY(DrawFormFieldSurface(context, canvas, desc.rect, radius,
                                      highlighted || interaction.focused,
                                      ui_theme::ColorRole::SurfaceInset));
    } else {
        const auto fill = highlighted ? style.surfaceHover : style.surface;
        const auto stroke = interaction.focused || desc.open ? style.borderStrong : style.border;
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, fill, radius));
        DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, stroke, radius, 1.0F));
    }

    const float padding = chip ? 5 * scale : context.Style().metrics.padSm;
    const float iconEdge =
        chip || compact
            ? 9 * scale
            : std::max(1.0F, std::min(style.font.sizePx,
                                      desc.rect.Height() - context.Style().metrics.padXs * 2.0F));
    const dgui::Rect iconRect{
        .min = {.x = desc.rect.max.x - padding - iconEdge,
                .y = desc.rect.min.y + (desc.rect.Height() - iconEdge) * 0.5F},
        .max = {.x = desc.rect.max.x - padding,
                .y = desc.rect.min.y + (desc.rect.Height() + iconEdge) * 0.5F},
    };
    dgui::Vec2 textMin{
        .x = desc.rect.min.x + padding,
        .y = desc.rect.min.y + (desc.rect.Height() - style.font.sizePx) * 0.5F,
    };
    const dgui::Vec2 textMax{.x = iconRect.min.x -
                                  (chip ? 5 * scale : context.Style().metrics.gapXs),
                             .y = desc.rect.max.y};
    const auto textColor = desc.disabled ? style.textDisabled : style.text;
    const auto iconColor = desc.disabled || ((compact || chip) && !highlighted)
                               ? style.textDisabled
                               : style.textSecondary;
    if (chip) {
        const dgui::Vec2 center{desc.rect.min.x + 9.5F * scale,
                                desc.rect.min.y + desc.rect.Height() * 0.5F};
        if (desc.swatchColor)
            DUCT_TRY(canvas.AddCircleFilled(center, 3.5F * scale, *desc.swatchColor));
        else
            DUCT_TRY(canvas.AddCircle(center, 3.5F * scale, style.textDisabled, 16, 1.2F * scale));
        textMin.x = desc.rect.min.x + 18 * scale;
        DUCT_TRY_ASSIGN(auto label, canvas.ElideText(style.font, desc.label,
                                                     std::max(0.0F, textMax.x - textMin.x),
                                                     dgui::TextElideMode::End));
        DUCT_TRY(
            canvas.AddTextClipped(style.font, textMin, textColor, label.text, textMin, textMax));
    } else {
        DUCT_TRY(
            canvas.AddTextClipped(style.font, textMin, textColor, desc.label, textMin, textMax));
    }
    DUCT_TRY(canvas.AddIcon(ui_theme::EditorIconRole::EditorChevronDown, iconRect.min, iconRect.max,
                            iconColor));
    return Result<void>::Ok();
}

auto Select(const dgui::Context& context, dgui::Canvas& canvas, const SelectDesc& desc)
    -> Result<SelectResult> {
    DUCT_TRY(ValidateDesc(desc));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<SelectResult>::Err(ErrorCode::InvalidData,
                                         "Select requires a canvas from the active DGUI frame",
                                         ErrorSubsystem::Editor);
    }

    const std::string popupId = std::string(desc.id.value) + ".popup";
    DUCT_TRY_ASSIGN(const bool wasOpen, dgui::IsPopupOpen(context, popupId));
    DUCT_TRY_ASSIGN(
        auto trigger,
        canvas.HitTarget({.id = desc.id, .rect = desc.rect, .disabled = desc.disabled}));
    const auto selected = std::ranges::find(desc.options, desc.selectedOption.value,
                                            [](const auto& option) { return option.id.value; });
    DUCT_TRY(DrawSelectTrigger(
        context, canvas,
        {.rect = desc.rect,
         .label = selected == desc.options.end() ? desc.placeholder : selected->label,
         .fontRole = desc.fontRole,
         .interaction = trigger,
         .open = wasOpen,
         .disabled = desc.disabled,
         .inset = desc.inset,
         .triggerStyle = desc.triggerStyle,
         .swatchColor = selected == desc.options.end() ? std::nullopt : selected->swatchColor}));
    DUCT_TRY_ASSIGN(
        auto popup,
        SelectPopup(context, canvas,
                    {.id = {.value = popupId},
                     .anchor = desc.rect,
                     .options = desc.options,
                     .selectedOption = desc.selectedOption,
                     .fontRole = desc.fontRole,
                     .region = desc.inset ? SelectPopupRegion::Inset : SelectPopupRegion::Ordinary,
                     .openRequested = !desc.disabled && !wasOpen && trigger.pressed,
                     .closeRequested = desc.disabled || (wasOpen && trigger.pressed),
                     .interactionEnabled = !desc.disabled,
                     .minWidth = desc.popupMinWidth,
                     .bounds = desc.popupBounds}));
    return Result<SelectResult>::Ok({.trigger = trigger,
                                     .committedOption = popup.committedOption,
                                     .popupVisible = popup.visible});
}

auto SelectPopup(const dgui::Context& context, dgui::Canvas& hostCanvas,
                 const SelectPopupDesc& desc) -> Result<SelectPopupResult> {
    if (!desc.id.IsValid() || !dgui::IsFiniteNonEmptyRect(desc.anchor) ||
        !std::isfinite(desc.minWidth) || desc.minWidth < 0.0F ||
        (desc.bounds && !dgui::IsFiniteNonEmptyRect(*desc.bounds)) ||
        hostCanvas.HostFrameSerial() == 0 ||
        hostCanvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<SelectPopupResult>::Err(
            ErrorCode::InvalidData, "Select popup requires a stable id, anchor and active canvas",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateOptions(desc.options, desc.selectedOption, desc.fontRole));
    const bool inset = desc.region == SelectPopupRegion::Inset;
    const bool viewport = !inset && desc.region != SelectPopupRegion::Ordinary;
    const bool layout = desc.region == SelectPopupRegion::ViewportLayout;
    if (viewport && desc.region != SelectPopupRegion::ViewportText && !layout) {
        return Result<SelectPopupResult>::Err(
            ErrorCode::InvalidData, "Select popup region is out of range", ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(const bool wasOpen, dgui::IsPopupOpen(context, desc.id.value));
    if (desc.openRequested && desc.interactionEnabled && !desc.closeRequested && !wasOpen) {
        DUCT_TRY(dgui::OpenPopup(context, desc.id.value));
    } else if (!wasOpen) {
        return Result<SelectPopupResult>::Ok({});
    }

    DUCT_TRY_ASSIGN(auto font, context.ResolveFont(desc.fontRole));
    DUCT_TRY_ASSIGN(auto surface, context.ResolveColor(inset ? ui_theme::ColorRole::SurfaceInset
                                                             : ui_theme::ColorRole::SurfacePopup));
    DUCT_TRY_ASSIGN(auto border, context.ResolveColor(ui_theme::ColorRole::SurfacePopupBorder));
    DUCT_TRY_ASSIGN(auto text, context.ResolveColor(ui_theme::ColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto disabledText, context.ResolveColor(ui_theme::ColorRole::TextDisabled));
    DUCT_TRY_ASSIGN(auto selected, context.ResolveColor(ui_theme::ColorRole::SurfaceSelected));
    DUCT_TRY_ASSIGN(auto hovered, context.ResolveColor(ui_theme::ColorRole::SurfaceRaisedHover));
    DUCT_TRY_ASSIGN(auto active, context.ResolveColor(ui_theme::ColorRole::SurfaceActive));
    DUCT_TRY_ASSIGN(auto transparent,
                    context.ResolveColor(ui_theme::ColorRole::OverlayTransparent));
    DUCT_TRY_ASSIGN(auto accent, context.ResolveColor(ui_theme::ColorRole::Accent));
    detail::ViewportPopupStyle viewportStyle;
    if (viewport) {
        DUCT_TRY_ASSIGN(viewportStyle, detail::ResolveViewportPopupStyle(context));
        font = viewportStyle.font;
        surface = viewportStyle.shell;
        border = viewportStyle.border;
        hovered = viewportStyle.hover;
        active = viewportStyle.active;
    }
    DUCT_TRY_ASSIGN(auto layoutScale, context.LayoutScale());
    const float scale = layoutScale.Value();
    const auto hostOrigin = hostCanvas.WindowPosition();
    const auto hostSize = hostCanvas.WindowSize();
    const dgui::Rect hostBounds{hostOrigin, {hostOrigin.x + hostSize.x, hostOrigin.y + hostSize.y}};
    const float shellPad = viewport ? viewportStyle.shellPad : 4.0F * scale;
    const float rowPad = viewport ? viewportStyle.textInset : 8.0F * scale;
    const float rowHeight = viewport ? viewportStyle.rowHeight : 24.0F * scale;
    const float rounding = viewport ? viewportStyle.rounding : 2.0F * scale;
    const float iconSize = 18.0F * scale;
    const float iconGap = 8.0F * scale;
    const float swatchRadius = 3.5F * scale;
    const float swatchAdvance = 12 * scale;
    float labelWidth = 0.0F;
    ui_theme::FontBinding sectionFont{};
    dgui::Color sectionText = 0;
    float sectionHeight = 0.0F;
    if (std::ranges::any_of(desc.options,
                            [](const auto& option) { return !option.sectionLabel.empty(); })) {
        DUCT_TRY_ASSIGN(sectionFont, context.ResolveFont(ui_theme::FontRole::Annotation));
        DUCT_TRY_ASSIGN(sectionText, context.ResolveColor(ui_theme::ColorRole::TextSecondary));
        sectionHeight = sectionFont.sizePx + 2.0F * shellPad;
    }
    float sectionsHeight = 0.0F;
    for (std::size_t index = 0; index < desc.options.size(); ++index) {
        const auto& option = desc.options[index];
        if (!option.sectionLabel.empty()) {
            sectionsHeight += sectionHeight + (index == 0 ? 0.0F : shellPad);
            DUCT_TRY_ASSIGN(auto measured,
                            hostCanvas.MeasureText(sectionFont, option.sectionLabel));
            labelWidth = std::max(labelWidth, measured.x);
        }
        if (option.iconRole) {
            DUCT_TRY(detail::ValidateIconRole(context, *option.iconRole, "Select option"));
        }
        DUCT_TRY_ASSIGN(auto measured, hostCanvas.MeasureText(font, option.label));
        const bool hasIcon = option.iconRole.has_value();
        const float contentWidth = option.iconOnly
                                       ? iconSize
                                       : measured.x + (hasIcon ? iconSize + iconGap : 0.0F) +
                                             (option.swatchColor ? swatchAdvance : 0.0F);
        labelWidth = std::max(labelWidth, contentWidth);
    }
    const float naturalWidth =
        layout ? 64.0F * scale
               : std::ceil(std::max(
                     {viewport ? viewportStyle.minWidth : desc.anchor.Width(), desc.minWidth,
                      labelWidth + rowPad + (viewport ? viewportStyle.endInset : rowPad) +
                          2.0F * shellPad}));
    const float width = desc.bounds ? std::min(naturalWidth, desc.bounds->Width()) : naturalWidth;
    const float x =
        desc.bounds ? std::clamp(desc.anchor.min.x, desc.bounds->min.x, desc.bounds->max.x - width)
        : layout    ? desc.anchor.max.x - width
                    : desc.anchor.min.x;
    const float height = std::ceil(rowHeight * static_cast<float>(desc.options.size()) +
                                   2.0F * shellPad + sectionsHeight);
    DUCT_TRY(dgui::SetNextWindowPosition(
        context, {.x = x,
                  .y = desc.anchor.max.y +
                       (viewport ? viewportStyle.anchorGap : context.Style().metrics.gapXs)}));
    DUCT_TRY(dgui::SetNextWindowSize(context, {.x = width, .y = height}));
    // The native popup owns input and placement; all shell pixels belong to this recipe.
    DUCT_TRY_ASSIGN(auto popupStyle,
                    dgui::StyleScope::Begin(context, {.preset = dgui::StylePreset::Popup,
                                                      .padding = {shellPad, shellPad},
                                                      .firstColor = transparent,
                                                      .secondColor = transparent,
                                                      .popupRounding = rounding}));
    DUCT_TRY_ASSIGN(auto popup, dgui::PopupScope::Begin(context, {.stableId = desc.id.value,
                                                                  .noResize = true,
                                                                  .noMove = true,
                                                                  .noScrollbar = true,
                                                                  .noScrollWithMouse = true}));
    SelectPopupResult result{.visible = popup.IsVisible()};
    if (popup.IsVisible()) {
        const bool escaped = popup.Interaction().escapePressed;
        if (desc.closeRequested || escaped) {
            result.visible = false;
            if (!escaped)
                DUCT_TRY(dgui::CloseCurrentPopup(context));
        } else {
            DUCT_TRY_ASSIGN(auto canvas, hostCanvas.CreateForActiveWindow());
            const auto origin = canvas.WindowPosition();
            const auto size = canvas.WindowSize();
            const dgui::Vec2 maximum{origin.x + size.x, origin.y + size.y};
            // Native content clipping excludes its border; this recipe paints the whole shell.
            DUCT_TRY_ASSIGN(
                auto shellClip,
                canvas.BeginClipScope({.min = origin, .max = maximum, .intersect = false}));
            if (viewport) {
                DUCT_TRY(detail::DrawViewportPopupShell(canvas, {.min = origin, .max = maximum},
                                                        viewportStyle));
            } else {
                DUCT_TRY(canvas.AddRectFilled(origin, maximum, surface, rounding));
                const float halfBorder = scale * 0.5F;
                DUCT_TRY(canvas.AddRect({origin.x + halfBorder, origin.y + halfBorder},
                                        {maximum.x - halfBorder, maximum.y - halfBorder}, border,
                                        rounding, scale));
            }
            float y = origin.y + shellPad;
            std::optional<dgui::Rect> tooltipRow;
            std::string_view tooltipTitle;
            for (std::size_t index = 0; index < desc.options.size(); ++index) {
                const auto& option = desc.options[index];
                if (!option.sectionLabel.empty()) {
                    y += index == 0 ? 0.0F : shellPad;
                    DUCT_TRY(canvas.AddTextClipped(
                        sectionFont, {origin.x + shellPad + rowPad, y + shellPad}, sectionText,
                        option.sectionLabel, {origin.x + shellPad, y},
                        {maximum.x - shellPad, y + sectionHeight}));
                    y += sectionHeight;
                }
                const dgui::Rect row{{origin.x + shellPad, y},
                                     {maximum.x - shellPad, y + rowHeight}};
                const std::string optionId =
                    std::string(desc.id.value) + ".option." + std::string(option.id.value);
                const bool disabled = !desc.interactionEnabled || option.disabled;
                DUCT_TRY_ASSIGN(auto interaction, canvas.HitTarget({.id = {.value = optionId},
                                                                    .rect = row,
                                                                    .disabled = disabled}));
                const bool isSelected = option.id.value == desc.selectedOption.value;
                if ((!viewport && isSelected) || interaction.hovered || interaction.active) {
                    const auto fill = interaction.active    ? active
                                      : interaction.hovered ? hovered
                                                            : selected;
                    DUCT_TRY(canvas.AddRectFilled(
                        {row.min.x, row.min.y + (viewport ? 0.0F : scale)},
                        {row.max.x, row.max.y - (viewport ? 0.0F : scale)}, fill,
                        viewport ? viewportStyle.rowRounding : 2.0F * scale));
                }
                if (viewport && isSelected) {
                    DUCT_TRY(canvas.AddCircleFilled(
                        {row.min.x + (layout ? 6.0F : 7.0F) * scale, row.min.y + rowHeight * 0.5F},
                        2.0F * scale, disabled ? disabledText : accent));
                }
                float textX = row.min.x + rowPad;
                if (option.swatchColor && !option.iconOnly) {
                    DUCT_TRY(
                        canvas.AddCircleFilled({textX + swatchRadius, row.min.y + rowHeight * 0.5F},
                                               swatchRadius, *option.swatchColor));
                    textX += swatchAdvance;
                }
                if (option.iconRole) {
                    const float iconX =
                        option.iconOnly ? row.min.x + (row.Width() - iconSize) * 0.5F : textX;
                    const float iconY = row.min.y + (rowHeight - iconSize) * 0.5F;
                    const dgui::Rect iconRect{{iconX, iconY}, {iconX + iconSize, iconY + iconSize}};
                    const auto color = disabled ? disabledText : text;
                    DUCT_TRY(canvas.AddIcon(*option.iconRole, iconRect.min, iconRect.max, color));
                    textX += iconSize + iconGap;
                }
                if (!option.iconOnly) {
                    DUCT_TRY(canvas.AddTextClipped(
                        font, {textX, row.min.y + (rowHeight - font.sizePx) * 0.5F},
                        disabled ? disabledText : text, option.label, row.min, row.max));
                } else if (!disabled) {
                    DUCT_TRY_ASSIGN(const bool ready,
                                    TooltipReady(context, {optionId}, interaction.hovered,
                                                 interaction.focused));
                    if (ready) {
                        tooltipRow = row;
                        tooltipTitle = option.label;
                    }
                }
                if (interaction.pressed && !disabled) {
                    result.committedOption = option.id;
                    result.visible = false;
                    DUCT_TRY(dgui::CloseCurrentPopup(context));
                }
                y += rowHeight;
            }
            DUCT_TRY(shellClip.End());
            if (tooltipRow && result.visible) {
                DUCT_TRY(DrawStandardTooltip(context, canvas, {.title = tooltipTitle}, *tooltipRow,
                                             hostBounds, layoutScale));
            }
        }
        DUCT_TRY(popup.End());
    }
    DUCT_TRY(popupStyle.End());
    return Result<SelectPopupResult>::Ok(result);
}

} // namespace duct::editor_widgets
