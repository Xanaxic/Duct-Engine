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

} // namespace

struct AppSceneRenderPathAdapter::Impl {
    std::unique_ptr<ScenePreviewRenderPath> migrationScenePreview;
    render::RenderSetupDesc setupDesc;
    render::RenderSetupValidationReport setupReport;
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
    desc.backPressurePolicy = render::FrameBackPressurePolicy::RejectWhenUnsafe;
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

    auto lifecycleResult = render::RenderFrameLifecycle::Create(render::RenderFrameLifecycleDesc{
        .framesInFlight = setupDesc.framesInFlight,
        .backPressurePolicy = setupDesc.backPressurePolicy,
        .ownerThreadPolicy = setupDesc.ownerThreadPolicy,
        .ownerToken = kApplicationRenderOwner,
    });
    if (lifecycleResult.IsErr()) {
        return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Err(
            lifecycleResult.GetError(), "Scene product RenderFrameLifecycle creation failed: " +
                                            std::string(lifecycleResult.GetMessage()));
    }

    auto sceneResult =
        ScenePreviewRenderPath::Create(context, shaderDir, ScenePreviewCreateOptions{});
    if (sceneResult.IsErr()) {
        return Result<std::unique_ptr<AppSceneRenderPathAdapter>>::Err(
            sceneResult.GetError(), "Scene product migration preview owner creation failed: " +
                                        std::string(sceneResult.GetMessage()));
    }

    auto adapter = std::make_unique<AppSceneRenderPathAdapter>();
    adapter->impl_ = std::make_unique<Impl>();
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
    return impl_->migrationScenePreview->Tick(engine);
}

auto AppSceneRenderPathAdapter::BuildFrameGraph(RenderPathFrameContext& context) -> Result<void> {
    return impl_->migrationScenePreview->BuildFrameGraph(context);
}

void AppSceneRenderPathAdapter::OnFramebufferResized(EngineContext& engine, std::uint32_t width,
                                                     std::uint32_t height) {
    impl_->migrationScenePreview->OnFramebufferResized(engine, width, height);
}

void AppSceneRenderPathAdapter::Shutdown(EngineContext& engine) {
    if (impl_ && impl_->migrationScenePreview) {
        if (impl_->activeToken.has_value()) {
            (void)impl_->lifecycle->Abort(*impl_->activeToken,
                                          render::RenderFrameAbortReason::Shutdown);
            impl_->activeToken.reset();
            impl_->activeFrameResource.reset();
        }
        impl_->migrationScenePreview->Shutdown(engine);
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
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Scene product frame resource context bound without active frame");
    }
    if (context.framesInFlight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene product frame resource context has zero framesInFlight");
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
    impl_->activeFrameResource.reset();
    auto retireResult = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    auto fenceResult = impl_->lifecycle->MarkGpuFenceRetired(impl_->activeSerial);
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
    auto retireResult = impl_->lifecycle->RetireFrame(impl_->activeSerial);
    auto fenceResult = impl_->lifecycle->MarkGpuFenceRetired(impl_->activeSerial);
    impl_->activeToken.reset();
    impl_->activeFrameResource.reset();
    if (retireResult.IsErr()) {
        return retireResult;
    }
    return fenceResult;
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
