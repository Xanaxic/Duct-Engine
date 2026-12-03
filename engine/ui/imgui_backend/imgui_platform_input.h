#pragma once

// ImGuiPlatformInput — feeds duct::platform events and window metrics into the
// active Dear ImGui context's IO.  Never includes SDL: it consumes only the
// platform abstraction's POD event structs and Window queries.
//
// Responsibilities (spec §E1):
//   - Translate mouse move/button/wheel, key down/up (+modifiers), and UTF-8
//     text input events into ImGui IO.
//   - Wire the three distinct size concepts every frame:
//       * logical (window) size      -> io.DisplaySize
//       * framebuffer (pixel) size   -> used with logical to derive
//       * io.DisplayFramebufferScale  = framebuffer / logical
//   - Drive IME: convert ImGui desktop-logical caret coordinates into the
//     owning window's local-logical coordinates and call
//     Window::SetTextInputArea; toggle
//     Window::SetTextInputEnabled to match io.WantTextInput.
//   - Expose WantCaptureMouse()/WantCaptureKeyboard() for input routing.
//
// SDL keycodes/mods arrive as raw integer values in KeyData (the platform layer
// does not define its own keycode enum), so the SDL constant values needed for
// the ImGuiKey mapping are inlined here as named constants with their origin
// documented.  The backend must not include SDL headers.

#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/ui/imgui_backend/imgui_input_event.h"
#include "engine/ui/imgui_backend/imgui_platform_backend_state.h"

#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <vector>

struct ImGuiContext;

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::imgui_backend {

class ImGuiPlatformInput {
  public:
    ImGuiPlatformInput() noexcept = default;
    ~ImGuiPlatformInput();

    ImGuiPlatformInput(const ImGuiPlatformInput&) = delete;
    auto operator=(const ImGuiPlatformInput&) -> ImGuiPlatformInput& = delete;
    ImGuiPlatformInput(ImGuiPlatformInput&&) = delete;
    auto operator=(ImGuiPlatformInput&&) -> ImGuiPlatformInput& = delete;

    // Bind to the active ImGui context.  Sets backend platform flags and the
    // backend name.  `context` must be current.
    [[nodiscard]] auto
    Initialize(ImGuiContext* context,
               detail::ImGuiPlatformBackendUserData* sharedPlatformState = nullptr,
               bool useDesktopMouseCoordinates = false) -> Result<void>;

    // Release the per-context IME state and detach from the context.  If the last reconciled
    // frame left native text input enabled on a window, it is disabled here first so the window
    // is not rebuilt or closed while still routing IME input.  Must be called while the ImGui
    // context is still alive (before it is destroyed).
    void Shutdown() noexcept;

    // Push a single platform event into ImGui IO.  Unhandled event types are
    // ignored (returns Ok).  Returns Err only on a genuine contract violation.
    [[nodiscard]] auto ProcessEvent(const platform::Event& event) -> Result<void>;

    void QueueEvent(const platform::Event& event);
    // Stops at an interaction boundary, and waits for every submitted native event before
    // admitting another batch. The backend processes viewport bookkeeping before SubmitEvent.
    [[nodiscard]] auto TakeInputBatch() -> std::vector<InputEvent>;
    void DeferInputBatch(std::span<const InputEvent> events);
    [[nodiscard]] auto SubmitEvent(const InputEvent& event,
                                   InputDelivery delivery = InputDelivery::Native) -> Result<void>;
    void CollectProcessedEvents();
    void CaptureKeyboardClaims();
    [[nodiscard]] auto ProcessedEvents() const noexcept -> std::span<const InputEvent> {
        return processedEvents_;
    }
    void CancelInput(std::optional<platform::WindowId> window = std::nullopt) noexcept;
    void ResetQueuedEvents() noexcept;
    [[nodiscard]] auto HasPendingEvents() const noexcept -> bool {
        return !queuedEvents_.empty() || !submittedEvents_.empty();
    }

    // Update per-frame display metrics from the window and advance the frame
    // delta clock.  `deltaSeconds` must be > 0.  Queries logical + framebuffer
    // size and display scale from the window; a failed scale query is a hard
    // error (never silently treated as 1.0).
    [[nodiscard]] auto NewFrame(platform::Window& window, float deltaSeconds) -> Result<void>;

    // Reconcile IME state with ImGui: enable/disable text input on the window to
    // match io.WantTextInput, and forward the requested caret rectangle.
    // Converts ImGui desktop-logical coordinates to window-local logical
    // coordinates before calling Window::SetTextInputArea.
    [[nodiscard]] auto UpdateImeState(platform::Window& window,
                                      bool suppressNativeTextInput = false) -> Result<void>;

    // Reconcile ImGui's frame-final mouse cursor request with the platform OS
    // cursor.  Must be called from ImGuiBackend::EndFrame after UI submission
    // and before ImGui::Render(); NewFrame intentionally does not read cursor.
    [[nodiscard]] auto UpdateMouseCursor(platform::Window& window) -> Result<void>;

    // Convert ImGui desktop-logical IME coordinates to a window-local logical
    // area. DPI/framebuffer scale is deliberately absent: ImGui's InputPos is
    // already expressed in logical viewport coordinates.
    struct LogicalRect {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::int32_t w = 0;
        std::int32_t h = 0;
    };
    [[nodiscard]] static auto
    DesktopImeRectToWindowLogical(float inputPosX, float inputPosY, float inputLineHeight,
                                  float viewportPosX = 0.0F, float viewportPosY = 0.0F)
        -> LogicalRect;

    [[nodiscard]] bool WantCaptureMouse() const noexcept;
    [[nodiscard]] bool WantCaptureKeyboard() const noexcept;
    [[nodiscard]] bool WantTextInput() const noexcept;

  private:
    bool initialized_ = false;
    bool ownsPlatformState_ = false;
    bool useDesktopMouseCoordinates_ = false;
    bool textInputActive_ = false;
    // Window whose native text input this bridge last enabled; only meaningful while
    // textInputActive_ is true.
    platform::Window* textInputWindow_ = nullptr;
    detail::ImGuiPlatformBackendUserData fallbackPlatformState_{};
    struct SubmittedEvent {
        InputEvent source;
        std::optional<std::uint32_t> nativeFence;
        std::optional<std::uint32_t> nativeFirst;
    };
    std::deque<InputEvent> queuedEvents_;
    std::deque<SubmittedEvent> submittedEvents_;
    std::vector<InputEvent> processedEvents_;
    std::vector<platform::Event> heldInputs_;
};

} // namespace duct::imgui_backend
