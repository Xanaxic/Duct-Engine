#include "engine/rendering/pipelines/forward/forward_material_bindings.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/guid.h"
#include "engine/core/log/log.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_material_support.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <utility>

namespace duct::render_pipeline_forward {

namespace {

constexpr log::Category kLogCategory{"ForwardMaterialBindings"};

template <class Handle>
void RetireOrFatal(gpu_runtime::Runtime* gpuRuntime, Handle handle,
                   const char* debugName) noexcept {
    if (!handle.IsValid())
        return;
    DUCT_ASSERT(gpuRuntime != nullptr, "Forward bindings require a resource owner");
    if (gpuRuntime->GetDevice().IsDeviceLost())
        return;
    auto retired = gpu_runtime::RetireAfterCompletedWork(*gpuRuntime, handle, debugName);
    if (retired.IsErr())
        Fatal("ForwardMaterialBindings", retired.GetError().Message());
}

auto ResolveTexture(resource::AssetRegistry& assets, resource::Registry& resources,
                    render_residency::Manager& residency, PipelineFrameDiagnostics& diagnostics,
                    const resource::Ref<resource::TextureResource>& textureRef,
                    const render_residency::TextureRecord& fallbackEntry,
                    resource::MaterialTextureSlot slot, const char* role,
                    render_residency::UploadTransaction* upload)
    -> Result<const render_residency::TextureRecord*> {
    if (textureRef.IsNull()) {
        ++diagnostics.fallbackTextureUseCount;
        return Result<const render_residency::TextureRecord*>::Ok(&fallbackEntry);
    }

    auto textureHandleResult = scene_renderer::FindLoadedResourceRef<resource::TextureResource>(
        textureRef, assets, resources);
    if (textureHandleResult.IsErr()) {
        return duct::PropagateError(std::move(textureHandleResult).TakeError(),
                                    "Forward " + std::string(role) + " texture resolve failed");
    }
    auto textureHandle = textureHandleResult.Unwrap();

    auto textureResult = resources.Get<resource::TextureResource>(textureHandle);
    if (textureResult.IsErr()) {
        return duct::PropagateError(std::move(textureResult).TakeError(),
                                    "Forward " + std::string(role) + " texture lookup failed");
    }

    auto colorSpaceResult = render_assets::material::ExpectedStandardPBRTextureColorSpace(slot);
    if (colorSpaceResult.IsErr()) {
        return duct::PropagateError(std::move(colorSpaceResult).TakeError(),
                                    "Forward " + std::string(role) + " texture policy failed");
    }

    auto uploadResult = residency.GetOrUploadTexture(textureHandle, textureResult.Unwrap().get(),
                                                     render_residency::TexturePolicy{

                                                         .colorSpace = colorSpaceResult.Unwrap(),
                                                     },
                                                     upload);
    if (uploadResult.IsErr()) {
        return duct::PropagateError(std::move(uploadResult).TakeError(),
                                    "Forward " + std::string(role) +
                                        " texture upload failed for asset " +
                                        core::FormatGuid(textureRef.assetId));
    }
    return Result<const render_residency::TextureRecord*>::Ok(&uploadResult.Unwrap().get());
}

} // namespace

auto CreateStandardPBRFallbackTextures(render_residency::Manager& residency,
                                       render_residency::UploadTransaction* upload)
    -> Result<MaterialTextureFallbacks> {
    auto fallbackAlbedoResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::BaseColor);
    if (fallbackAlbedoResource.IsErr()) {
        return Result<MaterialTextureFallbacks>::Err(std::move(fallbackAlbedoResource).TakeError());
    }
    auto fallbackNormalResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::Normal);
    if (fallbackNormalResource.IsErr()) {
        return Result<MaterialTextureFallbacks>::Err(std::move(fallbackNormalResource).TakeError());
    }
    auto fallbackMrResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::MetallicRoughness);
    if (fallbackMrResource.IsErr()) {
        return Result<MaterialTextureFallbacks>::Err(std::move(fallbackMrResource).TakeError());
    }
    auto fallbackEmissiveResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::Emissive);
    if (fallbackEmissiveResource.IsErr()) {
        return Result<MaterialTextureFallbacks>::Err(
            std::move(fallbackEmissiveResource).TakeError());
    }

    auto fallbackAlbedoResult = residency.CreateExplicitTextureEntry(
        fallbackAlbedoResource.Unwrap(), "forward_standard_pbr_fallback_base_color",
        render_residency::TexturePolicy{
            .colorSpace = render_assets::material::ExpectedStandardPBRTextureColorSpace(
                              resource::MaterialTextureSlot::BaseColor)
                              .Unwrap()},
        upload);
    if (fallbackAlbedoResult.IsErr()) {
        return duct::PropagateError(std::move(fallbackAlbedoResult).TakeError(),
                                    "Forward albedo fallback texture failed");
    }
    auto fallbackNormalResult = residency.CreateExplicitTextureEntry(
        fallbackNormalResource.Unwrap(), "forward_standard_pbr_fallback_normal",
        render_residency::TexturePolicy{
            .colorSpace = render_assets::material::ExpectedStandardPBRTextureColorSpace(
                              resource::MaterialTextureSlot::Normal)
                              .Unwrap()},
        upload);
    if (fallbackNormalResult.IsErr()) {
        return duct::PropagateError(std::move(fallbackNormalResult).TakeError(),
                                    "Forward normal fallback texture failed");
    }
    auto fallbackMrResult = residency.CreateExplicitTextureEntry(
        fallbackMrResource.Unwrap(), "forward_standard_pbr_fallback_metallic_roughness",
        render_residency::TexturePolicy{
            .colorSpace = render_assets::material::ExpectedStandardPBRTextureColorSpace(
                              resource::MaterialTextureSlot::MetallicRoughness)
                              .Unwrap()},
        upload);
    if (fallbackMrResult.IsErr()) {
        return duct::PropagateError(std::move(fallbackMrResult).TakeError(),
                                    "Forward metallic-roughness fallback texture failed");
    }
    auto fallbackEmissiveResult = residency.CreateExplicitTextureEntry(
        fallbackEmissiveResource.Unwrap(), "forward_standard_pbr_fallback_emissive",
        render_residency::TexturePolicy{
            .colorSpace = render_assets::material::ExpectedStandardPBRTextureColorSpace(
                              resource::MaterialTextureSlot::Emissive)
                              .Unwrap()},
        upload);
    if (fallbackEmissiveResult.IsErr()) {
        return duct::PropagateError(std::move(fallbackEmissiveResult).TakeError(),
                                    "Forward emissive fallback texture failed");
    }

    return Result<MaterialTextureFallbacks>::Ok(MaterialTextureFallbacks{
        .albedo = fallbackAlbedoResult.Unwrap().get(),
        .normal = fallbackNormalResult.Unwrap().get(),
        .metallicRoughness = fallbackMrResult.Unwrap().get(),
        .emissive = fallbackEmissiveResult.Unwrap().get(),
    });
}

