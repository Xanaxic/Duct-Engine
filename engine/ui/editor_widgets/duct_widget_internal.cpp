#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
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
