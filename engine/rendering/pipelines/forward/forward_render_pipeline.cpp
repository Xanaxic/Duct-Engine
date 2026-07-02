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
            "ForwardRenderPipeline requires at least 64 bytes of push constants");
    }
    if (profile.maxBindGroups < kRequiredBindGroups) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires at least 3 bind groups");
    }
    if (!profile.supportsCombinedImageSampler) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires combined image sampler bindings");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateForwardCreateDesc(const ForwardRenderPipelineCreateDesc& desc)
    -> Result<void> {
    if (desc.runtime.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires an RHI device");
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
            validation.GetError(), std::string(validation.GetMessage()));
    }

    auto backend =
        TraditionalGeometryBackend::Create(desc.runtime, desc.shaderLibrary, desc.options);
    if (backend.IsErr()) {
        return Result<std::unique_ptr<ForwardRenderPipelineInstance>>::Err(
            backend.GetError(), "Forward traditional geometry backend creation failed: " +
                                    std::string(backend.GetMessage()));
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
        return Result<void>::Err(tick.GetError(), "ForwardRenderPipeline extraction failed: " +
                                                      std::string(tick.GetMessage()));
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
    };
    auto build = backend_->BuildFrameGraph(graphContext);
    if (build.IsErr()) {
        return Result<void>::Err(build.GetError(), "ForwardRenderPipeline graph build failed: " +
                                                       std::string(build.GetMessage()));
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
    return Result<void>::Ok();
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
                               std::string(token.GetMessage()).c_str());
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

auto ForwardRenderPipelineInstance::GetFrameDiagnostics() const noexcept
    -> ForwardPipelineFrameDiagnostics {
    return backend_ ? backend_->GetFrameDiagnostics() : ForwardPipelineFrameDiagnostics{};
}

auto ForwardRenderPipelineInstance::SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipelineInstance is shut down");
    }
    if (frameState_.State() != ForwardPipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetViewportRenderSize requires no active frame");
    }
    return backend_->SetViewportRenderSize(width, height);
}

auto ForwardRenderPipelineInstance::SetExternalCameraView(const scene::SceneCameraView& view)
    -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipelineInstance is shut down");
    }
    return backend_->SetExternalCameraView(view);
}

auto ForwardRenderPipelineInstance::SetEnvironmentOverride(
    std::optional<ForwardEnvironmentOverride> environmentOverride) -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipelineInstance is shut down");
    }
    if (frameState_.State() != ForwardPipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetEnvironmentOverride requires no active frame");
    }
    return backend_->SetEnvironmentOverride(std::move(environmentOverride));
}

auto ForwardRenderPipelineInstance::SetClearColor(rhi::ClearColor clearColor) -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipelineInstance is shut down");
    }
    if (frameState_.State() != ForwardPipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidData, "SetClearColor requires no active frame");
    }
    return backend_->SetClearColor(clearColor);
}

auto ForwardRenderPipelineInstance::SetOverlayPasses(
    std::vector<std::shared_ptr<render::RenderOverlayPass>> overlayPasses) -> Result<void> {
    if (frameState_.State() == ForwardPipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipelineInstance is shut down");
    }
    if (frameState_.State() != ForwardPipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetOverlayPasses requires no active frame");
    }
    return backend_->SetOverlayPasses(std::move(overlayPasses));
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
            "ForwardRenderPipeline transient pool is already bound to a lifecycle");
    }
    if (!transientPool_.has_value()) {
        transientPool_.emplace();
    }
    auto subscribe = transientPool_->SubscribeTo(lifecycle);
    if (subscribe.IsErr()) {
        return Result<void>::Err(subscribe.GetError(),
                                 "ForwardRenderPipeline transient pool lifecycle subscription "
                                 "failed: " +
                                     std::string(subscribe.GetMessage()));
    }
    frameLifecycle_ = &lifecycle;
    return Result<void>::Ok();
}