auto ResolveItemMaterial(resource::AssetRegistry& assets, resource::Registry& resources,
                         render_residency::Manager& residency,
                         PipelineFrameDiagnostics& diagnostics,
                         const scene_renderer::RenderItem& item,
                         const MaterialTextureFallbacks& fallbacks,
                         render_residency::UploadTransaction* upload)
    -> Result<const render_residency::MaterialRecord*> {
    if (item.resolvedMaterial.IsNull()) {
        return Result<const render_residency::MaterialRecord*>::Err(
            ErrorCode::InvalidData, "Forward RenderItem is missing resolvedMaterial",
            duct::ErrorSubsystem::Rendering);
    }

    auto materialResult = resources.Get<resource::MaterialResource>(item.resolvedMaterial);
    if (materialResult.IsErr()) {
        return duct::PropagateError(std::move(materialResult).TakeError(),
                                    "Forward material lookup failed for RenderItem");
    }
    const auto& material = materialResult.Unwrap().get();
    auto materialValidation = ValidateStandardPBRMaterial(material);
    if (materialValidation.IsErr()) {
        return duct::PropagateError(std::move(materialValidation).TakeError(),
                                    "Forward material validation failed");
    }

    auto albedo = ResolveTexture(assets, resources, residency, diagnostics,
                                 material.GetBaseColorMap(), fallbacks.albedo.get(),
                                 resource::MaterialTextureSlot::BaseColor, "albedo", upload);
    if (albedo.IsErr()) {
        return Result<const render_residency::MaterialRecord*>::Err(std::move(albedo).TakeError());
    }
    auto normal = ResolveTexture(assets, resources, residency, diagnostics, material.GetNormalMap(),
                                 fallbacks.normal.get(), resource::MaterialTextureSlot::Normal,
                                 "normal", upload);
    if (normal.IsErr()) {
        return Result<const render_residency::MaterialRecord*>::Err(std::move(normal).TakeError());
    }
    auto metallicRoughness = ResolveTexture(
        assets, resources, residency, diagnostics, material.GetMetallicRoughnessMap(),
        fallbacks.metallicRoughness.get(), resource::MaterialTextureSlot::MetallicRoughness,
        "metallic-roughness", upload);
    if (metallicRoughness.IsErr()) {
        return Result<const render_residency::MaterialRecord*>::Err(
            std::move(metallicRoughness).TakeError());
    }
    auto emissive = ResolveTexture(assets, resources, residency, diagnostics,
                                   material.GetEmissiveMap(), fallbacks.emissive.get(),
                                   resource::MaterialTextureSlot::Emissive, "emissive", upload);
    if (emissive.IsErr()) {
        return Result<const render_residency::MaterialRecord*>::Err(
            std::move(emissive).TakeError());
    }

    auto occlusion = ResolveTexture(assets, resources, residency, diagnostics,
                                    material.GetOcclusionMap(), fallbacks.metallicRoughness.get(),
                                    resource::MaterialTextureSlot::Occlusion, "occlusion", upload);
    if (occlusion.IsErr()) {
        return Result<const render_residency::MaterialRecord*>::Err(
            std::move(occlusion).TakeError());
    }

    auto uploadResult = residency.GetOrUploadMaterial(
        item.resolvedMaterial, material, *albedo.Unwrap(), *normal.Unwrap(),
        *metallicRoughness.Unwrap(), *emissive.Unwrap(), *occlusion.Unwrap(), upload);
    if (uploadResult.IsErr()) {
        return duct::PropagateError(std::move(uploadResult).TakeError(),
                                    "Forward material upload failed");
    }
    return Result<const render_residency::MaterialRecord*>::Ok(&uploadResult.Unwrap().get());
}

