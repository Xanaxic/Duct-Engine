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
    return hash;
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

auto Manager::CreateIndexedMaterialRecord(const resource::MaterialResource& material,
                                          const std::array<const TextureRecord*, 5>& textures)
    -> Result<MaterialRecord> {
    auto& gpu = *gpuRuntime_;
    MaterialRecord entry{
        .state = State::Resident,
        .lastUseFrame = frameIndex_,
        .albedoTexture = textures[0]->handle,
        .normalTexture = textures[1]->handle,
        .metallicRoughnessTexture = textures[2]->handle,
        .emissiveTexture = textures[3]->handle,
        .occlusionTexture = textures[4]->handle,
        .baseColorFactor = material.GetBaseColorFactor(),
        .emissiveFactor = material.GetEmissiveFactor(),
        .normalScale = material.GetNormalScale(),
        .metallicFactor = material.GetMetallicFactor(),
        .roughnessFactor = material.GetRoughnessFactor(),
        .alphaMode = material.GetAlphaMode(),
        .alphaCutoff = material.GetAlphaCutoff(),
        .doubleSided = material.IsDoubleSided(),
        .residentByteSize = sizeof(GpuMaterial),
    };
    auto initialize = [&]() -> Result<void> {
        std::array<BindlessSlotHandle, 10> dependencies{};
        for (const auto& ref : material.TextureRefs()) {
            const auto i = static_cast<std::size_t>(ref.slot);
            const auto& texture = *textures[i];
            entry.indexedImages[i] = texture.texture;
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
                entry.indexedSamplers[i],
                AcquireIndexedSampler(MaterialSampler(
                    ref.binding->sampling.sampler,
                    texture.sourceLayout ? texture.sourceLayout->mipCount : texture.mipLevels,
                    gpu.GetDevice().GetFeatureProfile().limits.maxSamplerAnisotropy, 0.F)));
            dependencies[5 + i] = entry.indexedSamplers[i];
        }
        DUCT_TRY_ASSIGN(entry.indexedRow, gpu.AllocateIndexedRow());
        const GpuMaterial row{
            .uniforms = PackMaterialUniforms(material, textures[1]->format),
            .textures0123 = {dependencies[0].index, dependencies[1].index, dependencies[2].index,
                             dependencies[3].index},
            .texture4Samplers012 = {dependencies[4].index, entry.indexedSamplers[0].index,
                                    entry.indexedSamplers[1].index, entry.indexedSamplers[2].index},
            .samplers34Padding = {entry.indexedSamplers[3].index, entry.indexedSamplers[4].index, 0,
                                  0},
        };
        return gpu.WriteIndexedRow(entry.indexedRow, std::as_bytes(std::span{&row, 1}),
                                   dependencies);
    }();
    if (initialize.IsErr()) {
        DestroyMaterialRecord(entry);
        return Result<MaterialRecord>::Err(std::move(initialize).TakeError());
    }
    return Result<MaterialRecord>::Ok(std::move(entry));
}

