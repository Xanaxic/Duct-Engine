#pragma once

#include <cstdint>

namespace duct::dgui {

using DguiColor = std::uint32_t;

/// Builds a packed linear-color overlay whose composited result changes the
/// authored sRGB tone by `srgbDelta`. The packed channel order matches DGUI
/// canvas colors: R in the least-significant byte and A in the most-significant.
[[nodiscard]] auto MakeSrgbDeltaOverlay(DguiColor packedLinearBase, int srgbDelta) noexcept
    -> DguiColor;

} // namespace duct::dgui
