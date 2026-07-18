#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/platform/window_chrome.h"

#include <cstdint>

namespace duct::dgui {
class DguiFrame;
}
namespace duct::platform {
class Window;
}

namespace duct::editor {

enum class EditorInteractiveResizeState : std::uint8_t {
    Idle,
    InteractiveResize,
    AwaitingFinalPresent,
};

class EditorInteractiveResizeController final {
  public:
    [[nodiscard]] auto Initialize(platform::Window& window) -> Result<void>;
    void Shutdown() noexcept;

    void HandleEvent(const platform::Event& event) noexcept;
    [[nodiscard]] auto OnFramebufferResized(std::uint32_t width, std::uint32_t height)
        -> Result<void>;
    [[nodiscard]] auto DrawPresentation(dgui::DguiFrame& frame, float dpiScale) const
        -> Result<void>;
    void NotifyPresentSucceeded(std::uint32_t width, std::uint32_t height) noexcept;
    void Cancel() noexcept;

    [[nodiscard]] auto State() const noexcept -> EditorInteractiveResizeState { return state_; }
    [[nodiscard]] bool FreezesInteraction() const noexcept {
        return state_ != EditorInteractiveResizeState::Idle;
    }

  private:
    struct FramebufferExtent {
        std::uint32_t width = 0;
        std::uint32_t height = 0;

        [[nodiscard]] bool IsValid() const noexcept { return width != 0 && height != 0; }
        friend constexpr auto operator==(FramebufferExtent, FramebufferExtent) noexcept
            -> bool = default;
    };

    EditorInteractiveResizeState state_ = EditorInteractiveResizeState::Idle;
    FramebufferExtent latestExtent_{};
    FramebufferExtent finalExtent_{};
    platform::WindowInteractiveResizePresentationOwner presentationOwner_ =
        platform::WindowInteractiveResizePresentationOwner::Platform;
    bool initialized_ = false;
};

} // namespace duct::editor
