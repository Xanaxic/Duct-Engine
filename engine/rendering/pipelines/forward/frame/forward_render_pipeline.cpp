#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/typed_guid.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_physicalization_planner.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_transient_runtime/frame_graph_physicalize.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_timestamp.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/rendering/shader_system/shader_types.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>

namespace duct::render_pipeline_forward {

using detail::kLogCategory;

namespace {

constexpr std::uint32_t kRequiredPushConstantBytes = 64;
constexpr std::uint32_t kRequiredBindGroups = 3;

[[nodiscard]] auto ValidateOverlaySet(const render::OverlaySetDesc& overlaySet,
                                      bool preserveSceneDepth) -> Result<void> {
    std::unordered_set<std::string> ids;
    for (std::size_t overlayIndex = 0; overlayIndex < overlaySet.passes.size(); ++overlayIndex) {
        const auto& overlay = overlaySet.passes[overlayIndex];
        if (overlay.id.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ConfigureOverlayPasses overlay pass id must not be empty",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (!ids.insert(overlay.id).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ConfigureOverlayPasses duplicate overlay pass id: " +
                                         overlay.id,
                                     duct::ErrorSubsystem::Rendering);
        }
        if (overlay.readsSceneDepth && !preserveSceneDepth) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ConfigureOverlayPasses overlay pass '" + overlay.id +
                    "' requires preserveSceneDepth=true in ForwardPipelineCreateOptions",
                duct::ErrorSubsystem::Rendering);
        }
        if (!overlay.pass) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ConfigureOverlayPasses overlay pass '" + overlay.id +
                                         "' is null",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateFeatureProfile(const rhi::FeatureProfile& profile) -> Result<void> {
    switch (profile.backend) {
    case rhi::Backend::Vulkan:
    case rhi::Backend::D3D12:
        break;
    }

    if (profile.maxPushConstantBytes < kRequiredPushConstantBytes) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline requires at least 64 bytes of push constants",
            duct::ErrorSubsystem::Rendering);
    }
    if (profile.maxBindGroups < kRequiredBindGroups) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires at least 3 bind groups",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!profile.supportsCombinedImageSampler) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires combined image sampler bindings",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateCreateDesc(const PipelineCreateDesc& desc) -> Result<void> {
    if (desc.device.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires an RHI device",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto featureProfile = ValidateFeatureProfile(desc.device.rhiDevice->GetFeatureProfile());
    if (featureProfile.IsErr()) {
        return featureProfile;
    }
    if (!desc.device.primaryPresentationTarget.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardPipelineDeviceServices is missing the primary presentation target",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.device.gpuRuntime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardPipelineDeviceServices is missing GpuRuntime",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.device.assetRegistry == nullptr || desc.device.resourceRegistry == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardPipelineDeviceServices is missing resource services",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.sceneSource == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires a scene source",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateForwardMaterialTable(const rhi::FeatureProfile& profile,
                                                std::uint32_t versions) -> Result<void> {
    const auto fail = [&](const char* requirement, std::uint64_t required,
                          std::uint64_t available) {
        const auto* backend = profile.backend == rhi::Backend::D3D12 ? "D3D12" : "Vulkan";
        return Result<void>::Err(
            ErrorCode::InvalidData,
            std::string("Forward requires indexed material descriptors: backend=") + backend +
                ", requirement=" + requirement + ", required=" + std::to_string(required) +
                ", available=" + std::to_string(available),
            ErrorSubsystem::Rendering);
    };
    const auto& limits = profile.limits;
    const rhi::IndexedTableReservation abi;
    if (!profile.supportsIndexedMaterialTable) {
        const auto& reason = profile.indexedTableFailure;
        return reason.requirement ? fail(reason.requirement, reason.required, reason.available)
                                  : fail("supportsIndexedMaterialTable", 1, 0);
    }
    if (versions == 0 || limits.indexedTableVersions < versions)
        return fail("indexedTableVersions", std::max(1U, versions), limits.indexedTableVersions);
    if (limits.maxIndexedFragmentSampledTextures < abi.sampledTextures)
        return fail("maxIndexedFragmentSampledTextures", abi.sampledTextures,
                    limits.maxIndexedFragmentSampledTextures);
    if (limits.maxIndexedFragmentSamplers < abi.samplers)
        return fail("maxIndexedFragmentSamplers", abi.samplers, limits.maxIndexedFragmentSamplers);
    if (limits.maxIndexedFragmentReadOnlyBuffers == 0)
        return fail("maxIndexedFragmentReadOnlyBuffers", 1, 0);
    if (limits.maxStorageBufferRange < abi.storageBufferBytes)
        return fail("maxStorageBufferRange", abi.storageBufferBytes, limits.maxStorageBufferRange);
    return Result<void>::Ok();
}

} // namespace

PipelineAssemblyServices::PipelineAssemblyServices(PipelineCreateDesc desc) noexcept
    : desc_(std::move(desc)) {}

auto PipelineAssemblyServices::PipelineId() const noexcept -> render::PipelineId {
    return kRenderPipelineId;
}

auto PipelineAssemblyServices::Desc() const noexcept -> const PipelineCreateDesc& {
    return desc_;
}

auto PipelineInstance::Create(PipelineCreateDesc desc)
    -> Result<std::unique_ptr<PipelineInstance>> {
    auto validation = ValidateCreateDesc(desc);
    if (validation.IsErr()) {
        return Result<std::unique_ptr<PipelineInstance>>::Err(std::move(validation).TakeError());
    }
    const auto& profile = desc.device.rhiDevice->GetFeatureProfile();
    DUCT_TRY(ValidateForwardMaterialTable(profile, profile.limits.indexedTableVersions));

    auto instance = std::unique_ptr<PipelineInstance>(new PipelineInstance());
    instance->device_ = desc.device;
    instance->sceneSource_ = desc.sceneSource;
    instance->environmentPolicy_ = desc.options.environmentPolicy;
    instance->preserveSceneDepth_ = desc.options.preserveSceneDepth;

    auto& rhiDevice = *desc.device.rhiDevice;
    auto failError = [&rhiDevice,
                      &instance](Error error) -> Result<std::unique_ptr<PipelineInstance>> {
        rhiDevice.WaitIdle();
        instance->DestroyOwners();
        return Result<std::unique_ptr<PipelineInstance>>::Err(std::move(error));
    };
    auto fail = [&](ErrorCode code,
                    std::string message) -> Result<std::unique_ptr<PipelineInstance>> {
        return failError(Error(code, std::move(message), ErrorSubsystem::Rendering));
    };

    const rhi::Format sceneDepthFormat = rhiDevice.GetPreferredDepthFormat();
    if (sceneDepthFormat == rhi::Format::Undefined) {
        return fail(ErrorCode::InvalidData,
                    "ForwardRenderPipeline requires a depth attachment format, but the device "
                    "supports none of the preferred depth formats");
    }

    const rhi::Backend backend = rhiDevice.GetBackend();
    using gpu_runtime::MaterialRowHandle;
    DUCT_TRY_ASSIGN(instance->indexedMaterialLayout_,
                    desc.device.gpuRuntime->EnsureIndexedMaterialTable(
                        MaterialRowHandle::kStride, MaterialRowHandle::kCapacity));
    shader::VariantKey sceneKey{
        .shader = shader::Id{"scene_renderer.forward"},
        .variant = "standard_pbr",
        .entryPoint = shader::EntryPointId{"main"},
    };
    shader::VariantKey skyboxKey{
        .shader = shader::Id{"scene_renderer.skybox"},
        .variant = "default",
        .entryPoint = shader::EntryPointId{"main"},
    };
    shader::VariantKey tonemapKey{
        .shader = shader::Id{"postprocess.tonemap"},
        .variant = "default",
        .entryPoint = shader::EntryPointId{"main"},
    };

    auto sceneVertPackage =
        desc.shaderLibrary.FindVariantStage(sceneKey, shader::Stage::Vertex, backend);
    if (sceneVertPackage.IsErr()) {
        return failError(std::move(sceneVertPackage).TakeError());
    }
    auto sceneFragPackage =
        desc.shaderLibrary.FindVariantStage(sceneKey, shader::Stage::Fragment, backend);
    if (sceneFragPackage.IsErr()) {
        return failError(std::move(sceneFragPackage).TakeError());
    }
    auto skyboxVertPackage =
        desc.shaderLibrary.FindVariantStage(skyboxKey, shader::Stage::Vertex, backend);
    if (skyboxVertPackage.IsErr()) {
        return failError(std::move(skyboxVertPackage).TakeError());
    }
    auto skyboxFragPackage =
        desc.shaderLibrary.FindVariantStage(skyboxKey, shader::Stage::Fragment, backend);
    if (skyboxFragPackage.IsErr()) {
        return failError(std::move(skyboxFragPackage).TakeError());
    }
    auto tonemapVertPackage =
        desc.shaderLibrary.FindVariantStage(tonemapKey, shader::Stage::Vertex, backend);
    if (tonemapVertPackage.IsErr()) {
        return failError(std::move(tonemapVertPackage).TakeError());
    }
    auto tonemapFragPackage =
        desc.shaderLibrary.FindVariantStage(tonemapKey, shader::Stage::Fragment, backend);
    if (tonemapFragPackage.IsErr()) {
        return failError(std::move(tonemapFragPackage).TakeError());
    }

    const shader::VariantKey irradiancePreviewKey{
        .shader = {"scene_renderer.irradiance_probe_preview"},
        .variant = "default",
        .entryPoint = {"main"}};
    auto irradiancePreviewVertex =
        desc.shaderLibrary.FindVariantStage(irradiancePreviewKey, shader::Stage::Vertex, backend);
    if (irradiancePreviewVertex.IsErr())
        return failError(std::move(irradiancePreviewVertex).TakeError());
    shader::Reflection sceneReflection;
    MergeShaderReflection(sceneReflection, sceneVertPackage.Unwrap().reflection);
    MergeShaderReflection(sceneReflection, sceneFragPackage.Unwrap().reflection);
    MergeShaderReflection(sceneReflection, irradiancePreviewVertex.Unwrap().reflection);
    const shader::PipelineLayoutDescriptor sceneLayout =
        shader::BuildPipelineLayoutDescriptor(sceneReflection);
    const shader::PipelineCacheCompatibilityReport sceneLayoutReport =
        shader::ValidatePipelineLayoutCompatibility(sceneReflection, sceneLayout);
    if (!sceneLayoutReport.compatible) {
        return fail(ErrorCode::InvalidData, "Forward shader reflection/layout mismatch: " +
                                                sceneLayoutReport.diagnostics.front());
    }

    auto materialBindings =
        MaterialBindings::Create(rhiDevice, *desc.device.gpuRuntime, sceneLayout);
    if (materialBindings.IsErr()) {
        return failError(std::move(materialBindings).TakeError());
    }
    instance->materialBindings_ = std::move(materialBindings).Unwrap();

    auto environment = Environment::Create(rhiDevice, *desc.device.gpuRuntime, sceneLayout);
    if (environment.IsErr()) {
        return failError(std::move(environment).TakeError());
    }
    instance->environment_ = std::move(environment).Unwrap();
    instance->localShaderLibrary_ = std::make_unique<shader::Library>(desc.shaderLibrary);

    instance->targetConfig_ = FrameTargetsConfig{
        .device = desc.device.rhiDevice,
        .gpuRuntime = desc.device.gpuRuntime,
        .output = desc.options.output,
        .sceneColorFormat = kSceneColorFormat,
        .sceneDepthFormat = sceneDepthFormat,
        .viewportColorFormat = desc.options.viewportColorFormat,
    };
    auto postChainConfig = instance->postChain_.Configure(postprocess::PostChainConfig{
        .gpuRuntime = desc.device.gpuRuntime,
        .tonemapVertexShader =
            {
                .format = tonemapVertPackage.Unwrap().bytecode.format,
                .bytecode = std::span<const std::byte>{tonemapVertPackage.Unwrap().bytecode.bytes},
                .entryPoint = tonemapVertPackage.Unwrap().entryPoint.value.c_str(),
                .debugName = "tonemap_vert",
            },
        .tonemapFragmentShader =
            {
                .format = tonemapFragPackage.Unwrap().bytecode.format,
                .bytecode = std::span<const std::byte>{tonemapFragPackage.Unwrap().bytecode.bytes},
                .entryPoint = tonemapFragPackage.Unwrap().entryPoint.value.c_str(),
                .debugName = "tonemap_frag",
            },
        .shaders = instance->localShaderLibrary_.get(),
    });
    if (postChainConfig.IsErr()) {
        return failError(std::move(postChainConfig).TakeError());
    }

    // Default geometry also loads prepass and clipped-shadow shaders after Create returns.
    auto geometry = GeometryPass::Create(
        rhiDevice, sceneVertPackage.Unwrap(), sceneFragPackage.Unwrap(),
        instance->materialBindings_->FrameLayout(),
        instance->materialBindings_->WireframeFrameLayout(), instance->environment_->Layout(),
        instance->targetConfig_.sceneColorFormat, instance->targetConfig_.sceneDepthFormat,
        sceneLayout.pushConstants, *instance->localShaderLibrary_, instance->indexedMaterialLayout_,
        desc.device.gpuRuntime->IndexedSelectorBuffer());
    if (geometry.IsErr()) {
        return failError(std::move(geometry).TakeError());
    }
    instance->geometry_ = std::move(geometry).Unwrap();

    auto sky = HdriSkyPass::Create(
        rhiDevice, skyboxVertPackage.Unwrap(), skyboxFragPackage.Unwrap(),
        instance->geometry_->PipelineLayout(), instance->targetConfig_.sceneColorFormat,
        instance->targetConfig_.sceneDepthFormat);
    if (sky.IsErr()) {
        return failError(std::move(sky).TakeError());
    }
    instance->sky_ = std::move(sky).Unwrap();
    auto previews = ReflectionProbePreviewPass::Create(
        rhiDevice, *desc.device.gpuRuntime, desc.shaderLibrary,
        instance->materialBindings_->FrameLayout(), instance->targetConfig_.sceneColorFormat,
        instance->targetConfig_.sceneDepthFormat);
    if (previews.IsErr())
        return failError(std::move(previews).TakeError());
    instance->reflectionProbePreviews_ = std::move(previews).Unwrap();
    auto irradiancePreviews = IrradianceProbePreviewPass::Create(
        rhiDevice, desc.shaderLibrary, instance->materialBindings_->FrameLayout(),
        instance->targetConfig_.sceneColorFormat, instance->targetConfig_.sceneDepthFormat);
    if (irradiancePreviews.IsErr())
        return failError(std::move(irradiancePreviews).TakeError());
    instance->irradianceProbePreviews_ = std::move(irradiancePreviews).Unwrap();

    auto objectMaskPass = IndexedObjectMaskPass::Create(IndexedObjectMaskPassCreateDesc{
        .device = &rhiDevice,
        .shaderLibrary = &desc.shaderLibrary,
    });
    if (objectMaskPass.IsErr()) {
        return failError(std::move(objectMaskPass).TakeError());
    }
    instance->objectMaskPass_ = std::move(objectMaskPass).Unwrap();

    auto targetInfoResult =
        rhiDevice.GetPresentationTargetInfo(desc.device.primaryPresentationTarget);
    if (targetInfoResult.IsErr()) {
        return failError(std::move(targetInfoResult).TakeError());
    }
    const auto targetInfo = targetInfoResult.Unwrap();
    const bool prewarm = rhiDevice.GetPipelineCacheStats().seededRecipes != 0;
    auto postPrepare = instance->postChain_.Prepare(
        desc.options.output == ViewportOutput::ViewportTexture
            ? instance->targetConfig_.viewportColorFormat
            : targetInfo.colorFormat,
        prewarm && desc.initialAntiAliasing == config::AntiAliasingMode::TAA);
    if (postPrepare.IsErr()) {
        return failError(std::move(postPrepare).TakeError());
    }
    if (prewarm) {
        auto warmed = instance->geometry_->PrewarmKnownPipelines();
        if (warmed.IsErr())
            return failError(std::move(warmed).TakeError());
    }

    instance->residency_ = std::make_unique<render_residency::Manager>(
        rhiDevice, *desc.device.gpuRuntime, instance->environment_->Layout(),
        desc.device.materialTextureReader);

    log::Write(log::Level::Info, kLogCategory, "Forward render pipeline created (%ux%u)",
               targetInfo.width, targetInfo.height);
    return Result<std::unique_ptr<PipelineInstance>>::Ok(std::move(instance));
}

PipelineInstance::~PipelineInstance() {
    Shutdown();
}

void PipelineInstance::DestroyOwners() noexcept {
    if (cameraMedium_.IsPrepared() && !device_.rhiDevice->IsDeviceLost()) {
        auto retired = device_.rhiDevice
                           ->IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                           "camera_medium_shutdown")
                           .AndThen([&](auto token) -> Result<void> {
                               for (auto& [id, view] : views_)
                                   DUCT_TRY(cameraMedium_.RetireView(view->medium, token));
                               return cameraMedium_.Destroy(token);
                           });
        if (retired.IsErr())
            Fatal("ForwardRenderPipeline", retired.GetError());
    }
    if (fogPass_.IsPrepared() && !device_.rhiDevice->IsDeviceLost()) {
        auto retired = device_.rhiDevice
                           ->IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                           "volumetric_fog_shutdown")
                           .AndThen([&](auto token) -> Result<void> {
                               for (auto& [id, view] : views_)
                                   DUCT_TRY(fogPass_.RetireView(view->volumetricFog, token));
                               return fogPass_.Destroy(token);
                           });
        if (retired.IsErr())
            Fatal("ForwardRenderPipeline", retired.GetError());
    }
    if (oceanPass_.IsPrepared() && !device_.rhiDevice->IsDeviceLost()) {
        auto retired =
            device_.rhiDevice
                ->IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "ocean_shutdown")
                .AndThen([&](auto token) { return oceanPass_.Destroy(token); });
        if (retired.IsErr())
            Fatal("ForwardRenderPipeline", retired.GetError());
    }
    if (physicalSky_.IsPrepared() && !device_.rhiDevice->IsDeviceLost()) {
        auto result = device_.rhiDevice
                          ->IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                          "physical_sky_shutdown")
                          .AndThen([&](auto token) -> Result<void> {
                              for (auto& [id, view] : views_)
                                  DUCT_TRY(physicalSky_.RetireView(view->physicalSky, token));
                              return physicalSky_.Destroy(token);
                          });
        if (result.IsErr())
            Fatal("ForwardRenderPipeline", result.GetError());
    }
    sceneUploads_.reset();
    previewUploads_.reset();
    residency_.reset();
    objectMaskPass_.reset();
    reflectionProbePreviews_.reset();
    irradianceProbePreviews_.reset();
    sky_.reset();
    if (device_.rhiDevice && !device_.rhiDevice->IsDeviceLost()) {
        for (auto& entry : localShadowPlaneSlots_)
            for (auto& slot : entry.second)
                if (auto retired = RetireLocalShadowPlaneSlot(slot); retired.IsErr())
                    Fatal("ForwardRenderPipeline", retired.GetError());
        if (temporal_.HasResources() || gtao_.IsPrepared() || contactShadows_.IsPrepared() ||
            lightShafts_.IsPrepared()) {
            auto retired =
                device_.rhiDevice
                    ->IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                    "forward_screen_space_shutdown")
                    .AndThen([&](auto token) -> Result<void> {
                        for (auto& [id, view] : views_) {
                            DUCT_TRY(
                                TemporalPass::Retire(*device_.gpuRuntime, view->temporal, token));
                            DUCT_TRY(GtaoPass::Retire(*device_.gpuRuntime, view->gtaoSlots, token));
                            DUCT_TRY(ContactShadowPass::Retire(*device_.gpuRuntime,
                                                               view->contactSlots, token));
                            DUCT_TRY(LightShaftPass::Retire(*device_.gpuRuntime,
                                                            view->lightShaftSlots, token));
                        }
                        DUCT_TRY(temporal_.Destroy(*device_.gpuRuntime, token));
                        DUCT_TRY(gtao_.Destroy(*device_.gpuRuntime, token));
                        DUCT_TRY(contactShadows_.Destroy(*device_.gpuRuntime, token));
                        return lightShafts_.Destroy(*device_.gpuRuntime, token);
                    });
            if (retired.IsErr())
                Fatal("ForwardRenderPipeline", retired.GetError());
        }
        for (auto& [id, view] : views_) {
            if (view->lightSlots.empty())
                continue;
            auto token = device_.rhiDevice->IssueCompletedRetirementToken(
                rhi::GpuQueueClass::Graphics, "local_light_shutdown");
            if (token.IsErr())
                Fatal("ForwardRenderPipeline", token.GetError().Message());
            for (auto& slot : view->lightSlots) {
                auto retired =
                    LightClusterProgram::Retire(*device_.gpuRuntime, slot, token.Unwrap());
                if (retired.IsErr())
                    Fatal("ForwardRenderPipeline", retired.GetError().Message());
            }
        }
        lightClusters_.Destroy(*device_.rhiDevice);
    }
    for (auto& geometry : clusteredGeometry_)
        geometry.reset();
    for (auto& geometry : lightmappedGeometry_)
        geometry.reset();
    geometry_.reset();
    localGeometry_.reset();
    if (clipPlaneLayout_.IsValid()) {
        device_.rhiDevice->DestroyBindGroupLayout(clipPlaneLayout_);
        clipPlaneLayout_.Reset();
    }
    localShaderLibrary_.reset();
    environment_.reset();
    materialBindings_.reset();
    postChain_.DestroyResourcesOrFatal();
    for (auto& [id, view] : views_) {
        view->targets.DestroyResourcesOrFatal();
    }
    views_.clear();
    activeViews_.clear();
    localShadowWorlds_.clear();
    localShadowPlaneSlots_.clear();
    localShadowHistory_.clear();
}

