#include "engine/rendering/render_residency/render_residency_internal.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace duct::render_residency {

using detail::AlignUniformBindingRange;
using detail::AttachCleanupFailure;
using detail::CombineHash;
using detail::RetireOrFatal;
using gpu_runtime::BindlessResourceKind;
using gpu_runtime::BindlessSlotHandle;
using gpu_runtime::MaterialRowHandle;

namespace {

constexpr std::size_t kMaterialUniformBytes = 224;

struct MaterialUniforms {
    math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    math::float4 emissiveAndNormalScale{0.0f, 0.0f, 0.0f, 1.0f};
    math::float4 metallicRoughnessPadding{0.0f, 0.5f, 0.0f, 0.0f};
    math::float4 alphaParams{0.5f, 0.0f, 0.0f, 0.0f};
    std::array<math::float4, 10> uvRows{};
};
static_assert(sizeof(MaterialUniforms) == kMaterialUniformBytes);
static_assert(alignof(MaterialUniforms) == 16);

struct alignas(16) GpuMaterial {
    MaterialUniforms uniforms;
    std::array<std::uint32_t, 4> textures0123;
    std::array<std::uint32_t, 4> texture4Samplers012;
    std::array<std::uint32_t, 4> samplers34Padding;
};
static_assert(offsetof(MaterialUniforms, baseColorFactor) == 0);
static_assert(offsetof(MaterialUniforms, emissiveAndNormalScale) == 16);
static_assert(offsetof(MaterialUniforms, metallicRoughnessPadding) == 32);
static_assert(offsetof(MaterialUniforms, alphaParams) == 48);
static_assert(offsetof(MaterialUniforms, uvRows) == 64);
static_assert(offsetof(GpuMaterial, uniforms) == 0);
static_assert(offsetof(GpuMaterial, textures0123) == 224);
static_assert(offsetof(GpuMaterial, texture4Samplers012) == 240);
static_assert(offsetof(GpuMaterial, samplers34Padding) == 256);
static_assert(sizeof(GpuMaterial) == 272);

auto PackMaterialUniforms(const resource::MaterialResource& material, rhi::Format normalFormat)
    -> MaterialUniforms {
    MaterialUniforms uniforms{
        .baseColorFactor = material.GetBaseColorFactor(),
        .emissiveAndNormalScale = {material.GetEmissiveFactor().x, material.GetEmissiveFactor().y,
                                   material.GetEmissiveFactor().z, material.GetNormalScale()},
        .metallicRoughnessPadding = {material.GetMetallicFactor(), material.GetRoughnessFactor(),
                                     material.GetOcclusionStrength(),
                                     normalFormat == rhi::Format::BC5_UNorm ? 1.F : 0.F},
        .alphaParams = {material.GetAlphaCutoff(), static_cast<float>(material.GetAlphaMode()),
                        material.IsDoubleSided() ? 1.0F : 0.0F, 0.0F},
    };
    for (const auto& entry : material.TextureRefs()) {
        const auto& transform = entry.binding->sampling.transform;
        const float cosine = std::cos(transform.rotation);
        const float sine = std::sin(transform.rotation);
        const auto row = static_cast<std::size_t>(entry.slot) * 2;
        uniforms.uvRows[row] = {cosine * transform.scale.x, -sine * transform.scale.y,
                                transform.offset.x,
                                entry.binding->sampling.texCoord == 1 ? 1.0F : 0.0F};
        uniforms.uvRows[row + 1] = {sine * transform.scale.x, cosine * transform.scale.y,
                                    transform.offset.y, 0};
    }
    return uniforms;
}

auto IndexedTextureKey(TextureHandle handle) noexcept -> std::uint64_t {
    return (std::uint64_t{handle.generation} << 32U) | handle.index;
}

auto WithMaterialBias(rhi::SamplerDesc desc, float bias) -> rhi::SamplerDesc {
    desc.mipLodBias = desc.maxLod > 1.F ? bias : 0.F;
    return desc;
}

[[nodiscard]] auto ValidateStandardPBRTextureBindings(const TextureRecord& albedoTexture,
                                                      const TextureRecord& normalTexture,
                                                      const TextureRecord& metallicRoughnessTexture,
                                                      const TextureRecord& emissiveTexture,
                                                      const TextureRecord& occlusionTexture)
    -> Result<void> {
    struct SlotBinding {
        const TextureRecord* record = nullptr;
        resource::MaterialTextureSlot slot = resource::MaterialTextureSlot::BaseColor;
        const char* name = nullptr;
    };
    const SlotBinding bindings[] = {
        {&albedoTexture, resource::MaterialTextureSlot::BaseColor, "albedo"},
        {&normalTexture, resource::MaterialTextureSlot::Normal, "normal"},
        {&metallicRoughnessTexture, resource::MaterialTextureSlot::MetallicRoughness,
         "metallic-roughness"},
        {&emissiveTexture, resource::MaterialTextureSlot::Emissive, "emissive"},
        {&occlusionTexture, resource::MaterialTextureSlot::Occlusion, "occlusion"},
    };
    for (const auto& binding : bindings) {
        if (!binding.record->texture.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string("RenderResidency: StandardPBR ") + binding.name +
                                         " GPU texture handle must be valid",
                                     duct::ErrorSubsystem::Rendering);
        }
        auto expectedColorSpace =
            render_assets::material::ExpectedStandardPBRTextureColorSpace(binding.slot);
        if (expectedColorSpace.IsErr()) {
            return Result<void>::Err(std::move(expectedColorSpace).TakeError());
        }
        if (binding.record->colorSpace != expectedColorSpace.Unwrap()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string("RenderResidency: StandardPBR ") + binding.name +
                                         " GPU color space does not match the material layout",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    return Result<void>::Ok();
}

auto UsesMaterialMips(resource::TextureMinFilter filter) noexcept -> bool {
    return filter != resource::TextureMinFilter::Nearest &&
           filter != resource::TextureMinFilter::Linear;
}

auto MaterialSampler(const resource::TextureSampler& settings, std::uint32_t mipLevels,
                     float maxAnisotropy, float mipLodBias) -> rhi::SamplerDesc {
    const auto wrap = [](resource::TextureWrap mode) {
        switch (mode) {
        case resource::TextureWrap::Repeat:
            return rhi::AddressMode::Repeat;
        case resource::TextureWrap::Clamp:
            return rhi::AddressMode::ClampToEdge;
        case resource::TextureWrap::Mirror:
            return rhi::AddressMode::MirroredRepeat;
        }
        Fatal("RenderResidency", "Unknown material texture wrap mode");
    };
    const auto minFilter = settings.minFilter;
    const bool useMip = UsesMaterialMips(minFilter);
    const bool linearMip = minFilter == resource::TextureMinFilter::NearestMipmapLinear ||
                           minFilter == resource::TextureMinFilter::LinearMipmapLinear;
    const bool nearest = minFilter == resource::TextureMinFilter::Nearest ||
                         minFilter == resource::TextureMinFilter::NearestMipmapNearest ||
                         minFilter == resource::TextureMinFilter::NearestMipmapLinear;
    rhi::SamplerDesc desc;
    desc.minFilter = nearest ? rhi::FilterMode::Nearest : rhi::FilterMode::Linear;
    desc.magFilter = settings.magFilter == resource::TextureFilter::Nearest
                         ? rhi::FilterMode::Nearest
                         : rhi::FilterMode::Linear;
    desc.mipFilter = linearMip ? rhi::FilterMode::Linear : rhi::FilterMode::Nearest;
    desc.addressU = wrap(settings.wrapU);
    desc.addressV = wrap(settings.wrapV);
    desc.maxLod = useMip ? static_cast<float>(mipLevels) : 0.0F;
    desc.mipLodBias = useMip && mipLevels > 1 ? mipLodBias : 0.F;
    desc.maxAnisotropy = linearMip && desc.minFilter == rhi::FilterMode::Linear &&
                                 desc.magFilter == rhi::FilterMode::Linear
                             ? (std::min)(16.0F, maxAnisotropy)
                             : 1.0F;
    desc.debugName = "material_texture_sampler";
    return desc;
}

} // namespace

auto Manager::MaterialKeyHash::operator()(const MaterialKey& key) const noexcept -> std::size_t {
    std::size_t hash = resource::Handle<resource::MaterialResource>::Hash{}(key.material);
    hash = CombineHash(hash, (static_cast<std::size_t>(key.albedoTexture.generation) << 32U) |
                                 key.albedoTexture.index);
    hash = CombineHash(hash, (static_cast<std::size_t>(key.normalTexture.generation) << 32U) |
                                 key.normalTexture.index);
    hash = CombineHash(hash,
                       (static_cast<std::size_t>(key.metallicRoughnessTexture.generation) << 32U) |
                           key.metallicRoughnessTexture.index);
    hash = CombineHash(hash, (static_cast<std::size_t>(key.emissiveTexture.generation) << 32U) |
                                 key.emissiveTexture.index);
    hash = CombineHash(hash, (static_cast<std::size_t>(key.occlusionTexture.generation) << 32U) |
                                 key.occlusionTexture.index);
    return CombineHash(hash, std::hash<float>{}(key.mipLodBias));
}

auto Manager::CreateMaterialRecord(const resource::MaterialResource& material,
                                   const TextureRecord& albedoTexture,
                                   const TextureRecord& normalTexture,
                                   const TextureRecord& metallicRoughnessTexture,
                                   const TextureRecord& emissiveTexture,
                                   const TextureRecord& occlusionTexture, float mipLodBias)
    -> Result<MaterialRecord> {
    MaterialRecord record;
    record.state = State::Resident;
    record.albedoTexture = albedoTexture.handle;
    record.normalTexture = normalTexture.handle;
    record.metallicRoughnessTexture = metallicRoughnessTexture.handle;
    record.emissiveTexture = emissiveTexture.handle;
    record.occlusionTexture = occlusionTexture.handle;
    record.baseColorFactor = material.GetBaseColorFactor();
    record.emissiveFactor = material.GetEmissiveFactor();
    record.normalScale = material.GetNormalScale();
    record.metallicFactor = material.GetMetallicFactor();
    record.roughnessFactor = material.GetRoughnessFactor();
    record.alphaMode = material.GetAlphaMode();
    record.alphaCutoff = material.GetAlphaCutoff();
    record.doubleSided = material.IsDoubleSided();
    const std::uint64_t materialUniformRange =
        AlignUniformBindingRange(*gpuRuntime_, sizeof(MaterialUniforms));
    record.residentByteSize = static_cast<std::size_t>(materialUniformRange);

    const auto uniforms = PackMaterialUniforms(material, normalTexture.format);

    rhi::BufferDesc uboDesc{};
    uboDesc.size = materialUniformRange;
    uboDesc.usage = rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = "render_residency_material_ubo";
    auto uboResult = gpuRuntime_->CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return Result<MaterialRecord>::Err(std::move(uboResult).TakeError());
    }
    record.materialUBO = std::move(uboResult).Unwrap();

