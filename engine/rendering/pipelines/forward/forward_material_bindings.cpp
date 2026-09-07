#include "engine/rendering/pipelines/forward/forward_material_bindings.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_material_support.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/scene_renderer/loaded_mesh_resolver.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <array>
#include <span>
#include <string>
#include <utility>

namespace duct::render_pipeline_forward {

namespace {

void RetireBufferOrFatal(gpu_runtime::GpuRuntime* gpuRuntime, rhi::BufferHandle handle,
                         const char* debugName) noexcept {
    if (!handle.IsValid()) {
        return;
    }
    if (gpuRuntime == nullptr) {
        Fatal("ForwardMaterialBindings",
              "Forward material bindings: missing GpuRuntime for resource retirement");
    }
    auto retired = gpu_runtime::RetireAfterAlreadyCompletedWork(*gpuRuntime, handle, debugName);
    if (retired.IsErr()) {
        Fatal("ForwardMaterialBindings", retired.GetError().Message());
    }
}

void RetireBindGroupOrFatal(gpu_runtime::GpuRuntime* gpuRuntime, rhi::BindGroupHandle handle,
                            const char* debugName) noexcept {
    if (!handle.IsValid()) {
        return;
    }
    if (gpuRuntime == nullptr) {
        Fatal("ForwardMaterialBindings",
              "Forward material bindings: missing GpuRuntime for resource retirement");
    }
    auto retired = gpu_runtime::RetireAfterAlreadyCompletedWork(*gpuRuntime, handle, debugName);
    if (retired.IsErr()) {
        Fatal("ForwardMaterialBindings", retired.GetError().Message());
    }
}

auto ResolveForwardTexture(resource::AssetRegistry& assets, resource::ResourceRegistry& resources,
                           render_residency::RenderResidencyManager& residency,
                           ForwardPipelineFrameDiagnostics& diagnostics,
                           const resource::ResourceRef<resource::TextureResource>& textureRef,
                           const render_residency::TextureResidencyRecord& fallbackEntry,
                           resource::MaterialTextureSlot slot, const char* role,
                           render_residency::RenderResidencyUploadTransaction* upload)
    -> Result<const render_residency::TextureResidencyRecord*> {
    if (textureRef.IsNull()) {
        ++diagnostics.fallbackTextureUseCount;
        return Result<const render_residency::TextureResidencyRecord*>::Ok(&fallbackEntry);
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
                                                     render_residency::TextureResidencyPolicy{
                                                         .slot = slot,
                                                         .colorSpace = colorSpaceResult.Unwrap(),
                                                     },
                                                     upload);
    if (uploadResult.IsErr()) {
        return duct::PropagateError(std::move(uploadResult).TakeError(),
                                    "Forward " + std::string(role) + " texture upload failed");
    }
    return Result<const render_residency::TextureResidencyRecord*>::Ok(&uploadResult.Unwrap().get());
}

} // namespace

auto CreateForwardStandardPbrFallbackTextures(
    render_residency::RenderResidencyManager& residency,
    render_residency::RenderResidencyUploadTransaction* upload)
    -> Result<ForwardMaterialTextureFallbacks> {
    auto fallbackAlbedoResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::BaseColor);
    if (fallbackAlbedoResource.IsErr()) {
        return Result<ForwardMaterialTextureFallbacks>::Err(
            std::move(fallbackAlbedoResource).TakeError());
    }
    auto fallbackNormalResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::Normal);
    if (fallbackNormalResource.IsErr()) {
        return Result<ForwardMaterialTextureFallbacks>::Err(
            std::move(fallbackNormalResource).TakeError());
    }
    auto fallbackMrResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::MetallicRoughness);
    if (fallbackMrResource.IsErr()) {
        return Result<ForwardMaterialTextureFallbacks>::Err(std::move(fallbackMrResource).TakeError());
    }
    auto fallbackEmissiveResource = render_assets::material::MakeStandardPBRFallbackTexture(
        resource::MaterialTextureSlot::Emissive);
    if (fallbackEmissiveResource.IsErr()) {
        return Result<ForwardMaterialTextureFallbacks>::Err(
            std::move(fallbackEmissiveResource).TakeError());
    }

    auto fallbackAlbedoResult = residency.CreateExplicitTextureEntry(
        fallbackAlbedoResource.Unwrap(), "forward_standard_pbr_fallback_base_color",
        resource::MaterialTextureSlot::BaseColor, upload);
    if (fallbackAlbedoResult.IsErr()) {
        return duct::PropagateError(std::move(fallbackAlbedoResult).TakeError(),
                                    "Forward albedo fallback texture failed");
    }
    auto fallbackNormalResult = residency.CreateExplicitTextureEntry(
        fallbackNormalResource.Unwrap(), "forward_standard_pbr_fallback_normal",
        resource::MaterialTextureSlot::Normal, upload);
    if (fallbackNormalResult.IsErr()) {
        return duct::PropagateError(std::move(fallbackNormalResult).TakeError(),
                                    "Forward normal fallback texture failed");
    }
    auto fallbackMrResult = residency.CreateExplicitTextureEntry(
        fallbackMrResource.Unwrap(), "forward_standard_pbr_fallback_metallic_roughness",
        resource::MaterialTextureSlot::MetallicRoughness, upload);
    if (fallbackMrResult.IsErr()) {
        return duct::PropagateError(std::move(fallbackMrResult).TakeError(),
                                    "Forward metallic-roughness fallback texture failed");
    }
    auto fallbackEmissiveResult = residency.CreateExplicitTextureEntry(
        fallbackEmissiveResource.Unwrap(), "forward_standard_pbr_fallback_emissive",
        resource::MaterialTextureSlot::Emissive, upload);
    if (fallbackEmissiveResult.IsErr()) {
        return duct::PropagateError(std::move(fallbackEmissiveResult).TakeError(),
                                    "Forward emissive fallback texture failed");
    }

    return Result<ForwardMaterialTextureFallbacks>::Ok(ForwardMaterialTextureFallbacks{
        .albedo = fallbackAlbedoResult.Unwrap().get(),
        .normal = fallbackNormalResult.Unwrap().get(),
        .metallicRoughness = fallbackMrResult.Unwrap().get(),
        .emissive = fallbackEmissiveResult.Unwrap().get(),
    });
}

