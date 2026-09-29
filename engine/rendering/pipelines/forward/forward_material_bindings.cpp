#include "engine/rendering/pipelines/forward/forward_material_bindings.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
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

void RetireBufferOrFatal(gpu_runtime::Runtime* gpuRuntime, rhi::BufferHandle handle,
                         const char* debugName) noexcept {
    if (!handle.IsValid()) {
        return;
    }
    if (gpuRuntime == nullptr) {
        Fatal("ForwardMaterialBindings",
              "Forward material bindings: missing GpuRuntime for resource retirement");
    }
    if (gpuRuntime->GetDevice().IsDeviceLost()) {
        // Device-lost abandonment: the record is dropped by the caller without a completion token.
        return;
    }
    auto retired = gpu_runtime::RetireAfterCompletedWork(*gpuRuntime, handle, debugName);
    if (retired.IsErr()) {
        Fatal("ForwardMaterialBindings", retired.GetError().Message());
    }
}

void RetireBindGroupOrFatal(gpu_runtime::Runtime* gpuRuntime, rhi::BindGroupHandle handle,
                            const char* debugName) noexcept {
    if (!handle.IsValid()) {
        return;
    }
    if (gpuRuntime == nullptr) {
        Fatal("ForwardMaterialBindings",
              "Forward material bindings: missing GpuRuntime for resource retirement");
    }
    if (gpuRuntime->GetDevice().IsDeviceLost()) {
        // Device-lost abandonment: the record is dropped by the caller without a completion token.
        return;
    }
    auto retired = gpu_runtime::RetireAfterCompletedWork(*gpuRuntime, handle, debugName);
    if (retired.IsErr()) {
        Fatal("ForwardMaterialBindings", retired.GetError().Message());
    }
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
                                                         .slot = slot,
                                                         .colorSpace = colorSpaceResult.Unwrap(),
                                                     },
                                                     upload);
    if (uploadResult.IsErr()) {
        return duct::PropagateError(std::move(uploadResult).TakeError(),
                                    "Forward " + std::string(role) + " texture upload failed");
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

    auto uploadResult = residency.GetOrUploadMaterial(
        item.resolvedMaterial, material, *albedo.Unwrap(), *normal.Unwrap(),
        *metallicRoughness.Unwrap(), *emissive.Unwrap(), upload);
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

    const std::uint64_t frameUniformRange = AlignUniformBindingRange(device, sizeof(FrameUniforms));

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

    auto bindGroupResult = gpuRuntime.AllocateBindGroup(gpu_runtime::BindGroupDesc{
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
    if (deviceLost) {
        const auto abandonedRecordCount =
            static_cast<std::uint32_t>(frameBindGroup_.IsValid()) +
            static_cast<std::uint32_t>(frameUbo_.IsValid()) +
            static_cast<std::uint32_t>(frameBindGroupLayout_.IsValid()) +
            static_cast<std::uint32_t>(materialBindGroupLayout_.IsValid());
        DUCT_LOG_ERROR(kLogCategory, "device lost: abandoning %u forward material binding records",
                       abandonedRecordCount);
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

auto MaterialBindings::UploadFrameUniforms(const FrameUniforms& uniforms) -> Result<void> {
    if (gpuRuntime_ == nullptr || !frameUbo_.IsValid()) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Forward frame uniforms are not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto bytes = std::as_bytes(std::span{&uniforms, 1});
    return gpuRuntime_
        ->UploadBuffer(gpu_runtime::BufferUploadRequest{
            .dst = frameUbo_,
            .dstOffset = 0,
            .data = bytes,
            .debugName = "forward_frame_ubo",
        })
        .AndThen([&](auto token) { return gpuRuntime_->ConsumeUpload(token); });
}

} // namespace duct::render_pipeline_forward