    gpu_runtime::BufferUploadRequest upload;
    upload.dst = record.materialUBO;
    upload.data = std::as_bytes(std::span{&uniforms, 1});
    auto uploadResult = gpuRuntime_->UploadBuffer(upload);
    if (uploadResult.IsErr()) {
        auto retireResult = gpu_runtime::RetireAfterCompletedWork(
            *gpuRuntime_, record.materialUBO, "render_residency_material_error");
        return Result<MaterialRecord>::Err(AttachCleanupFailure(std::move(uploadResult).TakeError(),
                                                                std::move(retireResult),
                                                                "render_residency_material_error"));
    }
    auto consumeResult = gpuRuntime_->ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        auto retireResult = gpu_runtime::RetireAfterCompletedWork(
            *gpuRuntime_, record.materialUBO, "render_residency_material_error");
        return Result<MaterialRecord>::Err(
            AttachCleanupFailure(std::move(consumeResult).TakeError(), std::move(retireResult),
                                 "render_residency_material_error"));
    }

    auto bindGroupResult = gpuRuntime_->AllocateBindGroup(gpu_runtime::BindGroupDesc{
        .layout = materialBindGroupLayout_,
        .scope = gpu_runtime::DescriptorScope::Global,
        .kind = gpu_runtime::DescriptorKind::SampledTexture,
        .debugName = "render_residency_material_bind_group",
    });
    if (bindGroupResult.IsErr()) {
        auto retireResult = gpu_runtime::RetireAfterCompletedWork(
            *gpuRuntime_, record.materialUBO, "render_residency_material_error");
        return Result<MaterialRecord>::Err(
            AttachCleanupFailure(std::move(bindGroupResult).TakeError(), std::move(retireResult),
                                 "render_residency_material_error"));
    }
    record.bindGroup = std::move(bindGroupResult).Unwrap();
    const auto fail = [&](Error error) -> Result<MaterialRecord> {
        error = AttachCleanupFailure(
            std::move(error),
            gpu_runtime::RetireAfterCompletedWork(*gpuRuntime_, record.bindGroup,
                                                  "render_residency_material_bind_group_error"),
            "render_residency_material_bind_group_error");
        error = AttachCleanupFailure(
            std::move(error),
            gpu_runtime::RetireAfterCompletedWork(*gpuRuntime_, record.materialUBO,
                                                  "render_residency_material_error"),
            "render_residency_material_error");
        for (const auto sampler : record.samplers) {
            if (sampler.IsValid()) {
                error = AttachCleanupFailure(
                    std::move(error),
                    gpu_runtime::RetireAfterCompletedWork(
                        *gpuRuntime_, sampler, "render_residency_material_sampler_error"),
                    "render_residency_material_sampler_error");
            }
        }
        return Result<MaterialRecord>::Err(std::move(error));
    };

    const std::array textures{&albedoTexture, &normalTexture, &metallicRoughnessTexture,
                              &emissiveTexture, &occlusionTexture};
    for (const auto& entry : material.TextureRefs()) {
        const auto slot = static_cast<std::size_t>(entry.slot);
        const auto desc = MaterialSampler(
            entry.binding->sampling.sampler, textures[slot]->mipLevels,
            gpuRuntime_->GetDevice().GetFeatureProfile().limits.maxSamplerAnisotropy, mipLodBias);
        auto sampler = gpuRuntime_->AcquireSampler(desc);
        if (sampler.IsErr()) {
            return fail(std::move(sampler).TakeError());
        }
        record.samplers[slot] = sampler.Unwrap();
    }

    std::array<rhi::BindGroupWrite, 6> writes{{
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 0,
            .type = rhi::BindingType::UniformBuffer,
            .buffer =
                rhi::BufferBinding{
                    .buffer = record.materialUBO,
                    .offset = 0,
                    .range = materialUniformRange,
                },
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 1,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = albedoTexture.texture,
                                                      .sampler = record.samplers[0]},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 2,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = normalTexture.texture,
                                                      .sampler = record.samplers[1]},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 3,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = metallicRoughnessTexture.texture,
                                                      .sampler = record.samplers[2]},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 4,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = emissiveTexture.texture,
                                                      .sampler = record.samplers[3]},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 5,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = occlusionTexture.texture,
                                                      .sampler = record.samplers[4]},
        },
    }};
    auto updateResult = gpuRuntime_->UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        return fail(std::move(updateResult).TakeError());
    }
    return Result<MaterialRecord>::Ok(std::move(record));
}

