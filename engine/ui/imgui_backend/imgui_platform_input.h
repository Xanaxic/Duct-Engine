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
//       * framebuffer (pixel) size    -> used with logical to derive
//       * io.DisplayFramebufferScale  = framebuffer / logical
//   - Drive IME: when ImGui requests a text-input position, convert the
//     ImGui (framebuffer-pixel) caret rect back into logical window
//     coordinates and call Window::SetTextInputArea; toggle
//     Window::SetTextInputEnabled to match io.WantTextInput.
//   - Expose WantCaptureMouse()/WantCaptureKeyboard() for input routing.
//
// SDL keycodes/mods arrive as raw integer values in KeyData (the platform layer
// does not define its own keycode enum), so the SDL constant values needed for
// the ImGuiKey mapping are inlined here as named constants with their origin
// documented.  The backend must not include SDL headers.

#include "engine/core/error/result.h"
#include "engine/platform/event.h"

#include <cstdint>
#include <optional>

struct ImGuiContext;

namespace duct::platform {
enum class CursorShape : std::uint8_t;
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
    [[nodiscard]] auto Initialize(ImGuiContext* context) -> Result<void>;

    // Release the per-context IME state and detach from the context.  Must be
    // called while the ImGui context is still alive (before it is destroyed).
    void Shutdown() noexcept;

    // Push a single platform event into ImGui IO.  Unhandled event types are
    // ignored (returns Ok).  Returns Err only on a genuine contract violation.
    [[nodiscard]] auto ProcessEvent(const platform::Event& event) -> Result<void>;

    // Update per-frame display metrics from the window and advance the frame
    // delta clock.  `deltaSeconds` must be > 0.  Queries logical + framebuffer
    // size and display scale from the window; a failed scale query is a hard
    // error (never silently treated as 1.0).
    [[nodiscard]] auto NewFrame(platform::Window& window, float deltaSeconds) -> Result<void>;

    // Reconcile IME state with ImGui: enable/disable text input on the window to
    // match io.WantTextInput, and forward the requested caret rectangle.
    // Converts ImGui framebuffer-pixel coordinates to logical window coordinates
    // using the most recent framebuffer/logical scale before calling
    // Window::SetTextInputArea.
    [[nodiscard]] auto UpdateImeState(platform::Window& window) -> Result<void>;

    struct PlatformCursorRequest {
        bool visible = true;
        std::optional<platform::CursorShape> shape;
    };
    using OptionalPlatformCursorRequest = std::optional<PlatformCursorRequest>;

    [[nodiscard]] static auto BuildCursorRequest(int imguiMouseCursor, bool mouseDrawCursor,
                                                 bool noMouseCursorChange)
        -> Result<OptionalPlatformCursorRequest>;

    // Reconcile ImGui's frame-final mouse cursor request with the platform OS
    // cursor.  Must be called from ImGuiBackend::EndFrame after UI submission
    // and before ImGui::Render(); NewFrame intentionally does not read cursor.
    [[nodiscard]] auto UpdateMouseCursor(platform::Window& window) -> Result<void>;

    // Convenience: convert an ImGui framebuffer-space rect to logical coords.
    // Exposed for testing the high-DPI conversion in isolation.
    struct LogicalRect {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::int32_t w = 0;
        std::int32_t h = 0;
    };
    [[nodiscard]] static auto FramebufferRectToLogical(float fbX, float fbY, float fbW, float fbH,
                                                       float framebufferToLogicalScaleX,
                                                       float framebufferToLogicalScaleY)
        -> LogicalRect;

    [[nodiscard]] bool WantCaptureMouse() const noexcept;
    [[nodiscard]] bool WantCaptureKeyboard() const noexcept;

  private:
    bool initialized_ = false;
    bool textInputActive_ = false;
    // framebuffer/logical scale captured in the last NewFrame, used to map ImGui
    // pixel-space IME coordinates back to logical window coordinates.
    float framebufferToLogicalX_ = 1.0f;
    float framebufferToLogicalY_ = 1.0f;
};

} // namespace duct::imgui_backend
