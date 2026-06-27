#include "gpu_material_cache.h"

#include "gpu_texture_cache.h"

#include "engine/core/log/log.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/material_resource.h"

#include <array>
#include <functional>
#include <span>
#include <string>
#include <string_view>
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
                                   rhi::BindGroupLayoutHandle materialBindGroupLayout)
    : device_(&device), bridge_(&bridge), materialBindGroupLayout_(materialBindGroupLayout) {}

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

    // Allocate bind group from the group 1 material bind group layout.
    auto bindGroupResult = device_->AllocateBindGroup(materialBindGroupLayout_);
    if (bindGroupResult.IsErr()) {
        device_->DestroyBuffer(entry.materialUBO);
        return Result<GpuMaterialEntry>::Err(bindGroupResult.GetError(),
                                             std::string(bindGroupResult.GetMessage()));
    }
    entry.bindGroup = std::move(bindGroupResult).Unwrap();

    // Bind all material texture roles now; current shaders may still read only binding 1.
    std::array<rhi::BindGroupWrite, 5> writes{{
        rhi::BindGroupWrite{
            .bindGroup = entry.bindGroup,
            .binding = 0,
            .type = rhi::BindingType::UniformBuffer,
            .buffer =
                rhi::BufferBinding{
                    .buffer = entry.materialUBO,
                    .offset = 0,
                    .range = sizeof(MaterialUniforms),
                },
        },
        rhi::BindGroupWrite{
            .bindGroup = entry.bindGroup,
            .binding = 1,
            .type = rhi::BindingType::CombinedImageSampler,
            .image =
                rhi::CombinedImageSamplerBinding{
                    .texture = albedoTexture.texture,
                    .sampler = albedoTexture.sampler,
                },
        },
        rhi::BindGroupWrite{
            .bindGroup = entry.bindGroup,
            .binding = 2,
            .type = rhi::BindingType::CombinedImageSampler,
            .image =
                rhi::CombinedImageSamplerBinding{
                    .texture = normalTexture.texture,
                    .sampler = normalTexture.sampler,
                },
        },
        rhi::BindGroupWrite{
            .bindGroup = entry.bindGroup,
            .binding = 3,
            .type = rhi::BindingType::CombinedImageSampler,
            .image =
                rhi::CombinedImageSamplerBinding{
                    .texture = metallicRoughnessTexture.texture,
                    .sampler = metallicRoughnessTexture.sampler,
                },
        },
        rhi::BindGroupWrite{
            .bindGroup = entry.bindGroup,
            .binding = 4,
            .type = rhi::BindingType::CombinedImageSampler,
            .image =
                rhi::CombinedImageSamplerBinding{
                    .texture = emissiveTexture.texture,
                    .sampler = emissiveTexture.sampler,
                },
        },
    }};

    auto updateResult = device_->UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        device_->FreeBindGroup(entry.bindGroup);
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
    auto validation = render_assets::material::ValidateForwardStandardPBRMaterial(material);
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

auto GpuMaterialCache::CreateExplicitMaterialEntry(std::string_view policyKey,
                                                   const resource::MaterialResource& material,
                                                   const GpuTextureEntry& albedoTexture,
                                                   const GpuTextureEntry& normalTexture,
                                                   const GpuTextureEntry& metallicRoughnessTexture,
                                                   const GpuTextureEntry& emissiveTexture)
    -> Result<std::reference_wrapper<const GpuMaterialEntry>> {

    if (policyKey.empty()) {
        return Result<std::reference_wrapper<const GpuMaterialEntry>>::Err(
            ErrorCode::InvalidData,
            "GpuMaterialCache: explicit material policy key must not be empty");
    }
    const std::string key{policyKey};
    auto existing = explicitEntries_.find(key);
    if (existing != explicitEntries_.end()) {
        return Result<std::reference_wrapper<const GpuMaterialEntry>>::Ok(
            std::cref(existing->second));
    }

    auto validation = render_assets::material::ValidateForwardStandardPBRMaterial(material);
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

    auto [emplacedIt, emplaced] = explicitEntries_.emplace(key, std::move(entryResult).Unwrap());
    (void)emplaced;
    return Result<std::reference_wrapper<const GpuMaterialEntry>>::Ok(
        std::cref(emplacedIt->second));
}

void GpuMaterialCache::DestroyAll() noexcept {
    if (!device_)
        return;

    // Destroy cached entries.
    for (auto& [handle, entry] : cache_) {
        if (entry.bindGroup.IsValid()) {
            device_->FreeBindGroup(entry.bindGroup);
        }
        if (entry.materialUBO.IsValid()) {
            device_->DestroyBuffer(entry.materialUBO);
        }
    }
    cache_.clear();
    residentCount_ = 0;
    residentBytes_ = 0;

    for (auto& [key, entry] : explicitEntries_) {
        if (entry.bindGroup.IsValid()) {
            device_->FreeBindGroup(entry.bindGroup);
        }
        if (entry.materialUBO.IsValid()) {
            device_->DestroyBuffer(entry.materialUBO);
        }
    }
    explicitEntries_.clear();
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
