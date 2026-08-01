#pragma once

#include "engine/ui/dgui/dgui_color.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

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
        const std::uint32_t tone =
            dgui::MakeSrgbDeltaOverlay(packedLinearBase, kSrgbProfile[index]);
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
