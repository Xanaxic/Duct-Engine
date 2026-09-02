#pragma once

#include "engine/ui/editor_framework/editor_binding_registry.h"

#include <vector>

namespace duct::editor {

/// Per-frame facts that decide which frozen EditorInputContext values are active.
/// Capture, viewport image focus, text, and modal are mutually exclusive owners for
/// tool shortcuts; navigation stays on Viewport when a gesture already owns the pointer.
struct EditorInputOwnershipFacts {
    bool navigationCaptured = false;
    bool viewportImageFocused = false;
    bool textInputActive = false;
    bool modalOpen = false;
};

/// Builds the ResolveFrame activation set. Does not widen EditorInputContext.
[[nodiscard]] auto ActiveEditorInputContexts(const EditorInputOwnershipFacts& facts)
    -> std::vector<editor_framework::EditorInputContext>;

} // namespace duct::editor
