#include "engine/ui/editor_widgets/duct_tool_rail.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto Scale(float value, const DuctToolRailDesc& desc) noexcept -> float {
    return value * desc.scale.Value();
}

[[nodiscard]] auto Intersects(const dgui::DguiRect& first, const dgui::DguiRect& second) noexcept
    -> bool {
    return first.max.x > second.min.x && first.min.x < second.max.x && first.max.y > second.min.y &&
           first.min.y < second.max.y;
}

[[nodiscard]] auto Contains(const dgui::DguiRect& rect, dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.min.x && point.x < rect.max.x && point.y >= rect.min.y &&
           point.y < rect.max.y;
}

[[nodiscard]] auto Intersection(const dgui::DguiRect& rect, const dgui::DguiRect& bounds) noexcept
    -> dgui::DguiRect {
    return {
        .min = {.x = std::max(rect.min.x, bounds.min.x), .y = std::max(rect.min.y, bounds.min.y)},
        .max = {.x = std::min(rect.max.x, bounds.max.x), .y = std::min(rect.max.y, bounds.max.y)},
    };
}

[[nodiscard]] auto PackedSurface(const dgui::DguiContext& context, dgui::DguiSurfaceRole role)
    -> dgui::DguiColor {
    return dgui::PackColor(context.Style().surfaces[static_cast<std::size_t>(role)]);
}

[[nodiscard]] auto PackedStroke(const dgui::DguiContext& context, dgui::DguiStrokeRole role)
    -> dgui::DguiColor {
    return dgui::PackColor(context.Style().strokes[static_cast<std::size_t>(role)]);
}

[[nodiscard]] auto ValidateMetrics(const DuctToolRailMetrics& metrics) -> Result<void> {
    const std::array positive{
        metrics.buttonSize,         metrics.itemPitch,           metrics.separatorAdvance,
        metrics.iconSize,           metrics.selectedStripeWidth, metrics.auxiliaryIconSize,
        metrics.tooltipWidth,       metrics.tooltipHeight,       metrics.bodyFontSize,
        metrics.annotationFontSize,
    };
    if (std::ranges::any_of(positive,
                            [](float value) { return !std::isfinite(value) || value <= 0.0F; })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolRail requires positive finite size metrics",
                                 ErrorSubsystem::Editor);
    }
    const std::array nonNegative{
        metrics.topInset,
        metrics.sideInset,
        metrics.separatorPositionOffset,
        metrics.dividerStartInset,
        metrics.dividerEndInset,
        metrics.iconInset,
        metrics.panelRounding,
        metrics.itemRounding,
        metrics.auxiliaryBottomInset,
        metrics.auxiliaryIconInset,
        metrics.auxiliaryPressedRounding,
        metrics.auxiliaryHoverRounding,
        metrics.tooltipOffset,
        metrics.tooltipRounding,
        metrics.tooltipTextInset,
        metrics.tooltipLabelTop,
        metrics.tooltipShortcutTop,
        metrics.tooltipHintTop,
    };
    if (std::ranges::any_of(nonNegative,
                            [](float value) { return !std::isfinite(value) || value < 0.0F; })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolRail requires non-negative finite inset metrics",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateFont(const ui_theme::UiFontBinding& font, std::string_view role)
    -> Result<void> {
    if (!font.handle.IsValid() || !std::isfinite(font.sizePx) || font.sizePx <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolRail requires a valid " + std::string(role) + " font",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateItems(const dgui::DguiContext& context, const DuctToolRailDesc& desc)
    -> Result<void> {
    for (std::size_t index = 0; index < desc.items.size(); ++index) {
        const DuctToolRailItemDesc& item = desc.items[index];
        if (!item.id.IsValid() || item.label.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctToolRail items require stable IDs and labels",
                                     ErrorSubsystem::Editor);
        }
        for (std::size_t previous = 0; previous < index; ++previous) {
            if (desc.items[previous].id.value == item.id.value) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "DuctToolRail item IDs must be unique within the rail",
                                         ErrorSubsystem::Editor);
            }
        }
        auto icon = detail::ValidateIconRole(context, item.iconRole, "DuctToolRail item");
        if (icon.IsErr()) {
            return icon;
        }
    }
    if (!desc.auxiliary.has_value()) {
        return Result<void>::Ok();
    }
    const DuctToolRailAuxiliaryDesc& auxiliary = *desc.auxiliary;
    if (!auxiliary.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolRail auxiliary action requires a stable ID",
                                 ErrorSubsystem::Editor);
    }
    for (const DuctToolRailItemDesc& item : desc.items) {
        if (item.id.value == auxiliary.id.value) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctToolRail auxiliary ID must be unique within the rail",
                                     ErrorSubsystem::Editor);
        }
    }
    auto inactive = detail::ValidateIconRole(context, auxiliary.inactiveIconRole,
                                             "DuctToolRail auxiliary action");
    if (inactive.IsErr()) {
        return inactive;
    }
    return detail::ValidateIconRole(context, auxiliary.activeIconRole,
                                    "DuctToolRail auxiliary action");
}