auto MaterialBindings::Create(rhi::Device& device, gpu_runtime::Runtime& gpuRuntime,
                              const shader::PipelineLayoutDescriptor& sceneLayout)
    -> Result<std::unique_ptr<MaterialBindings>> {
    auto bindings = std::unique_ptr<MaterialBindings>(new MaterialBindings());
    bindings->device_ = &device;
    bindings->gpuRuntime_ = &gpuRuntime;

    auto failError = [&device,
                      &bindings](Error error) -> Result<std::unique_ptr<MaterialBindings>> {
        device.WaitIdle();
        bindings.reset();
        return Result<std::unique_ptr<MaterialBindings>>::Err(std::move(error));
    };

    {
        auto groupResult = FindLayoutGroup(sceneLayout, "Frame");
        if (groupResult.IsErr()) {
            return failError(std::move(groupResult).TakeError());
        }
        auto layoutResult =
            CreateBindGroupLayout(device, *groupResult.Unwrap(), "scene_frame_layout");
        if (layoutResult.IsErr()) {
            return failError(std::move(layoutResult).TakeError());
        }
        bindings->frameBindGroupLayout_ = layoutResult.Unwrap();
    }
    {
        auto groupResult = FindLayoutGroup(sceneLayout, "Material");
        if (groupResult.IsErr()) {
            return failError(std::move(groupResult).TakeError());
        }
        auto layoutResult =
            CreateBindGroupLayout(device, *groupResult.Unwrap(), "scene_material_layout");
        if (layoutResult.IsErr()) {
            return failError(std::move(layoutResult).TakeError());
        }
        bindings->materialBindGroupLayout_ = layoutResult.Unwrap();
    }

    return Result<std::unique_ptr<MaterialBindings>>::Ok(std::move(bindings));
}

