#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_physicalization_planner.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_transient_runtime/frame_graph_physicalize.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/scene_renderer/render_item.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/rendering/shader_system/shader_types.h"

#include <algorithm>
#include <memory>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>

namespace duct::render_pipeline_forward {

namespace {

constexpr std::uint32_t kRequiredPushConstantBytes = 64;
constexpr std::uint32_t kRequiredBindGroups = 3;
constexpr log::Category kLogCategory{"ForwardRenderPipeline"};

[[nodiscard]] auto ValidateOverlayPhase(render::RenderOverlayPhase phase) noexcept -> bool {
    switch (phase) {
    case render::RenderOverlayPhase::SceneColorBeforeTonemap:
    case render::RenderOverlayPhase::ViewportColorAfterTonemap:
        return true;
    }
    return false;
}

[[nodiscard]] auto ValidateOverlaySet(const render::RenderOverlaySetDesc& overlaySet,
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
        if (overlay.phases.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ConfigureOverlayPasses overlay pass '" + overlay.id +
                                         "' must declare at least one phase",
                                     duct::ErrorSubsystem::Rendering);
        }
        std::unordered_set<std::uint8_t> phases;
        for (const auto phase : overlay.phases) {
            if (!ValidateOverlayPhase(phase) ||
                !phases.insert(static_cast<std::uint8_t>(phase)).second) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "ConfigureOverlayPasses overlay pass '" + overlay.id +
                                             "' has an unsupported or duplicate phase",
                                         duct::ErrorSubsystem::Rendering);
            }
        }
        const auto hasPhase = [&overlay](render::RenderOverlayPhase phase) {
            return std::find(overlay.phases.begin(), overlay.phases.end(), phase) !=
                   overlay.phases.end();
        };
        if (overlay.writesSceneColor &&
            !hasPhase(render::RenderOverlayPhase::SceneColorBeforeTonemap)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ConfigureOverlayPasses scene-color writes require pre-tonemap participation",
                duct::ErrorSubsystem::Rendering);
        }
        const bool usesViewportColor = overlay.readsViewportColor || overlay.writesViewportColor;
        if (usesViewportColor != hasPhase(render::RenderOverlayPhase::ViewportColorAfterTonemap)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ConfigureOverlayPasses viewport-color access must match post-tonemap "
                "participation",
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

[[nodiscard]] auto ValidateForwardFeatureProfile(const rhi::RHIFeatureProfile& profile)
    -> Result<void> {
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

[[nodiscard]] auto ValidateForwardCreateDesc(const ForwardRenderPipelineCreateDesc& desc)
    -> Result<void> {
    if (desc.device.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires an RHI device",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto featureProfile = ValidateForwardFeatureProfile(desc.device.rhiDevice->GetFeatureProfile());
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

} // namespace

ForwardRenderPipelineAssemblyServices::ForwardRenderPipelineAssemblyServices(
    ForwardRenderPipelineCreateDesc desc) noexcept
    : desc_(std::move(desc)) {}

auto ForwardRenderPipelineAssemblyServices::PipelineId() const noexcept
    -> render::RenderPipelineId {
    return kForwardRenderPipelineId;
}

auto ForwardRenderPipelineAssemblyServices::Desc() const noexcept
    -> const ForwardRenderPipelineCreateDesc& {
    return desc_;
}

auto ForwardRenderPipelineInstance::Create(ForwardRenderPipelineCreateDesc desc)
    -> Result<std::unique_ptr<ForwardRenderPipelineInstance>> {
    auto validation = ValidateForwardCreateDesc(desc);
    if (validation.IsErr()) {
        return Result<std::unique_ptr<ForwardRenderPipelineInstance>>::Err(
            std::move(validation).TakeError());
    }

    auto instance =
        std::unique_ptr<ForwardRenderPipelineInstance>(new ForwardRenderPipelineInstance());
    instance->device_ = desc.device;
    instance->sceneSource_ = desc.sceneSource;
    instance->environmentPolicy_ = desc.options.environmentPolicy;
    instance->preserveSceneDepth_ = desc.options.preserveSceneDepth;

    auto& rhiDevice = *desc.device.rhiDevice;
    auto failError = [&rhiDevice, &instance](
                         Error error) -> Result<std::unique_ptr<ForwardRenderPipelineInstance>> {
        rhiDevice.WaitIdle();
        instance->DestroyOwners();
        return Result<std::unique_ptr<ForwardRenderPipelineInstance>>::Err(std::move(error));
    };
    auto fail = [&](ErrorCode code,
                    std::string message) -> Result<std::unique_ptr<ForwardRenderPipelineInstance>> {
        return failError(Error(code, std::move(message), ErrorSubsystem::Rendering));
    };

    const rhi::Format sceneDepthFormat = rhiDevice.GetPreferredDepthFormat();
    if (sceneDepthFormat == rhi::Format::Undefined) {
        return fail(ErrorCode::InvalidData,
                    "ForwardRenderPipeline requires a depth attachment format, but the device "
                    "supports none of the preferred depth formats");
    }

    const rhi::Backend backend = rhiDevice.GetBackend();
    shader::ShaderVariantKey sceneKey{
        .shader = shader::ShaderId{"scene_renderer.forward"},
        .variant = "standard_pbr",
        .entryPoint = shader::ShaderEntryPointId{"main"},
    };
    shader::ShaderVariantKey skyboxKey{
        .shader = shader::ShaderId{"scene_renderer.skybox"},
        .variant = "default",
        .entryPoint = shader::ShaderEntryPointId{"main"},
    };
    shader::ShaderVariantKey tonemapKey{
        .shader = shader::ShaderId{"postprocess.tonemap"},
        .variant = "default",
        .entryPoint = shader::ShaderEntryPointId{"main"},
    };

    auto sceneVertPackage =
        desc.shaderLibrary.FindVariantStage(sceneKey, shader::ShaderStage::Vertex, backend);
    if (sceneVertPackage.IsErr()) {
        return failError(std::move(sceneVertPackage).TakeError());
    }
    auto sceneFragPackage =
        desc.shaderLibrary.FindVariantStage(sceneKey, shader::ShaderStage::Fragment, backend);
    if (sceneFragPackage.IsErr()) {
        return failError(std::move(sceneFragPackage).TakeError());
    }
    auto skyboxVertPackage =
        desc.shaderLibrary.FindVariantStage(skyboxKey, shader::ShaderStage::Vertex, backend);
    if (skyboxVertPackage.IsErr()) {
        return failError(std::move(skyboxVertPackage).TakeError());
    }
    auto skyboxFragPackage =
        desc.shaderLibrary.FindVariantStage(skyboxKey, shader::ShaderStage::Fragment, backend);
    if (skyboxFragPackage.IsErr()) {
        return failError(std::move(skyboxFragPackage).TakeError());
    }
    auto tonemapVertPackage =
        desc.shaderLibrary.FindVariantStage(tonemapKey, shader::ShaderStage::Vertex, backend);
    if (tonemapVertPackage.IsErr()) {
        return failError(std::move(tonemapVertPackage).TakeError());
    }
    auto tonemapFragPackage =
        desc.shaderLibrary.FindVariantStage(tonemapKey, shader::ShaderStage::Fragment, backend);
    if (tonemapFragPackage.IsErr()) {
        return failError(std::move(tonemapFragPackage).TakeError());
    }

    shader::ShaderReflection sceneReflection;
    MergeForwardShaderReflection(sceneReflection, sceneVertPackage.Unwrap().reflection);
    MergeForwardShaderReflection(sceneReflection, sceneFragPackage.Unwrap().reflection);
    const shader::PipelineLayoutDescriptor sceneLayout =
        shader::BuildPipelineLayoutDescriptor(sceneReflection);
    const shader::PipelineCacheCompatibilityReport sceneLayoutReport =
        shader::ValidatePipelineLayoutCompatibility(sceneReflection, sceneLayout);
    if (!sceneLayoutReport.compatible) {
        return fail(ErrorCode::InvalidData, "Forward shader reflection/layout mismatch: " +
                                                sceneLayoutReport.diagnostics.front());
    }

    auto materialBindings =
        ForwardMaterialBindings::Create(rhiDevice, *desc.device.gpuRuntime, sceneLayout);
    if (materialBindings.IsErr()) {
        return failError(std::move(materialBindings).TakeError());
    }
    instance->materialBindings_ = std::move(materialBindings).Unwrap();

    auto environment = ForwardEnvironment::Create(rhiDevice, sceneLayout);
    if (environment.IsErr()) {
        return failError(std::move(environment).TakeError());
    }
    instance->environment_ = std::move(environment).Unwrap();

    auto frameTargetConfig = instance->frameTargets_.Configure(ForwardFrameTargetManagerConfig{
        .device = desc.device.rhiDevice,
        .gpuRuntime = desc.device.gpuRuntime,
        .output = desc.options.output,
        .sceneColorFormat = kForwardSceneColorFormat,
        .sceneDepthFormat = sceneDepthFormat,
        .viewportColorFormat = kForwardViewportColorFormat,
        .sceneColorClearValue = instance->clearColor_,
    });
    if (frameTargetConfig.IsErr()) {
        return failError(std::move(frameTargetConfig).TakeError());
    }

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
    });
    if (postChainConfig.IsErr()) {
        return failError(std::move(postChainConfig).TakeError());
    }

    auto geometry = ForwardGeometryPass::Create(
        rhiDevice, sceneVertPackage.Unwrap(), sceneFragPackage.Unwrap(),
        instance->materialBindings_->FrameLayout(), instance->materialBindings_->MaterialLayout(),
        instance->environment_->Layout(), instance->frameTargets_.SceneColorFormat(),
        instance->frameTargets_.SceneDepthFormat(), sceneLayout.pushConstants);
    if (geometry.IsErr()) {
        return failError(std::move(geometry).TakeError());
    }
    instance->geometry_ = std::move(geometry).Unwrap();

    auto sky = HdriSkyPass::Create(
        rhiDevice, skyboxVertPackage.Unwrap(), skyboxFragPackage.Unwrap(),
        instance->geometry_->PipelineLayout(), instance->frameTargets_.SceneColorFormat(),
        instance->frameTargets_.SceneDepthFormat());
    if (sky.IsErr()) {
        return failError(std::move(sky).TakeError());
    }
    instance->sky_ = std::move(sky).Unwrap();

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
    auto targetDesc = instance->frameTargets_.UpdateRenderTargets(
        targetInfo.width, targetInfo.height, targetInfo.width, targetInfo.height,
        targetInfo.colorFormat);
    if (targetDesc.IsErr()) {
        return failError(std::move(targetDesc).TakeError());
    }
    auto targetResult = instance->frameTargets_.EnsurePersistentTargets();
    if (targetResult.IsErr()) {
        return failError(std::move(targetResult).TakeError());
    }
    auto postPrepare = instance->postChain_.Prepare(instance->frameTargets_.DisplayOutputFormat());
    if (postPrepare.IsErr()) {
        return failError(std::move(postPrepare).TakeError());
    }

    instance->residency_ = std::make_unique<render_residency::RenderResidencyManager>(
        rhiDevice, *desc.device.gpuRuntime, instance->materialBindings_->MaterialLayout(),
        instance->environment_->Layout());

    log::Write(log::Level::Info, kLogCategory, "Forward render pipeline created (%ux%u)",
               instance->frameTargets_.OffscreenWidth(), instance->frameTargets_.OffscreenHeight());
    return Result<std::unique_ptr<ForwardRenderPipelineInstance>>::Ok(std::move(instance));
}

ForwardRenderPipelineInstance::~ForwardRenderPipelineInstance() {
    Shutdown();
}

void ForwardRenderPipelineInstance::DestroyOwners() noexcept {
    residency_.reset();
    objectMaskPass_.reset();
    sky_.reset();
    geometry_.reset();
    environment_.reset();
    materialBindings_.reset();
    postChain_.DestroyResourcesOrFatal();
    frameTargets_.DestroyResourcesOrFatal();
}

auto ForwardRenderPipelineInstance::BeginFrame(const render::RenderFrameBeginContext& context)
    -> Result<void> {
    auto begin = frameState_.BeginFrame();
    if (begin.IsOk()) {
        activeFrameSerial_ = context.snapshot.serial;
    }
    return begin;
}

auto ForwardRenderPipelineInstance::PrepareGpuFrame(render::RenderFrameSerial serial)
    -> Result<void> {
    frameDiagnostics_ = {};
    if (objectMaskPass_) {
        objectMaskPass_->ClearPublishedBindings();
    }
    if (geometry_) {
        geometry_->InvalidatePreparedDraws();
    }
    if (environment_) {
        environment_->Invalidate();
    }

    if (sceneSource_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "ForwardRenderPipeline is missing the scene source",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!frameSettings_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ForwardRenderPipeline requires frame settings before Extract",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (frameSettings_->serial != serial) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline frame settings serial does not match Extract",
            duct::ErrorSubsystem::Rendering);
    }

    auto frameResult = sceneSource_->ReadFrame(serial);
    if (frameResult.IsErr()) {
        return duct::PropagateError(std::move(frameResult).TakeError(),
                                    "ForwardRenderPipeline ReadFrame failed");
    }
    const auto& frame = frameResult.Unwrap().get();
    currentViewData_ = frame.view.camera;
    currentOutputId_ = frame.view.outputId;
    preparedExtent_ = frame.view.extent;
    frameDiagnostics_.extraction = frame.scene.extraction;

    auto targetInfoResult =
        device_.rhiDevice->GetPresentationTargetInfo(device_.primaryPresentationTarget);
    if (targetInfoResult.IsErr()) {
        return duct::PropagateError(std::move(targetInfoResult).TakeError(),
                                    "Forward presentation target query failed");
    }
    const auto targetInfo = targetInfoResult.Unwrap();
    auto targetDesc = frameTargets_.UpdateRenderTargets(frame.view.extent.width,
                                                        frame.view.extent.height, targetInfo.width,
                                                        targetInfo.height, targetInfo.colorFormat);
    if (targetDesc.IsErr()) {
        return targetDesc;
    }
    auto targetResult = frameTargets_.EnsurePersistentTargets();
    if (targetResult.IsErr()) {
        return targetResult;
    }
    auto postPrepare = postChain_.Prepare(frameTargets_.DisplayOutputFormat());
    if (postPrepare.IsErr()) {
        return postPrepare;
    }

    auto failGpu = [&](duct::Error error) -> Result<void> {
        ++frameDiagnostics_.hardGpuErrorCount;
        const auto& residencyMetrics = residency_->Metrics();
        frameDiagnostics_.materialEntryCount = residencyMetrics.residentMaterialCount;
        frameDiagnostics_.materialBindGroupCount = residencyMetrics.residentMaterialCount;
        frameDiagnostics_.materialResidentBytes =
            static_cast<std::size_t>(residencyMetrics.residentMaterialBytes);
        return Result<void>::Err(std::move(error));
    };

    auto uploadTransactionResult = residency_->BeginUploadTransaction();
    if (uploadTransactionResult.IsErr()) {
        return failGpu(std::move(uploadTransactionResult)
                           .TakeError()
                           .WithContext("Forward upload transaction begin failed"));
    }
    auto uploadTransaction = std::move(uploadTransactionResult).Unwrap();

    const auto items = currentViewData_.hasActiveCamera
                           ? frame.visibility.items.GetItems()
                           : std::span<const scene_renderer::RenderItem>{};
    auto drawCommandResult = geometry_->Prepare(items, currentViewData_.viewMatrix,
                                                *device_.assetRegistry, *device_.resourceRegistry,
                                                *residency_, frameDiagnostics_, &uploadTransaction);
    if (drawCommandResult.IsErr()) {
        return failGpu(std::move(drawCommandResult)
                           .TakeError()
                           .WithContext("Forward geometry prepare failed"));
    }

    auto environmentResult = environment_->Prepare(
        frame.scene.environment, environmentPolicy_, *device_.assetRegistry,
        *device_.resourceRegistry, *residency_, frameDiagnostics_, &uploadTransaction);
    if (environmentResult.IsErr()) {
        return failGpu(std::move(environmentResult).TakeError());
    }
    auto uploadSubmitResult = residency_->SubmitUploadTransaction(uploadTransaction);
    if (uploadSubmitResult.IsErr()) {
        return failGpu(std::move(uploadSubmitResult)
                           .TakeError()
                           .WithContext("Forward upload transaction submit failed"));
    }

    const auto& residencyMetrics = residency_->Metrics();
    frameDiagnostics_.materialEntryCount = residencyMetrics.residentMaterialCount;
    frameDiagnostics_.materialBindGroupCount = residencyMetrics.residentMaterialCount;
    frameDiagnostics_.materialResidentBytes =
        static_cast<std::size_t>(residencyMetrics.residentMaterialBytes);

    auto frameUniformsResult = BuildForwardFrameUniforms(
        currentViewData_, frame.scene.lighting, environment_->Prepared().useImageBasedLighting);
    if (frameUniformsResult.IsErr()) {
        return Result<void>::Err(std::move(frameUniformsResult).TakeError());
    }
    auto uploadUniforms = materialBindings_->UploadFrameUniforms(frameUniformsResult.Unwrap());
    if (uploadUniforms.IsErr()) {
        return Result<void>::Err(std::move(uploadUniforms).TakeError());
    }
    frameDiagnostics_.preparedGeometryCount =
        geometry_ != nullptr ? geometry_->PreparedGeometry().size() : 0;
    frameDiagnostics_.objectMask.requestedEntityCount =
        frameSettings_->objectMask.selectedSceneEntityIds.size();
    return Result<void>::Ok();
}

