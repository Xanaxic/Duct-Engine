#include "engine/ui/editor_widgets/duct_pane_surface.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto IsFiniteRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.max.x > rect.min.x && rect.max.y > rect.min.y;
}

[[nodiscard]] auto ValidateMetrics(const DuctPaneSurfaceMetrics& metrics) -> Result<void> {
    if (!std::isfinite(metrics.visualGap) || metrics.visualGap <= 0.0F ||
        !std::isfinite(metrics.splitterHitArea) || metrics.splitterHitArea < metrics.visualGap ||
        !std::isfinite(metrics.outerPadding) || metrics.outerPadding < metrics.visualGap * 0.5F ||
        !std::isfinite(metrics.innerShadowThickness) || metrics.innerShadowThickness < 0.0F ||
        !std::isfinite(metrics.rounding) || metrics.rounding < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData, "Duct pane surface metrics are invalid",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto InsetRect(const dgui::DguiRect& rect, float left, float top, float right,
                             float bottom) noexcept -> dgui::DguiRect {
    return dgui::DguiRect{
        .min = {.x = rect.min.x + left, .y = rect.min.y + top},
        .max = {.x = rect.max.x - right, .y = rect.max.y - bottom},
    };
}

} // namespace

auto BuildDuctPaneSurfaceLayout(const DuctPaneSurfaceDesc& desc) -> Result<DuctPaneSurfaceLayout> {
    if (!IsFiniteRect(desc.allocationRect)) {
        return Result<DuctPaneSurfaceLayout>::Err(
            ErrorCode::InvalidData, "Duct pane surface requires finite ordered allocation geometry",
            ErrorSubsystem::Editor);
    }
    auto validMetrics = ValidateMetrics(desc.metrics);
    if (validMetrics.IsErr()) {
        return Result<DuctPaneSurfaceLayout>::Err(std::move(validMetrics).TakeError());
    }

    const float sharedInset = desc.metrics.visualGap * 0.5F;
    const float left = desc.edges.leftOuter ? desc.metrics.outerPadding : sharedInset;
    const float top = desc.edges.topOuter ? desc.metrics.outerPadding : sharedInset;
    const float right = desc.edges.rightOuter ? desc.metrics.outerPadding : sharedInset;
    const float bottom = desc.edges.bottomOuter ? desc.metrics.outerPadding : sharedInset;
    const dgui::DguiRect surface = InsetRect(desc.allocationRect, left, top, right, bottom);
    if (!IsFiniteRect(surface)) {
        return Result<DuctPaneSurfaceLayout>::Err(
            ErrorCode::InvalidData, "Duct pane surface allocation is too small for its insets",
            ErrorSubsystem::Editor);
    }

    const dgui::DguiRect content =
        InsetRect(surface, desc.metrics.innerShadowThickness, desc.metrics.innerShadowThickness,
                  desc.metrics.innerShadowThickness, desc.metrics.innerShadowThickness);
    if (!IsFiniteRect(content)) {
        return Result<DuctPaneSurfaceLayout>::Err(
            ErrorCode::InvalidData, "Duct pane surface is too small for its inner shadow",
            ErrorSubsystem::Editor);
    }

    return Result<DuctPaneSurfaceLayout>::Ok(DuctPaneSurfaceLayout{
        .allocationRect = desc.allocationRect,
        .surfaceRect = surface,
        .contentRect = content,
        .shadowBounds = surface,
    });
}

auto BuildDuctSplitterLayout(const DuctSplitterDesc& desc) -> Result<DuctSplitterLayout> {
    auto validMetrics = ValidateMetrics(desc.metrics);
    if (validMetrics.IsErr()) {
        return Result<DuctSplitterLayout>::Err(std::move(validMetrics).TakeError());
    }
    if (!std::isfinite(desc.center) || !std::isfinite(desc.spanMin) ||
        !std::isfinite(desc.spanMax) || desc.spanMax <= desc.spanMin) {
        return Result<DuctSplitterLayout>::Err(ErrorCode::InvalidData,
                                               "Duct splitter requires finite ordered geometry",
                                               ErrorSubsystem::Editor);
    }

    const float gapHalf = desc.metrics.visualGap * 0.5F;
    const float hitHalf = desc.metrics.splitterHitArea * 0.5F;
    if (desc.orientation == DuctSplitterOrientation::Vertical) {
        return Result<DuctSplitterLayout>::Ok(DuctSplitterLayout{
            .visualGapRect = {.min = {.x = desc.center - gapHalf, .y = desc.spanMin},
                              .max = {.x = desc.center + gapHalf, .y = desc.spanMax}},
            .hitRect = {.min = {.x = desc.center - hitHalf, .y = desc.spanMin},
                        .max = {.x = desc.center + hitHalf, .y = desc.spanMax}},
        });
    }
    if (desc.orientation == DuctSplitterOrientation::Horizontal) {
        return Result<DuctSplitterLayout>::Ok(DuctSplitterLayout{
            .visualGapRect = {.min = {.x = desc.spanMin, .y = desc.center - gapHalf},
                              .max = {.x = desc.spanMax, .y = desc.center + gapHalf}},
            .hitRect = {.min = {.x = desc.spanMin, .y = desc.center - hitHalf},
                        .max = {.x = desc.spanMax, .y = desc.center + hitHalf}},
        });
    }
    return Result<DuctSplitterLayout>::Err(
        ErrorCode::InvalidData, "Duct splitter orientation is invalid", ErrorSubsystem::Editor);
}

auto DrawDuctPaneSurface(dgui::DguiCanvas& canvas, const DuctPaneSurfaceDesc& desc)
    -> Result<DuctPaneSurfaceLayout> {
    auto layoutResult = BuildDuctPaneSurfaceLayout(desc);
    if (layoutResult.IsErr()) {
        return layoutResult;
    }
    const DuctPaneSurfaceLayout layout = layoutResult.Unwrap();

    auto clipResult = canvas.BeginClipScope({
        .min = layout.surfaceRect.min,
        .max = layout.surfaceRect.max,
        .intersect = true,
    });
    if (clipResult.IsErr()) {
        return Result<DuctPaneSurfaceLayout>::Err(std::move(clipResult).TakeError());
    }
    auto clip = std::move(clipResult).Unwrap();
    auto fill = canvas.AddRectFilled(layout.surfaceRect.min, layout.surfaceRect.max,
                                     desc.style.surface, desc.metrics.rounding);
    if (fill.IsErr()) {
        return Result<DuctPaneSurfaceLayout>::Err(std::move(fill).TakeError());
    }
    if (desc.metrics.innerShadowThickness > 0.0F &&
        ((desc.style.innerShadow >> 24U) & 0xFFU) != 0U) {
        auto shadow =
            canvas.AddRect(layout.shadowBounds.min, layout.shadowBounds.max, desc.style.innerShadow,
                           desc.metrics.rounding, desc.metrics.innerShadowThickness);
        if (shadow.IsErr()) {
            return Result<DuctPaneSurfaceLayout>::Err(std::move(shadow).TakeError());
        }
    }
    auto ended = clip.End();
    if (ended.IsErr()) {
        return Result<DuctPaneSurfaceLayout>::Err(std::move(ended).TakeError());
    }
    return Result<DuctPaneSurfaceLayout>::Ok(layout);
}

} // namespace duct::editor_widgets
