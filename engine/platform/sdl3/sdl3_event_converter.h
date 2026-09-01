#pragma once

// SDL3 event converter — implementation detail of duct::platform.
// This header is internal; public API consumers should use platform.h only.

#include "engine/core/error/result.h"
#include "engine/platform/window_id.h"
#include "engine/platform/window_types.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_video.h>
#include <optional>
#include <vector>

namespace duct::platform {

struct Event;

namespace sdl3 {

struct SdlEventWindowContext {
    WindowId id{};
    SDL_WindowID nativeId = 0;
    SDL_Window* window = nullptr;
    // Present only when the active backend can provide trustworthy virtual-desktop coordinates.
    // Platform updates this origin in SDL event order before pointer conversion.
    std::optional<WindowLogicalPosition> desktopLogicalOrigin = std::nullopt;
    // True while this window holds relative pointer mode. SDL's absolute x/y are meaningless then,
    // so pointer events are converted with motion deltas only and no position at all.
    bool relativePointerActive = false;
};

/// Returns the backend-private SDL identity for events converted by ConvertEvent. Process-level
/// and unsupported events return zero. The caller must resolve a non-zero ID through the Platform
/// registry before conversion.
[[nodiscard]] auto NativeWindowIdForEvent(const SDL_Event& sdlEvent) noexcept -> SDL_WindowID;

/// SDL pointer events identify the window with mouse focus "if any". A zero ID for these event
/// families is therefore an expected unowned event, not a broken typed-window route.
[[nodiscard]] auto IsUnownedPointerEvent(const SDL_Event& sdlEvent) noexcept -> bool;

/// Stable backend-private name used in event-pump diagnostics.
[[nodiscard]] auto SdlEventTypeName(Uint32 type) noexcept -> const char*;

// Convert a single SDL_Event into zero or more duct::platform::Events.
//
// - Unsupported SDL event types produce zero outputs (not an error).
// - Window move, pointer enter/leave, minimized, and restored events retain the resolved typed
//   identity; move coordinates are virtual-desktop logical coordinates.
// - Mouse events always carry SDL's window-local logical position. Desktop logical position is
//   derived from the ordered window origin only when the context explicitly provides one.
// - A single SDL text-input event whose text exceeds TextInputData::kMaxUtf8Bytes is split
//   into multiple TextInput events on UTF-8 code-point boundaries.  Splitting a code point
//   in half is never allowed; silent truncation is never allowed.
// - Returns Err only if an internal conversion error occurs (e.g. a text payload cannot be
//   represented at all).  Queue-push failures are the caller's responsibility.
[[nodiscard]] auto ConvertEvent(const SDL_Event& sdlEvent,
                                const SdlEventWindowContext& windowContext,
                                std::vector<Event>& outEvents) -> Result<void>;

} // namespace sdl3
} // namespace duct::platform