auto Manager::SetMaterialTextureMipLodBias(float bias) -> Result<void> {
    if (!DeviceAvailable())
        return Result<void>::Err(ErrorCode::DeviceLost, "Material residency has no active device",
                                 ErrorSubsystem::Rendering);
    auto& device = gpuRuntime_->GetDevice();
    const float limit = device.GetFeatureProfile().limits.maxSamplerLodBias;
    const float next = std::clamp(bias, -limit, limit);
    if (std::abs(next - materialMipLodBias_) <= 1e-4F)
        return Result<void>::Ok();
    rhi::GpuRetirementToken token{.progress = device.GetLastSubmittedGpuProgress()};
    bool released = false;
    for (auto it = materials_.begin(); it != materials_.end();) {
        if (it->first.mipLodBias == 0.F) {
            ++it;
            continue;
        }
        if (!token.IsValid()) {
            DUCT_TRY_ASSIGN(token, device.IssueCompletedRetirementToken(
                                       rhi::GpuQueueClass::Graphics, "material_mip_bias"));
        }
        DUCT_TRY(RetireMaterialRecord(it->second, token));
        it = materials_.erase(it);
        released = true;
    }
    if (released)
        RecomputeMetrics();
    DUCT_TRY(RefreshIndexedSamplerBias(next));
    materialMipLodBias_ = next;
    return Result<void>::Ok();
}

