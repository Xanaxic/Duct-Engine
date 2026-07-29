#pragma once

#include "engine/ui/ui_theme/ui_theme.h"

#include <imgui.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <utility>

namespace duct::editor::preview_detail {

enum class DividerOrientation : std::uint8_t {
    Horizontal,
    Vertical,
};

[[nodiscard]] inline auto MakeSrgbDeltaOverlay(ImU32 packedLinearBase,
                                                int srgbDelta) noexcept -> ImU32 {
    const auto resolveChannel = [srgbDelta](ImU32 packedChannel) noexcept {
        const float baseLinear = static_cast<float>(packedChannel) / 255.0F;
        const int baseSrgb =
            static_cast<int>(ui_theme::LinearChannelToSrgb8(baseLinear));
        const int rawTargetSrgb = baseSrgb + srgbDelta;
        const int targetSrgb =
            rawTargetSrgb < 0 ? 0 : (rawTargetSrgb > 255 ? 255 : rawTargetSrgb);
        const float targetLinear =
            ui_theme::Srgb8ChannelToLinear(static_cast<std::uint8_t>(targetSrgb));

        int overlayChannel = srgbDelta < 0
                                 ? static_cast<int>(std::floor(targetLinear * 255.0F))
                                 : static_cast<int>(std::ceil(targetLinear * 255.0F));
        if (srgbDelta < 0 && overlayChannel >= static_cast<int>(packedChannel)) {
            overlayChannel = static_cast<int>(packedChannel) - 1;
        } else if (srgbDelta > 0 && overlayChannel <= static_cast<int>(packedChannel)) {
            overlayChannel = static_cast<int>(packedChannel) + 1;
        }
        overlayChannel = overlayChannel < 0 ? 0 : (overlayChannel > 255 ? 255 : overlayChannel);

        const float overlayLinear = static_cast<float>(overlayChannel) / 255.0F;
        const float denominator = overlayLinear - baseLinear;
        const float alpha = denominator == 0.0F ? 0.0F : (targetLinear - baseLinear) / denominator;
        return std::pair{static_cast<ImU32>(overlayChannel), alpha};
    };

    const auto red = resolveChannel((packedLinearBase >> IM_COL32_R_SHIFT) & 0xFFU);
    const auto green = resolveChannel((packedLinearBase >> IM_COL32_G_SHIFT) & 0xFFU);
    const auto blue = resolveChannel((packedLinearBase >> IM_COL32_B_SHIFT) & 0xFFU);
    const float averageAlpha = (red.second + green.second + blue.second) / 3.0F;
    const auto alpha = static_cast<ImU32>(
        std::round((averageAlpha < 0.0F ? 0.0F : (averageAlpha > 1.0F ? 1.0F : averageAlpha)) *
                   255.0F));
    return IM_COL32(red.first, green.first, blue.first, alpha);
}

inline void DrawRecessedDivider(ImDrawList& drawList, DividerOrientation orientation,
                                float position, float start, float end,
                                ImU32 packedLinearBase) {
    constexpr std::array kSrgbProfile{-1, -3, 2, 1};
    const float alignedPosition = std::floor(position);
    const float alignedStart = std::floor(start);
    const float alignedEnd = std::ceil(end);
    for (std::size_t index = 0; index < kSrgbProfile.size(); ++index) {
        const float offset = static_cast<float>(index) - 1.0F;
        const ImU32 tone = MakeSrgbDeltaOverlay(packedLinearBase, kSrgbProfile[index]);
        if (orientation == DividerOrientation::Vertical) {
            const float x = alignedPosition + offset;
            drawList.AddRectFilled({x, alignedStart}, {x + 1.0F, alignedEnd}, tone);
        } else {
            const float y = alignedPosition + offset;
            drawList.AddRectFilled({alignedStart, y}, {alignedEnd, y + 1.0F}, tone);
        }
    }
}

} // namespace duct::editor::preview_detail
