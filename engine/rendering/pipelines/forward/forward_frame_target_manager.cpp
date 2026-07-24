#include "forward_frame_target_manager.h"

#include "engine/core/error/error_code.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/traditional_geometry_backend.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <string>

namespace duct::render_pipeline_forward {

namespace {

[[nodiscard]] auto SameClearColor(rhi::ClearColor lhs, rhi::ClearColor rhs) noexcept -> bool {
    return lhs.r == rhs.r && lhs.g == rhs.g && lhs.b == rhs.b && lhs.a == rhs.a;
}

[[nodiscard]] auto IsDefinedFormat(rhi::Format format) noexcept -> bool {
    return format != rhi::Format::Undefined;
}

[[nodiscard]] auto HasTonemapResources(const postprocess::TonemapPassResources& resources) noexcept
    -> bool {
    return resources.vertexShader.IsValid() || resources.fragmentShader.IsValid() ||
           resources.bindGroupLayout.IsValid() || resources.bindGroup.IsValid() ||
           resources.sceneColorSampler.IsValid() || resources.pipelineLayout.IsValid() ||
           resources.pipeline.IsValid();
}

[[nodiscard]] auto IssueTonemapRetirementTokenForAlreadyCompletedWork(
    gpu_runtime::GpuRuntime* gpuRuntime, const char* debugName) -> Result<rhi::GpuRetirementToken> {
    if (gpuRuntime == nullptr) {
        return Result<rhi::GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            "Forward frame target manager: missing GpuRuntime for resource retirement",
            duct::ErrorSubsystem::Rendering);
    }
    return gpuRuntime->GetDevice().IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        rhi::GpuQueueClass::Graphics, debugName);
}

[[nodiscard]] auto
RetireTonemapResourcesAfterAlreadyCompletedWork(gpu_runtime::GpuRuntime* gpuRuntime,
                                                postprocess::TonemapPassResources& resources,
                                                const char* debugName) -> Result<void> {
    if (!HasTonemapResources(resources)) {
        resources.outputFormat = rhi::Format::Undefined;
        return Result<void>::Ok();
    }
    auto token = IssueTonemapRetirementTokenForAlreadyCompletedWork(gpuRuntime, debugName);
    if (token.IsErr()) {
        return Result<void>::Err(std::move(token).TakeError());
    }
    auto retired = postprocess::DestroyTonemapPassResources(*gpuRuntime, resources, token.Unwrap());
    if (retired.IsErr()) {
        return retired;
    }
    return Result<void>::Ok();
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
    auto retired = gpu_runtime::RetireAfterAlreadyCompletedWork(*gpuRuntime, handle, debugName);
    if (retired.IsErr()) {
        Fatal("ForwardFrameTargetManager", retired.GetError().Message());
    }
}

} // namespace

auto ForwardFrameTargetManager::Configure(const ForwardFrameTargetManagerConfig& config)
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
    if (config.tonemapVertexShaderBytecode.empty() ||
        config.tonemapFragmentShaderBytecode.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager requires tonemap shader bytecode",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (config.tonemapVertexShaderFormat == rhi::ShaderBytecodeFormat::Undefined ||
        config.tonemapFragmentShaderFormat == rhi::ShaderBytecodeFormat::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager requires tonemap shader formats",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (config.tonemapVertexEntryPoint.empty() || config.tonemapFragmentEntryPoint.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardFrameTargetManager requires tonemap entry points",
                                 duct::ErrorSubsystem::Rendering);
    }

    device_ = config.device;
    gpuRuntime_ = config.gpuRuntime;
    output_ = config.output;
    sceneColorFormat_ = config.sceneColorFormat;
    sceneDepthFormat_ = config.sceneDepthFormat;
    viewportColorFormat_ = config.viewportColorFormat;
    sceneColorClearValue_ = config.sceneColorClearValue;
    tonemapVertexShaderFormat_ = config.tonemapVertexShaderFormat;
    tonemapFragmentShaderFormat_ = config.tonemapFragmentShaderFormat;
    tonemapVertexShaderBytecode_.assign(config.tonemapVertexShaderBytecode.begin(),
                                        config.tonemapVertexShaderBytecode.end());
    tonemapFragmentShaderBytecode_.assign(config.tonemapFragmentShaderBytecode.begin(),
                                          config.tonemapFragmentShaderBytecode.end());
    tonemapVertexEntryPoint_ = std::string(config.tonemapVertexEntryPoint);
    tonemapFragmentEntryPoint_ = std::string(config.tonemapFragmentEntryPoint);
    return Result<void>::Ok();
}

