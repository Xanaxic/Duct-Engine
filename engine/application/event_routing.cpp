// engine/application/event_routing.cpp

#include "event_routing.h"

#include "engine/platform/input.h"

namespace duct::app {

auto RouteEventDecision(const platform::Event& event, IRenderPath* renderPath, EngineContext& ctx)
    -> EventRouteDecision {
    EventRouteDecision d;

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
        } else if (!isSystemEvent && routeResult.Unwrap() == EventRouteResult::Consumed) {
            d.consumed = true;
        }
    }

    d.applyToInput = !isSystemEvent && !d.consumed;

    const bool isCloseRequest = isCloseEvent;
    if (isCloseRequest) {
        if (renderPath != nullptr) {
            d.closeRequested = true;
            auto closeDecision = renderPath->OnCloseRequested(ctx);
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
    if (!d.consumed && event.type == platform::EventType::KeyDown) {
        auto keyCode = static_cast<platform::KeyCode>(event.data.key.key);
        if (keyCode == platform::KeyCode::Escape) {
            d.requestQuit = true;
        }
    }

    return d;
}

} // namespace duct::app
