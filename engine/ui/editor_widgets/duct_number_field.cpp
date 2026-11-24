#include "duct_number_field.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/constants.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>

namespace duct::editor_widgets {

auto NumberField(const dgui::Context& context, dgui::Canvas& canvas, const NumberFieldDesc& desc)
    -> Result<dgui::NumberEditResult> {
    if (!desc.id.IsValid() || !dgui::IsFiniteNonEmptyRect(desc.rect) || desc.precision < 0 ||
        desc.precision > 9) {
        return Result<dgui::NumberEditResult>::Err(
            ErrorCode::InvalidData,
            "Number field requires an id, finite bounds and step, and precision 0..9",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto scale, context.LayoutScale());
    const float unit = scale.Value();
    const bool finite = std::isfinite(desc.value);
    DUCT_TRY_ASSIGN(auto text, context.ResolveColor(
                                   !finite ? ui_theme::ColorRole::Warning
                                           : (desc.disabled ? ui_theme::ColorRole::TextDisabled
                                                            : ui_theme::ColorRole::TextPrimary)));
    DUCT_TRY_ASSIGN(auto muted, context.ResolveColor(ui_theme::ColorRole::TextDisabled));
    DUCT_TRY_ASSIGN(auto hover, context.ResolveColor(ui_theme::ColorRole::SurfaceControlHover));
    DUCT_TRY_ASSIGN(auto font, std::holds_alternative<ui_theme::FontRole>(desc.font)
                                   ? context.ResolveFont(std::get<ui_theme::FontRole>(desc.font))
                                   : Result<ui_theme::FontBinding>::Ok(
                                         std::get<ui_theme::FontBinding>(desc.font)));
    DUCT_TRY_ASSIGN(const bool hovered, dgui::QueryPointerHover(context, desc.rect));
    if (desc.formChrome) {
        DUCT_TRY(DrawFormFieldSurface(context, canvas, desc.rect, 4 * unit,
                                      hovered && !desc.disabled,
                                      ui_theme::ColorRole::SurfaceInset));
    } else {
        DUCT_TRY(DrawInsetSurface(context, canvas,
                                  {.rect = desc.rect, .rounding = 2 * unit, .scale = scale}));
        if (hovered && !desc.disabled)
            DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, hover, 2 * unit));
    }
    float x = desc.rect.min.x + 6 * unit;
    const float y = desc.rect.min.y + (desc.rect.Height() - font.sizePx) * 0.5F;
    if (!desc.axis.empty()) {
        DUCT_TRY(canvas.AddText(font, {x, y}, desc.disabled ? muted : desc.axisColor, desc.axis));
        DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(font, desc.axis));
        x += measured.x + 4 * unit;
    }
    const dgui::Rect textRect{{x, desc.rect.min.y}, {desc.rect.max.x - 3 * unit, desc.rect.max.y}};
    DUCT_TRY_ASSIGN(
        auto style,
        dgui::StyleScope::Begin(
            context, {.preset = dgui::StylePreset::TransparentInput,
                      .padding = {0, std::max(0.0F, (desc.rect.Height() - font.sizePx) * 0.5F)},
                      .firstColor = 0,
                      .secondColor = text}));
    const bool length = desc.unit == NumberUnit::Metres;
    const bool angle = desc.unit == NumberUnit::Degrees || desc.unit == NumberUnit::Radians;
    const bool luminance = desc.unit == NumberUnit::CandelaPerSquareMetre;
    const double displayScale = desc.unit == NumberUnit::Radians ? 180.0 / math::kPi : 1;
    const auto suffix = length ? "m" : (angle ? "°" : "");
    DUCT_TRY_ASSIGN(
        auto result,
        dgui::NumberEdit(
            context,
            {.id = desc.id,
             .rect = desc.rect,
             .textRect = textRect,
             .value = desc.unit == NumberUnit::Radians
                          ? static_cast<double>(static_cast<float>(desc.value * displayScale))
                          : desc.value,
             .step = desc.integer ? 0.1 : (length ? 0.01 : (angle ? 0.2 : desc.step)),
             .snapStep = desc.integer || luminance ? 1 : (angle ? 5 : 0.1),
             .minimum =
                 desc.minimum
                     ? *desc.minimum * displayScale
                     : (desc.integer ? static_cast<double>(std::numeric_limits<std::int32_t>::min())
                                     : -static_cast<double>(std::numeric_limits<float>::max())),
             .maximum =
                 desc.maximum
                     ? *desc.maximum * displayScale
                     : (desc.integer ? static_cast<double>(std::numeric_limits<std::int32_t>::max())
                                     : static_cast<double>(std::numeric_limits<float>::max())),
             .suffix = suffix,
             .font = desc.font,
             .integer = desc.integer,
             .disabled = desc.disabled,
             .inputGeneration = desc.inputGeneration,
             .rejectOutOfRangeText = desc.rejectOutOfRangeText}));
    DUCT_TRY(style.End());
    if (desc.formChrome && result.textEditing)
        DUCT_TRY(DrawFormFieldFocus(context, canvas, desc.rect, 4 * unit));
    if (!result.textEditing) {
        char buffer[128]{};
        const auto formatted =
            std::to_chars(buffer, buffer + sizeof(buffer), result.value, std::chars_format::fixed,
                          desc.integer ? 0 : desc.precision);
        const std::string_view value =
            std::isfinite(result.value)
                ? std::string_view{buffer, formatted.ptr}
                : (std::isnan(result.value) ? "NaN" : (result.value > 0 ? "Inf" : "-Inf"));
        DUCT_TRY_ASSIGN(
            auto clip,
            canvas.BeginClipScope({.min = textRect.min, .max = textRect.max, .intersect = true}));
        DUCT_TRY(canvas.AddText(font, {x, y}, text, value));
        const std::string_view label = !desc.displaySuffix.empty() ? desc.displaySuffix
                                       : length                    ? " m"
                                       : angle                     ? "°"
                                                                   : "";
        if (!label.empty() && std::isfinite(result.value)) {
            DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(font, value));
            DUCT_TRY(canvas.AddText(font, {x + measured.x, y}, muted, label));
        }
        DUCT_TRY(clip.End());
    }
    if (desc.unit == NumberUnit::Radians) {
        result.value = static_cast<double>(static_cast<float>(result.value / displayScale));
        result.interaction.edited &= result.value != desc.value;
    }
    return Result<dgui::NumberEditResult>::Ok(result);
}

} // namespace duct::editor_widgets
