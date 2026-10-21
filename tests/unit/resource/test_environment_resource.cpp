#include "engine/resource/resource_types/environment_resource.h"

#include "engine/core/error/error_code.h"
#include "engine/resource/resource_traits.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <type_traits>
#include <vector>

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "resources/engine"
#endif

namespace {

static_assert(!std::is_move_assignable_v<duct::resource::EnvironmentResource>);

[[nodiscard]] auto MipChainTexelCount(std::uint32_t size, std::uint32_t mipLevels) -> std::size_t {
    std::size_t total = 0;
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        const std::uint32_t extent = std::max(1U, size >> mip);
        total += static_cast<std::size_t>(extent) * extent;
    }
    return total;
}

[[nodiscard]] auto CubeBytes(std::uint32_t size, std::uint32_t mipLevels)
    -> std::vector<std::byte> {
    constexpr std::size_t kRgba16fBytesPerTexel = 8;
    std::vector<std::byte> bytes(6U * MipChainTexelCount(size, mipLevels) * kRgba16fBytesPerTexel);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<std::byte>((i * 17U) & 0xFFU);
    }
    return bytes;
}

[[nodiscard]] auto MakeEnvironmentDesc() -> duct::resource::EnvironmentResourceDesc {
    duct::resource::EnvironmentResourceDesc desc;
    desc.envCubemapSize = 4;
    desc.envCubemapMipLevels = 3;
    desc.irradianceSize = 2;
    desc.prefilterSize = 4;
    desc.prefilterMipLevels = 3;
    desc.maxPrefilterLod = 2.0F;
    desc.envCubemapPixels = CubeBytes(desc.envCubemapSize, desc.envCubemapMipLevels);
    desc.irradiancePixels = CubeBytes(desc.irradianceSize, 1);
    desc.prefilterPixels = CubeBytes(desc.prefilterSize, desc.prefilterMipLevels);
    return desc;
}

[[nodiscard]] auto ReadBinaryFile(const std::filesystem::path& path) -> std::vector<std::byte> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    EXPECT_TRUE(file.is_open()) << path.string();
    if (!file.is_open()) {
        return {};
    }
    const auto size = file.tellg();
    EXPECT_GT(size, 0);
    file.seekg(0, std::ios::beg);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    EXPECT_TRUE(file.good());
    return bytes;
}

} // namespace

TEST(EnvironmentResource, DuctEnvRoundTripPreservesAllSegments) {
    auto createResult = duct::resource::CreateEnvironmentResource(MakeEnvironmentDesc());
    ASSERT_TRUE(createResult.IsOk()) << createResult.GetError().Message();
    auto original = std::move(createResult).Unwrap();

    auto bytesResult = duct::resource::WriteEnvironmentToBytes(original);
    ASSERT_TRUE(bytesResult.IsOk()) << bytesResult.GetError().Message();
    auto bytes = std::move(bytesResult).Unwrap();

    auto loadedResult =
        duct::resource::Traits<duct::resource::EnvironmentResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadedResult.IsOk()) << loadedResult.GetError().Message();
    auto loaded = std::move(loadedResult).Unwrap();

    EXPECT_TRUE(loaded.GetEnvCubemapSize() == original.GetEnvCubemapSize());
    EXPECT_TRUE(loaded.GetEnvCubemapMipLevels() == original.GetEnvCubemapMipLevels());
    EXPECT_TRUE(loaded.GetIrradianceSize() == original.GetIrradianceSize());
    EXPECT_TRUE(loaded.GetPrefilterSize() == original.GetPrefilterSize());
    EXPECT_TRUE(loaded.GetPrefilterMipLevels() == original.GetPrefilterMipLevels());
    EXPECT_TRUE(loaded.GetMaxPrefilterLod() == original.GetMaxPrefilterLod());
    EXPECT_TRUE(loaded.GetEnvCubemapData().size() == original.GetEnvCubemapData().size());
    EXPECT_TRUE(loaded.GetIrradianceData().size() == original.GetIrradianceData().size());
    EXPECT_TRUE(loaded.GetPrefilterData().size() == original.GetPrefilterData().size());
}

