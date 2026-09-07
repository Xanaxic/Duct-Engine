#include "app_scene_render_path_adapter.h"

#include "prepared_render_frame_cleanup.h"
#include "render_frame_resource_binding.h"
#include "rhi_frame_retirement_waiter.h"

#include "engine/camera/camera_system.h"
#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace duct::app {

namespace {

constexpr log::Category kLogCategory{"AppSceneRenderPathAdapter"};
constexpr render::OwnerThreadToken kApplicationRenderOwner{1};
constexpr std::uint32_t kAppSceneFramesInFlight = 2;

[[nodiscard]] auto AvailableSceneProductCapabilities() -> std::vector<render::RenderCapability> {
    return {
        render::RenderCapability::SwapchainOutput,
        render::RenderCapability::OffscreenOutput,
        render::RenderCapability::FrameGraphBuild,
    };
}

[[nodiscard]] auto BuildSceneProductOutputSet(EngineContext& context)
    -> Result<render::RenderOutputSetDesc> {
    if (context.rhiDevice == nullptr) {
        return Result<render::RenderOutputSetDesc>::Err(
            ErrorCode::InvalidData, "Scene product setup requires an RHI device",
            duct::ErrorSubsystem::Application);
    }

    auto targetInfoResult =
        context.rhiDevice->GetPresentationTargetInfo(context.primaryPresentationTarget);
    if (targetInfoResult.IsErr()) {
        return duct::PropagateError(std::move(targetInfoResult).TakeError(),
                                    "Scene product setup presentation target query failed");
    }
    const auto targetInfo = targetInfoResult.Unwrap();

    render::RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(render::RenderOutputDesc{
        .outputId = render::RenderOutputId{"scene.swapchain"},
        .surfaceId = render::RenderSurfaceId{"application.window.swapchain"},
        .kind = render::RenderOutputKind::Swapchain,
        .format = targetInfo.colorFormat,
        .extent =
            render::RenderExtent2D{
                .width = targetInfo.width,
                .height = targetInfo.height,
            },
        .extentPolicy = render::RenderViewportExtentPolicy::SameFrameLayoutResolved,
        .viewArray = {},
    });
    return Result<render::RenderOutputSetDesc>::Ok(std::move(outputSet));
}

[[nodiscard]] auto ToRenderRuntimeContext(EngineContext& context)
    -> render_runtime::RenderRuntimeContext {
    return render_runtime::RenderRuntimeContext{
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
    };
}

} // namespace

struct AppSceneRenderPathAdapter::Impl {
    std::unique_ptr<render_runtime::RenderRuntimeInstance> renderRuntime;
    render::RenderSetupDesc setupDesc;
    render::RenderSetupValidationReport setupReport;
    RhiFrameRetirementWaiter retirementWaiter;
    std::optional<render::RenderFrameLifecycle> lifecycle;
    std::optional<render::FrameToken> activeToken;
    std::optional<RenderFrameResourceContext> activeFrameResource;
    std::optional<render::RenderFrameSnapshot> activeSnapshot;
    render::FrameContext frameContext;
    render::RenderFrameSerial activeSerial{};
};

auto BuildSceneProductRenderSetupDesc(EngineContext& context) -> Result<render::RenderSetupDesc> {
    auto outputSetResult = BuildSceneProductOutputSet(context);
    if (outputSetResult.IsErr()) {
        return Result<render::RenderSetupDesc>::Err(std::move(outputSetResult).TakeError());
    }

    render::RenderSetupDesc desc;
    desc.pipelineId = render_pipeline_forward::kForwardRenderPipelineId;
    desc.outputSet = std::move(outputSetResult).Unwrap();
    desc.capabilityRequest.required = {
        render::RenderCapability::SwapchainOutput,
        render::RenderCapability::OffscreenOutput,
        render::RenderCapability::FrameGraphBuild,
    };
    desc.framesInFlight = render::FramesInFlightConfig{
        .maxFramesInFlight = kAppSceneFramesInFlight,
        .cpuSubmitLead = 1,
    };
    desc.backPressurePolicy = render::FrameBackPressurePolicy::WaitForRetirement;
    desc.ownerThreadPolicy = render::OwnerThreadAccessPolicy::SingleOwnerThread;
    desc.pacing = render::FramePacingPolicy{
        .maxQueuedPresents = 1,
        .ownsInterpolationAlpha = false,
    };
    desc.setupName = "application_scene_product_forward";
    return Result<render::RenderSetupDesc>::Ok(std::move(desc));
}