auto Manager::AcquireIndexedSampler(rhi::SamplerDesc baseDesc) -> Result<BindlessSlotHandle> {
    auto& gpu = *gpuRuntime_;
    DUCT_TRY_ASSIGN(const auto base, gpu.AcquireSampler(baseDesc));
    const auto existing = std::ranges::find(indexedSamplers_, base, &IndexedSampler::base);
    if (existing != indexedSamplers_.end()) {
        RetireOrFatal(gpu, base, "indexed_sampler_shared_reference");
        ++existing->references;
        return Result<BindlessSlotHandle>::Ok(existing->slot);
    }
    IndexedSampler pending{.baseDesc = std::move(baseDesc), .base = base, .references = 1};
    auto initialize = [&]() -> Result<void> {
        DUCT_TRY_ASSIGN(pending.biased, gpu.AcquireSampler(WithMaterialBias(pending.baseDesc,
                                                                            materialMipLodBias_)));
        DUCT_TRY_ASSIGN(pending.slot,
                        gpu.AllocateBindlessSlot({.kind = BindlessResourceKind::Sampler,
                                                  .debugName = "material_sampler_pair"}));
        return gpu.UpdateSamplerPair(pending.slot, pending.base, pending.biased);
    }();
    if (initialize.IsErr()) {
        if (pending.slot.IsValid()) {
            auto cleanup = gpu.FreeBindlessSlot(pending.slot, {});
            if (cleanup.IsErr())
                return Result<BindlessSlotHandle>::Err(AttachCleanupFailure(
                    std::move(initialize).TakeError(), std::move(cleanup), "indexed_sampler_pair"));
        }
        RetireOrFatal(gpu, pending.biased, "indexed_sampler_error");
        RetireOrFatal(gpu, pending.base, "indexed_sampler_error");
        return Result<BindlessSlotHandle>::Err(std::move(initialize).TakeError());
    }
    const auto slot = pending.slot;
    indexedSamplers_.push_back(std::move(pending));
    return Result<BindlessSlotHandle>::Ok(slot);
}

