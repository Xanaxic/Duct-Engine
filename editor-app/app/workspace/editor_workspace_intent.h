#pragma once

#include "editor_pane_identity.h"
#include "editor_workspace_geometry.h"
#include "editor_workspace_state.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>

namespace duct::editor {

enum class EditorWorkspaceHostKind : std::uint8_t {
    Primary,
    Floating,
    Outside,
};

struct EditorWorkspaceHostId {
    EditorWorkspaceHostKind kind = EditorWorkspaceHostKind::Primary;
    EditorFloatingWindowId floatingWindow;

    [[nodiscard]] static constexpr auto Primary() noexcept -> EditorWorkspaceHostId {
        return {.kind = EditorWorkspaceHostKind::Primary};
    }
    [[nodiscard]] static constexpr auto Floating(EditorFloatingWindowId window) noexcept
        -> EditorWorkspaceHostId {
        return {.kind = EditorWorkspaceHostKind::Floating, .floatingWindow = window};
    }
    [[nodiscard]] static constexpr auto Outside() noexcept -> EditorWorkspaceHostId {
        return {.kind = EditorWorkspaceHostKind::Outside};
    }
    friend constexpr auto operator==(const EditorWorkspaceHostId&,
                                     const EditorWorkspaceHostId&) noexcept -> bool = default;
};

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
    EditorWorkspaceHostId pointerHost;
    std::optional<std::size_t> destinationIndex;
    std::optional<EditorWorkspaceNodeId> destinationPaneGroup;
    std::uint64_t acceptedRevision = 0;
};

struct EditorReleasePaneTabIntent {
    bool releasedOverSourceTab = false;
    EditorWorkspaceLogicalPoint pointer;
    EditorWorkspaceHostId pointerHost;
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
    EditorWorkspaceHostId pointerHost;
    std::optional<std::size_t> destinationIndex;
    std::optional<EditorWorkspaceNodeId> destinationPaneGroup;
    std::uint64_t acceptedRevision = 0;
};

struct EditorReleasePaneGroupDragIntent {
    EditorWorkspaceLogicalPoint pointer;
    EditorWorkspaceHostId pointerHost;
    std::uint64_t baseRevision = 0;
};

struct EditorCloseFloatingWindowIntent {
    EditorFloatingWindowId window;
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
                 EditorPressPaneTabIntent, EditorMovePaneTabIntent, EditorReleasePaneTabIntent,
                 EditorPressBottomStripSpanGripIntent, EditorMoveBottomStripSpanGripIntent,
                 EditorReleaseBottomStripSpanGripIntent, EditorPressPaneGroupDragIntent,
                 EditorMovePaneGroupDragIntent, EditorReleasePaneGroupDragIntent,
                 EditorCloseFloatingWindowIntent, EditorCancelWorkspaceGestureIntent,
                 EditorSetContextDeckExpandedIntent, EditorSetBottomStripCollapsedIntent>;

} // namespace duct::editor
