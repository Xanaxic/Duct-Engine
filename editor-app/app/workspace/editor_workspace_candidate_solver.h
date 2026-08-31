#pragma once

#include "editor_pane_registry.h"
#include "editor_workspace_accepted_state.h"
#include "editor_workspace_geometry.h"

#include <variant>

namespace duct::editor {

struct EditorWorkspaceDockCandidate {
    EditorWorkspaceAcceptedState accepted;
    EditorWorkspaceGeometry geometry;
    EditorWorkspaceNodeId incomingGroup;
};

using EditorWorkspaceDockCandidateOutcome =
    std::variant<EditorWorkspaceDockCandidate, EditorWorkspaceCandidateUnavailable>;

[[nodiscard]] auto SolveWorkspaceDockCandidate(
    EditorWorkspaceAcceptedState candidate, const FrozenEditorPaneRegistry& paneRegistry,
    const EditorWorkspaceGeometry& currentGeometry, const EditorPaneStableKey& anchorPane,
    bool alignSideColumn = false, const EditorWorkspaceEqualPaneSplit* equalSplit = nullptr)
    -> Result<EditorWorkspaceDockCandidateOutcome>;

} // namespace duct::editor