MaterialBindings::~MaterialBindings() {
    Destroy();
}

void MaterialBindings::Destroy() noexcept {
    if (device_ == nullptr) {
        return;
    }
    const bool deviceLost = device_->IsDeviceLost();
    for (auto& [id, binding] : frameBindings_) {
        RetireOrFatal(gpuRuntime_, binding.bindGroup, "scene_frame_binding_destroy");
        RetireOrFatal(gpuRuntime_, binding.ubo, "scene_frame_uniforms_destroy");
    }
    frameBindings_.clear();
    for (auto& [id, slots] : shadowBindings_) {
        for (auto& binding : slots) {
            RetireOrFatal(gpuRuntime_, binding.bindGroup, "shadow_binding_destroy");
            RetireOrFatal(gpuRuntime_, binding.ubo, "shadow_uniforms_destroy");
        }
    }
    shadowBindings_.clear();
    for (auto& [id, slots] : irradianceBindings_)
        for (auto& binding : slots) {
            RetireOrFatal(gpuRuntime_, binding.bindGroup, "irradiance_binding_destroy");
            RetireOrFatal(gpuRuntime_, binding.ubo, "irradiance_uniforms_destroy");
        }
    irradianceBindings_.clear();
    if (!deviceLost)
        device_->DestroyBindGroupLayout(irradianceLayout_);
    irradianceLayout_.Reset();
    RetireOrFatal(gpuRuntime_, shadowSampler_, "shadow_sampler_destroy");
    shadowSampler_.Reset();
    if (!deviceLost)
        device_->DestroyBindGroupLayout(shadowLayout_);
    shadowLayout_.Reset();
    if (!deviceLost) {
        if (frameBindGroupLayout_.IsValid()) {
            device_->DestroyBindGroupLayout(frameBindGroupLayout_);
            frameBindGroupLayout_.Reset();
        }
        if (materialBindGroupLayout_.IsValid()) {
            device_->DestroyBindGroupLayout(materialBindGroupLayout_);
            materialBindGroupLayout_.Reset();
        }
    } else {
        frameBindGroupLayout_.Reset();
        materialBindGroupLayout_.Reset();
    }
    device_ = nullptr;
    gpuRuntime_ = nullptr;
}

auto MaterialBindings::FrameBindGroup(const render::OutputId& outputId) const noexcept
    -> rhi::BindGroupHandle {
    const auto it = frameBindings_.find(outputId.value);
    return it != frameBindings_.end() ? it->second.bindGroup : rhi::BindGroupHandle{};
}