auto ForwardRenderPipelineInstance::Extract(const render::RenderExtractContext& context)
    -> Result<void> {
    auto beginExtract = frameState_.BeginExtract();
    if (beginExtract.IsErr()) {
        return beginExtract;
    }
    auto prepare = PrepareGpuFrame(context.snapshot.serial);
    if (prepare.IsErr()) {
        if (frameSettings_.has_value()) {
            frameSettings_->objectMask = {};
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

auto ForwardRenderPipelineInstance::AssembleFrameGraph(ForwardFrameGraphContext& context)
    -> Result<void> {
    if (!context.frameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Forward frame graph build requires an active RHI frame-resource context",
            duct::ErrorSubsystem::Rendering);
    }
    const rhi::AcquiredPresentationTarget* primaryTarget = nullptr;
    for (const auto& acquired : context.acquiredPresentationTargets) {
        if (acquired.target != context.primaryPresentationTarget) {
            continue;
        }
        if (primaryTarget != nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Forward frame graph build received duplicate primary target acquisitions",
                duct::ErrorSubsystem::Rendering);
        }
        primaryTarget = &acquired;
    }
    if (primaryTarget == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Forward frame graph build requires the explicitly acquired primary target",
            duct::ErrorSubsystem::Rendering);
    }

    const auto targetWidth =
        preparedExtent_.has_value() ? preparedExtent_->width : primaryTarget->info.width;
    const auto targetHeight =
        preparedExtent_.has_value() ? preparedExtent_->height : primaryTarget->info.height;
    auto targetDesc = frameTargets_.UpdateRenderTargets(
        targetWidth, targetHeight, primaryTarget->info.width, primaryTarget->info.height,
        primaryTarget->info.colorFormat);
    if (targetDesc.IsErr()) {
        return duct::PropagateError(std::move(targetDesc).TakeError(),
                                    "Forward acquired presentation target update failed");
    }
    auto targetResources = frameTargets_.EnsurePersistentTargets();
    if (targetResources.IsErr()) {
        return duct::PropagateError(std::move(targetResources).TakeError(),
                                    "Forward acquired presentation target resources failed");
    }
    auto postPrepare = postChain_.Prepare(frameTargets_.DisplayOutputFormat());
    if (postPrepare.IsErr()) {
        return duct::PropagateError(std::move(postPrepare).TakeError(),
                                    "Forward post chain prepare failed");
    }

    auto& builder = context.frameGraph.GetBuilder();
    const auto frameResource = *context.frameResource;
    const render::RenderGraphBindingIdentity graphIdentity{
        .frameSerial =
            frameSettings_.has_value() ? frameSettings_->serial : render::RenderFrameSerial{},
        .outputId = currentOutputId_,
    };
    auto declarationResult = frameTargets_.DeclareSceneTargets(builder, graphIdentity);
    if (declarationResult.IsErr()) {
        return declarationResult;
    }
    const auto publishedSceneColor = frameTargets_.PublishedSceneColor();
    const auto publishedSceneDepth = frameTargets_.PublishedSceneDepth();
    if (!publishedSceneColor.has_value() || !publishedSceneDepth.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward scene targets were not published after declaration",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto sceneColorResource = publishedSceneColor->texture.resource;
    const auto sceneDepthResource = publishedSceneDepth->texture.resource;
    const auto sceneColorFormat = publishedSceneColor->texture.format;
    const auto sceneDepthFormat = publishedSceneDepth->texture.format;
    const auto renderWidth = publishedSceneColor->texture.extent.width;
    const auto renderHeight = publishedSceneColor->texture.extent.height;
    const bool hasTransparentPass = geometry_->HasTransparentDraws();
    const bool hasOverlayPasses = !overlayPasses_.empty();
    const bool sceneDepthMustStore = hasTransparentPass || preserveSceneDepth_;

    auto scenePassResult = builder.BeginPass(
        "scene_color", frame_graph::PassType::Graphics,
        [this, hasTransparentPass, sceneDepthMustStore, sceneColorResource, sceneDepthResource,
         sceneColorFormat, sceneDepthFormat, renderWidth,
         renderHeight](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto sceneColor =
                ctx.ResolveTexture(sceneColorResource, frame_graph::FrameAccessIntent::Write);
            if (sceneColor.IsErr()) {
                return duct::PropagateError(std::move(sceneColor).TakeError(),
                                            "Forward SceneColor resolve failed");
            }
            auto sceneDepth =
                ctx.ResolveTexture(sceneDepthResource, frame_graph::FrameAccessIntent::Write);
            if (sceneDepth.IsErr()) {
                return duct::PropagateError(std::move(sceneDepth).TakeError(),
                                            "Forward SceneDepth resolve failed");
            }

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.colorAttachment.target.texture = sceneColor.Unwrap();
            renderingInfo.colorAttachment.format = sceneColorFormat;
            renderingInfo.colorAttachment.clearColor = clearColor_;
            if (hasTransparentPass) {
                renderingInfo.colorAttachment.finalState = rhi::ResourceState::ColorAttachment;
            } else {
                auto sceneColorFinalState = ctx.ResolveAttachmentFinalState(sceneColorResource);
                if (sceneColorFinalState.IsErr()) {
                    return duct::PropagateError(std::move(sceneColorFinalState).TakeError(),
                                                "Forward SceneColor final state resolve failed");
                }
                renderingInfo.colorAttachment.finalState = sceneColorFinalState.Unwrap();
            }
            renderingInfo.renderWidth = renderWidth;
            renderingInfo.renderHeight = renderHeight;
            renderingInfo.hasDepth = true;
            renderingInfo.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.depthAttachment.target.texture = sceneDepth.Unwrap();
            renderingInfo.depthAttachment.format = sceneDepthFormat;
            renderingInfo.depthAttachment.clearDepth = 1.0F;
            renderingInfo.depthAttachment.loadOp = rhi::LoadOp::Clear;
            renderingInfo.depthAttachment.storeOp =
                sceneDepthMustStore ? rhi::StoreOp::Store : rhi::StoreOp::DontCare;
            renderingInfo.depthAttachment.finalState = rhi::ResourceState::DepthWrite;
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
            if (renderBegin.IsErr()) {
                return renderBegin;
            }

            auto failInPass = [&ctx](Result<void> r) -> Result<void> {
                if (r.IsErr()) {
                    (void)ctx.commandList.EndRendering();
                }
                return r;
            };

            rhi::Viewport viewport{
                0.0F, 0.0F, static_cast<float>(renderWidth), static_cast<float>(renderHeight),
                0.0F, 1.0F};
            auto vpSet = ctx.commandList.SetViewport(viewport);
            if (vpSet.IsErr()) {
                return failInPass(vpSet);
            }
            rhi::ScissorRect scissor{0, 0, renderWidth, renderHeight};
            auto scSet = ctx.commandList.SetScissor(scissor);
            if (scSet.IsErr()) {
                return failInPass(scSet);
            }

            const auto& preparedEnvironment = environment_->Prepared();
            if (!preparedEnvironment.bindGroup.IsValid()) {
                return failInPass(Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Forward environment bind group was not resolved before rendering",
                    duct::ErrorSubsystem::Rendering));
            }

            auto frameBind = ctx.commandList.SetBindGroup(0, geometry_->PipelineLayout(),
                                                          materialBindings_->FrameBindGroup());
            if (frameBind.IsErr()) {
                return failInPass(frameBind);
            }
            auto environmentBind = ctx.commandList.SetBindGroup(2, geometry_->PipelineLayout(),
                                                                preparedEnvironment.bindGroup);
            if (environmentBind.IsErr()) {
                return failInPass(environmentBind);
            }

            if (preparedEnvironment.drawSkybox) {
                auto skyDraw = sky_->Record(ctx.commandList);
                if (skyDraw.IsErr()) {
                    return failInPass(skyDraw);
                }
            }

            auto geometryDraw = geometry_->RecordOpaqueAndAlphaTest(
                ctx.commandList, materialBindings_->FrameBindGroup(),
                preparedEnvironment.bindGroup);
            if (geometryDraw.IsErr()) {
                return failInPass(geometryDraw);
            }
            return ctx.commandList.EndRendering();
        });
    if (scenePassResult.IsErr()) {
        return scenePassResult;
    }
    auto sceneColorAttachment =
        builder.SetColorAttachment(sceneColorResource, rhi::LoadOp::Clear, rhi::StoreOp::Store);
    if (sceneColorAttachment.IsErr()) {
        return sceneColorAttachment;
    }
    auto sceneDepthAttachment = builder.SetDepthAttachment(
        sceneDepthResource, rhi::LoadOp::Clear,
        sceneDepthMustStore ? rhi::StoreOp::Store : rhi::StoreOp::DontCare);
    if (sceneDepthAttachment.IsErr()) {
        return sceneDepthAttachment;
    }

    if (hasTransparentPass) {
        auto transparentPassResult = builder.BeginPass(
            "scene_transparent", frame_graph::PassType::Graphics,
            [this, sceneColorResource, sceneDepthResource, sceneColorFormat, sceneDepthFormat,
             renderWidth, renderHeight](frame_graph::ExecuteContext& ctx) -> Result<void> {
                auto sceneColor =
                    ctx.ResolveTexture(sceneColorResource, frame_graph::FrameAccessIntent::Write);
                if (sceneColor.IsErr()) {
                    return duct::PropagateError(std::move(sceneColor).TakeError(),
                                                "Forward transparent SceneColor resolve failed");
                }
                auto sceneDepth =
                    ctx.ResolveTexture(sceneDepthResource, frame_graph::FrameAccessIntent::Read);
                if (sceneDepth.IsErr()) {
                    return duct::PropagateError(std::move(sceneDepth).TakeError(),
                                                "Forward transparent SceneDepth resolve failed");
                }

                rhi::RenderingInfo renderingInfo;
                renderingInfo.colorAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::Texture;
                renderingInfo.colorAttachment.target.texture = sceneColor.Unwrap();
                renderingInfo.colorAttachment.format = sceneColorFormat;
                renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Load;
                renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
                auto sceneColorFinalState = ctx.ResolveAttachmentFinalState(sceneColorResource);
                if (sceneColorFinalState.IsErr()) {
                    return duct::PropagateError(
                        std::move(sceneColorFinalState).TakeError(),
                        "Forward transparent SceneColor final state resolve failed");
                }
                renderingInfo.colorAttachment.finalState = sceneColorFinalState.Unwrap();
                renderingInfo.renderWidth = renderWidth;
                renderingInfo.renderHeight = renderHeight;
                renderingInfo.hasDepth = true;
                renderingInfo.depthAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::Texture;
                renderingInfo.depthAttachment.target.texture = sceneDepth.Unwrap();
                renderingInfo.depthAttachment.format = sceneDepthFormat;
                renderingInfo.depthAttachment.loadOp = rhi::LoadOp::Load;
                renderingInfo.depthAttachment.storeOp = rhi::StoreOp::None;
                renderingInfo.depthAttachment.finalState = rhi::ResourceState::DepthRead;
                renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

                auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
                if (renderBegin.IsErr()) {
                    return renderBegin;
                }
                auto failInPass = [&ctx](Result<void> r) -> Result<void> {
                    if (r.IsErr()) {
                        (void)ctx.commandList.EndRendering();
                    }
                    return r;
                };

                rhi::Viewport viewport{
                    0.0F, 0.0F, static_cast<float>(renderWidth), static_cast<float>(renderHeight),
                    0.0F, 1.0F};
                auto vpSet = ctx.commandList.SetViewport(viewport);
                if (vpSet.IsErr()) {
                    return failInPass(vpSet);
                }
                rhi::ScissorRect scissor{0, 0, renderWidth, renderHeight};
                auto scSet = ctx.commandList.SetScissor(scissor);
                if (scSet.IsErr()) {
                    return failInPass(scSet);
                }

                const auto& preparedEnvironment = environment_->Prepared();
                if (!preparedEnvironment.bindGroup.IsValid()) {
                    return failInPass(Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Forward environment bind group was not resolved before transparent "
                        "rendering",
                        duct::ErrorSubsystem::Rendering));
                }

                auto transparentDraw = geometry_->RecordTransparent(
                    ctx.commandList, materialBindings_->FrameBindGroup(),
                    preparedEnvironment.bindGroup);
                if (transparentDraw.IsErr()) {
                    return failInPass(transparentDraw);
                }
                return ctx.commandList.EndRendering();
            });
        if (transparentPassResult.IsErr()) {
            return transparentPassResult;
        }
        auto transparentColorAttachment =
            builder.SetColorAttachment(sceneColorResource, rhi::LoadOp::Load, rhi::StoreOp::Store);
        if (transparentColorAttachment.IsErr()) {
            return transparentColorAttachment;
        }
        auto transparentDepthAttachment = builder.SetDepthReadAttachment(
            sceneDepthResource, rhi::LoadOp::Load, rhi::StoreOp::None);
        if (transparentDepthAttachment.IsErr()) {
            return transparentDepthAttachment;
        }
    }

    std::optional<render::ObjectMaskBindings> producedObjectMask;
    if (objectMaskPass_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Forward object mask pass is not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!frameSettings_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward frame graph build requires this-frame settings",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto maskBuild = objectMaskPass_->Build(IndexedObjectMaskBuildDesc{
        .frameGraph = &context.frameGraph,
        .identity = graphIdentity,
        .extent = {.width = renderWidth, .height = renderHeight},
        .viewProjection = currentViewData_.viewProjectionMatrix,
        .preparedGeometry = geometry_ != nullptr ? geometry_->PreparedGeometry()
                                                 : std::span<const IndexedGeometryRecord>{},
        .request = frameSettings_->objectMask,
    });
    if (maskBuild.IsErr()) {
        frameDiagnostics_.objectMask = {};
        return duct::PropagateError(std::move(maskBuild).TakeError(),
                                    "Forward indexed object mask failed");
    }
    producedObjectMask = std::move(maskBuild).Unwrap();
    frameDiagnostics_.objectMask = objectMaskPass_->FrameDiagnostics();
    if (!producedObjectMask->valid) {
        producedObjectMask.reset();
    }

    std::optional<render::RenderOverlayFrameContext> overlayContext;
    if (hasOverlayPasses) {
        const bool overlayReadsSceneDepth = std::any_of(
            overlayPasses_.begin(), overlayPasses_.end(),
            [](const render::RenderOverlayPassDesc& desc) { return desc.readsSceneDepth; });
        if (overlayReadsSceneDepth && !preserveSceneDepth_) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Forward overlay passes require preserveSceneDepth",
                                     duct::ErrorSubsystem::Rendering);
        }
        overlayContext.emplace(render::RenderOverlayFrameContext{
            .frameGraph = context.frameGraph,
            .expectedIdentity = graphIdentity,
            .sceneColor = publishedSceneColor,
            .sceneDepth = publishedSceneDepth,
            .displayColor = std::nullopt,
            .objectMask = producedObjectMask,
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .viewMatrix = currentViewData_.viewMatrix,
            .projectionMatrix = currentViewData_.projectionMatrix,
            .viewProjectionMatrix = currentViewData_.viewProjectionMatrix,
            .cameraPosition = currentViewData_.cameraPosition,
        });
        for (const auto& overlayDesc : overlayPasses_) {
            auto retained = context.frameGraph.RetainExecutionOwner(overlayDesc.pass);
            if (retained.IsErr()) {
                return retained;
            }
            if (std::find(overlayDesc.phases.begin(), overlayDesc.phases.end(),
                          render::RenderOverlayPhase::SceneColorBeforeTonemap) ==
                overlayDesc.phases.end()) {
                continue;
            }
            auto overlayResult = overlayDesc.pass->Build(
                *overlayContext, render::RenderOverlayPhase::SceneColorBeforeTonemap);
            if (overlayResult.IsErr()) {
                return duct::PropagateError(std::move(overlayResult).TakeError(),
                                            "Forward overlay pass '" + overlayDesc.id + "' failed");
            }
        }
    }

    auto displayColorResult =
        frameTargets_.ImportDisplayOutput(builder, graphIdentity, frameResource, primaryTarget);
    if (displayColorResult.IsErr()) {
        frameTargets_.ClearPublishedGraphBindings();
        return Result<void>::Err(std::move(displayColorResult).TakeError());
    }
    const auto displayColor = displayColorResult.Unwrap();
    auto tonemapResult = postChain_.Build(context.frameGraph, *publishedSceneColor, displayColor);
    if (tonemapResult.IsErr()) {
        frameTargets_.ClearPublishedGraphBindings();
        return Result<void>::Err(std::move(tonemapResult).TakeError());
    }
    frameTargets_.NotePendingDisplayContent();
    if (overlayContext.has_value()) {
        overlayContext->displayColor = frameTargets_.PublishedDisplayColor();
        for (const auto& overlayDesc : overlayPasses_) {
            auto retained = context.frameGraph.RetainExecutionOwner(overlayDesc.pass);
            if (retained.IsErr()) {
                return retained;
            }
            if (std::find(overlayDesc.phases.begin(), overlayDesc.phases.end(),
                          render::RenderOverlayPhase::ViewportColorAfterTonemap) ==
                overlayDesc.phases.end()) {
                continue;
            }
            if (!overlayContext->displayColor.has_value()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Forward post-tonemap overlays require ViewportTexture output",
                    duct::ErrorSubsystem::Rendering);
            }
            if (overlayContext->displayColor->colorDomain !=
                render::RenderColorDomain::DisplayAcesUnorm) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Forward post-tonemap overlays require ViewportTexture output",
                    duct::ErrorSubsystem::Rendering);
            }
            auto overlayResult = overlayDesc.pass->Build(
                *overlayContext, render::RenderOverlayPhase::ViewportColorAfterTonemap);
            if (overlayResult.IsErr()) {
                return duct::PropagateError(std::move(overlayResult).TakeError(),
                                            "Forward overlay pass '" + overlayDesc.id + "' failed");
            }
        }
    }
    return Result<void>::Ok();
}

