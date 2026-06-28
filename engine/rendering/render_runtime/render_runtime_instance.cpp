#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include <string>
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
        .environmentPolicy =
            options.environmentPolicy == RuntimeEnvironmentPolicy::AllowNoEnvironment
                ? render_pipeline_forward::ForwardEnvironmentPolicy::AllowNoEnvironment
                : render_pipeline_forward::ForwardEnvironmentPolicy::RequireActiveEnvironment,
    };
}

} // namespace

RenderRuntimeInstance::RenderRuntimeInstance(
    std::unique_ptr<render::RenderPipelineInstance> instance,
    render_pipeline_forward::ForwardRuntimeControls& controls) noexcept
    : instance_(std::move(instance)), forwardControls_(&controls) {}

auto RenderRuntimeInstance::Create(RenderRuntimeCreateDesc desc)
    -> Result<std::unique_ptr<RenderRuntimeInstance>> {
    if (desc.shaderLibrary == nullptr) {
        return Result<std::unique_ptr<RenderRuntimeInstance>>::Err(
            ErrorCode::InvalidData, "RenderRuntimeInstance requires a ShaderLibrary service");
    }

    render_pipeline_forward::ForwardRenderPipeline pipeline;
    render_pipeline_forward::ForwardRenderPipelineAssemblyServices assemblyServices{
        render_pipeline_forward::ForwardRenderPipelineCreateDesc{
            .runtime = ToForwardRuntimeContext(desc.context),
            .shaderLibrary = desc.shaderLibrary,
            .options = ToForwardOptions(desc.options),
        }};
    auto instance = pipeline.CreateInstance(render::RenderPipelineCreateContext{
        .pipelineId = render_pipeline_forward::kForwardRenderPipelineId,
        .capabilities = {},
        .assemblyServices = &assemblyServices,
    });
    if (instance.IsErr()) {
        return Result<std::unique_ptr<RenderRuntimeInstance>>::Err(
            instance.GetError(), "RenderRuntimeInstance IRenderPipeline creation failed: " +
                                     std::string(instance.GetMessage()));
    }
    auto baseInstance = std::move(instance).Unwrap();
    auto* controls =
        dynamic_cast<render_pipeline_forward::ForwardRuntimeControls*>(baseInstance.get());
    if (controls == nullptr) {
        return Result<std::unique_ptr<RenderRuntimeInstance>>::Err(
            ErrorCode::InvalidData,
            "RenderRuntimeInstance forward pipeline did not expose runtime controls");
    }
    return Result<std::unique_ptr<RenderRuntimeInstance>>::Ok(
        std::unique_ptr<RenderRuntimeInstance>(
            new RenderRuntimeInstance(std::move(baseInstance), *controls)));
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
    forwardControls_->SetFrameResourceContext(context.frameResource);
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
    forwardControls_->OnFramebufferResized(width, height);
}

void RenderRuntimeInstance::Shutdown() {
    if (instance_) {
        forwardControls_->Shutdown();
    }
}

auto RenderRuntimeInstance::GetViewportColor() const noexcept -> rhi::TextureHandle {
    return forwardControls_ ? forwardControls_->GetViewportColor() : rhi::TextureHandle{};
}

auto RenderRuntimeInstance::GetViewportColorWidth() const noexcept -> std::uint32_t {
    return forwardControls_ ? forwardControls_->GetViewportColorWidth() : 0U;
}

auto RenderRuntimeInstance::GetViewportColorHeight() const noexcept -> std::uint32_t {
    return forwardControls_ ? forwardControls_->GetViewportColorHeight() : 0U;
}

auto RenderRuntimeInstance::GetViewportColorFormat() const noexcept -> rhi::Format {
    return forwardControls_ ? forwardControls_->GetViewportColorFormat() : rhi::Format::Undefined;
}

auto RenderRuntimeInstance::GetViewportColorFrameGraphResource() const noexcept
    -> frame_graph::ResourceHandle {
    return forwardControls_ ? forwardControls_->GetViewportColorFrameGraphResource()
                            : frame_graph::kInvalidResourceHandle;
}

auto RenderRuntimeInstance::GetFrameDiagnostics() const noexcept
    -> render_pipeline_forward::ForwardPipelineFrameDiagnostics {
    return forwardControls_ ? forwardControls_->GetFrameDiagnostics()
                            : render_pipeline_forward::ForwardPipelineFrameDiagnostics{};
}

auto RenderRuntimeInstance::SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    return forwardControls_->SetViewportRenderSize(width, height);
}

auto RenderRuntimeInstance::SetExternalCameraView(const scene::SceneCameraView& view)
    -> Result<void> {
    return forwardControls_->SetExternalCameraView(view);
}

void RenderRuntimeInstance::ClearViewportRenderSize() noexcept {
    if (forwardControls_) {
        forwardControls_->ClearViewportRenderSize();
    }
}

} // namespace duct::render_runtime
