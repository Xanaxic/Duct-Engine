#pragma once

#include "display.h"
#include "engine/core/error/result.h"
#include "event.h"
#include "window_chrome.h"
#include "window_id.h"
#include "window_types.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace duct::platform {

class Window;
struct Event;

enum class VsyncMode : std::uint8_t {
    Off,
    On,
    Mailbox,
    Adaptive,
};

/// Product-level preference for SDL's Linux video backend selection.
/// Environment overrides remain authoritative for diagnostics and recovery.
enum class WindowSystemPreference : std::uint8_t {
    Automatic,
    PreferWayland,
};

enum class EventWaitOutcome : std::uint8_t {
    EventAvailable,
    TimedOut,
};

struct WindowDesc {
    const char* title = "Duct Engine";
    std::uint32_t width = 1280;
    std::uint32_t height = 720;
    VsyncMode vsync = VsyncMode::Mailbox;
    bool resizable = true;
    bool highDpi = true;
    WindowSurfaceIntent surfaceIntent = WindowSurfaceIntent::VulkanSurface;
    bool transparentFramebuffer = false;
    WindowChromeMode chromeMode = WindowChromeMode::NativeDecorated;
    WindowSizeConstraints sizeConstraints{};
    WindowInitialVisibility initialVisibility = WindowInitialVisibility::Visible;
    WindowTaskbarMode taskbarMode = WindowTaskbarMode::Normal;
    WindowPointerInputMode pointerInputMode = WindowPointerInputMode::Normal;
    std::optional<WindowId> parent = std::nullopt;
    std::optional<WindowLogicalPosition> initialPosition = std::nullopt;
    bool focusable = true;
    bool alwaysOnTop = false;
};

struct InitDesc {
    const char* appName = "Duct Engine";
    bool enableGamepad = false;
    WindowSystemPreference windowSystemPreference = WindowSystemPreference::Automatic;
    PointerRoutingPolicy pointerRouting = PointerRoutingPolicy::SingleWindowDefault;
    // Fixed per-Poll event budget. Coalescing absorbs redundant window/pointer bursts; events that
    // cannot be safely merged fail explicitly when this budget is exhausted.
    std::size_t eventQueueCapacity = EventQueue::kDefaultCapacity;
};

class Platform {
  public:
    static auto Create(const InitDesc& desc) -> Result<Platform>;

    Platform() noexcept;
    Platform(Platform&& other) noexcept;
    auto operator=(Platform&& other) noexcept -> Platform&;
    ~Platform();

    Platform(const Platform&) = delete;
    auto operator=(const Platform&) -> Platform& = delete;

    auto CreateWindow(const WindowDesc& desc) -> Result<Window>;
    [[nodiscard]] auto SetClipboardText(std::string_view text) -> Result<void>;

    // Poll the OS event queue and convert all pending events.
    // Returns Err if any event converter failure occurs (e.g. a display-scale event whose scale
    // query returned 0.0, or a text payload that cannot fit in any TextInputData buffer).
    // Event queue overflow during conversion is also returned as Err.
    // On success, GetEvents() returns the converted events for this frame.
    [[nodiscard]] auto PollEvents() -> Result<void>;

    // Waits for at most timeout without removing the pending event. PollEvents remains the only
    // event consumer and converter. Only bounded, non-negative timeouts are accepted.
    [[nodiscard]] auto WaitForEvents(std::chrono::milliseconds timeout) -> Result<EventWaitOutcome>;

    bool ShouldQuit() const noexcept;

    // Returns the events accumulated during the last PollEvents() call.
    [[nodiscard]] const std::vector<Event>& GetEvents() const noexcept;

    // Returns a newly owned snapshot on every call. Call again after display topology events;
    // no SDL-owned pointer escapes this boundary.
    [[nodiscard]] auto GetDisplays() const -> Result<std::vector<DisplaySnapshot>>;

    // Returns the truthful capability surface for the active SDL video backend.
    [[nodiscard]] auto GetMultiWindowCapabilities() const -> Result<MultiWindowCapabilities>;

    // Returns the immutable creation-time policy so later adapters can fail closed before they
    // advertise cross-window input support.
    [[nodiscard]] auto GetPointerRoutingPolicy() const -> Result<PointerRoutingPolicy>;

    // Pointer queries use virtual-desktop logical coordinates and typed live-window identity.
    // Unsupported backend capabilities and invalid ownership state are explicit errors.
    [[nodiscard]] auto GetGlobalPointerPosition() const -> Result<DesktopLogicalPosition>;
    [[nodiscard]] auto GetPointerFocusWindowId() const -> Result<std::optional<WindowId>>;

    // Process-global capture is permitted only for CrossWindowDrag, while the target is both the
    // current physical pointer window and SDL mouse-focus owner, during an actual button-down/drag
    // interval. std::nullopt releases capture. Loss of either window fact before native capture is
    // a non-fatal DeferredFocusChanged outcome so callers can retry from a fresh snapshot.
    [[nodiscard]] auto SetPointerCapture(std::optional<WindowId> windowId)
        -> Result<PointerCaptureUpdateOutcome>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    explicit Platform(std::unique_ptr<Impl> impl);
};

[[nodiscard]] const char* BackendName() noexcept;

} // namespace duct::platform