auto ForwardRenderPipelineInstance::BuildGraph(const render::RenderGraphBuildContext& context)
    -> Result<void> {
    auto beginBuild = frameState_.BeginBuildGraph();
    if (beginBuild.IsErr()) {
        return beginBuild;
    }

    ForwardFrameGraphContext graphContext{
        .primaryPresentationTarget = device_.primaryPresentationTarget,
        .frameGraph = context.frameGraph,
        .frameResource = frameResource_,
        .acquiredPresentationTargets = context.acquiredPresentationTargets,
        .unavailablePresentationTargets = context.unavailablePresentationTargets,
        .failedPresentationTargets = context.failedPresentationTargets,
    };
    auto build = AssembleFrameGraph(graphContext);
    if (build.IsErr()) {
        if (frameSettings_.has_value()) {
            frameSettings_->objectMask = {};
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

auto ForwardRenderPipelineInstance::EndFrame(const render::RenderFrameEndContext& context)
    -> Result<void> {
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
    ClearFramePublication();
    frameTargets_.EndFrame(context.submitted);
    return ReleaseQueuedTransientResources();
}

void ForwardRenderPipelineInstance::SetFrameResourceContext(
    std::optional<rhi::FrameResourceContext> context) noexcept {
    frameResource_ = context;
}

void ForwardRenderPipelineInstance::OnFramebufferResized(std::uint32_t width,
                                                         std::uint32_t height) {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return;
    }
    const std::uint32_t offscreenWidth =
        preparedExtent_.has_value() ? preparedExtent_->width : width;
    const std::uint32_t offscreenHeight =
        preparedExtent_.has_value() ? preparedExtent_->height : height;
    frameTargets_.SetExtentsForResize(offscreenWidth, offscreenHeight, width, height);
}

void ForwardRenderPipelineInstance::Shutdown() {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return;
    }
    if (device_.rhiDevice != nullptr) {
        device_.rhiDevice->WaitIdle();
    }
    if (transientPool_.has_value()) {
        if (ledgerSink_.has_value() && device_.rhiDevice != nullptr) {
            auto token =
                device_.rhiDevice->IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
                    rhi::GpuQueueClass::Graphics, "forward_transient_pool_shutdown");
            if (token.IsOk()) {
                transientPool_->Destroy(*device_.rhiDevice, *ledgerSink_, token.Unwrap());
            } else {
                DUCT_LOG_ERROR(kLogCategory,
                               "Forward transient pool shutdown token creation failed: %s",
                               std::string(token.GetError().Message()).c_str());
                if (frameLifecycle_ != nullptr) {
                    (void)transientPool_->UnsubscribeFrom(*frameLifecycle_);
                }
            }
        } else if (frameLifecycle_ != nullptr) {
            (void)transientPool_->UnsubscribeFrom(*frameLifecycle_);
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

auto ForwardRenderPipelineInstance::GetPersistentOutput() const noexcept
    -> std::optional<render::RenderOutputTexture> {
    return frameTargets_.PersistentOutput();
}

auto ForwardRenderPipelineInstance::GetPublishedSceneColor() const noexcept
    -> std::optional<render::RenderColorGraphBinding> {
    return frameTargets_.PublishedSceneColor();
}

auto ForwardRenderPipelineInstance::GetPublishedSceneDepth() const noexcept
    -> std::optional<render::RenderDepthGraphBinding> {
    return frameTargets_.PublishedSceneDepth();
}

auto ForwardRenderPipelineInstance::GetPublishedDisplayColor() const noexcept
    -> std::optional<render::RenderColorGraphBinding> {
    return frameTargets_.PublishedDisplayColor();
}

auto ForwardRenderPipelineInstance::GetFrameDiagnostics() const noexcept
    -> ForwardPipelineFrameDiagnostics {
    return frameDiagnostics_;
}

void ForwardRenderPipelineInstance::InvalidateFrameInputs() noexcept {
    ClearFramePublication();
    frameDiagnostics_.preparedGeometryCount = 0;
    frameDiagnostics_.objectMask = {};
}

void ForwardRenderPipelineInstance::ClearFramePublication() noexcept {
    frameTargets_.ClearPublishedGraphBindings();
    frameSettings_.reset();
    preparedExtent_.reset();
    currentOutputId_ = {};
    if (objectMaskPass_) {
        objectMaskPass_->ClearPublishedBindings();
    }
    if (geometry_) {
        geometry_->InvalidatePreparedDraws();
    }
    if (environment_) {
        environment_->Invalidate();
    }
}

auto ForwardRenderPipelineInstance::SetFrameSettings(ForwardPipelineFrameSettings settings)
    -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ForwardRenderPipelineInstance is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    frameSettings_ = settings;
    clearColor_ = settings.clearColor;
    frameTargets_.SetSceneColorClearValue(settings.clearColor);
    return Result<void>::Ok();
}

auto ForwardRenderPipelineInstance::ConfigureOverlayPasses(render::RenderOverlaySetDesc overlaySet)
    -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ForwardRenderPipelineInstance is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (frameState_.State() != ForwardPipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ConfigureOverlayPasses requires no active frame",
                                 duct::ErrorSubsystem::Rendering);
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

auto ForwardRenderPipelineInstance::ClearOverlayPasses() -> Result<void> {
    return ConfigureOverlayPasses({});
}

auto ForwardRenderPipelineInstance::PreparePhysicalizedFrame(
    const frame_graph::FrameGraphPhysicalization& physicalization) -> Result<void> {
    const auto publishedSceneColor = frameTargets_.PublishedSceneColor();
    if (!publishedSceneColor.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward physicalized frame has no published SceneColor binding",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto sceneColorResource = publishedSceneColor->texture.resource;
    const auto physicalSceneColor = physicalization.textureHandles.find(sceneColorResource);
    if (physicalSceneColor == physicalization.textureHandles.end() ||
        !physicalSceneColor->second.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Forward physicalized frame did not produce a valid SceneColor texture",
            duct::ErrorSubsystem::Rendering);
    }
    return postChain_.BindSceneColor(physicalSceneColor->second);
}

auto ForwardRenderPipelineInstance::BindFrameLifecycle(render::RenderFrameLifecycle& lifecycle)
    -> Result<void> {
    if (frameState_.State() != ForwardPipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward lifecycle binding requires an idle pipeline",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (lifecycle.CpuSubmitLead() != 1) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward shared frame resources require cpuSubmitLead=1",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (frameLifecycle_ == &lifecycle) {
        return Result<void>::Ok();
    }
    if (frameLifecycle_ != nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline transient pool is already bound to a lifecycle",
            duct::ErrorSubsystem::Rendering);
    }
    if (!transientPool_.has_value()) {
        transientPool_.emplace();
    }
    auto subscribe = transientPool_->SubscribeTo(lifecycle);
    if (subscribe.IsErr()) {
        return duct::PropagateError(std::move(subscribe).TakeError(),
                                    "ForwardRenderPipeline transient pool lifecycle subscription "
                                    "failed");
    }
    frameLifecycle_ = &lifecycle;
    return Result<void>::Ok();
}

auto ForwardRenderPipelineInstance::EnsureTransientRuntime(rhi::FrameResourceContext frameResource)
    -> Result<void> {
    if (device_.gpuRuntime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline physicalization requires GpuRuntime",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!ledgerSink_.has_value()) {
        ledgerSink_.emplace(*device_.gpuRuntime);
    }
    if (!transientPool_.has_value()) {
        transientPool_.emplace();
    }
    if (transientPool_->SlotCount() == 0) {
        auto init = transientPool_->Initialize(frameResource.framesInFlight, {});
        if (init.IsErr()) {
            return duct::PropagateError(std::move(init).TakeError(),
                                        "ForwardRenderPipeline transient pool init failed");
        }
    } else if (transientPool_->SlotCount() != frameResource.framesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline frame resource framesInFlight changed after transient pool "
            "initialization",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto ForwardRenderPipelineInstance::ReleaseQueuedTransientResources() -> Result<void> {
    if (!transientPool_.has_value() || !transientPool_->HasQueuedResources()) {
        return Result<void>::Ok();
    }
    if (device_.rhiDevice == nullptr || !ledgerSink_.has_value() ||
        !queuedReleaseToken_.has_value()) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "Forward queued transient release requires the RHI device, ledger sink, and its "
            "creation-time rollback token",
            duct::ErrorSubsystem::Rendering);
    }
    auto released = transientPool_->ReleaseQueuedResources(*device_.rhiDevice, *ledgerSink_,
                                                           *queuedReleaseToken_);
    if (released.IsErr()) {
        return duct::PropagateError(std::move(released).TakeError(),
                                    "Forward queued transient resource release");
    }
    queuedReleaseToken_.reset();
    return Result<void>::Ok();
}

auto ForwardRenderPipelineInstance::PhysicalizeFrameGraph(frame_graph::FrameGraph& graph,
                                                          rhi::FrameResourceContext frameResource,
                                                          rhi::GpuRetirementToken rollbackToken)
    -> Result<frame_graph::FrameGraphPhysicalization> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            ErrorCode::NotInitialized, "Forward physicalization: pipeline is shut down",
            duct::ErrorSubsystem::Rendering);
    }
    if (const auto color = frameTargets_.PublishedSceneColor(); color.has_value()) {
        auto origin = render::ValidateGraphTextureMatchesBinding(graph.GetBuilder(), color->texture,
                                                                 "SceneColor");
        if (origin.IsErr()) {
            return duct::PropagateError(
                std::move(origin).TakeError(),
                "Forward physicalization requires the published SceneColor graph");
        }
    }
    auto planResult = graph.GetCompilePlan();
    if (planResult.IsErr()) {
        return duct::PropagateError(
            std::move(planResult).TakeError(),
            "ForwardRenderPipeline physicalization requires a compiled frame graph");
    }
    const auto& compilePlan = planResult.Unwrap().get();
    frame_graph::FrameGraphTransientBudgetInput budget{
        .transientBudgetBytes = 0,
        .enableAliasing = true,
        .debugNamePrefix = "forward_transient",
    };
    auto physicalizationPlan =
        frame_graph::BuildPhysicalizationPlan(compilePlan, *device_.rhiDevice, budget);
    if (physicalizationPlan.IsErr()) {
        return duct::PropagateError(std::move(physicalizationPlan).TakeError(),
                                    "ForwardRenderPipeline BuildPhysicalizationPlan failed");
    }
    const auto& plan = physicalizationPlan.Unwrap();
    if (plan.aliasGroups.empty() && plan.allocations.empty()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Ok({});
    }

    auto ensure = EnsureTransientRuntime(frameResource);
    if (ensure.IsErr()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(std::move(ensure).TakeError());
    }

    render_transient_runtime::PhysicalizePolicy policy{
        .enablePhysicalAliasing = true,
        .replaceIncompatibleCachedSlot = true,
        .deferRhiResourceRelease = true,
        .debugNamePrefix = "forward_transient",
    };
    if (!rollbackToken.IsValid()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline physicalization requires a valid rollback token",
            duct::ErrorSubsystem::Rendering);
    }
    auto result = render_transient_runtime::Physicalize(
        compilePlan, plan, *transientPool_, *device_.rhiDevice, *ledgerSink_,
        render::RenderFrameSlot{.value = frameResource.frameSlot}, rollbackToken, policy);
    if (result.IsErr()) {
        if (transientPool_->HasQueuedResources()) {
            queuedReleaseToken_ = rollbackToken;
        }
        return duct::PropagateError(std::move(result).TakeError(),
                                    "ForwardRenderPipeline Physicalize failed");
    }
    if (transientPool_->HasQueuedResources()) {
        queuedReleaseToken_ = rollbackToken;
    }
    auto physicalization = std::move(result).Unwrap().physicalization;
    auto prepare = PreparePhysicalizedFrame(physicalization);
    if (prepare.IsErr()) {
        auto error = std::move(prepare).TakeError().WithContext(
            "ForwardRenderPipeline physicalized frame preparation failed");
        auto abort = transientPool_->QueueAbortSlotResourcesForRelease(
            render::RenderFrameSlot{.value = frameResource.frameSlot}, *ledgerSink_, rollbackToken);
        if (transientPool_->HasQueuedResources()) {
            queuedReleaseToken_ = rollbackToken;
        }
        if (abort.IsErr()) {
            error = std::move(error).WithRelated(std::move(abort).TakeError().WithContext(
                "ForwardRenderPipeline physicalized frame deferred rollback failed"));
        }
        return Result<frame_graph::FrameGraphPhysicalization>::Err(std::move(error));
    }
    return Result<frame_graph::FrameGraphPhysicalization>::Ok(std::move(physicalization));
}

