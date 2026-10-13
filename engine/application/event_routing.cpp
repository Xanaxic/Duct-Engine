// engine/application/event_routing.cpp

#include "event_routing.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/platform/input.h"

#include <utility>

namespace duct::app {

auto RouteEventDecision(const platform::Event& event, IRenderPath* renderPath, EngineContext& ctx)
    -> EventRouteDecision {
    EventRouteDecision d;
    bool inputOnly = false;

    // Determine whether this is an unconsumable system event.
    const bool isCloseEvent =
        event.type == platform::EventType::Quit || event.type == platform::EventType::WindowClose;
    const bool isResizeSystemEvent =
        event.type == platform::EventType::WindowFramebufferResize ||
        event.type == platform::EventType::WindowInteractiveResizeBegin ||
        event.type == platform::EventType::WindowInteractiveResizeEnd;
    const bool isSystemEvent = isCloseEvent || isResizeSystemEvent;
    const bool notifyRenderPath = !isSystemEvent ||
                                  event.type == platform::EventType::WindowInteractiveResizeBegin ||
                                  event.type == platform::EventType::WindowInteractiveResizeEnd;

    // Give the render path a chance to consume input events BEFORE they reach
    // the global Input system.  System events are never consumed.
    if (notifyRenderPath && renderPath) {
        auto routeResult = renderPath->HandleEvent(ctx, event);
        if (routeResult.IsErr()) {
            // Error → treat as PassThrough; do not silently drop the event.
            d.handleEventErrored = true;
            d.handleEventError = FormatError(routeResult.GetError());
        } else if (!isSystemEvent) {
            inputOnly = routeResult.Unwrap() == EventDisposition::InputOnly;
            d.consumed = routeResult.Unwrap() == EventDisposition::Consumed;
        }
    }

    d.applyToInput = !isSystemEvent && !d.consumed;
    if (!d.applyToInput && !isSystemEvent && ctx.input != nullptr &&
        event.type == platform::EventType::KeyUp) {
        const auto key = static_cast<platform::KeyCode>(event.data.key.key);
        d.applyToInput = ctx.input->IsKeyDown(key);
    }

    const bool isCloseRequest = isCloseEvent;
    if (isCloseRequest) {
        if (renderPath != nullptr) {
            d.closeRequested = true;
            const auto origin = event.type == platform::EventType::Quit
                                    ? CloseRequestOrigin::OperatingSystemShutdown
                                    : CloseRequestOrigin::UserWindowClose;
            auto closeDecision = renderPath->OnCloseRequested(ctx, origin);
            if (closeDecision.IsErr()) {
                d.closeRequestErrored = true;
                d.requestQuit = true;
            } else if (closeDecision.Unwrap() == CloseDecision::Defer) {
                d.closeDeferred = true;
            } else {
                d.requestQuit = true;
            }
        } else {
            d.requestQuit = true;
        }
    }

    // Escape key requests shutdown (default runtime behaviour).
    // A render path may have already consumed this event above.
    if (!d.consumed && !inputOnly && event.type == platform::EventType::KeyDown) {
        auto keyCode = static_cast<platform::KeyCode>(event.data.key.key);
        if (keyCode == platform::KeyCode::Escape) {
            d.requestQuit = true;
        }
    }

    d.releasePrimaryInputForFocusLoss =
        event.type == platform::EventType::WindowFocus && !event.data.windowFocus.gained;

    return d;
}

auto RouteApplicationEventDecision(const platform::Event& event, IRenderPath* renderPath,
                                   ISupplementalPresentationPath* supplementalPresentation,
                                   EngineContext& ctx) -> Result<EventRouteDecision> {
    if (event.type == platform::EventType::Quit) {
        return Result<EventRouteDecision>::Ok(RouteEventDecision(event, renderPath, ctx));
    }
    if (!ctx.primaryWindowId.IsValid()) {
        return Result<EventRouteDecision>::Err(
            ErrorCode::InvalidState,
            "Strict application event routing requires a valid primary WindowId",
            ErrorSubsystem::Application);
    }
    if (!event.windowId.IsValid()) {
        return Result<EventRouteDecision>::Err(
            ErrorCode::InvalidData, "Window-targeted platform event has no valid WindowId",
            ErrorSubsystem::Application);
    }
    if (event.windowId == ctx.primaryWindowId) {
        return Result<EventRouteDecision>::Ok(RouteEventDecision(event, renderPath, ctx));
    }
    if (supplementalPresentation == nullptr ||
        !supplementalPresentation->OwnsSupplementalWindow(event.windowId)) {
        return Result<EventRouteDecision>::Err(
            ErrorCode::InvalidState,
            "Non-primary platform event was not claimed by the supplemental window owner",
            ErrorSubsystem::Application);
    }
    if (renderPath == nullptr) {
        return Result<EventRouteDecision>::Err(
            ErrorCode::InvalidState,
            "Supplemental window ownership requires its render path event handler",
            ErrorSubsystem::Application);
    }

    auto handled = renderPath->HandleEvent(ctx, event);
    if (handled.IsErr()) {
        return Result<EventRouteDecision>::Err(std::move(handled).TakeError().WithContext(
            "Supplemental window event handling failed closed"));
    }

    EventRouteDecision decision;
    decision.consumed = handled.Unwrap() == EventDisposition::Consumed;
    decision.routedToSupplementalOwner = true;
    // Lifecycle events stay with the supplemental owner, even if it returns InputOnly. Gameplay
    // may admit only key/mouse input; local pointer coordinates still belong to this window.
    if (handled.Unwrap() == EventDisposition::InputOnly) {
        switch (event.type) {
        case platform::EventType::KeyDown:
        case platform::EventType::KeyUp:
        case platform::EventType::MouseButtonDown:
        case platform::EventType::MouseButtonUp:
        case platform::EventType::MouseMove:
        case platform::EventType::MouseWheel:
            decision.applyToInput = true;
            break;
        default:
            break;
        }
    }
    return Result<EventRouteDecision>::Ok(std::move(decision));
}

} // namespace duct::app
