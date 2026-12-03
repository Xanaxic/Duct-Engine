#include "engine/rendering/pipelines/forward/forward_environment.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include <algorithm>
#include <bit>
#include <cstring>

#include <string>
#include <utility>

namespace duct::render_pipeline_forward {

namespace {

auto EnsureBrdfLutLoaded(resource::AssetRegistry& assets, resource::Registry& resources,
                         resource::Handle<resource::TextureResource>& brdfLutHandle)
    -> Result<resource::Handle<resource::TextureResource>> {
    if (!brdfLutHandle.IsNull() && resources.IsValid<resource::TextureResource>(brdfLutHandle)) {
        return Result<resource::Handle<resource::TextureResource>>::Ok(brdfLutHandle);
    }

    auto typeResult = assets.GetRegisteredTypeHash(scene_renderer::kBrdfLutAssetId);
    if (typeResult.IsErr()) {
        return duct::PropagateError(std::move(typeResult).TakeError(),
                                    "BRDF LUT asset is not registered");
    }
    if (typeResult.Unwrap() != resource::Traits<resource::TextureResource>::GetTypeHash()) {
        return Result<resource::Handle<resource::TextureResource>>::Err(
            ErrorCode::ResourceTypeMismatch, "BRDF LUT asset is registered with the wrong type",
            duct::ErrorSubsystem::Rendering);
    }

    auto pathResult = assets.GetPath(scene_renderer::kBrdfLutAssetId);
    if (pathResult.IsErr()) {
        return duct::PropagateError(std::move(pathResult).TakeError(),
                                    "BRDF LUT asset path lookup failed");
    }

    auto loadResult = resources.Load<resource::TextureResource>(pathResult.Unwrap());
    if (loadResult.IsErr()) {
        return duct::PropagateError(std::move(loadResult).TakeError(),
                                    "BRDF LUT resource load failed");
    }
    brdfLutHandle = loadResult.Unwrap();
    return Result<resource::Handle<resource::TextureResource>>::Ok(brdfLutHandle);
}

auto ResolveEnvironmentBindGroup(resource::AssetRegistry& assets, resource::Registry& resources,
                                 render_residency::Manager& residency,
                                 resource::Handle<resource::TextureResource>& brdfLutHandle,
                                 resource::Handle<resource::EnvironmentResource> environmentHandle,
                                 std::string_view label,
                                 render_residency::UploadTransaction* upload)
    -> Result<const render_residency::EnvironmentRecord*> {
    auto environmentResult = resources.Get(environmentHandle);
    if (environmentResult.IsErr()) {
        return duct::PropagateError(std::move(environmentResult).TakeError(),
                                    std::string(label) + " resource lookup failed");
    }

    auto brdfHandleResult = EnsureBrdfLutLoaded(assets, resources, brdfLutHandle);
    if (brdfHandleResult.IsErr()) {
        return Result<const render_residency::EnvironmentRecord*>::Err(
            std::move(brdfHandleResult).TakeError().WithContext("BRDF LUT asset resolution"));
    }
    auto brdfResourceResult = resources.Get(brdfHandleResult.Unwrap());
    if (brdfResourceResult.IsErr()) {
        return duct::PropagateError(std::move(brdfResourceResult).TakeError(),
                                    std::string(label) + " BRDF LUT lookup failed");
    }

    auto brdfTextureResult =
        residency.GetOrUploadTexture(brdfHandleResult.Unwrap(), brdfResourceResult.Unwrap(),
                                     render_residency::TexturePolicy{
                                         .colorSpace = resource::MaterialColorSpace::Linear,
                                         .packEnvironmentLut = true,
                                     },
                                     upload);
    if (brdfTextureResult.IsErr()) {
        return duct::PropagateError(std::move(brdfTextureResult).TakeError(),
                                    std::string(label) + " BRDF LUT GPU upload failed");
    }

    auto environmentEntryResult =
        residency.GetOrUploadEnvironment(environmentHandle, environmentResult.Unwrap().get(),
                                         brdfTextureResult.Unwrap().get(), upload);
    if (environmentEntryResult.IsErr()) {
        return duct::PropagateError(std::move(environmentEntryResult).TakeError(),
                                    std::string(label) + " residency failed");
    }
    return Result<const render_residency::EnvironmentRecord*>::Ok(
        &environmentEntryResult.Unwrap().get());
}

} // namespace

auto Environment::Create(rhi::Device& device, gpu_runtime::Runtime& gpuRuntime,
                         const shader::PipelineLayoutDescriptor& sceneLayout)
    -> Result<std::unique_ptr<Environment>> {
    auto environment = std::unique_ptr<Environment>(new Environment());
    environment->device_ = &device;
    environment->gpuRuntime_ = &gpuRuntime;

    auto groupResult = FindLayoutGroup(sceneLayout, "Environment");
    if (groupResult.IsErr()) {
        device.WaitIdle();
        return Result<std::unique_ptr<Environment>>::Err(std::move(groupResult).TakeError());
    }
    auto layoutResult =
        CreateBindGroupLayout(device, *groupResult.Unwrap(), "scene_environment_layout");
    if (layoutResult.IsErr()) {
        device.WaitIdle();
        return Result<std::unique_ptr<Environment>>::Err(std::move(layoutResult).TakeError());
    }
    environment->environmentBindGroupLayout_ = layoutResult.Unwrap();
    return Result<std::unique_ptr<Environment>>::Ok(std::move(environment));
}

Environment::~Environment() {
    Destroy();
}

void Environment::Destroy() noexcept {
    if (device_ && gpuRuntime_) {
        for (auto& [output, slots] : localBindings_)
            for (auto& slot : slots)
                for (auto& [mask, binding] : slot) {
                    auto retire = [](Result<void> result) {
                        if (result.IsErr())
                            Fatal("ForwardEnvironment", result.GetError().Message());
                    };
                    if (!device_->IsDeviceLost() && binding.bindGroup.IsValid())
                        retire(gpu_runtime::RetireAfterCompletedWork(
                            *gpuRuntime_, binding.bindGroup, "local_reflection_binding_destroy"));
                    if (!device_->IsDeviceLost() && binding.ubo.IsValid())
                        retire(gpu_runtime::RetireAfterCompletedWork(
                            *gpuRuntime_, binding.ubo, "local_reflection_uniforms_destroy"));
                }
        localBindings_.clear();
        if (!device_->IsDeviceLost())
            device_->DestroyBindGroupLayout(localLayout_);
        localLayout_.Reset();
    }
    if (resourceRegistry_ != nullptr && !brdfLutHandle_.IsNull()) {
        (void)resourceRegistry_->Unload<resource::TextureResource>(brdfLutHandle_);
        brdfLutHandle_ = {};
    }
    resourceRegistry_ = nullptr;
    if (device_ == nullptr) {
        return;
    }
    if (environmentBindGroupLayout_.IsValid()) {
        device_->DestroyBindGroupLayout(environmentBindGroupLayout_);
        environmentBindGroupLayout_.Reset();
    }
    device_ = nullptr;
}

auto Environment::ValidateAdmission(const scene_renderer::RenderSceneEnvironmentState& environment,
                                    EnvironmentPolicy policy, PipelineFrameDiagnostics& diagnostics)
    -> Result<void> {
    if (environment.resolvedStatus ==
        scene_renderer::RenderEnvironmentStatus::MultipleActiveEnvironments) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward environment has multiple active EnvironmentComponent "
                                 "instances",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (environment.resolvedStatus == scene_renderer::RenderEnvironmentStatus::NullEnvironmentRef) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward environment has an active EnvironmentComponent with a "
                                 "null environment reference",
                                 duct::ErrorSubsystem::Rendering);
    }

    if (environment.scene.hasEnvironment) {
        const auto issue = scene::ValidatePhysicalSkyFields(environment.scene.physicalSky);
        if (issue != scene::PhysicalSkyFieldIssue::None)
            return Result<void>::Err(ErrorCode::InvalidData, scene::PhysicalSkyIssueMessage(issue),
                                     ErrorSubsystem::Rendering);
    }
    if (environment.Source() != scene_renderer::RenderEnvironmentSource::None) {
        return Result<void>::Ok();
    }

    if (environment.resolvedStatus != scene_renderer::RenderEnvironmentStatus::NoEnvironment) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward environment state is inconsistent with the environment "
                                 "status",
                                 duct::ErrorSubsystem::Rendering);
    }

    if (policy == EnvironmentPolicy::RequireActiveEnvironment) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward environment requires an active EnvironmentComponent",
                                 duct::ErrorSubsystem::Rendering);
    }

    ++diagnostics.allowedNoEnvironmentUseCount;
    return Result<void>::Ok();
}