auto ForwardFrameTargetManager::UpdateRenderTargets(std::uint32_t offscreenWidth,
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
    if (output_ == ForwardViewportOutput::Swapchain &&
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

void ForwardFrameTargetManager::SetExtentsForResize(std::uint32_t offscreenWidth,
                                                    std::uint32_t offscreenHeight,
                                                    std::uint32_t swapchainWidth,
                                                    std::uint32_t swapchainHeight) noexcept {
    offscreenWidth_ = offscreenWidth;
    offscreenHeight_ = offscreenHeight;
    swapchainWidth_ = swapchainWidth;
    swapchainHeight_ = swapchainHeight;
}

void ForwardFrameTargetManager::SetSceneColorClearValue(rhi::ClearColor clearValue) noexcept {
    sceneColorClearValue_ = clearValue;
}

auto ForwardFrameTargetManager::EnsureSceneColor() -> Result<void> {
    if (offscreenWidth_ == 0 || offscreenHeight_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SceneColor: offscreen extent must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (sceneColor_.IsValid() && sceneColorWidth_ == offscreenWidth_ &&
        sceneColorHeight_ == offscreenHeight_ &&
        SameClearColor(createdSceneColorClearValue_, sceneColorClearValue_)) {
        return Result<void>::Ok();
    }

    if (sceneColor_.IsValid()) {
        device_->WaitIdle();
        DestroySceneColor();
    }

    rhi::TextureDesc desc;
    desc.width = offscreenWidth_;
    desc.height = offscreenHeight_;
    desc.format = sceneColorFormat_;
    desc.dimension = rhi::TextureDimension::Texture2D;
    desc.usage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::Sampled |
                 rhi::TextureUsage::TransferSrc;
    desc.optimizedClearValue = rhi::TextureOptimizedClearValue{.color = sceneColorClearValue_};
    desc.debugName = "forward_scene_color";

    auto textureResult = gpuRuntime_->CreateTexture(desc);
    if (textureResult.IsErr()) {
        return duct::PropagateError(std::move(textureResult).TakeError(), "SceneColor");
    }
    sceneColor_ = textureResult.Unwrap();
    sceneColorWidth_ = offscreenWidth_;
    sceneColorHeight_ = offscreenHeight_;
    createdSceneColorClearValue_ = sceneColorClearValue_;
    sceneColorState_ = rhi::ResourceState::Common;
    sceneColorResource_ = frame_graph::kInvalidResourceHandle;
    return Result<void>::Ok();
}

auto ForwardFrameTargetManager::EnsureSceneDepth() -> Result<void> {
    if (offscreenWidth_ == 0 || offscreenHeight_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SceneDepth: offscreen extent must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (sceneDepth_.IsValid() && sceneDepthWidth_ == offscreenWidth_ &&
        sceneDepthHeight_ == offscreenHeight_) {
        return Result<void>::Ok();
    }

    if (sceneDepth_.IsValid()) {
        device_->WaitIdle();
        DestroySceneDepth();
    }

    rhi::TextureDesc desc;
    desc.width = offscreenWidth_;
    desc.height = offscreenHeight_;
    desc.format = sceneDepthFormat_;
    desc.dimension = rhi::TextureDimension::Texture2D;
    desc.usage = rhi::TextureUsage::DepthStencilAttachment;
    desc.optimizedClearValue = rhi::TextureOptimizedClearValue{.depth = 1.0F};
    desc.debugName = "forward_scene_depth";

    auto textureResult = gpuRuntime_->CreateTexture(desc);
    if (textureResult.IsErr()) {
        return duct::PropagateError(std::move(textureResult).TakeError(), "SceneDepth");
    }
    sceneDepth_ = textureResult.Unwrap();
    sceneDepthWidth_ = offscreenWidth_;
    sceneDepthHeight_ = offscreenHeight_;
    sceneDepthState_ = rhi::ResourceState::Common;
    sceneDepthResource_ = frame_graph::kInvalidResourceHandle;
    return Result<void>::Ok();
}

auto ForwardFrameTargetManager::EnsureViewportColor() -> Result<void> {
    if (offscreenWidth_ == 0 || offscreenHeight_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ViewportColor: offscreen extent must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (viewportColor_.IsValid() && viewportColorWidth_ == offscreenWidth_ &&
        viewportColorHeight_ == offscreenHeight_) {
        return Result<void>::Ok();
    }
    if (viewportColor_.IsValid()) {
        device_->WaitIdle();
        DestroyViewportColor();
    }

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
    viewportColor_ = textureResult.Unwrap();
    viewportColorWidth_ = offscreenWidth_;
    viewportColorHeight_ = offscreenHeight_;
    viewportColorState_ = rhi::ResourceState::Common;
    viewportColorResource_ = frame_graph::kInvalidResourceHandle;
    return Result<void>::Ok();
}

auto ForwardFrameTargetManager::RecreateTonemapResources() -> Result<void> {
    const rhi::Format targetFormat =
        output_ == ForwardViewportOutput::ViewportTexture ? viewportColorFormat_ : swapchainFormat_;
    if (!IsDefinedFormat(targetFormat)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Tonemap resources: output format is undefined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (tonemapResources_.outputFormat == targetFormat && tonemapResources_.pipeline.IsValid()) {
        return Result<void>::Ok();
    }
    if (tonemapResources_.pipeline.IsValid()) {
        device_->WaitIdle();
    }
    auto destroyResult = RetireTonemapResourcesAfterAlreadyCompletedWork(
        gpuRuntime_, tonemapResources_, "forward_tonemap_recreate");
    if (destroyResult.IsErr()) {
        return duct::PropagateError(std::move(destroyResult).TakeError(),
                                    "Tonemap resource destroy");
    }

    postprocess::TonemapPassCreateDesc desc;
    desc.vertexShader.format = tonemapVertexShaderFormat_;
    desc.vertexShader.bytecode = tonemapVertexShaderBytecode_;
    desc.vertexShader.entryPoint = tonemapVertexEntryPoint_.c_str();
    desc.vertexShader.debugName = "tonemap_vert";
    desc.fragmentShader.format = tonemapFragmentShaderFormat_;
    desc.fragmentShader.bytecode = tonemapFragmentShaderBytecode_;
    desc.fragmentShader.entryPoint = tonemapFragmentEntryPoint_.c_str();
    desc.fragmentShader.debugName = "tonemap_frag";
    desc.outputFormat = targetFormat;

    auto resources = postprocess::CreateTonemapPassResources(*gpuRuntime_, desc);
    if (resources.IsErr()) {
        return duct::PropagateError(std::move(resources).TakeError(), "Tonemap resources");
    }
    tonemapResources_ = resources.Unwrap();
    return Result<void>::Ok();
}

auto ForwardFrameTargetManager::BindTonemapInput() -> Result<void> {
    auto bindResult =
        postprocess::BindTonemapPassInput(*gpuRuntime_, tonemapResources_, sceneColor_);
    if (bindResult.IsErr()) {
        return duct::PropagateError(std::move(bindResult).TakeError(), "Tonemap input");
    }
    return Result<void>::Ok();
}

auto ForwardFrameTargetManager::EnsureFrameTargetsAndTonemap() -> Result<void> {
    auto sceneColorResult = EnsureSceneColor();
    if (sceneColorResult.IsErr()) {
        return sceneColorResult;
    }
    auto sceneDepthResult = EnsureSceneDepth();
    if (sceneDepthResult.IsErr()) {
        return sceneDepthResult;
    }
    if (output_ == ForwardViewportOutput::ViewportTexture) {
        auto viewportColorResult = EnsureViewportColor();
        if (viewportColorResult.IsErr()) {
            return viewportColorResult;
        }
    }
    auto tonemapResult = RecreateTonemapResources();
    if (tonemapResult.IsErr()) {
        return tonemapResult;
    }
    return BindTonemapInput();
}

auto ForwardFrameTargetManager::ImportSceneTargets(frame_graph::FrameGraphBuilder& builder,
                                                   rhi::FrameResourceContext frameResource)
    -> Result<void> {
    hasPendingTargetStates_ = false;
    if (!sceneColor_.IsValid() || !sceneDepth_.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardFrameTargetManager requires SceneColor and SceneDepth before import",
            duct::ErrorSubsystem::Rendering);
    }
    sceneColorResource_ = builder.ImportTexture(
        "SceneColor", sceneColor_,
        frame_graph::FrameGraphTextureDesc{
            .width = sceneColorWidth_,
            .height = sceneColorHeight_,
            .format = sceneColorFormat_,
            .initialState = sceneColorState_,
            .debugName = "SceneColor",
            .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
            .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
            .outputKind = frame_graph::FrameOutputKind::Offscreen,
            .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame,
            .frameSerial = frameResource.frameSerial,
            .frameSlot = frameResource.frameSlot,
        });
    sceneDepthResource_ = builder.ImportTexture(
        "SceneDepth", sceneDepth_,
        frame_graph::FrameGraphTextureDesc{
            .width = sceneDepthWidth_,
            .height = sceneDepthHeight_,
            .format = sceneDepthFormat_,
            .initialState = sceneDepthState_,
            .debugName = "SceneDepth",
            .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
            .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
            .outputKind = frame_graph::FrameOutputKind::Offscreen,
            .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame,
            .frameSerial = frameResource.frameSerial,
            .frameSlot = frameResource.frameSlot,
        });
    viewportColorResource_ = frame_graph::kInvalidResourceHandle;
    return Result<void>::Ok();
}

auto ForwardFrameTargetManager::AddTonemapPass(
    frame_graph::FrameGraph& frameGraph, rhi::FrameResourceContext frameResource,
    const rhi::AcquiredPresentationTarget* presentationTarget, bool preservesSceneDepth)
    -> Result<postprocess::PostProcessImage> {
    auto& builder = frameGraph.GetBuilder();
    postprocess::TonemapPassDesc tonemapDesc;
    tonemapDesc.hdrInput = postprocess::PostProcessImage{
        .texture = sceneColor_,
        .resource = sceneColorResource_,
        .width = sceneColorWidth_,
        .height = sceneColorHeight_,
        .format = sceneColorFormat_,
    };
    if (output_ == ForwardViewportOutput::ViewportTexture) {
        if (!viewportColor_.IsValid()) {
            return Result<postprocess::PostProcessImage>::Err(
                ErrorCode::InvalidData,
                "ForwardFrameTargetManager requires ViewportColor before tonemap import",
                duct::ErrorSubsystem::Rendering);
        }
        viewportColorResource_ = builder.ImportTexture(
            "ViewportColor", viewportColor_,
            frame_graph::FrameGraphTextureDesc{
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
        tonemapDesc.ldrOutput = postprocess::PostProcessImage{
            .texture = viewportColor_,
            .resource = viewportColorResource_,
            .width = viewportColorWidth_,
            .height = viewportColorHeight_,
            .format = viewportColorFormat_,
        };
    } else {
        if (presentationTarget == nullptr || !presentationTarget->target.IsValid()) {
            return Result<postprocess::PostProcessImage>::Err(
                ErrorCode::InvalidData,
                "ForwardFrameTargetManager requires an explicitly acquired presentation target",
                duct::ErrorSubsystem::Rendering);
        }
        if (sceneColorWidth_ != swapchainWidth_ || sceneColorHeight_ != swapchainHeight_) {
            return Result<postprocess::PostProcessImage>::Err(
                ErrorCode::InvalidData,
                "ForwardFrameTargetManager swapchain tonemap requires matching HDR and "
                "backbuffer extents",
                duct::ErrorSubsystem::Rendering);
        }
        const auto& acquiredInfo = presentationTarget->info;
        if (acquiredInfo.width != swapchainWidth_ || acquiredInfo.height != swapchainHeight_ ||
            acquiredInfo.colorFormat != swapchainFormat_) {
            return Result<postprocess::PostProcessImage>::Err(
                ErrorCode::InvalidState,
                "ForwardFrameTargetManager target state does not match the exact acquired image",
                duct::ErrorSubsystem::Rendering);
        }
        auto importedTarget = builder.ImportPresentationTarget(
            "primary_presentation_target", presentationTarget->target, acquiredInfo, frameResource);
        if (importedTarget.IsErr()) {
            return Result<postprocess::PostProcessImage>::Err(
                std::move(importedTarget).TakeError());
        }
        tonemapDesc.ldrOutput = postprocess::PostProcessImage{
            .resource = importedTarget.Unwrap(),
            .width = swapchainWidth_,
            .height = swapchainHeight_,
            .format = swapchainFormat_,
        };
    }
    tonemapDesc.exposure = 1.0F;

    auto tonemapResult = postprocess::AddTonemapPass(frameGraph, tonemapResources_, tonemapDesc);
    if (tonemapResult.IsErr()) {
        return Result<postprocess::PostProcessImage>::Err(std::move(tonemapResult).TakeError());
    }

    pendingSceneColorState_ = rhi::ResourceState::ShaderRead;
    pendingSceneDepthState_ =
        preservesSceneDepth ? rhi::ResourceState::DepthRead : rhi::ResourceState::DepthWrite;
    pendingViewportColorState_ = rhi::ResourceState::ShaderRead;
    pendingFrameHasViewportColor_ = output_ == ForwardViewportOutput::ViewportTexture;
    hasPendingTargetStates_ = true;
    return tonemapResult;
}

void ForwardFrameTargetManager::EndFrame(bool submitted) noexcept {
    if (!hasPendingTargetStates_) {
        return;
    }
    if (submitted) {
        sceneColorState_ = pendingSceneColorState_;
        sceneDepthState_ = pendingSceneDepthState_;
        if (pendingFrameHasViewportColor_) {
            viewportColorState_ = pendingViewportColorState_;
        }
    }
    hasPendingTargetStates_ = false;
    pendingFrameHasViewportColor_ = false;
}

void ForwardFrameTargetManager::DestroySceneColor() noexcept {
    RetireTextureOrFatal(gpuRuntime_, sceneColor_, "forward_scene_color_destroy");
    sceneColor_.Reset();
    sceneColorWidth_ = 0;
    sceneColorHeight_ = 0;
    sceneColorState_ = rhi::ResourceState::Common;
    sceneColorResource_ = frame_graph::kInvalidResourceHandle;
}

void ForwardFrameTargetManager::DestroySceneDepth() noexcept {
    RetireTextureOrFatal(gpuRuntime_, sceneDepth_, "forward_scene_depth_destroy");
    sceneDepth_.Reset();
    sceneDepthWidth_ = 0;
    sceneDepthHeight_ = 0;
    sceneDepthState_ = rhi::ResourceState::Common;
    sceneDepthResource_ = frame_graph::kInvalidResourceHandle;
}

void ForwardFrameTargetManager::DestroyViewportColor() noexcept {
    RetireTextureOrFatal(gpuRuntime_, viewportColor_, "forward_viewport_color_destroy");
    viewportColor_.Reset();
    viewportColorWidth_ = 0;
    viewportColorHeight_ = 0;
    viewportColorState_ = rhi::ResourceState::Common;
    viewportColorResource_ = frame_graph::kInvalidResourceHandle;
}

void ForwardFrameTargetManager::DestroyResourcesOrFatal() noexcept {
    auto retired = RetireTonemapResourcesAfterAlreadyCompletedWork(gpuRuntime_, tonemapResources_,
                                                                   "forward_tonemap_destroy");
    if (retired.IsErr()) {
        Fatal("ForwardFrameTargetManager", retired.GetError().Message());
    }
    DestroySceneColor();
    DestroySceneDepth();
    DestroyViewportColor();
    hasPendingTargetStates_ = false;
    pendingFrameHasViewportColor_ = false;
}

auto ForwardFrameTargetManager::OffscreenWidth() const noexcept -> std::uint32_t {
    return offscreenWidth_;
}

auto ForwardFrameTargetManager::OffscreenHeight() const noexcept -> std::uint32_t {
    return offscreenHeight_;
}

auto ForwardFrameTargetManager::SwapchainWidth() const noexcept -> std::uint32_t {
    return swapchainWidth_;
}

auto ForwardFrameTargetManager::SwapchainHeight() const noexcept -> std::uint32_t {
    return swapchainHeight_;
}

auto ForwardFrameTargetManager::SwapchainFormat() const noexcept -> rhi::Format {
    return swapchainFormat_;
}

auto ForwardFrameTargetManager::SceneColorFormat() const noexcept -> rhi::Format {
    return sceneColorFormat_;
}

auto ForwardFrameTargetManager::SceneDepthFormat() const noexcept -> rhi::Format {
    return sceneDepthFormat_;
}

auto ForwardFrameTargetManager::ViewportColorFormat() const noexcept -> rhi::Format {
    return viewportColorFormat_;
}

auto ForwardFrameTargetManager::SceneColor() const noexcept -> rhi::TextureHandle {
    return sceneColor_;
}

auto ForwardFrameTargetManager::SceneColorWidth() const noexcept -> std::uint32_t {
    return sceneColorWidth_;
}

auto ForwardFrameTargetManager::SceneColorHeight() const noexcept -> std::uint32_t {
    return sceneColorHeight_;
}

auto ForwardFrameTargetManager::SceneColorResource() const noexcept -> frame_graph::ResourceHandle {
    return sceneColorResource_;
}

auto ForwardFrameTargetManager::SceneDepthResource() const noexcept -> frame_graph::ResourceHandle {
    return sceneDepthResource_;
}

auto ForwardFrameTargetManager::ViewportColor() const noexcept -> rhi::TextureHandle {
    return viewportColor_;
}

auto ForwardFrameTargetManager::ViewportColorWidth() const noexcept -> std::uint32_t {
    return viewportColorWidth_;
}

auto ForwardFrameTargetManager::ViewportColorHeight() const noexcept -> std::uint32_t {
    return viewportColorHeight_;
}

auto ForwardFrameTargetManager::ViewportColorResource() const noexcept
    -> frame_graph::ResourceHandle {
    return viewportColorResource_;
}

} // namespace duct::render_pipeline_forward
