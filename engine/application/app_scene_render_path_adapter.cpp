#include "app_scene_render_path_adapter.h"

#include "render_frame_resource_binding.h"
#include "rhi_frame_retirement_waiter.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph_physicalization_planner.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_transient_runtime/frame_graph_physicalize.h"
#include "engine/rendering/render_transient_runtime/gpu_runtime_ledger_sink.h"
#include "engine/rendering/render_transient_runtime/transient_resource_pool.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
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
            ErrorCode::InvalidData, "Scene product setup requires an RHI device");
    }

    auto swapchainResult = context.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<render::RenderOutputSetDesc>::Err(
            swapchainResult.GetError(), "Scene product setup swapchain query failed: " +
                                            std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();

    render::RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(render::RenderOutputDesc{
        .outputId = render::RenderOutputId{"scene.swapchain"},
        .surfaceId = render::RenderSurfaceId{"application.window.swapchain"},
        .kind = render::RenderOutputKind::Swapchain,
        .format = swapchain.GetFormat(),
        .extent =
            render::RenderExtent2D{
                .width = swapchain.GetWidth(),
                .height = swapchain.GetHeight(),
            },
        .extentPolicy = render::RenderViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return Result<render::RenderOutputSetDesc>::Ok(std::move(outputSet));
}

[[nodiscard]] auto ToRenderRuntimeContext(EngineContext& context)
    -> render_runtime::RenderRuntimeContext {
    return render_runtime::RenderRuntimeContext{
        .window = context.window,
        .rhiDevice = context.rhiDevice,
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
    // RF-11.2D: transient resource pool + GpuRuntime ledger sink. Owned here because the adapter
    // already owns the lifecycle (for retirement subscription) and knows framesInFlight.
    std::optional<render_transient_runtime::TransientResourcePool> transientPool;
    std::optional<render_transient_runtime::GpuRuntimeLedgerSink> ledgerSink;
    rhi::RHIDevice* rhiDevice = nullptr;
    gpu_runtime::GpuRuntime* gpuRuntime = nullptr;
};

auto BuildSceneProductRenderSetupDesc(EngineContext& context) -> Result<render::RenderSetupDesc> {
    auto outputSetResult = BuildSceneProductOutputSet(context);
    if (outputSetResult.IsErr()) {
        return Result<render::RenderSetupDesc>::Err(outputSetResult.GetError(),
                                                    std::string(outputSetResult.GetMessage()));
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
            setupDescResult.GetError(), std::string(setupDescResult.GetMessage()));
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
            setupDescResult.GetError(), std::string(setupDescResult.GetMessage()));
    }

    auto setupDesc = std::move(setupDescResult).Unwrap();
    auto setupValidation =
        render::ValidateRenderSetupDesc(setupDesc, AvailableSceneProductCapabilities());
    if (setupValidation.IsErr()) {
        return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Err(
            setupValidation.GetError(), "Scene product RenderSetup validation failed: " +
                                            std::string(setupValidation.GetMessage()));
    }

    auto shaderLibrary = shader::ShaderLibrary::LoadFromPackageRoot(shaderDir);
    if (shaderLibrary.IsErr()) {
        return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Err(
            shaderLibrary.GetError(),
            "Scene product shader library load failed: " + std::string(shaderLibrary.GetMessage()));
    }
    auto shaderService = std::move(shaderLibrary).Unwrap();

    auto pipelineProvider = render_pipeline_forward_runtime::CreateForwardRenderRuntimeProvider();
    render_runtime::RenderRuntimePipelineRegistry pipelineRegistry;
    auto providerRegistration = pipelineRegistry.Register(std::move(pipelineProvider));
    if (providerRegistration.IsErr()) {
        return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Err(
            providerRegistration.GetError(),
            "Scene product forward provider registration failed: " +
                std::string(providerRegistration.GetMessage()));
    }

    auto runtimeContext = ToRenderRuntimeContext(context);
    auto sceneResult =
        render_runtime::RenderRuntimeInstance::Create(render_runtime::RenderRuntimeCreateDesc{
            .context = runtimeContext,
            .shaderLibrary = shaderService,
            .options = render_runtime::RenderRuntimeCreateOptions{},
            .pipelineId = render_pipeline_forward::kForwardRenderPipelineId,
            .pipelineRegistry = &pipelineRegistry,
        });
    if (sceneResult.IsErr()) {
        return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Err(
            sceneResult.GetError(), "Scene product forward runtime creation failed: " +
                                        std::string(sceneResult.GetMessage()));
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
        return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Err(
            lifecycleResult.GetError(), "Scene product RenderFrameLifecycle creation failed: " +
                                            std::string(lifecycleResult.GetMessage()));
    }
    adapter->impl_->setupDesc = std::move(setupDesc);
    adapter->impl_->setupReport = std::move(setupValidation).Unwrap();
    adapter->impl_->lifecycle = std::move(lifecycleResult).Unwrap();
    adapter->impl_->renderRuntime = std::move(sceneResult).Unwrap();
    adapter->impl_->rhiDevice = context.rhiDevice;
    adapter->impl_->gpuRuntime = context.gpuRuntime;

    // RF-11.2D: initialize the transient resource pool and ledger sink. The pool subscribes to
    // the lifecycle for push-style retirement notifications. The ledger sink bridges to
    // GpuRuntime tracking. Both are no-ops when the FrameGraph has no transient resources
    // (current Forward pipeline imports all targets).
    adapter->impl_->transientPool.emplace();
    auto poolInit = adapter->impl_->transientPool->Initialize(kAppSceneFramesInFlight, {});
    if (poolInit.IsErr()) {
        return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Err(
            poolInit.GetError(), "Scene product transient pool init failed: " +
                                     std::string(poolInit.GetMessage()));
    }
    if (context.gpuRuntime != nullptr) {
        adapter->impl_->ledgerSink.emplace(*context.gpuRuntime);
    }
    auto subscribeResult = adapter->impl_->transientPool->SubscribeTo(*adapter->impl_->lifecycle);
    if (subscribeResult.IsErr()) {
        return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Err(
            subscribeResult.GetError(),
            "Scene product transient pool lifecycle subscription failed: " +
                std::string(subscribeResult.GetMessage()));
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
                                 "Scene product Tick requires an active render frame snapshot");
    }
    return impl_->renderRuntime->Extract(*impl_->activeSnapshot, impl_->frameContext);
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
    };
    if (!impl_->activeSnapshot.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product BuildFrameGraph requires an active snapshot");
    }
    return impl_->renderRuntime->BuildFrameGraph(*impl_->activeSnapshot, impl_->frameContext,
                                                 sceneContext);
}

