#pragma once

#include "engine/ui/editor_framework/editor_binding_registry.h"

#include <vector>

namespace duct::editor {

/// Per-frame facts that decide which frozen InputContext values are active.
/// Modal, text, and navigation capture select a single exclusive chain used by both
/// event-time Trigger arbitration and frame-time Continuous / Axis resolution.
struct InputOwnershipFacts {
    bool navigationCaptured = false;
    bool textInputActive = false;
    bool modalOpen = false;
};

struct GizmoActivationFacts {
    bool paneAllowsActivation = false;
    bool navigationCaptured = false;
};

/// Builds the ordered activation set. Does not widen InputContext.
[[nodiscard]] auto ActiveInputContexts(const InputOwnershipFacts& facts)
    -> std::vector<editor_framework::InputContext>;

/// Applies the product-level navigation exclusion after the pane has resolved its local geometry.
[[nodiscard]] auto ResolveGizmoActivationAllowed(const GizmoActivationFacts& facts) noexcept
    -> bool;

} // namespace duct::editor
