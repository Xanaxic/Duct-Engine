#include "engine/rendering/scene_renderer/gpu_environment_cache.h"
#include "engine/rendering/scene_renderer/gpu_texture_cache.h"

#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <utility>
#include <vector>

namespace {

[[nodiscard]] auto MipChainTexelCount(std::uint32_t size, std::uint32_t mipLevels) -> std::size_t {
    std::size_t total = 0;
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        const std::uint32_t extent = std::max(1U, size >> mip);
        total += static_cast<std::size_t>(extent) * static_cast<std::size_t>(extent);
    }
    return total;
}

[[nodiscard]] auto CubeBytes(std::uint32_t size, std::uint32_t mipLevels, std::byte fill)
    -> std::vector<std::byte> {
    return std::vector<std::byte>(6U * MipChainTexelCount(size, mipLevels) * 8U, fill);
}

[[nodiscard]] auto MakeEnvironment() -> duct::resource::EnvironmentResource {
    duct::resource::EnvironmentResourceDesc desc;
    desc.envCubemapSize = 2;
    desc.envCubemapMipLevels = 2;
    desc.irradianceSize = 1;
    desc.prefilterSize = 2;
    desc.prefilterMipLevels = 2;
    desc.maxPrefilterLod = 1.0F;
    desc.envCubemapPixels = CubeBytes(2, 2, std::byte{0x11});
    desc.irradiancePixels = CubeBytes(1, 1, std::byte{0x22});
    desc.prefilterPixels = CubeBytes(2, 2, std::byte{0x33});

    auto result = duct::resource::CreateEnvironmentResource(std::move(desc));
    EXPECT_TRUE(result.IsOk()) << result.GetMessage();
    return std::move(result).Unwrap();
}

[[nodiscard]] auto MakeBrdfEntry(duct::tests::rendering::MockDevice& device)
    -> duct::scene_renderer::GpuTextureEntry {
    duct::rhi::TextureDesc textureDesc;
    textureDesc.width = 1;
    textureDesc.height = 1;
    textureDesc.format = duct::rhi::Format::R16G16_SFloat;
    textureDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    auto textureResult = device.CreateTexture(textureDesc);
    EXPECT_TRUE(textureResult.IsOk()) << textureResult.GetMessage();

    duct::rhi::SamplerDesc samplerDesc;
    samplerDesc.addressU = duct::rhi::AddressMode::ClampToEdge;
    samplerDesc.addressV = duct::rhi::AddressMode::ClampToEdge;
    auto samplerResult = device.CreateSampler(samplerDesc);
    EXPECT_TRUE(samplerResult.IsOk()) << samplerResult.GetMessage();

    duct::scene_renderer::GpuTextureEntry entry;
    entry.texture = std::move(textureResult).Unwrap();
    entry.sampler = std::move(samplerResult).Unwrap();
    return entry;
}

} // namespace

TEST(GpuEnvironmentCache, InertEntryCreatesCompleteEnvironmentBindGroup) {
    duct::tests::rendering::MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    auto layout = duct::scene_renderer::CreateEnvironmentBindGroupLayout(device).Unwrap();
    duct::scene_renderer::GpuEnvironmentCache cache(device, *bridge, layout);

    auto result = cache.GetInertEntry();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    const auto& entry = result.Unwrap().get();
    ASSERT_TRUE(entry.bindGroup.IsValid());
    const auto& writes = device.GetBindGroupWrites(entry.bindGroup);
    EXPECT_EQ(writes.size(), 5U);
    EXPECT_EQ(writes[0].type, duct::rhi::BindingType::UniformBuffer);
    EXPECT_EQ(writes[1].type, duct::rhi::BindingType::CombinedImageSampler);
    EXPECT_EQ(writes[2].type, duct::rhi::BindingType::CombinedImageSampler);
    EXPECT_EQ(writes[3].type, duct::rhi::BindingType::CombinedImageSampler);
    EXPECT_EQ(writes[4].type, duct::rhi::BindingType::CombinedImageSampler);
}

TEST(GpuEnvironmentCache, InertEntrySamplerFailureDestroysOwnedTexturesOnce) {
    duct::tests::rendering::MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    auto layout = duct::scene_renderer::CreateEnvironmentBindGroupLayout(device).Unwrap();
    duct::scene_renderer::GpuEnvironmentCache cache(device, *bridge, layout);

    device.SetFailNextCreateSampler(true);
    auto result = cache.GetInertEntry();
    ASSERT_TRUE(result.IsErr());

    EXPECT_EQ(device.GetTextureDestroyCount(1), 1U);
    EXPECT_EQ(device.GetTextureDestroyCount(2), 1U);
    EXPECT_EQ(device.GetTextureDestroyCount(3), 1U);
    EXPECT_EQ(device.GetTextureDestroyCount(4), 1U);
    EXPECT_EQ(cache.GetEntryCount(), 0U);
}

TEST(GpuEnvironmentCache, EnvironmentEntryUploadsEveryCubeFaceAndMip) {
    duct::tests::rendering::MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());
    auto layout = duct::scene_renderer::CreateEnvironmentBindGroupLayout(device).Unwrap();
    auto brdf = MakeBrdfEntry(device);
    duct::scene_renderer::GpuEnvironmentCache cache(device, *bridge, layout);
    auto environment = MakeEnvironment();

    auto result =
        cache.GetOrUpload(duct::resource::ResourceHandle<duct::resource::EnvironmentResource>{1, 1},
                          environment, brdf);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();

    const auto expectedUploads = 6U * 2U + 6U * 1U + 6U * 2U;
    EXPECT_EQ(device.GetCopyToTexCount(), expectedUploads);
    EXPECT_EQ(cache.GetEntryCount(), 1U);

    const auto& entry = result.Unwrap().get();
    const auto& writes = device.GetBindGroupWrites(entry.bindGroup);
    ASSERT_EQ(writes.size(), 5U);
    EXPECT_EQ(writes[4].image.texture, brdf.texture);
    EXPECT_EQ(writes[4].image.sampler, brdf.sampler);
    EXPECT_EQ(entry.maxPrefilterLod, 1.0F);

    const auto& envSampler = device.GetSamplerDesc(entry.envSampler);
    const auto& irradianceSampler = device.GetSamplerDesc(entry.irradianceSampler);
    const auto& prefilterSampler = device.GetSamplerDesc(entry.prefilterSampler);
    EXPECT_EQ(envSampler.maxLod, 0.0F);
    EXPECT_EQ(irradianceSampler.maxLod, 0.0F);
    EXPECT_EQ(prefilterSampler.maxLod, environment.GetMaxPrefilterLod());
}