auto Manager::RefreshIndexedSamplerBias(float bias) -> Result<void> {
    auto& gpu = *gpuRuntime_;
    struct SamplerChange {
        IndexedSampler* sampler;
        rhi::SamplerHandle next;
    };
    std::vector<SamplerChange> changes;
    const auto discard = [&](Error error) -> Result<void> {
        AbandonGenerationIfDeviceLost();
        if (!deviceLost_)
            for (const auto& [sampler, next] : changes) {
                (void)sampler;
                error = AttachCleanupFailure(
                    std::move(error),
                    gpu_runtime::RetireAfterCompletedWork(gpu, next, "indexed_sampler_bias_error"),
                    "indexed_sampler_bias_error");
            }
        return Result<void>::Err(std::move(error));
    };
    for (auto& sampler : indexedSamplers_) {
        if (sampler.baseDesc.maxLod <= 1.F)
            continue;
        auto next = gpu.AcquireSampler(WithMaterialBias(sampler.baseDesc, bias));
        if (next.IsErr())
            return discard(std::move(next).TakeError());
        changes.push_back({&sampler, next.Unwrap()});
    }
    auto change = changes.begin();
    for (; change != changes.end(); ++change) {
        const auto& [sampler, next] = *change;
        auto updated = gpu.UpdateSamplerPair(sampler->slot, sampler->base, next);
        if (updated.IsErr()) {
            auto error = std::move(updated).TakeError();
            for (auto restored = changes.begin(); restored != change; ++restored) {
                const auto& previous = *restored->sampler;
                error = AttachCleanupFailure(
                    std::move(error),
                    gpu.UpdateSamplerPair(previous.slot, previous.base, previous.biased),
                    "indexed_sampler_bias_rollback");
            }
            return discard(std::move(error));
        }
    }
    for (const auto& [sampler, next] : changes) {
        RetireOrFatal(gpu, sampler->biased, "indexed_sampler_bias_retire");
        sampler->biased = next;
    }
    return Result<void>::Ok();
}