void AppSceneRenderPathAdapter::OnFramebufferResized(EngineContext&, std::uint32_t width,
                                                     std::uint32_t height) {
    impl_->renderRuntime->OnFramebufferResized(width, height);
}

void AppSceneRenderPathAdapter::Shutdown(EngineContext& engine) {
    if (impl_ && impl_->renderRuntime) {
        if (impl_->activeToken.has_value()) {
            auto abortResult = AbortRenderFrame(render::RenderFrameAbortReason::Shutdown);
            if (abortResult.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "Scene product shutdown abort failed: %s",
                              std::string(abortResult.GetMessage()).c_str());
            }
        }
        (void)engine;
        impl_->renderRuntime->Shutdown();
        impl_->renderRuntime.reset();
    }
    // RF-11.2D: destroy the transient pool and release all cached backing blocks. The pool
    // unsubscribes from the lifecycle inside Destroy.
    if (impl_ && impl_->transientPool.has_value()) {
        if (impl_->rhiDevice != nullptr && impl_->ledgerSink.has_value()) {
            impl_->transientPool->Destroy(*impl_->rhiDevice, *impl_->ledgerSink,
                                           rhi::GpuRetirementToken{});
        }
        impl_->transientPool.reset();
        impl_->ledgerSink.reset();
    }
}

