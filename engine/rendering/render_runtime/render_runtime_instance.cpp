#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/frame_graph/frame_graph.h"

#include <string>
#include <utility>

namespace duct::render_runtime {

RenderRuntimeInstance::RenderRuntimeInstance(
    std::unique_ptr<render::RenderPipelineInstance> instance,
    std::unique_ptr<RenderRuntimePipelineControls> controls,
    render::RenderPipelineId pipelineId) noexcept
    : instance_(std::move(instance)), controls_(std::move(controls)),
      pipelineId_(std::move(pipelineId)) {}

auto RenderRuntimeInstance::Create(RenderRuntimeCreateDesc desc)
    -> Result<std::unique_ptr<RenderRuntimeInstance>> {
    if (desc.pipelineRegistry == nullptr) {
        return Result<std::unique_ptr<RenderRuntimeInstance>>::Err(
            ErrorCode::InvalidData, "RenderRuntimeInstance requires a pipeline registry",
            duct::ErrorSubsystem::Rendering);
    }
    if (!render::IsValid(desc.pipelineId)) {
        return Result<std::unique_ptr<RenderRuntimeInstance>>::Err(
            ErrorCode::InvalidData, "RenderRuntimeInstance requires a valid pipeline id",
            duct::ErrorSubsystem::Rendering);
    }
    auto creation = desc.pipelineRegistry->Create(RenderRuntimePipelineCreateRequest{
        .context = desc.context,
        .shaderLibrary = desc.shaderLibrary,
        .options = desc.options,
        .pipelineId = desc.pipelineId,
        .capabilities = {},
    });
    if (creation.IsErr()) {
        return duct::PropagateError(std::move(creation).TakeError(),
                                    "RenderRuntimeInstance pipeline creation failed");
    }
    auto pipelineCreation = std::move(creation).Unwrap();
    return Result<std::unique_ptr<RenderRuntimeInstance>>::Ok(
        std::unique_ptr<RenderRuntimeInstance>(new RenderRuntimeInstance(
            std::move(pipelineCreation.instance), std::move(pipelineCreation.controls),
            std::move(desc.pipelineId))));
}

RenderRuntimeInstance::~RenderRuntimeInstance() {
    Shutdown();
}

auto RenderRuntimeInstance::PipelineId() const noexcept -> render::RenderPipelineId {
    return pipelineId_;
}

auto RenderRuntimeInstance::BeginFrame(const render::RenderFrameSnapshot& snapshot,
                                       const render::FrameToken& frameToken) -> Result<void> {
    return instance_->BeginFrame(render::RenderFrameBeginContext{
        .snapshot = snapshot,
        .frameToken = frameToken,
    });
}

auto RenderRuntimeInstance::Extract(const render::RenderFrameSnapshot& snapshot,
                                    render::FrameContext& frameContext) -> Result<void> {
    return instance_->Extract(render::RenderExtractContext{
        .snapshot = snapshot,
        .frameContext = frameContext,
    });
}

auto RenderRuntimeInstance::BuildFrameGraph(const render::RenderFrameSnapshot& snapshot,
                                            render::FrameContext& frameContext,
                                            RenderRuntimeFrameGraphContext context)
    -> Result<void> {
    controls_->SetFrameResourceContext(context.frameResource);
    return instance_->BuildGraph(render::RenderGraphBuildContext{
        .snapshot = snapshot,
        .frameGraph = context.frameGraph,
        .frameContext = frameContext,
        .acquiredPresentationTargets = context.acquiredPresentationTargets,
        .unavailablePresentationTargets = context.unavailablePresentationTargets,
        .failedPresentationTargets = context.failedPresentationTargets,
    });
}

auto RenderRuntimeInstance::EndFrame(render::RenderFrameSerial serial, bool submitted)
    -> Result<void> {
    return instance_->EndFrame(render::RenderFrameEndContext{
        .serial = serial,
        .submitted = submitted,
    });
}

void RenderRuntimeInstance::OnFramebufferResized(std::uint32_t width, std::uint32_t height) {
    controls_->OnFramebufferResized(width, height);
}

void RenderRuntimeInstance::Shutdown() {
    if (controls_) {
        controls_->Shutdown();
    }
}

auto RenderRuntimeInstance::GetViewportColor() const noexcept -> rhi::TextureHandle {
    return controls_ ? controls_->GetViewportColor() : rhi::TextureHandle{};
}

auto RenderRuntimeInstance::GetViewportColorWidth() const noexcept -> std::uint32_t {
    return controls_ ? controls_->GetViewportColorWidth() : 0U;
}

auto RenderRuntimeInstance::GetViewportColorHeight() const noexcept -> std::uint32_t {
    return controls_ ? controls_->GetViewportColorHeight() : 0U;
}

auto RenderRuntimeInstance::GetViewportColorFormat() const noexcept -> rhi::Format {
    return controls_ ? controls_->GetViewportColorFormat() : rhi::Format::Undefined;
}

auto RenderRuntimeInstance::GetViewportColorFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return controls_ ? controls_->GetViewportColorFrameGraphResource()
                     : frame_graph::kInvalidResourceHandle;
}

