#include "scene_render_path_adapter.h"

#include "prepared_render_frame_cleanup.h"
#include "render_frame_resource_binding.h"
#include "rhi_frame_retirement_waiter.h"

#include "engine/camera/camera_system.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/platform/window.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace duct::app {

namespace {

constexpr log::Category kLogCategory{"SceneRenderPathAdapter"};
constexpr render::OwnerThreadToken kApplicationRenderOwner{1};
constexpr std::uint32_t kSceneFramesInFlight = 2;

[[nodiscard]] auto AvailableSceneCapabilities() -> std::vector<render::Capability> {
    return {
        render::Capability::SwapchainOutput,
        render::Capability::OffscreenOutput,
        render::Capability::ViewportTextureOutput,
        render::Capability::FrameGraphBuild,
    };
}

[[nodiscard]] auto BuildSceneOutputSet(EngineContext& context) -> Result<render::OutputSetDesc> {
    if (context.rhiDevice == nullptr) {
        return Result<render::OutputSetDesc>::Err(ErrorCode::InvalidData,
                                                  "Scene product setup requires an RHI device",
                                                  duct::ErrorSubsystem::Application);
    }

    auto targetInfoResult =
        context.rhiDevice->GetPresentationTargetInfo(context.primaryPresentationTarget);
    if (targetInfoResult.IsErr()) {
        return duct::PropagateError(std::move(targetInfoResult).TakeError(),
                                    "Scene product setup presentation target query failed");
    }
    const auto targetInfo = targetInfoResult.Unwrap();

    render::OutputSetDesc outputSet;
    outputSet.outputs.push_back(render::OutputDesc{
        .outputId = render::OutputId{"scene.swapchain"},
        .surfaceId = render::SurfaceId{"application.window.swapchain"},
        .kind = render::OutputKind::Swapchain,
        .format = targetInfo.colorFormat,
        .extent =
            render::Extent2D{
                .width = targetInfo.width,
                .height = targetInfo.height,
            },
        .extentPolicy = render::ViewportExtentPolicy::SameFrameLayoutResolved,
        .viewArray = {},
    });
    return Result<render::OutputSetDesc>::Ok(std::move(outputSet));
}

[[nodiscard]] auto ToRenderRuntimeContext(EngineContext& context) -> render_runtime::Context {
    return render_runtime::Context{
        .rhiDevice = context.rhiDevice,
        .primaryPresentationTarget = context.primaryPresentationTarget,
        .gpuRuntime = context.gpuRuntime,
        .vfs = context.vfs,
        .assetRegistry = context.assetRegistry,
        .resourceRegistry = context.resourceRegistry,
        .world = context.world,
        .sceneWorld = context.sceneWorld,
        .computeWorldTransforms = context.computeWorldTransforms,
        .cameraSystem = context.cameraSystem,
        .jobSystem = context.jobSystem,
        .materialTextureReader = context.materialTextureReader,
    };
}

} // namespace

struct SceneRenderPathAdapter::Impl {
    std::unique_ptr<render_runtime::Instance> renderRuntime;
    render::SetupDesc setupDesc;
    render::SetupValidationReport setupReport;
    RhiFrameRetirementWaiter retirementWaiter;
    std::optional<render::FrameLifecycle> lifecycle;
    std::optional<render::FrameToken> activeToken;
    std::optional<FrameResourceContext> activeFrameResource;
    std::optional<render::FrameSnapshot> activeSnapshot;
    render::FrameContext frameContext;
    render::FrameSerial activeSerial{};
    bool sceneLoading = false;
};

auto BuildSceneRenderSetupDesc(EngineContext& context) -> Result<render::SetupDesc> {
    auto outputSetResult = BuildSceneOutputSet(context);
    if (outputSetResult.IsErr()) {
        return Result<render::SetupDesc>::Err(std::move(outputSetResult).TakeError());
    }

    render::SetupDesc desc;
    desc.pipelineId = render_pipeline_forward::kRenderPipelineId;
    desc.outputSet = std::move(outputSetResult).Unwrap();
    desc.capabilityRequest.required = {
        render::Capability::SwapchainOutput,
        render::Capability::OffscreenOutput,
        render::Capability::FrameGraphBuild,
    };
    desc.framesInFlight = render::FramesInFlightConfig{
        .maxFramesInFlight = kSceneFramesInFlight,
        .cpuSubmitLead = 1,
    };
    desc.backPressurePolicy = render::FrameBackPressurePolicy::WaitForRetirement;
    desc.ownerThreadPolicy = render::OwnerThreadAccessPolicy::SingleOwnerThread;
    desc.pacing = render::FramePacingPolicy{
        .maxQueuedPresents = 1,
        .ownsInterpolationAlpha = false,
    };
    desc.setupName = "application_scene_product_forward";
    return Result<render::SetupDesc>::Ok(std::move(desc));
}

