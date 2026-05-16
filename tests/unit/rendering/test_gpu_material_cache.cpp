#include "engine/rendering/scene_renderer/gpu_material_cache.h"
#include "engine/rendering/scene_renderer/gpu_texture_cache.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_descriptor.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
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
    assert(texResult.IsOk());
    entry.texture = std::move(texResult).Unwrap();

    duct::rhi::SamplerDesc samplerDesc;
    samplerDesc.minFilter = duct::rhi::FilterMode::Linear;
    samplerDesc.magFilter = duct::rhi::FilterMode::Linear;
    samplerDesc.addressU = duct::rhi::AddressMode::Repeat;
    samplerDesc.addressV = duct::rhi::AddressMode::Repeat;

    auto samplerResult = device.CreateSampler(samplerDesc);
    assert(samplerResult.IsOk());
    entry.sampler = std::move(samplerResult).Unwrap();
    entry.resourceHandle = resourceHandle;

    return entry;
}

[[nodiscard]] auto CreateMaterialLayout(MockDevice& device) -> duct::rhi::DescriptorLayoutHandle {
    std::array<duct::rhi::DescriptorBindingDesc, 5> bindings{{
        {.binding = 0,
         .type = duct::rhi::DescriptorType::UniformBuffer,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 1,
         .type = duct::rhi::DescriptorType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 2,
         .type = duct::rhi::DescriptorType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 3,
         .type = duct::rhi::DescriptorType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 4,
         .type = duct::rhi::DescriptorType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
    }};
    duct::rhi::DescriptorLayoutDesc layoutDesc;
    layoutDesc.bindings = bindings;
    return std::move(device.CreateDescriptorLayout(layoutDesc)).Unwrap();
}

// ===========================================================================
// U5: Fallback material entry
// ===========================================================================

void TestFallbackMaterialEntry() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    auto layout = CreateMaterialLayout(device);

    auto fallbackTex = MakeTextureEntry(device);

    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    auto result = cache.GetFallbackEntry(fallbackTex, fallbackTex, fallbackTex, fallbackTex);
    assert(result.IsOk());
    const auto& entry = result.Unwrap().get();
    assert(entry.materialUBO.IsValid());
    assert(entry.descriptorSet.IsValid());
    const auto white = duct::math::float4{1.0f, 1.0f, 1.0f, 1.0f};
    assert(entry.baseColorFactor == white);
    assert(device.GetAllocDescSetCount() >= 1);
    assert(device.GetUpdateDescCount() >= 1);
    assert(device.GetDescSetWrites(entry.descriptorSet).size() == 5);

    // Second call reuses same entry.
    const auto descSetCountBefore = device.GetAllocDescSetCount();
    auto r2 = cache.GetFallbackEntry(fallbackTex, fallbackTex, fallbackTex, fallbackTex);
    assert(r2.IsOk());
    const auto& e2 = r2.Unwrap().get();
    assert(e2.descriptorSet == entry.descriptorSet);
    assert(device.GetAllocDescSetCount() == descSetCountBefore);
}

// ===========================================================================
// U6: Material binds albedo texture
// ===========================================================================

void TestMaterialBindsAlbedoTexture() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    auto layout = CreateMaterialLayout(device);

    auto texEntry = MakeTextureEntry(device);

    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    MaterialResource mat({0.5f, 0.2f, 0.8f, 1.0f}, 0.0f, 0.5f, 1.0f, {0.0f, 0.0f, 0.0f});
    auto handle = ResourceHandle<MaterialResource>{1, 1};

    auto result = cache.GetOrUpload(handle, mat, texEntry, texEntry, texEntry, texEntry);
    assert(result.IsOk());
    const auto& entry = result.Unwrap().get();
    assert(entry.materialUBO.IsValid());
    assert(entry.descriptorSet.IsValid());
    const auto expectedColor = duct::math::float4{0.5f, 0.2f, 0.8f, 1.0f};
    assert(entry.baseColorFactor == expectedColor);
    assert(device.GetAllocDescSetCount() >= 1);
    assert(device.GetUpdateDescCount() >= 1);

    const auto& writes = device.GetDescSetWrites(entry.descriptorSet);
    assert(writes.size() == 5);
    assert(writes[0].binding == 0);
    assert(writes[0].type == duct::rhi::DescriptorType::UniformBuffer);
    assert(writes[0].buffer.buffer == entry.materialUBO);
    for (std::uint32_t binding = 1; binding <= 4; ++binding) {
        assert(writes[binding].binding == binding);
        assert(writes[binding].type == duct::rhi::DescriptorType::CombinedImageSampler);
        assert(writes[binding].image.texture == texEntry.texture);
        assert(writes[binding].image.sampler == texEntry.sampler);
    }
}