auto MaterialBindings::RetireView(const render::OutputId& outputId, rhi::GpuRetirementToken token)
    -> Result<void> {
    const auto shadows = shadowBindings_.find(outputId.value);
    if (shadows != shadowBindings_.end()) {
        if (!device_->IsDeviceLost()) {
            for (auto& binding : shadows->second) {
                if (binding.bindGroup.IsValid()) {
                    DUCT_TRY(gpuRuntime_->RetireBindGroup(binding.bindGroup, token));
                    binding.bindGroup.Reset();
                }
                if (binding.ubo.IsValid()) {
                    DUCT_TRY(gpuRuntime_->RetireBuffer(binding.ubo, token));
                    binding.ubo.Reset();
                }
            }
        }
        shadowBindings_.erase(shadows);
    }
    if (auto found = irradianceBindings_.find(outputId.value); found != irradianceBindings_.end()) {
        for (auto& binding : found->second) {
            if (!device_->IsDeviceLost() && binding.bindGroup.IsValid()) {
                DUCT_TRY(gpuRuntime_->RetireBindGroup(binding.bindGroup, token));
                binding.bindGroup.Reset();
            }
            if (!device_->IsDeviceLost() && binding.ubo.IsValid()) {
                DUCT_TRY(gpuRuntime_->RetireBuffer(binding.ubo, token));
                binding.ubo.Reset();
            }
        }
        irradianceBindings_.erase(found);
    }
    const auto it = frameBindings_.find(outputId.value);
    if (it == frameBindings_.end()) {
        return Result<void>::Ok();
    }
    auto& binding = it->second;
    if (!device_->IsDeviceLost()) {
        if (binding.bindGroup.IsValid()) {
            DUCT_TRY(gpuRuntime_->RetireBindGroup(binding.bindGroup, token));
            binding.bindGroup.Reset();
        }
        if (binding.ubo.IsValid()) {
            DUCT_TRY(gpuRuntime_->RetireBuffer(binding.ubo, token));
        }
    }
    frameBindings_.erase(it);
    return Result<void>::Ok();
}

auto MaterialBindings::UploadFrameUniforms(const render::OutputId& outputId,
                                           const FrameUniforms& uniforms) -> Result<void> {
    if (gpuRuntime_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Forward frame uniforms are not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto found = frameBindings_.find(outputId.value);
    if (found == frameBindings_.end()) {
        FrameBinding binding;
        auto rollback = [&](Error error) -> Result<void> {
            if (binding.bindGroup.IsValid()) {
                auto retired = gpu_runtime::RetireAfterCompletedWork(
                    *gpuRuntime_, binding.bindGroup, "forward_frame_binding_rollback");
                if (retired.IsErr()) {
                    error = std::move(error).WithRelated(std::move(retired).TakeError());
                }
            }
            auto retired = gpu_runtime::RetireAfterCompletedWork(*gpuRuntime_, binding.ubo,
                                                                 "forward_frame_uniform_rollback");
            if (retired.IsErr()) {
                error = std::move(error).WithRelated(std::move(retired).TakeError());
            }
            return Result<void>::Err(std::move(error));
        };
        const std::uint64_t frameUniformRange =
            AlignUniformBindingRange(*device_, sizeof(FrameUniforms));

        rhi::BufferDesc uboDesc;
        uboDesc.size = frameUniformRange;
        uboDesc.usage = rhi::BufferUsage::Uniform;
        uboDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
        uboDesc.debugName = "scene_renderer_frame_ubo";
        auto uboResult = gpuRuntime_->CreateBuffer(uboDesc);
        if (uboResult.IsErr()) {
            return duct::PropagateError(std::move(uboResult).TakeError());
        }
        binding.ubo = uboResult.Unwrap();

        auto bindGroupResult = gpuRuntime_->AllocateBindGroup(gpu_runtime::BindGroupDesc{
            .layout = frameBindGroupLayout_,
            .scope = gpu_runtime::DescriptorScope::Global,
            .kind = gpu_runtime::DescriptorKind::UniformBuffer,
            .debugName = "scene_renderer_frame_bind_group",
        });
        if (bindGroupResult.IsErr()) {
            return rollback(std::move(bindGroupResult).TakeError());
        }
        binding.bindGroup = bindGroupResult.Unwrap();

        std::array<rhi::BindGroupWrite, 1> writes{{
            rhi::BindGroupWrite{
                .bindGroup = binding.bindGroup,
                .binding = 0,
                .type = rhi::BindingType::UniformBuffer,
                .buffer =
                    rhi::BufferBinding{
                        .buffer = binding.ubo,
                        .offset = 0,
                        .range = frameUniformRange,
                    },
            },
        }};
        auto updateResult = gpuRuntime_->UpdateBindGroup(writes);
        if (updateResult.IsErr()) {
            return rollback(std::move(updateResult).TakeError());
        }
        found = frameBindings_.emplace(outputId.value, binding).first;
    }
    const auto& binding = found->second;
    const auto bytes = std::as_bytes(std::span{&uniforms, 1});
    return gpuRuntime_
        ->UploadBuffer(gpu_runtime::BufferUploadRequest{
            .dst = binding.ubo,
            .dstOffset = 0,
            .data = bytes,
            .debugName = "forward_frame_ubo",
        })
        .AndThen([&](auto token) { return gpuRuntime_->ConsumeUpload(token); });
}

auto MaterialBindings::EnsureShadowLayout(const shader::PipelineLayoutDescriptor& layout)
    -> Result<void> {
    if (shadowLayout_.IsValid())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto group, FindLayoutGroup(layout, "Shadow"));
    rhi::SamplerDesc sampler;
    sampler.minFilter = rhi::FilterMode::Linear;
    sampler.magFilter = rhi::FilterMode::Linear;
    sampler.addressU = sampler.addressV = sampler.addressW = rhi::AddressMode::ClampToEdge;
    sampler.enableCompare = true;
    sampler.compareOp = rhi::CompareOp::LessOrEqual;
    sampler.debugName = "shadow_compare";
    DUCT_TRY_ASSIGN(shadowSampler_, gpuRuntime_->AcquireSampler(sampler));
    DUCT_TRY_ASSIGN(shadowLayout_, CreateBindGroupLayout(*device_, *group, "shadow_layout"));
    return Result<void>::Ok();
}

