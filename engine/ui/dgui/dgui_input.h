#pragma once

#include "engine/ui/dgui/dgui_controls.h"

#include <string>

namespace duct::dgui {

// A logical input region inside a native host. It neither creates a native window nor
// changes the native active item. Child controls retain their own keyboard ownership.
struct InputScope {
    Id id;
    Rect rect;
    bool enabled = true;
    bool focusOnRelease = false;
};

struct InputObservation {
    std::string scope;
    PlatformViewportId viewport;
    bool focusRequested = false;
    Rect rect;
};

[[nodiscard]] auto ObserveInputScope(const Context& context, const InputScope& scope)
    -> Result<void>;

// Clipped pointer hover after native window/popup arbitration, without creating a hit item.
[[nodiscard]] auto QueryPointerHover(const Context& context, Rect rect) -> Result<bool>;

// Continuous pointer or keyboard dwell on an already submitted target. Does not claim input.
[[nodiscard]] auto QueryDwell(const Context& context, Id id, bool hovered, bool focused,
                              double seconds) -> Result<bool>;

// Uses the actual last native item, including an input just deactivated by Enter/Escape.
// A claimed key is unavailable to other controls and to the product action router.
[[nodiscard]] auto ConsumeItemKey(const Context& context, Key key, bool repeat = false)
    -> Result<KeyPressResult>;

} // namespace duct::dgui