auto ValidateSceneRenderSetup(EngineContext& context) -> Result<render::SetupValidationReport> {
    return BuildSceneRenderSetupDesc(context).AndThen(
        [&](auto desc) { return render::ValidateSetupDesc(desc, AvailableSceneCapabilities()); });
}

SceneRenderPathAdapter::SceneRenderPathAdapter() noexcept = default;
SceneRenderPathAdapter::~SceneRenderPathAdapter() = default;

auto SceneRenderPathAdapter::Create(EngineContext& context, const std::string& shaderDir,
                                    config::TemporalAntiAliasingConfig temporalAntiAliasing)
    -> Result<std::unique_ptr<SceneRenderPathAdapter>> {
    auto setupDescResult = BuildSceneRenderSetupDesc(context);
    if (setupDescResult.IsErr()) {
        return Result<std::unique_ptr<SceneRenderPathAdapter>>::Err(
            std::move(setupDescResult).TakeError());
    }

    return Create(context, shaderDir, std::move(setupDescResult).Unwrap(),
                  render_runtime::EnvironmentPolicy::RequireActiveEnvironment,
                  temporalAntiAliasing);
}

auto SceneRenderPathAdapter::Create(EngineContext& context, const std::string& shaderDir,
                                    render::SetupDesc setupDesc,
                                    render_runtime::EnvironmentPolicy environmentPolicy,
                                    config::TemporalAntiAliasingConfig temporalAntiAliasing)
    -> Result<std::unique_ptr<SceneRenderPathAdapter>> {
    const auto& outputs = setupDesc.outputSet.outputs;
    const bool window =
        outputs.size() == 1 && outputs.front().kind == render::OutputKind::Swapchain;
    const bool textures = !outputs.empty() && std::ranges::all_of(outputs, [](const auto& output) {
        return output.kind == render::OutputKind::ViewportTexture;
    });
    if (!window && !textures) {
        return Result<std::unique_ptr<SceneRenderPathAdapter>>::Err(
            ErrorCode::InvalidData, "Scene adapter requires one swapchain or viewport textures",
            ErrorSubsystem::Application);
    }
    auto setupValidation = render::ValidateSetupDesc(setupDesc, AvailableSceneCapabilities());
    if (setupValidation.IsErr()) {
        return duct::PropagateError(std::move(setupValidation).TakeError(),
                                    "Scene product RenderSetup validation failed");
    }
    auto setupReport = std::move(setupValidation).Unwrap();

    auto shaderLibrary = shader::Library::LoadFromPackageRoot(shaderDir);
    if (shaderLibrary.IsErr()) {
        return duct::PropagateError(std::move(shaderLibrary).TakeError(),
                                    "Scene product shader library load failed");
    }
    auto shaderService = std::move(shaderLibrary).Unwrap();

    auto pipelineProvider = render_pipeline_forward_runtime::CreateForwardRuntimeProvider();
    render_runtime::PipelineRegistry pipelineRegistry;
    auto providerRegistration = pipelineRegistry.Register(std::move(pipelineProvider));
    if (providerRegistration.IsErr()) {
        return duct::PropagateError(std::move(providerRegistration).TakeError(),
                                    "Scene product forward provider registration failed");
    }

    auto runtimeContext = ToRenderRuntimeContext(context);
    auto sceneResult = render_runtime::Instance::Create(render_runtime::CreateDesc{
        .context = runtimeContext,
        .shaderLibrary = shaderService,
        .options =
            render_runtime::CreateOptions{
                .output = setupDesc.outputSet.outputs.front().kind == render::OutputKind::Swapchain
                              ? render_runtime::ViewportOutput::Swapchain
                              : render_runtime::ViewportOutput::ViewportTexture,
                .environmentPolicy = environmentPolicy},
        .pipelineId = setupDesc.pipelineId,
        .pipelineRegistry = &pipelineRegistry,
        .capabilities = setupReport.capabilities,
        .temporalAntiAliasing = temporalAntiAliasing,
    });
    if (sceneResult.IsErr()) {
        return duct::PropagateError(std::move(sceneResult).TakeError(),
                                    "Scene product forward runtime creation failed");
    }

    auto adapter = std::make_unique<SceneRenderPathAdapter>();
    adapter->impl_ = std::make_unique<Impl>();
    auto lifecycleResult = render::FrameLifecycle::Create(render::FrameLifecycleDesc{
        .framesInFlight = setupDesc.framesInFlight,
        .backPressurePolicy = setupDesc.backPressurePolicy,
        .ownerThreadPolicy = setupDesc.ownerThreadPolicy,
        .ownerToken = kApplicationRenderOwner,
        .retirementWaiter = &adapter->impl_->retirementWaiter,
    });
    if (lifecycleResult.IsErr()) {
        return duct::PropagateError(std::move(lifecycleResult).TakeError(),
                                    "Scene product RenderFrameLifecycle creation failed");
    }
    adapter->impl_->setupDesc = std::move(setupDesc);
    adapter->impl_->setupReport = std::move(setupReport);
    adapter->impl_->lifecycle = std::move(lifecycleResult).Unwrap();
    adapter->impl_->renderRuntime = std::move(sceneResult).Unwrap();

    auto bindLifecycle =
        adapter->impl_->renderRuntime->BindFrameLifecycle(*adapter->impl_->lifecycle);
    if (bindLifecycle.IsErr()) {
        return duct::PropagateError(std::move(bindLifecycle).TakeError(),
                                    "Scene product render runtime lifecycle binding failed");
    }

    DUCT_LOG_INFO(kLogCategory, "Scene product adapter created through RenderSetup");
    return Result<std::unique_ptr<SceneRenderPathAdapter>>::Ok(std::move(adapter));
}

