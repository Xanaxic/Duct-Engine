#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include <utility>

namespace duct::render_runtime {

namespace {

[[nodiscard]] auto ToForwardRuntimeContext(const RenderRuntimeContext& context)
    -> render_pipeline_forward::ForwardSceneRuntimeContext {
    return render_pipeline_forward::ForwardSceneRuntimeContext{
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

[[nodiscard]] auto ToForwardOptions(const RenderRuntimeCreateOptions& options)
    -> render_pipeline_forward::ForwardPipelineCreateOptions {
    return render_pipeline_forward::ForwardPipelineCreateOptions{
        .output = options.output == RuntimeViewportOutput::ViewportTexture
                      ? render_pipeline_forward::ForwardViewportOutput::ViewportTexture
                      : render_pipeline_forward::ForwardViewportOutput::Swapchain,
        .bootstrapSampleScene = options.bootstrapSampleScene,
        .cameraSource = options.cameraSource == RuntimeCameraSource::ExternalSceneCameraView
                            ? render_pipeline_forward::ForwardCameraSource::ExternalSceneCameraView
                            : render_pipeline_forward::ForwardCameraSource::EcsWorldCamera,
    };
}

} // namespace

RenderRuntimeInstance::RenderRuntimeInstance(
    std::unique_ptr<render_pipeline_forward::ForwardRenderPipelineInstance> instance) noexcept
    : instance_(std::move(instance)) {}

auto RenderRuntimeInstance::Create(RenderRuntimeCreateDesc desc)
    -> Result<std::unique_ptr<RenderRuntimeInstance>> {
    auto instance = render_pipeline_forward::CreateForwardRenderPipelineInstance(
        render_pipeline_forward::ForwardRenderPipelineCreateDesc{
            .runtime = ToForwardRuntimeContext(desc.context),
            .shaderDir = std::move(desc.shaderDir),
            .options = ToForwardOptions(desc.options),
        });
    if (instance.IsErr()) {
        return Result<std::unique_ptr<RenderRuntimeInstance>>::Err(
            instance.GetError(), "RenderRuntimeInstance forward pipeline creation failed: " +
                                     std::string(instance.GetMessage()));
    }
    return Result<std::unique_ptr<RenderRuntimeInstance>>::Ok(
        std::unique_ptr<RenderRuntimeInstance>(
            new RenderRuntimeInstance(std::move(instance).Unwrap())));
}

RenderRuntimeInstance::~RenderRuntimeInstance() {
    Shutdown();
}

auto RenderRuntimeInstance::PipelineId() const noexcept -> render::RenderPipelineId {
    return render_pipeline_forward::kForwardRenderPipelineId;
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
    instance_->SetFrameResourceContext(context.frameResource);
    return instance_->BuildGraph(render::RenderGraphBuildContext{
        .snapshot = snapshot,
        .frameGraph = context.frameGraph,
        .frameContext = frameContext,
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
    instance_->OnFramebufferResized(width, height);
}

void RenderRuntimeInstance::Shutdown() {
    if (instance_) {
        instance_->Shutdown();
    }
}

auto RenderRuntimeInstance::GetViewportColor() const noexcept -> rhi::TextureHandle {
    return instance_ ? instance_->GetViewportColor() : rhi::TextureHandle{};
}

auto RenderRuntimeInstance::GetViewportColorWidth() const noexcept -> std::uint32_t {
    return instance_ ? instance_->GetViewportColorWidth() : 0U;
}

auto RenderRuntimeInstance::GetViewportColorHeight() const noexcept -> std::uint32_t {
    return instance_ ? instance_->GetViewportColorHeight() : 0U;
}

auto RenderRuntimeInstance::GetViewportColorFormat() const noexcept -> rhi::Format {
    return instance_ ? instance_->GetViewportColorFormat() : rhi::Format::Undefined;
}

auto RenderRuntimeInstance::GetViewportColorFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return instance_ ? instance_->GetViewportColorFrameGraphResource()
                     : frame_graph::kInvalidResourceHandle;
}

auto RenderRuntimeInstance::SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    return instance_->SetViewportRenderSize(width, height);
}

auto RenderRuntimeInstance::SetExternalCameraView(const scene::SceneCameraView& view)
    -> Result<void> {
    return instance_->SetExternalCameraView(view);
}

void RenderRuntimeInstance::ClearViewportRenderSize() noexcept {
    if (instance_) {
        instance_->ClearViewportRenderSize();
    }
}

} // namespace duct::render_runtime
