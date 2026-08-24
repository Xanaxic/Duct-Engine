#pragma once

#include "editor_pane_identity.h"
#include "editor_workspace_geometry.h"
#include "editor_workspace_state.h"

#include <chrono>
#include <cstdint>
#include <variant>

namespace duct::editor {

struct EditorWorkspacePaneLeafDockScope {
    EditorWorkspaceNodeId paneGroup;

    friend auto operator==(const EditorWorkspacePaneLeafDockScope&,
                           const EditorWorkspacePaneLeafDockScope&) -> bool = default;
};

struct EditorWorkspaceViewportDockScope {
    friend auto operator==(const EditorWorkspaceViewportDockScope&,
                           const EditorWorkspaceViewportDockScope&) -> bool = default;
};

struct EditorWorkspaceMainWorkAreaDockScope {
    friend auto operator==(const EditorWorkspaceMainWorkAreaDockScope&,
                           const EditorWorkspaceMainWorkAreaDockScope&) -> bool = default;
};

struct EditorWorkspaceRootDockScope {
    friend auto operator==(const EditorWorkspaceRootDockScope&, const EditorWorkspaceRootDockScope&)
        -> bool = default;
};

using EditorWorkspaceDockScope =
    std::variant<EditorWorkspacePaneLeafDockScope, EditorWorkspaceViewportDockScope,
                 EditorWorkspaceMainWorkAreaDockScope, EditorWorkspaceRootDockScope>;

struct EditorActivatePaneTabIntent {
    EditorWorkspaceNodeId paneGroup;
    EditorPaneStableKey pane;
    std::uint64_t baseRevision = 0;
};

struct EditorClosePaneIntent {
    EditorPaneStableKey pane;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

struct EditorShowPaneIntent {
    EditorPaneStableKey pane;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

struct EditorResetWorkspaceIntent {
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

struct EditorResizeWorkspaceSplitIntent {
    EditorWorkspaceNodeId splitNode;
    EditorWorkspaceLogicalPoint pointer;
    std::uint64_t acceptedRevision = 0;
    std::uint64_t geometryGeneration = 0;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

struct EditorBeginPaneDockIntent {
    EditorPaneStableKey pane;
    EditorWorkspaceNodeId sourcePaneGroup;
    std::uint64_t baseRevision = 0;
};

struct EditorUpdatePaneDockIntent {
    EditorWorkspaceLogicalPoint pointer;
    std::chrono::steady_clock::time_point observedAt;
    std::uint64_t acceptedRevision = 0;
    std::uint64_t geometryGeneration = 0;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

struct EditorCommitPaneDockIntent {
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
};

struct EditorCancelPaneDockIntent {};

using EditorWorkspaceIntent =
    std::variant<EditorActivatePaneTabIntent, EditorClosePaneIntent, EditorShowPaneIntent,
                 EditorResetWorkspaceIntent, EditorResizeWorkspaceSplitIntent,
                 EditorBeginPaneDockIntent, EditorUpdatePaneDockIntent, EditorCommitPaneDockIntent,
                 EditorCancelPaneDockIntent>;

} // namespace duct::editor
