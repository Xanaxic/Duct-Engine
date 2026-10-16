#include "tools/asset_importer/texture_mips.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

TEST(TextureMips, CheckerboardPreservesMeanThroughFullChain) {
    std::vector<std::byte> pixels(8 * 4 * 4);
    for (std::size_t y = 0; y < 4; ++y) {
        for (std::size_t x = 0; x < 8; ++x) {
            const auto value = (x + y) % 2 == 0 ? std::byte{0} : std::byte{255};
            for (std::size_t c = 0; c < 4; ++c) {
                pixels[(y * 8 + x) * 4 + c] = value;
            }
        }
    }
    auto result = duct::asset_importer::BuildTextureMipChain(
        {8, 4, duct::resource::TextureFormat::R8G8B8A8_UNorm, std::move(pixels)}, false);
    EXPECT_EQ(result.GetMipLevels(), 4U);
    ASSERT_EQ(result.GetMipData(3).size(), 4U);
    // Quantization to RGBA8 introduces at most half a code value per level.
    for (const auto channel : result.GetMipData(3)) {
        EXPECT_NEAR(std::to_integer<int>(channel), 127.5, 1.0);
    }
}

TEST(TextureMips, SrgbCheckerboardAveragesInLinearSpace) {
    std::vector<std::byte> pixels(16, std::byte{0});
    for (std::size_t i : {1U, 2U}) {
        for (std::size_t c = 0; c < 4; ++c) {
            pixels[i * 4 + c] = std::byte{255};
        }
    }
    auto result = duct::asset_importer::BuildTextureMipChain(
        {2, 2, duct::resource::TextureFormat::R8G8B8A8_SRGB, std::move(pixels)}, false);
    const auto last = result.GetMipData(1);
    // sRGB_encode(0.5) * 255 = 187.516; a gamma-space average would be 127.5.
    EXPECT_NEAR(std::to_integer<int>(last[0]), 187.516, 1.0);
    EXPECT_NEAR(std::to_integer<int>(last[1]), 187.516, 1.0);
    EXPECT_NEAR(std::to_integer<int>(last[2]), 187.516, 1.0);
    EXPECT_NEAR(std::to_integer<int>(last[3]), 127.5, 1.0);
}

TEST(TextureMips, OddSizeBoxIncludesEverySourceTexel) {
    std::vector<std::byte> pixels(12, std::byte{0});
    for (std::size_t c = 0; c < 4; ++c) {
        pixels[8 + c] = std::byte{255};
    }
    auto result = duct::asset_importer::BuildTextureMipChain(
        {3, 1, duct::resource::TextureFormat::R8G8B8A8_UNorm, std::move(pixels)}, false);
    EXPECT_EQ(result.GetMipLevels(), 2U);
    EXPECT_NEAR(std::to_integer<int>(result.GetMipData(1)[0]), 85.0, 1.0);
}

TEST(TextureMips, NormalAverageIsRenormalized) {
    std::vector<std::byte> pixels{std::byte{255}, std::byte{128}, std::byte{128}, std::byte{255},
                                  std::byte{128}, std::byte{255}, std::byte{128}, std::byte{255}};
    auto result = duct::asset_importer::BuildTextureMipChain(
        {2, 1, duct::resource::TextureFormat::R8G8B8A8_UNorm, std::move(pixels)}, true);
    const auto last = result.GetMipData(1);
    const float x = float(std::to_integer<int>(last[0])) / 255.0F * 2 - 1;
    const float y = float(std::to_integer<int>(last[1])) / 255.0F * 2 - 1;
    const float z = float(std::to_integer<int>(last[2])) / 255.0F * 2 - 1;
    EXPECT_NEAR(std::sqrt(x * x + y * y + z * z), 1.0F, 0.01F);
    EXPECT_NEAR(x, 0.7071F, 0.01F);
    EXPECT_NEAR(y, 0.7071F, 0.01F);
}
