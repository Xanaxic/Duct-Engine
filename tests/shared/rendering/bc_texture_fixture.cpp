#include "tests/shared/rendering/bc_texture_fixture.h"
#include "engine/core/error/result_macros.h"
#include "tools/texture_codec/texture_codec.h"

namespace duct::tests::rendering {
auto EncodeBcTextureFixture(rhi::Format format, std::uint32_t size, std::uint32_t seed)
    -> Result<BcTextureFixture> {
    resource::TextureFormat target = resource::TextureFormat::Unknown;
    switch (format) {
    case rhi::Format::BC1_UNorm:
        target = resource::TextureFormat::BC1_UNorm;
        break;
    case rhi::Format::BC1_SRGB:
        target = resource::TextureFormat::BC1_SRGB;
        break;
    case rhi::Format::BC3_UNorm:
        target = resource::TextureFormat::BC3_UNorm;
        break;
    case rhi::Format::BC3_SRGB:
        target = resource::TextureFormat::BC3_SRGB;
        break;
    case rhi::Format::BC5_UNorm:
        target = resource::TextureFormat::BC5_UNorm;
        break;
    case rhi::Format::BC7_UNorm:
        target = resource::TextureFormat::BC7_UNorm;
        break;
    case rhi::Format::BC7_SRGB:
        target = resource::TextureFormat::BC7_SRGB;
        break;
    case rhi::Format::BC6H_UFloat:
        target = resource::TextureFormat::BC6H_UFloat;
        break;
    default:
        break;
    }
    std::vector<std::array<float, 4>> input(std::size_t(size) * size);
    for (std::uint32_t y = 0; y < size; ++y)
        for (std::uint32_t x = 0; x < size; ++x) {
            input[y * size + x] = {0.1F + float((x + seed) % 7) / 8,
                                   0.1F + float((y + seed * 2) % 7) / 8, 0.2F + float(seed % 5) / 8,
                                   1.0F};
            if (format == rhi::Format::BC6H_UFloat) {
                for (std::size_t channel = 0; channel < 3; ++channel)
                    input[y * size + x][channel] *= 4;
            }
        }
    BcTextureFixture result;
    DUCT_TRY_ASSIGN(result.encoded, texture_codec::EncodeImage(size, size, input, target));
    DUCT_TRY_ASSIGN(result.repeated, texture_codec::EncodeImage(size, size, input, target));
    DUCT_TRY_ASSIGN(
        result.decoded,
        texture_codec::DecodeImage(
            {.width = size, .height = size, .format = target, .pixels = result.encoded}));
    return Result<BcTextureFixture>::Ok(std::move(result));
}
} // namespace duct::tests::rendering
