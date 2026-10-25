#pragma once

#include <cstdint>

namespace duct::core {

// Pixel extents stay in texels; storage and buffer pitches count complete blocks.
struct TextureBlockLayout {
    bool compressed = false;
    std::uint32_t blockWidth = 1;
    std::uint32_t blockHeight = 1;
    std::uint32_t blockDepth = 1;
    std::uint32_t bytesPerBlock = 0;

    [[nodiscard]] constexpr auto RowBytes(std::uint32_t width) const noexcept -> std::uint64_t {
        return ((std::uint64_t(width) + blockWidth - 1) / blockWidth) * bytesPerBlock;
    }
    [[nodiscard]] constexpr auto Rows(std::uint32_t height) const noexcept -> std::uint64_t {
        return (std::uint64_t(height) + blockHeight - 1) / blockHeight;
    }

    // Zero row/image extents select tightly packed storage. Explicit pitches count whole blocks.
    [[nodiscard]] constexpr auto IsBufferLayoutAligned(std::uint32_t rowLength,
                                                       std::uint32_t imageHeight,
                                                       std::uint64_t offset) const noexcept
        -> bool {
        return bytesPerBlock != 0 && rowLength % blockWidth == 0 &&
               imageHeight % blockHeight == 0 && offset % bytesPerBlock == 0;
    }

    // Call after the region's bounds check. Partial blocks are legal only at a mip edge.
    [[nodiscard]] constexpr auto IsRegionAligned(std::uint32_t x, std::uint32_t y,
                                                 std::uint32_t width, std::uint32_t height,
                                                 std::uint32_t mipWidth,
                                                 std::uint32_t mipHeight) const noexcept -> bool {
        return x % blockWidth == 0 && y % blockHeight == 0 &&
               (width % blockWidth == 0 || x + width == mipWidth) &&
               (height % blockHeight == 0 || y + height == mipHeight);
    }
};

} // namespace duct::core
