#include "engine/ui/editor_widgets/duct_tooltip.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_input.h"

#include <algorithm>
#include <string>
#include <utility>

namespace duct::editor_widgets {
namespace {

struct TooltipTextSize {
    float width = 0.0F;
    float shortcutReserve = 0.0F;
};

auto MeasureTooltipText(dgui::Canvas& canvas, const TooltipDesc& desc, const TooltipStyle& style,
                        const TooltipMetrics& metrics, float scale) -> Result<TooltipTextSize> {
    DUCT_TRY_ASSIGN(auto titleSize, canvas.MeasureText(style.bodyFont, desc.title));
    DUCT_TRY_ASSIGN(auto shortcutSize, canvas.MeasureText(style.bodyFont, desc.shortcut));
    DUCT_TRY_ASSIGN(auto hintSize, canvas.MeasureText(style.annotationFont, desc.hint));
    const float reserve =
        desc.shortcut.empty() ? 0.0F : shortcutSize.x + metrics.shortcutGap * scale;
    return Result<TooltipTextSize>::Ok(
        {.width = std::max(titleSize.x + reserve, hintSize.x), .shortcutReserve = reserve});
}

} // namespace

auto TooltipReady(const dgui::Context& context, dgui::Id id, bool hovered, bool focused)
    -> Result<bool> {
    return dgui::QueryDwell(context, id, hovered, focused, 0.450);
}

auto DrawStandardTooltip(const dgui::Context& context, dgui::Canvas& canvas, TooltipDesc desc,
                         dgui::Rect anchor, dgui::Rect hostBounds, ui_runtime::LayoutScale scale)
    -> Result<void> {
    if (hostBounds.Width() <= 0 || hostBounds.Height() <= 0)
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto foreground, canvas.CreateForActiveWindow(dgui::CanvasLayer::Foreground));
    using Role = ui_theme::ColorRole;
    DUCT_TRY_ASSIGN(auto body, context.ResolveFont(ui_theme::FontRole::Body));
    DUCT_TRY_ASSIGN(auto annotation, context.ResolveFont(ui_theme::FontRole::Annotation));
    DUCT_TRY_ASSIGN(auto surface, context.ResolveColor(Role::SurfacePopup));
    DUCT_TRY_ASSIGN(auto border, context.ResolveColor(Role::BorderStrong));
    DUCT_TRY_ASSIGN(auto title, context.ResolveColor(Role::TextPrimary));
    DUCT_TRY_ASSIGN(auto shortcut, context.ResolveColor(Role::AccentHovered));
    DUCT_TRY_ASSIGN(auto hint, context.ResolveColor(Role::TextSecondary));
    const TooltipStyle style{
        body,     annotation, dgui::WithAlpha(surface, 248), dgui::WithAlpha(border, 210), title,
        shortcut, hint};
    const TooltipMetrics metrics{.minimumWidth = 0};
    DUCT_TRY_ASSIGN(desc.rect,
                    PositionTooltip(foreground, desc, anchor, hostBounds, style, metrics, scale));
    DUCT_TRY_ASSIGN(auto clip,
                    foreground.BeginClipScope(
                        {.min = hostBounds.min, .max = hostBounds.max, .intersect = false}));
    DUCT_TRY(Tooltip(foreground, desc, style, metrics, scale));
    return clip.End();
}

