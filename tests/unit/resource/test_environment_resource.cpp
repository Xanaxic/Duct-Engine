#include "engine/resource/resource_types/environment_resource.h"

#include "engine/core/error/error_code.h"
#include "engine/resource/resource_traits.h"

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
        duct::resource::ResourceTraits<duct::resource::EnvironmentResource>::LoadFromBytes(bytes);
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
        duct::resource::ResourceTraits<duct::resource::EnvironmentResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadedResult.IsOk()) << loadedResult.GetError().Message();
    const auto& loaded = loadedResult.Unwrap();

    EXPECT_TRUE(loaded.GetEnvCubemapSize() == 512U);
    EXPECT_TRUE(loaded.GetEnvCubemapMipLevels() == 10U);
    EXPECT_TRUE(loaded.GetIrradianceSize() == 32U);
    EXPECT_TRUE(loaded.GetPrefilterSize() == 256U);
    EXPECT_TRUE(loaded.GetPrefilterMipLevels() == 9U);
    EXPECT_TRUE(loaded.GetMaxPrefilterLod() == 8.0F);
}
