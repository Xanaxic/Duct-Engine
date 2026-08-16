#include "engine/ui/editor_widgets/duct_raised_surface.h"

#include "engine/core/error/error_code.h"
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

[[nodiscard]] auto ValidateDesc(const DuctRaisedSurfaceDesc& desc) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(desc.rect) || !std::isfinite(desc.rounding) ||
        desc.rounding < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctRaisedSurface requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateDesc(const DuctInsetSurfaceDesc& desc) -> Result<void> {
    if (!dgui::IsFiniteNonEmptyRect(desc.rect) || !std::isfinite(desc.rounding) ||
        desc.rounding < 0.0F || !std::isfinite(desc.scale) || desc.scale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctInsetSurface requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto DrawDuctRaisedSurface(dgui::DguiCanvas& canvas, const DuctRaisedSurfaceDesc& desc)
    -> Result<void> {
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
    if (desc.state == DuctRaisedSurfaceState::Hovered) {
        topDelta = 8;
        leftDelta = 4;
        bottomDelta = -6;
        rightDelta = -4;
        centerDelta = 1;
    } else if (desc.state == DuctRaisedSurfaceState::Pressed) {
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
        std::pair{dgui::DguiVec2{left + cornerInset, top},
                  dgui::DguiVec2{right - cornerInset, top}},
        std::pair{dgui::DguiVec2{left, top + cornerInset},
                  dgui::DguiVec2{left, bottom - cornerInset}},
        std::pair{dgui::DguiVec2{left + cornerInset, bottom},
                  dgui::DguiVec2{right - cornerInset, bottom}},
        std::pair{dgui::DguiVec2{right, top + cornerInset},
                  dgui::DguiVec2{right, bottom - cornerInset}},
    };
    const std::array deltas{topDelta, leftDelta, bottomDelta, rightDelta};
    for (std::size_t index = 0; index < edges.size(); ++index) {
        auto edge = canvas.AddLine(edges[index].first, edges[index].second,
                                   dgui::MakeSrgbDeltaOverlay(desc.baseColor, deltas[index]), 1.0F);
        if (edge.IsErr()) {
            return edge;
        }
    }

    if (desc.state != DuctRaisedSurfaceState::Pressed) {
        const float shadowY = std::ceil(desc.rect.max.y) + 0.5F;
        auto shadow = canvas.AddLine({left + cornerInset, shadowY}, {right - cornerInset, shadowY},
                                     dgui::MakeSrgbDeltaOverlay(desc.baseColor, -4), 1.0F);
        if (shadow.IsErr()) {
            return shadow;
        }
    }
    return Result<void>::Ok();
}

auto DrawDuctInsetSurface(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                          const DuctInsetSurfaceDesc& desc) -> Result<void> {
    auto valid = ValidateDesc(desc);
    if (valid.IsErr()) {
        return valid;
    }
    auto contextValid = detail::ValidateContext(context, "DuctInsetSurface");
    if (contextValid.IsErr()) {
        return contextValid;
    }
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctInsetSurface requires an active theme",
                                 ErrorSubsystem::Editor);
    }

    auto fillColor = ui_theme::TryColor(*context.Ui()->theme, ui_theme::UiColorRole::SurfaceInset);
    if (fillColor.IsErr()) {
        return Result<void>::Err(std::move(fillColor).TakeError());
    }
    auto borderColor = ui_theme::TryColor(*context.Ui()->theme, ui_theme::UiColorRole::Border);
    if (borderColor.IsErr()) {
        return Result<void>::Err(std::move(borderColor).TakeError());
    }
    const auto fill = dgui::PackColor(fillColor.Unwrap());
    const auto border = dgui::WithAlpha(dgui::PackColor(borderColor.Unwrap()), kInsetBorderAlpha);

    auto background = canvas.AddRectFilled(desc.rect.min, desc.rect.max, fill, desc.rounding);
    if (background.IsErr()) {
        return background;
    }
    return canvas.AddRect(desc.rect.min, desc.rect.max, border, desc.rounding,
                          kInsetBorderThickness * desc.scale);
}

} // namespace duct::editor_widgets