auto SceneRenderPathAdapter::AttachWorld(const scene_renderer::RenderSceneWorldDesc& desc)
    -> Result<render::WorldId> {
    if (!impl_ || !impl_->renderRuntime) {
        return Result<render::WorldId>::Err(ErrorCode::NotInitialized,
                                            "Scene render path is not initialized",
                                            ErrorSubsystem::Application);
    }
    return impl_->renderRuntime->AttachWorld(desc);
}

auto SceneRenderPathAdapter::DetachWorld(render::WorldId id) -> Result<void> {
    if (!impl_ || !impl_->renderRuntime) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Scene render path is not initialized",
                                 ErrorSubsystem::Application);
    }
    return impl_->renderRuntime->DetachWorld(id);
}

auto SceneRenderPathAdapter::Name() const noexcept -> std::string_view {
    return "scene";
}

auto SceneRenderPathAdapter::Tick(EngineContext& engine) -> Result<void> {
    if (!impl_->activeSnapshot.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product Tick requires an active render frame snapshot",
                                 duct::ErrorSubsystem::Application);
    }
    std::vector<render_runtime::ViewRequest> views;
    views.reserve(impl_->activeSnapshot->outputSet.outputs.size());
    for (const auto& output : impl_->activeSnapshot->outputSet.outputs) {
        views.push_back({
            .outputId = output.outputId,
            .frameKind = render::FrameKind::Scene,
            .camera = render_runtime::ViewEcsCamera{},
            .extent = output.extent,
            .clearColor = rhi::ClearColor{},
            .environmentFallback = std::nullopt,
            .objectMask = {},
            .enableDepthNormalPrepass = true,
        });
    }
    return impl_->renderRuntime->Extract(*impl_->activeSnapshot, impl_->frameContext,
                                         std::move(views), engine.renderDeltaSeconds,
                                         engine.recordsFrameQueueBatches);
}