auto AppSceneRenderPathAdapter::BeginRenderFrame(EngineContext& engine) -> Result<void> {
    if (!impl_ || !impl_->lifecycle.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product lifecycle is not initialized");
    }
    if (impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product lifecycle already has an active frame");
    }
    impl_->retirementWaiter.SetDevice(engine.rhiDevice);
    impl_->activeFrameResource.reset();
    impl_->activeSnapshot.reset();
    impl_->frameContext = render::FrameContext{};

    auto outputSetResult = BuildSceneProductOutputSet(engine);
    if (outputSetResult.IsErr()) {
        return Result<void>::Err(outputSetResult.GetError(),
                                 std::string(outputSetResult.GetMessage()));
    }
    impl_->setupDesc.outputSet = std::move(outputSetResult).Unwrap();
    auto validation =
        render::ValidateRenderSetupDesc(impl_->setupDesc, AvailableSceneProductCapabilities());
    if (validation.IsErr()) {
        return Result<void>::Err(validation.GetError(),
                                 "Scene product per-frame setup validation failed: " +
                                     std::string(validation.GetMessage()));
    }
    impl_->setupReport = std::move(validation).Unwrap();

    auto tokenResult = impl_->lifecycle->BeginFrame(render::RenderFrameBeginDesc{
        .kind = render::RenderFrameKind::Scene,
        .ownerToken = kApplicationRenderOwner,
        .outputSet = impl_->setupDesc.outputSet,
    });
    if (tokenResult.IsErr()) {
        return Result<void>::Err(tokenResult.GetError(), std::string(tokenResult.GetMessage()));
    }
    impl_->activeToken = std::move(tokenResult).Unwrap();
    auto serialResult = impl_->activeToken->GetFrameSerial();
    if (serialResult.IsErr()) {
        return Result<void>::Err(serialResult.GetError(), std::string(serialResult.GetMessage()));
    }
    impl_->activeSerial = serialResult.Unwrap();
    auto snapshotResult = render::CreateRenderFrameSnapshot(
        render::RenderFrameKind::Scene, impl_->activeSerial, impl_->setupDesc.outputSet, 0.0, 0.0);
    if (snapshotResult.IsErr()) {
        return Result<void>::Err(snapshotResult.GetError(),
                                 "Scene product frame snapshot creation failed: " +
                                     std::string(snapshotResult.GetMessage()));
    }
    impl_->activeSnapshot = std::move(snapshotResult).Unwrap();
    auto pipelineBegin =
        impl_->renderRuntime->BeginFrame(*impl_->activeSnapshot, *impl_->activeToken);
    if (pipelineBegin.IsErr()) {
        return Result<void>::Err(pipelineBegin.GetError(),
                                 "Forward runtime BeginFrame failed: " +
                                     std::string(pipelineBegin.GetMessage()));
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
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product AcquireOutputs without active frame");
    }
    return impl_->lifecycle->AcquireOutputs(*impl_->activeToken);
}

auto AppSceneRenderPathAdapter::BeginFrameGraphBuild(EngineContext&) -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product BeginGraphBuild without active frame");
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
    const auto frameResource = impl_->activeFrameResource;
    auto retireResult = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    auto fenceResult =
        frameResource.has_value()
            ? impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, *frameResource)
            : impl_->lifecycle->MarkGpuFenceRetired(impl_->activeSerial);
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
    return fenceResult;
}

auto AppSceneRenderPathAdapter::SubmitRenderFrame() -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product Submit without active frame");
    }
    auto submit = impl_->lifecycle->Submit(*impl_->activeToken);
    if (submit.IsErr()) {
        return submit;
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
            "Scene product RetireRenderFrame requires a bound RHI frame resource context");
    }
    const auto frameResource = *impl_->activeFrameResource;
    auto retireResult = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeSnapshot.reset();
    impl_->activeFrameResource.reset();
    auto trackResult =
        impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, frameResource);
    // RF-11.2D: drive push-style retirement notifications so the transient pool marks this
    // slot reusable. The wait-based retirementWaiter handles back-pressure; MarkGpuFenceRetired
    // handles pool slot recycling.
    auto retireNotify = impl_->lifecycle->MarkGpuFenceRetired(impl_->activeSerial);
    if (retireNotify.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Scene product MarkGpuFenceRetired failed: %s",
                      std::string(retireNotify.GetMessage()).c_str());
    }
    if (retireResult.IsErr()) {
        return retireResult;
    }
    return trackResult;
}

auto AppSceneRenderPathAdapter::CurrentRenderFrameSlot() const -> Result<std::uint32_t> {
    if (!impl_ || !impl_->activeToken.has_value()) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData, "Scene product frame slot requested without active frame");
    }
    if (!impl_->activeFrameResource.has_value()) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "Scene product frame slot requested before RHI frame resource context binding");
    }
    return Result<std::uint32_t>::Ok(impl_->activeFrameResource->frameSlot);
}

