#include "engine/resource/resource_types/texture_resource.h"

#include <cstddef>
#include <gtest/gtest.h>
#include <utility>
#include <vector>

TEST(TextureResource, TextureDefault) {
    duct::resource::TextureResource tex;
    EXPECT_TRUE(tex.GetWidth() == 0);
    EXPECT_TRUE(tex.GetHeight() == 0);
    EXPECT_TRUE(tex.GetFormat() == duct::resource::TextureFormat::Unknown);
    EXPECT_TRUE(tex.GetData().empty());
    EXPECT_TRUE(tex.GetByteSize() == 0);
    EXPECT_TRUE(tex.GetBytesPerPixel() == 0);
}

TEST(TextureResource, TextureParameterized) {
    // 2x2 RGBA8 texture: 2 * 2 * 4 = 16 bytes
    std::vector<std::byte> pixels(16, std::byte{0xFF});
    duct::resource::TextureResource tex(2, 2, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                        std::move(pixels));

    EXPECT_TRUE(tex.GetWidth() == 2);
    EXPECT_TRUE(tex.GetHeight() == 2);
    EXPECT_TRUE(tex.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_UNorm);
    EXPECT_TRUE(tex.GetByteSize() == 16);
    EXPECT_TRUE(tex.GetBytesPerPixel() == 4);
    EXPECT_TRUE(tex.GetData().size() == 16);
}

TEST(TextureResource, TextureSRGB) {
    std::vector<std::byte> pixels(64, std::byte{0x80}); // 4x4 * 4 = 64
    duct::resource::TextureResource tex(4, 4, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                                        std::move(pixels));

    EXPECT_TRUE(tex.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_SRGB);
    EXPECT_TRUE(tex.GetBytesPerPixel() == 4);
    EXPECT_TRUE(tex.GetByteSize() == 64);
}

TEST(TextureResource, R16G16B16A16SFloatBytesPerPixel) {
    std::vector<std::byte> pixels(32, std::byte{0x00}); // 2x2 * 8 = 32
    duct::resource::TextureResource tex(2, 2, duct::resource::TextureFormat::R16G16B16A16_SFloat,
                                        std::move(pixels));

    EXPECT_TRUE(tex.GetFormat() == duct::resource::TextureFormat::R16G16B16A16_SFloat);
    EXPECT_TRUE(tex.GetBytesPerPixel() == 8);
    EXPECT_TRUE(tex.GetByteSize() == 32);
}

TEST(TextureResource, R16G16SFloatBytesPerPixel) {
    std::vector<std::byte> pixels(16, std::byte{0x00}); // 2x2 * 4 = 16
    duct::resource::TextureResource tex(2, 2, duct::resource::TextureFormat::R16G16_SFloat,
                                        std::move(pixels));

    EXPECT_TRUE(tex.GetFormat() == duct::resource::TextureFormat::R16G16_SFloat);
    EXPECT_TRUE(tex.GetBytesPerPixel() == 4);
    EXPECT_TRUE(tex.GetByteSize() == 16);
}

TEST(TextureResource, TextureLoadFromBytesError) {
    std::byte dummy[1] = {};
    auto result =
        duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(dummy);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}
