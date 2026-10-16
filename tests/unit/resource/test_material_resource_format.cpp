#include "engine/core/identity/asset_id.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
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
    EXPECT_TRUE(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    EXPECT_TRUE(file.good());
}

void SetupVFS(duct::io::VFS& vfs, const std::filesystem::path& tempDir) {
    duct::io::MountDesc mount;
    mount.virtualRoot = "/test/";
    mount.physicalRoot = tempDir;
    auto result = vfs.Mount(mount);
    EXPECT_TRUE(result.IsOk());
}

auto MakeMaterialWithAlbedoRef() -> duct::resource::MaterialResource {
    duct::resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = duct::core::AssetId{0xDEADBEEF, 0xCAFEBABE};
    slots.normalMap.texture.assetId = duct::core::AssetId{0x11111111, 0x22222222};
    slots.metallicRoughnessMap.texture.assetId = duct::core::AssetId{0x33333333, 0x44444444};
    slots.emissiveMap.texture.assetId = duct::core::AssetId{0x55555555, 0x66666666};
    return duct::resource::MaterialResource(duct::math::float4{0.8f, 0.2f, 0.1f, 1.0f}, 0.3f, 0.7f,
                                            1.5f, duct::math::float3{0.1f, 0.2f, 0.3f},
                                            std::move(slots));
}

auto MakeMaterialWithoutAlbedoRef() -> duct::resource::MaterialResource {
    return duct::resource::MaterialResource(duct::math::float4{1.0f, 0.5f, 0.2f, 1.0f}, 0.0f, 0.5f,
                                            1.0f, duct::math::float3{0.0f, 0.0f, 0.0f}, {});
}

auto MakeValidBytes() -> std::vector<std::byte> {
    auto result = duct::resource::WriteMaterialToBytes(MakeMaterialWithAlbedoRef());
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
        return {};
    }
    return std::move(result).Unwrap();
}

auto MakeValidBytesNoRef() -> std::vector<std::byte> {
    auto result = duct::resource::WriteMaterialToBytes(MakeMaterialWithoutAlbedoRef());
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
        return {};
    }
    return std::move(result).Unwrap();
}

auto MakeV0Bytes() -> std::vector<std::byte> {
    auto bytes = MakeValidBytes();

    std::vector<std::byte> v0;
    v0.reserve(64);
    v0.insert(v0.end(), bytes.begin(), bytes.begin() + 4);
    v0.insert(v0.end(), {std::byte{1}, std::byte{0}, std::byte{0}, std::byte{0}});
    v0.insert(v0.end(), 24, std::byte{0});
    v0.insert(v0.end(), bytes.begin() + 32, bytes.begin() + 48);
    v0.insert(v0.end(), bytes.begin() + 80, bytes.begin() + 96);
    return v0;
}

