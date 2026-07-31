#pragma once

#include "engine/ui/ui_theme/ui_theme.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace duct::editor::preview_detail {

enum class DividerOrientation : std::uint8_t {
    Horizontal,
    Vertical,
};

struct DividerBand {
    float minX = 0.0F;
    float minY = 0.0F;
    float maxX = 0.0F;
    float maxY = 0.0F;
    std::uint32_t color = 0;
};

[[nodiscard]] inline auto MakeSrgbDeltaOverlay(std::uint32_t packedLinearBase,
                                               int srgbDelta) noexcept -> std::uint32_t {
    constexpr std::uint32_t kRedShift = 0U;
    constexpr std::uint32_t kGreenShift = 8U;
    constexpr std::uint32_t kBlueShift = 16U;
    constexpr std::uint32_t kAlphaShift = 24U;
    const auto resolveChannel = [srgbDelta](std::uint32_t packedChannel) noexcept {
        const float baseLinear = static_cast<float>(packedChannel) / 255.0F;
        const int baseSrgb = static_cast<int>(ui_theme::LinearChannelToSrgb8(baseLinear));
        const int rawTargetSrgb = baseSrgb + srgbDelta;
        const int targetSrgb = rawTargetSrgb < 0 ? 0 : (rawTargetSrgb > 255 ? 255 : rawTargetSrgb);
        const float targetLinear =
            ui_theme::Srgb8ChannelToLinear(static_cast<std::uint8_t>(targetSrgb));

        int overlayChannel = srgbDelta < 0 ? static_cast<int>(std::floor(targetLinear * 255.0F))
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
        return std::pair{static_cast<std::uint32_t>(overlayChannel), alpha};
    };

    const auto red = resolveChannel((packedLinearBase >> kRedShift) & 0xFFU);
    const auto green = resolveChannel((packedLinearBase >> kGreenShift) & 0xFFU);
    const auto blue = resolveChannel((packedLinearBase >> kBlueShift) & 0xFFU);
    const float averageAlpha = (red.second + green.second + blue.second) / 3.0F;
    const auto alpha = static_cast<std::uint32_t>(std::round(
        (averageAlpha < 0.0F ? 0.0F : (averageAlpha > 1.0F ? 1.0F : averageAlpha)) * 255.0F));
    return (red.first << kRedShift) | (green.first << kGreenShift) | (blue.first << kBlueShift) |
           (alpha << kAlphaShift);
}

[[nodiscard]] inline auto BuildRecessedDivider(DividerOrientation orientation, float position,
                                               float start, float end,
                                               std::uint32_t packedLinearBase) noexcept
    -> std::array<DividerBand, 4> {
    constexpr std::array kSrgbProfile{-2, -8, 6, 2};
    const float alignedPosition = std::floor(position);
    const float alignedStart = std::floor(start);
    const float alignedEnd = std::ceil(end);
    std::array<DividerBand, kSrgbProfile.size()> bands{};
    for (std::size_t index = 0; index < kSrgbProfile.size(); ++index) {
        const float offset = static_cast<float>(index) - 1.0F;
        const std::uint32_t tone = MakeSrgbDeltaOverlay(packedLinearBase, kSrgbProfile[index]);
        if (orientation == DividerOrientation::Vertical) {
            const float x = alignedPosition + offset;
            bands[index] = {.minX = x,
                            .minY = alignedStart,
                            .maxX = x + 1.0F,
                            .maxY = alignedEnd,
                            .color = tone};
        } else {
            const float y = alignedPosition + offset;
            bands[index] = {.minX = alignedStart,
                            .minY = y,
                            .maxX = alignedEnd,
                            .maxY = y + 1.0F,
                            .color = tone};
        }
    }
    return bands;
}

} // namespace duct::editor::preview_detail