TEST(EnvironmentResource, MissingPrefilterMipDataReturnsExplicitError) {
    auto desc = MakeEnvironmentDesc();
    desc.prefilterPixels.pop_back();

    auto createResult = duct::resource::CreateEnvironmentResource(std::move(desc));
    ASSERT_TRUE(createResult.IsErr());
    EXPECT_TRUE(createResult.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(EnvironmentResource, ZeroMipCountReturnsExplicitError) {
    auto desc = MakeEnvironmentDesc();
    desc.envCubemapMipLevels = 0;

    auto createResult = duct::resource::CreateEnvironmentResource(std::move(desc));
    ASSERT_TRUE(createResult.IsErr());
    EXPECT_TRUE(createResult.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(EnvironmentResource, BuiltinPolyHavenEnvironmentLoads) {
    const auto path = std::filesystem::path{DUCT_ENGINE_RESOURCE_DIR} / "kiara_1_dawn.ductenv";
    const auto bytes = ReadBinaryFile(path);
    ASSERT_FALSE(bytes.empty());

    auto loadedResult =
        duct::resource::Traits<duct::resource::EnvironmentResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadedResult.IsOk()) << loadedResult.GetError().Message();
    const auto& loaded = loadedResult.Unwrap();

    EXPECT_EQ(loaded.GetEnvCubemapSize(), 1024U);
    EXPECT_EQ(loaded.GetEnvCubemapMipLevels(), 11U);
    EXPECT_TRUE(loaded.GetIrradianceSize() == 32U);
    EXPECT_TRUE(loaded.GetPrefilterSize() == 256U);
    EXPECT_TRUE(loaded.GetPrefilterMipLevels() == 9U);
    EXPECT_TRUE(loaded.GetMaxPrefilterLod() == 8.0F);
}

TEST(EnvironmentResource, MixedSegmentFormatsPreserveBlocksAndTailMips) {
    auto desc = MakeEnvironmentDesc();
    desc.envCubemapFormat = desc.prefilterFormat = duct::resource::TextureFormat::BC6H_UFloat;
    // Each of 4x4, 2x2 and 1x1 occupies one 16-byte BC6H block, on each of six faces.
    desc.envCubemapPixels.assign(6 * 3 * 16, std::byte{0x31});
    desc.prefilterPixels.assign(6 * 3 * 16, std::byte{0x72});
    const auto irradiance = desc.irradiancePixels;
    auto source = duct::resource::CreateEnvironmentResource(std::move(desc));
    ASSERT_TRUE(source.IsOk());
    auto bytes = duct::resource::WriteEnvironmentToBytes(source.Unwrap());
    ASSERT_TRUE(bytes.IsOk());
    EXPECT_EQ(bytes.Unwrap().size(), 64 + 288 + irradiance.size() + 288);
    EXPECT_EQ(bytes.Unwrap()[52], std::byte{11});
    EXPECT_EQ(bytes.Unwrap()[56], std::byte{2});
    EXPECT_EQ(bytes.Unwrap()[60], std::byte{11});
    auto loaded =
        duct::resource::Traits<duct::resource::EnvironmentResource>::LoadFromBytes(bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk());
    EXPECT_EQ(loaded.Unwrap().GetEnvCubemapFormat(), duct::resource::TextureFormat::BC6H_UFloat);
    EXPECT_EQ(loaded.Unwrap().GetIrradianceFormat(),
              duct::resource::TextureFormat::R16G16B16A16_SFloat);
    EXPECT_EQ(loaded.Unwrap().GetPrefilterFormat(), duct::resource::TextureFormat::BC6H_UFloat);
    EXPECT_TRUE(std::ranges::equal(loaded.Unwrap().GetEnvCubemapData(),
                                   source.Unwrap().GetEnvCubemapData()));
    EXPECT_TRUE(std::ranges::equal(loaded.Unwrap().GetIrradianceData(), irradiance));
    EXPECT_TRUE(
        std::ranges::equal(loaded.Unwrap().GetPrefilterData(), source.Unwrap().GetPrefilterData()));
    bytes.Unwrap()[60] = std::byte{9}; // BC7 is not an HDR environment format.
    EXPECT_TRUE(
        duct::resource::Traits<duct::resource::EnvironmentResource>::LoadFromBytes(bytes.Unwrap())
            .IsErr());
}

TEST(EnvironmentResource, PreviousVersionRequiresRegeneration) {
    std::vector<std::byte> header(52);
    header[0] = std::byte{'D'};
    header[1] = std::byte{'E'};
    header[2] = std::byte{'N'};
    header[3] = std::byte{'V'};
    header[4] = std::byte{1};
    auto loaded =
        duct::resource::Traits<duct::resource::EnvironmentResource>::LoadFromBytes(header);
    ASSERT_TRUE(loaded.IsErr());
    EXPECT_EQ(loaded.GetError().Code(), duct::ErrorCode::SchemaVersionMismatch);
    EXPECT_NE(loaded.GetError().Message().find("needs regeneration"), std::string_view::npos);
}