// ── IRenderFramePhysicalizationPath ────────────────────────────────────────

auto AppSceneRenderPathAdapter::PhysicalizeFrameGraph(frame_graph::FrameGraph& graph,
                                                      RenderFrameResourceContext frameResource)
    -> Result<frame_graph::FrameGraphPhysicalization> {
    if (!impl_->transientPool.has_value()) {
        // Pool not initialized — return empty physicalization (no transient resources).
        return Result<frame_graph::FrameGraphPhysicalization>::Ok({});
    }
    auto planResult = graph.GetCompilePlan();
    if (planResult.IsErr()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            planResult.GetError(), "PhysicalizeFrameGraph: compile plan not available: " +
                                       std::string(planResult.GetMessage()));
    }
    const auto& compilePlan = planResult.Unwrap().get();

    frame_graph::FrameGraphTransientBudgetInput budget{
        .transientBudgetBytes = 0,
        .enableAliasing = true,
        .debugNamePrefix = "scene_transient",
    };
    auto physPlanResult =
        frame_graph::BuildPhysicalizationPlan(compilePlan, *impl_->rhiDevice, budget);
    if (physPlanResult.IsErr()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            physPlanResult.GetError(),
            "PhysicalizeFrameGraph: BuildPhysicalizationPlan failed: " +
                std::string(physPlanResult.GetMessage()));
    }
    const auto& physPlan = physPlanResult.Unwrap();

    // When there are no transient resources, return an empty physicalization — Execute handles
    // imported/history resources from the compile plan directly.
    if (physPlan.aliasGroups.empty() && physPlan.allocations.empty()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Ok({});
    }

    render_transient_runtime::PhysicalizePolicy policy{
        .enablePhysicalAliasing = true,
        .debugNamePrefix = "scene_transient",
    };
    const render::RenderFrameSlot slot{.value = frameResource.frameSlot};

    // Use the ledger sink if available (real GpuRuntime); otherwise the physicalize step
    // cannot track allocations and must fail explicitly.
    if (!impl_->ledgerSink.has_value()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            ErrorCode::InvalidData,
            "PhysicalizeFrameGraph: GpuRuntime ledger sink is not available");
    }

    auto physicalizeResult = render_transient_runtime::Physicalize(
        compilePlan, physPlan, *impl_->transientPool, *impl_->rhiDevice, *impl_->ledgerSink,
        slot, policy);
    if (physicalizeResult.IsErr()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            physicalizeResult.GetError(),
            "PhysicalizeFrameGraph: Physicalize failed: " +
                std::string(physicalizeResult.GetMessage()));
    }
    return Result<frame_graph::FrameGraphPhysicalization>::Ok(
        std::move(physicalizeResult.Unwrap().physicalization));
}

void AppSceneRenderPathAdapter::SubmitPhysicalizedFrame(
    RenderFrameResourceContext frameResource) noexcept {
    // The pool slot's resources stay cached. They become reusable only after the lifecycle
    // fires MarkGpuFenceRetired for this frame's serial (driven in RetireRenderFrame).
    // No explicit action needed here — the pool's OnFrameSlotRetired callback handles recycling.
    (void)frameResource;
}

void AppSceneRenderPathAdapter::AbortPhysicalizedFrame(
    RenderFrameResourceContext frameResource) noexcept {
    // On abort, newly created resources were already rolled back inside Physicalize (it returns
    // Err on failure). If Physicalize succeeded but Execute failed, the pool slot holds
    // resources that were created this frame — release them to avoid leaking on a frame that
    // will never be retired.
    if (impl_->transientPool.has_value() && impl_->ledgerSink.has_value() && impl_->rhiDevice) {
        const render::RenderFrameSlot slot{.value = frameResource.frameSlot};
        auto releaseResult = impl_->transientPool->ReleaseSlotResources(
            slot, *impl_->rhiDevice, *impl_->ledgerSink, rhi::GpuRetirementToken{});
        if (releaseResult.IsErr()) {
            DUCT_LOG_WARN(kLogCategory, "Scene product abort transient release failed: %s",
                          std::string(releaseResult.GetMessage()).c_str());
        }
    }
}

} // namespace duct::app
