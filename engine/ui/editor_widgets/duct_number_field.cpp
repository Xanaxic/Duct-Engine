#include "duct_number_field.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/constants.h"
#include "engine/ui/dgui/dgui_color.h"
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
    const bool meter = desc.showMeter && desc.minimum && desc.maximum &&
                       std::isfinite(*desc.minimum) && std::isfinite(*desc.maximum) &&
                       *desc.maximum > *desc.minimum && finite;
    if (desc.inspectorChrome) {
        const auto srgb = [](std::uint8_t gray) {
            return dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(gray, gray, gray));
        };
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, srgb(0x14), 3 * unit));
        DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, srgb(0x2E), 3 * unit));
    } else if (desc.formChrome) {
        DUCT_TRY(DrawFormFieldSurface(context, canvas, desc.rect, 4 * unit,
                                      hovered && !desc.disabled,
                                      ui_theme::ColorRole::SurfaceInset));
    } else {
        DUCT_TRY(DrawInsetSurface(context, canvas,
                                  {.rect = desc.rect, .rounding = 2 * unit, .scale = scale}));
        if (hovered && !desc.disabled)
            DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, hover, 2 * unit));
    }
    float x = desc.rect.min.x + (desc.inspectorChrome ? (desc.axis.empty() ? 7 : 3) : 6) * unit;
    const float y = desc.rect.min.y + (desc.rect.Height() - font.sizePx) * 0.5F;
    if (!desc.axis.empty()) {
        DUCT_TRY(canvas.AddText(font, {x, y}, desc.disabled ? muted : desc.axisColor, desc.axis));
        DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(font, desc.axis));
        x += measured.x + (desc.inspectorChrome ? 3 : 4) * unit;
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
    const bool duration = desc.unit == NumberUnit::Seconds;
    const bool luminance = desc.unit == NumberUnit::CandelaPerSquareMetre;
    const double displayScale = desc.unit == NumberUnit::Radians ? 180.0 / math::kPi : 1;
    const auto suffix = length ? "m" : angle ? "°" : duration ? "s" : "";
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
             .step = meter ? (*desc.maximum - *desc.minimum) * displayScale / 260.0
                           : (desc.integer ? 0.1 : (length ? 0.01 : (angle ? 0.2 : desc.step))),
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
                                       : duration                  ? " s"
                                                                   : "";
        if (!label.empty() && std::isfinite(result.value)) {
            DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(font, value));
            DUCT_TRY(canvas.AddText(font, {x + measured.x, y}, muted, label));
        }
        DUCT_TRY(clip.End());
    }
    if (meter && !result.textEditing && desc.rect.Width() > 4 * unit &&
        desc.rect.Height() > 3 * unit) {
        const double fraction = std::clamp((result.value / displayScale - *desc.minimum) /
                                               (*desc.maximum - *desc.minimum),
                                           0.0, 1.0);
        const dgui::Vec2 start{desc.rect.min.x + 2 * unit, desc.rect.max.y - 3 * unit};
        const dgui::Vec2 end{desc.rect.max.x - 2 * unit, desc.rect.max.y - unit};
        const auto track = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(0x24, 0x24, 0x24));
        DUCT_TRY(canvas.AddRectFilled(start, end, track));
        if (fraction > 0) {
            auto fill = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(0xC4, 0x68, 0x1E));
            if (!desc.disabled && result.interaction.active) {
                DUCT_TRY_ASSIGN(fill, context.ResolveColor(ui_theme::ColorRole::Accent));
            }
            DUCT_TRY(canvas.AddRectFilled(
                start, {std::lerp(start.x, end.x, static_cast<float>(fraction)), end.y}, fill));
        }
    }
    if (desc.unit == NumberUnit::Radians) {
        result.value = static_cast<double>(static_cast<float>(result.value / displayScale));
        result.interaction.edited &= result.value != desc.value;
    }
    return Result<dgui::NumberEditResult>::Ok(result);
}

} // namespace duct::editor_widgets