auto PipelineInstance::BeginFrame(const render::FrameBeginContext& context) -> Result<void> {
    DUCT_TRY(RetireDetachedShadowPlanes(), "Retiring detached world shadow planes");
    if (frameState_.State() != PipelineFrameState::Ready)
        return frameState_.BeginFrame();

    // D3D12 cannot destroy pipeline objects while frame command lists are recording.
    DUCT_TRY(oceanPass_.ReleaseUnusedPrograms());
    auto& gpu = *device_.gpuRuntime;
    gpu.RefreshMemoryBudgetIfDue(std::chrono::steady_clock::now());
    frameLocalBudget_ = gpu.GetLocalVramBudget();
    (void)residency_->ReleaseUnloadedResources(*device_.resourceRegistry, device_.assetRegistry);
    DUCT_TRY_ASSIGN([[maybe_unused]] auto eviction,
                    residency_->ApplyMemoryPressure(frameLocalBudget_, ++residencyFrameIndex_));
    DUCT_TRY(residency_->PublishMaterialMips(*device_.resourceRegistry, *device_.assetRegistry));
    DUCT_TRY(frameState_.BeginFrame());
    frameDiagnostics_.lightingPreviewUploadFailed = false;
    frameDiagnostics_.transientMemory.reset();
    activeFrameSerial_ = context.snapshot.serial;
    return Result<void>::Ok();
}

