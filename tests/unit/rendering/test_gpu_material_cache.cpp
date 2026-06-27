#include "engine/rendering/scene_renderer/gpu_material_cache.h"
#include "engine/rendering/scene_renderer/gpu_texture_cache.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::resource::MaterialResource;
using duct::resource::ResourceHandle;
using duct::resource::TextureResource;
using duct::scene_renderer::GpuTextureEntry;
using duct::tests::rendering::MockDevice;

constexpr std::size_t kMaterialResidentBytesPerEntry = 48;

// ===========================================================================
// Helper: create a dummy GpuTextureEntry with real GPU handles
// ===========================================================================

[[nodiscard]] auto
MakeTextureEntry(MockDevice& device,
                 ResourceHandle<TextureResource> resourceHandle = ResourceHandle<TextureResource>{})
    -> GpuTextureEntry {
    GpuTextureEntry entry;

    duct::rhi::TextureDesc texDesc;
    texDesc.width = 1;
    texDesc.height = 1;
    texDesc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    texDesc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;

    auto texResult = device.CreateTexture(texDesc);
    if (texResult.IsErr()) {
        ADD_FAILURE() << texResult.GetMessage();
        return {};
    }
    entry.texture = std::move(texResult).Unwrap();

    duct::rhi::SamplerDesc samplerDesc;
    samplerDesc.minFilter = duct::rhi::FilterMode::Linear;
    samplerDesc.magFilter = duct::rhi::FilterMode::Linear;
    samplerDesc.addressU = duct::rhi::AddressMode::Repeat;
    samplerDesc.addressV = duct::rhi::AddressMode::Repeat;

    auto samplerResult = device.CreateSampler(samplerDesc);
    if (samplerResult.IsErr()) {
        ADD_FAILURE() << samplerResult.GetMessage();
        return {};
    }
    entry.sampler = std::move(samplerResult).Unwrap();
    entry.resourceHandle = resourceHandle;

    return entry;
}

[[nodiscard]] auto CreateMaterialLayout(MockDevice& device) -> duct::rhi::BindGroupLayoutHandle {
    std::array<duct::rhi::BindGroupLayoutEntry, 5> bindings{{
        {.binding = 0,
         .type = duct::rhi::BindingType::UniformBuffer,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 1,
         .type = duct::rhi::BindingType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 2,
         .type = duct::rhi::BindingType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 3,
         .type = duct::rhi::BindingType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 4,
         .type = duct::rhi::BindingType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
    }};
    duct::rhi::BindGroupLayoutDesc layoutDesc;
    layoutDesc.bindings = bindings;
    return std::move(device.CreateBindGroupLayout(layoutDesc)).Unwrap();
}

// ===========================================================================
// U5: Explicit material policy entry
// ===========================================================================

TEST(GpuMaterialCache, ExplicitMaterialPolicyEntry) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    auto layout = CreateMaterialLayout(device);

    auto policyTex = MakeTextureEntry(device);

    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);
    auto policyMaterial = duct::render_assets::material::MakeStandardPBRFallbackMaterial();

    auto result = cache.CreateExplicitMaterialEntry("test_explicit_material", policyMaterial,
                                                    policyTex, policyTex, policyTex, policyTex);
    ASSERT_TRUE(result.IsOk());
    const auto& entry = result.Unwrap().get();
    EXPECT_TRUE(entry.materialUBO.IsValid());
    EXPECT_TRUE(entry.bindGroup.IsValid());
    const auto white = duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f};
    EXPECT_TRUE(entry.baseColorFactor == white);
    EXPECT_TRUE(device.GetAllocBindGroupCount() >= 1);
    EXPECT_TRUE(device.GetUpdateBindGroupCount() >= 1);
    EXPECT_TRUE(device.GetBindGroupWrites(entry.bindGroup).size() == 5);
    EXPECT_TRUE(cache.GetResidentCount() == 0);
    EXPECT_TRUE(cache.GetResidentBytes() == 0);
}

TEST(GpuMaterialCache, ExplicitMaterialPolicyEntryReusesPolicyKey) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    auto layout = CreateMaterialLayout(device);
    auto policyTex = MakeTextureEntry(device);
    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);
    auto policyMaterial = duct::render_assets::material::MakeStandardPBRFallbackMaterial();

    auto first = cache.CreateExplicitMaterialEntry("test_explicit_material", policyMaterial,
                                                   policyTex, policyTex, policyTex, policyTex);
    ASSERT_TRUE(first.IsOk());
    const auto& firstEntry = first.Unwrap().get();
    const auto bindGroupAllocations = device.GetAllocBindGroupCount();
    const auto bindGroupUpdates = device.GetUpdateBindGroupCount();

    auto second = cache.CreateExplicitMaterialEntry("test_explicit_material", policyMaterial,
                                                    policyTex, policyTex, policyTex, policyTex);
    ASSERT_TRUE(second.IsOk());
    const auto& secondEntry = second.Unwrap().get();

    EXPECT_TRUE(secondEntry.materialUBO == firstEntry.materialUBO);
    EXPECT_TRUE(secondEntry.bindGroup == firstEntry.bindGroup);
    EXPECT_TRUE(device.GetAllocBindGroupCount() == bindGroupAllocations);
    EXPECT_TRUE(device.GetUpdateBindGroupCount() == bindGroupUpdates);
    EXPECT_TRUE(cache.GetResidentCount() == 0);
    EXPECT_TRUE(cache.GetResidentBytes() == 0);
}

