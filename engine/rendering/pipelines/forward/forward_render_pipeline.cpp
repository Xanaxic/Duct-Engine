#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_physicalization_planner.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_transient_runtime/frame_graph_physicalize.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <memory>
#include <string>
#include <utility>

namespace duct::render_pipeline_forward {

namespace {

constexpr std::uint32_t kRequiredPushConstantBytes = 64;
constexpr std::uint32_t kRequiredBindGroups = 3;
constexpr log::Category kLogCategory{"ForwardRenderPipeline"};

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
    if (desc.runtime.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires an RHI device",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto featureProfile =
        ValidateForwardFeatureProfile(desc.runtime.rhiDevice->GetFeatureProfile());
    if (featureProfile.IsErr()) {
        return featureProfile;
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

ForwardRenderPipelineInstance::ForwardRenderPipelineInstance(
    ForwardSceneRuntimeContext runtime,
    std::unique_ptr<TraditionalGeometryBackend> backend) noexcept
    : runtime_(runtime), backend_(std::move(backend)) {}

auto ForwardRenderPipelineInstance::Create(ForwardRenderPipelineCreateDesc desc)
    -> Result<std::unique_ptr<ForwardRenderPipelineInstance>> {
    auto validation = ValidateForwardCreateDesc(desc);
    if (validation.IsErr()) {
        return Result<std::unique_ptr<ForwardRenderPipelineInstance>>::Err(
            std::move(validation).TakeError());
    }

    auto backend =
        TraditionalGeometryBackend::Create(desc.runtime, desc.shaderLibrary, desc.options);
    if (backend.IsErr()) {
        return duct::PropagateError(std::move(backend).TakeError(),
                                    "Forward traditional geometry backend creation failed");
    }

    return Result<std::unique_ptr<ForwardRenderPipelineInstance>>::Ok(
        std::unique_ptr<ForwardRenderPipelineInstance>(
            new ForwardRenderPipelineInstance(desc.runtime, std::move(backend).Unwrap())));
}

ForwardRenderPipelineInstance::~ForwardRenderPipelineInstance() {
    Shutdown();
}

auto ForwardRenderPipelineInstance::BeginFrame(const render::RenderFrameBeginContext&)
    -> Result<void> {
    return frameState_.BeginFrame();
}

auto ForwardRenderPipelineInstance::Extract(const render::RenderExtractContext&) -> Result<void> {
    auto beginExtract = frameState_.BeginExtract();
    if (beginExtract.IsErr()) {
        return beginExtract;
    }
    auto tick = backend_->Tick(runtime_);
    if (tick.IsErr()) {
        return duct::PropagateError(std::move(tick).TakeError(),
                                    "ForwardRenderPipeline extraction failed");
    }
    return frameState_.CompleteExtract();
}

auto ForwardRenderPipelineInstance::BuildGraph(const render::RenderGraphBuildContext& context)
    -> Result<void> {
    auto beginBuild = frameState_.BeginBuildGraph();
    if (beginBuild.IsErr()) {
        return beginBuild;
    }

    ForwardFrameGraphContext graphContext{
        .runtime = runtime_,
        .frameGraph = context.frameGraph,
        .frameResource = frameResource_,
        .acquiredPresentationTargets = context.acquiredPresentationTargets,
        .unavailablePresentationTargets = context.unavailablePresentationTargets,
        .failedPresentationTargets = context.failedPresentationTargets,
    };
    auto build = backend_->BuildFrameGraph(graphContext);
    if (build.IsErr()) {
        return duct::PropagateError(std::move(build).TakeError(),
                                    "ForwardRenderPipeline graph build failed");
    }
    return frameState_.CompleteBuildGraph();
}

auto ForwardRenderPipelineInstance::EndFrame(const render::RenderFrameEndContext& context)
    -> Result<void> {
    auto endFrame = frameState_.EndFrame(context.submitted);
    if (endFrame.IsErr()) {
        return endFrame;
    }
    if (backend_) {
        backend_->EndFrame(context.submitted);
    }
    return ReleaseQueuedTransientResources();
}

void ForwardRenderPipelineInstance::SetFrameResourceContext(
    std::optional<rhi::FrameResourceContext> context) noexcept {
    frameResource_ = context;
}

void ForwardRenderPipelineInstance::OnFramebufferResized(std::uint32_t width,
                                                         std::uint32_t height) {
    if (frameState_.State() != ForwardPipelineFrameState::ShutDown) {
        backend_->OnFramebufferResized(runtime_, width, height);
    }
}

void ForwardRenderPipelineInstance::Shutdown() {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return;
    }
    if (transientPool_.has_value()) {
        if (ledgerSink_.has_value() && runtime_.rhiDevice != nullptr) {
            auto token =
                runtime_.rhiDevice->IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
                    rhi::GpuQueueClass::Graphics, "forward_transient_pool_shutdown");
            if (token.IsOk()) {
                transientPool_->Destroy(*runtime_.rhiDevice, *ledgerSink_, token.Unwrap());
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
    if (backend_) {
        backend_->Shutdown(runtime_);
        backend_.reset();
    }
    frameState_.Shutdown();
}

auto ForwardRenderPipelineInstance::GetViewportColor() const noexcept -> rhi::TextureHandle {
    return backend_ ? backend_->GetViewportColor() : rhi::TextureHandle{};
}

auto ForwardRenderPipelineInstance::GetViewportColorWidth() const noexcept -> std::uint32_t {
    return backend_ ? backend_->GetViewportColorWidth() : 0U;
}

auto ForwardRenderPipelineInstance::GetViewportColorHeight() const noexcept -> std::uint32_t {
    return backend_ ? backend_->GetViewportColorHeight() : 0U;
}

auto ForwardRenderPipelineInstance::GetViewportColorFormat() const noexcept -> rhi::Format {
    return backend_ ? backend_->GetViewportColorFormat() : rhi::Format::Undefined;
}

auto ForwardRenderPipelineInstance::GetViewportColorFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return backend_ ? backend_->GetViewportColorFrameGraphResource()
                    : frame_graph::kInvalidResourceHandle;
}

auto ForwardRenderPipelineInstance::GetSceneColorFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return backend_ ? backend_->GetSceneColorFrameGraphResource()
                    : frame_graph::kInvalidResourceHandle;
}

auto ForwardRenderPipelineInstance::GetSceneDepthFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return backend_ ? backend_->GetSceneDepthFrameGraphResource()
                    : frame_graph::kInvalidResourceHandle;
}

auto ForwardRenderPipelineInstance::GetOverlayMeshDraws() const noexcept
    -> std::span<const render::RenderOverlayMeshDraw> {
    return backend_ ? backend_->GetOverlayMeshDraws()
                    : std::span<const render::RenderOverlayMeshDraw>{};
}

auto ForwardRenderPipelineInstance::GetFrameDiagnostics() const noexcept
    -> ForwardPipelineFrameDiagnostics {
    return backend_ ? backend_->GetFrameDiagnostics() : ForwardPipelineFrameDiagnostics{};
}

auto ForwardRenderPipelineInstance::SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ForwardRenderPipelineInstance is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (frameState_.State() != ForwardPipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SetViewportRenderSize requires no active frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    return backend_->SetViewportRenderSize(width, height);
}

auto ForwardRenderPipelineInstance::SetExternalCameraView(const scene::SceneCameraView& view)
    -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ForwardRenderPipelineInstance is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    return backend_->SetExternalCameraView(view);
}

auto ForwardRenderPipelineInstance::SetEnvironmentOverride(
    std::optional<ForwardEnvironmentOverride> environmentOverride) -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ForwardRenderPipelineInstance is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (frameState_.State() != ForwardPipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "SetEnvironmentOverride requires no active frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    return backend_->SetEnvironmentOverride(std::move(environmentOverride));
}

auto ForwardRenderPipelineInstance::SetClearColor(rhi::ClearColor clearColor) -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ForwardRenderPipelineInstance is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (frameState_.State() != ForwardPipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState, "SetClearColor requires no active frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    return backend_->SetClearColor(clearColor);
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
    return backend_->ConfigureOverlayPasses(std::move(overlaySet));
}

void ForwardRenderPipelineInstance::ClearViewportRenderSize() noexcept {
    if (frameState_.State() != ForwardPipelineFrameState::ShutDown && backend_) {
        backend_->ClearViewportRenderSize();
    }
}

void ForwardRenderPipelineInstance::ClearOverlayPasses() noexcept {
    if (frameState_.State() != ForwardPipelineFrameState::ShutDown && backend_) {
        backend_->ClearOverlayPasses();
    }
}

auto ForwardRenderPipelineInstance::BindFrameLifecycle(render::RenderFrameLifecycle& lifecycle)
    -> Result<void> {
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
    if (runtime_.gpuRuntime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline physicalization requires GpuRuntime",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!ledgerSink_.has_value()) {
        ledgerSink_.emplace(*runtime_.gpuRuntime);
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
    if (runtime_.rhiDevice == nullptr || !ledgerSink_.has_value() ||
        !queuedReleaseToken_.has_value()) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "Forward queued transient release requires the RHI device, ledger sink, and its "
            "creation-time rollback token",
            duct::ErrorSubsystem::Rendering);
    }
    auto released = transientPool_->ReleaseQueuedResources(*runtime_.rhiDevice, *ledgerSink_,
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
        frame_graph::BuildPhysicalizationPlan(compilePlan, *runtime_.rhiDevice, budget);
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
        compilePlan, plan, *transientPool_, *runtime_.rhiDevice, *ledgerSink_,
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
    auto prepare = backend_->PreparePhysicalizedFrame(physicalization);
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
    return transientPool_->AbortSlotResources(
        render::RenderFrameSlot{.value = frameResource.frameSlot}, *runtime_.rhiDevice,
        *ledgerSink_, token);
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