auto SceneRenderPathAdapter::BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> {
    if (!impl_->activeSnapshot.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product BuildFrameGraph requires an active snapshot",
                                 duct::ErrorSubsystem::Application);
    }
    const auto& output = impl_->activeSnapshot->outputSet.outputs.front();
    const auto* acquired =
        context.FindAcquiredPresentationTarget(context.engine.primaryPresentationTarget);
    if (output.kind == render::OutputKind::Swapchain && acquired != nullptr &&
        (output.extent.width != acquired->info.width ||
         output.extent.height != acquired->info.height)) {
        // Acquisition can apply a resize after projection, culling and light clusters were
        // prepared. Return the acquired image through the frame transaction and start afresh.
        context.swapchainResizeTransition = SwapchainResizeTransition{
            .snapshotExtent = output.extent,
            .acquiredExtent = {.width = acquired->info.width, .height = acquired->info.height},
        };
        return Result<void>::Ok();
    }
    std::optional<rhi::FrameResourceContext> frameResource;
    if (context.renderFrameResource.has_value()) {
        frameResource = rhi::FrameResourceContext{
            .frameSlot = context.renderFrameResource->frameSlot,
            .framesInFlight = context.renderFrameResource->framesInFlight,
            .frameSerial = context.renderFrameResource->frameSerial,
        };
    }
    render_runtime::FrameGraphContext sceneContext{
        .frameGraph = context.frameGraph,
        .frameResource = frameResource,
        .acquiredPresentationTargets = context.acquiredPresentationTargets,
        .unavailablePresentationTargets = context.unavailablePresentationTargets,
        .failedPresentationTargets = context.failedPresentationTargets,
    };
    DUCT_TRY(impl_->renderRuntime->BuildFrameGraph(*impl_->activeSnapshot, impl_->frameContext,
                                                   sceneContext));
    DUCT_TRY_ASSIGN(const auto content, impl_->renderRuntime->GetOutputContent(output.outputId));
    const bool loading = content && content->completeness == render::OutputCompleteness::Loading;
    if (loading != impl_->sceneLoading && !context.engine.windowTitle.empty()) {
        auto title = std::string(context.engine.windowTitle);
        if (loading)
            title += " - Loading scene...";
        DUCT_TRY(context.engine.window->SetTitle(title), "Updating the scene loading status");
    }
    impl_->sceneLoading = loading;
    if (output.kind == render::OutputKind::Swapchain) {
        return Result<void>::Ok();
    }
    // A viewport scene still uses the present-capable Application frame ring. Its small host
    // window has an independent presentation attachment; it never sets the scene view extent.
    if (acquired == nullptr || !context.renderFrameResource.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Scene viewport frame requires an acquired host target",
                                 ErrorSubsystem::Application);
    }
    DUCT_TRY_ASSIGN(auto target, context.frameGraph.GetBuilder().ImportPresentationTarget(
                                     "scene.host", acquired->target, acquired->info,
                                     {.frameSlot = context.renderFrameResource->frameSlot,
                                      .framesInFlight = context.renderFrameResource->framesInFlight,
                                      .frameSerial = context.renderFrameResource->frameSerial}));
    DUCT_TRY(context.frameGraph.GetBuilder().BeginPass(
        "scene_presentation", frame_graph::PassType::Graphics,
        [target, info = acquired->info](frame_graph::ExecuteContext& execute) -> Result<void> {
            DUCT_TRY_ASSIGN(auto presentation, execute.ResolvePresentationTarget(
                                                   target, frame_graph::FrameAccessIntent::Write));
            rhi::RenderingInfo rendering;
            rendering.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::PresentationTarget;
            rendering.colorAttachment.target.presentationTarget = presentation;
            rendering.colorAttachment.format = info.colorFormat;
            rendering.colorAttachment.loadOp = rhi::LoadOp::Clear;
            rendering.colorAttachment.storeOp = rhi::StoreOp::Store;
            rendering.colorAttachment.finalState = rhi::ResourceState::Present;
            rendering.renderWidth = info.width;
            rendering.renderHeight = info.height;
            rendering.transitionPolicy = rhi::RenderingTransitionPolicy::External;
            DUCT_TRY(execute.commandList.BeginRendering(rendering));
            return execute.commandList.EndRendering();
        }));
    return context.frameGraph.GetBuilder().SetColorAttachment(target, rhi::LoadOp::Clear,
                                                              rhi::StoreOp::Store);
}