auto ForwardRenderPipelineInstance::EnsureTransientRuntime(rhi::FrameResourceContext frameResource)
    -> Result<void> {
    if (runtime_.gpuRuntime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline physicalization requires GpuRuntime");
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
            return Result<void>::Err(init.GetError(),
                                     "ForwardRenderPipeline transient pool init failed: " +
                                         std::string(init.GetMessage()));
        }
    } else if (transientPool_->SlotCount() != frameResource.framesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline frame resource framesInFlight changed after transient pool "
            "initialization");
    }
    return Result<void>::Ok();
}

auto ForwardRenderPipelineInstance::PhysicalizeFrameGraph(frame_graph::FrameGraph& graph,
                                                          rhi::FrameResourceContext frameResource,
                                                          rhi::GpuRetirementToken rollbackToken)
    -> Result<frame_graph::FrameGraphPhysicalization> {
    auto planResult = graph.GetCompilePlan();
    if (planResult.IsErr()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            planResult.GetError(),
            "ForwardRenderPipeline physicalization requires a compiled frame graph: " +
                std::string(planResult.GetMessage()));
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
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            physicalizationPlan.GetError(),
            "ForwardRenderPipeline BuildPhysicalizationPlan failed: " +
                std::string(physicalizationPlan.GetMessage()));
    }
    const auto& plan = physicalizationPlan.Unwrap();
    if (plan.aliasGroups.empty() && plan.allocations.empty()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Ok({});
    }

    auto ensure = EnsureTransientRuntime(frameResource);
    if (ensure.IsErr()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            ensure.GetError(), std::string(ensure.GetMessage()));
    }

    render_transient_runtime::PhysicalizePolicy policy{
        .enablePhysicalAliasing = true,
        .debugNamePrefix = "forward_transient",
    };
    if (!rollbackToken.IsValid()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline physicalization requires a valid rollback token");
    }
    auto result = render_transient_runtime::Physicalize(
        compilePlan, plan, *transientPool_, *runtime_.rhiDevice, *ledgerSink_,
        render::RenderFrameSlot{.value = frameResource.frameSlot}, rollbackToken, policy);
    if (result.IsErr()) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            result.GetError(),
            "ForwardRenderPipeline Physicalize failed: " + std::string(result.GetMessage()));
    }
    return Result<frame_graph::FrameGraphPhysicalization>::Ok(
        std::move(result.Unwrap().physicalization));
}

auto ForwardRenderPipelineInstance::SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                                            rhi::GpuRetirementToken token)
    -> Result<void> {
    if (!token.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline SubmitPhysicalizedFrame requires a valid GPU retirement token");
    }
    if (!transientPool_.has_value() || transientPool_->SlotCount() == 0) {
        return Result<void>::Ok();
    }
    if (!ledgerSink_.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline SubmitPhysicalizedFrame requires an initialized ledger sink");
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
            "ForwardRenderPipeline AbortPhysicalizedFrame requires a valid GPU retirement token");
    }
    if (!transientPool_.has_value() || transientPool_->SlotCount() == 0) {
        return Result<void>::Ok();
    }
    if (!ledgerSink_.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline AbortPhysicalizedFrame requires an initialized ledger sink");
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
            "ForwardRenderPipeline CreateInstance received a mismatched pipeline id");
    }
    if (context.assemblyServices == nullptr) {
        return Result<std::unique_ptr<render::RenderPipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline requires ForwardRenderPipelineAssemblyServices");
    }
    if (context.assemblyServices->PipelineId() != kForwardRenderPipelineId) {
        return Result<std::unique_ptr<render::RenderPipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline assembly services target a different pipeline");
    }
    const auto* services =
        dynamic_cast<const ForwardRenderPipelineAssemblyServices*>(context.assemblyServices);
    if (services == nullptr) {
        return Result<std::unique_ptr<render::RenderPipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline requires typed forward assembly services");
    }

    auto instance = ForwardRenderPipelineInstance::Create(services->Desc());
    if (instance.IsErr()) {
        return Result<std::unique_ptr<render::RenderPipelineInstance>>::Err(
            instance.GetError(), std::string(instance.GetMessage()));
    }
    std::unique_ptr<render::RenderPipelineInstance> base = std::move(instance).Unwrap();
    return Result<std::unique_ptr<render::RenderPipelineInstance>>::Ok(std::move(base));
}

} // namespace duct::render_pipeline_forward
