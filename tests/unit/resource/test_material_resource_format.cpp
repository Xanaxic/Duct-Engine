#include "engine/core/identity/asset_id.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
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
               ("duct_test_mat_fmt_" + std::to_string(GetProcessIdForTempDir()) + "_" +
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

auto MakeMaterialWithAlbedoRef() -> duct::resource::MaterialResource {
    duct::resource::MaterialTextureSlots slots;
    slots.albedoMap.assetId = duct::core::AssetId{0xDEADBEEF, 0xCAFEBABE};
    slots.normalMap.assetId = duct::core::AssetId{0x11111111, 0x22222222};
    slots.metallicRoughnessMap.assetId = duct::core::AssetId{0x33333333, 0x44444444};
    slots.emissiveMap.assetId = duct::core::AssetId{0x55555555, 0x66666666};
    return duct::resource::MaterialResource(
        duct::math::float4{0.8f, 0.2f, 0.1f, 1.0f}, 0.3f, 0.7f, 1.5f,
        duct::math::float3{0.1f, 0.2f, 0.3f}, std::move(slots));
}

auto MakeMaterialWithoutAlbedoRef() -> duct::resource::MaterialResource {
    return duct::resource::MaterialResource(
        duct::math::float4{1.0f, 0.5f, 0.2f, 1.0f}, 0.0f, 0.5f, 1.0f,
        duct::math::float3{0.0f, 0.0f, 0.0f}, {});
}

auto MakeValidBytes() -> std::vector<std::byte> {
    auto result = duct::resource::WriteMaterialToBytes(MakeMaterialWithAlbedoRef());
    assert(result.IsOk());
    return std::move(result).Unwrap();
}

auto MakeValidBytesNoRef() -> std::vector<std::byte> {
    auto result = duct::resource::WriteMaterialToBytes(MakeMaterialWithoutAlbedoRef());
    assert(result.IsOk());
    return std::move(result).Unwrap();
}

auto MakeV0Bytes() -> std::vector<std::byte> {
    auto bytes = MakeValidBytes();
    bytes[4] = std::byte{1};

    std::vector<std::byte> v0;
    v0.reserve(64);
    v0.insert(v0.end(), bytes.begin(), bytes.begin() + 48);
    v0.insert(v0.end(), bytes.begin() + 72, bytes.begin() + 88);
    return v0;
}

// M1: Roundtrip with albedo ref
void TestRoundtripWithAlbedoRef() {
    auto original = MakeMaterialWithAlbedoRef();
    auto writeResult = duct::resource::WriteMaterialToBytes(original);
    assert(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    assert(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    const auto& origFactor = original.GetAlbedoFactor();
    const auto& loadFactor = loaded.GetAlbedoFactor();
    assert(origFactor.x == loadFactor.x);
    assert(origFactor.y == loadFactor.y);
    assert(origFactor.z == loadFactor.z);
    assert(origFactor.w == loadFactor.w);

    assert(loaded.GetAlbedoMap().assetId.hi == 0xDEADBEEF);
    assert(loaded.GetAlbedoMap().assetId.lo == 0xCAFEBABE);
    assert(loaded.GetMetallicFactor() == 0.3f);
    assert(loaded.GetRoughnessFactor() == 0.7f);
    assert(loaded.GetNormalScale() == 1.5f);
    assert(loaded.GetEmissiveFactor().x == 0.1f);
    assert(loaded.GetNormalMap().assetId.hi == 0x11111111);
    assert(loaded.GetMetallicRoughnessMap().assetId.lo == 0x44444444);
    assert(loaded.GetEmissiveMap().assetId.lo == 0x66666666);
}

// M2: Roundtrip without albedo ref (null AssetId)
void TestRoundtripWithoutAlbedoRef() {
    auto bytes = MakeValidBytesNoRef();
    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    assert(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    assert(loaded.GetAlbedoMap().assetId.IsNull());
    assert(loaded.GetAlbedoMap().assetId.hi == 0);
    assert(loaded.GetAlbedoMap().assetId.lo == 0);
}

// M3: Bad magic rejected
void TestBadMagic() {
    auto bytes = MakeValidBytes();
    bytes[0] = std::byte{0xFF};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// M4: Bad version rejected
void TestBadVersion() {
    auto bytes = MakeValidBytes();
    bytes[4] = std::byte{99};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// M5: Non-zero flags rejected
void TestNonZeroFlags() {
    auto bytes = MakeValidBytes();
    bytes[8] = std::byte{0x01};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// M6: Non-zero reserved rejected
void TestNonZeroReserved() {
    auto bytes = MakeValidBytes();
    bytes[12] = std::byte{0x01}; // reserved0
    auto result =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// M7: Non-finite baseColorFactor rejected
void TestNonFiniteFactor() {
    // Create a material with NaN and try to write it
    duct::resource::MaterialTextureSlots slots;
    duct::resource::MaterialResource mat(
        duct::math::float4{std::nanf(""), 0.0f, 0.0f, 1.0f}, 0.0f, 0.5f, 1.0f,
        duct::math::float3{0.0f, 0.0f, 0.0f}, std::move(slots));
    auto result = duct::resource::WriteMaterialToBytes(mat);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);

    // Also test loading a file with NaN written by manually corrupting
    auto bytes = MakeValidBytes();
    // baseColorFactor starts at offset 32. Corrupt x to NaN.
    bytes[32] = std::byte{0x00};
    bytes[33] = std::byte{0x00};
    bytes[34] = std::byte{0xC0};
    bytes[35] = std::byte{0x7F};
    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    assert(loadResult.IsErr());
    assert(loadResult.GetError() == duct::ErrorCode::InvalidData);
}

// M8: Size mismatch (too small, too large)
void TestSizeMismatch() {
    auto bytes = MakeValidBytes();

    // Too small
    {
        auto small = std::span<const std::byte>(bytes.data(), 32);
        auto result =
            duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(small);
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidData);
    }

    // Too large
    {
        bytes.push_back(std::byte{0x00});
        auto result =
            duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidData);
    }
}

// M9: Load through ResourceRegistry
void TestLoadThroughResourceRegistry() {
    auto tempDir = CreateTempDir();
    auto bytes = MakeValidBytes();
    WriteBinaryFile(tempDir / "test.ductmaterial", bytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MaterialResource>("/test/test.ductmaterial");
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MaterialResource>(handle);
    assert(getResult.IsOk());
    auto& mat = std::move(getResult).Unwrap().get();
    assert(mat.GetAlbedoFactor().x == 0.8f);
    assert(mat.GetAlbedoMap().assetId.hi == 0xDEADBEEF);

    RemoveTempDir(tempDir);
}

// M10: Defaults for non-serialized fields
void TestDefaultsForNonSerializedFields() {
    auto bytes = MakeV0Bytes();
    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    assert(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    // Only baseColorFactor and albedoMap are serialized in v0.
    // Other fields should be at their default values.
    assert(loaded.GetMetallicFactor() == 0.0f);
    assert(loaded.GetRoughnessFactor() == 0.5f);
    assert(loaded.GetNormalScale() == 1.0f);
    const auto& emissive = loaded.GetEmissiveFactor();
    assert(emissive.x == 0.0f);
    assert(emissive.y == 0.0f);
    assert(emissive.z == 0.0f);

    // Non-albedo texture slots should be null
    assert(loaded.GetNormalMap().assetId.IsNull());
    assert(loaded.GetMetallicRoughnessMap().assetId.IsNull());
    assert(loaded.GetEmissiveMap().assetId.IsNull());
}

void TestWriterProducesV1ByDefault() {
    auto bytes = MakeValidBytes();
    assert(bytes.size() == 136);
    assert(bytes[4] == std::byte{2});
}

} // namespace

int main() {
    TestRoundtripWithAlbedoRef();
    TestRoundtripWithoutAlbedoRef();
    TestBadMagic();
    TestBadVersion();
    TestNonZeroFlags();
    TestNonZeroReserved();
    TestNonFiniteFactor();
    TestSizeMismatch();
    TestLoadThroughResourceRegistry();
    TestDefaultsForNonSerializedFields();
    TestWriterProducesV1ByDefault();
    return 0;
}