// ===========================================================================
// U7: Material cache hit
// ===========================================================================

void TestMaterialCacheHit() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    auto layout = CreateMaterialLayout(device);

    auto texEntry = MakeTextureEntry(device);
    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    MaterialResource mat({1.0f, 0.0f, 0.0f, 1.0f}, 0.0f, 0.5f);
    auto handle = ResourceHandle<MaterialResource>{1, 1};

    auto r1 = cache.GetOrUpload(handle, mat, texEntry, texEntry, texEntry, texEntry);
    assert(r1.IsOk());
    const auto& e1 = r1.Unwrap().get();

    const auto allocBefore = device.GetAllocDescSetCount();
    const auto updateBefore = device.GetUpdateDescCount();

    auto r2 = cache.GetOrUpload(handle, mat, texEntry, texEntry, texEntry, texEntry);
    assert(r2.IsOk());
    const auto& e2 = r2.Unwrap().get();

    assert(e2.descriptorSet == e1.descriptorSet);
    assert(e2.materialUBO == e1.materialUBO);
    assert(device.GetAllocDescSetCount() == allocBefore);
    assert(device.GetUpdateDescCount() == updateBefore);
}

// ===========================================================================
// U9: Material cache key includes albedo identity
// ===========================================================================

void TestMaterialCacheKeyIncludesAlbedoIdentity() {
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
    assert(fallbackResult.IsOk());
    const auto& fallbackEntry = fallbackResult.Unwrap().get();

    auto uploadedResult =
        cache.GetOrUpload(materialHandle, mat, uploadedTex, fallbackTex, fallbackTex, fallbackTex);
    assert(uploadedResult.IsOk());
    const auto& uploadedEntry = uploadedResult.Unwrap().get();

    assert(fallbackEntry.descriptorSet != uploadedEntry.descriptorSet);
    assert(fallbackEntry.materialUBO != uploadedEntry.materialUBO);
    assert(cache.GetEntryCount() == 2);

    const auto allocBefore = device.GetAllocDescSetCount();
    auto uploadedHit =
        cache.GetOrUpload(materialHandle, mat, uploadedTex, fallbackTex, fallbackTex, fallbackTex);
    assert(uploadedHit.IsOk());
    assert(uploadedHit.Unwrap().get().descriptorSet == uploadedEntry.descriptorSet);
    assert(device.GetAllocDescSetCount() == allocBefore);
}

void TestMaterialCacheKeyIncludesAllTextureIdentities() {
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
    assert(first.IsOk());
    const auto& firstEntry = first.Unwrap().get();

    auto second = cache.GetOrUpload(materialHandle, mat, albedo, normalB, mr, emissive);
    assert(second.IsOk());
    const auto& secondEntry = second.Unwrap().get();

    assert(firstEntry.descriptorSet != secondEntry.descriptorSet);
    assert(cache.GetEntryCount() == 2);
}

void TestInvalidMaterialValidationFailurePropagates() {
    MockDevice device;
    auto bridge = std::move(duct::gpu::GPUResourceBridge::Create(device).Unwrap());

    auto layout = CreateMaterialLayout(device);
    auto texEntry = MakeTextureEntry(device);
    duct::scene_renderer::GpuMaterialCache cache(device, *bridge, layout);

    MaterialResource mat({1.0f, 1.0f, 1.0f, 1.0f}, 1.5f, 0.5f);
    auto handle = ResourceHandle<MaterialResource>{1, 1};

    auto result = cache.GetOrUpload(handle, mat, texEntry, texEntry, texEntry, texEntry);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
    assert(device.GetAllocDescSetCount() == 0);
    assert(cache.GetEntryCount() == 0);
}

// ===========================================================================
// Non-copyable / non-movable
// ===========================================================================

void TestNonCopyableNonMovable() {
    static_assert(!std::is_copy_constructible_v<duct::scene_renderer::GpuMaterialCache>);
    static_assert(!std::is_copy_assignable_v<duct::scene_renderer::GpuMaterialCache>);
    static_assert(!std::is_move_constructible_v<duct::scene_renderer::GpuMaterialCache>);
    static_assert(!std::is_move_assignable_v<duct::scene_renderer::GpuMaterialCache>);
}

} // namespace

int main() {
    TestFallbackMaterialEntry();
    TestMaterialBindsAlbedoTexture();
    TestMaterialCacheHit();
    TestMaterialCacheKeyIncludesAlbedoIdentity();
    TestMaterialCacheKeyIncludesAllTextureIdentities();
    TestInvalidMaterialValidationFailurePropagates();
    TestNonCopyableNonMovable();
    return 0;
}