// ===========================================================================
// U6: Material binds albedo texture
// ===========================================================================

TEST(GpuMaterialCache, MaterialBindsAlbedoTexture) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    auto layout = CreateMaterialLayout(device);

    auto texEntry = MakeTextureEntry(device);

    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    MaterialResource mat({0.5f, 0.2f, 0.8f, 1.0f}, 0.0f, 0.5f, 1.0f, {0.0f, 0.0f, 0.0f});
    auto handle = ResourceHandle<MaterialResource>{1, 1};

    auto result = cache.GetOrUpload(handle, mat, texEntry, texEntry, texEntry, texEntry);
    ASSERT_TRUE(result.IsOk());
    const auto& entry = result.Unwrap().get();
    EXPECT_TRUE(entry.materialUBO.IsValid());
    EXPECT_TRUE(entry.bindGroup.IsValid());
    const auto expectedColor = duct::math::float4{0.5f, 0.2f, 0.8f, 1.0f};
    EXPECT_TRUE(entry.baseColorFactor == expectedColor);
    EXPECT_TRUE(device.GetAllocBindGroupCount() >= 1);
    EXPECT_TRUE(device.GetUpdateBindGroupCount() >= 1);
    EXPECT_TRUE(cache.GetResidentCount() == 1);
    EXPECT_TRUE(cache.GetResidentBytes() == kMaterialResidentBytesPerEntry);

    const auto& writes = device.GetBindGroupWrites(entry.bindGroup);
    EXPECT_TRUE(writes.size() == 5);
    EXPECT_TRUE(writes[0].binding == 0);
    EXPECT_TRUE(writes[0].type == duct::rhi::BindingType::UniformBuffer);
    EXPECT_TRUE(writes[0].buffer.buffer == entry.materialUBO);
    for (std::uint32_t binding = 1; binding <= 4; ++binding) {
        EXPECT_TRUE(writes[binding].binding == binding);
        EXPECT_TRUE(writes[binding].type == duct::rhi::BindingType::CombinedImageSampler);
        EXPECT_TRUE(writes[binding].image.texture == texEntry.texture);
        EXPECT_TRUE(writes[binding].image.sampler == texEntry.sampler);
    }
}

// ===========================================================================
// U7: Material cache hit
// ===========================================================================

TEST(GpuMaterialCache, MaterialCacheHit) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    auto layout = CreateMaterialLayout(device);

    auto texEntry = MakeTextureEntry(device);
    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    MaterialResource mat({1.0f, 0.0f, 0.0f, 1.0f}, 0.0f, 0.5f);
    auto handle = ResourceHandle<MaterialResource>{1, 1};

    auto r1 = cache.GetOrUpload(handle, mat, texEntry, texEntry, texEntry, texEntry);
    ASSERT_TRUE(r1.IsOk());
    const auto& e1 = r1.Unwrap().get();
    const auto residentCountBefore = cache.GetResidentCount();
    const auto residentBytesBefore = cache.GetResidentBytes();

    const auto allocBefore = device.GetAllocBindGroupCount();
    const auto updateBefore = device.GetUpdateBindGroupCount();

    auto r2 = cache.GetOrUpload(handle, mat, texEntry, texEntry, texEntry, texEntry);
    ASSERT_TRUE(r2.IsOk());
    const auto& e2 = r2.Unwrap().get();

    EXPECT_TRUE(e2.bindGroup == e1.bindGroup);
    EXPECT_TRUE(e2.materialUBO == e1.materialUBO);
    EXPECT_TRUE(device.GetAllocBindGroupCount() == allocBefore);
    EXPECT_TRUE(device.GetUpdateBindGroupCount() == updateBefore);
    EXPECT_TRUE(cache.GetResidentCount() == residentCountBefore);
    EXPECT_TRUE(cache.GetResidentBytes() == residentBytesBefore);
}

// ===========================================================================
// U9: Material cache key includes albedo identity
// ===========================================================================