auto ValidateSceneProductRenderSetup(EngineContext& context)
    -> Result<render::RenderSetupValidationReport> {
    auto setupDescResult = BuildSceneProductRenderSetupDesc(context);
    if (setupDescResult.IsErr()) {
        return Result<render::RenderSetupValidationReport>::Err(
            std::move(setupDescResult).TakeError());
    }
    return render::ValidateRenderSetupDesc(setupDescResult.Unwrap(),
                                           AvailableSceneProductCapabilities());
}

AppSceneRenderPathAdapter::AppSceneRenderPathAdapter() noexcept = default;
AppSceneRenderPathAdapter::~AppSceneRenderPathAdapter() = default;

auto AppSceneRenderPathAdapter::Create(EngineContext& context, const std::string& shaderDir)
    -> Result<std::unique_ptr<AppSceneRenderPathAdapter>> {
    auto setupDescResult = BuildSceneProductRenderSetupDesc(context);
    if (setupDescResult.IsErr()) {
        return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Err(
            std::move(setupDescResult).TakeError());
    }

    auto setupDesc = std::move(setupDescResult).Unwrap();
    auto setupValidation =
        render::ValidateRenderSetupDesc(setupDesc, AvailableSceneProductCapabilities());
    if (setupValidation.IsErr()) {
        return duct::PropagateError(std::move(setupValidation).TakeError(),
                                    "Scene product RenderSetup validation failed");
    }
    auto setupReport = std::move(setupValidation).Unwrap();

    auto shaderLibrary = shader::ShaderLibrary::LoadFromPackageRoot(shaderDir);
    if (shaderLibrary.IsErr()) {
        return duct::PropagateError(std::move(shaderLibrary).TakeError(),
                                    "Scene product shader library load failed");
    }
    auto shaderService = std::move(shaderLibrary).Unwrap();

    auto pipelineProvider = render_pipeline_forward_runtime::CreateForwardRenderRuntimeProvider();
    render_runtime::RenderRuntimePipelineRegistry pipelineRegistry;
    auto providerRegistration = pipelineRegistry.Register(std::move(pipelineProvider));
    if (providerRegistration.IsErr()) {
        return duct::PropagateError(std::move(providerRegistration).TakeError(),
                                    "Scene product forward provider registration failed");
    }

    auto runtimeContext = ToRenderRuntimeContext(context);
    auto sceneResult =
        render_runtime::RenderRuntimeInstance::Create(render_runtime::RenderRuntimeCreateDesc{
            .context = runtimeContext,
            .shaderLibrary = shaderService,
            .options = render_runtime::RenderRuntimeCreateOptions{},
            .pipelineId = render_pipeline_forward::kForwardRenderPipelineId,
            .pipelineRegistry = &pipelineRegistry,
            .capabilities = setupReport.capabilities,
        });
    if (sceneResult.IsErr()) {
        return duct::PropagateError(std::move(sceneResult).TakeError(),
                                    "Scene product forward runtime creation failed");
    }

    auto adapter = std::make_unique<AppSceneRenderPathAdapter>();
    adapter->impl_ = std::make_unique<Impl>();
    auto lifecycleResult = render::RenderFrameLifecycle::Create(render::RenderFrameLifecycleDesc{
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
    return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Ok(std::move(adapter));
}

auto AppSceneRenderPathAdapter::Name() const noexcept -> std::string_view {
    return "scene";
}

auto AppSceneRenderPathAdapter::Tick(EngineContext&) -> Result<void> {
    if (!impl_->activeSnapshot.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product Tick requires an active render frame snapshot",
                                 duct::ErrorSubsystem::Application);
    }
    return impl_->renderRuntime->Extract(
        *impl_->activeSnapshot, impl_->frameContext,
        render_runtime::RenderViewRequest{
            .outputId = render::RenderOutputId{"scene.swapchain"},
            .frameKind = render::RenderFrameKind::Scene,
            .camera = render_runtime::RenderViewEcsCamera{},
            .extent = impl_->activeSnapshot->outputSet.outputs.front().extent,
            .clearColor = rhi::ClearColor{},
            .environmentFallback = std::nullopt,
            .objectMask = {},
        });
}

auto AppSceneRenderPathAdapter::BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> {
    std::optional<rhi::FrameResourceContext> frameResource;
    if (context.renderFrameResource.has_value()) {
        frameResource = rhi::FrameResourceContext{
            .frameSlot = context.renderFrameResource->frameSlot,
            .framesInFlight = context.renderFrameResource->framesInFlight,
            .frameSerial = context.renderFrameResource->frameSerial,
        };
    }
    render_runtime::RenderRuntimeFrameGraphContext sceneContext{
        .frameGraph = context.frameGraph,
        .frameResource = frameResource,
        .acquiredPresentationTargets = context.acquiredPresentationTargets,
        .unavailablePresentationTargets = context.unavailablePresentationTargets,
        .failedPresentationTargets = context.failedPresentationTargets,
    };
    if (!impl_->activeSnapshot.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product BuildFrameGraph requires an active snapshot",
                                 duct::ErrorSubsystem::Application);
    }
    return impl_->renderRuntime->BuildFrameGraph(*impl_->activeSnapshot, impl_->frameContext,
                                                 sceneContext);
}