auto Environment::Prepare(const scene_renderer::RenderSceneEnvironmentState& environment,
                          resource::AssetRegistry& assets, resource::Registry& resources,
                          render_residency::Manager& residency,
                          render_residency::UploadTransaction* upload,
                          const scene_renderer::ViewReflectionProbes& probes,
                          render_residency::EnvironmentRecord* physical)
    -> Result<PreparedEnvironment> {
    resourceRegistry_ = &resources;
    const render_residency::EnvironmentRecord* global = nullptr;
    if (physical) {
        DUCT_TRY_ASSIGN(auto handle, EnsureBrdfLutLoaded(assets, resources, brdfLutHandle_));
        DUCT_TRY_ASSIGN(auto lut, resources.Get(handle));
        DUCT_TRY_ASSIGN(auto gpu, residency.GetOrUploadTexture(
                                      handle, lut.get(),
                                      {.colorSpace = resource::MaterialColorSpace::Linear,
                                       .packEnvironmentLut = true},
                                      upload));
        if (physical->bindGroup.IsValid() && physical->brdfLut.texture != gpu.get().texture) {
            DUCT_TRY(gpuRuntime_->RetireBindGroup(physical->bindGroup,
                                                  device_->LastSubmittedRetirementToken()));
            physical->bindGroup.Reset();
        }
        if (!physical->bindGroup.IsValid()) {
            physical->brdfLut.texture = gpu.get().texture;
            physical->brdfLut.sampler = physical->envCubemap.sampler;
            const auto bytes = AlignUniformBindingRange(*device_, sizeof(math::float4));
            if (!physical->paramsUBO.IsValid()) {
                DUCT_TRY_ASSIGN(auto buffer, gpuRuntime_->CreateBuffer(
                                                 {.size = bytes,
                                                  .usage = rhi::BufferUsage::Uniform,
                                                  .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                  .debugName = "physical_sky_environment_params"}));
                const math::float4 params{physical->maxPrefilterLod, 0.0F, 0.0F, 0.0F};
                auto write = device_->WriteBuffer(buffer, 0, std::as_bytes(std::span{&params, 1}));
                if (write.IsErr()) {
                    auto error = std::move(write).TakeError();
                    if (!device_->IsDeviceLost()) {
                        auto cleanup = gpu_runtime::RetireAfterCompletedWork(
                            *gpuRuntime_, buffer, "physical_sky_environment_params");
                        if (cleanup.IsErr())
                            error = std::move(error).WithRelated(std::move(cleanup).TakeError());
                    }
                    return Result<PreparedEnvironment>::Err(std::move(error));
                }
                physical->paramsUBO = buffer;
            }
            DUCT_TRY_ASSIGN(auto group, gpuRuntime_->AllocateBindGroup(
                                            {.layout = environmentBindGroupLayout_,
                                             .kind = gpu_runtime::DescriptorKind::SampledTexture,
                                             .debugName = "physical_sky_environment"}));
            std::array<rhi::BindGroupWrite, 5> writes{};
            writes[0] = {.bindGroup = group,
                         .binding = 0,
                         .type = rhi::BindingType::UniformBuffer,
                         .buffer = {.buffer = physical->paramsUBO, .range = bytes}};
            const render_residency::EnvironmentTexture* images[]{
                &physical->envCubemap, &physical->irradianceCubemap, &physical->prefilterCubemap,
                &physical->brdfLut};
            for (unsigned i = 0; i < 4; ++i)
                writes[i + 1] = {.bindGroup = group,
                                 .binding = i + 1,
                                 .type = rhi::BindingType::CombinedImageSampler,
                                 .image = {images[i]->texture, images[i]->sampler}};
            auto update = gpuRuntime_->UpdateBindGroup(writes);
            if (update.IsErr()) {
                auto error = std::move(update).TakeError();
                if (!device_->IsDeviceLost()) {
                    auto cleanup = gpu_runtime::RetireAfterCompletedWork(
                        *gpuRuntime_, group, "physical_sky_environment");
                    if (cleanup.IsErr())
                        error = std::move(error).WithRelated(std::move(cleanup).TakeError());
                }
                return Result<PreparedEnvironment>::Err(std::move(error));
            }
            physical->bindGroup = group;
        }
        global = physical;
    } else if (!environment.resolvedHandle.IsNull()) {
        DUCT_TRY_ASSIGN(global, ResolveEnvironmentBindGroup(
                                    assets, resources, residency, brdfLutHandle_,
                                    environment.resolvedHandle,
                                    "Forward environment asset " +
                                        core::FormatGuid(environment.resolvedEnvironment.assetId),
                                    upload));
    } else {
        DUCT_TRY_ASSIGN(auto inert,
                        residency.GetInertEnvironment(
                            render_residency::EnvironmentPolicy::AllowNoEnvironment, upload));
        global = &inert.get();
    }
    PreparedEnvironment result;
    result.globalImages = {global->envCubemap.texture, global->irradianceCubemap.texture,
                           global->prefilterCubemap.texture, global->brdfLut.texture};
    result.bindGroup = global->bindGroup;
    result.maxPrefilterLod = global->maxPrefilterLod;
    result.uploadingGlobalEnvironment = global->state == render_residency::State::Uploading;
    result.hasGlobalIrradiance = !global->inert;
    result.globalIrradiance = {global->irradianceCubemap.texture,
                               global->irradianceCubemap.sampler};
    result.useImageBasedLighting = !global->inert || probes.count > 0;
    result.drawSkybox = environment.drawSkybox;
    if (probes.count == 0)
        return Result<PreparedEnvironment>::Ok(std::move(result));
    result.local = std::make_unique<PreparedLocalReflections>();
    auto& local = *result.local;
    const render_residency::EnvironmentTexture* textures[]{
        &global->envCubemap, &global->irradianceCubemap, &global->prefilterCubemap,
        &global->brdfLut};
    for (std::size_t i = 0; i < 4; ++i)
        local.globalTextures[i] = {textures[i]->texture, textures[i]->sampler};
    local.localUniforms.params = {global->maxPrefilterLod, 0.0F, static_cast<float>(probes.count),
                                  global->inert ? 0.0F : 1.0F};
    if (global->inert) {
        DUCT_TRY_ASSIGN(auto handle, EnsureBrdfLutLoaded(assets, resources, brdfLutHandle_));
        DUCT_TRY_ASSIGN(auto lut, resources.Get(handle));
        DUCT_TRY_ASSIGN(auto gpu, residency.GetOrUploadTexture(
                                      handle, lut.get(),
                                      {.colorSpace = resource::MaterialColorSpace::Linear,
                                       .packEnvironmentLut = true},
                                      upload));
        local.globalTextures[3].texture = gpu.get().texture;
    }
    for (std::uint32_t i = 0; i < render::kReflectionProbeSlots; ++i) {
        local.localTextures[i] = local.globalTextures[2];
        if (i >= probes.count)
            continue;
        const auto& probe = probes.probes[i];
        DUCT_TRY_ASSIGN(auto cpu, resources.Get(probe.resource));
        DUCT_TRY_ASSIGN(auto gpu,
                        residency.GetOrUploadReflectionProbe(probe.resource, cpu.get(), upload));
        local.localTextures[i] = {gpu.get().cubemap.texture, gpu.get().cubemap.sampler};
        const auto& lo = probe.worldBounds.min;
        const auto& hi = probe.worldBounds.max;
        const auto& capture = probe.capturePosition;
        local.localUniforms.boxMinBlend[i] = {lo.x, lo.y, lo.z, probe.blendDistance};
        local.localUniforms.boxMaxLod[i] = {hi.x, hi.y, hi.z,
                                            static_cast<float>(cpu.get().GetDesc().mipLevels - 1)};
        local.localUniforms.capturePriority[i] = {capture.x, capture.y, capture.z,
                                                  std::bit_cast<float>(probe.priority)};
    }
    return Result<PreparedEnvironment>::Ok(std::move(result));
}