auto Manager::EnsureIndexedMaterial(const MaterialKey& key,
                                    const resource::MaterialResource& material,
                                    const std::array<const TextureRecord*, 5>& textures,
                                    UploadTransaction* transaction) -> Result<MaterialRowHandle> {
    if (const auto cached = indexedMaterials_.find(key); cached != indexedMaterials_.end()) {
        cached->second.lastUseFrame = frameIndex_;
        return Result<MaterialRowHandle>::Ok(cached->second.row);
    }
    auto& gpu = *gpuRuntime_;
    IndexedMaterialRecord entry{.state = transaction ? State::Uploading : State::Resident,
                                .lastUseFrame = frameIndex_};
    auto initialize = [&]() -> Result<void> {
        std::array<BindlessSlotHandle, 10> dependencies{};
        for (const auto& ref : material.TextureRefs()) {
            const auto i = static_cast<std::size_t>(ref.slot);
            const auto& texture = *textures[i];
            const auto textureKey = IndexedTextureKey(texture.handle);
            auto slot = indexedTextures_.find(textureKey);
            if (slot == indexedTextures_.end()) {
                DUCT_TRY_ASSIGN(const auto fresh, gpu.AllocateBindlessSlot(
                                                      {.kind = BindlessResourceKind::SampledTexture,
                                                       .debugName = "material_texture"}));
                auto written = gpu.UpdateBindlessSlot(fresh, {texture.texture});
                if (written.IsErr())
                    return Result<void>::Err(AttachCleanupFailure(std::move(written).TakeError(),
                                                                  gpu.FreeBindlessSlot(fresh, {}),
                                                                  "indexed_material_texture"));
                slot = indexedTextures_.emplace(textureKey, fresh).first;
            }
            dependencies[i] = slot->second;
            DUCT_TRY_ASSIGN(
                entry.samplers[i],
                AcquireIndexedSampler(MaterialSampler(
                    ref.binding->sampling.sampler, texture.mipLevels,
                    gpu.GetDevice().GetFeatureProfile().limits.maxSamplerAnisotropy, 0.F)));
            dependencies[5 + i] = entry.samplers[i];
        }
        DUCT_TRY_ASSIGN(entry.row, gpu.AllocateIndexedRow());
        const GpuMaterial row{
            .uniforms = PackMaterialUniforms(material, textures[1]->format),
            .textures0123 = {dependencies[0].index, dependencies[1].index, dependencies[2].index,
                             dependencies[3].index},
            .texture4Samplers012 = {dependencies[4].index, entry.samplers[0].index,
                                    entry.samplers[1].index, entry.samplers[2].index},
            .samplers34Padding = {entry.samplers[3].index, entry.samplers[4].index, 0, 0},
        };
        return gpu.WriteIndexedRow(entry.row, std::as_bytes(std::span{&row, 1}), dependencies);
    }();
    if (initialize.IsErr()) {
        DestroyIndexedMaterial(entry);
        return Result<MaterialRowHandle>::Err(std::move(initialize).TakeError());
    }
    const auto row = entry.row;
    indexedMaterials_.emplace(key, std::move(entry));
    if (transaction)
        RegisterTransactionEntryActions(*transaction, indexedMaterials_, key,
                                        &Manager::DestroyIndexedMaterial);
    return Result<MaterialRowHandle>::Ok(row);
}

