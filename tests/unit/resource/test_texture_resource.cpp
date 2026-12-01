#include "engine/resource/resource_types/texture_resource.h"

#include <cstddef>
#include <gtest/gtest.h>
#include <sstream>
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
    auto result = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(dummy);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(TextureResource, RangeReadRejectsSizeMismatchAndDetectsShortPayload) {
    using namespace duct;
    using namespace duct::resource;
    // A legal truncated NPOT chain, ending at 4x2 rather than 1x1.
    const TextureResource texture(9, 5, TextureFormat::BC7_UNorm,
                                  std::vector<std::byte>((3 * 2 + 1) * 16), 2);
    const auto encoded = WriteTextureToBytes(texture);
    ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
    const auto& data = encoded.Unwrap();
    const std::string file(reinterpret_cast<const char*>(data.data()), data.size());
    std::istringstream input(file);
    const auto result = ReadTextureFileLayout(input, file.size());
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& layout = result.Unwrap();
    ASSERT_EQ(layout.mipCount, 2U);
    EXPECT_EQ(layout.levels.back().width, 4U);
    EXPECT_EQ(layout.levels.back().height, 2U);
    std::vector<std::byte> block(16);
    EXPECT_TRUE(ReadTextureMipRange(input, layout, 1, 1, block).IsOk());
    EXPECT_TRUE(ReadTextureMipRange(input, layout, 1, 2, block).IsErr());
    EXPECT_TRUE(ReadTextureMipRange(input, layout, 0, 1, block).IsErr());
    EXPECT_TRUE(ReadTextureMipRows(input, layout, 1, 0, 2, block).IsErr());
    EXPECT_TRUE(ReadTextureMipRows(input, layout, 1, 0, 1, std::span(block).first(15)).IsErr());

    std::istringstream wrongLength(file);
    const auto badLayout = ReadTextureFileLayout(wrongLength, file.size() - 1);
    ASSERT_TRUE(badLayout.IsErr());
    EXPECT_EQ(badLayout.GetError().Code(), ErrorCode::InvalidData);

    std::istringstream shortPayload(file.substr(0, file.size() - 1));
    const auto shortRead = ReadTextureMipRange(shortPayload, layout, 1, 1, block);
    ASSERT_TRUE(shortRead.IsErr());
    EXPECT_EQ(shortRead.GetError().Code(), ErrorCode::PlatformFailure);
}
