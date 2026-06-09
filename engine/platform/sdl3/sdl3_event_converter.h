#pragma once

// SDL3 event converter — implementation detail of duct::platform.
// This header is internal; public API consumers should use platform.h only.

#include "engine/core/error/result.h"

#include <SDL3/SDL_events.h>
#include <vector>

namespace duct::platform {

struct Event;

namespace sdl3 {

// Convert a single SDL_Event into zero or more duct::platform::Events.
//
// - Unsupported SDL event types produce zero outputs (not an error).
// - A single SDL text-input event whose text exceeds TextInputData::kMaxUtf8Bytes is split
//   into multiple TextInput events on UTF-8 code-point boundaries.  Splitting a code point
//   in half is never allowed; silent truncation is never allowed.
// - Returns Err only if an internal conversion error occurs (e.g. a text payload cannot be
//   represented at all).  Queue-push failures are the caller's responsibility.
[[nodiscard]] auto ConvertEvent(const SDL_Event& sdlEvent,
                                std::vector<Event>& outEvents) -> Result<void>;

} // namespace sdl3
} // namespace duct::platform
