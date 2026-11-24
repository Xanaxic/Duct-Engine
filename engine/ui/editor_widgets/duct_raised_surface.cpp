#include "engine/ui/editor_widgets/duct_raised_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace duct::editor_widgets {

namespace {

constexpr std::uint8_t kInsetBorderAlpha = 96;
constexpr float kInsetBorderThickness = 1.0F;
constexpr auto kCastShadow = dgui::WithAlpha(0, 56);

[[nodiscard]] auto ValidateDesc(const RaisedSurfaceDesc& desc) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(desc.rect) || !std::isfinite(desc.rounding) ||
        desc.rounding < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctRaisedSurface requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateDesc(const InsetSurfaceDesc& desc) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(desc.rect) || !std::isfinite(desc.rounding) ||
        desc.rounding < 0.0F || !std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctInsetSurface requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto DrawRaisedSurface(dgui::Canvas& canvas, const RaisedSurfaceDesc& desc) -> Result<void> {
    auto valid = ValidateDesc(desc);
    if (valid.IsErr()) {
        return valid;
    }

    auto base = canvas.AddRectFilled(desc.rect.min, desc.rect.max, desc.baseColor, desc.rounding);
    if (base.IsErr()) {
        return base;
    }
    if (((desc.tintColor >> 24U) & 0xFFU) != 0U) {
        auto tint =
            canvas.AddRectFilled(desc.rect.min, desc.rect.max, desc.tintColor, desc.rounding);
        if (tint.IsErr()) {
            return tint;
        }
    }

    int topDelta = 7;
    int leftDelta = 3;
    int bottomDelta = -7;
    int rightDelta = -5;
    int centerDelta = 0;
    if (desc.state == RaisedSurfaceState::Hovered) {
        topDelta = 8;
        leftDelta = 4;
        bottomDelta = -6;
        rightDelta = -4;
        centerDelta = 1;
    } else if (desc.state == RaisedSurfaceState::Pressed) {
        topDelta = -6;
        leftDelta = -4;
        bottomDelta = 5;
        rightDelta = 3;
        centerDelta = -1;
    }

    if (centerDelta != 0) {
        auto center = canvas.AddRectFilled(desc.rect.min, desc.rect.max,
                                           dgui::MakeSrgbDeltaOverlay(desc.baseColor, centerDelta),
                                           desc.rounding);
        if (center.IsErr()) {
            return center;
        }
    }
    const float left = std::floor(desc.rect.min.x) + 0.5F;
    const float top = std::floor(desc.rect.min.y) + 0.5F;
    const float right = std::ceil(desc.rect.max.x) - 0.5F;
    const float bottom = std::ceil(desc.rect.max.y) - 0.5F;
    const float cornerInset = std::max(1.0F, desc.rounding);
    const std::array edges{
        std::pair{dgui::Vec2{left + cornerInset, top}, dgui::Vec2{right - cornerInset, top}},
        std::pair{dgui::Vec2{left, top + cornerInset}, dgui::Vec2{left, bottom - cornerInset}},
        std::pair{dgui::Vec2{left + cornerInset, bottom}, dgui::Vec2{right - cornerInset, bottom}},
        std::pair{dgui::Vec2{right, top + cornerInset}, dgui::Vec2{right, bottom - cornerInset}},
    };
    const std::array deltas{topDelta, leftDelta, bottomDelta, rightDelta};
    // The bevel belongs to the face; its antialiased edge must not tint the host behind it.
    DUCT_TRY_ASSIGN(
        auto faceClip,
        canvas.BeginClipScope({.min = desc.rect.min, .max = desc.rect.max, .intersect = true}));
    for (std::size_t index = 0; index < edges.size(); ++index) {
        auto edge = canvas.AddLine(edges[index].first, edges[index].second,
                                   dgui::MakeSrgbDeltaOverlay(desc.baseColor, deltas[index]), 1.0F);
        if (edge.IsErr()) {
            return edge;
        }
    }
    DUCT_TRY(faceClip.End());

    if (desc.state != RaisedSurfaceState::Pressed) {
        const float shadowY = std::ceil(desc.rect.max.y) + 0.5F;
        auto shadow = canvas.AddLine({left + cornerInset, shadowY}, {right - cornerInset, shadowY},
                                     kCastShadow, 1.0F);
        if (shadow.IsErr()) {
            return shadow;
        }
    }
    return Result<void>::Ok();
}

auto DrawInsetSurface(const dgui::Context& context, dgui::Canvas& canvas,
                      const InsetSurfaceDesc& desc) -> Result<void> {
    auto valid = ValidateDesc(desc);
    if (valid.IsErr()) {
        return valid;
    }
    auto contextValid = detail::ValidateContext(context, "DuctInsetSurface");
    if (contextValid.IsErr()) {
        return contextValid;
    }
    DUCT_TRY_ASSIGN(const auto fill, context.ResolveColor(ui_theme::ColorRole::SurfaceInset));
    DUCT_TRY_ASSIGN(const auto borderColor, context.ResolveColor(ui_theme::ColorRole::Border));
    const auto border = dgui::WithAlpha(borderColor, kInsetBorderAlpha);

    auto background = canvas.AddRectFilled(desc.rect.min, desc.rect.max, fill, desc.rounding);
    if (background.IsErr()) {
        return background;
    }
    return canvas.AddRect(desc.rect.min, desc.rect.max, border, desc.rounding,
                          kInsetBorderThickness * desc.scale.Value());
}

auto DrawFormFieldSurface(const dgui::Context& context, dgui::Canvas& canvas, dgui::Rect rect,
                          float rounding, bool hovered, ui_theme::ColorRole fillRole)
    -> Result<void> {
    using Color = ui_theme::ColorRole;
    DUCT_TRY_ASSIGN(const auto fill, context.ResolveColor(fillRole));
    DUCT_TRY_ASSIGN(const auto border,
                    context.ResolveColor(hovered ? Color::BorderStrong : Color::Border));
    DUCT_TRY(canvas.AddRectFilled(rect.min, rect.max, fill, rounding));
    return canvas.AddRect(rect.min, rect.max, border, rounding, 1.0F);
}

auto DrawFormFieldFocus(const dgui::Context& context, dgui::Canvas& canvas, dgui::Rect rect,
                        float rounding) -> Result<void> {
    DUCT_TRY_ASSIGN(const auto accent, context.ResolveColor(ui_theme::ColorRole::Accent));
    return canvas.AddRect(rect.min, rect.max, accent, rounding, 1.0F);
}

} // namespace duct::editor_widgets