void SceneRenderPathAdapter::OnFramebufferResized(EngineContext&, std::uint32_t width,
                                                  std::uint32_t height) {
    impl_->renderRuntime->OnFramebufferResized(width, height);
}

void SceneRenderPathAdapter::Shutdown(RenderPathShutdownContext context) {
    if (!impl_ || !impl_->renderRuntime) {
        return;
    }
    const bool deviceLost =
        context.engine.rhiDevice != nullptr && context.engine.rhiDevice->IsDeviceLost();
    const bool frameLifecycleLost =
        impl_->lifecycle.has_value() &&
        impl_->lifecycle->State() == render::FrameLifecycleState::DeviceLost;
    if (deviceLost || frameLifecycleLost) {
        // Device-lost close: GPU completion can no longer be proven, so abandon the frame
        // bookkeeping instead of aborting/waiting, and never request completion from a lost
        // device. AbandonDeviceLostFrames is only legal from DeviceLost, so a lost device enters
        // that state explicitly first. The owner shutdown below stays responsible for the
        // device-owned generation.
        const std::uint32_t abandonedFrames =
            impl_->lifecycle.has_value() ? impl_->lifecycle->InFlightCount() : 0U;
        bool lifecycleLost = frameLifecycleLost;
        if (deviceLost && !lifecycleLost && impl_->lifecycle.has_value()) {
            auto terminal = impl_->lifecycle->NotifyDeviceLost(
                "Scene product render path closed on a device that reported lost");
            if (terminal.IsErr()) {
                DUCT_LOG_WARN(kLogCategory,
                              "Scene product device-lost shutdown could not enter DeviceLost: %s",
                              std::string(terminal.GetError().Message()).c_str());
            } else {
                lifecycleLost = true;
            }
        }
        if (lifecycleLost) {
            auto abandoned = impl_->lifecycle->AbandonDeviceLostFrames();
            if (abandoned.IsErr()) {
                DUCT_LOG_WARN(kLogCategory,
                              "Scene product device-lost shutdown could not abandon frames: %s",
                              std::string(abandoned.GetError().Message()).c_str());
            }
        }
        impl_->activeToken.reset();
        impl_->activeSnapshot.reset();
        impl_->activeFrameResource.reset();
        DUCT_LOG_ERROR(kLogCategory,
                       "Scene product render path closed without GPU retirement (device lost=%s, "
                       "lifecycle DeviceLost=%s); abandoned in-flight frames=%u",
                       deviceLost ? "yes" : "no", lifecycleLost ? "yes" : "no", abandonedFrames);
    } else if (impl_->activeToken.has_value()) {
        auto abortResult = AbortFrame(render::FrameAbortReason::Shutdown);
        if (abortResult.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "Scene product shutdown abort failed: %s",
                          std::string(abortResult.GetError().Message()).c_str());
        }
    }
    impl_->renderRuntime->Shutdown();
    impl_->renderRuntime.reset();
}

auto SceneRenderPathAdapter::BeginFrame(EngineContext& engine) -> Result<void> {
    if (!impl_ || !impl_->lifecycle.has_value()) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Scene product lifecycle is not initialized",
                                 duct::ErrorSubsystem::Application);
    }
    if (impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product lifecycle already has an active frame",
                                 duct::ErrorSubsystem::Application);
    }
    impl_->retirementWaiter.SetDevice(engine.rhiDevice);
    impl_->activeFrameResource.reset();
    impl_->activeSnapshot.reset();
    impl_->frameContext = render::FrameContext{};

    auto& output = impl_->setupDesc.outputSet.outputs.front();
    if (output.kind == render::OutputKind::Swapchain) {
        DUCT_TRY_ASSIGN(auto refreshed, BuildSceneOutputSet(engine));
        output.extent = refreshed.outputs.front().extent;
        output.format = refreshed.outputs.front().format;
    }
    auto validation = render::ValidateSetupDesc(impl_->setupDesc, AvailableSceneCapabilities());
    if (validation.IsErr()) {
        return duct::PropagateError(std::move(validation).TakeError(),
                                    "Scene product per-frame setup validation failed");
    }
    impl_->setupReport = std::move(validation).Unwrap();

    auto tokenResult = impl_->lifecycle->BeginFrame(render::FrameBeginDesc{
        .kind = render::FrameKind::Scene,
        .ownerToken = kApplicationRenderOwner,
        .outputSet = impl_->setupDesc.outputSet,
    });
    if (tokenResult.IsErr()) {
        return Result<void>::Err(std::move(tokenResult).TakeError());
    }
    impl_->activeToken = std::move(tokenResult).Unwrap();
    auto serialResult = impl_->activeToken->GetFrameSerial();
    if (serialResult.IsErr()) {
        return Result<void>::Err(std::move(serialResult).TakeError());
    }
    impl_->activeSerial = serialResult.Unwrap();
    auto snapshotResult = render::CreateFrameSnapshot(render::FrameKind::Scene, impl_->activeSerial,
                                                      impl_->setupDesc.outputSet, 0.0, 0.0);
    if (snapshotResult.IsErr()) {
        return duct::PropagateError(std::move(snapshotResult).TakeError(),
                                    "Scene product frame snapshot creation failed");
    }
    impl_->activeSnapshot = std::move(snapshotResult).Unwrap();
    auto pipelineBegin =
        impl_->renderRuntime->BeginFrame(*impl_->activeSnapshot, *impl_->activeToken);
    if (pipelineBegin.IsErr()) {
        return duct::PropagateError(std::move(pipelineBegin).TakeError(),
                                    "Forward runtime BeginFrame failed");
    }
    return Result<void>::Ok();
}

