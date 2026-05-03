#include "engine/resource/resource_types/texture_resource.h"

#include <cassert>
#include <cstddef>
#include <utility>
#include <vector>

static void TestTextureDefault() {
    duct::resource::TextureResource tex;
    assert(tex.GetWidth() == 0);
    assert(tex.GetHeight() == 0);
    assert(tex.GetFormat() == duct::resource::TextureFormat::Unknown);
    assert(tex.GetData().empty());
    assert(tex.GetByteSize() == 0);
    assert(tex.GetBytesPerPixel() == 0);
}

static void TestTextureParameterized() {
    // 2x2 RGBA8 texture: 2 * 2 * 4 = 16 bytes
    std::vector<std::byte> pixels(16, std::byte{0xFF});
    duct::resource::TextureResource tex(2, 2, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                        std::move(pixels));

    assert(tex.GetWidth() == 2);
    assert(tex.GetHeight() == 2);
    assert(tex.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_UNorm);
    assert(tex.GetByteSize() == 16);
    assert(tex.GetBytesPerPixel() == 4);
    assert(tex.GetData().size() == 16);
}

static void TestTextureSRGB() {
    std::vector<std::byte> pixels(64, std::byte{0x80}); // 4x4 * 4 = 64
    duct::resource::TextureResource tex(4, 4, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                                        std::move(pixels));

    assert(tex.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_SRGB);
    assert(tex.GetBytesPerPixel() == 4);
    assert(tex.GetByteSize() == 64);
}

static void TestTextureLoadFromBytesError() {
    std::byte dummy[1] = {};
    auto result =
        duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(dummy);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

int main() {
    TestTextureDefault();
    TestTextureParameterized();
    TestTextureSRGB();
    TestTextureLoadFromBytesError();
    return 0;
}
