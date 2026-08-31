#include "engine/ui/dgui/dgui_color.h"

#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace duct::dgui {

auto MakeSrgbDeltaOverlay(DguiColor packedLinearBase, int srgbDelta) noexcept -> DguiColor {
    constexpr std::uint32_t kRedShift = 0U;
    constexpr std::uint32_t kGreenShift = 8U;
    constexpr std::uint32_t kBlueShift = 16U;
    constexpr std::uint32_t kAlphaShift = 24U;
    const auto resolveChannel = [srgbDelta](std::uint32_t packedChannel) noexcept {
        const float baseLinear = static_cast<float>(packedChannel) / 255.0F;
        const int baseSrgb = static_cast<int>(ui_theme::LinearChannelToSrgb8(baseLinear));
        const std::int64_t rawTargetSrgb =
            static_cast<std::int64_t>(baseSrgb) + static_cast<std::int64_t>(srgbDelta);
        const auto targetSrgb = static_cast<int>(std::clamp<std::int64_t>(rawTargetSrgb, 0, 255));
        const float targetLinear =
            ui_theme::Srgb8ChannelToLinear(static_cast<std::uint8_t>(targetSrgb));

        int overlayChannel = srgbDelta < 0 ? static_cast<int>(std::floor(targetLinear * 255.0F))
                                           : static_cast<int>(std::ceil(targetLinear * 255.0F));
        if (srgbDelta < 0 && overlayChannel >= static_cast<int>(packedChannel)) {
            overlayChannel = static_cast<int>(packedChannel) - 1;
        } else if (srgbDelta > 0 && overlayChannel <= static_cast<int>(packedChannel)) {
            overlayChannel = static_cast<int>(packedChannel) + 1;
        }
        overlayChannel = std::clamp(overlayChannel, 0, 255);

        const float overlayLinear = static_cast<float>(overlayChannel) / 255.0F;
        const float denominator = overlayLinear - baseLinear;
        const float alpha = denominator == 0.0F ? 0.0F : (targetLinear - baseLinear) / denominator;
        return std::pair{static_cast<std::uint32_t>(overlayChannel), alpha};
    };

    const auto red = resolveChannel((packedLinearBase >> kRedShift) & 0xFFU);
    const auto green = resolveChannel((packedLinearBase >> kGreenShift) & 0xFFU);
    const auto blue = resolveChannel((packedLinearBase >> kBlueShift) & 0xFFU);
    const float averageAlpha = (red.second + green.second + blue.second) / 3.0F;
    const auto alpha =
        static_cast<std::uint32_t>(std::round(std::clamp(averageAlpha, 0.0F, 1.0F) * 255.0F));
    return (red.first << kRedShift) | (green.first << kGreenShift) | (blue.first << kBlueShift) |
           (alpha << kAlphaShift);
}

} // namespace duct::dgui
