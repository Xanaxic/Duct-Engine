#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <string>
#include <utility>

namespace duct::render_pipeline_forward {

namespace {

[[nodiscard]] auto ValidateForwardCreateDesc(const ForwardRenderPipelineCreateDesc& desc)
    -> Result<void> {
    if (desc.runtime.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires an RHI device");
    }
    if (desc.runtime.rhiDevice->GetFeatureProfile().backend != rhi::Backend::Vulkan) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline draw path is unsupported on the selected backend until RF-11");
    }
    if (desc.shaderDir.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "ForwardRenderPipeline requires an explicit shader directory");
    }
    return Result<void>::Ok();
}

} // namespace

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

    auto backend = TraditionalGeometryBackend::Create(desc.runtime, desc.shaderDir, desc.options);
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
    if (shutdown_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipelineInstance is shut down");
    }
    extractedThisFrame_ = false;
    graphBuiltThisFrame_ = false;
    return Result<void>::Ok();
}

auto ForwardRenderPipelineInstance::Extract(const render::RenderExtractContext&) -> Result<void> {
    if (shutdown_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipelineInstance is shut down");
    }
    auto tick = backend_->Tick(runtime_);
    if (tick.IsErr()) {
        return Result<void>::Err(tick.GetError(), "ForwardRenderPipeline extraction failed: " +
                                                      std::string(tick.GetMessage()));
    }
    extractedThisFrame_ = true;
    return Result<void>::Ok();
}

auto ForwardRenderPipelineInstance::BuildGraph(const render::RenderGraphBuildContext& context)
    -> Result<void> {
    if (shutdown_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipelineInstance is shut down");
    }
    if (!extractedThisFrame_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline BuildGraph called before Extract");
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
    graphBuiltThisFrame_ = true;
    return Result<void>::Ok();
}

auto ForwardRenderPipelineInstance::EndFrame(const render::RenderFrameEndContext& context)
    -> Result<void> {
    if (shutdown_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipelineInstance is shut down");
    }
    if (context.submitted && !graphBuiltThisFrame_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline submitted without BuildGraph");
    }
    return Result<void>::Ok();
}

void ForwardRenderPipelineInstance::SetFrameResourceContext(
    std::optional<rhi::FrameResourceContext> context) noexcept {
    frameResource_ = context;
}

void ForwardRenderPipelineInstance::OnFramebufferResized(std::uint32_t width,
                                                         std::uint32_t height) {
    if (!shutdown_) {
        backend_->OnFramebufferResized(runtime_, width, height);
    }
}

void ForwardRenderPipelineInstance::Shutdown() {
    if (shutdown_) {
        return;
    }
    if (backend_) {
        backend_->Shutdown(runtime_);
        backend_.reset();
    }
    shutdown_ = true;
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

auto ForwardRenderPipelineInstance::SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (shutdown_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipelineInstance is shut down");
    }
    return backend_->SetViewportRenderSize(width, height);
}

auto ForwardRenderPipelineInstance::SetExternalCameraView(const scene::SceneCameraView& view)
    -> Result<void> {
    if (shutdown_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipelineInstance is shut down");
    }
    return backend_->SetExternalCameraView(view);
}

void ForwardRenderPipelineInstance::ClearViewportRenderSize() noexcept {
    if (!shutdown_ && backend_) {
        backend_->ClearViewportRenderSize();
    }
}

auto ForwardRenderPipeline::PipelineId() const noexcept -> render::RenderPipelineId {
    return kForwardRenderPipelineId;
}

auto ForwardRenderPipeline::CreateInstance(const render::RenderPipelineCreateContext&)
    -> Result<std::unique_ptr<render::RenderPipelineInstance>> {
    return Result<std::unique_ptr<render::RenderPipelineInstance>>::Err(
        ErrorCode::InvalidData,
        "ForwardRenderPipeline requires render_runtime assembly services; use "
        "CreateForwardInstance");
}

auto CreateForwardRenderPipelineInstance(ForwardRenderPipelineCreateDesc desc)
    -> Result<std::unique_ptr<ForwardRenderPipelineInstance>> {
    return ForwardRenderPipelineInstance::Create(std::move(desc));
}

} // namespace duct::render_pipeline_forward
