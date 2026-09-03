#pragma once

#include "engine/ui/editor_framework/editor_binding_registry.h"

#include <vector>

namespace duct::editor {

/// Per-frame facts that decide which frozen EditorInputContext values are active.
/// Modal, text, and navigation capture select a single exclusive chain used by both
/// event-time Trigger arbitration and frame-time Continuous / Axis resolution.
struct EditorInputOwnershipFacts {
    bool navigationCaptured = false;
    bool textInputActive = false;
    bool modalOpen = false;
};

struct EditorGizmoActivationFacts {
    bool paneAllowsActivation = false;
    bool navigationCaptured = false;
};

/// Builds the ordered activation set. Does not widen EditorInputContext.
[[nodiscard]] auto ActiveEditorInputContexts(const EditorInputOwnershipFacts& facts)
    -> std::vector<editor_framework::EditorInputContext>;

/// Applies the product-level navigation exclusion after the pane has resolved its local geometry.
[[nodiscard]] auto
ResolveEditorGizmoActivationAllowed(const EditorGizmoActivationFacts& facts) noexcept -> bool;

} // namespace duct::editor
