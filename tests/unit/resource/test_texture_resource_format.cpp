#include "engine/core/io/vfs.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cassert>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

auto MakeTexture() -> duct::resource::TextureResource {
    std::vector<std::byte> pixels{
        std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0x40},
        std::byte{0x50}, std::byte{0x60}, std::byte{0x70}, std::byte{0x80},
    };
    return duct::resource::TextureResource(2, 1, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                                           std::move(pixels));
}

void WriteFile(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void TestRoundtrip() {
    auto writeResult = duct::resource::WriteTextureToBytes(MakeTexture());
    assert(writeResult.IsOk());
    auto loadResult = duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(
        writeResult.Unwrap());
    assert(loadResult.IsOk());
    const auto& texture = loadResult.Unwrap();
    assert(texture.GetWidth() == 2);
    assert(texture.GetHeight() == 1);
    assert(texture.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_SRGB);
    assert(texture.GetData().size() == 8);
}

void TestValidation() {
    auto bytes = duct::resource::WriteTextureToBytes(MakeTexture()).Unwrap();
    auto bad = bytes;
    bad[0] = std::byte{0};
    assert(duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bad).IsErr());

    bad = bytes;
    bad[4] = std::byte{99};
    assert(duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bad).IsErr());

    bad = bytes;
    bad[8] = std::byte{1};
    assert(duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bad).IsErr());

    bad = bytes;
    bad[12] = std::byte{0};
    bad[13] = std::byte{0};
    bad[14] = std::byte{0};
    bad[15] = std::byte{0};
    assert(duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bad).IsErr());

    bad = bytes;
    bad[20] = std::byte{99};
    assert(duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bad).IsErr());

    bad = bytes;
    bad[24] = std::byte{1};
    assert(duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bad).IsErr());

    bad = bytes;
    bad.pop_back();
    assert(duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bad).IsErr());
}

void TestResourceRegistryLoad() {
    auto dir = std::filesystem::temp_directory_path() / "duct_texture_resource_format";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    auto bytes = duct::resource::WriteTextureToBytes(MakeTexture()).Unwrap();
    WriteFile(dir / "tex.ducttexture", bytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mount;
    mount.virtualRoot = "/assets/";
    mount.physicalRoot = dir;
    assert(vfs.Mount(mount).IsOk());

    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::TextureResource>("/assets/tex.ducttexture");
    assert(loadResult.IsOk());

    std::filesystem::remove_all(dir, ec);
}

} // namespace

int main() {
    TestRoundtrip();
    TestValidation();
    TestResourceRegistryLoad();
    return 0;
}