TEST(GpuMaterialCache, MaterialCacheKeyIncludesAlbedoIdentity) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    auto layout = CreateMaterialLayout(device);

    auto fallbackTex = MakeTextureEntry(device);
    auto uploadedTex = MakeTextureEntry(device, ResourceHandle<TextureResource>{2, 1});
    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    MaterialResource mat({0.3f, 0.4f, 0.5f, 1.0f}, 0.0f, 0.5f);
    auto materialHandle = ResourceHandle<MaterialResource>{1, 1};

    auto fallbackResult =
        cache.GetOrUpload(materialHandle, mat, fallbackTex, fallbackTex, fallbackTex, fallbackTex);
    ASSERT_TRUE(fallbackResult.IsOk());
    const auto& fallbackEntry = fallbackResult.Unwrap().get();

    auto uploadedResult =
        cache.GetOrUpload(materialHandle, mat, uploadedTex, fallbackTex, fallbackTex, fallbackTex);
    ASSERT_TRUE(uploadedResult.IsOk());
    const auto& uploadedEntry = uploadedResult.Unwrap().get();

    EXPECT_TRUE(fallbackEntry.bindGroup != uploadedEntry.bindGroup);
    EXPECT_TRUE(fallbackEntry.materialUBO != uploadedEntry.materialUBO);
    EXPECT_TRUE(cache.GetEntryCount() == 2);
    EXPECT_TRUE(cache.GetResidentCount() == 2);
    EXPECT_TRUE(cache.GetResidentBytes() == 2 * kMaterialResidentBytesPerEntry);

    const auto allocBefore = device.GetAllocBindGroupCount();
    auto uploadedHit =
        cache.GetOrUpload(materialHandle, mat, uploadedTex, fallbackTex, fallbackTex, fallbackTex);
    ASSERT_TRUE(uploadedHit.IsOk());
    EXPECT_TRUE(uploadedHit.Unwrap().get().bindGroup == uploadedEntry.bindGroup);
    EXPECT_TRUE(device.GetAllocBindGroupCount() == allocBefore);
}

TEST(GpuMaterialCache, MaterialCacheKeyIncludesAllTextureIdentities) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    auto layout = CreateMaterialLayout(device);

    auto albedo = MakeTextureEntry(device, ResourceHandle<TextureResource>{2, 1});
    auto normalA = MakeTextureEntry(device, ResourceHandle<TextureResource>{3, 1});
    auto normalB = MakeTextureEntry(device, ResourceHandle<TextureResource>{4, 1});
    auto mr = MakeTextureEntry(device, ResourceHandle<TextureResource>{5, 1});
    auto emissive = MakeTextureEntry(device, ResourceHandle<TextureResource>{6, 1});
    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    MaterialResource mat({0.3f, 0.4f, 0.5f, 1.0f}, 0.0f, 0.5f);
    auto materialHandle = ResourceHandle<MaterialResource>{1, 1};

    auto first = cache.GetOrUpload(materialHandle, mat, albedo, normalA, mr, emissive);
    ASSERT_TRUE(first.IsOk());
    const auto& firstEntry = first.Unwrap().get();

    auto second = cache.GetOrUpload(materialHandle, mat, albedo, normalB, mr, emissive);
    ASSERT_TRUE(second.IsOk());
    const auto& secondEntry = second.Unwrap().get();

    EXPECT_TRUE(firstEntry.bindGroup != secondEntry.bindGroup);
    EXPECT_TRUE(cache.GetEntryCount() == 2);
    EXPECT_TRUE(cache.GetResidentCount() == 2);
    EXPECT_TRUE(cache.GetResidentBytes() == 2 * kMaterialResidentBytesPerEntry);
}

TEST(GpuMaterialCache, InvalidMaterialValidationFailurePropagates) {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    auto layout = CreateMaterialLayout(device);
    auto texEntry = MakeTextureEntry(device);
    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    MaterialResource mat({1.0f, 1.0f, 1.0f, 1.0f}, 1.5f, 0.5f);
    auto handle = ResourceHandle<MaterialResource>{1, 1};

    auto result = cache.GetOrUpload(handle, mat, texEntry, texEntry, texEntry, texEntry);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == ErrorCode::InvalidData);
    EXPECT_TRUE(device.GetAllocBindGroupCount() == 0);
    EXPECT_TRUE(cache.GetEntryCount() == 0);
    EXPECT_TRUE(cache.GetResidentCount() == 0);
    EXPECT_TRUE(cache.GetResidentBytes() == 0);
}

// ===========================================================================
// Non-copyable / non-movable
// ===========================================================================

TEST(GpuMaterialCache, NonCopyableNonMovable) {
    static_assert(!std::is_copy_constructible_v<duct::scene_renderer::GpuMaterialCache>);
    static_assert(!std::is_copy_assignable_v<duct::scene_renderer::GpuMaterialCache>);
    static_assert(!std::is_move_constructible_v<duct::scene_renderer::GpuMaterialCache>);
    static_assert(!std::is_move_assignable_v<duct::scene_renderer::GpuMaterialCache>);
}

} // namespace