auto SceneRenderPathAdapter::BindFrameResourceContext(FrameResourceContext context)
    -> Result<void> {
    const auto validation = ValidateFrameResourceBinding(FrameResourceBindingDesc{
        .ownerName = "Scene product",
        .activeToken = impl_->activeToken.has_value() ? &*impl_->activeToken : nullptr,
        .expectedFramesInFlight = impl_->setupDesc.framesInFlight.maxFramesInFlight,
        .context = context,
    });
    if (validation.IsErr()) {
        return validation;
    }
    impl_->activeFrameResource = context;
    return Result<void>::Ok();
}

auto SceneRenderPathAdapter::AcquireFrameOutputs(EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Scene product AcquireOutputs without active frame",
                                 duct::ErrorSubsystem::Application);
    }
    return impl_->lifecycle->AcquireOutputs(*impl_->activeToken);
}

auto SceneRenderPathAdapter::BeginFrameGraphBuild(EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Scene product BeginGraphBuild without active frame",
                                 duct::ErrorSubsystem::Application);
    }
    return impl_->lifecycle->BeginGraphBuild(*impl_->activeToken);
}

auto SceneRenderPathAdapter::AbortFrame(render::FrameAbortReason reason) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    const auto serial = impl_->activeSerial;
    auto abortResult = impl_->lifecycle->Abort(*impl_->activeToken, reason);
    auto pipelineEndResult = impl_->renderRuntime->EndFrame(serial, false);
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    if (abortResult.IsErr()) {
        auto error = std::move(abortResult).TakeError();
        if (pipelineEndResult.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(pipelineEndResult)
                    .TakeError()
                    .WithContext("Scene runtime EndFrame failed after lifecycle abort failure"));
        }
        auto terminal = impl_->lifecycle->NotifyDeviceLost(
            "Scene product render frame abort failed; the aborted frame cannot be safely reused");
        if (terminal.IsErr()) {
            error = std::move(error).WithRelated(std::move(terminal).TakeError().WithContext(
                "Scene product terminal lifecycle transition after frame abort failure"));
        }
        return Result<void>::Err(std::move(error));
    }
    auto retireResult = impl_->lifecycle->RetireFrame(serial);
    auto cancellationResult = impl_->lifecycle->CancelUnsubmittedFrame(serial);
    if (pipelineEndResult.IsErr()) {
        return pipelineEndResult;
    }
    if (retireResult.IsErr()) {
        return retireResult;
    }
    return cancellationResult;
}

auto SceneRenderPathAdapter::AbortPreparedFrame(render::FrameAbortReason reason) -> Result<void> {
    (void)reason;
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    std::vector<Error> cleanupFailures;
    auto pipelineEnd = impl_->renderRuntime->EndFrame(impl_->activeSerial, false);
    if (pipelineEnd.IsErr()) {
        cleanupFailures.push_back(
            std::move(pipelineEnd).TakeError().WithContext("Scene runtime EndFrame(false) failed"));
    }
    auto cleanup =
        detail::CompletePreparedFrameAbort(*impl_->lifecycle, impl_->activeSerial,
                                           std::move(cleanupFailures), "SceneRenderPathAdapter");
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    return cleanup;
}

