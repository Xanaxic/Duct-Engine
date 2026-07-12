#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/ui/imgui_backend/imgui_texture_registry.h"

#include <cstdint>
#include <optional>

namespace duct::imgui_backend {
class ImGuiBackend;
}
namespace duct::platform {
class Window;
}
namespace duct::rhi {
class RHIDevice;
}

namespace duct::editor {

enum class EditorInteractiveResizeState : std::uint8_t {
    Idle,
    InteractiveResize,
    CommitPending,
    CapturePending,
    QuiescentCommitPending,
};

class EditorInteractiveResizeController {
  public:
    EditorInteractiveResizeController() = default;
    ~EditorInteractiveResizeController() = default;

    [[nodiscard]] auto Initialize(rhi::RHIDevice& device, imgui_backend::ImGuiBackend& imgui,
                                  platform::Window& window, rhi::Format format) -> Result<void>;
    void ShutdownAfterDrain(rhi::RHIDevice& device) noexcept;

    void HandleEvent(const platform::Event& event) noexcept;
    [[nodiscard]] auto OnFramebufferResized(rhi::RHIDevice& device, platform::Window& window,
                                            std::uint32_t width, std::uint32_t height,
                                            rhi::Format format) -> Result<void>;
    struct FrameGraphResources {
        std::optional<frame_graph::ResourceHandle> sampledSnapshot;
    };

    [[nodiscard]] auto PrepareFrameGraph(frame_graph::FrameGraphBuilder& builder,
                                         imgui_backend::ImGuiBackend& imgui,
                                         std::uint32_t frameSlot) -> Result<FrameGraphResources>;
    [[nodiscard]] auto AppendCapturePass(frame_graph::FrameGraphBuilder& builder,
                                         frame_graph::ResourceHandle backbuffer,
                                         std::uint32_t width, std::uint32_t height) -> Result<void>;
    void NotifyPresentSucceeded() noexcept;
    void Cancel() noexcept;

    [[nodiscard]] auto HasPendingQuiescentCommit() const noexcept -> bool;
    [[nodiscard]] auto CommitPendingAfterDrain(imgui_backend::ImGuiBackend& imgui) -> Result<void>;

    [[nodiscard]] auto State() const noexcept -> EditorInteractiveResizeState { return state_; }
    [[nodiscard]] bool FreezesInteraction() const noexcept {
        return state_ != EditorInteractiveResizeState::Idle;
    }

  private:
    struct Snapshot {
        rhi::TextureHandle texture{};
        rhi::ResourceState state = rhi::ResourceState::Undefined;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::uint32_t logicalWidth = 0;
        std::uint32_t logicalHeight = 0;
        rhi::Format format = rhi::Format::Undefined;
        bool valid = false;
    };

    struct DeferredResize {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        rhi::Format format = rhi::Format::Undefined;
    };

    [[nodiscard]] auto CreateSnapshot(rhi::RHIDevice& device, platform::Window& window,
                                      std::uint32_t width, std::uint32_t height, rhi::Format format)
        -> Result<Snapshot>;
    [[nodiscard]] auto ImportSnapshot(frame_graph::FrameGraphBuilder& builder, const char* name,
                                      const Snapshot& snapshot) -> frame_graph::ResourceHandle;

    EditorInteractiveResizeState state_ = EditorInteractiveResizeState::Idle;
    Snapshot current_{};
    std::optional<Snapshot> pending_;
    std::optional<DeferredResize> deferredResize_;
    rhi::SamplerHandle sampler_{};
    ui_runtime::UiTextureHandle textureId_{};
    bool initialized_ = false;
    bool captureScheduled_ = false;
    bool capturePendingSnapshot_ = false;
    Snapshot* frameCaptureTarget_ = nullptr;
    rhi::RHIDevice* device_ = nullptr;
    platform::Window* window_ = nullptr;
};

} // namespace duct::editor