void Manager::DestroyIndexedMaterial(IndexedMaterialRecord& record) noexcept {
    AbandonGenerationIfDeviceLost();
    if (deviceLost_)
        return;
    auto& gpu = *gpuRuntime_;
    if (record.row.IsValid()) {
        auto result = gpu.FreeIndexedRow(record.row);
        if (result.IsErr())
            Fatal("RenderResidency", std::move(result).TakeError());
    }
    for (auto slot : record.samplers) {
        if (!slot.IsValid())
            continue;
        auto sampler = std::ranges::find(indexedSamplers_, slot, &IndexedSampler::slot);
        if (--sampler->references != 0)
            continue;
        auto result = gpu.FreeBindlessSlot(slot, {});
        if (result.IsErr())
            Fatal("RenderResidency", std::move(result).TakeError());
        RetireOrFatal(gpu, sampler->biased, "indexed_sampler_bias_retire");
        RetireOrFatal(gpu, sampler->base, "indexed_sampler_base_retire");
        indexedSamplers_.erase(sampler);
    }
    record = {};
}

void Manager::ReleaseIndexedTexture(TextureHandle handle) noexcept {
    const auto entry = indexedTextures_.find(IndexedTextureKey(handle));
    if (entry == indexedTextures_.end())
        return;
    auto result = gpuRuntime_->FreeBindlessSlot(entry->second, {});
    if (result.IsErr())
        Fatal("RenderResidency", std::move(result).TakeError());
    indexedTextures_.erase(entry);
}

auto Manager::GetOrUploadMaterial(
    resource::Handle<resource::MaterialResource> handle, const resource::MaterialResource& material,
    const TextureRecord& albedoTexture, const TextureRecord& normalTexture,
    const TextureRecord& metallicRoughnessTexture, const TextureRecord& emissiveTexture,
    const TextureRecord& occlusionTexture, UploadTransaction* transaction, bool useMipBias)
    -> Result<std::reference_wrapper<const MaterialRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for material residency",
            duct::ErrorSubsystem::Rendering);
    }
    auto transactionValidation = ValidateUploadTransaction(transaction);
    if (transactionValidation.IsErr()) {
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(transactionValidation).TakeError());
    }

    auto layoutValidation = ValidateStandardPBRTextureBindings(
        albedoTexture, normalTexture, metallicRoughnessTexture, emissiveTexture, occlusionTexture);
    if (layoutValidation.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(layoutValidation).TakeError());
    }

    float bias = 0.F;
    if (useMipBias && materialMipLodBias_ != 0.F) {
        const std::array textures{&albedoTexture, &normalTexture, &metallicRoughnessTexture,
                                  &emissiveTexture, &occlusionTexture};
        if (std::ranges::any_of(material.TextureRefs(), [&](const auto& entry) {
                return textures[static_cast<std::size_t>(entry.slot)]->mipLevels > 1 &&
                       UsesMaterialMips(entry.binding->sampling.sampler.minFilter);
            })) {
            bias = materialMipLodBias_;
        }
    }
    MaterialKey key{.material = handle,
                    .albedoTexture = albedoTexture.handle,
                    .normalTexture = normalTexture.handle,
                    .metallicRoughnessTexture = metallicRoughnessTexture.handle,
                    .emissiveTexture = emissiveTexture.handle,
                    .occlusionTexture = occlusionTexture.handle,
                    .mipLodBias = bias};
    MaterialRowHandle indexedRow;
    if (material.GetAlphaMode() == resource::MaterialAlphaMode::Mask &&
        gpuRuntime_->IndexedSelectorBuffer().IsValid()) {
        auto indexedKey = key;
        indexedKey.mipLodBias = 0.F;
        DUCT_TRY_ASSIGN(indexedRow, EnsureIndexedMaterial(indexedKey, material,
                                                          {&albedoTexture, &normalTexture,
                                                           &metallicRoughnessTexture,
                                                           &emissiveTexture, &occlusionTexture},
                                                          transaction));
    }
    auto it = materials_.find(key);
    if (it != materials_.end()) {
        it->second.lastUseFrame = frameIndex_;
        it->second.indexedRow = indexedRow;
        return Result<std::reference_wrapper<const MaterialRecord>>::Ok(std::cref(it->second));
    }
    auto record =
        CreateMaterialRecord(material, albedoTexture, normalTexture, metallicRoughnessTexture,
                             emissiveTexture, occlusionTexture, key.mipLodBias);
    if (record.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(record).TakeError());
    }
    auto value = std::move(record).Unwrap();
    value.resourceHandle = handle;
    value.indexedRow = indexedRow;
    value.lastUseFrame = frameIndex_;
    if (transaction != nullptr) {
        value.state = State::Uploading;
    }
    auto [emplacedIt, emplaced] = materials_.emplace(key, std::move(value));
    (void)emplaced;
    if (transaction != nullptr) {
        RegisterTransactionEntryActions(*transaction, materials_, key,
                                        &Manager::DestroyMaterialRecord);
    }
    RecomputeMetrics();
    return Result<std::reference_wrapper<const MaterialRecord>>::Ok(std::cref(emplacedIt->second));
}

