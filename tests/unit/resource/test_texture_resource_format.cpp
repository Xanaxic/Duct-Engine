#include "engine/core/io/vfs.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace {

auto GetProcessIdForTempDir() -> int {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

auto CreateTempDir() -> std::filesystem::path {
    static std::uint32_t counter = 0;
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_tex_fmt_" + std::to_string(GetProcessIdForTempDir()) + "_" +
                std::to_string(counter++));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void WriteBinaryFile(const std::filesystem::path& path, const std::vector<std::byte>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    assert(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    assert(file.good());
}

void SetupVFS(duct::io::VFS& vfs, const std::filesystem::path& tempDir) {
    duct::io::MountDesc mount;
    mount.virtualRoot = "/test/";
    mount.physicalRoot = tempDir;
    auto result = vfs.Mount(mount);
    assert(result.IsOk());
}

auto MakeUnormTexture() -> duct::resource::TextureResource {
    // 2x2 RGBA8 UNorm texture: solid red
    std::vector<std::byte> pixels(16);
    pixels[0] = std::byte{0xFF}; // R
    pixels[1] = std::byte{0x00}; // G
    pixels[2] = std::byte{0x00}; // B
    pixels[3] = std::byte{0xFF}; // A
    for (int i = 1; i < 4; ++i) {
        pixels[i * 4 + 0] = std::byte{0xFF};
        pixels[i * 4 + 1] = std::byte{0x00};
        pixels[i * 4 + 2] = std::byte{0x00};
        pixels[i * 4 + 3] = std::byte{0xFF};
    }
    return duct::resource::TextureResource(2, 2, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                           std::move(pixels));
}

auto MakeSrgbTexture() -> duct::resource::TextureResource {
    std::vector<std::byte> pixels(64); // 4x4 * 4
    for (std::size_t i = 0; i < 64; i += 4) {
        pixels[i + 0] = std::byte{0x80};
        pixels[i + 1] = std::byte{0x40};
        pixels[i + 2] = std::byte{0x20};
        pixels[i + 3] = std::byte{0xFF};
    }
    return duct::resource::TextureResource(4, 4, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                                           std::move(pixels));
}

auto MakeValidBytes() -> std::vector<std::byte> {
    auto result = duct::resource::WriteTextureToBytes(MakeUnormTexture());
    assert(result.IsOk());
    return std::move(result).Unwrap();
}

// T1: Roundtrip UNorm
void TestRoundtripUnorm() {
    auto original = MakeUnormTexture();
    auto writeResult = duct::resource::WriteTextureToBytes(original);
    assert(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    assert(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    assert(loaded.GetWidth() == 2);
    assert(loaded.GetHeight() == 2);
    assert(loaded.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_UNorm);
    assert(loaded.GetByteSize() == 16);
    assert(loaded.GetBytesPerPixel() == 4);

    auto origData = original.GetData();
    auto loadData = loaded.GetData();
    assert(origData.size() == loadData.size());
    for (std::size_t i = 0; i < origData.size(); ++i) {
        assert(origData[i] == loadData[i]);
    }
}

// T2: Roundtrip SRGB
void TestRoundtripSrgb() {
    auto original = MakeSrgbTexture();
    auto writeResult = duct::resource::WriteTextureToBytes(original);
    assert(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    assert(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    assert(loaded.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_SRGB);
    assert(loaded.GetWidth() == 4);
    assert(loaded.GetHeight() == 4);
}

// T3: Bad magic rejected
void TestBadMagic() {
    auto bytes = MakeValidBytes();
    bytes[0] = std::byte{0xFF};
    auto result = duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// T4: Bad version rejected
void TestBadVersion() {
    auto bytes = MakeValidBytes();
    bytes[4] = std::byte{99};
    auto result = duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// T5: Bad flags rejected
void TestBadFlags() {
    auto bytes = MakeValidBytes();
    bytes[8] = std::byte{0x01};
    auto result = duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// T6: Zero dimensions rejected
void TestZeroDimensions() {
    auto bytes = MakeValidBytes();
    // Zero width
    bytes[12] = std::byte{0x00};
    auto result = duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// T7: Bad format rejected
void TestBadFormat() {
    auto bytes = MakeValidBytes();
    bytes[20] = std::byte{99};
    auto result = duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// T8: Non-zero reserved rejected
void TestNonZeroReserved() {
    auto bytes = MakeValidBytes();
    bytes[24] = std::byte{0x01};
    auto result = duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// T9: Size mismatch rejected (truncated + trailing)
void TestSizeMismatch() {
    auto bytes = MakeValidBytes();

    // Truncated
    {
        auto truncated = std::span<const std::byte>(bytes.data(), bytes.size() / 2);
        auto result =
            duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(truncated);
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidData);
    }

    // Extra trailing bytes
    {
        bytes.push_back(std::byte{0x00});
        auto result =
            duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bytes);
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidData);
    }
}

// T10: Load through ResourceRegistry
void TestLoadThroughResourceRegistry() {
    auto tempDir = CreateTempDir();
    auto bytes = MakeValidBytes();
    WriteBinaryFile(tempDir / "test.ducttexture", bytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::TextureResource>("/test/test.ducttexture");
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::TextureResource>(handle);
    assert(getResult.IsOk());
    auto& tex = std::move(getResult).Unwrap().get();
    assert(tex.GetWidth() == 2);
    assert(tex.GetHeight() == 2);
    assert(tex.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_UNorm);

    RemoveTempDir(tempDir);
}

// Additional: WriteTextureToBytes rejects empty/default textures
void TestWriteRejectsDefaultTexture() {
    duct::resource::TextureResource def;
    auto result = duct::resource::WriteTextureToBytes(def);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

} // namespace

int main() {
    TestRoundtripUnorm();
    TestRoundtripSrgb();
    TestBadMagic();
    TestBadVersion();
    TestBadFlags();
    TestZeroDimensions();
    TestBadFormat();
    TestNonZeroReserved();
    TestSizeMismatch();
    TestLoadThroughResourceRegistry();
    TestWriteRejectsDefaultTexture();
    return 0;
}