auto Environment::EnsureLocalLayout(const shader::PipelineLayoutDescriptor& sceneLayout)
    -> Result<void> {
    // The Environment layout is shared; the complete fragment footprint varies by PSO.
    std::uint64_t combinedCount = 0;
    for (const auto& group : sceneLayout.groups) {
        for (const auto& binding : group.resources) {
            if (binding.type == rhi::BindingType::CombinedImageSampler &&
                rhi::HasAnyFlag(binding.stages, rhi::ShaderStageMask::Fragment))
                combinedCount += binding.count;
        }
    }
    const auto& limits = device_->GetFeatureProfile().limits;
    if (combinedCount > limits.maxFragmentSamplers ||
        combinedCount > limits.maxFragmentSampledImages)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Local reflection profile requires " +
                                     std::to_string(combinedCount) +
                                     " fragment sampled images and samplers; device limits are " +
                                     std::to_string(limits.maxFragmentSampledImages) +
                                     " images and " + std::to_string(limits.maxFragmentSamplers) +
                                     " samplers; global-only remains supported",
                                 ErrorSubsystem::Rendering);
    if (localLayout_.IsValid())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto group, FindLayoutGroup(sceneLayout, "Environment"));
    DUCT_TRY_ASSIGN(localLayout_,
                    CreateBindGroupLayout(*device_, *group, "local_reflection_environment_layout"));
    return Result<void>::Ok();
}