void AppSceneRenderPathAdapter::OnFramebufferResized(EngineContext&, std::uint32_t width,
                                                     std::uint32_t height) {
    impl_->renderRuntime->OnFramebufferResized(width, height);
}

void AppSceneRenderPathAdapter::Shutdown(RenderPathShutdownContext context) {
    if (impl_ && impl_->renderRuntime) {
        if (impl_->activeToken.has_value()) {
            auto abortResult = AbortRenderFrame(render::RenderFrameAbortReason::Shutdown);
            if (abortResult.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "Scene product shutdown abort failed: %s",
                              std::string(abortResult.GetError().Message()).c_str());
            }
        }
        (void)context;
        impl_->renderRuntime->Shutdown();
        impl_->renderRuntime.reset();
    }
}

auto AppSceneRenderPathAdapter::BeginRenderFrame(EngineContext& engine) -> Result<void> {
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

    auto outputSetResult = BuildSceneProductOutputSet(engine);
    if (outputSetResult.IsErr()) {
        return Result<void>::Err(std::move(outputSetResult).TakeError());
    }
    impl_->setupDesc.outputSet = std::move(outputSetResult).Unwrap();
    auto validation =
        render::ValidateRenderSetupDesc(impl_->setupDesc, AvailableSceneProductCapabilities());
    if (validation.IsErr()) {
        return duct::PropagateError(std::move(validation).TakeError(),
                                    "Scene product per-frame setup validation failed");
    }
    impl_->setupReport = std::move(validation).Unwrap();

    auto tokenResult = impl_->lifecycle->BeginFrame(render::RenderFrameBeginDesc{
        .kind = render::RenderFrameKind::Scene,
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
    auto snapshotResult = render::CreateRenderFrameSnapshot(
        render::RenderFrameKind::Scene, impl_->activeSerial, impl_->setupDesc.outputSet, 0.0, 0.0);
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

auto AppSceneRenderPathAdapter::BindFrameResourceContext(RenderFrameResourceContext context)
    -> Result<void> {
    const auto validation = ValidateRenderFrameResourceBinding(RenderFrameResourceBindingDesc{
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

auto AppSceneRenderPathAdapter::AcquireFrameOutputs(EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Scene product AcquireOutputs without active frame",
                                 duct::ErrorSubsystem::Application);
    }
    return impl_->lifecycle->AcquireOutputs(*impl_->activeToken);
}

auto AppSceneRenderPathAdapter::BeginFrameGraphBuild(EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Scene product BeginGraphBuild without active frame",
                                 duct::ErrorSubsystem::Application);
    }
    return impl_->lifecycle->BeginGraphBuild(*impl_->activeToken);
}

auto AppSceneRenderPathAdapter::AbortRenderFrame(render::RenderFrameAbortReason reason)
    -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Ok();
    }
    auto abortResult = impl_->lifecycle->Abort(*impl_->activeToken, reason);
    auto pipelineEndResult = impl_->renderRuntime->EndFrame(impl_->activeSerial, false);
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    auto retireResult = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    auto cancellationResult = impl_->lifecycle->CancelUnsubmittedFrame(impl_->activeSerial);
    impl_->activeFrameResource.reset();
    if (abortResult.IsErr()) {
        return abortResult;
    }
    if (pipelineEndResult.IsErr()) {
        return pipelineEndResult;
    }
    if (retireResult.IsErr()) {
        return retireResult;
    }
    return cancellationResult;
}

