#include "gpu_material_cache.h"

#include "gpu_texture_cache.h"

#include "engine/core/log/log.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_descriptor.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/material_resource.h"

#include <array>
#include <functional>
#include <span>
#include <string>
#include <utility>

namespace duct::scene_renderer {

namespace {

struct MaterialUniforms {
    duct::math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    duct::math::float4 emissiveAndNormalScale{0.0f, 0.0f, 0.0f, 1.0f};
    duct::math::float4 metallicRoughnessPadding{0.0f, 0.5f, 0.0f, 0.0f};
};

static_assert(sizeof(MaterialUniforms) == 48);
static_assert(alignof(MaterialUniforms) == 16);

static const duct::log::Category kLogCat{"GpuMaterialCache", duct::log::Level::Verbose};
constexpr std::size_t kResidentBudgetBytes = 4U * 1024U * 1024U;

auto WarnIfBudgetExceeded(std::size_t previousBytes, std::size_t residentBytes,
                          std::size_t residentCount) -> void {
    if (previousBytes <= kResidentBudgetBytes && residentBytes > kResidentBudgetBytes) {
        DUCT_LOG_WARN(kLogCat,
                      "Resident material cache budget exceeded: bytes=%zu budget=%zu count=%zu",
                      residentBytes, kResidentBudgetBytes, residentCount);
    }
}

} // namespace

GpuMaterialCache::GpuMaterialCache(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge,
                                   rhi::DescriptorLayoutHandle materialDescriptorLayout)
    : device_(&device), bridge_(&bridge), materialDescriptorLayout_(materialDescriptorLayout) {}

GpuMaterialCache::~GpuMaterialCache() {
    DestroyAll();
}

auto GpuMaterialCache::CreateEntry(const resource::MaterialResource& material,
                                   const GpuTextureEntry& albedoTexture,
                                   const GpuTextureEntry& normalTexture,
                                   const GpuTextureEntry& metallicRoughnessTexture,
                                   const GpuTextureEntry& emissiveTexture)
    -> Result<GpuMaterialEntry> {

    GpuMaterialEntry entry;
    entry.baseColorFactor = material.GetAlbedoFactor();
    entry.emissiveFactor = material.GetEmissiveFactor();
    entry.normalScale = material.GetNormalScale();
    entry.metallicFactor = material.GetMetallicFactor();
    entry.roughnessFactor = material.GetRoughnessFactor();

    const MaterialUniforms uniforms{
        .baseColorFactor = material.GetAlbedoFactor(),
        .emissiveAndNormalScale = {material.GetEmissiveFactor().x, material.GetEmissiveFactor().y,
                                   material.GetEmissiveFactor().z, material.GetNormalScale()},
        .metallicRoughnessPadding = {material.GetMetallicFactor(), material.GetRoughnessFactor(),
                                     0.0f, 0.0f},
    };

    rhi::BufferDesc uboDesc;
    uboDesc.size = sizeof(MaterialUniforms);
    uboDesc.usage = rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = "gpu_material_cache_ubo";

    auto uboResult = device_->CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return Result<GpuMaterialEntry>::Err(uboResult.GetError(),
                                             std::string(uboResult.GetMessage()));
    }
    entry.materialUBO = std::move(uboResult).Unwrap();

    auto bytes = std::as_bytes(std::span{&uniforms, 1});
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

