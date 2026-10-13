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
    /// The editor camera owns the event; Workbench applies it to the view's navigation Input.
    Engine,
    /// Gameplay owns the event; Workbench forwards it to Application during HandleEvent.
    Game,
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
    std::size_t slot = 0;
};

struct ViewportInputDecision {
    ViewportInputRoute route = ViewportInputRoute::Editor;
    ViewportPointerMode desiredPointerMode = ViewportPointerMode::Absolute;
    /// True while navigation or gameplay owns the pointer, including the initiating event.
    bool captured = false;
    std::size_t slot = 0;
    std::optional<platform::WindowLocalLogicalPosition> contextMenuAt{};
};

/// Decides who owns viewport-adjacent input, and whether the pointer should be in relative mode.
///
/// Capture ownership is a state machine, not a per-event predicate. Pressing the navigation button
/// over the viewport image starts a gesture. That gesture captures subsequent input in its window
/// regardless of UI claims or pointer position. Every pressed control retains its
/// original Editor, camera or Game owner through the matching release, including after capture
/// changes.
///
/// While the context click is pending, the pointer stays absolute and captured motion remains with
/// the Editor inside the dead zone. Crossing it or using a navigation key or wheel starts
/// navigation and requests relative pointer mode. The router owns paired releases. Ordinary
/// keyboard input stays with the Editor until the backend receipt identifies native consumption and
/// Workbench routes it.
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

    /// Ends the active gesture while preserving outstanding control releases. Used
    /// when a pane disappears or a frame abort makes navigation invalid mid-gesture.
    void EndCapture() noexcept;
    void CaptureGameInput(platform::WindowId window, std::size_t slot) noexcept;
    [[nodiscard]] auto CaptureSlot() const noexcept -> std::size_t { return captureSlot_; }
    [[nodiscard]] auto IsGameCaptured() const noexcept -> bool { return gameCaptured_; }
    [[nodiscard]] auto GameOwnsEvent(const platform::Event& event) const noexcept -> bool;

    /// Clears the gesture and all outstanding control ownership. Used only when the event stream
    /// itself ends or is reset. Per-window lifecycle events release only that window in
    /// ObserveLifecycleEvent; process quit and shutdown release all ownership.
    void Reset() noexcept;

    [[nodiscard]] auto IsCaptured() const noexcept -> bool { return captureWindow_.IsValid(); }
    [[nodiscard]] auto CaptureWindow() const noexcept -> platform::WindowId {
        return captureWindow_;
    }
    [[nodiscard]] auto DesiredPointerMode() const noexcept -> ViewportPointerMode {
        return IsCaptured() && !contextPending_ ? ViewportPointerMode::Relative
                                                : ViewportPointerMode::Absolute;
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

        ViewportInputRoute route = ViewportInputRoute::Editor;
        auto operator==(const OwnedControl& other) const noexcept -> bool {
            return window == other.window && code == other.code && kind == other.kind;
        }
    };

    [[nodiscard]] static auto PressedControl(const platform::Event& event) noexcept
        -> std::optional<OwnedControl>;
    [[nodiscard]] static auto ReleasedControl(const platform::Event& event) noexcept
        -> std::optional<OwnedControl>;
    [[nodiscard]] auto ControlOwner(const platform::Event& event) const noexcept
        -> std::optional<ViewportInputRoute>;
    void RememberPress(const platform::Event& event, ViewportInputRoute route);
    [[nodiscard]] auto ReleaseControl(const platform::Event& event) noexcept
        -> std::optional<ViewportInputRoute>;

    platform::WindowId captureWindow_{};
    std::size_t captureSlot_ = 0;
    bool gameCaptured_ = false;
    std::optional<platform::WindowLocalLogicalPosition> contextPressPosition_{};
    float contextTravelX_ = 0.0F;
    float contextTravelY_ = 0.0F;
    bool contextPending_ = false;
    std::vector<OwnedControl> ownedControls_;
};

} // namespace duct::editor
