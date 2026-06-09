// engine/application/event_routing.cpp

#include "event_routing.h"

#include "engine/platform/input.h"

namespace duct::app {

auto RouteEventDecision(const platform::Event& event, IRenderPath* renderPath,
                        EngineContext& ctx) -> EventRouteDecision {
    EventRouteDecision d;

    // Determine whether this is an unconsumable system event.
    const bool isSystemEvent =
        event.type == platform::EventType::Quit ||
        event.type == platform::EventType::WindowClose ||
        event.type == platform::EventType::WindowFramebufferResize;

    // Give the render path a chance to consume input events BEFORE they reach
    // the global Input system.  System events are never consumed.
    if (!isSystemEvent && renderPath) {
        auto routeResult = renderPath->HandleEvent(ctx, event);
        if (routeResult.IsErr()) {
            // Error → treat as PassThrough; do not silently drop the event.
            d.handleEventErrored = true;
        } else if (routeResult.Unwrap() == EventRouteResult::Consumed) {
            d.consumed = true;
        }
    }

    d.applyToInput = !d.consumed;

    if (event.type == platform::EventType::Quit ||
        event.type == platform::EventType::WindowClose) {
        d.requestQuit = true;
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
