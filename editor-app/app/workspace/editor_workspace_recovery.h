#pragma once

#include "editor_pane_identity.h"
#include "editor_scene_pane_keys.h"
#include "editor_workspace_accepted_state.h"
#include "editor_workspace_geometry.h"

#include <cstddef>
#include <optional>

namespace duct::editor {
class FrozenPaneRegistry;
}

namespace duct::editor::workspace {

// Pure recovery planning for Workspace close/show. These functions read accepted state and
// parameters and return candidates; they never call AcceptCandidate, ApplyResizeCandidate, or
// AllocateFloatingWindowId, and they never hold Session state. Session finalizes and accepts.
//
// Result contract for optional plans: `Ok(std::nullopt)` means this path is currently unavailable
// and the caller should try the next path (or report that none remain). `Err` means data
// corruption or system failure; the caller must terminate and must not silently continue.

struct VisiblePaneLocation {
    NodeId paneGroup;
    std::optional<std::size_t> floatingRootIndex;
};

// Candidate for Session to accept. `newWindowRect` means Session must allocate a floating Window
// and mount `projectedRoot` at that rect. `discardedRoot` is passed to FinalizeCommand.
struct PreparedShowPane {
    AcceptedState candidate;
    std::optional<LogicalRect> newWindowRect = std::nullopt;
    std::optional<NodeId> projectedRoot = std::nullopt;
    std::optional<NodeId> discardedRoot = std::nullopt;
};

[[nodiscard]] auto FindVisiblePaneLocation(const Layout& layout, const PaneStableKey& pane)
    -> Result<VisiblePaneLocation>;

[[nodiscard]] auto PrepareCloseCandidate(const AcceptedState& accepted, const PaneStableKey& pane)
    -> Result<AcceptedState>;

[[nodiscard]] auto PrepareShowPane(const AcceptedState& accepted, const PaneStableKey& pane,
                                   const FrozenPaneRegistry& paneRegistry, const Geometry& geometry,
                                   SizeTier sizeTier, const SceneWorkspacePaneKeys& paneKeys)
    -> Result<std::optional<PreparedShowPane>>;

[[nodiscard]] auto PrepareCloseFloatingWindow(const AcceptedState& accepted,
                                              FloatingWindowId window) -> Result<AcceptedState>;

} // namespace duct::editor::workspace
