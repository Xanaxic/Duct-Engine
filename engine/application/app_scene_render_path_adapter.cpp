#include "app_scene_render_path_adapter.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_swapchain.h"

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

[[nodiscard]] auto ToSceneRuntimeContext(EngineContext& context)
    -> render_runtime::SceneRuntimeContext {
    return render_runtime::SceneRuntimeContext{
        .window = context.window,
        .rhiDevice = context.rhiDevice,
        .gpuBridge = context.gpuBridge,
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

class RhiFrameRetirementWaiter final : public render::IFrameRetirementWaiter {
  public:
    void SetDevice(rhi::RHIDevice* device) noexcept { device_ = device; }

    void TrackSubmittedFrame(render::RenderFrameSerial serial, RenderFrameResourceContext context) {
        pendingFrames_.push_back(PendingFrame{.serial = serial, .context = context});
    }

    [[nodiscard]] auto WaitForFrameRetirement(render::RenderFrameSerial serial)
        -> Result<void> override {
        if (device_ == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene product frame retirement requires an RHI device");
        }
        for (auto it = pendingFrames_.begin(); it != pendingFrames_.end(); ++it) {
            if (it->serial.value != serial.value) {
                continue;
            }

            auto waitResult = device_->WaitForFrameCompletion(rhi::FrameResourceContext{
                .frameSlot = it->context.frameSlot,
                .framesInFlight = it->context.framesInFlight,
                .frameSerial = it->context.frameSerial,
            });
            if (waitResult.IsErr()) {
                return Result<void>::Err(waitResult.GetError(),
                                         "Scene product frame retirement wait failed: " +
                                             std::string(waitResult.GetMessage()));
            }
            pendingFrames_.erase(it);
            return Result<void>::Ok();
        }
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Scene product frame retirement has no RHI frame context for serial " +
                std::to_string(serial.value));
    }

  private:
    struct PendingFrame {
        render::RenderFrameSerial serial{};
        RenderFrameResourceContext context{};
    };

    rhi::RHIDevice* device_ = nullptr;
    std::vector<PendingFrame> pendingFrames_;
};

} // namespace

struct AppSceneRenderPathAdapter::Impl {
    std::unique_ptr<render_runtime::MigrationScenePreview> migrationScenePreview;
    render::RenderSetupDesc setupDesc;
    render::RenderSetupValidationReport setupReport;
    RhiFrameRetirementWaiter retirementWaiter;
    std::optional<render::RenderFrameLifecycle> lifecycle;
    std::optional<render::FrameToken> activeToken;
    std::optional<RenderFrameResourceContext> activeFrameResource;
    render::RenderFrameSerial activeSerial{};
};

auto BuildSceneProductRenderSetupDesc(EngineContext& context) -> Result<render::RenderSetupDesc> {
    auto outputSetResult = BuildSceneProductOutputSet(context);
    if (outputSetResult.IsErr()) {
        return Result<render::RenderSetupDesc>::Err(outputSetResult.GetError(),
                                                    std::string(outputSetResult.GetMessage()));
    }

    render::RenderSetupDesc desc;
    desc.pipelineId = render::RenderPipelineId{"duct.scene.product.migration"};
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
    desc.setupName = "application_scene_product_migration";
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

    auto runtimeContext = ToSceneRuntimeContext(context);
    auto sceneResult = render_runtime::MigrationScenePreview::Create(
        runtimeContext, shaderDir, render_runtime::ScenePreviewCreateOptions{});
    if (sceneResult.IsErr()) {
        return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Err(
            sceneResult.GetError(), "Scene product migration preview owner creation failed: " +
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
    adapter->impl_->migrationScenePreview = std::move(sceneResult).Unwrap();
    DUCT_LOG_INFO(kLogCategory, "Scene product adapter created through RenderSetup");
    return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Ok(std::move(adapter));
}

auto AppSceneRenderPathAdapter::Name() const noexcept -> std::string_view {
    return "scene";
}

auto AppSceneRenderPathAdapter::Tick(EngineContext& engine) -> Result<void> {
    auto runtimeContext = ToSceneRuntimeContext(engine);
    return impl_->migrationScenePreview->Tick(runtimeContext);
}

auto AppSceneRenderPathAdapter::BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> {
    auto runtimeContext = ToSceneRuntimeContext(context.engine);
    std::optional<rhi::FrameResourceContext> frameResource;
    if (context.renderFrameResource.has_value()) {
        frameResource = rhi::FrameResourceContext{
            .frameSlot = context.renderFrameResource->frameSlot,
            .framesInFlight = context.renderFrameResource->framesInFlight,
            .frameSerial = context.renderFrameResource->frameSerial,
        };
    }
    render_runtime::SceneFrameGraphContext sceneContext{
        .runtime = runtimeContext,
        .frameGraph = context.frameGraph,
        .frameResource = frameResource,
    };
    return impl_->migrationScenePreview->BuildFrameGraph(sceneContext);
}

void AppSceneRenderPathAdapter::OnFramebufferResized(EngineContext& engine, std::uint32_t width,
                                                     std::uint32_t height) {
    auto runtimeContext = ToSceneRuntimeContext(engine);
    impl_->migrationScenePreview->OnFramebufferResized(runtimeContext, width, height);
}

void AppSceneRenderPathAdapter::Shutdown(EngineContext& engine) {
    if (impl_ && impl_->migrationScenePreview) {
        if (impl_->activeToken.has_value()) {
            auto abortResult = AbortRenderFrame(render::RenderFrameAbortReason::Shutdown);
            if (abortResult.IsErr()) {
                DUCT_LOG_WARN(kLogCategory, "Scene product shutdown abort failed: %s",
                              std::string(abortResult.GetMessage()).c_str());
            }
        }
        auto runtimeContext = ToSceneRuntimeContext(engine);
        impl_->migrationScenePreview->Shutdown(runtimeContext);
        impl_->migrationScenePreview.reset();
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
    return Result<void>::Ok();
}

auto AppSceneRenderPathAdapter::BindFrameResourceContext(RenderFrameResourceContext context)
    -> Result<void> {
    if (!impl_->activeToken.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product frame resource context bound without active frame");
    }
    if (context.framesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product frame resource context has zero framesInFlight");
    }
    if (context.framesInFlight != impl_->setupDesc.framesInFlight.maxFramesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Scene product frame resource context framesInFlight does not match RenderSetup");
    }
    if (context.frameSerial != impl_->activeSerial.value) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product RHI frame serial does not match lifecycle serial");
    }
    auto frameSlot = impl_->activeToken->GetFrameSlot();
    if (frameSlot.IsErr()) {
        return Result<void>::Err(frameSlot.GetError(), std::string(frameSlot.GetMessage()));
    }
    if (context.frameSlot != frameSlot.Unwrap().value) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product RHI frame slot does not match lifecycle slot");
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
    impl_->activeToken.reset();
    const auto frameResource = impl_->activeFrameResource;
    auto retireResult = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    if (frameResource.has_value()) {
        impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, *frameResource);
    }
    auto fenceResult = frameResource.has_value()
                           ? Result<void>::Ok()
                           : impl_->lifecycle->MarkGpuFenceRetired(impl_->activeSerial);
    impl_->activeFrameResource.reset();
    if (abortResult.IsErr()) {
        return abortResult;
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
    return impl_->lifecycle->Submit(*impl_->activeToken);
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
    impl_->activeFrameResource.reset();
    impl_->retirementWaiter.TrackSubmittedFrame(impl_->activeSerial, frameResource);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    return Result<void>::Ok();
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

} // namespace duct::app
