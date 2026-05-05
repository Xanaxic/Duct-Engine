#include "gpu_material_cache.h"

#include "gpu_texture_cache.h"

#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_descriptor.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/material_resource.h"

#include <array>
#include <span>
#include <string>
#include <utility>

namespace duct::scene_renderer {

GpuMaterialCache::GpuMaterialCache(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge,
                                   rhi::DescriptorLayoutHandle materialDescriptorLayout)
    : device_(&device), bridge_(&bridge), materialDescriptorLayout_(materialDescriptorLayout) {}

GpuMaterialCache::~GpuMaterialCache() {
    DestroyAll();
}

auto GpuMaterialCache::CreateEntry(const math::float4& baseColorFactor,
                                   const GpuTextureEntry& albedoTexture)
    -> Result<GpuMaterialEntry> {

    GpuMaterialEntry entry;
    entry.baseColorFactor = baseColorFactor;

    // Create material UBO (16 bytes: vec4 baseColorFactor).
    rhi::BufferDesc uboDesc;
    uboDesc.size = sizeof(math::float4);
    uboDesc.usage = rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = "gpu_material_cache_ubo";

    auto uboResult = device_->CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return Result<GpuMaterialEntry>::Err(uboResult.GetError(),
                                             std::string(uboResult.GetMessage()));
    }
    entry.materialUBO = std::move(uboResult).Unwrap();

    // Upload baseColorFactor.
    auto bytes = std::as_bytes(std::span{&baseColorFactor, 1});
    gpu::UploadRequest uploadReq;
    uploadReq.dst = entry.materialUBO;
    uploadReq.dstOffset = 0;
    uploadReq.data = bytes;

    auto uploadResult = bridge_->UploadBuffer(uploadReq);
    if (uploadResult.IsErr()) {
        device_->DestroyBuffer(entry.materialUBO);
        return Result<GpuMaterialEntry>::Err(uploadResult.GetError(),
                                             std::string(uploadResult.GetMessage()));
    }

    // Allocate descriptor set from the set=1 material descriptor layout.
    auto dsResult = device_->AllocateDescriptorSet(materialDescriptorLayout_);
    if (dsResult.IsErr()) {
        device_->DestroyBuffer(entry.materialUBO);
        return Result<GpuMaterialEntry>::Err(dsResult.GetError(),
                                             std::string(dsResult.GetMessage()));
    }
    entry.descriptorSet = std::move(dsResult).Unwrap();

    // Write descriptor bindings: binding 0 = material UBO, binding 1 = albedo texture+sampler.
    std::array<rhi::DescriptorWrite, 2> writes{{
        rhi::DescriptorWrite{
            .set = entry.descriptorSet,
            .binding = 0,
            .type = rhi::DescriptorType::UniformBuffer,
            .buffer =
                rhi::DescriptorBufferInfo{
                    .buffer = entry.materialUBO,
                    .offset = 0,
                    .range = sizeof(math::float4),
                },
        },
        rhi::DescriptorWrite{
            .set = entry.descriptorSet,
            .binding = 1,
            .type = rhi::DescriptorType::CombinedImageSampler,
            .image =
                rhi::DescriptorImageInfo{
                    .texture = albedoTexture.texture,
                    .sampler = albedoTexture.sampler,
                },
        },
    }};

    auto updateResult = device_->UpdateDescriptorSet(writes);
    if (updateResult.IsErr()) {
        device_->FreeDescriptorSet(entry.descriptorSet);
        device_->DestroyBuffer(entry.materialUBO);
        return Result<GpuMaterialEntry>::Err(updateResult.GetError(),
                                             std::string(updateResult.GetMessage()));
    }

    return Result<GpuMaterialEntry>::Ok(std::move(entry));
}

auto GpuMaterialCache::GetOrUpload(resource::ResourceHandle<resource::MaterialResource> handle,
                                   const resource::MaterialResource& material,
                                   const GpuTextureEntry& albedoTexture)
    -> Result<std::reference_wrapper<const GpuMaterialEntry>> {

    const MaterialKey key{.material = handle, .albedoTexture = albedoTexture.resourceHandle};

    // Check cache.
    auto it = cache_.find(key);
    if (it != cache_.end()) {
        return Result<std::reference_wrapper<const GpuMaterialEntry>>::Ok(std::cref(it->second));
    }

    // Create entry.
    auto entryResult = CreateEntry(material.GetAlbedoFactor(), albedoTexture);
    if (entryResult.IsErr()) {
        return Result<std::reference_wrapper<const GpuMaterialEntry>>::Err(
            entryResult.GetError(), std::string(entryResult.GetMessage()));
    }

    auto [emplacedIt, emplaced] = cache_.emplace(key, std::move(entryResult).Unwrap());
    return Result<std::reference_wrapper<const GpuMaterialEntry>>::Ok(
        std::cref(emplacedIt->second));
}

auto GpuMaterialCache::GetFallbackEntry(const GpuTextureEntry& fallbackTexture)
    -> Result<std::reference_wrapper<const GpuMaterialEntry>> {

    if (fallbackCreated_) {
        return Result<std::reference_wrapper<const GpuMaterialEntry>>::Ok(
            std::cref(fallbackEntry_));
    }

    const math::float4 whiteBaseColor{1.0f, 1.0f, 1.0f, 1.0f};
    auto entryResult = CreateEntry(whiteBaseColor, fallbackTexture);
    if (entryResult.IsErr()) {
        return Result<std::reference_wrapper<const GpuMaterialEntry>>::Err(
            entryResult.GetError(), std::string(entryResult.GetMessage()));
    }

    fallbackEntry_ = std::move(entryResult).Unwrap();
    fallbackCreated_ = true;

    return Result<std::reference_wrapper<const GpuMaterialEntry>>::Ok(std::cref(fallbackEntry_));
}

void GpuMaterialCache::DestroyAll() noexcept {
    if (!device_)
        return;

    // Destroy cached entries.
    for (auto& [handle, entry] : cache_) {
        if (entry.descriptorSet.IsValid()) {
            device_->FreeDescriptorSet(entry.descriptorSet);
        }
        if (entry.materialUBO.IsValid()) {
            device_->DestroyBuffer(entry.materialUBO);
        }
    }
    cache_.clear();

    // Destroy fallback entry.
    if (fallbackCreated_) {
        if (fallbackEntry_.descriptorSet.IsValid()) {
            device_->FreeDescriptorSet(fallbackEntry_.descriptorSet);
        }
        if (fallbackEntry_.materialUBO.IsValid()) {
            device_->DestroyBuffer(fallbackEntry_.materialUBO);
        }
        fallbackCreated_ = false;
    }
}

auto GpuMaterialCache::GetEntryCount() const noexcept -> std::size_t {
    return cache_.size();
}

} // namespace duct::scene_renderer
