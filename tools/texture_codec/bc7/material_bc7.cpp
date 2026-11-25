#include "tools/texture_codec/texture_codec.h"

#include <algorithm>
#include <array>
#include <bc7enc.h>
#include <cstring>

namespace duct::texture_codec {

auto EncodeMaterialBc7(ImageView source) -> Result<std::vector<std::byte>> {
    using resource::TextureFormat;
    if ((source.format != TextureFormat::R8G8B8A8_UNorm &&
         source.format != TextureFormat::R8G8B8A8_SRGB) ||
        source.width == 0 || source.height == 0 ||
        std::uint64_t(source.width) * source.height != source.pixels.size() / 4 ||
        source.pixels.size() % 4 != 0)
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "BC7 encoding requires one complete RGBA8 image",
                                                   ErrorSubsystem::Tooling);

    static const auto parameters = [] {
        bc7enc_compress_block_init();
        bc7enc_compress_block_params params{};
        bc7enc_compress_block_params_init(&params);
        bc7enc_compress_block_params_init_linear_weights(&params);
        params.m_mode_mask = (1U << 5) | (1U << 6);
        params.m_max_partitions = 0;
        params.m_uber_level = 1;
        params.m_weights[3] = 2;
        return params;
    }();
    const auto blocksX = (std::uint64_t(source.width) + 3) / 4;
    const auto blocksY = (std::uint64_t(source.height) + 3) / 4;
    std::vector<std::byte> bytes(static_cast<std::size_t>(blocksX * blocksY * 16));
    auto* output = bytes.data();
    std::array<color_rgba, 16> tile{};
    for (std::uint64_t by = 0; by < blocksY; ++by) {
        for (std::uint64_t bx = 0; bx < blocksX; ++bx) {
            const auto x = bx * 4, y = by * 4;
            for (unsigned row = 0; row < 4; ++row) {
                const auto sy = std::min<std::uint64_t>(y + row, source.height - 1);
                const auto* from = source.pixels.data() + (sy * source.width + x) * 4;
                if (x + 4 <= source.width) {
                    std::memcpy(tile.data() + row * 4, from, 16);
                } else {
                    for (unsigned col = 0; col < 4; ++col) {
                        const auto sx = std::min<std::uint64_t>(col, source.width - x - 1);
                        std::memcpy(tile.data() + row * 4 + col, from + sx * 4, 4);
                    }
                }
            }
            // The return value describes alpha usage; every call writes a valid block.
            (void)bc7enc_compress_block(output, tile.data(), &parameters);
            output += 16;
        }
    }
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

} // namespace duct::texture_codec
