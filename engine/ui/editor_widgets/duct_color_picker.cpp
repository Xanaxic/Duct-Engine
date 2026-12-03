#include "duct_color_picker.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/color.h"
#include "engine/core/math/epsilon.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_number_field.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace duct::editor_widgets {
namespace {

auto Hsv(math::float3 rgb, float previousHue, float previousSaturation) noexcept -> math::float3 {
    float h = 0, s = 0, v = 0;
    math::Color{std::max(0.0F, rgb.x), std::max(0.0F, rgb.y), std::max(0.0F, rgb.z)}.ToHSV(h, s, v);
    return {s > 0 ? h : previousHue, v > 0 ? s : previousSaturation, v};
}

auto Rgb(math::float3 hsv) noexcept -> math::float3 {
    // Core's bounded HSV constructor supplies chromaticity; V carries the HDR magnitude.
    const auto color = math::Color::FromHSV(hsv.x, hsv.y, 1);
    return {color.r * hsv.z, color.g * hsv.z, color.b * hsv.z};
}

auto RingPoint(dgui::Vec2 center, float radius, float hue) noexcept -> dgui::Vec2 {
    const float angle = hue * math::kPi / 180.0F;
    return {center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius};
}

auto DrawWheel(dgui::Canvas& canvas, dgui::Vec2 center, float scale) -> Result<void> {
    constexpr int kSegments = 96;
    for (int index = 0; index < kSegments; ++index) {
        const float hue0 = static_cast<float>(index) * 360 / kSegments;
        const float hue1 = static_cast<float>(index + 1) * 360 / kSegments;
        const auto color0 = ColorPreview(Rgb({hue0, 1, 1}));
        const auto color1 = ColorPreview(Rgb({hue1, 1, 1}));
        const auto outer0 = RingPoint(center, 78 * scale, hue0);
        const auto outer1 = RingPoint(center, 78 * scale, hue1);
        const auto inner0 = RingPoint(center, 64 * scale, hue0);
        const auto inner1 = RingPoint(center, 64 * scale, hue1);
        DUCT_TRY(
            canvas.AddTriangleFilledMultiColor(outer0, outer1, inner1, color0, color1, color1));
        DUCT_TRY(
            canvas.AddTriangleFilledMultiColor(outer0, inner1, inner0, color0, color1, color0));
    }
    return Result<void>::Ok();
}

} // namespace

auto ColorPreview(math::float3 linearRgb) noexcept -> dgui::Color {
    const float exposure = std::max({1.0F, linearRgb.x, linearRgb.y, linearRgb.z});
    const auto byte = [exposure](float value) {
        return static_cast<std::uint32_t>(
            std::lround(std::clamp(value / exposure, 0.0F, 1.0F) * 255));
    };
    return byte(linearRgb.x) | (byte(linearRgb.y) << 8U) | (byte(linearRgb.z) << 16U) | 0xFF000000U;
}