auto SceneRenderPathAdapter::NotifySubmittedFrameDeviceLost(std::string_view message)
    -> Result<void> {
    if (impl_ && impl_->renderRuntime) {
        impl_->renderRuntime->InvalidateFrameInputs();
    }
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    auto notify = impl_->lifecycle->NotifyDeviceLost(std::string(message));
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    return notify;
}

auto SceneRenderPathAdapter::PrepareFrameSubmission() -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Scene product PrepareSubmission without active frame",
                                 duct::ErrorSubsystem::Application);
    }
    return impl_->lifecycle->PrepareSubmission(*impl_->activeToken);
}

auto SceneRenderPathAdapter::ConfirmFrameGpuSubmission() -> Result<void> {
    return impl_->lifecycle->ConfirmGpuSubmission(impl_->activeSerial);
}

auto SceneRenderPathAdapter::PresentFrame() -> Result<void> {
    return impl_->lifecycle->Present();
}

auto SceneRenderPathAdapter::RetireFrame() -> Result<void> {
    if (!impl_->activeFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Scene product RetireRenderFrame requires a bound RHI frame resource context",
            duct::ErrorSubsystem::Application);
    }
    const auto frameResource = *impl_->activeFrameResource;
    // Submission tracking has delivered the GPU token before EndFrame retires view resources.
    auto pipelineEnd = impl_->renderRuntime->EndFrame(impl_->activeSerial, true);
    auto retireResult = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    auto trackResult =
        impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, frameResource);
    if (pipelineEnd.IsErr()) {
        auto error = std::move(pipelineEnd).TakeError();
        if (retireResult.IsErr())
            error = std::move(error).WithRelated(std::move(retireResult).TakeError());
        if (trackResult.IsErr())
            error = std::move(error).WithRelated(std::move(trackResult).TakeError());
        return Result<void>::Err(std::move(error));
    }
    if (retireResult.IsErr()) {
        if (trackResult.IsErr()) {
            return Result<void>::Err(std::move(retireResult)
                                         .TakeError()
                                         .WithRelated(std::move(trackResult).TakeError()));
        }
        return retireResult;
    }
    return trackResult;
}

auto SceneRenderPathAdapter::CurrentFrameSlot() const -> Result<std::uint32_t> {
    if (!impl_ || !impl_->activeToken.has_value()) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidState,
                                          "Scene product frame slot requested without active frame",
                                          duct::ErrorSubsystem::Application);
    }
    if (!impl_->activeFrameResource.has_value()) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "Scene product frame slot requested before RHI frame resource context binding",
            duct::ErrorSubsystem::Application);
    }
    return Result<std::uint32_t>::Ok(impl_->activeFrameResource->frameSlot);
}

// ── IFramePhysicalizationPath ────────────────────────────────────────

auto SceneRenderPathAdapter::PhysicalizeFrameGraph(frame_graph::Graph& graph,
                                                   FrameResourceContext frameResource,
                                                   rhi::GpuRetirementToken rollbackToken)
    -> Result<frame_graph::Physicalization> {
    return impl_->renderRuntime->PhysicalizeFrameGraph(
        graph,
        rhi::FrameResourceContext{
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .frameSerial = frameResource.frameSerial,
        },
        rollbackToken);
}

auto SceneRenderPathAdapter::SubmitPhysicalizedFrame(FrameResourceContext frameResource,
                                                     rhi::GpuRetirementToken token)
    -> Result<void> {
    return impl_->renderRuntime->SubmitPhysicalizedFrame(
        rhi::FrameResourceContext{
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .frameSerial = frameResource.frameSerial,
        },
        token);
}

auto SceneRenderPathAdapter::AbortPhysicalizedFrame(FrameResourceContext frameResource,
                                                    rhi::GpuRetirementToken token) -> Result<void> {
    return impl_->renderRuntime->AbortPhysicalizedFrame(
        rhi::FrameResourceContext{
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .frameSerial = frameResource.frameSerial,
        },
        token);
}

} // namespace duct::app