auto AppSceneRenderPathAdapter::AbortPreparedRenderFrameWithoutGpuWork(
    render::RenderFrameAbortReason reason) -> Result<void> {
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
    auto cleanup = detail::CompletePreparedRenderFrameAbort(*impl_->lifecycle, impl_->activeSerial,
                                                            std::move(cleanupFailures),
                                                            "AppSceneRenderPathAdapter");
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    return cleanup;
}

auto AppSceneRenderPathAdapter::NotifySubmittedRenderFrameDeviceLost(std::string_view message)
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

auto AppSceneRenderPathAdapter::PrepareRenderFrameSubmission() -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Scene product PrepareSubmission without active frame",
                                 duct::ErrorSubsystem::Application);
    }
    return impl_->lifecycle->PrepareSubmission(*impl_->activeToken);
}

auto AppSceneRenderPathAdapter::ConfirmRenderFrameGpuSubmission() -> Result<void> {
    auto confirm = impl_->lifecycle->ConfirmGpuSubmission(impl_->activeSerial);
    if (confirm.IsErr()) {
        return confirm;
    }
    return impl_->renderRuntime->EndFrame(impl_->activeSerial, true);
}

auto AppSceneRenderPathAdapter::PresentRenderFrame() -> Result<void> {
    return impl_->lifecycle->Present();
}

auto AppSceneRenderPathAdapter::RetireRenderFrame() -> Result<void> {
    if (!impl_->activeFrameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Scene product RetireRenderFrame requires a bound RHI frame resource context",
            duct::ErrorSubsystem::Application);
    }
    const auto frameResource = *impl_->activeFrameResource;
    auto retireResult = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    auto trackResult =
        impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, frameResource);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    return trackResult;
}

auto AppSceneRenderPathAdapter::CurrentRenderFrameSlot() const -> Result<std::uint32_t> {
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

// ── IRenderFramePhysicalizationPath ────────────────────────────────────────

auto AppSceneRenderPathAdapter::PhysicalizeFrameGraph(frame_graph::FrameGraph& graph,
                                                      RenderFrameResourceContext frameResource,
                                                      rhi::GpuRetirementToken rollbackToken)
    -> Result<frame_graph::FrameGraphPhysicalization> {
    return impl_->renderRuntime->PhysicalizeFrameGraph(
        graph,
        rhi::FrameResourceContext{
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .frameSerial = frameResource.frameSerial,
        },
        rollbackToken);
}

auto AppSceneRenderPathAdapter::SubmitPhysicalizedFrame(RenderFrameResourceContext frameResource,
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

auto AppSceneRenderPathAdapter::AbortPhysicalizedFrame(RenderFrameResourceContext frameResource,
                                                       rhi::GpuRetirementToken token,
                                                       PhysicalizedFrameAbortReason reason)
    -> Result<void> {
    (void)reason;
    return impl_->renderRuntime->AbortPhysicalizedFrame(
        rhi::FrameResourceContext{
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .frameSerial = frameResource.frameSerial,
        },
        token);
}

} // namespace duct::app