auto MaterialBindings::UploadShadowUniforms(const render::OutputId& outputId,
                                            rhi::FrameResourceContext frameResource,
                                            const ShadowUniforms& uniforms,
                                            std::span<const rhi::TextureHandle, 4> textures)
    -> Result<rhi::BindGroupHandle> {
    DUCT_ASSERT(frameResource.frameSlot < frameResource.framesInFlight,
                "Invalid acquired frame slot");
    auto& slots = shadowBindings_[outputId.value];
    if (slots.size() < frameResource.framesInFlight)
        slots.resize(frameResource.framesInFlight);
    auto& binding = slots[frameResource.frameSlot];
    const auto range = AlignUniformBindingRange(*device_, sizeof(ShadowUniforms));
    if (!binding.ubo.IsValid()) {
        DUCT_TRY_ASSIGN(binding.ubo,
                        gpuRuntime_->CreateBuffer({.size = range,
                                                   .usage = rhi::BufferUsage::Uniform,
                                                   .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                   .debugName = "shadow_uniforms"}));
    }
    if (!binding.bindGroup.IsValid()) {
        DUCT_TRY_ASSIGN(binding.bindGroup, gpuRuntime_->AllocateBindGroup(
                                               {.layout = shadowLayout_,
                                                .scope = gpu_runtime::DescriptorScope::Global,
                                                .kind = gpu_runtime::DescriptorKind::SampledTexture,
                                                .debugName = "shadow_binding"}));
    }
    // Physicalization follows acquisition of this retired frame slot. Its descriptors may now
    // change.
    std::array<rhi::BindGroupWrite, 5> writes{};
    writes[0] = {.bindGroup = binding.bindGroup,
                 .binding = 0,
                 .type = rhi::BindingType::UniformBuffer,
                 .buffer = {.buffer = binding.ubo, .offset = 0, .range = range}};
    for (std::uint32_t i = 0; i < 4; ++i) {
        writes[i + 1] = {.bindGroup = binding.bindGroup,
                         .binding = 1,
                         .arrayElement = i,
                         .type = rhi::BindingType::CombinedImageSampler,
                         .image = {.texture = textures[i], .sampler = shadowSampler_}};
    }
    DUCT_TRY(gpuRuntime_->UpdateBindGroup(writes));
    DUCT_TRY_ASSIGN(auto uploaded,
                    gpuRuntime_->UploadBuffer({.dst = binding.ubo,
                                               .dstOffset = 0,
                                               .data = std::as_bytes(std::span{&uniforms, 1}),
                                               .debugName = "shadow_uniforms"}));
    DUCT_TRY(gpuRuntime_->ConsumeUpload(uploaded));
    return Result<rhi::BindGroupHandle>::Ok(binding.bindGroup);
}

