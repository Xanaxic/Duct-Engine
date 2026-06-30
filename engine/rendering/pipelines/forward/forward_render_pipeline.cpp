#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/rhi/rhi_device.h"

#include <memory>
#include <string>
#include <utility>

namespace duct::render_pipeline_forward {

namespace {

constexpr std::uint32_t kRequiredPushConstantBytes = 64;
constexpr std::uint32_t kRequiredBindGroups = 3;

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

void ForwardRenderPipelineInstance::ClearViewportRenderSize() noexcept {
    if (frameState_.State() != ForwardPipelineFrameState::ShutDown && backend_) {
        backend_->ClearViewportRenderSize();
    }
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