auto PositionTooltip(dgui::Canvas& canvas, const TooltipDesc& desc, dgui::Rect anchor,
                     dgui::Rect hostBounds, const TooltipStyle& style,
                     const TooltipMetrics& metrics, ui_runtime::LayoutScale scale)
    -> Result<dgui::Rect> {
    const float value = scale.Value();
    DUCT_TRY_ASSIGN(auto text, MeasureTooltipText(canvas, desc, style, metrics, value));
    const float width = std::min(
        hostBounds.Width(), std::clamp(text.width + metrics.textInset * value * 2.0F,
                                       metrics.minimumWidth * value, metrics.maximumWidth * value));
    float height = desc.hint.empty() ? metrics.labelTop * value * 2.0F + style.bodyFont.sizePx
                                     : metrics.height * value;
    if (desc.wrapTitle && width > metrics.textInset * value * 2.0F + text.shortcutReserve) {
        DUCT_TRY_ASSIGN(auto title, canvas.WrapText(style.bodyFont, desc.title,
                                                    width - metrics.textInset * value * 2 -
                                                        text.shortcutReserve));
        DUCT_TRY_ASSIGN(auto titleSize, canvas.MeasureText(style.bodyFont, title));
        height += std::max(0.0F, titleSize.y - style.bodyFont.sizePx);
    }
    const float offset = metrics.offset * value;
    float x = anchor.max.x + offset;
    if (x + width > hostBounds.max.x) {
        x = anchor.min.x - offset - width;
    }
    x = std::clamp(x, hostBounds.min.x, hostBounds.max.x - width);
    const float y = std::max(hostBounds.min.y, std::min(anchor.min.y, hostBounds.max.y - height));
    return Result<dgui::Rect>::Ok({.min = {x, y}, .max = {x + width, y + height}});
}

auto Tooltip(dgui::Canvas& canvas, const TooltipDesc& desc, const TooltipStyle& style,
             const TooltipMetrics& metrics, ui_runtime::LayoutScale scale) -> Result<void> {
    const float value = scale.Value();
    const float inset = metrics.textInset * value;
    if (desc.rect.Width() <= 2 * inset)
        return Result<void>::Ok();
    std::string elidedTitle;
    std::string elidedHint;
    auto title = desc.title;
    auto hint = desc.hint;
    float extraTitleHeight = 0;
    std::string wrappedTitle;
    if (desc.wrapTitle) {
        DUCT_TRY_ASSIGN(auto text, MeasureTooltipText(canvas, desc, style, metrics, value));
        DUCT_TRY_ASSIGN(wrappedTitle,
                        canvas.WrapText(style.bodyFont, title,
                                        desc.rect.Width() - inset * 2 - text.shortcutReserve));
        title = wrappedTitle;
        DUCT_TRY_ASSIGN(auto titleSize, canvas.MeasureText(style.bodyFont, title));
        extraTitleHeight = std::max(0.0F, titleSize.y - style.bodyFont.sizePx);
    }
    if (desc.elideText) {
        DUCT_TRY_ASSIGN(auto text, MeasureTooltipText(canvas, desc, style, metrics, value));
        const float textWidth = desc.rect.Width() - inset * 2.0F;
        if (!desc.wrapTitle) {
            DUCT_TRY_ASSIGN(auto fittedTitle, canvas.ElideText(style.bodyFont, title,
                                                               textWidth - text.shortcutReserve,
                                                               dgui::TextElideMode::End));
            elidedTitle = std::move(fittedTitle.text);
            title = elidedTitle;
        }
        DUCT_TRY_ASSIGN(auto fittedHint, canvas.ElideText(style.annotationFont, hint, textWidth,
                                                          dgui::TextElideMode::End));
        elidedHint = std::move(fittedHint.text);
        hint = elidedHint;
    }
    DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.surface,
                                  metrics.rounding * value));
    DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, style.border, metrics.rounding * value,
                            value));
    DUCT_TRY_ASSIGN(
        auto clip,
        canvas.BeginClipScope({.min = desc.rect.min, .max = desc.rect.max, .intersect = true}));
    DUCT_TRY(canvas.AddText(
        style.bodyFont,
        {.x = desc.rect.min.x + inset, .y = desc.rect.min.y + metrics.labelTop * value},
        style.title, title));
    if (!desc.shortcut.empty()) {
        DUCT_TRY_ASSIGN(auto shortcutSize, canvas.MeasureText(style.bodyFont, desc.shortcut));
        DUCT_TRY(canvas.AddText(style.bodyFont,
                                {.x = desc.rect.max.x - shortcutSize.x - inset,
                                 .y = desc.rect.min.y + metrics.shortcutTop * value},
                                style.shortcut, desc.shortcut));
    }
    if (!hint.empty()) {
        DUCT_TRY(canvas.AddText(style.annotationFont,
                                {.x = desc.rect.min.x + inset,
                                 .y = desc.rect.min.y + metrics.hintTop * value + extraTitleHeight},
                                style.hint, hint));
    }
    return clip.End();
}

} // namespace duct::editor_widgets
