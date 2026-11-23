#include "engine/rendering/pipelines/forward/forward_material_bindings.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/guid.h"
#include "engine/core/log/log.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_light_clusters.h"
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

auto GetStandardPBRWhiteTexture(render_residency::Manager& residency,
                                render_residency::UploadTransaction* upload)
    -> Result<std::reference_wrapper<const render_residency::TextureRecord>> {
    constexpr auto slot = resource::MaterialTextureSlot::BaseColor;
    DUCT_TRY_ASSIGN(const auto white,
                    render_assets::material::MakeStandardPBRFallbackTexture(slot));
    return residency.CreateExplicitTextureEntry(
        white, "forward_standard_pbr_fallback_base_color",
        {.colorSpace =
             render_assets::material::ExpectedStandardPBRTextureColorSpace(slot).Unwrap()},
        upload);
}

auto CreateStandardPBRFallbackTextures(render_residency::Manager& residency,
                                       render_residency::UploadTransaction* upload)
    -> Result<MaterialTextureFallbacks> {
    DUCT_TRY_ASSIGN(const auto albedo, GetStandardPBRWhiteTexture(residency, upload));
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
        .albedo = albedo,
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
        auto wireframeGroup = *groupResult.Unwrap();
        std::erase_if(wireframeGroup.resources,
                      [](const auto& resource) { return resource.slot != 0; });
        auto wireframeLayout =
            CreateBindGroupLayout(device, wireframeGroup, "wireframe_frame_layout");
        if (wireframeLayout.IsErr())
            return failError(std::move(wireframeLayout).TakeError());
        bindings->wireframeFrameLayout_ = wireframeLayout.Unwrap();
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

    rhi::SamplerDesc sampler;
    sampler.minFilter = sampler.magFilter = rhi::FilterMode::Linear;
    sampler.addressU = sampler.addressV = sampler.addressW = rhi::AddressMode::ClampToEdge;
    sampler.debugName = "irradiance_fallback_sampler";
    auto acquired = gpuRuntime.AcquireSampler(sampler);
    if (acquired.IsErr())
        return failError(std::move(acquired).TakeError());
    bindings->atlasSampler_ = acquired.Unwrap();
    sampler.minFilter = sampler.magFilter = rhi::FilterMode::Nearest;
    sampler.debugName = "scene_view_normal_sampler";
    auto nearest = gpuRuntime.AcquireSampler(sampler);
    if (nearest.IsErr())
        return failError(std::move(nearest).TakeError());
    bindings->viewNormalSampler_ = nearest.Unwrap();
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
    for (auto& [id, slots] : frameBindings_) {
        for (auto& binding : slots) {
            RetireOrFatal(gpuRuntime_, binding.bindGroup, "scene_frame_binding_destroy");
            RetireOrFatal(gpuRuntime_, binding.lightmapBindGroup, "scene_lightmap_binding_destroy");
            RetireOrFatal(gpuRuntime_, binding.wireframeBindGroup,
                          "wireframe_frame_binding_destroy");
            RetireOrFatal(gpuRuntime_, binding.frameUbo, "scene_frame_uniforms_destroy");
            RetireOrFatal(gpuRuntime_, binding.irradianceUbo, "irradiance_uniforms_destroy");
        }
    }
    frameBindings_.clear();
    RetireOrFatal(gpuRuntime_, emptyLocalLightTable_, "empty_local_light_table_destroy");
    for (auto& [id, slots] : shadowBindings_) {
        for (auto& binding : slots) {
            RetireOrFatal(gpuRuntime_, binding.bindGroup, "shadow_binding_destroy");
            RetireOrFatal(gpuRuntime_, binding.ubo, "shadow_uniforms_destroy");
        }
    }
    shadowBindings_.clear();
    RetireOrFatal(gpuRuntime_, atlasSampler_, "irradiance_fallback_sampler_destroy");
    atlasSampler_.Reset();
    RetireOrFatal(gpuRuntime_, viewNormalSampler_, "scene_view_normal_sampler_destroy");
    viewNormalSampler_.Reset();
    RetireOrFatal(gpuRuntime_, shadowSampler_, "shadow_sampler_destroy");
    shadowSampler_.Reset();
    if (!deviceLost)
        device_->DestroyBindGroupLayout(shadowLayout_);
    shadowLayout_.Reset();
    if (!deviceLost)
        device_->DestroyBindGroupLayout(wireframeFrameLayout_);
    wireframeFrameLayout_.Reset();
    if (!deviceLost) {
        if (clusteredFrameLayout_.IsValid())
            device_->DestroyBindGroupLayout(clusteredFrameLayout_);
        if (lightmappedFrameLayout_.IsValid())
            device_->DestroyBindGroupLayout(lightmappedFrameLayout_);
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
    const auto found = frameBindings_.find(outputId.value);
    if (found == frameBindings_.end())
        return Result<void>::Ok();
    for (auto& binding : found->second) {
        if (!device_->IsDeviceLost()) {
            for (auto* group :
                 {&binding.bindGroup, &binding.wireframeBindGroup, &binding.lightmapBindGroup}) {
                if (group->IsValid()) {
                    DUCT_TRY(gpuRuntime_->RetireBindGroup(*group, token));
                    group->Reset();
                }
            }
            for (auto* buffer : {&binding.frameUbo, &binding.irradianceUbo}) {
                if (buffer->IsValid()) {
                    DUCT_TRY(gpuRuntime_->RetireBuffer(*buffer, token));
                    buffer->Reset();
                }
            }
        }
    }
    frameBindings_.erase(found);
    return Result<void>::Ok();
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

auto MaterialBindings::EnsureClusteredFrameLayout(const shader::PipelineLayoutDescriptor& layout,
                                                  bool lightmapped)
    -> Result<rhi::BindGroupLayoutHandle> {
    auto& handle = lightmapped ? lightmappedFrameLayout_ : clusteredFrameLayout_;
    if (!handle.IsValid()) {
        DUCT_TRY_ASSIGN(auto group, FindLayoutGroup(layout, "Frame"));
        DUCT_TRY_ASSIGN(handle, CreateBindGroupLayout(*device_, *group, "clustered_frame_layout"));
    }
    return Result<rhi::BindGroupLayoutHandle>::Ok(handle);
}

auto MaterialBindings::BindFrame(
    const render::OutputId& output, rhi::FrameResourceContext frame, const FrameUniforms& uniforms,
    const IrradianceSetUniforms& irradianceUniforms, rhi::CombinedImageSamplerBinding irradiance,
    rhi::CombinedImageSamplerBinding geometry, rhi::CombinedImageSamplerBinding probeData,
    LightClusterSlot* clusters, rhi::CombinedImageSamplerBinding lightmap,
    rhi::BindGroupHandle& lightmapGroup, rhi::TextureHandle sceneViewNormal,
    rhi::BindGroupHandle* geometryFrameGroup, rhi::TextureHandle gtao)
    -> Result<rhi::BindGroupHandle> {
    lightmapGroup.Reset();
    DUCT_ASSERT(frame.frameSlot < frame.framesInFlight, "Invalid acquired frame slot");
    auto& slots = frameBindings_[output.value];
    if (slots.size() < frame.framesInFlight)
        slots.resize(frame.framesInFlight);
    auto& binding = slots[frame.frameSlot];
    const auto frameRange = AlignUniformBindingRange(*device_, sizeof(uniforms));
    const auto irradianceRange = AlignUniformBindingRange(*device_, sizeof(irradianceUniforms));
    if (!binding.frameUbo.IsValid()) {
        DUCT_TRY_ASSIGN(binding.frameUbo,
                        gpuRuntime_->CreateBuffer({.size = frameRange,
                                                   .usage = rhi::BufferUsage::Uniform,
                                                   .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                   .debugName = "scene_frame_uniforms"}));
    }
    DUCT_TRY_ASSIGN(auto uploadedFrame,
                    gpuRuntime_->UploadBuffer({.dst = binding.frameUbo,
                                               .data = std::as_bytes(std::span{&uniforms, 1}),
                                               .debugName = "scene_frame_uniforms"}));
    DUCT_TRY(gpuRuntime_->ConsumeUpload(uploadedFrame));
    // Wireframe and the prepass read only Frame[0]. The prepass must not bind its output as SRV.
    if (!irradiance.texture.IsValid() || geometryFrameGroup != nullptr) {
        if (!binding.wireframeBindGroup.IsValid()) {
            DUCT_TRY_ASSIGN(
                binding.wireframeBindGroup,
                gpuRuntime_->AllocateBindGroup({.layout = wireframeFrameLayout_,
                                                .kind = gpu_runtime::DescriptorKind::UniformBuffer,
                                                .debugName = "wireframe_frame_binding"}));
        }
        const rhi::BindGroupWrite write{
            .bindGroup = binding.wireframeBindGroup,
            .binding = 0,
            .type = rhi::BindingType::UniformBuffer,
            .buffer = {.buffer = binding.frameUbo, .range = frameRange}};
        DUCT_TRY(gpuRuntime_->UpdateBindGroup(std::span{&write, 1}));
        if (geometryFrameGroup != nullptr)
            *geometryFrameGroup = binding.wireframeBindGroup;
        if (!irradiance.texture.IsValid())
            return Result<rhi::BindGroupHandle>::Ok(binding.wireframeBindGroup);
    }
    if (!binding.irradianceUbo.IsValid()) {
        DUCT_TRY_ASSIGN(binding.irradianceUbo,
                        gpuRuntime_->CreateBuffer({.size = irradianceRange,
                                                   .usage = rhi::BufferUsage::Uniform,
                                                   .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                   .debugName = "irradiance_volume_uniforms"}));
    }
    if (!binding.bindGroup.IsValid()) {
        DUCT_TRY_ASSIGN(binding.bindGroup, gpuRuntime_->AllocateBindGroup(
                                               {.layout = frameBindGroupLayout_,
                                                .kind = gpu_runtime::DescriptorKind::SampledTexture,
                                                .debugName = "scene_frame_binding"}));
    }
    // Descriptor changes follow acquisition of this retired frame slot.
    if (!irradiance.sampler.IsValid())
        irradiance.sampler = atlasSampler_;
    if (!geometry.sampler.IsValid())
        geometry.sampler = atlasSampler_;
    if (!probeData.sampler.IsValid())
        probeData.sampler = atlasSampler_;
    const std::array writes{
        rhi::BindGroupWrite{.bindGroup = binding.bindGroup,
                            .binding = 0,
                            .type = rhi::BindingType::UniformBuffer,
                            .buffer = {.buffer = binding.frameUbo, .range = frameRange}},
        rhi::BindGroupWrite{.bindGroup = binding.bindGroup,
                            .binding = 1,
                            .type = rhi::BindingType::UniformBuffer,
                            .buffer = {.buffer = binding.irradianceUbo, .range = irradianceRange}},
        rhi::BindGroupWrite{.bindGroup = binding.bindGroup,
                            .binding = 2,
                            .type = rhi::BindingType::CombinedImageSampler,
                            .image = irradiance},
        rhi::BindGroupWrite{.bindGroup = binding.bindGroup,
                            .binding = 3,
                            .type = rhi::BindingType::CombinedImageSampler,
                            .image = geometry},
        rhi::BindGroupWrite{.bindGroup = binding.bindGroup,
                            .binding = 4,
                            .type = rhi::BindingType::CombinedImageSampler,
                            .image = probeData},
        rhi::BindGroupWrite{.bindGroup = binding.bindGroup,
                            .binding = 7,
                            .type = rhi::BindingType::CombinedImageSampler,
                            .image = {.texture = gtao, .sampler = viewNormalSampler_}},
        rhi::BindGroupWrite{.bindGroup = binding.bindGroup,
                            .binding = 8,
                            .type = rhi::BindingType::CombinedImageSampler,
                            .image = {.texture = sceneViewNormal, .sampler = viewNormalSampler_}}};
    DUCT_TRY(gpuRuntime_->UpdateBindGroup(writes));
    if (lightmap.texture.IsValid()) {
        if (!binding.lightmapBindGroup.IsValid()) {
            DUCT_TRY_ASSIGN(
                binding.lightmapBindGroup,
                gpuRuntime_->AllocateBindGroup({.layout = lightmappedFrameLayout_,
                                                .kind = gpu_runtime::DescriptorKind::SampledTexture,
                                                .debugName = "lightmapped_frame_binding"}));
        }
        if (clusters == nullptr && !emptyLocalLightTable_.IsValid()) {
            // The lightmapped layout still requires t5, but a zero light count guards all reads.
            DUCT_TRY_ASSIGN(emptyLocalLightTable_,
                            gpuRuntime_->CreateBuffer({.size = 4,
                                                       .usage = rhi::BufferUsage::Storage,
                                                       .memoryUsage = rhi::MemoryUsage::GpuOnly,
                                                       .debugName = "empty_local_light_table"}));
        }
        std::array<rhi::BindGroupWrite, writes.size() + 2> lightmapWrites;
        std::ranges::copy(writes, lightmapWrites.begin());
        lightmapWrites[writes.size()] = {
            .binding = 5,
            .type = rhi::BindingType::ReadOnlyStorageBuffer,
            .buffer = {.buffer = clusters ? clusters->storage : emptyLocalLightTable_,
                       .range = clusters ? clusters->storageBytes : 4,
                       .stride = 4}};
        lightmapWrites.back() = {
            .binding = 6,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = {.texture = lightmap.texture,
                      .sampler = lightmap.sampler.IsValid() ? lightmap.sampler : atlasSampler_}};
        for (auto& write : lightmapWrites)
            write.bindGroup = binding.lightmapBindGroup;
        DUCT_TRY(gpuRuntime_->UpdateBindGroup(lightmapWrites));
        lightmapGroup = binding.lightmapBindGroup;
    } else if (clusters != nullptr) {
        if (!clusters->sceneBindings.IsValid()) {
            DUCT_TRY_ASSIGN(
                clusters->sceneBindings,
                gpuRuntime_->AllocateBindGroup({.layout = clusteredFrameLayout_,
                                                .kind = gpu_runtime::DescriptorKind::SampledTexture,
                                                .debugName = "clustered_scene_frame_binding"}));
        }
        std::array<rhi::BindGroupWrite, writes.size() + 1> clusteredWrites;
        std::ranges::copy(writes, clusteredWrites.begin());
        clusteredWrites.back() = {
            .binding = 5,
            .type = rhi::BindingType::ReadOnlyStorageBuffer,
            .buffer = {.buffer = clusters->storage, .range = clusters->storageBytes, .stride = 4}};
        for (auto& write : clusteredWrites)
            write.bindGroup = clusters->sceneBindings;
        DUCT_TRY(gpuRuntime_->UpdateBindGroup(clusteredWrites));
    }
    DUCT_TRY_ASSIGN(
        auto uploadedVolume,
        gpuRuntime_->UploadBuffer({.dst = binding.irradianceUbo,
                                   .data = std::as_bytes(std::span{&irradianceUniforms, 1})
                                               .first(16 + irradianceUniforms.countPreview[0] *
                                                               sizeof(IrradianceRegionUniforms)),
                                   .debugName = "irradiance_volume_uniforms"}));
    DUCT_TRY(gpuRuntime_->ConsumeUpload(uploadedVolume));
    return Result<rhi::BindGroupHandle>::Ok(binding.bindGroup);
}

} // namespace duct::render_pipeline_forward
