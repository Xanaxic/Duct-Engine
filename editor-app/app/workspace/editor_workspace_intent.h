#pragma once

#include "editor_pane_identity.h"
#include "editor_workspace_geometry.h"
#include "editor_workspace_state.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>

namespace duct::editor {

enum class WorkspaceHostKind : std::uint8_t {
    Primary,
    Floating,
    Outside,
};

struct WorkspaceHostId {
    WorkspaceHostKind kind = WorkspaceHostKind::Primary;
    FloatingWindowId floatingWindow{};

    [[nodiscard]] static constexpr auto Primary() noexcept -> WorkspaceHostId {
        return {.kind = WorkspaceHostKind::Primary};
    }
    [[nodiscard]] static constexpr auto Floating(FloatingWindowId window) noexcept
        -> WorkspaceHostId {
        return {.kind = WorkspaceHostKind::Floating, .floatingWindow = window};
    }
    [[nodiscard]] static constexpr auto Outside() noexcept -> WorkspaceHostId {
        return {.kind = WorkspaceHostKind::Outside};
    }
    friend constexpr auto operator==(const WorkspaceHostId&,
                                     const WorkspaceHostId&) noexcept -> bool = default;
};

struct ActivatePaneTabIntent {
    WorkspaceNodeId paneGroup;
    PaneStableKey pane;
    std::uint64_t baseRevision = 0;
};

struct ClosePaneIntent {
    PaneStableKey pane;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    WorkspaceSizeTier sizeTier = WorkspaceSizeTier::UsableMinimum;
};

struct ShowPaneIntent {
    PaneStableKey pane;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    WorkspaceSizeTier sizeTier = WorkspaceSizeTier::UsableMinimum;
};

struct ResetWorkspaceLayoutIntent {
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    WorkspaceSizeTier sizeTier = WorkspaceSizeTier::UsableMinimum;
};

struct TreeSplitterTarget {
    WorkspaceNodeId splitNode;
};

struct ShellSplitterTarget {
    WorkspaceShellSplitter splitter = WorkspaceShellSplitter::RightSide;
};

using WorkspaceResizeTarget =
    std::variant<TreeSplitterTarget, ShellSplitterTarget>;

struct PressWorkspaceResizeIntent {
    WorkspaceResizeTarget target;
    WorkspaceLogicalPoint pointer;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    WorkspaceSizeTier sizeTier = WorkspaceSizeTier::UsableMinimum;
};

struct MoveWorkspaceResizeIntent {
    WorkspaceLogicalPoint pointer;
    std::uint64_t acceptedRevision = 0;
    std::uint64_t geometryGeneration = 0;
};

struct ReleaseWorkspaceResizeIntent {
    std::uint64_t acceptedRevision = 0;
};

struct PressPaneTabIntent {
    PaneStableKey pane;
    WorkspaceNodeId sourcePaneGroup;
    WorkspaceLogicalPoint pointer;
    float dragThreshold = 0.0F;
    std::uint64_t baseRevision = 0;
};

struct MovePaneTabIntent {
    WorkspaceLogicalPoint pointer{};
    WorkspaceHostId pointerHost{};
    std::optional<std::size_t> destinationIndex{};
    std::optional<WorkspaceNodeId> destinationPaneGroup{};
    std::uint64_t acceptedRevision = 0;
};

struct ReleasePaneTabIntent {
    bool releasedOverSourceTab = false;
    WorkspaceLogicalPoint pointer{};
    WorkspaceHostId pointerHost{};
    std::uint64_t baseRevision = 0;
};

struct PressBottomStripSpanGripIntent {
    WorkspaceLogicalPoint pointer;
    float dragThreshold = 0.0F;
    std::uint64_t baseRevision = 0;
};

struct MoveBottomStripSpanGripIntent {
    WorkspaceLogicalPoint pointer;
    std::uint64_t acceptedRevision = 0;
    float frameDeltaSeconds = 0.0F;
};

struct ReleaseBottomStripSpanGripIntent {
    std::uint64_t baseRevision = 0;
};

struct PressPaneGroupDragIntent {
    WorkspaceNodeId sourcePaneGroup;
    WorkspaceLogicalPoint pointer;
    float dragThreshold = 0.0F;
    std::uint64_t baseRevision = 0;
};

struct MovePaneGroupDragIntent {
    WorkspaceLogicalPoint pointer{};
    WorkspaceHostId pointerHost{};
    std::optional<std::size_t> destinationIndex{};
    std::optional<WorkspaceNodeId> destinationPaneGroup{};
    std::uint64_t acceptedRevision = 0;
};

struct ReleasePaneGroupDragIntent {
    WorkspaceLogicalPoint pointer{};
    WorkspaceHostId pointerHost{};
    std::uint64_t baseRevision = 0;
};

struct CloseFloatingWindowIntent {
    FloatingWindowId window;
    std::uint64_t baseRevision = 0;
};

struct SetContextDeckExpandedIntent {
    bool expanded = false;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    WorkspaceSizeTier sizeTier = WorkspaceSizeTier::UsableMinimum;
};

struct SetBottomStripCollapsedIntent {
    bool collapsed = false;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    WorkspaceSizeTier sizeTier = WorkspaceSizeTier::UsableMinimum;
};

using WorkspaceIntent =
    std::variant<ActivatePaneTabIntent, ClosePaneIntent, ShowPaneIntent,
                 ResetWorkspaceLayoutIntent, PressWorkspaceResizeIntent,
                 MoveWorkspaceResizeIntent, ReleaseWorkspaceResizeIntent,
                 PressPaneTabIntent, MovePaneTabIntent, ReleasePaneTabIntent,
                 PressBottomStripSpanGripIntent, MoveBottomStripSpanGripIntent,
                 ReleaseBottomStripSpanGripIntent, PressPaneGroupDragIntent,
                 MovePaneGroupDragIntent, ReleasePaneGroupDragIntent,
                 CloseFloatingWindowIntent, SetContextDeckExpandedIntent,
                 SetBottomStripCollapsedIntent>;

} // namespace duct::editor
