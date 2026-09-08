#include "engine/ui/editor_widgets/duct_dock_empty_state.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateMetrics(const DockEmptyStateMetrics& metrics) -> Result<void> {
    const float values[]{metrics.contentWidth,      metrics.iconSize,
                         metrics.iconToTitleGap,    metrics.titleHeight,
                         metrics.titleToDetailGap,  metrics.detailHeight,
                         metrics.detailToActionGap, metrics.actionWidth,
                         metrics.actionHeight,      metrics.actionRounding};
    for (const float value : values) {
        if (!std::isfinite(value) || value < 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Duct dock empty-state metrics are invalid",
                                     ErrorSubsystem::Editor);
        }
    }
    if (metrics.contentWidth <= 0.0F || metrics.iconSize <= 0.0F || metrics.titleHeight <= 0.0F ||
        metrics.detailHeight <= 0.0F || metrics.actionWidth <= 0.0F ||
        metrics.actionHeight <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Duct dock empty-state dimensions must be positive",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CenteredRect(const dgui::Rect& parent, float width, float height,
                                float centerY) noexcept -> dgui::Rect {
    const float centerX = (parent.min.x + parent.max.x) * 0.5F;
    return dgui::Rect{
        .min = {.x = centerX - width * 0.5F, .y = centerY - height * 0.5F},
        .max = {.x = centerX + width * 0.5F, .y = centerY + height * 0.5F},
    };
}

[[nodiscard]] auto DrawCenteredText(dgui::Canvas& canvas, const ui_theme::UiFontBinding& font,
                                    const dgui::Rect& rect, dgui::Color color,
                                    const char* text) -> Result<void> {
    auto measured = canvas.MeasureText(font, text);
    if (measured.IsErr()) {
        return Result<void>::Err(std::move(measured).TakeError());
    }
    const dgui::Vec2 position{
        .x = rect.min.x + (rect.Width() - measured.Unwrap().x) * 0.5F,
        .y = rect.min.y + (rect.Height() - measured.Unwrap().y) * 0.5F,
    };
    return canvas.AddTextClipped(font, position, color, text, rect.min, rect.max);
}

} // namespace

auto ResolveDockEmptyStateStyle(const ui_theme::UiThemeRuntimeTokens& tokens)
    -> Result<DockEmptyStateStyle> {
    const auto titleFont = tokens.fonts[static_cast<std::size_t>(ui_theme::UiFontRole::Ui)];
    const auto detailFont = tokens.fonts[static_cast<std::size_t>(ui_theme::UiFontRole::Small)];
    if (!titleFont.handle.IsValid() || !detailFont.handle.IsValid() ||
        !std::isfinite(titleFont.sizePx) || titleFont.sizePx <= 0.0F ||
        !std::isfinite(detailFont.sizePx) || detailFont.sizePx <= 0.0F) {
        return Result<DockEmptyStateStyle>::Err(
            ErrorCode::InvalidData, "Duct dock empty state requires resolved Duct fonts",
            ErrorSubsystem::Editor);
    }
    const auto color = [&tokens](ui_theme::UiColorRole role) noexcept {
        return dgui::PackColor(tokens.colors[static_cast<std::size_t>(role)]);
    };
    return Result<DockEmptyStateStyle>::Ok(DockEmptyStateStyle{
        .titleFont = titleFont,
        .detailFont = detailFont,
        .titleText = color(ui_theme::UiColorRole::TextPrimary),
        .detailText = color(ui_theme::UiColorRole::TextSecondary),
        .icon = color(ui_theme::UiColorRole::TextSecondary),
        .actionSurface = color(ui_theme::UiColorRole::SurfaceRaised),
        .actionSurfaceHovered = color(ui_theme::UiColorRole::SurfaceRaisedHover),
        .actionSurfacePressed = color(ui_theme::UiColorRole::SurfaceActive),
        .actionBorder = color(ui_theme::UiColorRole::BorderStrong),
        .actionText = color(ui_theme::UiColorRole::TextPrimary),
    });
}