auto ForwardRenderPipelineInstance::SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                                            rhi::GpuRetirementToken token)
    -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Forward SubmitPhysicalizedFrame: pipeline is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!token.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline SubmitPhysicalizedFrame requires a valid GPU retirement token",
            duct::ErrorSubsystem::Rendering);
    }
    if (!transientPool_.has_value() || transientPool_->SlotCount() == 0) {
        return Result<void>::Ok();
    }
    if (!ledgerSink_.has_value()) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "ForwardRenderPipeline SubmitPhysicalizedFrame requires an initialized ledger sink",
            duct::ErrorSubsystem::Rendering);
    }
    return transientPool_->Submit(render::RenderFrameSlot{.value = frameResource.frameSlot},
                                  *ledgerSink_, token);
}

auto ForwardRenderPipelineInstance::AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                                           rhi::GpuRetirementToken token)
    -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Forward AbortPhysicalizedFrame: pipeline is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!token.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline AbortPhysicalizedFrame requires a valid GPU retirement token",
            duct::ErrorSubsystem::Rendering);
    }
    if (!transientPool_.has_value() || transientPool_->SlotCount() == 0) {
        return Result<void>::Ok();
    }
    if (!ledgerSink_.has_value()) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "ForwardRenderPipeline AbortPhysicalizedFrame requires an initialized ledger sink",
            duct::ErrorSubsystem::Rendering);
    }
    frameTargets_.EndFrame(false);
    return transientPool_->AbortSlotResources(
        render::RenderFrameSlot{.value = frameResource.frameSlot}, *device_.rhiDevice, *ledgerSink_,
        token);
}