auto PipelineInstance::Extract(const render::ExtractContext& context) -> Result<void> {
    auto beginExtract = frameState_.BeginExtract();
    if (beginExtract.IsErr()) {
        return beginExtract;
    }
    auto prepare = PrepareGpuFrame(context.snapshot.serial);
    if (prepare.IsErr()) {
        if (frameSettings_.has_value()) {
            for (auto& view : frameSettings_->views) {
                view.objectMask = {};
            }
        }
        if (objectMaskPass_) {
            objectMaskPass_->ClearPublishedBindings();
        }
        frameDiagnostics_.objectMask = {};
        frameDiagnostics_.preparedGeometryCount = 0;
        return duct::PropagateError(std::move(prepare).TakeError(),
                                    "ForwardRenderPipeline extraction failed");
    }
    return frameState_.CompleteExtract();
}

auto PipelineInstance::BuildGraph(const render::GraphBuildContext& context) -> Result<void> {
    auto beginBuild = frameState_.BeginBuildGraph();
    if (beginBuild.IsErr()) {
        return beginBuild;
    }

    FrameGraphContext graphContext{
        .primaryPresentationTarget = device_.primaryPresentationTarget,
        .frameGraph = context.frameGraph,
        .frameResource = frameResource_,
        .acquiredPresentationTargets = context.acquiredPresentationTargets,
        .unavailablePresentationTargets = context.unavailablePresentationTargets,
        .failedPresentationTargets = context.failedPresentationTargets,
    };
    auto build = Result<void>::Ok();
    DUCT_TRY(AppendFrameUploads(context.frameGraph.GetBuilder()));
    indexedMaterialRecords_ = frame_graph::kInvalidResourceHandle;
    const auto usesMaterial = [](const auto* view) {
        return (std::holds_alternative<ViewLitShading>(view->settings.shading) &&
                (!view->draws.opaque.empty() || !view->draws.alphaTest.empty() ||
                 !view->draws.transparent.empty())) ||
               std::ranges::any_of(view->draws.shadowCasters, &DrawCommand::alphaMasked);
    };
    bool hasDirtyMaterialRows = false;
    if (std::ranges::any_of(activeViews_, usesMaterial)) {
        if (!frameResource_)
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Indexed material graph requires the active RHI frame context",
                                     ErrorSubsystem::Rendering);
        DUCT_TRY_ASSIGN(const auto buffers,
                        device_.gpuRuntime->GetIndexedVersionBuffers(*frameResource_));
        auto& builder = context.frameGraph.GetBuilder();
        using namespace frame_graph;
        indexedMaterialRecords_ = builder.ImportBuffer(
            "SceneMaterialRecords", buffers.records,
            {.sizeBytes = buffers.bytes,
             .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::TransferDst,
             .initialState = buffers.recordsInitialized ? rhi::ResourceState::ShaderRead
                                                        : rhi::ResourceState::Common,
             .importedOwnership = ImportedResourceOwnership::ExternalOwner,
             .lifetime = FrameResourceLifetime::ImportedPersistent});
        hasDirtyMaterialRows = buffers.hasDirtyRows;
        if (hasDirtyMaterialRows) {
            const auto staging =
                builder.ImportBuffer("SceneMaterialUpload", buffers.staging,
                                     {.sizeBytes = buffers.bytes,
                                      .usage = rhi::BufferUsage::TransferSrc,
                                      .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                      .initialState = rhi::ResourceState::CopySrc,
                                      .importedOwnership = ImportedResourceOwnership::ExternalOwner,
                                      .lifetime = FrameResourceLifetime::ImportedPersistent});
            DUCT_TRY(builder.BeginPass(
                "upload_scene_materials", PassType::Copy,
                [this](ExecuteContext& execute) -> Result<void> {
                    if (!indexedMaterialLease_)
                        return Result<void>::Err(
                            ErrorCode::InvalidState,
                            "Indexed material upload has no prepared frame version",
                            ErrorSubsystem::Rendering);
                    return device_.gpuRuntime->EncodeIndexedCopies(*indexedMaterialLease_,
                                                                   execute.commandList);
                },
                {.displayName = "Indexed material rows"}));
            DUCT_TRY(builder.Read(staging, rhi::ResourceState::CopySrc, FrameAccessStage::Transfer,
                                  FrameQueueIntent::Graphics));
            DUCT_TRY(builder.Write(indexedMaterialRecords_, rhi::ResourceState::CopyDst,
                                   FrameAccessStage::Transfer, FrameQueueIntent::Graphics));
        }
    }
    frameDiagnostics_.objectMask = {};
    for (const auto& [id, world] : localShadowWorlds_)
        if (world->casterView || (world->capture && !world->plan.grants.empty()))
            DUCT_TRY(AppendLocalShadowAtlas(context.frameGraph, id, world));
    shadowFallbacks_ = {};
    if (std::ranges::any_of(activeViews_, [](const auto* view) {
            return view->fogGrid.has_value() ||
                   (view->shadowsEnabled &&
                    (!view->csmEnabled || !view->localShadowsEnabled || !view->refractedShadow));
        })) {
        DUCT_TRY_ASSIGN(shadowFallbacks_,
                        materialBindings_->AppendShadowFallbacks(context.frameGraph.GetBuilder()));
    }
    for (auto* view : activeViews_) {
        auto ownerScope = context.frameGraph.GetBuilder().WithDefaultOwner(view->settings.owner);
        auto nameScope =
            context.frameGraph.GetBuilder().WithDisplayNamePrefix(view->settings.displayNamePrefix);
        auto retained =
            context.frameGraph.RetainExecutionOwner(views_.at(view->settings.outputId.value));
        if (retained.IsErr()) {
            build = std::move(retained);
            break;
        }
        if (view->preparingLocalShadows)
            continue;
        DUCT_TRY_ASSIGN(auto published,
                        sceneSource_->ReadFrame(context.snapshot.serial, view->settings.outputId));
        const auto& frame = published.get();
        build = AssembleFrameGraph(graphContext, *view, frame, hasDirtyMaterialRows);
        if (build.IsErr()) {
            break;
        }
        const auto& extraction = frame.scene.extraction;
        render::OutputContent content;
        content.skippedObjectCount = extraction.skippedNullMeshCount +
                                     extraction.skippedMissingMeshCount +
                                     extraction.skippedInvalidResourceCount;
        if (view->camera.hasActiveCamera) {
            std::unordered_set<ecs::EntityHandle, ecs::EntityHandle::Hash> objects;
            for (const auto& item : frame.visibility.items.GetItems()) {
                objects.insert(item.sourceRuntimeEntity);
            }
            content.drawnObjectCount = objects.size();
        }
        if (view->sceneLoading) {
            content.completeness = render::OutputCompleteness::Loading;
            content.drawnObjectCount = 0;
        } else if (!view->draws.pendingUploads && content.skippedObjectCount == 0 &&
                   content.drawnObjectCount != 0) {
            content.completeness = render::OutputCompleteness::Complete;
        }
        if (frame.scene.environment.usedFallback && view->environment.useImageBasedLighting &&
            (view->settings.indirectLightingView == render::IndirectLightingView::Normal ||
             view->settings.indirectLightingView == render::IndirectLightingView::IndirectOnly) &&
            !view->sceneLoading && view->camera.hasActiveCamera &&
            std::holds_alternative<ViewLitShading>(view->settings.shading) &&
            (!view->draws.opaque.empty() || !view->draws.alphaTest.empty() ||
             !view->draws.transparent.empty()))
            content.fallbackEnvironment = frame.scene.environment.resolvedEnvironment.assetId;
        view->content = std::move(content);
    }
    if (build.IsErr()) {
        if (frameSettings_.has_value()) {
            for (auto& view : frameSettings_->views) {
                view.objectMask = {};
            }
        }
        if (objectMaskPass_) {
            objectMaskPass_->ClearPublishedBindings();
        }
        frameDiagnostics_.objectMask = {};
        return duct::PropagateError(std::move(build).TakeError(),
                                    "ForwardRenderPipeline graph build failed");
    }
    return frameState_.CompleteBuildGraph();
}