[[nodiscard]] auto AddTooltipText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                                  float drawSize, dgui::DguiVec2 position, dgui::DguiColor color,
                                  std::string_view text) -> Result<void> {
    return canvas.AddText(font, drawSize, position, color, text);
}

} // namespace

auto BuildDuctToolRailLayout(const DuctToolRailDesc& desc) -> Result<DuctToolRailLayout> {
    if (!desc.id.IsValid()) {
        return Result<DuctToolRailLayout>::Err(
            ErrorCode::InvalidData, "DuctToolRail requires a stable ID", ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteRect(desc.rect) || desc.rect.Width() < 0.0F || desc.rect.Height() < 0.0F ||
        !std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F || !std::isfinite(desc.scrollOffset) ||
        desc.scrollOffset < 0.0F) {
        return Result<DuctToolRailLayout>::Err(
            ErrorCode::InvalidData,
            "DuctToolRail requires finite non-reversed geometry, scale in (0,8], and scroll",
            ErrorSubsystem::Editor);
    }
    if (desc.items.empty() || desc.selectedIndex >= desc.items.size()) {
        return Result<DuctToolRailLayout>::Err(
            ErrorCode::InvalidData, "DuctToolRail requires items and a valid selected index",
            ErrorSubsystem::Editor);
    }
    if ((!desc.itemEnabled.empty() && desc.itemEnabled.size() != desc.items.size()) ||
        (!desc.itemEnabled.empty() && !desc.itemEnabled[desc.selectedIndex])) {
        return Result<DuctToolRailLayout>::Err(
            ErrorCode::InvalidData,
            "DuctToolRail item capability mask must match items and enable the selection",
            ErrorSubsystem::Editor);
    }
    auto validMetrics = ValidateMetrics(desc.metrics);
    if (validMetrics.IsErr()) {
        return Result<DuctToolRailLayout>::Err(std::move(validMetrics).TakeError());
    }

    DuctToolRailLayout layout{};
    layout.itemRects.reserve(desc.items.size());
    layout.separatorPositions.reserve(desc.items.size());
    const float sideInset = Scale(desc.metrics.sideInset, desc);
    const float buttonWidth = std::min(Scale(desc.metrics.buttonSize, desc),
                                       std::max(0.0F, desc.rect.Width() - sideInset));
    const float bottomLimit =
        desc.auxiliary.has_value()
            ? std::max(desc.rect.min.y,
                       desc.rect.max.y - Scale(desc.metrics.auxiliaryBottomInset, desc))
            : desc.rect.max.y;
    if (desc.auxiliary.has_value() && buttonWidth > 0.0F && bottomLimit > desc.rect.min.y) {
        const float auxiliaryMinY =
            std::max(desc.rect.min.y, bottomLimit - Scale(desc.metrics.buttonSize, desc));
        layout.auxiliaryRect = dgui::DguiRect{
            .min = {.x = desc.rect.min.x + sideInset, .y = auxiliaryMinY},
            .max = {.x = desc.rect.min.x + sideInset + buttonWidth, .y = bottomLimit},
        };
    }
    const float contentLimit =
        layout.auxiliaryRect.has_value() ? layout.auxiliaryRect->min.y : bottomLimit;
    layout.mainContentRect = {
        .min = desc.rect.min,
        .max = {.x = desc.rect.max.x, .y = std::max(desc.rect.min.y, contentLimit)},
    };

    float naturalY = desc.rect.min.y + Scale(desc.metrics.topInset, desc);
    for (const DuctToolRailItemDesc& item : desc.items) {
        if (item.separatorBefore) {
            naturalY += Scale(desc.metrics.separatorAdvance, desc);
        }
        naturalY += Scale(desc.metrics.itemPitch, desc);
    }
    const float naturalBottom =
        naturalY - Scale(desc.metrics.itemPitch - desc.metrics.buttonSize, desc);
    layout.maximumScrollOffset = std::max(0.0F, naturalBottom - contentLimit);
    layout.scrollOffset = std::min(desc.scrollOffset, layout.maximumScrollOffset);
    layout.mode = layout.mainContentRect.Width() <= 0.0F || layout.mainContentRect.Height() <= 0.0F
                      ? DuctToolRailLayoutMode::Empty
                  : layout.maximumScrollOffset > 0.0F ? DuctToolRailLayoutMode::Scrollable
                                                      : DuctToolRailLayoutMode::Full;

    float y = desc.rect.min.y + Scale(desc.metrics.topInset, desc) - layout.scrollOffset;
    for (const DuctToolRailItemDesc& item : desc.items) {
        if (item.separatorBefore) {
            layout.separatorPositions.push_back(y +
                                                Scale(desc.metrics.separatorPositionOffset, desc));
            y += Scale(desc.metrics.separatorAdvance, desc);
        }
        const dgui::DguiRect itemRect{
            .min = {.x = desc.rect.min.x + sideInset, .y = y},
            .max = {.x = desc.rect.min.x + sideInset + buttonWidth,
                    .y = y + Scale(desc.metrics.buttonSize, desc)},
        };
        if (Intersects(itemRect, layout.mainContentRect)) {
            layout.itemRects.push_back(Intersection(itemRect, layout.mainContentRect));
        } else {
            const dgui::DguiVec2 point{
                .x = std::clamp(itemRect.min.x, layout.mainContentRect.min.x,
                                layout.mainContentRect.max.x),
                .y = std::clamp(itemRect.min.y, layout.mainContentRect.min.y,
                                layout.mainContentRect.max.y),
            };
            layout.itemRects.push_back({.min = point, .max = point});
        }
        y += Scale(desc.metrics.itemPitch, desc);
    }
    return Result<DuctToolRailLayout>::Ok(std::move(layout));
}

auto DuctToolRail(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                  dgui::DguiCanvas& foregroundCanvas, const DuctToolRailDesc& desc)
    -> Result<DuctToolRailResult> {
    auto validContext = detail::ValidateContext(context, "DuctToolRail");
    if (validContext.IsErr()) {
        return Result<DuctToolRailResult>::Err(std::move(validContext).TakeError());
    }
    if (canvas.Layer() != dgui::DguiCanvasLayer::Window ||
        foregroundCanvas.Layer() != dgui::DguiCanvasLayer::Foreground ||
        canvas.HostFrameSerial() != context.HostFrameSerial() ||
        foregroundCanvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctToolRailResult>::Err(
            ErrorCode::InvalidData, "DuctToolRail requires same-frame window and foreground canvas",
            ErrorSubsystem::Editor);
    }
    const bool hasTooltip = std::ranges::any_of(
        desc.items, [](const DuctToolRailItemDesc& item) { return item.tooltip.has_value(); });
    if (hasTooltip) {
        auto bodyFont = ValidateFont(desc.style.bodyFont, "body");
        if (bodyFont.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(bodyFont).TakeError());
        }
        auto annotationFont = ValidateFont(desc.style.annotationFont, "annotation");
        if (annotationFont.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(annotationFont).TakeError());
        }
    }
    auto validItems = ValidateItems(context, desc);
    if (validItems.IsErr()) {
        return Result<DuctToolRailResult>::Err(std::move(validItems).TakeError());
    }
    auto layoutResult = BuildDuctToolRailLayout(desc);
    if (layoutResult.IsErr()) {
        return Result<DuctToolRailResult>::Err(std::move(layoutResult).TakeError());
    }
    DuctToolRailLayout layout = std::move(layoutResult).Unwrap();
    DuctToolRailResult result{.nextScrollOffset = layout.scrollOffset};
    if (layout.mode == DuctToolRailLayoutMode::Scrollable && desc.interactionEnabled) {
        auto input = dgui::QueryInputState(context);
        if (input.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(input).TakeError());
        }
        if (Contains(layout.mainContentRect, input.Unwrap().pointerPosition) &&
            input.Unwrap().scrollDelta.y != 0.0F) {
            result.nextScrollOffset =
                std::clamp(layout.scrollOffset -
                               input.Unwrap().scrollDelta.y * Scale(desc.metrics.itemPitch, desc),
                           0.0F, layout.maximumScrollOffset);
            DuctToolRailDesc scrolledDesc = desc;
            scrolledDesc.scrollOffset = result.nextScrollOffset;
            auto scrolledLayout = BuildDuctToolRailLayout(scrolledDesc);
            if (scrolledLayout.IsErr()) {
                return Result<DuctToolRailResult>::Err(std::move(scrolledLayout).TakeError());
            }
            layout = std::move(scrolledLayout).Unwrap();
        }
    }

    auto scopeResult = dgui::DguiIdScope::Begin(context, desc.id);
    if (scopeResult.IsErr()) {
        return Result<DuctToolRailResult>::Err(std::move(scopeResult).TakeError());
    }
    auto scope = std::move(scopeResult).Unwrap();
    if (desc.rect.Width() <= 0.0F || desc.rect.Height() <= 0.0F) {
        auto ended = scope.End();
        if (ended.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(ended).TakeError());
        }
        return Result<DuctToolRailResult>::Ok(result);
    }
    auto railFill = canvas.AddRectFilled(desc.rect.min, desc.rect.max, desc.style.surface,
                                         Scale(desc.metrics.panelRounding, desc));
    if (railFill.IsErr()) {
        return Result<DuctToolRailResult>::Err(std::move(railFill).TakeError());
    }

    std::optional<dgui::DguiCanvasClipScope> mainClip;
    if (layout.mode != DuctToolRailLayoutMode::Empty) {
        auto clip = canvas.BeginClipScope(
            {.min = layout.mainContentRect.min, .max = layout.mainContentRect.max});
        if (clip.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(clip).TakeError());
        }
        mainClip.emplace(std::move(clip).Unwrap());
    }

    for (float position : layout.separatorPositions) {
        if (layout.mode == DuctToolRailLayoutMode::Empty ||
            position < layout.mainContentRect.min.y || position >= layout.mainContentRect.max.y) {
            continue;
        }
        auto divider = DrawDuctCompactDivider(
            canvas, DuctCompactDividerDesc{
                        .orientation = DuctCompactDividerOrientation::Horizontal,
                        .position = position,
                        .start = desc.rect.min.x + Scale(desc.metrics.dividerStartInset, desc),
                        .end = desc.rect.max.x - Scale(desc.metrics.dividerEndInset, desc),
                        .baseColor = desc.style.surface,
                    });
        if (divider.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(divider).TakeError());
        }
    }

    for (std::size_t index = 0; index < desc.items.size(); ++index) {
        const DuctToolRailItemDesc& item = desc.items[index];
        const dgui::DguiRect& button = layout.itemRects[index];
        if (layout.mode == DuctToolRailLayoutMode::Empty ||
            !Intersects(button, layout.mainContentRect)) {
            continue;
        }
        const dgui::DguiRect hitRect = Intersection(button, layout.mainContentRect);
        const bool itemEnabled = desc.itemEnabled.empty() || desc.itemEnabled[index];
        auto interaction = canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = item.id, .rect = hitRect, .disabled = !desc.interactionEnabled || !itemEnabled});
        if (interaction.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(interaction).TakeError());
        }
        if (interaction.Unwrap().hovered) {
            result.hoveredIndex = index;
        }
        if (interaction.Unwrap().pressed) {
            result.activatedIndex = index;
        }
        const bool selected = desc.selectedIndex == index;
        const auto state = dgui::ResolveDguiButtonInteractionState(
            interaction.Unwrap(), !desc.interactionEnabled || !itemEnabled, selected);
        dgui::DguiColor fill = 0;
        switch (state) {
        case dgui::DguiButtonInteractionState::Pressed:
            fill = PackedSurface(context, dgui::DguiSurfaceRole::Inset);
            break;
        case dgui::DguiButtonInteractionState::Hovered:
            fill = PackedSurface(context, dgui::DguiSurfaceRole::CardHover);
            break;
        case dgui::DguiButtonInteractionState::Selected:
        case dgui::DguiButtonInteractionState::Disabled:
        case dgui::DguiButtonInteractionState::Idle:
            if (selected) {
                fill = desc.style.selectedSurface;
            }
            break;
        }
        if (fill != 0) {
            auto chrome = canvas.AddRectFilled(button.min, button.max, fill,
                                               Scale(desc.metrics.itemRounding, desc));
            if (chrome.IsErr()) {
                return Result<DuctToolRailResult>::Err(std::move(chrome).TakeError());
            }
        }
        if (selected) {
            auto stripe = canvas.AddRectFilled(
                button.min,
                {.x = button.min.x + Scale(desc.metrics.selectedStripeWidth, desc),
                 .y = button.max.y},
                desc.style.accent);
            if (stripe.IsErr()) {
                return Result<DuctToolRailResult>::Err(std::move(stripe).TakeError());
            }
        }
        const dgui::DguiVec2 iconMin{
            .x = button.min.x + Scale(desc.metrics.iconInset, desc),
            .y = button.min.y + Scale(desc.metrics.iconInset, desc),
        };
        const bool emphasize = selected || state == dgui::DguiButtonInteractionState::Hovered ||
                               state == dgui::DguiButtonInteractionState::Pressed;
        const dgui::DguiColor iconColor =
            !itemEnabled ? desc.style.mutedText
                         : (emphasize ? desc.style.primaryText : desc.style.secondaryText);
        auto icon = canvas.AddIcon(item.iconRole, iconMin,
                                   {.x = iconMin.x + Scale(desc.metrics.iconSize, desc),
                                    .y = iconMin.y + Scale(desc.metrics.iconSize, desc)},
                                   iconColor);
        if (icon.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(icon).TakeError());
        }
    }

    if (mainClip.has_value()) {
        auto ended = mainClip->End();
        if (ended.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(ended).TakeError());
        }
    }

    if (result.hoveredIndex.has_value() && desc.items[*result.hoveredIndex].tooltip.has_value()) {
        const DuctToolRailItemDesc& item = desc.items[*result.hoveredIndex];
        const DuctToolRailTooltipDesc& tooltipContent = *item.tooltip;
        const dgui::DguiRect& button = layout.itemRects[*result.hoveredIndex];
        const dgui::DguiRect tooltip{
            .min = {.x = desc.rect.max.x + Scale(desc.metrics.tooltipOffset, desc),
                    .y = button.min.y},
            .max = {.x = desc.rect.max.x +
                         Scale(desc.metrics.tooltipOffset + desc.metrics.tooltipWidth, desc),
                    .y = button.min.y + Scale(desc.metrics.tooltipHeight, desc)},
        };
        auto tooltipFill =
            foregroundCanvas.AddRectFilled(tooltip.min, tooltip.max, desc.style.tooltipSurface,
                                           Scale(desc.metrics.tooltipRounding, desc));
        if (tooltipFill.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(tooltipFill).TakeError());
        }
        auto tooltipBorder =
            foregroundCanvas.AddRect(tooltip.min, tooltip.max, desc.style.tooltipBorder,
                                     Scale(desc.metrics.tooltipRounding, desc), Scale(1.0F, desc));
        if (tooltipBorder.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(tooltipBorder).TakeError());
        }
        const float bodySize = Scale(desc.metrics.bodyFontSize, desc);
        const float annotationSize = Scale(desc.metrics.annotationFontSize, desc);
        auto label =
            AddTooltipText(foregroundCanvas, desc.style.bodyFont, bodySize,
                           {.x = tooltip.min.x + Scale(desc.metrics.tooltipTextInset, desc),
                            .y = tooltip.min.y + Scale(desc.metrics.tooltipLabelTop, desc)},
                           desc.style.primaryText, item.label);
        if (label.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(label).TakeError());
        }
        auto shortcutSize =
            foregroundCanvas.MeasureText(desc.style.bodyFont, bodySize, tooltipContent.shortcut);
        if (shortcutSize.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(shortcutSize).TakeError());
        }
        auto shortcut =
            AddTooltipText(foregroundCanvas, desc.style.bodyFont, bodySize,
                           {.x = tooltip.max.x - shortcutSize.Unwrap().x -
                                 Scale(desc.metrics.tooltipTextInset, desc),
                            .y = tooltip.min.y + Scale(desc.metrics.tooltipShortcutTop, desc)},
                           desc.style.tooltipShortcut, tooltipContent.shortcut);
        if (shortcut.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(shortcut).TakeError());
        }
        auto hint = AddTooltipText(foregroundCanvas, desc.style.annotationFont, annotationSize,
                                   {.x = tooltip.min.x + Scale(desc.metrics.tooltipTextInset, desc),
                                    .y = tooltip.min.y + Scale(desc.metrics.tooltipHintTop, desc)},
                                   desc.style.mutedText, tooltipContent.hint);
        if (hint.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(hint).TakeError());
        }
    }

    if (desc.auxiliary.has_value() && layout.auxiliaryRect.has_value()) {
        const DuctToolRailAuxiliaryDesc& auxiliary = *desc.auxiliary;
        const dgui::DguiRect& button = *layout.auxiliaryRect;
        auto interaction = canvas.HitTarget(dgui::DguiHitTargetDesc{
            .id = auxiliary.id, .rect = button, .disabled = !desc.interactionEnabled});
        if (interaction.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(interaction).TakeError());
        }
        const auto state = dgui::ResolveDguiButtonInteractionState(interaction.Unwrap(),
                                                                   !desc.interactionEnabled, false);
        if (state == dgui::DguiButtonInteractionState::Pressed) {
            auto pressedFill = canvas.AddRectFilled(
                button.min, button.max, PackedSurface(context, dgui::DguiSurfaceRole::Inset),
                Scale(desc.metrics.auxiliaryPressedRounding, desc));
            if (pressedFill.IsErr()) {
                return Result<DuctToolRailResult>::Err(std::move(pressedFill).TakeError());
            }
            const dgui::DguiColor pressedBorderColor =
                dgui::WithAlpha(PackedStroke(context, dgui::DguiStrokeRole::Subtle), 96);
            auto pressedBorder = canvas.AddRect(button.min, button.max, pressedBorderColor,
                                                Scale(desc.metrics.auxiliaryPressedRounding, desc),
                                                Scale(1.0F, desc));
            if (pressedBorder.IsErr()) {
                return Result<DuctToolRailResult>::Err(std::move(pressedBorder).TakeError());
            }
        } else if (state == dgui::DguiButtonInteractionState::Hovered) {
            auto hoverFill = canvas.AddRectFilled(
                button.min, button.max, PackedSurface(context, dgui::DguiSurfaceRole::CardHover),
                Scale(desc.metrics.auxiliaryHoverRounding, desc));
            if (hoverFill.IsErr()) {
                return Result<DuctToolRailResult>::Err(std::move(hoverFill).TakeError());
            }
        }
        const dgui::DguiVec2 iconMin{
            .x = button.min.x + Scale(desc.metrics.auxiliaryIconInset, desc),
            .y = button.min.y + Scale(desc.metrics.auxiliaryIconInset, desc),
        };
        auto icon = canvas.AddIcon(
            auxiliary.active ? auxiliary.activeIconRole : auxiliary.inactiveIconRole, iconMin,
            {.x = iconMin.x + Scale(desc.metrics.auxiliaryIconSize, desc),
             .y = iconMin.y + Scale(desc.metrics.auxiliaryIconSize, desc)},
            state == dgui::DguiButtonInteractionState::Hovered ||
                    state == dgui::DguiButtonInteractionState::Pressed
                ? desc.style.primaryText
                : desc.style.secondaryText);
        if (icon.IsErr()) {
            return Result<DuctToolRailResult>::Err(std::move(icon).TakeError());
        }
        result.auxiliaryPressed = interaction.Unwrap().pressed;
    }

    auto ended = scope.End();
    if (ended.IsErr()) {
        return Result<DuctToolRailResult>::Err(std::move(ended).TakeError());
    }
    return Result<DuctToolRailResult>::Ok(result);
}

} // namespace duct::editor_widgets
