#pragma once

#include "editor_ui_preview_divider.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace duct::editor::preview_detail {

enum class RaisedSurfaceState : std::uint8_t {
    Rest,
    Hovered,
    Pressed,
};

struct RaisedSurfaceDesc {
    ImVec2 min{};
    ImVec2 max{};
    ImU32 baseColor = 0;
    ImU32 tintColor = 0;
    float rounding = 0.0F;
    RaisedSurfaceState state = RaisedSurfaceState::Rest;
};

inline void DrawRaisedSurface(ImDrawList& drawList, const RaisedSurfaceDesc& desc) {
    drawList.AddRectFilled(desc.min, desc.max, desc.baseColor, desc.rounding);
    if (((desc.tintColor >> IM_COL32_A_SHIFT) & 0xFFU) != 0U) {
        drawList.AddRectFilled(desc.min, desc.max, desc.tintColor, desc.rounding);
    }

    int topDelta = 5;
    int leftDelta = 2;
    int bottomDelta = -6;
    int rightDelta = -4;
    int centerDelta = 0;
    if (desc.state == RaisedSurfaceState::Hovered) {
        topDelta = 6;
        leftDelta = 3;
        bottomDelta = -5;
        rightDelta = -3;
        centerDelta = 1;
    } else if (desc.state == RaisedSurfaceState::Pressed) {
        topDelta = -6;
        leftDelta = -4;
        bottomDelta = 5;
        rightDelta = 2;
        centerDelta = -1;
    }

    if (centerDelta != 0) {
        drawList.AddRectFilled(desc.min, desc.max,
                               MakeSrgbDeltaOverlay(desc.baseColor, centerDelta), desc.rounding);
    }
    drawList.AddRect(desc.min, desc.max, MakeSrgbDeltaOverlay(desc.baseColor, -2), desc.rounding,
                     0, 1.0F);

    const float left = std::floor(desc.min.x) + 0.5F;
    const float top = std::floor(desc.min.y) + 0.5F;
    const float right = std::ceil(desc.max.x) - 0.5F;
    const float bottom = std::ceil(desc.max.y) - 0.5F;
    const float cornerInset = std::max(1.0F, desc.rounding);

    drawList.AddLine({left + cornerInset, top}, {right - cornerInset, top},
                     MakeSrgbDeltaOverlay(desc.baseColor, topDelta), 1.0F);
    drawList.AddLine({left, top + cornerInset}, {left, bottom - cornerInset},
                     MakeSrgbDeltaOverlay(desc.baseColor, leftDelta), 1.0F);
    drawList.AddLine({left + cornerInset, bottom}, {right - cornerInset, bottom},
                     MakeSrgbDeltaOverlay(desc.baseColor, bottomDelta), 1.0F);
    drawList.AddLine({right, top + cornerInset}, {right, bottom - cornerInset},
                     MakeSrgbDeltaOverlay(desc.baseColor, rightDelta), 1.0F);

    if (desc.state != RaisedSurfaceState::Pressed) {
        const float shadowY = std::ceil(desc.max.y) + 0.5F;
        drawList.AddLine({left + cornerInset, shadowY}, {right - cornerInset, shadowY},
                         MakeSrgbDeltaOverlay(desc.baseColor, -3), 1.0F);
    }
}

} // namespace duct::editor::preview_detail
