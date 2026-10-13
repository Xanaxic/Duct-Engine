#include "editor-app/app/product/dispatch/editor_viewport_input_router.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"

#include <algorithm>

namespace duct::editor {

namespace {

constexpr auto kNavigationButtonValue =
    static_cast<std::uint8_t>(editor_framework::kViewportNavigationButton);
// Logical pixels, matching the Dock drag threshold and ImGui's default drag threshold.
constexpr float kContextClickMaxTravel = 6.0F;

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

auto ViewportInputRouter::PressedControl(const platform::Event& event) noexcept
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

auto ViewportInputRouter::ReleasedControl(const platform::Event& event) noexcept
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

void ViewportInputRouter::RememberPress(const platform::Event& event, ViewportInputRoute route) {
    auto control = PressedControl(event);
    if (!control.has_value() ||
        std::find(ownedControls_.begin(), ownedControls_.end(), *control) != ownedControls_.end()) {
        return;
    }
    control->route = route;
    ownedControls_.push_back(*control);
}

auto ViewportInputRouter::ReleaseControl(const platform::Event& event) noexcept
    -> std::optional<ViewportInputRoute> {
    const auto control = ReleasedControl(event);
    if (!control.has_value()) {
        return std::nullopt;
    }
    const auto owned = std::find(ownedControls_.begin(), ownedControls_.end(), *control);
    if (owned == ownedControls_.end()) {
        return std::nullopt;
    }
    const auto route = owned->route;
    ownedControls_.erase(owned);
    return route;
}

void ViewportInputRouter::EndCapture() noexcept {
    captureWindow_ = {};
    gameCaptured_ = false;
    contextPressPosition_.reset();
    contextTravelX_ = contextTravelY_ = 0.0F;
    contextPending_ = false;
}

void ViewportInputRouter::CaptureGameInput(platform::WindowId window, std::size_t slot) noexcept {
    EndCapture();
    captureWindow_ = window;
    captureSlot_ = slot;
    gameCaptured_ = true;
}

auto ViewportInputRouter::GameOwnsEvent(const platform::Event& event) const noexcept -> bool {
    if (gameCaptured_ && event.windowId == captureWindow_) {
        return true;
    }
    const auto control = ReleasedControl(event);
    if (!control) {
        return false;
    }
    const auto owned = std::ranges::find(ownedControls_, *control);
    return owned != ownedControls_.end() && owned->route == ViewportInputRoute::Game;
}

void ViewportInputRouter::Reset() noexcept {
    EndCapture();
    ownedControls_.clear();
}

auto ViewportInputRouter::ShouldSuppressViewportActions(bool uiWantsKeyboard) const noexcept
    -> bool {
    return uiWantsKeyboard && !IsCaptured();
}

void ViewportInputRouter::ObserveLifecycleEvent(const platform::Event& event) noexcept {
    if (event.type == platform::EventType::Quit) {
        Reset();
    } else if (event.type == platform::EventType::WindowClose ||
               event.type == platform::EventType::WindowMinimized ||
               (event.type == platform::EventType::WindowFocus && !event.data.windowFocus.gained)) {
        if (event.windowId == captureWindow_)
            EndCapture();
        std::erase_if(ownedControls_,
                      [&](const auto& control) { return control.window == event.windowId; });
    }
}

auto ViewportInputRouter::Observe(const platform::Event& event, const ViewportInputFacts& facts)
    -> Result<ViewportInputDecision> {
    if (!IsMouseEvent(event.type) && !IsKeyboardEvent(event.type)) {
        return Result<ViewportInputDecision>::Err(
            ErrorCode::InvalidData, "Viewport input router only judges mouse and keyboard events",
            ErrorSubsystem::Editor);
    }

    const auto releaseRoute = ReleaseControl(event);
    std::optional<ViewportInputRoute> repeatRoute;
    if (!releaseRoute && event.type == platform::EventType::KeyDown) {
        const auto held = std::ranges::find(ownedControls_, *PressedControl(event));
        if (held != ownedControls_.end())
            repeatRoute = held->route;
    }

    if (!releaseRoute && !repeatRoute && IsCaptured() && event.windowId != captureWindow_) {
        RememberPress(event, ViewportInputRoute::Editor);
        // A gesture confines the pointer to its own window, so input reported against a different
        // window is not part of it and must follow the normal UI rules.
        return Result<ViewportInputDecision>::Ok({.route = ViewportInputRoute::Editor,
                                                  .desiredPointerMode = DesiredPointerMode(),
                                                  .captured = true,
                                                  .slot = captureSlot_});
    }

    if (!gameCaptured_ && !releaseRoute && !repeatRoute &&
        event.type == platform::EventType::MouseButtonDown &&
        event.data.mouseButton.button == kNavigationButtonValue &&
        facts.target == SceneViewportEventTarget::Pointer) {
        if (!event.windowId.IsValid()) {
            return Result<ViewportInputDecision>::Err(
                ErrorCode::InvalidData,
                "Viewport navigation cannot start from an event without a window identity",
                ErrorSubsystem::Editor);
        }
        captureWindow_ = event.windowId;
        captureSlot_ = facts.slot;
        contextPressPosition_ = event.data.mouseButton.position.hasLocal
                                    ? std::optional{event.data.mouseButton.position.local}
                                    : std::nullopt;
        contextTravelX_ = contextTravelY_ = 0.0F;
        contextPending_ = true;
    }

    const bool capturedNow = IsCaptured();
    const auto slot = capturedNow ? captureSlot_ : facts.slot;
    ViewportInputRoute route = ViewportInputRoute::Editor;
    if (releaseRoute || repeatRoute) {
        route = releaseRoute ? *releaseRoute : *repeatRoute;
    } else if (capturedNow) {
        // Everything belongs to the gesture while it is running, including keyboard: the WASDQE
        // fly chords are gated on the navigation button being held.
        route = gameCaptured_ ? ViewportInputRoute::Game : ViewportInputRoute::Engine;
    } else if (IsMouseEvent(event.type)) {
        // Native WantCaptureMouse includes the whole hovered host window. That flag
        // cannot represent product ownership inside the viewport. Exact geometry is authoritative;
        // pane chrome resolves its own actions later in the product arbitration pass.
        route = facts.target == SceneViewportEventTarget::Pointer ? ViewportInputRoute::Engine
                                                                  : ViewportInputRoute::Editor;
    } else {
        // Outside a navigation gesture, keyboard events stay on the editor shortcut/UI path. That
        // path reserves them until native controls have reported their actual consumption.
        route = ViewportInputRoute::Editor;
    }

    RememberPress(event, route);
    if (capturedNow && event.windowId == captureWindow_ && contextPending_) {
        if (event.type == platform::EventType::MouseMove) {
            contextTravelX_ += event.data.mouseMove.dx;
            contextTravelY_ += event.data.mouseMove.dy;
        }
        const bool navigationKey =
            route == ViewportInputRoute::Engine && (event.type == platform::EventType::KeyDown ||
                                                    event.type == platform::EventType::KeyUp);
        if (contextTravelX_ * contextTravelX_ + contextTravelY_ * contextTravelY_ >
                kContextClickMaxTravel * kContextClickMaxTravel ||
            navigationKey || event.type == platform::EventType::MouseWheel)
            contextPending_ = false;
        else if (event.type == platform::EventType::MouseMove)
            route = ViewportInputRoute::Editor;
    }

    std::optional<platform::WindowLocalLogicalPosition> contextMenuAt;
    if (!gameCaptured_ && releaseRoute && event.type == platform::EventType::MouseButtonUp &&
        event.data.mouseButton.button == kNavigationButtonValue && capturedNow &&
        event.windowId == captureWindow_) {
        if (contextPending_)
            contextMenuAt = contextPressPosition_;
        EndCapture();
    }
    return Result<ViewportInputDecision>::Ok({.route = route,
                                              .desiredPointerMode = DesiredPointerMode(),
                                              .captured = IsCaptured(),
                                              .slot = slot,
                                              .contextMenuAt = contextMenuAt});
}

} // namespace duct::editor
