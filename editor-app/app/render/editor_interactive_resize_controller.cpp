#include "editor_interactive_resize_controller.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/ui/imgui_backend/imgui_backend.h"

#include <algorithm>
#include <string>

namespace duct::editor {

auto EditorInteractiveResizeController::CreateSnapshot(rhi::RHIDevice& device,
                                                       platform::Window& window,
                                                       std::uint32_t width, std::uint32_t height,
                                                       rhi::Format format) -> Result<Snapshot> {
    auto logical = window.GetLogicalSize();
    if (logical.IsErr()) {
        return Result<Snapshot>::Err(logical.GetError(), std::string(logical.GetMessage()));
    }
    auto texture = device.CreateTexture(rhi::TextureDesc{
        .width = width,
        .height = height,
        .format = format,
        .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst,
        .debugName = "editor_interactive_resize_snapshot",
    });
    if (texture.IsErr()) {
        return Result<Snapshot>::Err(texture.GetError(), std::string(texture.GetMessage()));
    }
    return Result<Snapshot>::Ok(Snapshot{
        .texture = texture.Unwrap(),
        .width = width,
        .height = height,
        .logicalWidth = logical.Unwrap().first,
        .logicalHeight = logical.Unwrap().second,
        .format = format,
    });
}

auto EditorInteractiveResizeController::Initialize(rhi::RHIDevice& device,
                                                   imgui_backend::ImGuiBackend& imgui,
                                                   platform::Window& window, rhi::Format format)
    -> Result<void> {
    if (initialized_) {
        return Result<void>::Ok();
    }
    auto framebuffer = window.GetFramebufferSize();
    if (framebuffer.IsErr()) {
        return Result<void>::Err(framebuffer.GetError(), std::string(framebuffer.GetMessage()));
    }
    auto snapshot = CreateSnapshot(device, window, framebuffer.Unwrap().first,
                                   framebuffer.Unwrap().second, format);
    if (snapshot.IsErr()) {
        return Result<void>::Err(snapshot.GetError(), std::string(snapshot.GetMessage()));
    }

    rhi::SamplerDesc samplerDesc{};
    samplerDesc.minFilter = rhi::FilterMode::Nearest;
    samplerDesc.magFilter = rhi::FilterMode::Nearest;
    samplerDesc.mipFilter = rhi::FilterMode::Nearest;
    samplerDesc.addressU = rhi::AddressMode::ClampToEdge;
    samplerDesc.addressV = rhi::AddressMode::ClampToEdge;
    samplerDesc.addressW = rhi::AddressMode::ClampToEdge;
    samplerDesc.debugName = "editor_interactive_resize_snapshot_sampler";
    auto sampler = device.CreateSampler(samplerDesc);
    if (sampler.IsErr()) {
        device.DestroyTexture(snapshot.Unwrap().texture);
        return Result<void>::Err(sampler.GetError(), std::string(sampler.GetMessage()));
    }
    auto textureId = imgui.RegisterTexture(snapshot.Unwrap().texture, sampler.Unwrap());
    if (textureId.IsErr()) {
        device.DestroySampler(sampler.Unwrap());
        device.DestroyTexture(snapshot.Unwrap().texture);
        return Result<void>::Err(textureId.GetError(), std::string(textureId.GetMessage()));
    }

    current_ = snapshot.Unwrap();
    sampler_ = sampler.Unwrap();
    textureId_ = textureId.Unwrap();
    device_ = &device;
    window_ = &window;
    initialized_ = true;
    return Result<void>::Ok();
}

void EditorInteractiveResizeController::ShutdownAfterDrain(rhi::RHIDevice& device) noexcept {
    if (pending_.has_value() && pending_->texture.IsValid()) {
        device.DestroyTexture(pending_->texture);
    }
    if (current_.texture.IsValid()) {
        device.DestroyTexture(current_.texture);
    }
    if (sampler_.IsValid()) {
        device.DestroySampler(sampler_);
    }
    *this = EditorInteractiveResizeController{};
}

void EditorInteractiveResizeController::HandleEvent(const platform::Event& event) noexcept {
    if (event.type == platform::EventType::WindowInteractiveResizeBegin) {
        if (state_ == EditorInteractiveResizeState::QuiescentCommitPending ||
            capturePendingSnapshot_) {
            return;
        }
        state_ = EditorInteractiveResizeState::InteractiveResize;
    } else if (event.type == platform::EventType::WindowInteractiveResizeEnd &&
               state_ == EditorInteractiveResizeState::InteractiveResize) {
        state_ = EditorInteractiveResizeState::CommitPending;
    } else if (event.type == platform::EventType::WindowClose ||
               event.type == platform::EventType::Quit) {
        Cancel();
    }
}

auto EditorInteractiveResizeController::OnFramebufferResized(rhi::RHIDevice& device,
                                                             platform::Window& window,
                                                             std::uint32_t width,
                                                             std::uint32_t height,
                                                             rhi::Format format) -> Result<void> {
    if (!initialized_ || width == 0 || height == 0) {
        return Result<void>::Ok();
    }
    if ((state_ == EditorInteractiveResizeState::QuiescentCommitPending ||
         capturePendingSnapshot_) &&
        pending_.has_value()) {
        // This pending snapshot has already been submitted for capture. Retain
        // it until the next pre-frame drain commits it, then capture only the
        // latest observed resize request.
        deferredResize_ = DeferredResize{.width = width, .height = height, .format = format};
        return Result<void>::Ok();
    }
    if (pending_.has_value() && pending_->texture.IsValid()) {
        device.DestroyTexture(pending_->texture);
        pending_.reset();
    }
    auto snapshot = CreateSnapshot(device, window, width, height, format);
    if (snapshot.IsErr()) {
        return Result<void>::Err(snapshot.GetError(), std::string(snapshot.GetMessage()));
    }
    pending_ = snapshot.Unwrap();
    if (state_ == EditorInteractiveResizeState::Idle) {
        state_ = EditorInteractiveResizeState::CapturePending;
    }
    return Result<void>::Ok();
}

auto EditorInteractiveResizeController::ImportSnapshot(frame_graph::FrameGraphBuilder& builder,
                                                       const char* name, const Snapshot& snapshot)
    -> frame_graph::ResourceHandle {
    return builder.ImportTexture(
        name, snapshot.texture,
        frame_graph::FrameGraphTextureDesc{
            .width = snapshot.width,
            .height = snapshot.height,
            .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst,
            .format = snapshot.format,
            .initialState = snapshot.state,
            .discardContentsBeforeFirstWrite = snapshot.state == rhi::ResourceState::Undefined,
            .debugName = name,
            .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
            .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
            .outputKind = frame_graph::FrameOutputKind::Offscreen,
            .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame,
        });
}

auto EditorInteractiveResizeController::PrepareFrameGraph(frame_graph::FrameGraphBuilder& builder,
                                                          imgui_backend::ImGuiBackend&,
                                                          std::uint32_t)
    -> Result<FrameGraphResources> {
    frameCaptureTarget_ = nullptr;
    if (!initialized_) {
        return Result<FrameGraphResources>::Ok({});
    }
    FrameGraphResources resources;
    if (FreezesInteraction() && current_.valid) {
        resources.sampledSnapshot = ImportSnapshot(builder, "resize_snapshot_display", current_);
        current_.state = rhi::ResourceState::ShaderRead;
    }
    if (state_ == EditorInteractiveResizeState::Idle) {
        frameCaptureTarget_ = &current_;
    } else if (state_ == EditorInteractiveResizeState::CapturePending) {
        frameCaptureTarget_ = pending_.has_value() ? &*pending_ : &current_;
    }
    return Result<FrameGraphResources>::Ok(resources);
}

auto EditorInteractiveResizeController::AppendCapturePass(frame_graph::FrameGraphBuilder& builder,
                                                          frame_graph::ResourceHandle backbuffer,
                                                          std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (frameCaptureTarget_ == nullptr || width == 0 || height == 0) {
        return Result<void>::Ok();
    }
    Snapshot& target = *frameCaptureTarget_;
    const auto copyWidth = std::min(width, target.width);
    const auto copyHeight = std::min(height, target.height);
    const auto targetResource = ImportSnapshot(builder, "resize_snapshot_capture", target);
    const auto targetTexture = target.texture;
    auto pass = builder.BeginPass(
        "capture_editor_resize_snapshot", frame_graph::PassType::Copy,
        [targetTexture, copyWidth, copyHeight](frame_graph::ExecuteContext& context) {
            return context.commandList.CopyTextureRegion(
                rhi::RenderingAttachmentTarget{}, targetTexture,
                rhi::TextureCopyRegion{.width = copyWidth, .height = copyHeight, .depth = 1});
        },
        {.hasSideEffects = true});
    if (pass.IsErr()) {
        return pass;
    }
    if (auto read = builder.Read(backbuffer, rhi::ResourceState::CopySrc,
                                 frame_graph::FrameAccessStage::Transfer,
                                 frame_graph::FrameQueueIntent::Graphics);
        read.IsErr()) {
        return read;
    }
    if (auto write = builder.Write(targetResource, rhi::ResourceState::CopyDst,
                                   frame_graph::FrameAccessStage::Transfer,
                                   frame_graph::FrameQueueIntent::Graphics);
        write.IsErr()) {
        return write;
    }
    auto present = builder.BeginPass(
        "restore_swapchain_present_after_resize_snapshot", frame_graph::PassType::Graphics,
        [](frame_graph::ExecuteContext&) { return Result<void>::Ok(); }, {.hasSideEffects = true});
    if (present.IsErr()) {
        return present;
    }
    if (auto restore = builder.Read(backbuffer, rhi::ResourceState::Present,
                                    frame_graph::FrameAccessStage::Transfer,
                                    frame_graph::FrameQueueIntent::Graphics);
        restore.IsErr()) {
        return restore;
    }
    // Offscreen FrameGraph outputs are finalized to ShaderRead after the copy pass.
    target.state = rhi::ResourceState::ShaderRead;
    captureScheduled_ = true;
    capturePendingSnapshot_ = pending_.has_value() && &target == &*pending_;
    return Result<void>::Ok();
}

void EditorInteractiveResizeController::NotifyPresentSucceeded() noexcept {
    if (state_ == EditorInteractiveResizeState::CommitPending) {
        state_ = EditorInteractiveResizeState::CapturePending;
    }
    if (!captureScheduled_) {
        return;
    }
    captureScheduled_ = false;
    frameCaptureTarget_ = nullptr;
    if (capturePendingSnapshot_) {
        capturePendingSnapshot_ = false;
        if (pending_.has_value()) {
            pending_->valid = true;
            state_ = EditorInteractiveResizeState::QuiescentCommitPending;
        }
    } else if (state_ == EditorInteractiveResizeState::Idle) {
        current_.valid = true;
    } else if (state_ == EditorInteractiveResizeState::CapturePending) {
        current_.valid = true;
        state_ = EditorInteractiveResizeState::Idle;
    }
}

auto EditorInteractiveResizeController::HasPendingQuiescentCommit() const noexcept -> bool {
    return state_ == EditorInteractiveResizeState::QuiescentCommitPending;
}

auto EditorInteractiveResizeController::CommitPendingAfterDrain(imgui_backend::ImGuiBackend& imgui)
    -> Result<void> {
    if (!initialized_ || state_ != EditorInteractiveResizeState::QuiescentCommitPending ||
        !pending_.has_value() || device_ == nullptr || window_ == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorInteractiveResizeController has no pending quiescent resize commit");
    }

    auto replaced = imgui.ReplaceTextureAfterDrain(textureId_, pending_->texture, sampler_);
    if (replaced.IsErr()) {
        return Result<void>::Err(replaced.GetError(), std::string(replaced.GetMessage()));
    }

    const rhi::TextureHandle oldTexture = current_.texture;
    current_ = *pending_;
    current_.valid = true;
    pending_.reset();
    if (oldTexture.IsValid()) {
        device_->DestroyTexture(oldTexture);
    }
    state_ = EditorInteractiveResizeState::Idle;

    if (!deferredResize_.has_value()) {
        return Result<void>::Ok();
    }
    const DeferredResize deferred = *deferredResize_;
    deferredResize_.reset();
    auto replacement = CreateSnapshot(*device_, *window_, deferred.width, deferred.height,
                                      deferred.format);
    if (replacement.IsErr()) {
        return Result<void>::Err(replacement.GetError(), std::string(replacement.GetMessage()));
    }
    pending_ = replacement.Unwrap();
    state_ = EditorInteractiveResizeState::CapturePending;
    return Result<void>::Ok();
}

void EditorInteractiveResizeController::Cancel() noexcept {
    if (state_ == EditorInteractiveResizeState::QuiescentCommitPending ||
        capturePendingSnapshot_) {
        return;
    }
    state_ = EditorInteractiveResizeState::Idle;
    captureScheduled_ = false;
    capturePendingSnapshot_ = false;
    frameCaptureTarget_ = nullptr;
}

} // namespace duct::editor
