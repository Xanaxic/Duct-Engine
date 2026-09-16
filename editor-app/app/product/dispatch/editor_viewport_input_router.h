#pragma once

#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/window_id.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace duct::editor {

/// Which owner an event belongs to once the router has judged it.
enum class ViewportInputRoute : std::uint8_t {
    /// The editor owns the event. Mouse events are consumed; keyboard events continue through the
    /// editor shortcut and UI arbitration path.
    Editor,
    /// The engine owns the event; the workbench passes it through to platform::Input.
    Engine,
};

/// Pointer mode the router wants the platform to be in right now.
enum class ViewportPointerMode : std::uint8_t {
    Absolute,
    Relative,
};

/// Everything the router is allowed to know about one event. Collected by the caller so the router
/// itself stays a pure state machine with no access to UI or platform state.
struct ViewportInputFacts {
    /// Result of ResolveSceneViewportEventTarget for this event, or None when no viewport
    /// pane is currently presented.
    SceneViewportEventTarget target = SceneViewportEventTarget::None;
};

struct ViewportInputDecision {
    ViewportInputRoute route = ViewportInputRoute::Editor;
    ViewportPointerMode desiredPointerMode = ViewportPointerMode::Absolute;
    /// True while a navigation gesture owns the pointer, including the event that started it.
    bool captured = false;
};

/// Resolves whether a primary-button press transfers keyboard ownership to the viewport.
/// Pointer routing is authoritative: presses owned by UI or outside the image clear ownership.
[[nodiscard]] auto ResolveViewportKeyboardOwnership(const platform::Event& event,
                                                    const ViewportInputFacts& facts,
                                                    const ViewportInputDecision& decision) noexcept
    -> std::optional<bool>;

/// Decides who owns viewport-adjacent input, and whether the pointer should be in relative mode.
///
/// Capture ownership is a state machine, not a per-event predicate. Pressing the navigation button
/// over the viewport image starts a gesture. That gesture owns subsequent mouse and keyboard input
/// in its window regardless of UI claims or pointer position. A control pressed while the engine
/// owns it keeps that owner through its matching release, even when the navigation button was
/// released first.
///
/// Capture precedence, strongest first: the active navigation gesture, then the frame-resolved UI
/// keyboard/text claim (ImGui capture state as of the last NewFrame), then the editor shortcut and
/// UI arbitration path. The router owns only the first layer; it does not duplicate the other two.
///
/// The router only reports the pointer mode it wants; applying it is the caller's single,
/// idempotent side effect.
class ViewportInputRouter final {
  public:
    /// Feeds the router the lifecycle events that can invalidate a gesture without a button
    /// release: process quit, the captured window closing or being minimized, and that window
    /// losing focus.
    void ObserveLifecycleEvent(const platform::Event& event) noexcept;

    /// Judges one mouse or keyboard event. Other event types are rejected as a programming error
    /// rather than silently routed, since they carry no ownership meaning.
    [[nodiscard]] auto Observe(const platform::Event& event, const ViewportInputFacts& facts)
        -> Result<ViewportInputDecision>;

    /// Ends the active gesture while preserving outstanding engine-owned control releases. Used
    /// when a pane disappears or a frame abort makes navigation invalid mid-gesture.
    void EndCapture() noexcept;

    /// Clears the gesture and all outstanding control ownership. Used only when the event stream
    /// itself ends or is reset, such as focus loss, window close or minimize, process quit, or
    /// shutdown.
    void Reset() noexcept;

    [[nodiscard]] auto IsCaptured() const noexcept -> bool { return captureWindow_.IsValid(); }
    [[nodiscard]] auto CaptureWindow() const noexcept -> platform::WindowId {
        return captureWindow_;
    }
    [[nodiscard]] auto DesiredPointerMode() const noexcept -> ViewportPointerMode {
        return IsCaptured() ? ViewportPointerMode::Relative : ViewportPointerMode::Absolute;
    }

    /// Resolves the UI keyboard claim against the active navigation gesture. The gesture is the
    /// stronger owner, so a stale text-field claim cannot suppress viewport actions mid-flight.
    [[nodiscard]] auto ShouldSuppressViewportActions(bool uiWantsKeyboard) const noexcept -> bool;

  private:
    enum class OwnedControlKind : std::uint8_t {
        Key,
        MouseButton,
    };

    struct OwnedControl {
        platform::WindowId window{};
        std::int32_t code = 0;
        OwnedControlKind kind = OwnedControlKind::Key;

        auto operator==(const OwnedControl&) const noexcept -> bool = default;
    };

    [[nodiscard]] static auto PressedControl(const platform::Event& event) noexcept
        -> std::optional<OwnedControl>;
    [[nodiscard]] static auto ReleasedControl(const platform::Event& event) noexcept
        -> std::optional<OwnedControl>;
    void RememberEngineOwnedPress(const platform::Event& event);
    [[nodiscard]] auto ReleaseEngineOwnedControl(const platform::Event& event) noexcept -> bool;
    [[nodiscard]] auto OwnsControlsFor(platform::WindowId window) const noexcept -> bool;

    platform::WindowId captureWindow_{};
    std::vector<OwnedControl> engineOwnedControls_;
};

} // namespace duct::editor
