#include "engine/rendering/pipelines/forward/forward_material_bindings.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/guid.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_material_support.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/shader_system/shader_library.h"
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
                    resource::MaterialTextureLookup& textureLookup,
                    render_residency::Manager& residency, PipelineFrameDiagnostics& diagnostics,
                    const resource::Ref<resource::TextureResource>& textureRef,
                    const render_residency::TextureRecord& fallbackEntry,
                    resource::MaterialTextureSlot slot, const char* role,
                    render_residency::UploadTransaction* upload, bool frozen, bool& reusable)
    -> Result<const render_residency::TextureRecord*> {
    if (textureRef.IsNull()) {
        ++diagnostics.fallbackTextureUseCount;
        return Result<const render_residency::TextureRecord*>::Ok(&fallbackEntry);
    }

    DUCT_TRY_ASSIGN(
        const auto reference,
        (upload != nullptr && !frozen
             ? textureLookup.Find(textureRef.assetId)
             : scene_renderer::FindLoadedResourceRef(textureRef, assets, resources)
                   .Map([](auto handle) { return resource::MaterialTextureLease{handle}; })),
        "Forward " + std::string(role) + " texture resolve failed");
    DUCT_TRY_ASSIGN(const auto colorSpace,
                    render_assets::material::ExpectedStandardPBRTextureColorSpace(slot));
    const render_residency::TexturePolicy policy{.colorSpace = colorSpace};
    auto uploadResult = std::visit(
        [&](auto handle) -> Result<const render_residency::TextureRecord*> {
            DUCT_TRY_ASSIGN(const auto texture, resources.Get(handle));
            using T = std::remove_cvref_t<decltype(texture.get())>;
            if constexpr (std::is_same_v<T, resource::MaterialTextureSource>) {
                if (!upload)
                    return Result<const render_residency::TextureRecord*>::Err(
                        ErrorCode::InvalidState, "A material file requires a frame upload",
                        ErrorSubsystem::Rendering);
                return residency.PrepareFrameTexture(handle, texture.get(), policy, *upload);
            } else {
                return upload ? residency.PrepareFrameTexture(
                                    frozen ? core::AssetId{} : textureRef.assetId, handle,
                                    texture.get(), policy, *upload)
                              : residency.GetOrUploadTexture(handle, texture.get(), policy)
                                    .Map([](const auto& record) { return &record.get(); });
            }
        },
        reference);
    if (uploadResult.IsErr()) {
        return duct::PropagateError(std::move(uploadResult).TakeError(),
                                    "Forward " + std::string(role) +
                                        " texture upload failed for asset " +
                                        core::FormatGuid(textureRef.assetId));
    }
    const auto* prepared = uploadResult.Unwrap();
    if (!prepared || prepared->state != render_residency::State::Resident) {
        reusable = false;
    } else if (reusable) {
        // A readable old generation is not a cache hit: another draw can still advance the
        // replacement to completion in this transaction.
        reusable = std::visit(
            [&](auto handle) {
                if constexpr (std::is_same_v<decltype(handle),
                                             resource::Handle<resource::MaterialTextureSource>>)
                    return prepared->fileSource == handle;
                else
                    return prepared->resourceHandle == handle;
            },
            reference);
    }
    return uploadResult;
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

auto PrepareItemMaterial(resource::AssetRegistry& assets, resource::Registry& resources,
                         resource::MaterialTextureLookup& textureLookup,
                         render_residency::Manager& residency,
                         PipelineFrameDiagnostics& diagnostics,
                         const scene_renderer::RenderItem& item,
                         const resource::MaterialResource& material,
                         const MaterialTextureFallbacks& fallbacks,
                         render_residency::UploadTransaction* upload, bool frozen, bool& reusable)
    -> Result<PreparedItemMaterial> {
    auto materialValidation = ValidateStandardPBRMaterial(material);
    if (materialValidation.IsErr()) {
        return duct::PropagateError(std::move(materialValidation).TakeError(),
                                    "Forward material validation failed");
    }

    using Slot = resource::MaterialTextureSlot;
    struct Input {
        const resource::Ref<resource::TextureResource>& reference;
        const render_residency::TextureRecord& fallback;
        Slot slot;
        const char* name;
    };
    const std::array inputs{
        Input{material.GetBaseColorMap(), fallbacks.albedo.get(), Slot::BaseColor, "albedo"},
        Input{material.GetNormalMap(), fallbacks.normal.get(), Slot::Normal, "normal"},
        Input{material.GetMetallicRoughnessMap(), fallbacks.metallicRoughness.get(),
              Slot::MetallicRoughness, "metallic-roughness"},
        Input{material.GetEmissiveMap(), fallbacks.emissive.get(), Slot::Emissive, "emissive"},
        Input{material.GetOcclusionMap(), fallbacks.metallicRoughness.get(), Slot::Occlusion,
              "occlusion"},
    };
    const auto initialFallbacks = diagnostics.fallbackTextureUseCount;
    std::array<const render_residency::TextureRecord*, 5> records{};
    for (const auto& input : inputs) {
        auto resolved = ResolveTexture(assets, resources, textureLookup, residency, diagnostics,
                                       input.reference, input.fallback, input.slot, input.name,
                                       upload, frozen, reusable);
        if (resolved.IsErr())
            return Result<PreparedItemMaterial>::Err(std::move(resolved).TakeError());
        records[static_cast<std::size_t>(input.slot)] = resolved.Unwrap();
    }
    if (std::ranges::find(records, nullptr) != records.end())
        return Result<PreparedItemMaterial>::Ok({});

    auto uploadResult =
        residency.GetOrUploadMaterial(item.resolvedMaterial, material, *records[0], *records[1],
                                      *records[2], *records[3], *records[4], upload);
    if (uploadResult.IsErr()) {
        return duct::PropagateError(std::move(uploadResult).TakeError(),
                                    "Forward material upload failed");
    }
    PreparedItemMaterial prepared{
        .resident = &uploadResult.Unwrap().get(),
        .fallbackCount =
            static_cast<std::uint8_t>(diagnostics.fallbackTextureUseCount - initialFallbacks),
    };
    for (std::size_t i = 0; i < records.size(); ++i) {
        if (records[i]->materialMipObservation) {
            prepared.streamableTextures[i] = records[i];
            prepared.hasStreamable = true;
        }
    }
    return Result<PreparedItemMaterial>::Ok(prepared);
}

void OfferItemMaterialMips(const PreparedItemMaterial& prepared,
                           const scene_renderer::RenderItem& item,
                           const resource::MaterialResource& material,
                           const resource::MeshResource& mesh,
                           const render_residency::MaterialTextureView& view,
                           render_residency::Manager& residency) {
    const auto& submeshes = mesh.GetAsset().submeshes;
    const auto local = item.submeshIndex < submeshes.size()
                           ? submeshes[item.submeshIndex].bounds.aabb
                           : mesh.GetBoundingBox();
    const auto projection = render_residency::ProjectMaterialBounds(
        view, math::TransformAABB(item.worldFromLocal, local));
    const auto stretch = render_residency::MaterialWorldStretch(item.worldFromLocal);
    for (const auto& ref : material.TextureRefs()) {
        const auto* texture = prepared.streamableTextures[static_cast<std::size_t>(ref.slot)];
        if (!texture)
            continue;
        const auto& sampling = ref.binding->sampling;
        const auto mip = render_residency::EstimateMaterialMip(
            projection, stretch, mesh.UvDensity(item.submeshIndex, sampling.texCoord), sampling,
            texture->sourceLayout->width, texture->sourceLayout->height);
        residency.OfferMaterialMip(*texture, view.priority, mip, projection.coverage);
    }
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
            RetireOrFatal(gpuRuntime_, binding.clusteredBindGroup, "scene_cluster_binding_destroy");
            RetireOrFatal(gpuRuntime_, binding.lightmappedBindGroup,
                          "scene_lightmap_binding_destroy");
            RetireOrFatal(gpuRuntime_, binding.wireframeBindGroup,
                          "wireframe_frame_binding_destroy");
            for (auto group : binding.waterGroups)
                RetireOrFatal(gpuRuntime_, group, "ocean_transparent_frame_destroy");
            for (auto group : binding.transparentGroups)
                RetireOrFatal(gpuRuntime_, group, "camera_medium_transparent_frame_destroy");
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
            RetireOrFatal(gpuRuntime_, binding.staging, "shadow_metadata_staging_destroy");
        }
    }
    shadowBindings_.clear();
    RetireOrFatal(gpuRuntime_, shadowFallbackDepth_, "shadow_fallback_depth_destroy");
    RetireOrFatal(gpuRuntime_, shadowFallbackMetadata_, "shadow_fallback_metadata_destroy");
    RetireOrFatal(gpuRuntime_, shadowFallbackStaging_, "shadow_fallback_staging_destroy");
    RetireOrFatal(gpuRuntime_, atlasSampler_, "irradiance_fallback_sampler_destroy");
    atlasSampler_.Reset();
    RetireOrFatal(gpuRuntime_, viewNormalSampler_, "scene_view_normal_sampler_destroy");
    viewNormalSampler_.Reset();
    if (!deviceLost)
        device_->DestroyBindGroupLayout(shadowLayout_);
    shadowLayout_.Reset();
    if (!deviceLost)
        device_->DestroyBindGroupLayout(wireframeFrameLayout_);
    wireframeFrameLayout_.Reset();
    if (!deviceLost) {
        for (auto h : waterLayouts_)
            if (h.IsValid())
                device_->DestroyBindGroupLayout(h);
        if (clusteredFrameLayout_.IsValid())
            device_->DestroyBindGroupLayout(clusteredFrameLayout_);
        if (lightmappedFrameLayout_.IsValid())
            device_->DestroyBindGroupLayout(lightmappedFrameLayout_);
        if (frameBindGroupLayout_.IsValid()) {
            device_->DestroyBindGroupLayout(frameBindGroupLayout_);
            frameBindGroupLayout_.Reset();
        }
    } else {
        frameBindGroupLayout_.Reset();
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
                for (auto* buffer : {&binding.ubo, &binding.staging}) {
                    if (buffer->IsValid()) {
                        DUCT_TRY(gpuRuntime_->RetireBuffer(*buffer, token));
                        buffer->Reset();
                    }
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
            for (auto* group : {&binding.bindGroup, &binding.wireframeBindGroup,
                                &binding.clusteredBindGroup, &binding.lightmappedBindGroup}) {
                if (group->IsValid()) {
                    DUCT_TRY(gpuRuntime_->RetireBindGroup(*group, token));
                    group->Reset();
                }
            }
            for (auto& group : binding.waterGroups)
                if (group.IsValid()) {
                    DUCT_TRY(gpuRuntime_->RetireBindGroup(group, token));
                    group.Reset();
                }
            for (auto& group : binding.transparentGroups) {
                if (group.IsValid())
                    DUCT_TRY(gpuRuntime_->RetireBindGroup(group, token));
                group.Reset();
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
    DUCT_TRY_ASSIGN(shadowLayout_, CreateBindGroupLayout(*device_, *group, "shadow_layout"));
    return Result<void>::Ok();
}

auto MaterialBindings::UploadShadowUniforms(const render::OutputId& outputId,
                                            rhi::FrameResourceContext frameResource,
                                            const ShadowUniforms& uniforms,
                                            std::span<const rhi::TextureHandle, 4> textures,
                                            rhi::TextureHandle refracted, rhi::TextureHandle atlas,
                                            rhi::BufferHandle metadata)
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
    std::array<rhi::BindGroupWrite, 8> writes{};
    writes[0] = {.bindGroup = binding.bindGroup,
                 .binding = 0,
                 .type = rhi::BindingType::UniformBuffer,
                 .buffer = {.buffer = binding.ubo, .offset = 0, .range = range}};
    for (std::uint32_t i = 0; i < 4; ++i) {
        writes[i + 1] = {
            .bindGroup = binding.bindGroup,
            .binding = 1,
            .arrayElement = i,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = {.texture = uniforms.flags[0] != 0 ? textures[i] : shadowFallbackDepth_,
                      .sampler = viewNormalSampler_}};
    }
    writes[5] = {.bindGroup = binding.bindGroup,
                 .binding = 5,
                 .type = rhi::BindingType::CombinedImageSampler,
                 .image = {.texture = uniforms.flags[1] != 0 ? atlas : shadowFallbackDepth_,
                           .sampler = viewNormalSampler_}};
    writes[6] = {.bindGroup = binding.bindGroup,
                 .binding = 6,
                 .type = rhi::BindingType::ReadOnlyStorageBuffer,
                 .buffer = {.buffer = uniforms.flags[1] != 0 ? metadata : shadowFallbackMetadata_,
                            .range = uniforms.flags[1] != 0 ? sizeof(LocalShadowMetadata) : 16,
                            .stride = 4}};
    writes[7] = {.bindGroup = binding.bindGroup,
                 .binding = 7,
                 .type = rhi::BindingType::CombinedImageSampler,
                 .image = {.texture = refracted.IsValid() ? refracted : shadowFallbackDepth_,
                           .sampler = viewNormalSampler_}};
    DUCT_TRY(gpuRuntime_->UpdateBindGroup(writes));
    DUCT_TRY_ASSIGN(auto uploaded,
                    gpuRuntime_->UploadBuffer({.dst = binding.ubo,
                                               .dstOffset = 0,
                                               .data = std::as_bytes(std::span{&uniforms, 1}),
                                               .debugName = "shadow_uniforms"}));
    DUCT_TRY(gpuRuntime_->ConsumeUpload(uploaded));
    return Result<rhi::BindGroupHandle>::Ok(binding.bindGroup);
}

namespace {
constexpr auto kShadowMetadataUsage = rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst;

auto AppendShadowMetadataCopy(frame_graph::Builder& graph, std::string name,
                              rhi::BufferHandle staging, frame_graph::ResourceHandle storage,
                              std::uint64_t bytes) -> Result<void> {
    namespace fg = frame_graph;
    const auto source =
        graph.ImportBuffer(name.c_str(), staging,
                           {.sizeBytes = bytes,
                            .usage = rhi::BufferUsage::TransferSrc,
                            .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                            .initialState = rhi::ResourceState::CopySrc,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                            .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
    DUCT_TRY(graph.BeginPass(
        std::move(name), fg::PassType::Copy,
        [staging, storage, bytes](fg::ExecuteContext& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(auto destination,
                            ctx.ResolveBuffer(storage, fg::FrameAccessIntent::Write));
            return ctx.commandList.CopyBufferRegion(staging, 0, destination, 0, bytes);
        },
        {.displayName = "Shadow metadata upload"}));
    DUCT_TRY(graph.Read(source, rhi::ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                        fg::FrameQueueIntent::Graphics));
    return graph.Write(storage, rhi::ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                       fg::FrameQueueIntent::Graphics);
}
} // namespace

auto MaterialBindings::AppendShadowMetadata(frame_graph::Builder& graph,
                                            const render::OutputId& outputId,
                                            rhi::FrameResourceContext frame,
                                            const LocalShadowMetadata& metadata)
    -> Result<frame_graph::ResourceHandle> {
    auto& slots = shadowBindings_[outputId.value];
    if (slots.size() < frame.framesInFlight)
        slots.resize(frame.framesInFlight);
    auto& staging = slots[frame.frameSlot].staging;
    if (!staging.IsValid()) {
        DUCT_TRY_ASSIGN(staging,
                        gpuRuntime_->CreateBuffer({.size = sizeof(metadata),
                                                   .usage = rhi::BufferUsage::TransferSrc,
                                                   .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                   .debugName = "local_shadow_metadata_staging"}));
    }
    DUCT_TRY(device_->WriteBuffer(staging, 0, std::as_bytes(std::span{&metadata, 1})));
    DUCT_TRY_ASSIGN(auto storage, graph.CreateBuffer({.sizeBytes = sizeof(metadata),
                                                      .usage = kShadowMetadataUsage,
                                                      .debugName = "local_shadow_metadata"}));
    DUCT_TRY(AppendShadowMetadataCopy(graph, "local_shadow_metadata_copy/" + outputId.value,
                                      staging, storage, sizeof(metadata)));
    return Result<frame_graph::ResourceHandle>::Ok(storage);
}

auto MaterialBindings::AppendShadowFallbacks(frame_graph::Builder& graph)
    -> Result<ShadowFallbacks> {
    namespace fg = frame_graph;
    constexpr auto depthUsage =
        rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled;
    constexpr auto clear = rhi::TextureOptimizedClearValue{.depth = 1.0F};
    constexpr auto depthReaders = rhi::ShaderStageMask::Fragment | rhi::ShaderStageMask::Compute;
    const std::array<std::uint32_t, 4> empty{};
    if (!shadowFallbackDepth_.IsValid()) {
        DUCT_TRY_ASSIGN(shadowFallbackDepth_,
                        gpuRuntime_->CreateTexture({.width = 1,
                                                    .height = 1,
                                                    .format = rhi::Format::D32_SFloat,
                                                    .usage = depthUsage,
                                                    .optimizedClearValue = clear,
                                                    .debugName = "shadow_fallback_depth"}));
    }
    if (!shadowFallbackMetadata_.IsValid()) {
        DUCT_TRY_ASSIGN(shadowFallbackMetadata_,
                        gpuRuntime_->CreateBuffer({.size = sizeof(empty),
                                                   .usage = kShadowMetadataUsage,
                                                   .debugName = "shadow_fallback_metadata"}));
    }
    if (!shadowFallbackStaging_.IsValid()) {
        DUCT_TRY_ASSIGN(shadowFallbackStaging_,
                        gpuRuntime_->CreateBuffer({.size = sizeof(empty),
                                                   .usage = rhi::BufferUsage::TransferSrc,
                                                   .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                   .debugName = "shadow_fallback_staging"}));
    }

    ShadowFallbacks fallback;
    fallback.depth =
        graph.ImportTexture("shadow_fallback_depth", shadowFallbackDepth_,
                            {.width = 1,
                             .height = 1,
                             .usage = depthUsage,
                             .format = rhi::Format::D32_SFloat,
                             .optimizedClearValue = clear,
                             .initialState = shadowFallbacksReady_ ? rhi::ResourceState::ShaderRead
                                                                   : rhi::ResourceState::Common,
                             .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                             .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                             .outputKind = fg::FrameOutputKind::Offscreen,
                             .outputPolicy = fg::FrameOutputPolicy::SameFrame,
                             .initialShaderReadStages = depthReaders,
                             .finalShaderReadStages = depthReaders});
    fallback.metadata =
        graph.ImportBuffer("shadow_fallback_metadata", shadowFallbackMetadata_,
                           {.sizeBytes = sizeof(empty),
                            .usage = kShadowMetadataUsage,
                            .initialState = rhi::ResourceState::Common,
                            .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                            .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                            .finalState = rhi::ResourceState::Common});
    if (!shadowFallbacksReady_) {
        // A discarded recording has no submitted reader; retry initialization on the next frame.
        DUCT_TRY(device_->WriteBuffer(shadowFallbackStaging_, 0, std::as_bytes(std::span{empty})));
        DUCT_TRY(AppendShadowMetadataCopy(graph, "shadow_fallback_metadata_copy",
                                          shadowFallbackStaging_, fallback.metadata,
                                          sizeof(empty)));
        DUCT_TRY(graph.BeginPass(
            "shadow_fallback_clear", fg::PassType::Graphics,
            [depth = shadowFallbackDepth_](fg::ExecuteContext& ctx) -> Result<void> {
                rhi::RenderingInfo info;
                info.hasColor = false;
                info.hasDepth = true;
                info.renderWidth = info.renderHeight = 1;
                info.transitionPolicy = rhi::RenderingTransitionPolicy::External;
                auto& attachment = info.depthAttachment;
                attachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
                attachment.target.texture = depth;
                attachment.format = rhi::Format::D32_SFloat;
                attachment.clearDepth = 1.0F;
                attachment.loadOp = rhi::LoadOp::Clear;
                attachment.storeOp = rhi::StoreOp::Store;
                attachment.finalState = rhi::ResourceState::DepthWrite;
                DUCT_TRY(ctx.commandList.BeginRendering(info));
                return ctx.commandList.EndRendering();
            },
            {.displayName = "Initialize shadow fallback"}));
        DUCT_TRY(graph.SetDepthAttachment(fallback.depth, rhi::LoadOp::Clear, rhi::StoreOp::Store));
    }
    return Result<ShadowFallbacks>::Ok(fallback);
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

auto MaterialBindings::WaterFrameLayout(const shader::Library& shaders, bool clustered,
                                        bool lightmapped) -> Result<rhi::BindGroupLayoutHandle> {
    auto& h = waterLayouts_[lightmapped ? 2 : clustered ? 1 : 0];
    if (!h.IsValid()) {
        const auto v = lightmapped ? "lightmapped_water"
                       : clustered ? "clustered_water"
                                   : "standard_pbr_water";
        DUCT_TRY_ASSIGN(
            auto stage,
            shaders.FindVariantStage(
                {.shader = {"scene_renderer.forward"}, .variant = v, .entryPoint = {"main"}},
                shader::Stage::Fragment, device_->GetBackend()));
        const auto d = shader::BuildPipelineLayoutDescriptor(stage.reflection);
        DUCT_TRY_ASSIGN(auto g, FindLayoutGroup(d, "Frame"));
        DUCT_TRY_ASSIGN(h, CreateBindGroupLayout(*device_, *g, "water_transparent_frame"));
    }
    return Result<rhi::BindGroupLayoutHandle>::Ok(h);
}
auto MaterialBindings::BindFrame(
    const render::OutputId& output, rhi::FrameResourceContext frame, const FrameUniforms& uniforms,
    const IrradianceSetUniforms& irradianceUniforms, rhi::CombinedImageSamplerBinding irradiance,
    rhi::CombinedImageSamplerBinding geometry, rhi::CombinedImageSamplerBinding probeData,
    rhi::BufferBinding localLights, rhi::CombinedImageSamplerBinding lightmap, bool lightmapped,
    rhi::BindGroupHandle* auxiliaryFrameGroup, rhi::TextureHandle sceneViewNormal,
    rhi::BindGroupHandle* geometryFrameGroup, rhi::TextureHandle gtao,
    rhi::BufferBinding* mediumUniforms, rhi::BindGroupHandle* transparentGroup,
    const std::array<rhi::CombinedImageSamplerBinding, 2>& aerial,
    rhi::BufferBinding* fogIrradianceUniforms, rhi::BindGroupHandle* baseMediumGroup,
    const TransparentWaterInputs* water) -> Result<rhi::BindGroupHandle> {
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
    if (mediumUniforms)
        *mediumUniforms = {.buffer = binding.frameUbo, .range = frameRange};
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
    if (fogIrradianceUniforms)
        *fogIrradianceUniforms = {.buffer = binding.irradianceUbo, .range = irradianceRange};
    if (!irradiance.sampler.IsValid())
        irradiance.sampler = atlasSampler_;
    if (!geometry.sampler.IsValid())
        geometry.sampler = atlasSampler_;
    if (!probeData.sampler.IsValid())
        probeData.sampler = atlasSampler_;
    // An acquired slot may be rewritten. Sky and previews keep the base layout even when
    // the main geometry uses the extended layout.
    const bool clustered = localLights.buffer.IsValid();
    if (lightmapped && !clustered) {
        if (!emptyLocalLightTable_.IsValid()) {
            // The lightmapped layout requires t5; a zero light count guards all reads.
            DUCT_TRY_ASSIGN(emptyLocalLightTable_,
                            gpuRuntime_->CreateBuffer({.size = 4,
                                                       .usage = rhi::BufferUsage::Storage,
                                                       .memoryUsage = rhi::MemoryUsage::GpuOnly,
                                                       .debugName = "empty_local_light_table"}));
        }
        localLights = {.buffer = emptyLocalLightTable_, .range = 4, .stride = 4};
    }
    std::array writes{
        rhi::BindGroupWrite{.binding = 0,
                            .type = rhi::BindingType::UniformBuffer,
                            .buffer = {.buffer = binding.frameUbo, .range = frameRange}},
        rhi::BindGroupWrite{.binding = 1,
                            .type = rhi::BindingType::UniformBuffer,
                            .buffer = {.buffer = binding.irradianceUbo, .range = irradianceRange}},
        rhi::BindGroupWrite{
            .binding = 2, .type = rhi::BindingType::CombinedImageSampler, .image = irradiance},
        rhi::BindGroupWrite{
            .binding = 3, .type = rhi::BindingType::CombinedImageSampler, .image = geometry},
        rhi::BindGroupWrite{
            .binding = 4, .type = rhi::BindingType::CombinedImageSampler, .image = probeData},
        rhi::BindGroupWrite{.binding = 7,
                            .type = rhi::BindingType::CombinedImageSampler,
                            .image = {.texture = gtao, .sampler = viewNormalSampler_}},
        rhi::BindGroupWrite{.binding = 8,
                            .type = rhi::BindingType::CombinedImageSampler,
                            .image = {.texture = sceneViewNormal, .sampler = viewNormalSampler_}},
        rhi::BindGroupWrite{
            .binding = 5, .type = rhi::BindingType::ReadOnlyStorageBuffer, .buffer = localLights},
        rhi::BindGroupWrite{
            .binding = 6,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = {.texture = lightmap.texture,
                      .sampler = lightmap.sampler.IsValid() ? lightmap.sampler : atlasSampler_}}};
    const auto update = [&](rhi::BindGroupHandle& group, rhi::BindGroupLayoutHandle layout,
                            std::size_t count, const char* name) -> Result<void> {
        if (!group.IsValid()) {
            DUCT_TRY_ASSIGN(group, gpuRuntime_->AllocateBindGroup(
                                       {.layout = layout,
                                        .kind = gpu_runtime::DescriptorKind::SampledTexture,
                                        .debugName = name}));
        }
        auto selected = std::span{writes}.first(count);
        for (auto& write : selected)
            write.bindGroup = group;
        return gpuRuntime_->UpdateBindGroup(selected);
    };
    constexpr std::size_t kBaseWriteCount = 7;
    if ((!lightmapped && !clustered) || auxiliaryFrameGroup != nullptr) {
        DUCT_TRY(update(binding.bindGroup, frameBindGroupLayout_, kBaseWriteCount,
                        "scene_frame_binding"));
        if (auxiliaryFrameGroup != nullptr)
            *auxiliaryFrameGroup = binding.bindGroup;
    }
    auto main = binding.bindGroup;
    if (lightmapped) {
        DUCT_TRY(update(binding.lightmappedBindGroup, lightmappedFrameLayout_, writes.size(),
                        "lightmapped_frame_binding"));
        main = binding.lightmappedBindGroup;
    } else if (clustered) {
        DUCT_TRY(update(binding.clusteredBindGroup, clusteredFrameLayout_, kBaseWriteCount + 1,
                        "clustered_scene_frame_binding"));
        main = binding.clusteredBindGroup;
    }
    if (transparentGroup || baseMediumGroup) {
        if (aerial[0].texture.IsValid())
            writes[5].image = aerial[0]; // Frame[7] and Frame[8] are not sampled by BLEND for AO.
        if (aerial[1].texture.IsValid())
            writes[6].image = aerial[1];
        const auto prepare = [&](unsigned index) -> Result<void> {
            const auto layout = index == 2   ? lightmappedFrameLayout_
                                : index == 1 ? clusteredFrameLayout_
                                             : frameBindGroupLayout_;
            auto& previous = binding.froxelBindings[index];
            if (uniforms.mediumFlags[3] != 0U) {
                const SceneFrameBinding::FroxelBindings next{
                    {irradiance, geometry, probeData, aerial[0], aerial[1], writes[8].image},
                    localLights};
                const auto sameImage = [](const auto& a, const auto& b) {
                    return a.texture == b.texture && a.sampler == b.sampler;
                };
                if (!previous || previous->lightTable.buffer != localLights.buffer ||
                    previous->lightTable.offset != localLights.offset ||
                    previous->lightTable.range != localLights.range ||
                    previous->lightTable.stride != localLights.stride ||
                    !std::ranges::equal(previous->images, next.images, sameImage)) {
                    DUCT_TRY(update(binding.transparentGroups[index], layout,
                                    kBaseWriteCount + index, "camera_medium_transparent_frame"));
                    previous = next;
                }
            } else {
                DUCT_TRY(update(binding.transparentGroups[index], layout, kBaseWriteCount + index,
                                "camera_medium_transparent_frame"));
                previous.reset();
            }
            return Result<void>::Ok();
        };
        const auto index = lightmapped ? 2U : clustered ? 1U : 0U;
        if (transparentGroup && water) {
            auto& g = binding.waterGroups[index];
            DUCT_TRY(update(g, waterLayouts_[index], kBaseWriteCount + index,
                            "water_transparent_frame"));
            DUCT_TRY(gpuRuntime_->UpdateBindGroup(
                std::array{rhi::BindGroupWrite{.bindGroup = g,
                                               .binding = 9,
                                               .type = rhi::BindingType::UniformBuffer,
                                               .buffer = water->constants},
                           rhi::BindGroupWrite{.bindGroup = g,
                                               .binding = 10,
                                               .type = rhi::BindingType::CombinedImageSampler,
                                               .image = water->waves},
                           rhi::BindGroupWrite{.bindGroup = g,
                                               .binding = 11,
                                               .type = rhi::BindingType::CombinedImageSampler,
                                               .image = water->coverage},
                           rhi::BindGroupWrite{.bindGroup = g,
                                               .binding = 12,
                                               .type = rhi::BindingType::CombinedImageSampler,
                                               .image = water->interfaceDepth}}));
            *transparentGroup = g;
        } else if (transparentGroup) {
            DUCT_TRY(prepare(index));
            *transparentGroup = binding.transparentGroups[index];
        }
        if (baseMediumGroup) {
            if (!transparentGroup || water || index != 0)
                DUCT_TRY(prepare(0));
            *baseMediumGroup = binding.transparentGroups[0];
        }
    }
    DUCT_TRY_ASSIGN(
        auto uploadedVolume,
        gpuRuntime_->UploadBuffer({.dst = binding.irradianceUbo,
                                   .data = std::as_bytes(std::span{&irradianceUniforms, 1})
                                               .first(16 + irradianceUniforms.countPreview[0] *
                                                               sizeof(IrradianceRegionUniforms)),
                                   .debugName = "irradiance_volume_uniforms"}));
    DUCT_TRY(gpuRuntime_->ConsumeUpload(uploadedVolume));
    return Result<rhi::BindGroupHandle>::Ok(main);
}

} // namespace duct::render_pipeline_forward