auto ResolveForwardItemMaterial(resource::AssetRegistry& assets,
                                resource::ResourceRegistry& resources,
                                render_residency::RenderResidencyManager& residency,
                                ForwardPipelineFrameDiagnostics& diagnostics,
                                const scene_renderer::RenderItem& item,
                                const ForwardMaterialTextureFallbacks& fallbacks,
                                render_residency::RenderResidencyUploadTransaction* upload)
    -> Result<const render_residency::MaterialResidencyRecord*> {
    if (item.resolvedMaterial.IsNull()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            ErrorCode::InvalidData, "Forward RenderItem is missing resolvedMaterial",
            duct::ErrorSubsystem::Rendering);
    }

    auto materialResult = resources.Get<resource::MaterialResource>(item.resolvedMaterial);
    if (materialResult.IsErr()) {
        return duct::PropagateError(std::move(materialResult).TakeError(),
                                    "Forward material lookup failed for RenderItem");
    }
    const auto& material = materialResult.Unwrap().get();
    auto materialValidation = ValidateForwardStandardPBRMaterial(material);
    if (materialValidation.IsErr()) {
        return duct::PropagateError(std::move(materialValidation).TakeError(),
                                    "Forward material validation failed");
    }

    auto albedo =
        ResolveForwardTexture(assets, resources, residency, diagnostics, material.GetAlbedoMap(),
                              fallbacks.albedo.get(), resource::MaterialTextureSlot::BaseColor,
                              "albedo", upload);
    if (albedo.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            std::move(albedo).TakeError());
    }
    auto normal =
        ResolveForwardTexture(assets, resources, residency, diagnostics, material.GetNormalMap(),
                              fallbacks.normal.get(), resource::MaterialTextureSlot::Normal,
                              "normal", upload);
    if (normal.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            std::move(normal).TakeError());
    }
    auto metallicRoughness = ResolveForwardTexture(
        assets, resources, residency, diagnostics, material.GetMetallicRoughnessMap(),
        fallbacks.metallicRoughness.get(), resource::MaterialTextureSlot::MetallicRoughness,
        "metallic-roughness", upload);
    if (metallicRoughness.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            std::move(metallicRoughness).TakeError());
    }
    auto emissive =
        ResolveForwardTexture(assets, resources, residency, diagnostics, material.GetEmissiveMap(),
                              fallbacks.emissive.get(), resource::MaterialTextureSlot::Emissive,
                              "emissive", upload);
    if (emissive.IsErr()) {
        return Result<const render_residency::MaterialResidencyRecord*>::Err(
            std::move(emissive).TakeError());
    }

    auto uploadResult = residency.GetOrUploadMaterial(
        item.resolvedMaterial, material, *albedo.Unwrap(), *normal.Unwrap(),
        *metallicRoughness.Unwrap(), *emissive.Unwrap(), upload);
    if (uploadResult.IsErr()) {
        return duct::PropagateError(std::move(uploadResult).TakeError(),
                                    "Forward material upload failed");
    }
    return Result<const render_residency::MaterialResidencyRecord*>::Ok(&uploadResult.Unwrap().get());
}