auto BuildDockEmptyStateLayout(const DockEmptyStateDesc& desc)
    -> Result<DockEmptyStateLayout> {
    if (!desc.id.IsValid() || !dgui::IsFiniteRect(desc.centralRect) ||
        desc.centralRect.Width() < 0.0F || desc.centralRect.Height() < 0.0F) {
        return Result<DockEmptyStateLayout>::Err(
            ErrorCode::InvalidData,
            "Duct dock empty state requires identity and finite central geometry",
            ErrorSubsystem::Editor);
    }
    auto validMetrics = ValidateMetrics(desc.metrics);
    if (validMetrics.IsErr()) {
        return Result<DockEmptyStateLayout>::Err(std::move(validMetrics).TakeError());
    }

    const float contentHeight = desc.metrics.iconSize + desc.metrics.iconToTitleGap +
                                desc.metrics.titleHeight + desc.metrics.titleToDetailGap +
                                desc.metrics.detailHeight + desc.metrics.detailToActionGap +
                                desc.metrics.actionHeight;
    if (desc.centralRect.Width() < desc.metrics.contentWidth ||
        desc.centralRect.Height() < contentHeight) {
        return Result<DockEmptyStateLayout>::Ok(
            {.centralRect = desc.centralRect, .contentBounds = desc.centralRect});
    }

    const float centerX = (desc.centralRect.min.x + desc.centralRect.max.x) * 0.5F;
    const float contentTop =
        desc.centralRect.min.y + (desc.centralRect.Height() - contentHeight) * 0.5F;
    const dgui::Rect contentBounds{
        .min = {.x = centerX - desc.metrics.contentWidth * 0.5F, .y = contentTop},
        .max = {.x = centerX + desc.metrics.contentWidth * 0.5F, .y = contentTop + contentHeight},
    };
    float cursorY = contentTop;
    const dgui::Rect iconRect =
        CenteredRect(desc.centralRect, desc.metrics.iconSize, desc.metrics.iconSize,
                     cursorY + desc.metrics.iconSize * 0.5F);
    cursorY += desc.metrics.iconSize + desc.metrics.iconToTitleGap;
    const dgui::Rect titleRect =
        CenteredRect(desc.centralRect, desc.metrics.contentWidth, desc.metrics.titleHeight,
                     cursorY + desc.metrics.titleHeight * 0.5F);
    cursorY += desc.metrics.titleHeight + desc.metrics.titleToDetailGap;
    const dgui::Rect detailRect =
        CenteredRect(desc.centralRect, desc.metrics.contentWidth, desc.metrics.detailHeight,
                     cursorY + desc.metrics.detailHeight * 0.5F);
    cursorY += desc.metrics.detailHeight + desc.metrics.detailToActionGap;
    const dgui::Rect actionRect =
        CenteredRect(desc.centralRect, desc.metrics.actionWidth, desc.metrics.actionHeight,
                     cursorY + desc.metrics.actionHeight * 0.5F);

    return Result<DockEmptyStateLayout>::Ok(DockEmptyStateLayout{
        .centralRect = desc.centralRect,
        .contentBounds = contentBounds,
        .iconRect = iconRect,
        .titleRect = titleRect,
        .detailRect = detailRect,
        .actionRect = actionRect,
    });
}

auto DrawDockEmptyState(dgui::Canvas& canvas, const DockEmptyStateDesc& desc)
    -> Result<DockEmptyStateResult> {
    auto layoutResult = BuildDockEmptyStateLayout(desc);
    if (layoutResult.IsErr()) {
        return Result<DockEmptyStateResult>::Err(std::move(layoutResult).TakeError());
    }
    if (!desc.style.titleFont.handle.IsValid() || !desc.style.detailFont.handle.IsValid()) {
        return Result<DockEmptyStateResult>::Err(
            ErrorCode::InvalidData, "Duct dock empty-state draw requires resolved style fonts",
            ErrorSubsystem::Editor);
    }
    const DockEmptyStateLayout layout = layoutResult.Unwrap();
    if (layout.actionRect.Width() <= 0.0F || layout.actionRect.Height() <= 0.0F) {
        return Result<DockEmptyStateResult>::Ok({.layout = layout});
    }

    auto clipResult = canvas.BeginClipScope({
        .min = layout.centralRect.min,
        .max = layout.centralRect.max,
        .intersect = true,
    });
    if (clipResult.IsErr()) {
        return Result<DockEmptyStateResult>::Err(std::move(clipResult).TakeError());
    }
    auto clip = std::move(clipResult).Unwrap();
    auto interaction = canvas.HitTarget({
        .id = desc.id,
        .rect = layout.actionRect,
        .disabled = !desc.interactionEnabled,
    });
    if (interaction.IsErr()) {
        return Result<DockEmptyStateResult>::Err(std::move(interaction).TakeError());
    }
    const dgui::Color actionSurface =
        interaction.Unwrap().active    ? desc.style.actionSurfacePressed
        : interaction.Unwrap().hovered ? desc.style.actionSurfaceHovered
                                       : desc.style.actionSurface;
    auto actionFill = canvas.AddRectFilled(layout.actionRect.min, layout.actionRect.max,
                                           actionSurface, desc.metrics.actionRounding);
    if (actionFill.IsErr()) {
        return Result<DockEmptyStateResult>::Err(std::move(actionFill).TakeError());
    }
    auto actionBorder = canvas.AddRect(layout.actionRect.min, layout.actionRect.max,
                                       desc.style.actionBorder, desc.metrics.actionRounding);
    if (actionBorder.IsErr()) {
        return Result<DockEmptyStateResult>::Err(std::move(actionBorder).TakeError());
    }
    auto icon = canvas.AddIcon(ui_theme::EditorIconRole::EditorViewportLayout, layout.iconRect.min,
                               layout.iconRect.max, desc.style.icon);
    if (icon.IsErr()) {
        return Result<DockEmptyStateResult>::Err(std::move(icon).TakeError());
    }
    auto title = DrawCenteredText(canvas, desc.style.titleFont, layout.titleRect,
                                  desc.style.titleText, kDockEmptyStateTitle);
    if (title.IsErr()) {
        return Result<DockEmptyStateResult>::Err(std::move(title).TakeError());
    }
    auto detail = DrawCenteredText(canvas, desc.style.detailFont, layout.detailRect,
                                   desc.style.detailText, kDockEmptyStateDetail);
    if (detail.IsErr()) {
        return Result<DockEmptyStateResult>::Err(std::move(detail).TakeError());
    }
    auto action = DrawCenteredText(canvas, desc.style.detailFont, layout.actionRect,
                                   desc.style.actionText, kDockEmptyStateAction);
    if (action.IsErr()) {
        return Result<DockEmptyStateResult>::Err(std::move(action).TakeError());
    }
    auto ended = clip.End();
    if (ended.IsErr()) {
        return Result<DockEmptyStateResult>::Err(std::move(ended).TakeError());
    }
    return Result<DockEmptyStateResult>::Ok(DockEmptyStateResult{
        .layout = layout,
        .openSceneViewportRequested = interaction.Unwrap().pressed,
    });
}

} // namespace duct::editor_widgets
