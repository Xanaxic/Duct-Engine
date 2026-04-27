#pragma once

// SDL3 event converter — implementation detail of duct::platform.
// This header is internal; public API consumers should use platform.h only.

#include <SDL3/SDL_events.h>

namespace duct {
namespace platform {

struct Event;

namespace sdl3 {

// Convert a single SDL_Event to duct::platform::Event.
// Returns true if conversion was successful (event type is one we support).
// Returns false if the event type is unsupported (ignore it).
[[nodiscard]] bool ConvertEvent(const SDL_Event& sdlEvent, Event& outEvent);

} // namespace sdl3
} // namespace platform
} // namespace duct
