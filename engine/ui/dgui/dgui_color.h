#pragma once

#include <cstdint>

namespace duct::dgui {

using DguiColor = std::uint32_t;

/// Packed canvas color: R in the least-significant byte, A in the most-significant.
/// Replaces the alpha byte and leaves RGB unchanged.
[[nodiscard]] constexpr auto WithAlpha(DguiColor color, std::uint8_t alpha) noexcept -> DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<DguiColor>(alpha) << 24U);
}

/// Builds a packed linear-color overlay whose composited result changes the
/// authored sRGB tone by `srgbDelta`. The packed channel order matches DGUI
/// canvas colors: R in the least-significant byte and A in the most-significant.
[[nodiscard]] auto MakeSrgbDeltaOverlay(DguiColor packedLinearBase, int srgbDelta) noexcept
    -> DguiColor;

} // namespace duct::dgui
