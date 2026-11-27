#pragma once

#include "editor_workspace_layout_ops.h"
#include "editor_workspace_session.h"

#include <span>
#include <vector>

namespace duct::editor::workspace::session_detail {

[[nodiscard]] auto ApplyBottomStripCollapsed(AcceptedState candidate,
                                             const FrozenPaneRegistry& paneRegistry,
                                             const Geometry& geometry, bool collapsed,
                                             const std::optional<PaneStableKey>& activatePane,
                                             SizeTier sizeTier) -> Result<AcceptedState>;

[[nodiscard]] auto CollectGroupTabs(const Layout& layout, NodeId paneGroup)
    -> Result<std::vector<PaneStableKey>>;

[[nodiscard]] auto FinalizeCommand(AcceptedState& candidate, const FrozenPaneRegistry& paneRegistry,
                                   std::span<const NodeId> discardedEmptyPaneTrees = {})
    -> Result<void>;

[[nodiscard]] auto HasCapability(PaneCapabilities capabilities, PaneCapabilities required) noexcept
    -> bool;

[[nodiscard]] auto PointInRect(const LogicalRect& rect, LogicalPoint point) noexcept -> bool;

[[nodiscard]] auto SolveCandidateGeometry(const AcceptedState& candidate,
                                          const FrozenPaneRegistry& paneRegistry,
                                          const Geometry& currentGeometry) -> Result<Geometry>;

} // namespace duct::editor::workspace::session_detail