// M1: Roundtrip with albedo ref
TEST(MaterialResourceFormat, RoundtripWithAlbedoRef) {
    auto original = MakeMaterialWithAlbedoRef();
    auto writeResult = duct::resource::WriteMaterialToBytes(original);
    ASSERT_TRUE(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult =
        duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    const auto& origFactor = original.GetBaseColorFactor();
    const auto& loadFactor = loaded.GetBaseColorFactor();
    EXPECT_TRUE(origFactor.x == loadFactor.x);
    EXPECT_TRUE(origFactor.y == loadFactor.y);
    EXPECT_TRUE(origFactor.z == loadFactor.z);
    EXPECT_TRUE(origFactor.w == loadFactor.w);

    EXPECT_TRUE(loaded.GetBaseColorMap().assetId.hi == 0xDEADBEEF);
    EXPECT_TRUE(loaded.GetBaseColorMap().assetId.lo == 0xCAFEBABE);
    EXPECT_TRUE(loaded.GetMetallicFactor() == 0.3f);
    EXPECT_TRUE(loaded.GetRoughnessFactor() == 0.7f);
    EXPECT_TRUE(loaded.GetNormalScale() == 1.5f);
    EXPECT_TRUE(loaded.GetEmissiveFactor().x == 0.1f);
    EXPECT_TRUE(loaded.GetNormalMap().assetId.hi == 0x11111111);
    EXPECT_TRUE(loaded.GetMetallicRoughnessMap().assetId.lo == 0x44444444);
    EXPECT_TRUE(loaded.GetEmissiveMap().assetId.lo == 0x66666666);
}

// M2: Roundtrip without albedo ref (null AssetId)
TEST(MaterialResourceFormat, RoundtripWithoutAlbedoRef) {
    auto bytes = MakeValidBytesNoRef();
    auto loadResult =
        duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    EXPECT_TRUE(loaded.GetBaseColorMap().assetId.IsNull());
    EXPECT_TRUE(loaded.GetBaseColorMap().assetId.hi == 0);
    EXPECT_TRUE(loaded.GetBaseColorMap().assetId.lo == 0);
}

// M3: Bad magic rejected
TEST(MaterialResourceFormat, BadMagic) {
    auto bytes = MakeValidBytes();
    bytes[0] = std::byte{0xFF};
    auto result = duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// M4: Bad version rejected
TEST(MaterialResourceFormat, BadVersion) {
    auto bytes = MakeValidBytes();
    bytes[4] = std::byte{99};
    auto result = duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// M5: Non-zero flags rejected
TEST(MaterialResourceFormat, NonZeroFlags) {
    auto bytes = MakeValidBytes();
    bytes[16] = std::byte{0x02};
    auto result = duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// M6: Non-zero reserved rejected
TEST(MaterialResourceFormat, NonZeroReserved) {
    auto bytes = MakeValidBytes();
    bytes[24] = std::byte{0x01}; // reserved0
    auto result = duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// M7: Non-finite baseColorFactor rejected
TEST(MaterialResourceFormat, NonFiniteFactor) {
    // Create a material with NaN and try to write it
    duct::resource::MaterialTextureSlots slots;
    duct::resource::MaterialResource mat(duct::math::float4{std::nanf(""), 0.0f, 0.0f, 1.0f}, 0.0f,
                                         0.5f, 1.0f, duct::math::float3{0.0f, 0.0f, 0.0f},
                                         std::move(slots));
    auto result = duct::resource::WriteMaterialToBytes(mat);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);

    // Also test loading a file with NaN written by manually corrupting
    auto bytes = MakeValidBytes();
    // baseColorFactor starts at offset 32. Corrupt x to NaN.
    bytes[32] = std::byte{0x00};
    bytes[33] = std::byte{0x00};
    bytes[34] = std::byte{0xC0};
    bytes[35] = std::byte{0x7F};
    auto loadResult =
        duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsErr());
    EXPECT_TRUE(loadResult.GetError().Code() == duct::ErrorCode::InvalidData);
}

// M8: Size mismatch (too small, too large)
TEST(MaterialResourceFormat, SizeMismatch) {
    auto bytes = MakeValidBytes();

    // Too small
    {
        auto small = std::span<const std::byte>(bytes.data(), 32);
        auto result =
            duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(small);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    }

    // Too large
    {
        bytes.push_back(std::byte{0x00});
        auto result =
            duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    }
}

// M9: Load through ResourceRegistry
TEST(MaterialResourceFormat, LoadThroughResourceRegistry) {
    auto tempDir = CreateTempDir();
    auto bytes = MakeValidBytes();
    WriteBinaryFile(tempDir / "test.ductmat", bytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MaterialResource>("/test/test.ductmat");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MaterialResource>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& mat = std::move(getResult).Unwrap().get();
    EXPECT_TRUE(mat.GetBaseColorFactor().x == 0.8f);
    EXPECT_TRUE(mat.GetBaseColorMap().assetId.hi == 0xDEADBEEF);

    RemoveTempDir(tempDir);
}

TEST(MaterialResourceFormat, RuntimeRejectsLegacyV0WithoutMigration) {
    auto bytes = MakeV0Bytes();
    auto loadResult =
        duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsErr());
    EXPECT_TRUE(loadResult.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MaterialResourceFormat, MigrationConvertsLegacyV0ToCurrentSchema) {
    auto bytes = MakeV0Bytes();
    auto migrateResult = duct::resource::MigrateMaterialBytesToCurrent(bytes);
    ASSERT_TRUE(migrateResult.IsOk()) << migrateResult.GetError().Message();
    auto [loaded, report] = std::move(migrateResult).Unwrap();
    EXPECT_TRUE(report.migrated);
    EXPECT_TRUE(report.sourceFormatVersion == 1U);
    EXPECT_TRUE(loaded.GetSchemaVersion() == duct::resource::MaterialSchemaVersion::Current);
    EXPECT_TRUE(loaded.GetMaterialModel() == duct::resource::MaterialModelId::StandardPBR);

    EXPECT_TRUE(loaded.GetMetallicFactor() == 0.0f);
    EXPECT_TRUE(loaded.GetRoughnessFactor() == 0.5f);
    EXPECT_TRUE(loaded.GetNormalScale() == 1.0f);
    const auto& emissive = loaded.GetEmissiveFactor();
    EXPECT_TRUE(emissive.x == 0.0f);
    EXPECT_TRUE(emissive.y == 0.0f);
    EXPECT_TRUE(emissive.z == 0.0f);

    // Non-albedo texture slots should be null
    EXPECT_TRUE(loaded.GetNormalMap().assetId.IsNull());
    EXPECT_TRUE(loaded.GetMetallicRoughnessMap().assetId.IsNull());
    EXPECT_TRUE(loaded.GetEmissiveMap().assetId.IsNull());
}

TEST(MaterialResourceFormat, WriterProducesCurrentSchemaByDefault) {
    auto bytes = MakeValidBytes();
    EXPECT_TRUE(bytes.size() == 360);
    EXPECT_TRUE(bytes[4] == std::byte{5});
    EXPECT_TRUE(bytes[8] == std::byte{3});
}

TEST(MaterialResourceFormat, OcclusionAndHdrEmissiveRoundtripAndOldFormatRequiresReimport) {
    duct::resource::MaterialTextureSlots slots;
    slots.occlusionMap.texture.assetId = {91, 92};
    duct::resource::MaterialResource material({1, 1, 1, 1}, 0, 0.5F, 1, {2, 8, 16}, slots,
                                              duct::resource::MaterialAlphaMode::Mask, 0.3F, true,
                                              0.25F);
    auto bytes = duct::resource::WriteMaterialToBytes(material);
    ASSERT_TRUE(bytes.IsOk());
    auto loaded =
        duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk());
    EXPECT_EQ(loaded.Unwrap().GetOcclusionMap().assetId, slots.occlusionMap.texture.assetId);
    EXPECT_FLOAT_EQ(loaded.Unwrap().GetOcclusionStrength(), 0.25F);
    EXPECT_FLOAT_EQ(loaded.Unwrap().GetEmissiveFactor().z, 16);
    EXPECT_EQ(loaded.Unwrap().GetAlphaMode(), duct::resource::MaterialAlphaMode::Mask);
    EXPECT_FLOAT_EQ(loaded.Unwrap().GetAlphaCutoff(), 0.3F);
    EXPECT_TRUE(loaded.Unwrap().IsDoubleSided());
    auto old = bytes.Unwrap();
    old.resize(144);
    old[4] = std::byte{3};
    old[8] = std::byte{1};
    auto rejected = duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(old);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_NE(rejected.GetError().Message().find("reimport"), std::string_view::npos);
}

TEST(MaterialResourceFormat, PerSlotSamplingRoundTripsAndPreviousFormatRequiresReimport) {
    duct::resource::MaterialTextureSlots slots;
    auto& binding = slots.normalMap;
    binding.texture.assetId = {123, 456};
    binding.sampling = {
        .sampler = {.wrapU = duct::resource::TextureWrap::Mirror,
                    .wrapV = duct::resource::TextureWrap::Clamp,
                    .magFilter = duct::resource::TextureFilter::Nearest,
                    .minFilter = duct::resource::TextureMinFilter::NearestMipmapLinear},
        .transform = {.offset = {0.2F, 0.3F}, .rotation = 0.7F, .scale = {2, 3}},
        .texCoord = 1};
    duct::resource::MaterialResource material({1, 1, 1, 1}, 0, 0.5F, 1, {}, slots);
    auto bytes = duct::resource::WriteMaterialToBytes(material);
    ASSERT_TRUE(bytes.IsOk());
    auto loaded =
        duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    const auto& actual = *loaded.Unwrap().TextureRefs()[1].binding;
    EXPECT_EQ(actual.texture.assetId, binding.texture.assetId);
    EXPECT_EQ(actual.sampling.sampler.wrapU, binding.sampling.sampler.wrapU);
    EXPECT_EQ(actual.sampling.sampler.wrapV, binding.sampling.sampler.wrapV);
    EXPECT_EQ(actual.sampling.sampler.magFilter, binding.sampling.sampler.magFilter);
    EXPECT_EQ(actual.sampling.sampler.minFilter, binding.sampling.sampler.minFilter);
    EXPECT_EQ(actual.sampling.texCoord, 1U);
    EXPECT_FLOAT_EQ(actual.sampling.transform.offset.x, 0.2F);
    EXPECT_FLOAT_EQ(actual.sampling.transform.offset.y, 0.3F);
    EXPECT_FLOAT_EQ(actual.sampling.transform.rotation, 0.7F);
    EXPECT_FLOAT_EQ(actual.sampling.transform.scale.x, 2);
    EXPECT_FLOAT_EQ(actual.sampling.transform.scale.y, 3);
    const auto& defaults = loaded.Unwrap().TextureRefs()[0].binding->sampling;
    EXPECT_EQ(defaults.sampler.minFilter, duct::resource::TextureMinFilter::LinearMipmapLinear);
    EXPECT_FLOAT_EQ(defaults.transform.scale.x, 1);
    EXPECT_FLOAT_EQ(defaults.transform.scale.y, 1);
    auto previous = bytes.Unwrap();
    previous.resize(160);
    previous[4] = std::byte{4};
    previous[8] = std::byte{2};
    auto rejected =
        duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(previous);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_NE(rejected.GetError().Message().find("reimport"), std::string_view::npos);
}

} // namespace