auto PipelineInstance::EndFrame(const render::FrameEndContext& context) -> Result<void> {
    if (!activeFrameSerial_ || *activeFrameSerial_ != context.serial) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward EndFrame: serial does not identify the active frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto endFrame = frameState_.EndFrame(context.submitted);
    if (endFrame.IsErr()) {
        return endFrame;
    }
    activeFrameSerial_.reset();
    if (!context.submitted) {
        DUCT_TRY(CancelPreparedUploads());
    }
    if (context.submitted && !activeViews_.empty()) {
        firstSceneActivation_ = false;
    }
    if (context.submitted) {
        for (auto* view : activeViews_) {
            if (view->content &&
                view->content->completeness == render::OutputCompleteness::Complete)
                view->activatedScene = view->scene;
        }
    }
    auto& color = context.submitted ? frameDiagnostics_.submittedColorMaterials
                                    : frameDiagnostics_.canceledColorMaterials;
    color.serial = context.serial;
    color.views.clear();
    for (const auto* view : activeViews_) {
        if (view->draws.opaqueColor.colorDraws != 0)
            color.views.push_back({view->settings.outputId,
                                   render::MaterialColorPass::OpaqueAndMask,
                                   view->draws.opaqueColor});
        if (view->draws.transparentColor.colorDraws != 0)
            color.views.push_back({view->settings.outputId, render::MaterialColorPass::Transparent,
                                   view->draws.transparentColor});
    }
    const auto temporalToken = context.submitted ? device_.rhiDevice->LastSubmittedRetirementToken()
                                                 : rhi::GpuRetirementToken{};
    postChain_.EndFrame(context.submitted, temporalToken);
    physicalSky_.EndFrame(context.submitted);
    oceanPass_.EndFrame(context.submitted);
    for (auto& [id, view] : views_) {
        view->targets.EndFrame(context.submitted);
        physicalSky_.EndView(view->physicalSky, context.submitted);
        view->medium.EndFrame(context.submitted);
        view->volumetricFog.EndFrame(context.submitted);
        if (context.submitted)
            view->submittedSky = view->skyThisFrame;
        DUCT_TRY(TemporalPass::Finish(*device_.gpuRuntime, view->temporal,
                                      context.submitted ? context.serial : render::FrameSerial{},
                                      temporalToken));
        if (!context.submitted && view->activeLights && !device_.rhiDevice->IsDeviceLost() &&
            view->activeLights->computeSubmitted) {
            // A submitted producer is not an unsubmitted Graphics rollback. Its table may
            // still be released to Graphics; retire the whole slot on the submitted frontier.
            auto token = view->activeLights->lastUse;
            token.Include(device_.rhiDevice->LastSubmittedRetirementToken());
            DUCT_TRY(LightClusterProgram::Retire(*device_.gpuRuntime, *view->activeLights, token));
        } else if (!context.submitted && view->activeLights &&
                   view->activeLights->allocatedFrame != 0 && !device_.rhiDevice->IsDeviceLost()) {
            // This slot was allocated for an unsubmitted frame; it has no commands on the GPU.
            const rhi::GpuRetirementToken token = device_.rhiDevice->LastSubmittedRetirementToken();
            if (token.IsValid())
                DUCT_TRY(
                    LightClusterProgram::Retire(*device_.gpuRuntime, *view->activeLights, token));
        }
    }
    auto retire = RetireUnusedViews(context.submitted);
    ClearFramePublication();
    auto release = ReleaseQueuedTransientResources();
    if (retire.IsErr()) {
        auto error = std::move(retire).TakeError();
        if (release.IsErr()) {
            error = std::move(error).WithRelated(std::move(release).TakeError());
        }
        return Result<void>::Err(std::move(error));
    }
    return release;
}

