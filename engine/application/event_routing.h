#pragma once

// engine/application/event_routing.h
//
// Pure decision function for per-event routing in the game loop.
//
// This header is intentionally NOT under engine/application/internal/ so that
// unit tests can include it without violating the "internal headers are
// owner-only" boundary rule.
//
// Production code (game_loop.cpp) calls RouteEventDecision to perform the
// consumed / applyToInput / requestQuit decisions. Unit tests call the same
// function to exercise the real decision logic instead of a hand-copied
// duplicate.

#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "engine/application/supplemental_presentation_path.h"
#include "engine/platform/event.h"

#include <string>

namespace duct::app {

/// Output of the per-event routing decision.
struct EventRouteDecision {
    /// Whether the render path consumed the event.
    /// True only when HandleEvent returned Consumed for a non-system event.
    bool consumed = false;

    /// Whether the event should be passed to Input::ApplyEvent.
    /// System events never apply. A consumed KeyUp still applies when Input already
    /// holds that key, so a later UI capture cannot stick a matching release.
    bool applyToInput = false;

    /// Whether a close-like system event asked the render path for permission
    /// to quit.
    bool closeRequested = false;

    /// True when the render path deferred a close-like system event.
    bool closeDeferred = false;

    /// True when OnCloseRequested returned Err. The route fails open to
    /// requestQuit so users are not trapped in a broken close guard.
    bool closeRequestErrored = false;

    /// Whether the game loop should set shouldQuit.
    /// True for close events that proceed, and for an unconsumed Escape KeyDown.
    bool requestQuit = false;

    /// True when HandleEvent returned Err (treated as PassThrough).
    /// The game loop can use this to emit a warning log.
    bool handleEventErrored = false;

    /// Full diagnostic retained when HandleEvent fails open.
    std::string handleEventError{};

    /// The primary window lost focus and global Input must release held controls this frame.
    bool releasePrimaryInputForFocusLoss = false;

    /// The event was targeted to a supplemental window and was routed only to its owner.
    bool routedToSupplementalOwner = false;
};

/// Compute the routing decision for a single platform event.
///
/// Encapsulates:
///   - isSystemEvent classification (Quit/WindowClose/FramebufferResize)
///   - calling renderPath->HandleEvent for non-system events
///   - consumed flag derivation (error → PassThrough, not a silent drop)
///   - applyToInput = !consumed, except a consumed KeyUp of a currently held key
///   - close request callback for Quit/WindowClose
///   - requestQuit for proceeded close events and unconsumed Esc KeyDown
///
/// Does NOT call Input::ApplyEvent or set shouldQuit — that is the caller's
/// responsibility.  Also does NOT notify RHI about FramebufferResize — that
/// side-effect requires rhiDevice which stays in game_loop.cpp.
///
/// @param event       The platform event to route.
/// @param renderPath  The active render path, or nullptr if none.
/// @param ctx         Engine context passed to renderPath->HandleEvent.
[[nodiscard]] auto RouteEventDecision(const platform::Event& event, IRenderPath* renderPath,
                                      EngineContext& ctx) -> EventRouteDecision;

/// Strict product routing with explicit primary/supplemental ownership. Process Quit and primary
/// events preserve the existing close/input behavior. Every non-primary event must be claimed by
/// the creation-time supplemental owner; it is routed only to IRenderPath::HandleEvent and never
/// enters global Input or the primary close workflow. Supplemental handler failures and unowned
/// window events fail closed through Result.
[[nodiscard]] auto
RouteApplicationEventDecision(const platform::Event& event, IRenderPath* renderPath,
                              ISupplementalPresentationPath* supplementalPresentation,
                              EngineContext& ctx) -> Result<EventRouteDecision>;

} // namespace duct::app
