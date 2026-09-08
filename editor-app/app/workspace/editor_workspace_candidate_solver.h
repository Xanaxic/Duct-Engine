#pragma once

#include "editor_pane_registry.h"
#include "editor_workspace_accepted_state.h"
#include "editor_workspace_geometry.h"

#include <variant>

namespace duct::editor {

struct WorkspaceDockCandidate {
    WorkspaceAcceptedState accepted;
    WorkspaceGeometry geometry;
    WorkspaceNodeId incomingGroup;
};

using WorkspaceDockCandidateOutcome =
    std::variant<WorkspaceDockCandidate, WorkspaceCandidateUnavailable>;

[[nodiscard]] auto SolveWorkspaceDockCandidate(
    WorkspaceAcceptedState candidate, const FrozenPaneRegistry& paneRegistry,
    const WorkspaceGeometry& currentGeometry, const PaneStableKey& anchorPane,
    bool alignSideColumn = false, const WorkspaceEqualPaneSplit* equalSplit = nullptr)
    -> Result<WorkspaceDockCandidateOutcome>;

} // namespace duct::editor