void PipelineInstance::SetFrameResourceContext(
    std::optional<rhi::FrameResourceContext> context) noexcept {
    frameResource_ = context;
}

void PipelineInstance::OnFramebufferResized(std::uint32_t width, std::uint32_t height) {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return;
    }
    for (auto& [id, view] : views_) {
        const auto offscreenWidth = targetConfig_.output == ViewportOutput::Swapchain
                                        ? width
                                        : view->targets.OffscreenWidth();
        const auto offscreenHeight = targetConfig_.output == ViewportOutput::Swapchain
                                         ? height
                                         : view->targets.OffscreenHeight();
        view->targets.SetExtentsForResize(offscreenWidth, offscreenHeight, width, height);
    }
}

void PipelineInstance::Shutdown() {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return;
    }
    const bool deviceLost = device_.rhiDevice != nullptr && device_.rhiDevice->IsDeviceLost();
    if (device_.rhiDevice != nullptr && !deviceLost) {
        device_.rhiDevice->WaitIdle();
        if (indexedMaterialLease_)
            device_.gpuRuntime->CancelIndexedVersion(std::move(*indexedMaterialLease_));
    }
    indexedMaterialLease_.reset();
    if (transientPool_.has_value()) {
        if (ledgerSink_.has_value() && device_.rhiDevice != nullptr && !deviceLost) {
            auto token = device_.rhiDevice->IssueCompletedRetirementToken(
                rhi::GpuQueueClass::Graphics, "forward_transient_pool_shutdown");
            if (token.IsOk()) {
                transientPool_->Destroy(*device_.rhiDevice, *ledgerSink_, token.Unwrap());
            } else {
                DUCT_LOG_ERROR(kLogCategory,
                               "Forward transient pool shutdown token creation failed "
                               "(owner=%s, slots=%u, queued releases=%s): %s",
                               "ForwardRenderPipeline.transientPool", transientPool_->SlotCount(),
                               transientPool_->HasQueuedResources() ? "yes" : "no",
                               std::string(token.GetError().Message()).c_str());
                if (frameLifecycle_ != nullptr) {
                    auto unsubscribed = transientPool_->UnsubscribeFrom(*frameLifecycle_);
                    if (unsubscribed.IsErr()) {
                        DUCT_LOG_ERROR(
                            kLogCategory,
                            "Forward transient pool shutdown unsubscribe failed (owner=%s, "
                            "slots=%u): %s",
                            "ForwardRenderPipeline.transientPool", transientPool_->SlotCount(),
                            std::string(unsubscribed.GetError().Message()).c_str());
                    }
                }
            }
        } else {
            if (deviceLost) {
                DUCT_LOG_ERROR(kLogCategory,
                               "device lost: abandoning the transient pool without completed "
                               "retirement proof; unsubscribing and dropping the generation");
            }
            if (frameLifecycle_ != nullptr) {
                auto unsubscribed = transientPool_->UnsubscribeFrom(*frameLifecycle_);
                if (unsubscribed.IsErr()) {
                    DUCT_LOG_ERROR(
                        kLogCategory,
                        "Forward transient pool abandonment unsubscribe failed (owner=%s, "
                        "slots=%u): %s",
                        "ForwardRenderPipeline.transientPool", transientPool_->SlotCount(),
                        std::string(unsubscribed.GetError().Message()).c_str());
                }
            }
        }
        transientPool_.reset();
        ledgerSink_.reset();
        frameLifecycle_ = nullptr;
    }
    overlayPasses_.clear();
    activeFrameSerial_.reset();
    DestroyOwners();
    frameState_.Shutdown();
    log::Write(log::Level::Info, kLogCategory, "Forward render pipeline destroyed");
}

