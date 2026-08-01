#pragma once

#include "editor_ui_preview_divider.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace duct::editor::preview_detail {

enum class RaisedSurfaceState : std::uint8_t {
    Rest,
    Hovered,
    Pressed,
};

struct RaisedSurfaceDesc {
    dgui::DguiVec2 min{};
    dgui::DguiVec2 max{};
    std::uint32_t baseColor = 0;
    std::uint32_t tintColor = 0;
    float rounding = 0.0F;
    RaisedSurfaceState state = RaisedSurfaceState::Rest;
};

inline auto DrawRaisedSurface(dgui::DguiCanvas& canvas, const RaisedSurfaceDesc& desc)
    -> Result<void> {
    auto base = canvas.AddRectFilled(desc.min, desc.max, desc.baseColor, desc.rounding);
    if (base.IsErr()) {
        return base;
    }
    if (((desc.tintColor >> 24U) & 0xFFU) != 0U) {
        auto tint = canvas.AddRectFilled(desc.min, desc.max, desc.tintColor, desc.rounding);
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
        auto center = canvas.AddRectFilled(desc.min, desc.max,
                                           dgui::MakeSrgbDeltaOverlay(desc.baseColor, centerDelta),
                                           desc.rounding);
        if (center.IsErr()) {
            return center;
        }
    }
    const float left = std::floor(desc.min.x) + 0.5F;
    const float top = std::floor(desc.min.y) + 0.5F;
    const float right = std::ceil(desc.max.x) - 0.5F;
    const float bottom = std::ceil(desc.max.y) - 0.5F;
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

    if (desc.state != RaisedSurfaceState::Pressed) {
        const float shadowY = std::ceil(desc.max.y) + 0.5F;
        auto shadow = canvas.AddLine({left + cornerInset, shadowY}, {right - cornerInset, shadowY},
                                     dgui::MakeSrgbDeltaOverlay(desc.baseColor, -4), 1.0F);
        if (shadow.IsErr()) {
            return shadow;
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::preview_detail
