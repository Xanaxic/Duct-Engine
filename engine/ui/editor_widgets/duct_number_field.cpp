#include "duct_number_field.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"

#include <algorithm>
#include <cmath>

namespace duct::editor_widgets {

auto NumberField(const dgui::Context& context, dgui::Canvas& canvas, const NumberFieldDesc& desc)
    -> Result<dgui::EditResult<float>> {
    if (!desc.id.IsValid() || !dgui::IsFiniteNonEmptyRect(desc.rect) ||
        !std::isfinite(desc.value)) {
        return Result<dgui::EditResult<float>>::Err(
            ErrorCode::InvalidData, "Number field requires an id, bounds and finite value",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto scale, context.LayoutScale());
    const float unit = scale.Value();
    DUCT_TRY_ASSIGN(auto text,
                    context.ResolveColor(desc.disabled ? ui_theme::ColorRole::TextDisabled
                                                       : ui_theme::ColorRole::TextPrimary));
    DUCT_TRY(DrawInsetSurface(context, canvas,
                              {.rect = desc.rect, .rounding = 2 * unit, .scale = scale}));
    if (desc.axisMarker != 0) {
        DUCT_TRY(canvas.AddRectFilled({desc.rect.min.x + 4 * unit, desc.rect.min.y + 4 * unit},
                                      {desc.rect.min.x + 6 * unit, desc.rect.max.y - 4 * unit},
                                      desc.axisMarker, unit));
    }
    const float inset = desc.axisMarker != 0 ? 10 * unit : 4 * unit;
    DUCT_TRY(
        dgui::SetCursorScreenPosition(context, {desc.rect.min.x + inset, desc.rect.min.y + unit}));
    DUCT_TRY(dgui::SetNextItemWidth(context, std::max(unit, desc.rect.Width() - inset - 2 * unit)));
    DUCT_TRY_ASSIGN(auto style,
                    dgui::StyleScope::Begin(context, {.preset = dgui::StylePreset::TransparentInput,
                                                      .padding = {0, 2 * unit},
                                                      .firstColor = 0,
                                                      .secondColor = text}));
    dgui::DisabledScope disabled;
    if (desc.disabled) {
        DUCT_TRY_ASSIGN(disabled, dgui::DisabledScope::Begin(context));
    }
    DUCT_TRY_ASSIGN(auto result, dgui::FloatEdit(context, {.id = desc.id,
                                                           .label = "##number",
                                                           .value = desc.value,
                                                           .font = desc.font,
                                                           .precision = desc.precision,
                                                           .suffix = desc.suffix,
                                                           .dragStep = desc.dragStep}));
    if (disabled.IsActive())
        DUCT_TRY(disabled.End());
    DUCT_TRY(style.End());
    return Result<dgui::EditResult<float>>::Ok(result);
}

} // namespace duct::editor_widgets