auto PipelineInstance::GetPersistentOutput(const render::OutputId& outputId) const noexcept
    -> std::optional<render::OutputTexture> {
    const auto it = views_.find(outputId.value);
    return it != views_.end() ? it->second->targets.PersistentOutput() : std::nullopt;
}

auto PipelineInstance::GetPublishedSceneColor(const render::OutputId& outputId) const noexcept
    -> std::optional<render::ColorGraphBinding> {
    const auto it = views_.find(outputId.value);
    if (it == views_.end())
        return std::nullopt;
    const auto& view = *it->second;
    auto color = view.targets.PublishedSceneColor();
    if (color && view.medium.frame.Active())
        color->texture.resource = view.medium.frame.composed;
    return color;
}

auto PipelineInstance::GetPublishedSceneDepth(const render::OutputId& outputId) const noexcept
    -> std::optional<render::DepthGraphBinding> {
    const auto it = views_.find(outputId.value);
    return it != views_.end() ? it->second->targets.PublishedSceneDepth() : std::nullopt;
}

auto PipelineInstance::GetPublishedSceneViewNormal(const render::OutputId& outputId) const noexcept
    -> std::optional<render::GraphTextureBinding> {
    const auto it = views_.find(outputId.value);
    return it != views_.end() ? it->second->targets.PublishedSceneViewNormal() : std::nullopt;
}

