#pragma once

#include "editor_pane_identity.h"
#include "editor_workspace_geometry.h"
#include "editor_workspace_state.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>

namespace duct::editor {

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

struct EditorTreeSplitterTarget {
    EditorWorkspaceNodeId splitNode;
};

struct EditorShellSplitterTarget {
    EditorWorkspaceShellSplitter splitter = EditorWorkspaceShellSplitter::RightSide;
};

using EditorWorkspaceResizeTarget =
    std::variant<EditorTreeSplitterTarget, EditorShellSplitterTarget>;

struct EditorPressWorkspaceResizeIntent {
    EditorWorkspaceResizeTarget target;
    EditorWorkspaceLogicalPoint pointer;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

struct EditorMoveWorkspaceResizeIntent {
    EditorWorkspaceLogicalPoint pointer;
    std::uint64_t acceptedRevision = 0;
    std::uint64_t geometryGeneration = 0;
};

struct EditorReleaseWorkspaceResizeIntent {
    std::uint64_t acceptedRevision = 0;
};

struct EditorPressPaneTabIntent {
    EditorPaneStableKey pane;
    EditorWorkspaceNodeId sourcePaneGroup;
    EditorWorkspaceLogicalPoint pointer;
    float dragThreshold = 0.0F;
    std::uint64_t baseRevision = 0;
};

struct EditorMovePaneTabIntent {
    EditorWorkspaceLogicalPoint pointer;
    std::optional<std::size_t> destinationIndex;
    std::optional<EditorWorkspaceNodeId> destinationPaneGroup;
    std::uint64_t acceptedRevision = 0;
};

struct EditorReleasePaneTabIntent {
    bool releasedOverSourceTab = false;
    std::uint64_t baseRevision = 0;
};

struct EditorPressBottomStripSpanGripIntent {
    EditorWorkspaceLogicalPoint pointer;
    float dragThreshold = 0.0F;
    std::uint64_t baseRevision = 0;
};

struct EditorMoveBottomStripSpanGripIntent {
    EditorWorkspaceLogicalPoint pointer;
    std::uint64_t acceptedRevision = 0;
    float frameDeltaSeconds = 0.0F;
};

struct EditorReleaseBottomStripSpanGripIntent {
    std::uint64_t baseRevision = 0;
};

struct EditorPressPaneGroupDragIntent {
    EditorWorkspaceNodeId sourcePaneGroup;
    EditorWorkspaceLogicalPoint pointer;
    float dragThreshold = 0.0F;
    std::uint64_t baseRevision = 0;
};

struct EditorMovePaneGroupDragIntent {
    EditorWorkspaceLogicalPoint pointer;
    std::optional<std::size_t> destinationIndex;
    std::optional<EditorWorkspaceNodeId> destinationPaneGroup;
    std::uint64_t acceptedRevision = 0;
};

struct EditorReleasePaneGroupDragIntent {
    std::uint64_t baseRevision = 0;
};

struct EditorCancelWorkspaceGestureIntent {};

struct EditorSetContextDeckExpandedIntent {
    bool expanded = false;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

struct EditorSetBottomStripCollapsedIntent {
    bool collapsed = false;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum;
};

using EditorWorkspaceIntent =
    std::variant<EditorActivatePaneTabIntent, EditorClosePaneIntent, EditorShowPaneIntent,
                 EditorResetWorkspaceIntent, EditorPressWorkspaceResizeIntent,
                 EditorMoveWorkspaceResizeIntent, EditorReleaseWorkspaceResizeIntent,
                 EditorPressPaneTabIntent,
                 EditorMovePaneTabIntent, EditorReleasePaneTabIntent,
                 EditorPressBottomStripSpanGripIntent, EditorMoveBottomStripSpanGripIntent,
                 EditorReleaseBottomStripSpanGripIntent, EditorPressPaneGroupDragIntent,
                 EditorMovePaneGroupDragIntent, EditorReleasePaneGroupDragIntent,
                 EditorCancelWorkspaceGestureIntent, EditorSetContextDeckExpandedIntent,
                 EditorSetBottomStripCollapsedIntent>;

} // namespace duct::editor