auto RenderRuntimeInstance::GetSceneColorFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return controls_ ? controls_->GetSceneColorFrameGraphResource()
                     : frame_graph::kInvalidResourceHandle;
}

auto RenderRuntimeInstance::GetSceneDepthFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return controls_ ? controls_->GetSceneDepthFrameGraphResource()
                     : frame_graph::kInvalidResourceHandle;
}

auto RenderRuntimeInstance::GetOverlayMeshDraws() const noexcept
    -> std::span<const render::RenderOverlayMeshDraw> {
    return controls_ ? controls_->GetOverlayMeshDraws()
                     : std::span<const render::RenderOverlayMeshDraw>{};
}

auto RenderRuntimeInstance::GetFrameDiagnostics() const noexcept -> RenderRuntimeFrameDiagnostics {
    return controls_ ? controls_->GetFrameDiagnostics() : RenderRuntimeFrameDiagnostics{};
}

auto RenderRuntimeInstance::SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    return controls_->SetViewportRenderSize(width, height);
}

auto RenderRuntimeInstance::SetExternalCameraView(const scene::SceneCameraView& view)
    -> Result<void> {
    return controls_->SetExternalCameraView(view);
}

auto RenderRuntimeInstance::SetEnvironmentOverride(
    std::optional<RenderRuntimeEnvironmentOverride> environmentOverride) -> Result<void> {
    return controls_->SetEnvironmentOverride(std::move(environmentOverride));
}

auto RenderRuntimeInstance::SetClearColor(rhi::ClearColor clearColor) -> Result<void> {
    return controls_->SetClearColor(clearColor);
}

auto RenderRuntimeInstance::ConfigureOverlayPasses(render::RenderOverlaySetDesc overlaySet)
    -> Result<void> {
    return controls_->ConfigureOverlayPasses(std::move(overlaySet));
}

void RenderRuntimeInstance::ClearViewportRenderSize() noexcept {
    if (controls_) {
        controls_->ClearViewportRenderSize();
    }
}

void RenderRuntimeInstance::ClearOverlayPasses() noexcept {
    if (controls_) {
        controls_->ClearOverlayPasses();
    }
}

auto RenderRuntimeInstance::BindFrameLifecycle(render::RenderFrameLifecycle& lifecycle)
    -> Result<void> {
    if (!controls_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRuntimeInstance has no pipeline controls",
                                 duct::ErrorSubsystem::Rendering);
    }
    return controls_->BindFrameLifecycle(lifecycle);
}

auto RenderRuntimeInstance::PhysicalizeFrameGraph(frame_graph::FrameGraph& graph,
                                                  rhi::FrameResourceContext frameResource,
                                                  rhi::GpuRetirementToken rollbackToken)
    -> Result<frame_graph::FrameGraphPhysicalization> {
    if (!controls_) {
        return Result<frame_graph::FrameGraphPhysicalization>::Err(
            ErrorCode::InvalidData, "RenderRuntimeInstance has no pipeline controls",
            duct::ErrorSubsystem::Rendering);
    }
    return controls_->PhysicalizeFrameGraph(graph, frameResource, rollbackToken);
}

auto RenderRuntimeInstance::SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                                    rhi::GpuRetirementToken token) -> Result<void> {
    if (!controls_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRuntimeInstance has no pipeline controls",
                                 duct::ErrorSubsystem::Rendering);
    }
    return controls_->SubmitPhysicalizedFrame(frameResource, token);
}

auto RenderRuntimeInstance::AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                                   rhi::GpuRetirementToken token) -> Result<void> {
    if (!controls_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderRuntimeInstance has no pipeline controls",
                                 duct::ErrorSubsystem::Rendering);
    }
    return controls_->AbortPhysicalizedFrame(frameResource, token);
}

} // namespace duct::render_runtime