auto ForwardMaterialBindings::Create(rhi::RHIDevice& device, gpu_runtime::GpuRuntime& gpuRuntime,
                                     const shader::PipelineLayoutDescriptor& sceneLayout)
    -> Result<std::unique_ptr<ForwardMaterialBindings>> {
    auto bindings = std::unique_ptr<ForwardMaterialBindings>(new ForwardMaterialBindings());
    bindings->device_ = &device;
    bindings->gpuRuntime_ = &gpuRuntime;

    auto failError = [&device, &bindings](Error error) -> Result<std::unique_ptr<ForwardMaterialBindings>> {
        device.WaitIdle();
        bindings.reset();
        return Result<std::unique_ptr<ForwardMaterialBindings>>::Err(std::move(error));
    };

    {
        auto groupResult = FindForwardLayoutGroup(sceneLayout, "Frame");
        if (groupResult.IsErr()) {
            return failError(std::move(groupResult).TakeError());
        }
        auto layoutResult =
            CreateForwardBindGroupLayout(device, *groupResult.Unwrap(), "scene_frame_layout");
        if (layoutResult.IsErr()) {
            return failError(std::move(layoutResult).TakeError());
        }
        bindings->frameBindGroupLayout_ = layoutResult.Unwrap();
    }
    {
        auto groupResult = FindForwardLayoutGroup(sceneLayout, "Material");
        if (groupResult.IsErr()) {
            return failError(std::move(groupResult).TakeError());
        }
        auto layoutResult =
            CreateForwardBindGroupLayout(device, *groupResult.Unwrap(), "scene_material_layout");
        if (layoutResult.IsErr()) {
            return failError(std::move(layoutResult).TakeError());
        }
        bindings->materialBindGroupLayout_ = layoutResult.Unwrap();
    }

    const std::uint64_t frameUniformRange =
        AlignForwardUniformBindingRange(device, sizeof(ForwardFrameUniforms));

    rhi::BufferDesc uboDesc;
    uboDesc.size = frameUniformRange;
    uboDesc.usage = rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = "scene_renderer_frame_ubo";
    auto uboResult = gpuRuntime.CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return failError(std::move(uboResult).TakeError());
    }
    bindings->frameUbo_ = uboResult.Unwrap();

    auto bindGroupResult = gpuRuntime.AllocateBindGroup(gpu_runtime::RuntimeBindGroupDesc{
        .layout = bindings->frameBindGroupLayout_,
        .scope = gpu_runtime::DescriptorScope::Global,
        .kind = gpu_runtime::DescriptorKind::UniformBuffer,
        .debugName = "scene_renderer_frame_bind_group",
    });
    if (bindGroupResult.IsErr()) {
        return failError(std::move(bindGroupResult).TakeError());
    }
    bindings->frameBindGroup_ = bindGroupResult.Unwrap();

    std::array<rhi::BindGroupWrite, 1> writes{{
        rhi::BindGroupWrite{
            .bindGroup = bindings->frameBindGroup_,
            .binding = 0,
            .type = rhi::BindingType::UniformBuffer,
            .buffer =
                rhi::BufferBinding{
                    .buffer = bindings->frameUbo_,
                    .offset = 0,
                    .range = frameUniformRange,
                },
        },
    }};
    auto updateResult = gpuRuntime.UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        return failError(std::move(updateResult).TakeError());
    }

    return Result<std::unique_ptr<ForwardMaterialBindings>>::Ok(std::move(bindings));
}

ForwardMaterialBindings::~ForwardMaterialBindings() {
    Destroy();
}

void ForwardMaterialBindings::Destroy() noexcept {
    if (device_ == nullptr) {
        return;
    }
    if (frameBindGroup_.IsValid()) {
        RetireBindGroupOrFatal(gpuRuntime_, frameBindGroup_,
                               "scene_renderer_frame_bind_group_destroy");
        frameBindGroup_.Reset();
    }
    if (frameUbo_.IsValid()) {
        RetireBufferOrFatal(gpuRuntime_, frameUbo_, "scene_renderer_frame_ubo_destroy");
        frameUbo_.Reset();
    }
    if (frameBindGroupLayout_.IsValid()) {
        device_->DestroyBindGroupLayout(frameBindGroupLayout_);
        frameBindGroupLayout_.Reset();
    }
    if (materialBindGroupLayout_.IsValid()) {
        device_->DestroyBindGroupLayout(materialBindGroupLayout_);
        materialBindGroupLayout_.Reset();
    }
    device_ = nullptr;
    gpuRuntime_ = nullptr;
}

auto ForwardMaterialBindings::UploadFrameUniforms(const ForwardFrameUniforms& uniforms)
    -> Result<void> {
    if (gpuRuntime_ == nullptr || !frameUbo_.IsValid()) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Forward frame uniforms are not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto bytes = std::as_bytes(std::span{&uniforms, 1});
    auto uploadResult = gpuRuntime_->UploadBuffer(gpu_runtime::GpuBufferUploadRequest{
        .dst = frameUbo_,
        .dstOffset = 0,
        .data = bytes,
        .debugName = "forward_frame_ubo",
    });
    if (uploadResult.IsErr()) {
        return Result<void>::Err(std::move(uploadResult).TakeError());
    }
    return gpuRuntime_->ConsumeUpload(uploadResult.Unwrap());
}

} // namespace duct::render_pipeline_forward