auto Manager::CreateExplicitMaterialEntry(
    std::string_view policyKey, const resource::MaterialResource& material,
    const TextureRecord& albedoTexture, const TextureRecord& normalTexture,
    const TextureRecord& metallicRoughnessTexture, const TextureRecord& emissiveTexture,
    const TextureRecord& occlusionTexture, UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const MaterialRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for explicit material residency",
            duct::ErrorSubsystem::Rendering);
    }
    auto transactionValidation = ValidateUploadTransaction(transaction);
    if (transactionValidation.IsErr()) {
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(transactionValidation).TakeError());
    }
    if (policyKey.empty()) {
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: explicit material policy key must not be empty",
            duct::ErrorSubsystem::Rendering);
    }
    auto layoutValidation = ValidateStandardPBRTextureBindings(
        albedoTexture, normalTexture, metallicRoughnessTexture, emissiveTexture, occlusionTexture);
    if (layoutValidation.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(layoutValidation).TakeError());
    }
    const std::string key{policyKey};
    auto existing = explicitMaterials_.find(key);
    if (existing != explicitMaterials_.end()) {
        existing->second.lastUseFrame = frameIndex_;
        return Result<std::reference_wrapper<const MaterialRecord>>::Ok(
            std::cref(existing->second));
    }
    auto record = CreateMaterialRecord(material, albedoTexture, normalTexture,
                                       metallicRoughnessTexture, emissiveTexture, occlusionTexture);
    if (record.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(record).TakeError());
    }
    auto value = std::move(record).Unwrap();
    value.lastUseFrame = frameIndex_;
    if (transaction != nullptr) {
        value.state = State::Uploading;
    }
    auto [emplacedIt, emplaced] = explicitMaterials_.emplace(key, std::move(value));
    (void)emplaced;
    if (transaction != nullptr) {
        RegisterTransactionEntryActions(*transaction, explicitMaterials_, key,
                                        &Manager::DestroyMaterialRecord);
    }
    RecomputeMetrics();
    return Result<std::reference_wrapper<const MaterialRecord>>::Ok(std::cref(emplacedIt->second));
}

auto Manager::RetireMaterialRecord(MaterialRecord& record, rhi::GpuRetirementToken token)
    -> Result<void> {
    if (record.bindGroup.IsValid()) {
        DUCT_TRY(gpuRuntime_->RetireBindGroup(record.bindGroup, token));
        record.bindGroup.Reset();
    }
    if (record.materialUBO.IsValid()) {
        DUCT_TRY(gpuRuntime_->RetireBuffer(record.materialUBO, token));
        record.materialUBO.Reset();
    }
    for (auto& sampler : record.samplers) {
        if (sampler.IsValid()) {
            DUCT_TRY(gpuRuntime_->ReleaseSampler(sampler, token));
            sampler.Reset();
        }
    }
    return Result<void>::Ok();
}

void Manager::DestroyMaterialRecord(MaterialRecord& record) noexcept {
    AbandonGenerationIfDeviceLost();
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        if (record.bindGroup.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.bindGroup, "render_residency_material_bind_group");
        }
        if (record.materialUBO.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.materialUBO, "render_residency_material_ubo");
        }
    }
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        for (const auto sampler : record.samplers) {
            if (sampler.IsValid()) {
                RetireOrFatal(*gpuRuntime_, sampler, "render_residency_material_sampler");
            }
        }
    }
    record = {};
}

} // namespace duct::render_residency
