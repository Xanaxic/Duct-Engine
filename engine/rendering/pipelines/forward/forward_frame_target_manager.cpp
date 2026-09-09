#include "forward_frame_target_manager.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

namespace duct::render_pipeline_forward {

namespace {

[[nodiscard]] auto IsDefinedFormat(rhi::Format format) noexcept -> bool {
    return format != rhi::Format::Undefined;
}

void RetireTextureOrFatal(gpu_runtime::GpuRuntime* gpuRuntime, rhi::TextureHandle handle,
                          const char* debugName) noexcept {
    if (!handle.IsValid()) {
        return;
    }
    if (gpuRuntime == nullptr) {
        Fatal("ForwardFrameTargetManager",
              "Forward frame target manager: missing GpuRuntime for resource retirement");
    }
    auto retired = gpu_runtime::RetireAfterCompletedWork(*gpuRuntime, handle, debugName);
    if (retired.IsErr()) {
        Fatal("ForwardFrameTargetManager", retired.GetError().Message());
    }
}

[[nodiscard]] auto MakeTextureBinding(const frame_graph::Builder& builder,
                                      render::GraphBindingIdentity identity,
                                      frame_graph::ResourceHandle resource, std::uint32_t width,
                                      std::uint32_t height, rhi::Format format)
    -> render::GraphTextureBinding {
    return render::GraphTextureBinding{
        .identity = identity,
        .scope = builder.GetScope(),
        .resource = resource,
        .extent = {.width = width, .height = height},
        .format = format,
        .sampleCount = 1,
    };
}

} // namespace

auto ForwardFrameTargets::Configure(const ForwardFrameTargetsConfig& config)
    -> Result<void> {
    if (config.device == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager::Configure requires RHIDevice",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (config.gpuRuntime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager::Configure requires GpuRuntime",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsDefinedFormat(config.sceneColorFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager requires a SceneColor format",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsDefinedFormat(config.sceneDepthFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager requires a SceneDepth format",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsDefinedFormat(config.viewportColorFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager requires a ViewportColor format",
                                 duct::ErrorSubsystem::Rendering);
    }

    device_ = config.device;
    gpuRuntime_ = config.gpuRuntime;
    output_ = config.output;
    sceneColorFormat_ = config.sceneColorFormat;
    sceneDepthFormat_ = config.sceneDepthFormat;
    viewportColorFormat_ = config.viewportColorFormat;
    sceneColorClearValue_ = config.sceneColorClearValue;
    return Result<void>::Ok();
}

auto ForwardFrameTargets::UpdateRenderTargets(std::uint32_t offscreenWidth,
                                                    std::uint32_t offscreenHeight,
                                                    std::uint32_t swapchainWidth,
                                                    std::uint32_t swapchainHeight,
                                                    rhi::Format swapchainFormat) -> Result<void> {
    if (offscreenWidth == 0 || offscreenHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager offscreen extent must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (swapchainWidth == 0 || swapchainHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager swapchain extent must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsDefinedFormat(swapchainFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager swapchain format is undefined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (output_ == ViewportOutput::Swapchain &&
        (offscreenWidth != swapchainWidth || offscreenHeight != swapchainHeight)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager swapchain output requires offscreen "
                                 "and swapchain extents to match",
                                 duct::ErrorSubsystem::Rendering);
    }
    offscreenWidth_ = offscreenWidth;
    offscreenHeight_ = offscreenHeight;
    swapchainWidth_ = swapchainWidth;
    swapchainHeight_ = swapchainHeight;
    swapchainFormat_ = swapchainFormat;
    return Result<void>::Ok();
}

void ForwardFrameTargets::SetExtentsForResize(std::uint32_t offscreenWidth,
                                                    std::uint32_t offscreenHeight,
                                                    std::uint32_t swapchainWidth,
                                                    std::uint32_t swapchainHeight) noexcept {
    offscreenWidth_ = offscreenWidth;
    offscreenHeight_ = offscreenHeight;
    swapchainWidth_ = swapchainWidth;
    swapchainHeight_ = swapchainHeight;
}

void ForwardFrameTargets::SetSceneColorClearValue(rhi::ClearColor clearValue) noexcept {
    sceneColorClearValue_ = clearValue;
}

auto ForwardFrameTargets::EnsureViewportColor() -> Result<void> {
    if (offscreenWidth_ == 0 || offscreenHeight_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ViewportColor: offscreen extent must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (viewportColor_.IsValid() && viewportColorWidth_ == offscreenWidth_ &&
        viewportColorHeight_ == offscreenHeight_) {
        return Result<void>::Ok();
    }

    const auto previousTexture = viewportColor_;
    rhi::TextureDesc desc;
    desc.width = offscreenWidth_;
    desc.height = offscreenHeight_;
    desc.format = viewportColorFormat_;
    desc.dimension = rhi::TextureDimension::Texture2D;
    desc.usage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::Sampled |
                 rhi::TextureUsage::TransferSrc;
    desc.debugName = "forward_viewport_color";

    auto textureResult = gpuRuntime_->CreateTexture(desc);
    if (textureResult.IsErr()) {
        return duct::PropagateError(std::move(textureResult).TakeError(), "ViewportColor");
    }
    if (previousTexture.IsValid()) {
        device_->WaitIdle();
        RetireTextureOrFatal(gpuRuntime_, previousTexture, "forward_viewport_color_destroy");
    }

    viewportColor_ = textureResult.Unwrap();
    viewportColorWidth_ = offscreenWidth_;
    viewportColorHeight_ = offscreenHeight_;
    viewportColorState_ = rhi::ResourceState::Common;
    ++viewportColorGeneration_;
    hasCommittedContent_ = false;
    hasPendingContent_ = false;
    hasPendingViewportColorState_ = false;
    ClearPublishedGraphBindings();
    return Result<void>::Ok();
}

auto ForwardFrameTargets::EnsurePersistentTargets() -> Result<void> {
    if (output_ == ViewportOutput::ViewportTexture) {
        return EnsureViewportColor();
    }
    return Result<void>::Ok();
}

auto ForwardFrameTargets::DeclareSceneTargets(frame_graph::Builder& builder,
                                                    render::GraphBindingIdentity identity)
    -> Result<void> {
    ClearPublishedGraphBindings();
    hasPendingViewportColorState_ = false;
    hasPendingContent_ = false;
    if (!render::IsValid(identity)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager requires a valid frame/output identity",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto sceneColor = builder.CreateTexture(frame_graph::TextureDesc{
        .width = offscreenWidth_,
        .height = offscreenHeight_,
        .usage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::Sampled |
                 rhi::TextureUsage::TransferSrc,
        .format = sceneColorFormat_,
        .optimizedClearValue =
            rhi::TextureOptimizedClearValue{
                .color = sceneColorClearValue_,
            },
        .debugName = "SceneColor",
    });
    if (sceneColor.IsErr()) {
        return duct::PropagateError(std::move(sceneColor).TakeError(),
                                    "Forward SceneColor declaration failed");
    }

    auto sceneDepth = builder.CreateTexture(frame_graph::TextureDesc{
        .width = offscreenWidth_,
        .height = offscreenHeight_,
        .usage = rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled,
        .format = sceneDepthFormat_,
        .optimizedClearValue =
            rhi::TextureOptimizedClearValue{
                .depth = 1.0F,
            },
        .debugName = "SceneDepth",
    });
    if (sceneDepth.IsErr()) {
        ClearPublishedGraphBindings();
        return duct::PropagateError(std::move(sceneDepth).TakeError(),
                                    "Forward SceneDepth declaration failed");
    }

    publishedSceneColor_ = render::ColorGraphBinding{
        .texture = MakeTextureBinding(builder, identity, sceneColor.Unwrap(), offscreenWidth_,
                                      offscreenHeight_, sceneColorFormat_),
        .colorDomain = render::ColorDomain::SceneLinearHdr,
    };
    publishedSceneDepth_ = render::DepthGraphBinding{
        .texture = MakeTextureBinding(builder, identity, sceneDepth.Unwrap(), offscreenWidth_,
                                      offscreenHeight_, sceneDepthFormat_),
        .depthConvention = render::DepthConvention::ZeroToOneLessCompare,
    };
    return Result<void>::Ok();
}

auto ForwardFrameTargets::ImportDisplayOutput(
    frame_graph::Builder& builder, render::GraphBindingIdentity identity,
    rhi::FrameResourceContext frameResource,
    const rhi::AcquiredPresentationTarget* presentationTarget)
    -> Result<render::ColorGraphBinding> {
    if (!render::IsValid(identity)) {
        return Result<render::ColorGraphBinding>::Err(
            ErrorCode::InvalidData,
            "ForwardFrameTargetManager display import requires a valid frame/output identity",
            duct::ErrorSubsystem::Rendering);
    }
    if (output_ == ViewportOutput::ViewportTexture) {
        if (!viewportColor_.IsValid()) {
            return Result<render::ColorGraphBinding>::Err(
                ErrorCode::InvalidData,
                "ForwardFrameTargetManager requires ViewportColor before display import",
                duct::ErrorSubsystem::Rendering);
        }
        const auto resource = builder.ImportTexture(
            "ViewportColor", viewportColor_,
            frame_graph::TextureDesc{
                .width = viewportColorWidth_,
                .height = viewportColorHeight_,
                .format = viewportColorFormat_,
                .initialState = viewportColorState_,
                .debugName = "ViewportColor",
                .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
                .outputKind = frame_graph::FrameOutputKind::Viewport,
                .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame,
                .frameSerial = frameResource.frameSerial,
                .frameSlot = frameResource.frameSlot,
            });
        publishedDisplayColor_ = render::ColorGraphBinding{
            .texture = MakeTextureBinding(builder, identity, resource, viewportColorWidth_,
                                          viewportColorHeight_, viewportColorFormat_),
            .colorDomain = render::ColorDomain::DisplayAcesUnorm,
        };
        return Result<render::ColorGraphBinding>::Ok(*publishedDisplayColor_);
    }

    if (presentationTarget == nullptr || !presentationTarget->target.IsValid()) {
        return Result<render::ColorGraphBinding>::Err(
            ErrorCode::InvalidData,
            "ForwardFrameTargetManager requires an explicitly acquired presentation target",
            duct::ErrorSubsystem::Rendering);
    }
    if (offscreenWidth_ != swapchainWidth_ || offscreenHeight_ != swapchainHeight_) {
        return Result<render::ColorGraphBinding>::Err(
            ErrorCode::InvalidData,
            "ForwardFrameTargetManager swapchain output requires matching HDR and "
            "backbuffer extents",
            duct::ErrorSubsystem::Rendering);
    }
    const auto& acquiredInfo = presentationTarget->info;
    if (acquiredInfo.width != swapchainWidth_ || acquiredInfo.height != swapchainHeight_ ||
        acquiredInfo.colorFormat != swapchainFormat_) {
        return Result<render::ColorGraphBinding>::Err(
            ErrorCode::InvalidState,
            "ForwardFrameTargetManager target state does not match the exact acquired image",
            duct::ErrorSubsystem::Rendering);
    }
    auto importedTarget = builder.ImportPresentationTarget(
        "primary_presentation_target", presentationTarget->target, acquiredInfo, frameResource);
    if (importedTarget.IsErr()) {
        return Result<render::ColorGraphBinding>::Err(std::move(importedTarget).TakeError());
    }
    publishedDisplayColor_ = render::ColorGraphBinding{
        .texture = MakeTextureBinding(builder, identity, importedTarget.Unwrap(), swapchainWidth_,
                                      swapchainHeight_, swapchainFormat_),
        .colorDomain = render::ColorDomain::DisplaySwapchainSrgb,
    };
    return Result<render::ColorGraphBinding>::Ok(*publishedDisplayColor_);
}

void ForwardFrameTargets::NotePendingDisplayContent() noexcept {
    if (output_ == ViewportOutput::ViewportTexture) {
        pendingViewportColorState_ = rhi::ResourceState::ShaderRead;
        hasPendingViewportColorState_ = true;
        hasPendingContent_ = true;
    }
}

void ForwardFrameTargets::EndFrame(bool submitted) noexcept {
    if (hasPendingViewportColorState_) {
        if (submitted) {
            viewportColorState_ = pendingViewportColorState_;
        }
        hasPendingViewportColorState_ = false;
    }
    if (submitted && hasPendingContent_) {
        hasCommittedContent_ = true;
    }
    hasPendingContent_ = false;
    ClearPublishedGraphBindings();
}

void ForwardFrameTargets::ClearPublishedGraphBindings() noexcept {
    publishedSceneColor_.reset();
    publishedSceneDepth_.reset();
    publishedDisplayColor_.reset();
}

void ForwardFrameTargets::DestroyViewportColor() noexcept {
    RetireTextureOrFatal(gpuRuntime_, viewportColor_, "forward_viewport_color_destroy");
    viewportColor_.Reset();
    viewportColorWidth_ = 0;
    viewportColorHeight_ = 0;
    viewportColorState_ = rhi::ResourceState::Common;
    hasPendingViewportColorState_ = false;
    hasPendingContent_ = false;
    hasCommittedContent_ = false;
    ClearPublishedGraphBindings();
}

void ForwardFrameTargets::DestroyResourcesOrFatal() noexcept {
    DestroyViewportColor();
}

auto ForwardFrameTargets::OffscreenWidth() const noexcept -> std::uint32_t {
    return offscreenWidth_;
}

auto ForwardFrameTargets::OffscreenHeight() const noexcept -> std::uint32_t {
    return offscreenHeight_;
}

auto ForwardFrameTargets::SwapchainWidth() const noexcept -> std::uint32_t {
    return swapchainWidth_;
}

auto ForwardFrameTargets::SwapchainHeight() const noexcept -> std::uint32_t {
    return swapchainHeight_;
}

auto ForwardFrameTargets::SwapchainFormat() const noexcept -> rhi::Format {
    return swapchainFormat_;
}

auto ForwardFrameTargets::SceneColorFormat() const noexcept -> rhi::Format {
    return sceneColorFormat_;
}

auto ForwardFrameTargets::SceneDepthFormat() const noexcept -> rhi::Format {
    return sceneDepthFormat_;
}

auto ForwardFrameTargets::ViewportColorFormat() const noexcept -> rhi::Format {
    return viewportColorFormat_;
}

auto ForwardFrameTargets::DisplayOutputFormat() const noexcept -> rhi::Format {
    return output_ == ViewportOutput::ViewportTexture ? viewportColorFormat_
                                                             : swapchainFormat_;
}

auto ForwardFrameTargets::PersistentOutput() const noexcept
    -> std::optional<render::OutputTexture> {
    if (!viewportColor_.IsValid()) {
        return std::nullopt;
    }
    return render::OutputTexture{
        .texture = viewportColor_,
        .extent = {.width = viewportColorWidth_, .height = viewportColorHeight_},
        .format = viewportColorFormat_,
        .generation = viewportColorGeneration_,
    };
}

auto ForwardFrameTargets::HasCommittedContent() const noexcept -> bool {
    return hasCommittedContent_;
}

auto ForwardFrameTargets::HasPendingContent() const noexcept -> bool {
    return hasPendingContent_;
}

auto ForwardFrameTargets::PublishedSceneColor() const noexcept
    -> std::optional<render::ColorGraphBinding> {
    return publishedSceneColor_;
}

auto ForwardFrameTargets::PublishedSceneDepth() const noexcept
    -> std::optional<render::DepthGraphBinding> {
    return publishedSceneDepth_;
}

auto ForwardFrameTargets::PublishedDisplayColor() const noexcept
    -> std::optional<render::ColorGraphBinding> {
    return publishedDisplayColor_;
}

} // namespace duct::render_pipeline_forward
