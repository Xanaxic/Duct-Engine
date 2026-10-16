#include "tools/asset_importer/texture_mips.h"

#include "engine/core/error/assert.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace duct::asset_importer {
namespace {

auto SrgbToLinear(float value) -> float {
    return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
}

auto LinearToSrgb(float value) -> float {
    return value <= 0.0031308F ? value * 12.92F : 1.055F * std::pow(value, 1.0F / 2.4F) - 0.055F;
}

} // namespace

auto BuildTextureMipChain(resource::TextureResource source, bool normalMap)
    -> resource::TextureResource {
    const auto format = source.GetFormat();
    DUCT_ASSERT(source.GetMipLevels() == 1 && (format == resource::TextureFormat::R8G8B8A8_UNorm ||
                                               format == resource::TextureFormat::R8G8B8A8_SRGB),
                "Mip generation requires one RGBA8 level");
    const bool srgb = format == resource::TextureFormat::R8G8B8A8_SRGB && !normalMap;
    static const auto linearValues = [] {
        std::array<float, 256> values{};
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = SrgbToLinear(static_cast<float>(i) / 255.0F);
        }
        return values;
    }();
    const auto levels = static_cast<std::uint32_t>(
        std::bit_width((std::max)(source.GetWidth(), source.GetHeight())));
    std::vector<std::byte> pixels(source.GetData().begin(), source.GetData().end());
    auto width = source.GetWidth();
    auto height = source.GetHeight();
    std::size_t sourceOffset = 0;
    for (std::uint32_t level = 1; level < levels; ++level) {
        const auto nextWidth = (std::max)(width / 2, 1U);
        const auto nextHeight = (std::max)(height / 2, 1U);
        const auto nextOffset = pixels.size();
        pixels.resize(nextOffset + std::size_t(nextWidth) * nextHeight * 4);
        for (std::uint32_t y = 0; y < nextHeight; ++y) {
            const float top = float(y) * float(height) / float(nextHeight);
            const float bottom = float(y + 1) * float(height) / float(nextHeight);
            for (std::uint32_t x = 0; x < nextWidth; ++x) {
                const float left = float(x) * float(width) / float(nextWidth);
                const float right = float(x + 1) * float(width) / float(nextWidth);
                std::array<float, 4> sum{};
                float totalWeight = 0;
                for (auto sy = std::uint32_t(top); sy < std::uint32_t(std::ceil(bottom)); ++sy) {
                    const float wy = (std::min)(bottom, float(sy + 1)) - (std::max)(top, float(sy));
                    for (auto sx = std::uint32_t(left); sx < std::uint32_t(std::ceil(right));
                         ++sx) {
                        const float weight =
                            wy * ((std::min)(right, float(sx + 1)) - (std::max)(left, float(sx)));
                        const auto offset = sourceOffset + (std::size_t(sy) * width + sx) * 4;
                        for (std::size_t c = 0; c < sum.size(); ++c) {
                            const auto byte = std::to_integer<unsigned>(pixels[offset + c]);
                            float value = static_cast<float>(byte) / 255.0F;
                            if (c < 3) {
                                if (normalMap) {
                                    value = value * 2.0F - 1.0F;
                                } else if (srgb) {
                                    value = linearValues[byte];
                                }
                            }
                            sum[c] += value * weight;
                        }
                        totalWeight += weight;
                    }
                }
                for (float& channel : sum) {
                    channel /= totalWeight;
                }
                if (normalMap) {
                    const float length =
                        std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
                    if (length > 1e-6F) {
                        for (std::size_t c = 0; c < 3; ++c) {
                            sum[c] /= length;
                        }
                    } else {
                        sum[0] = sum[1] = 0;
                        sum[2] = 1;
                    }
                }
                const auto offset = nextOffset + (std::size_t(y) * nextWidth + x) * 4;
                for (std::size_t c = 0; c < sum.size(); ++c) {
                    float value = sum[c];
                    if (c < 3) {
                        if (normalMap) {
                            value = value * 0.5F + 0.5F;
                        } else if (srgb) {
                            value = LinearToSrgb(value);
                        }
                    }
                    pixels[offset + c] =
                        std::byte(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
                }
            }
        }
        sourceOffset = nextOffset;
        width = nextWidth;
        height = nextHeight;
    }
    return {source.GetWidth(), source.GetHeight(), format, std::move(pixels), levels};
}

} // namespace duct::asset_importer
