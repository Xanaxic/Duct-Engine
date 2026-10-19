#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>
#include <string>

namespace duct::editor_widgets::detail {

namespace {

constexpr float kProjectManagerSelectableRounding = 5.0F;
constexpr float kProjectManagerSelectableStrokeWidth = 1.0F;
constexpr float kProjectManagerSelectableSelectedStrokeWidth = 1.5F;

[[nodiscard]] auto ResolveColor(const dgui::Context& context, ui_theme::ColorRole role)
    -> Result<dgui::Color> {
    return context.ResolveColor(role);
}

} // namespace

auto ResolveViewportPopupStyle(const dgui::Context& context) -> Result<ViewportPopupStyle> {
    DUCT_TRY_ASSIGN(auto font, context.ResolveFont(ui_theme::FontRole::Body));
    DUCT_TRY_ASSIGN(auto selected, context.ResolveColor(ui_theme::ColorRole::SurfaceSelected));
    DUCT_TRY_ASSIGN(auto border, context.ResolveColor(ui_theme::ColorRole::BorderStrong));
    DUCT_TRY_ASSIGN(auto text, context.ResolveColor(ui_theme::ColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto transparent,
                    context.ResolveColor(ui_theme::ColorRole::OverlayTransparent));
    DUCT_TRY_ASSIGN(auto scale, context.LayoutScale());
    const float value = scale.Value();
    return Result<ViewportPopupStyle>::Ok({
        .font = font,
        .shell = dgui::WithAlpha(selected, 153),
        .border = dgui::WithAlpha(border, 56),
        .text = text,
        .hover = dgui::WithAlpha(text, 31),
        .active = dgui::WithAlpha(text, 51),
        .transparent = transparent,
        .shellPad = 4.0F * value,
        .rowHeight = 24.0F * value,
        .textInset = 18.0F * value,
        .endInset = 10.0F * value,
        .rounding = 3.0F * value,
        .rowRounding = 2.0F * value,
        .borderWidth = value,
        .minWidth = 112.0F * value,
        .anchorGap = 4.0F * value,
    });
}

auto DrawViewportPopupShell(dgui::Canvas& canvas, const dgui::Rect& rect,
                            const ViewportPopupStyle& style) -> Result<void> {
    DUCT_TRY_ASSIGN(auto clip,
                    canvas.BeginClipScope({.min = rect.min, .max = rect.max, .intersect = false}));
    DUCT_TRY(canvas.AddRectFilled(rect.min, rect.max, style.shell, style.rounding));
    const float halfBorder = style.borderWidth * 0.5F;
    return canvas.AddRect({rect.min.x + halfBorder, rect.min.y + halfBorder},
                          {rect.max.x - halfBorder, rect.max.y - halfBorder}, style.border,
                          style.rounding, style.borderWidth);
}

auto InsertionLineRect(float lineX, float thickness, const dgui::Rect& stripRect,
                       float scale) noexcept -> dgui::Rect {
    const float halfThickness = thickness * 0.5F;
    return dgui::Rect{
        .min = {.x = lineX - halfThickness, .y = stripRect.min.y + 2.0F * scale},
        .max = {.x = lineX + halfThickness, .y = stripRect.max.y - 2.0F * scale},
    };
}

auto ValidateStableLabel(const char* label, const char* owner) -> Result<void> {
    if (label == nullptr || label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a stable label",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ValidateNonNegativeSize(float width, const char* owner) -> Result<void> {
    if (!std::isfinite(width) || width < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " width must be finite and non-negative",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ValidateContext(const dgui::Context& context, const char* owner) -> Result<void> {
    if (!context.IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires an active DGUI context",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ValidateIconRole(const dgui::Context& context, ui_theme::EditorIconRole role,
                      const char* owner) -> Result<void> {
    auto valid = ValidateContext(context, owner);
    if (valid.IsErr())
        return valid;
    auto icon = context.ValidateIconRole(role);
    if (icon.IsErr()) {
        return duct::PropagateError(std::move(icon).TakeError(),
                                    std::string(owner) + " icon role unavailable");
    }
    return Result<void>::Ok();
}

auto DrawProjectManagerSelectableChrome(const dgui::Context& context, dgui::Canvas& canvas,
                                        const dgui::Rect& rect,
                                        const dgui::InteractionResult& interaction, bool selected,
                                        float scale) -> Result<void> {
    DUCT_TRY_ASSIGN(const auto raised, ResolveColor(context, ui_theme::ColorRole::SurfaceRaised));
    DUCT_TRY_ASSIGN(const auto raisedHover,
                    ResolveColor(context, ui_theme::ColorRole::SurfaceRaisedHover));
    DUCT_TRY_ASSIGN(const auto border, ResolveColor(context, ui_theme::ColorRole::Border));
    DUCT_TRY_ASSIGN(const auto accent, ResolveColor(context, ui_theme::ColorRole::Accent));
    DUCT_TRY(canvas.AddRectFilled(rect.min, rect.max, interaction.hovered ? raisedHover : raised,
                                  kProjectManagerSelectableRounding * scale));
    return canvas.AddRect(rect.min, rect.max, selected ? accent : border,
                          kProjectManagerSelectableRounding * scale,
                          (selected ? kProjectManagerSelectableSelectedStrokeWidth
                                    : kProjectManagerSelectableStrokeWidth) *
                              scale);
}

} // namespace duct::editor_widgets::detail
