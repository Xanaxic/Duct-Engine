#include "editor-app/app/product/dispatch/editor_viewport_input_router.h"

#include "engine/core/error/error_code.h"

#include <algorithm>

namespace duct::editor {

namespace {

constexpr auto kNavigationButtonValue =
    static_cast<std::uint8_t>(EditorViewportInputRouter::kNavigationButton);

[[nodiscard]] auto IsMouseEvent(platform::EventType type) noexcept -> bool {
    switch (type) {
    case platform::EventType::MouseMove:
    case platform::EventType::MouseButtonDown:
    case platform::EventType::MouseButtonUp:
    case platform::EventType::MouseWheel:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] auto IsKeyboardEvent(platform::EventType type) noexcept -> bool {
    switch (type) {
    case platform::EventType::KeyDown:
    case platform::EventType::KeyUp:
    case platform::EventType::TextInput:
        return true;
    default:
        return false;
    }
}

} // namespace

auto ResolveViewportKeyboardOwnership(const platform::Event& event,
                                      const EditorViewportInputFacts& facts,
                                      const EditorViewportInputDecision& decision) noexcept
    -> std::optional<bool> {
    if (event.type != platform::EventType::MouseButtonDown ||
        event.data.mouseButton.button != static_cast<std::uint8_t>(platform::MouseButton::Left)) {
        return std::nullopt;
    }
    return facts.target == EditorSceneViewportEventTarget::Pointer &&
           decision.route == EditorViewportInputRoute::Engine;
}

auto EditorViewportInputRouter::PressedControl(const platform::Event& event) noexcept
    -> std::optional<OwnedControl> {
    if (event.type == platform::EventType::KeyDown) {
        return OwnedControl{
            .window = event.windowId, .code = event.data.key.key, .kind = OwnedControlKind::Key};
    }
    if (event.type == platform::EventType::MouseButtonDown) {
        return OwnedControl{.window = event.windowId,
                            .code = event.data.mouseButton.button,
                            .kind = OwnedControlKind::MouseButton};
    }
    return std::nullopt;
}

auto EditorViewportInputRouter::ReleasedControl(const platform::Event& event) noexcept
    -> std::optional<OwnedControl> {
    if (event.type == platform::EventType::KeyUp) {
        return OwnedControl{
            .window = event.windowId, .code = event.data.key.key, .kind = OwnedControlKind::Key};
    }
    if (event.type == platform::EventType::MouseButtonUp) {
        return OwnedControl{.window = event.windowId,
                            .code = event.data.mouseButton.button,
                            .kind = OwnedControlKind::MouseButton};
    }
    return std::nullopt;
}

void EditorViewportInputRouter::RememberEngineOwnedPress(const platform::Event& event) {
    const auto control = PressedControl(event);
    if (!control.has_value() || std::find(engineOwnedControls_.begin(), engineOwnedControls_.end(),
                                          *control) != engineOwnedControls_.end()) {
        return;
    }
    engineOwnedControls_.push_back(*control);
}

auto EditorViewportInputRouter::ReleaseEngineOwnedControl(const platform::Event& event) noexcept
    -> bool {
    const auto control = ReleasedControl(event);
    if (!control.has_value()) {
        return false;
    }
    const auto owned =
        std::find(engineOwnedControls_.begin(), engineOwnedControls_.end(), *control);
    if (owned == engineOwnedControls_.end()) {
        return false;
    }
    engineOwnedControls_.erase(owned);
    return true;
}

auto EditorViewportInputRouter::OwnsControlsFor(platform::WindowId window) const noexcept -> bool {
    return std::any_of(engineOwnedControls_.begin(), engineOwnedControls_.end(),
                       [window](const OwnedControl& control) { return control.window == window; });
}

void EditorViewportInputRouter::EndCapture() noexcept {
    captureWindow_ = {};
}

void EditorViewportInputRouter::Reset() noexcept {
    EndCapture();
    engineOwnedControls_.clear();
}

auto EditorViewportInputRouter::ShouldSuppressViewportActions(bool uiWantsKeyboard) const noexcept
    -> bool {
    return uiWantsKeyboard && !IsCaptured();
}

void EditorViewportInputRouter::ObserveLifecycleEvent(const platform::Event& event) noexcept {
    const bool routingWindow = event.windowId == captureWindow_ || OwnsControlsFor(event.windowId);
    if (event.type == platform::EventType::Quit ||
        (event.type == platform::EventType::WindowClose && routingWindow) ||
        (event.type == platform::EventType::WindowFocus && routingWindow &&
         !event.data.windowFocus.gained)) {
        // Application resets platform::Input on focus loss, while close and quit end the event
        // stream. No pending release remains meaningful in any of those transitions.
        Reset();
    }
}

auto EditorViewportInputRouter::Observe(const platform::Event& event,
                                        const EditorViewportInputFacts& facts)
    -> Result<EditorViewportInputDecision> {
    if (!IsMouseEvent(event.type) && !IsKeyboardEvent(event.type)) {
        return Result<EditorViewportInputDecision>::Err(
            ErrorCode::InvalidData, "Viewport input router only judges mouse and keyboard events",
            ErrorSubsystem::Editor);
    }

    const bool engineOwnedRelease = ReleaseEngineOwnedControl(event);
    if (engineOwnedRelease) {
        if (event.type == platform::EventType::MouseButtonUp &&
            event.data.mouseButton.button == kNavigationButtonValue && IsCaptured() &&
            event.windowId == captureWindow_) {
            EndCapture();
        }
        return Result<EditorViewportInputDecision>::Ok({.route = EditorViewportInputRoute::Engine,
                                                        .desiredPointerMode = DesiredPointerMode(),
                                                        .captured = IsCaptured()});
    }

    if (IsCaptured() && event.windowId != captureWindow_) {
        // A gesture confines the pointer to its own window, so input reported against a different
        // window is not part of it and must follow the normal UI rules.
        return Result<EditorViewportInputDecision>::Ok({.route = EditorViewportInputRoute::Editor,
                                                        .desiredPointerMode = DesiredPointerMode(),
                                                        .captured = true});
    }

    if (event.type == platform::EventType::MouseButtonDown &&
        event.data.mouseButton.button == kNavigationButtonValue &&
        facts.target == EditorSceneViewportEventTarget::Pointer) {
        if (!event.windowId.IsValid()) {
            return Result<EditorViewportInputDecision>::Err(
                ErrorCode::InvalidData,
                "Viewport navigation cannot start from an event without a window identity",
                ErrorSubsystem::Editor);
        }
        captureWindow_ = event.windowId;
    }

    const bool capturedNow = IsCaptured();
    EditorViewportInputRoute route = EditorViewportInputRoute::Editor;
    if (capturedNow) {
        // Everything belongs to the gesture while it is running, including keyboard: the WASDQE
        // fly chords are gated on the navigation button being held.
        route = EditorViewportInputRoute::Engine;
    } else if (IsMouseEvent(event.type)) {
        // The native backend receives every event before this router. Its WantCaptureMouse flag
        // includes a hovered pane window even when no control is targeted, so it cannot represent
        // product ownership inside the viewport. Exact viewport geometry is authoritative here;
        // pane chrome resolves its own actions later in the product arbitration pass.
        route = facts.target == EditorSceneViewportEventTarget::Pointer
                    ? EditorViewportInputRoute::Engine
                    : EditorViewportInputRoute::Editor;
    } else {
        // Outside a navigation gesture, keyboard events stay on the editor shortcut/UI path. That
        // path may still pass unhandled input to platform::Input, but only it can adjudicate global
        // editor shortcuts and text capture correctly.
        route = EditorViewportInputRoute::Editor;
    }

    if (route == EditorViewportInputRoute::Engine) {
        RememberEngineOwnedPress(event);
    }

    return Result<EditorViewportInputDecision>::Ok(
        {.route = route, .desiredPointerMode = DesiredPointerMode(), .captured = capturedNow});
}

} // namespace duct::editor