auto Manager::RetireTextureRecord(const TextureRecord& record, rhi::GpuRetirementToken token)
    -> Result<void> {
    const auto slot = indexedTextures_.find(IndexedTextureKey(record.handle));
    const auto slots = slot == indexedTextures_.end()
                           ? std::span<const gpu_runtime::BindlessSlotHandle>{}
                           : std::span<const gpu_runtime::BindlessSlotHandle>{&slot->second, 1};
    DUCT_TRY(gpuRuntime_->RetireResidency(
        {.slots = slots, .textures = std::span{&record.texture, 1}}, token));
    if (slot != indexedTextures_.end())
        indexedTextures_.erase(slot);
    return Result<void>::Ok();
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

auto Manager::UpdateIndexedTexture(TextureHandle handle, rhi::TextureHandle physical)
    -> Result<void> {
    const auto slot = indexedTextures_.find(IndexedTextureKey(handle));
    if (slot == indexedTextures_.end())
        return Result<void>::Ok();
    return gpuRuntime_->UpdateBindlessSlot(slot->second, {physical});
}

auto Manager::GetOrUploadMaterial(
    resource::Handle<resource::MaterialResource> handle, const resource::MaterialResource& material,
    const TextureRecord& albedoTexture, const TextureRecord& normalTexture,
    const TextureRecord& metallicRoughnessTexture, const TextureRecord& emissiveTexture,
    const TextureRecord& occlusionTexture, UploadTransaction* transaction)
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

    const MaterialKey key{.material = handle,
                          .albedoTexture = albedoTexture.handle,
                          .normalTexture = normalTexture.handle,
                          .metallicRoughnessTexture = metallicRoughnessTexture.handle,
                          .emissiveTexture = emissiveTexture.handle,
                          .occlusionTexture = occlusionTexture.handle};
    if (auto it = materials_.find(key); it != materials_.end()) {
        it->second.lastUseFrame = frameIndex_;
        it->second.indexedImages = {albedoTexture.texture, normalTexture.texture,
                                    metallicRoughnessTexture.texture, emissiveTexture.texture,
                                    occlusionTexture.texture};
        return Result<std::reference_wrapper<const MaterialRecord>>::Ok(std::cref(it->second));
    }
    auto record = CreateIndexedMaterialRecord(material, {&albedoTexture, &normalTexture,
                                                         &metallicRoughnessTexture,
                                                         &emissiveTexture, &occlusionTexture});
    if (record.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(record).TakeError());
    }
    auto value = std::move(record).Unwrap();
    value.resourceHandle = handle;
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
    auto record = CreateIndexedMaterialRecord(material, {&albedoTexture, &normalTexture,
                                                         &metallicRoughnessTexture,
                                                         &emissiveTexture, &occlusionTexture});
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

auto Manager::RetireMaterialRecord(const MaterialRecord& record, rhi::GpuRetirementToken token)
    -> Result<void> {
    std::array<gpu_runtime::BindlessSlotHandle, 5> slots{};
    std::array<rhi::SamplerHandle, 10> native{};
    std::size_t count = 0;
    for (const auto slot : record.indexedSamplers) {
        if (!slot.IsValid() || std::ranges::find(slots, slot) != slots.end())
            continue;
        const auto sampler = std::ranges::find(indexedSamplers_, slot, &IndexedSampler::slot);
        const auto releases =
            static_cast<std::uint32_t>(std::ranges::count(record.indexedSamplers, slot));
        if (sampler == indexedSamplers_.end() || sampler->references < releases) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Residency material references an unowned sampler slot",
                                     ErrorSubsystem::Rendering);
        }
        if (sampler->references == releases) {
            native[2 * count] = sampler->base;
            native[2 * count + 1] = sampler->biased;
            slots[count++] = slot;
        }
    }
    DUCT_TRY(gpuRuntime_->RetireResidency({.row = record.indexedRow,
                                           .slots = std::span{slots}.first(count),
                                           .samplers = std::span{native}.first(2 * count)},
                                          token));
    for (const auto slot : record.indexedSamplers) {
        if (!slot.IsValid())
            continue;
        const auto sampler = std::ranges::find(indexedSamplers_, slot, &IndexedSampler::slot);
        if (--sampler->references == 0)
            indexedSamplers_.erase(sampler);
    }
    return Result<void>::Ok();
}

void Manager::DestroyMaterialRecord(MaterialRecord& record) noexcept {
    AbandonGenerationIfDeviceLost();
    if (!deviceLost_ && gpuRuntime_) {
        auto& gpu = *gpuRuntime_;
        if (record.indexedRow.IsValid()) {
            auto freed = gpu.FreeIndexedRow(record.indexedRow);
            if (freed.IsErr())
                Fatal("RenderResidency", std::move(freed).TakeError());
        }
        for (const auto slot : record.indexedSamplers) {
            if (!slot.IsValid())
                continue;
            auto sampler = std::ranges::find(indexedSamplers_, slot, &IndexedSampler::slot);
            if (--sampler->references != 0)
                continue;
            auto freed = gpu.FreeBindlessSlot(slot, {});
            if (freed.IsErr())
                Fatal("RenderResidency", std::move(freed).TakeError());
            RetireOrFatal(gpu, sampler->biased, "indexed_sampler_bias_retire");
            RetireOrFatal(gpu, sampler->base, "indexed_sampler_base_retire");
            indexedSamplers_.erase(sampler);
        }
    }
    record = {};
}

} // namespace duct::render_residency
