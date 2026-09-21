#pragma once

#include "editor_pane_registry.h"
#include "editor_workspace_accepted_state.h"
#include "editor_workspace_geometry.h"

#include <variant>

namespace duct::editor::workspace {

struct DockCandidate {
    AcceptedState accepted;
    Geometry geometry;
    NodeId incomingGroup;
};

using DockCandidateOutcome = std::variant<DockCandidate, CandidateUnavailable>;

[[nodiscard]] auto SolveDockCandidate(AcceptedState candidate,
                                      const FrozenPaneRegistry& paneRegistry,
                                      const Geometry& currentGeometry,
                                      const PaneStableKey& anchorPane, bool alignSideColumn = false)
    -> Result<DockCandidateOutcome>;

} // namespace duct::editor::workspace