auto MaterialBindings::EnsureIrradianceLayout(const shader::PipelineLayoutDescriptor& layout)
    -> Result<void> {
    if (irradianceLayout_.IsValid())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto group, FindLayoutGroup(layout, "Frame"));
    DUCT_TRY_ASSIGN(irradianceLayout_,
                    CreateBindGroupLayout(*device_, *group, "irradiance_frame_layout"));
    return Result<void>::Ok();
}

auto MaterialBindings::BindIrradianceVolume(const render::OutputId& output,
                                            rhi::FrameResourceContext frame,
                                            const IrradianceVolumeUniforms& uniforms,
                                            const render_residency::IrradianceVolumeRecord& volume)
    -> Result<rhi::BindGroupHandle> {
    DUCT_ASSERT(frame.frameSlot < frame.framesInFlight, "Invalid acquired frame slot");
    auto& slots = irradianceBindings_[output.value];
    if (slots.size() < frame.framesInFlight)
        slots.resize(frame.framesInFlight);
    auto& binding = slots[frame.frameSlot];
    const auto range = AlignUniformBindingRange(*device_, sizeof(uniforms));
    if (!binding.ubo.IsValid()) {
        DUCT_TRY_ASSIGN(binding.ubo,
                        gpuRuntime_->CreateBuffer({.size = range,
                                                   .usage = rhi::BufferUsage::Uniform,
                                                   .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                   .debugName = "irradiance_volume_uniforms"}));
    }
    if (!binding.bindGroup.IsValid()) {
        DUCT_TRY_ASSIGN(binding.bindGroup, gpuRuntime_->AllocateBindGroup(
                                               {.layout = irradianceLayout_,
                                                .kind = gpu_runtime::DescriptorKind::SampledTexture,
                                                .debugName = "irradiance_volume_binding"}));
    }
    const auto found = frameBindings_.find(output.value);
    DUCT_ASSERT(found != frameBindings_.end(), "Frame uniforms must precede GI binding");
    const auto& frameBinding = found->second;
    const std::array writes{rhi::BindGroupWrite{.bindGroup = binding.bindGroup,
                                                .binding = 0,
                                                .type = rhi::BindingType::UniformBuffer,
                                                .buffer = {.buffer = frameBinding.ubo,
                                                           .range = AlignUniformBindingRange(
                                                               *device_, sizeof(FrameUniforms))}},
                            rhi::BindGroupWrite{.bindGroup = binding.bindGroup,
                                                .binding = 1,
                                                .type = rhi::BindingType::UniformBuffer,
                                                .buffer = {.buffer = binding.ubo, .range = range}},
                            rhi::BindGroupWrite{.bindGroup = binding.bindGroup,
                                                .binding = 2,
                                                .type = rhi::BindingType::CombinedImageSampler,
                                                .image = {.texture = volume.irradiance.texture,
                                                          .sampler = volume.irradiance.sampler}},
                            rhi::BindGroupWrite{.bindGroup = binding.bindGroup,
                                                .binding = 3,
                                                .type = rhi::BindingType::CombinedImageSampler,
                                                .image = {.texture = volume.distance.texture,
                                                          .sampler = volume.distance.sampler}}};
    DUCT_TRY(gpuRuntime_->UpdateBindGroup(writes));
    DUCT_TRY_ASSIGN(auto uploaded,
                    gpuRuntime_->UploadBuffer({.dst = binding.ubo,
                                               .data = std::as_bytes(std::span{&uniforms, 1}),
                                               .debugName = "irradiance_volume_uniforms"}));
    DUCT_TRY(gpuRuntime_->ConsumeUpload(uploaded));
    return Result<rhi::BindGroupHandle>::Ok(binding.bindGroup);
}

} // namespace duct::render_pipeline_forward