auto PipelineInstance::GetPublishedDisplayColor(const render::OutputId& outputId) const noexcept
    -> std::optional<render::ColorGraphBinding> {
    const auto it = views_.find(outputId.value);
    return it != views_.end() ? it->second->targets.PublishedDisplayColor() : std::nullopt;
}

auto PipelineInstance::PrepareLightmap(resource::Handle<resource::LightmapResource> handle)
    -> Result<bool> {
    DUCT_TRY_ASSIGN(const auto resource, device_.resourceRegistry->Get(handle));
    (void)resource;
    if (const auto* record = residency_->GetLightmap(handle);
        record && record->state == render_residency::State::Resident) {
        if (requestedLightmap_ == handle)
            requestedLightmap_ = {};
        return Result<bool>::Ok(true);
    }
    requestedLightmap_ = handle;
    return Result<bool>::Ok(false);
}

auto PipelineInstance::AcquireRayBuildMesh(resource::Handle<resource::MeshResource> handle)
    -> Result<render::RayBuildMeshLease> {
    DUCT_TRY_ASSIGN(const auto mesh, device_.resourceRegistry->Get(handle));
    return residency_->AcquireRayBuildMesh(handle, mesh.get());
}

auto PipelineInstance::GetMaterialStreamingMetrics() const noexcept
    -> render::MaterialStreamingMetrics {
    return residency_ ? residency_->Metrics().materialStreaming
                      : render::MaterialStreamingMetrics{};
}

auto PipelineInstance::GetFrameDiagnostics() const noexcept -> PipelineFrameDiagnostics {
    auto diagnostics = frameDiagnostics_;
    if (residency_ != nullptr) {
        // Owner-thread read of the residency manager's cached counters. The
        // caller receives a value copy and no reference to residency state.
        diagnostics.residency = residency_->Metrics();
        diagnostics.materialBindings = residency_->MaterialBindings();
    }
    return diagnostics;
}

auto PipelineInstance::GetOutputContent(const render::OutputId& outputId) const
    -> std::optional<render::OutputContent> {
    if (frameState_.State() != PipelineFrameState::GraphBuilt) {
        return std::nullopt;
    }
    const auto found = views_.find(outputId.value);
    return found != views_.end() ? found->second->content : std::nullopt;
}

void PipelineInstance::InvalidateFrameInputs() noexcept {
    ClearFramePublication();
    frameDiagnostics_.preparedGeometryCount = 0;
    frameDiagnostics_.objectMask = {};
}