auto Environment::BindLocalDraws(const render::OutputId& output, rhi::FrameResourceContext frame,
                                 const PreparedLocalReflections& environment, GeometryDraws& draws)
    -> Result<void> {
    auto& slots = localBindings_[output.value];
    if (slots.size() < frame.framesInFlight)
        slots.resize(frame.framesInFlight);
    auto& bindings = slots.at(frame.frameSlot);
    const auto alignment = device_->GetFeatureProfile().limits.dynamicUniformBufferOffsetAlignment;
    const auto range =
        alignment > 1 ? (sizeof(LocalReflectionUniforms) + alignment - 1) / alignment * alignment
                      : sizeof(LocalReflectionUniforms);
    std::array<rhi::CombinedImageSamplerBinding, 12> images;
    std::copy(environment.globalTextures.begin(), environment.globalTextures.end(), images.begin());
    std::copy(environment.localTextures.begin(), environment.localTextures.end(),
              images.begin() + 4);
    std::unordered_map<std::uint32_t, rhi::BindGroupHandle> prepared;
    for (auto* queue : {&draws.opaque, &draws.alphaTest, &draws.transparent}) {
        for (auto& draw : *queue) {
            const auto mask = draw.reflectionProbeMask;
            if (auto found = prepared.find(mask); found != prepared.end()) {
                draw.environmentBindGroup = found->second;
                continue;
            }
            auto& binding = bindings[mask];
            if (!binding.ubo.IsValid()) {
                DUCT_TRY_ASSIGN(binding.ubo, gpuRuntime_->CreateBuffer(
                                                 {.size = range,
                                                  .usage = rhi::BufferUsage::Uniform,
                                                  .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                  .debugName = "local_reflection_uniforms"}));
            }
            const bool allocateDescriptors = !binding.bindGroup.IsValid();
            if (allocateDescriptors) {
                DUCT_TRY_ASSIGN(binding.bindGroup,
                                gpuRuntime_->AllocateBindGroup(
                                    {.layout = localLayout_,
                                     .scope = gpu_runtime::DescriptorScope::Global,
                                     .kind = gpu_runtime::DescriptorKind::SampledTexture,
                                     .debugName = "local_reflection_environment"}));
            }
            const bool imagesChanged =
                !std::equal(images.begin(), images.end(), binding.images.begin(),
                            [](const auto& a, const auto& b) {
                                return a.texture == b.texture && a.sampler == b.sampler;
                            });
            if (allocateDescriptors || imagesChanged) {
                std::array<rhi::BindGroupWrite, 13> writes{};
                writes[0] = {.bindGroup = binding.bindGroup,
                             .binding = 0,
                             .type = rhi::BindingType::UniformBuffer,
                             .buffer = {binding.ubo, 0, range}};
                for (std::uint32_t i = 0; i < images.size(); ++i) {
                    writes[i + 1] = {.bindGroup = binding.bindGroup,
                                     .binding = i + 1,
                                     .type = rhi::BindingType::CombinedImageSampler,
                                     .image = images[i]};
                }
                DUCT_TRY(gpuRuntime_->UpdateBindGroup(writes));
                binding.images = images;
            }
            auto uniforms = environment.localUniforms;
            uniforms.params.y = static_cast<float>(mask);
            // The 400-byte GPU payload has no padding; priorities are bit-cast and may be NaNs.
            if (std::memcmp(&uniforms, &binding.uniforms, sizeof(uniforms)) != 0) {
                DUCT_TRY_ASSIGN(auto upload, gpuRuntime_->UploadBuffer(
                                                 {.dst = binding.ubo,
                                                  .data = std::as_bytes(std::span{&uniforms, 1}),
                                                  .debugName = "local_reflection_uniforms"}));
                DUCT_TRY(gpuRuntime_->ConsumeUpload(upload));
                binding.uniforms = uniforms;
            }
            draw.environmentBindGroup = binding.bindGroup;
            prepared.emplace(mask, binding.bindGroup);
        }
    }
    return Result<void>::Ok();
}

auto Environment::RetireView(const render::OutputId& output, rhi::GpuRetirementToken token)
    -> Result<void> {
    const auto found = localBindings_.find(output.value);
    if (found == localBindings_.end())
        return Result<void>::Ok();
    for (auto& slot : found->second)
        for (auto& [mask, binding] : slot) {
            if (!device_->IsDeviceLost()) {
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
    localBindings_.erase(found);
    return Result<void>::Ok();
}

} // namespace duct::render_pipeline_forward