    // Bind all material texture roles now; current shaders may still read only binding 1.
    std::array<rhi::DescriptorWrite, 5> writes{{
        rhi::DescriptorWrite{
            .set = entry.descriptorSet,
            .binding = 0,
            .type = rhi::DescriptorType::UniformBuffer,
            .buffer =
                rhi::DescriptorBufferInfo{
                    .buffer = entry.materialUBO,
                    .offset = 0,
                    .range = sizeof(MaterialUniforms),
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
        rhi::DescriptorWrite{
            .set = entry.descriptorSet,
            .binding = 2,
            .type = rhi::DescriptorType::CombinedImageSampler,
            .image =
                rhi::DescriptorImageInfo{
                    .texture = normalTexture.texture,
                    .sampler = normalTexture.sampler,
                },
        },
        rhi::DescriptorWrite{
            .set = entry.descriptorSet,
            .binding = 3,
            .type = rhi::DescriptorType::CombinedImageSampler,
            .image =
                rhi::DescriptorImageInfo{
                    .texture = metallicRoughnessTexture.texture,
                    .sampler = metallicRoughnessTexture.sampler,
                },
        },
        rhi::DescriptorWrite{
            .set = entry.descriptorSet,
            .binding = 4,
            .type = rhi::DescriptorType::CombinedImageSampler,
            .image =
                rhi::DescriptorImageInfo{
                    .texture = emissiveTexture.texture,
                    .sampler = emissiveTexture.sampler,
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
                                   const GpuTextureEntry& albedoTexture,
                                   const GpuTextureEntry& normalTexture,
                                   const GpuTextureEntry& metallicRoughnessTexture,
                                   const GpuTextureEntry& emissiveTexture)
    -> Result<std::reference_wrapper<const GpuMaterialEntry>> {

    const MaterialKey key{.material = handle,
                          .albedoTexture = albedoTexture.resourceHandle,
                          .normalTexture = normalTexture.resourceHandle,
                          .metallicRoughnessTexture = metallicRoughnessTexture.resourceHandle,
                          .emissiveTexture = emissiveTexture.resourceHandle};

    // Check cache.
    auto it = cache_.find(key);
    if (it != cache_.end()) {
        return Result<std::reference_wrapper<const GpuMaterialEntry>>::Ok(std::cref(it->second));
    }

    // Create entry.
    auto validation = resource::ValidateMaterial(material);
    if (validation.IsErr()) {
        return Result<std::reference_wrapper<const GpuMaterialEntry>>::Err(
            validation.GetError(), std::string(validation.GetMessage()));
    }

    auto entryResult = CreateEntry(material, albedoTexture, normalTexture, metallicRoughnessTexture,
                                   emissiveTexture);
    if (entryResult.IsErr()) {
        return Result<std::reference_wrapper<const GpuMaterialEntry>>::Err(
            entryResult.GetError(), std::string(entryResult.GetMessage()));
    }

    const std::size_t previousBytes = residentBytes_;
    auto [emplacedIt, emplaced] = cache_.emplace(key, std::move(entryResult).Unwrap());
    if (emplaced) {
        ++residentCount_;
        residentBytes_ += sizeof(MaterialUniforms);
        WarnIfBudgetExceeded(previousBytes, residentBytes_, residentCount_);
    }
    return Result<std::reference_wrapper<const GpuMaterialEntry>>::Ok(
        std::cref(emplacedIt->second));
}

auto GpuMaterialCache::GetFallbackEntry(const GpuTextureEntry& albedoTexture,
                                        const GpuTextureEntry& normalTexture,
                                        const GpuTextureEntry& metallicRoughnessTexture,
                                        const GpuTextureEntry& emissiveTexture)
    -> Result<std::reference_wrapper<const GpuMaterialEntry>> {

    if (fallbackCreated_) {
        return Result<std::reference_wrapper<const GpuMaterialEntry>>::Ok(
            std::cref(fallbackEntry_));
    }

    const resource::MaterialResource fallbackMaterial;
    auto entryResult = CreateEntry(fallbackMaterial, albedoTexture, normalTexture,
                                   metallicRoughnessTexture, emissiveTexture);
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
    residentCount_ = 0;
    residentBytes_ = 0;

    // Destroy fallback entry.
    if (fallbackCreated_) {
        if (fallbackEntry_.descriptorSet.IsValid()) {
            device_->FreeDescriptorSet(fallbackEntry_.descriptorSet);
        }
        if (fallbackEntry_.materialUBO.IsValid()) {
            device_->DestroyBuffer(fallbackEntry_.materialUBO);
        }
        fallbackEntry_ = {};
        fallbackCreated_ = false;
    }
}

auto GpuMaterialCache::GetEntryCount() const noexcept -> std::size_t {
    return residentCount_;
}

auto GpuMaterialCache::GetResidentCount() const noexcept -> std::size_t {
    return residentCount_;
}

auto GpuMaterialCache::GetResidentBytes() const noexcept -> std::size_t {
    return residentBytes_;
}

} // namespace duct::scene_renderer