auto PipelineInstance::RetireUnusedViews(bool submitted) -> Result<void> {
    if (!frameSettings_) {
        return Result<void>::Ok();
    }
    for (auto it = views_.begin(); it != views_.end();) {
        auto& view = *it->second;
        const bool active =
            std::any_of(frameSettings_->views.begin(), frameSettings_->views.end(),
                        [&](const auto& settings) { return settings.outputId.value == it->first; });
        if (!active && !submitted && view.temporal.committed.valid) {
            // An aborted view list cannot drop the last submitted temporal state.
            ++it;
            continue;
        }
        const bool retireLights =
            !view.lightSlots.empty() && (!active || view.lightInput.prefix.empty());
        if (active && !view.targets.HasReplacedTextures() && !retireLights) {
            ++it;
            continue;
        }
        auto token = view.lastSubmission;
        if (!token && retireLights) {
            const auto lastSubmitted = device_.rhiDevice->LastSubmittedRetirementToken();
            if (lastSubmitted.IsValid())
                token = lastSubmitted;
        }
        if (!token) {
            DUCT_TRY_ASSIGN(auto completed,
                            device_.rhiDevice->IssueCompletedRetirementToken(
                                rhi::GpuQueueClass::Graphics, "forward_view_retire"));
            token = completed;
        }
        DUCT_TRY(view.targets.RetireReplacedTextures(*token));
        if (retireLights) {
            for (auto& slot : view.lightSlots)
                DUCT_TRY(LightClusterProgram::Retire(*device_.gpuRuntime, slot, *token));
            view.lightSlots.clear();
            view.activeLights = nullptr;
        }
        if (!active) {
            DUCT_TRY(view.targets.RetireResources(*token));
            DUCT_TRY(TemporalPass::Retire(*device_.gpuRuntime, view.temporal, *token));
            DUCT_TRY(GtaoPass::Retire(*device_.gpuRuntime, view.gtaoSlots, *token));
            DUCT_TRY(ContactShadowPass::Retire(*device_.gpuRuntime, view.contactSlots, *token));
            DUCT_TRY(LightShaftPass::Retire(*device_.gpuRuntime, view.lightShaftSlots, *token));
            DUCT_TRY(materialBindings_->RetireView(view.settings.outputId, *token));
            DUCT_TRY(environment_->RetireView(view.settings.outputId, *token));
            DUCT_TRY(cameraMedium_.RetireView(view.medium, *token));
            DUCT_TRY(fogPass_.RetireView(view.volumetricFog, *token));
            DUCT_TRY(physicalSky_.RetireView(view.physicalSky, *token));
            DUCT_TRY(reflectionProbePreviews_->RetireView(view.settings.outputId, *token));
            DUCT_TRY(postChain_.RetireView(view.settings.outputId, *token));
            it = views_.erase(it);
        } else {
            ++it;
        }
    }
    device_.gpuRuntime->CollectRetired();
    return Result<void>::Ok();
}

void PipelineInstance::ClearFramePublication() noexcept {
    for (auto& [id, view] : views_) {
        view->targets.ClearPublishedGraphBindings();
        view->gtaoFrame = {};
        view->contactFrame = {};
        view->lightShaftFrame = {};
        view->screenVisibility = frame_graph::kInvalidResourceHandle;
        view->draws.opaque.clear();
        view->draws.alphaTest.clear();
        view->draws.transparent.clear();
        view->draws.geometry.clear();
        view->settings.reflectionShadows.reset();
        view->environment = {};
        view->content.reset();
    }
    frameSettings_.reset();
    activeViews_.clear();
    localShadowWorlds_.clear();
    if (objectMaskPass_) {
        objectMaskPass_->ClearPublishedBindings();
    }
}

auto PipelineInstance::SetFrameSettings(PipelineFrameSettings settings) -> Result<void> {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ForwardRenderPipelineInstance is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(config::ValidateTemporalAntiAliasing(settings.temporalAntiAliasing));
    frameSettings_ = std::move(settings);
    return Result<void>::Ok();
}

auto PipelineInstance::ConfigureOverlayPasses(render::OverlaySetDesc overlaySet) -> Result<void> {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ForwardRenderPipelineInstance is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (frameState_.State() != PipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ConfigureOverlayPasses requires no active frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!overlaySet.passes.empty() && targetConfig_.output != ViewportOutput::ViewportTexture) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward overlays require ViewportTexture output",
                                 ErrorSubsystem::Rendering);
    }
    auto valid = ValidateOverlaySet(overlaySet, preserveSceneDepth_);
    if (valid.IsErr()) {
        return valid;
    }
    if (frameLifecycle_ != nullptr) {
        auto drain = frameLifecycle_->DrainInFlightFrames();
        if (drain.IsErr()) {
            return duct::PropagateError(std::move(drain).TakeError(),
                                        "ConfigureOverlayPasses: prior submissions must retire");
        }
    }
    if (frameLifecycle_ == nullptr && !overlayPasses_.empty() && device_.rhiDevice != nullptr &&
        device_.rhiDevice->GetCompletedGpuProgress() <
            device_.rhiDevice->GetLastSubmittedGpuProgress()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "ConfigureOverlayPasses: pending GPU work requires a bound lifecycle",
            duct::ErrorSubsystem::Rendering);
    }
    overlayPasses_ = std::move(overlaySet.passes);
    return Result<void>::Ok();
}

auto PipelineInstance::ClearOverlayPasses() -> Result<void> {
    return ConfigureOverlayPasses({});
}

auto Pipeline::PipelineId() const noexcept -> render::PipelineId {
    return kRenderPipelineId;
}

auto Pipeline::CreateInstance(const render::PipelineCreateContext& context)
    -> Result<std::unique_ptr<render::PipelineInstance>> {
    if (context.pipelineId != kRenderPipelineId) {
        return Result<std::unique_ptr<render::PipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline CreateInstance received a mismatched pipeline id",
            duct::ErrorSubsystem::Rendering);
    }
    if (context.assemblyServices == nullptr) {
        return Result<std::unique_ptr<render::PipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline requires ForwardRenderPipelineAssemblyServices",
            duct::ErrorSubsystem::Rendering);
    }
    if (context.assemblyServices->PipelineId() != kRenderPipelineId) {
        return Result<std::unique_ptr<render::PipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline assembly services target a different pipeline",
            duct::ErrorSubsystem::Rendering);
    }
    const auto* services = dynamic_cast<const PipelineAssemblyServices*>(context.assemblyServices);
    if (services == nullptr) {
        return Result<std::unique_ptr<render::PipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline requires typed forward assembly services",
            duct::ErrorSubsystem::Rendering);
    }

    auto instance = PipelineInstance::Create(services->Desc());
    if (instance.IsErr()) {
        return Result<std::unique_ptr<render::PipelineInstance>>::Err(
            std::move(instance).TakeError());
    }
    std::unique_ptr<render::PipelineInstance> base = std::move(instance).Unwrap();
    return Result<std::unique_ptr<render::PipelineInstance>>::Ok(std::move(base));
}

} // namespace duct::render_pipeline_forward