auto ForwardRenderPipeline::PipelineId() const noexcept -> render::RenderPipelineId {
    return kForwardRenderPipelineId;
}

auto ForwardRenderPipeline::CreateInstance(const render::RenderPipelineCreateContext& context)
    -> Result<std::unique_ptr<render::RenderPipelineInstance>> {
    if (context.pipelineId != kForwardRenderPipelineId) {
        return Result<std::unique_ptr<render::RenderPipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline CreateInstance received a mismatched pipeline id",
            duct::ErrorSubsystem::Rendering);
    }
    if (context.assemblyServices == nullptr) {
        return Result<std::unique_ptr<render::RenderPipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline requires ForwardRenderPipelineAssemblyServices",
            duct::ErrorSubsystem::Rendering);
    }
    if (context.assemblyServices->PipelineId() != kForwardRenderPipelineId) {
        return Result<std::unique_ptr<render::RenderPipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline assembly services target a different pipeline",
            duct::ErrorSubsystem::Rendering);
    }
    const auto* services =
        dynamic_cast<const ForwardRenderPipelineAssemblyServices*>(context.assemblyServices);
    if (services == nullptr) {
        return Result<std::unique_ptr<render::RenderPipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline requires typed forward assembly services",
            duct::ErrorSubsystem::Rendering);
    }

    auto instance = ForwardRenderPipelineInstance::Create(services->Desc());
    if (instance.IsErr()) {
        return Result<std::unique_ptr<render::RenderPipelineInstance>>::Err(
            std::move(instance).TakeError());
    }
    std::unique_ptr<render::RenderPipelineInstance> base = std::move(instance).Unwrap();
    return Result<std::unique_ptr<render::RenderPipelineInstance>>::Ok(std::move(base));
}

} // namespace duct::render_pipeline_forward