auto ColorPicker(const dgui::Context& context, dgui::Canvas& hostCanvas,
                 const ColorPickerDesc& desc, ColorPickerState& state)
    -> Result<ColorPickerResult> {
    if (!desc.id.IsValid() || !dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<ColorPickerResult>::Err(ErrorCode::InvalidData,
                                              "Color picker requires an id and bounds",
                                              ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto scaleValue, context.LayoutScale());
    const float scale = scaleValue.Value();
    DUCT_TRY_ASSIGN(auto font, context.ResolveFont(ui_theme::FontRole::Body));
    DUCT_TRY_ASSIGN(auto surface, context.ResolveColor(ui_theme::ColorRole::SurfacePopup));
    DUCT_TRY_ASSIGN(auto border, context.ResolveColor(ui_theme::ColorRole::Border));
    DUCT_TRY_ASSIGN(auto inset, context.ResolveColor(ui_theme::ColorRole::SurfaceInset));
    DUCT_TRY_ASSIGN(auto text, context.ResolveColor(ui_theme::ColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto muted, context.ResolveColor(ui_theme::ColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto transparent,
                    context.ResolveColor(ui_theme::ColorRole::OverlayTransparent));
    const std::string popupId = std::string(desc.id.value) + ".popup";
    DUCT_TRY_ASSIGN(const bool wasOpen, dgui::IsPopupOpen(context, popupId));
    DUCT_TRY_ASSIGN(
        auto trigger,
        hostCanvas.HitTarget({.id = desc.id, .rect = desc.rect, .disabled = desc.disabled}));
    const bool finite = math::IsFinite(desc.value);
    const dgui::Rect swatch{{desc.rect.min.x + 3 * scale, desc.rect.min.y + 3 * scale},
                            {desc.rect.max.x - 3 * scale, desc.rect.max.y - 3 * scale}};
    if (finite && desc.showReadout) {
        const auto preview = ColorPreview(desc.value);
        const auto end =
            dgui::Vec2{std::min(desc.rect.max.x, desc.rect.min.x + 52 * scale), desc.rect.max.y};
        DUCT_TRY(hostCanvas.AddRectFilled(desc.rect.min, end, preview, 3 * scale));
        DUCT_TRY(hostCanvas.AddRect(desc.rect.min, end, border, 3 * scale));
        const float x = end.x + 7 * scale;
        if (x < desc.rect.max.x) {
            constexpr std::string_view digits = "0123456789ABCDEF";
            std::array<char, 7> hex{'#'};
            for (unsigned channel = 0; channel < 3; ++channel) {
                const auto byte = (preview >> (8 * channel)) & 0xFF;
                hex[1 + channel * 2] = digits[byte >> 4];
                hex[2 + channel * 2] = digits[byte & 0xF];
            }
            DUCT_TRY_ASSIGN(const auto mono, context.ResolveFont(ui_theme::FontRole::Mono));
            DUCT_TRY_ASSIGN(auto clip, hostCanvas.BeginClipScope({.min = {x, desc.rect.min.y},
                                                                  .max = desc.rect.max,
                                                                  .intersect = true}));
            const float y = desc.rect.min.y + (desc.rect.Height() - mono.sizePx) * 0.5F;
            DUCT_TRY(hostCanvas.AddText(mono, {x, y}, muted, {hex.data(), hex.size()}));
            DUCT_TRY(clip.End());
        }
    } else if (finite) {
        DUCT_TRY(hostCanvas.AddRectFilled(desc.rect.min, desc.rect.max, inset, 2 * scale));
        DUCT_TRY(hostCanvas.AddRectFilled(swatch.min, swatch.max, ColorPreview(desc.value), scale));
        DUCT_TRY(hostCanvas.AddRect(desc.rect.min, desc.rect.max, trigger.hovered ? text : border,
                                    2 * scale));
    } else {
        DUCT_TRY_ASSIGN(auto warning, context.ResolveColor(ui_theme::ColorRole::Warning));
        DUCT_TRY_ASSIGN(auto clip,
                        hostCanvas.BeginClipScope(
                            {.min = desc.rect.min, .max = desc.rect.max, .intersect = true}));
        DUCT_TRY(hostCanvas.AddText(
            font, {desc.rect.min.x, desc.rect.min.y + (desc.rect.Height() - font.sizePx) * 0.5F},
            warning, "Invalid"));
        DUCT_TRY(clip.End());
    }

    ColorPickerResult result{.value = finite ? desc.value : math::float3{0, 0, 0}};
    if (wasOpen && (desc.disabled || !desc.editing)) {
        DUCT_TRY(dgui::ClosePopup(context, popupId));
        state.popupId.clear();
        result.cancelled = desc.editing;
        return Result<ColorPickerResult>::Ok(result);
    }
    if (!wasOpen) {
        if (desc.editing) {
            result.cancelled = true;
            state.popupId.clear();
            return Result<ColorPickerResult>::Ok(result);
        }
        if (!trigger.pressed || desc.disabled) {
            return Result<ColorPickerResult>::Ok(result);
        }
        state.original = result.value;
        state.popupId = popupId;
        const auto hsv = Hsv(result.value, 0, 0);
        state.hue = hsv.x;
        state.saturation = hsv.y;
        result.began = true;
        DUCT_TRY(dgui::OpenPopup(context, popupId));
    }
    DUCT_TRY_ASSIGN(auto popupStyle,
                    dgui::StyleScope::Begin(context, {.preset = dgui::StylePreset::Popup,
                                                      .padding = {0, 0},
                                                      .firstColor = transparent,
                                                      .secondColor = transparent}));
    DUCT_TRY_ASSIGN(auto popup,
                    dgui::PopupScope::Begin(context, {.stableId = popupId,
                                                      .initialSize = {360 * scale, 252 * scale},
                                                      .anchor = desc.rect,
                                                      .noResize = true,
                                                      .noMove = true,
                                                      .noScrollbar = true,
                                                      .noScrollWithMouse = true,
                                                      .closeOnEscape = false}));
    result.visible = popup.IsVisible();
    if (popup.IsVisible()) {
        DUCT_TRY_ASSIGN(auto canvas, hostCanvas.CreateForActiveWindow());
        DUCT_TRY_ASSIGN(auto input, dgui::QueryInputState(context));
        const auto popupOrigin = canvas.WindowPosition();
        const auto popupSize = canvas.WindowSize();
        const dgui::Vec2 popupEnd{popupOrigin.x + popupSize.x, popupOrigin.y + popupSize.y};
        DUCT_TRY(canvas.AddRectFilled(popupOrigin, popupEnd, surface, 4 * scale));
        DUCT_TRY(canvas.AddRect(popupOrigin, popupEnd, border, 4 * scale));
        const bool constrained = popupSize.x < 360 * scale || popupSize.y < 252 * scale;
        const float footerY = constrained ? std::max(0.0F, popupSize.y - 52 * scale) : 200 * scale;
        dgui::ChildScope body;
        if (constrained) {
            DUCT_TRY(dgui::SetCursorScreenPosition(context, popupOrigin));
            DUCT_TRY_ASSIGN(body, dgui::ChildScope::Begin(
                                      context, {.stableId = popupId + ".body",
                                                .size = {popupSize.x, std::max(1.0F, footerY)},
                                                .horizontalScrollbar = true}));
            DUCT_TRY_ASSIGN(canvas, hostCanvas.CreateForActiveWindow());
        }
        const auto origin = constrained ? canvas.CursorScreenPosition() : popupOrigin;
        const auto at = [&](float x, float y) -> dgui::Vec2 {
            return {origin.x + x * scale, origin.y + y * scale};
        };
        DUCT_TRY_ASSIGN(auto clip, canvas.BeginClipScope(
                                       {.min = origin, .max = at(360, 252), .intersect = true}));
        auto hsv = Hsv(result.value, state.hue, state.saturation);
        const auto center = at(92, 112);
        const dgui::Rect sv{at(50, 70), at(134, 154)};
        DUCT_TRY_ASSIGN(auto wheel, canvas.HitTarget({.id = {.value = popupId + ".hue"},
                                                      .rect = {at(14, 34), at(170, 190)},
                                                      .ringInnerRadius = 64 * scale}));
        DUCT_TRY_ASSIGN(auto square,
                        canvas.HitTarget({.id = {.value = popupId + ".sv"}, .rect = sv}));
        if (wheel.active && input.primaryPointerDown) {
            hsv.x =
                std::atan2(input.pointerPosition.y - center.y, input.pointerPosition.x - center.x) *
                180 / math::kPi;
            if (hsv.x < 0)
                hsv.x += 360;
            state.hue = hsv.x;
            result.value = Rgb(hsv);
        }
        if (square.active && input.primaryPointerDown) {
            hsv.y = std::clamp((input.pointerPosition.x - sv.min.x) / sv.Width(), 0.0F, 1.0F);
            hsv.z = std::clamp(1 - (input.pointerPosition.y - sv.min.y) / sv.Height(), 0.0F, 1.0F);
            result.value = Rgb(hsv);
        }

        bool numberCancelled = false;
        const std::array labels{"R", "G", "B", "H", "S", "V"};
        for (std::size_t index = 0; index < labels.size(); ++index) {
            const float x = index < 3 ? 182.0F : 266.0F;
            const float y = 88 + static_cast<float>(index % 3) * 27;
            DUCT_TRY(canvas.AddText(font, at(x, y + 4), muted, labels[index]));
            const std::array values{result.value.x, result.value.y, result.value.z,
                                    hsv.x,          hsv.y,          hsv.z};
            const std::string id = popupId + "." + labels[index];
            DUCT_TRY_ASSIGN(
                auto edited,
                NumberField(context, canvas,
                            {.id = {.value = id},
                             .rect = {at(x + 15, y), at(x + 76, y + 20)},
                             .value = values[index],
                             .precision = index == 3 ? 1 : 3,
                             .unit = index == 3 ? NumberUnit::Degrees : NumberUnit::None,
                             .minimum = 0,
                             .maximum = index == 4 ? std::optional<double>{1} : std::nullopt,
                             .inputGeneration = desc.inputGeneration}));
            numberCancelled |= edited.cancelled;
            if (!edited.interaction.edited && !edited.cancelled)
                continue;
            const float value = static_cast<float>(edited.value);
            if (index < 3) {
                if (index == 0)
                    result.value.x = value;
                if (index == 1)
                    result.value.y = value;
                if (index == 2)
                    result.value.z = value;
                hsv = Hsv(result.value, state.hue, state.saturation);
            } else {
                if (index == 3)
                    hsv.x = std::fmod(value, 360.0F);
                if (index == 4)
                    hsv.y = value;
                if (index == 5)
                    hsv.z = value;
                result.value = Rgb(hsv);
            }
        }
        // Black cannot encode saturation; preserve the authored HSV until RGB determines it.
        state.hue = hsv.x;
        state.saturation = hsv.y;
        DUCT_TRY(DrawWheel(canvas, center, scale));
        const auto hueColor = ColorPreview(Rgb({hsv.x, 1, 1}));
        const auto white = ColorPreview({1, 1, 1});
        const auto black = ColorPreview({0, 0, 0});
        DUCT_TRY(canvas.AddRectFilledMultiColor(sv.min, sv.max, white, hueColor, hueColor, white));
        DUCT_TRY(canvas.AddRectFilledMultiColor(sv.min, sv.max, 0, 0, black, black));
        const auto huePoint = RingPoint(center, 71 * scale, hsv.x);
        const dgui::Vec2 valuePoint{sv.min.x + hsv.y * sv.Width(),
                                    sv.max.y - std::min(hsv.z, 1.0F) * sv.Height()};
        for (const auto point : {huePoint, valuePoint}) {
            DUCT_TRY(canvas.AddCircle(point, 4 * scale, black, 16, 3 * scale));
            DUCT_TRY(canvas.AddCircle(point, 4 * scale, white, 16, 1.5F * scale));
        }
        DUCT_TRY(canvas.AddText(font, at(182, 23), muted, "Original"));
        DUCT_TRY(canvas.AddText(font, at(266, 23), muted, "Current"));
        DUCT_TRY(canvas.AddRectFilled(at(182, 44), at(258, 70), ColorPreview(state.original),
                                      2 * scale));
        DUCT_TRY(
            canvas.AddRectFilled(at(266, 44), at(342, 70), ColorPreview(result.value), 2 * scale));
        DUCT_TRY(clip.End());
        if (constrained) {
            // Canvas drawing does not advance layout. Register the complete fixed-size body,
            // including offscreen numeric fields, with the native scroll container.
            DUCT_TRY(dgui::SetCursorScreenPosition(context, origin));
            DUCT_TRY(dgui::Dummy(context, {360 * scale, 200 * scale}));
            DUCT_TRY(body.End());
            DUCT_TRY_ASSIGN(canvas, hostCanvas.CreateForActiveWindow());
        }
        dgui::ChildScope footer;
        dgui::Vec2 footerOrigin{popupOrigin.x, popupOrigin.y + footerY};
        float footerWidth = popupSize.x;
        const bool scrollFooter = popupSize.x < 196 * scale || popupSize.y < 52 * scale;
        if (scrollFooter) {
            DUCT_TRY(dgui::SetCursorScreenPosition(context, footerOrigin));
            DUCT_TRY_ASSIGN(footer, dgui::ChildScope::Begin(
                                        context, {.stableId = popupId + ".footer",
                                                  .size = {popupSize.x, popupSize.y - footerY},
                                                  .horizontalScrollbar = true}));
            DUCT_TRY_ASSIGN(canvas, hostCanvas.CreateForActiveWindow());
            footerOrigin = canvas.CursorScreenPosition();
            footerWidth = 196 * scale;
        }
        const auto footerAt = [&](float x, float y) -> dgui::Vec2 {
            return {footerOrigin.x + footerWidth - 360 * scale + x * scale,
                    footerOrigin.y + y * scale};
        };
        DUCT_TRY_ASSIGN(auto cancel, Button(context, canvas,
                                            {.id = {.value = popupId + ".cancel"},
                                             .rect = {footerAt(182, 12), footerAt(258, 40)},
                                             .label = "Cancel",
                                             .scale = scaleValue}));
        DUCT_TRY_ASSIGN(auto apply, Button(context, canvas,
                                           {.id = {.value = popupId + ".apply"},
                                            .rect = {footerAt(266, 12), footerAt(342, 40)},
                                            .semantics = {.role = ActionRole::Primary},
                                            .label = "Apply",
                                            .scale = scaleValue}));
        if (scrollFooter) {
            DUCT_TRY(dgui::SetCursorScreenPosition(context, footerOrigin));
            DUCT_TRY(dgui::Dummy(context, {footerWidth, 40 * scale}));
            DUCT_TRY(footer.End());
        }
        DUCT_TRY_ASSIGN(auto escape, dgui::KeyPressed(context, dgui::Key::Escape, false));
        result.cancelled = cancel.clicked || (escape.pressed && !numberCancelled);
        result.applied = !result.cancelled && apply.clicked;
        result.changed = !result.cancelled && result.value != desc.value;
        if (result.cancelled || result.applied) {
            DUCT_TRY(dgui::CloseCurrentPopup(context));
            state.popupId.clear();
            result.visible = false;
        }
        DUCT_TRY(popup.End());
    } else {
        result.cancelled = desc.editing;
        state.popupId.clear();
    }
    DUCT_TRY(popupStyle.End());
    return Result<ColorPickerResult>::Ok(result);
}

} // namespace duct::editor_widgets
