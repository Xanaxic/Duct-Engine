#pragma once

#include "editor_workspace_state.h"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace duct::editor {

class WorkspaceNodeRemap final {
  public:
    [[nodiscard]] auto Resolve(WorkspaceNodeId sourceNodeId) const
        -> Result<WorkspaceNodeId>;

  private:
    explicit WorkspaceNodeRemap(std::vector<WorkspaceNodeId> normalizedNodeIds);

    std::vector<WorkspaceNodeId> normalizedNodeIds_;

    friend auto
    NormalizeWorkspaceLayout(WorkspaceLayout& layout,
                                   std::span<const WorkspaceNodeId> productRoots,
                                   std::span<const WorkspaceNodeId> discardedEmptyPaneTrees)
        -> Result<WorkspaceNodeRemap>;
};

struct WorkspacePaneTabSplit {
    WorkspaceNodeId paneGroup{};
    WorkspaceNodeId split{};
};

struct WorkspaceRootChange {
    WorkspaceNodeId previousRoot{};
    std::optional<WorkspaceNodeId> replacementRoot{};
};

struct WorkspacePaneTabParentSplit {
    WorkspaceNodeId siblingNode;
    WorkspaceSplitAxis axis = WorkspaceSplitAxis::LeftRight;
    WorkspaceSplitPlacement placement = WorkspaceSplitPlacement::After;
    float firstChildRatio = 0.5F;
};

struct WorkspacePaneTabRemoval {
    WorkspaceNodeId sourceGroup{};
    std::size_t sourceIndex = 0;
    std::optional<WorkspacePaneTabParentSplit> parentSplit{};
};

struct WorkspacePaneSplit {
    WorkspaceNodeId paneGroup{};
    WorkspaceNodeId split{};
    std::optional<WorkspaceRootChange> vacatedRoot{};
    std::optional<WorkspaceRootChange> occupiedRoot{};
};

// Product roots remain disjoint container boundaries while empty nodes are removed and unrelated
// same-axis branches inside each container are canonicalized. A caller may explicitly identify an
// emptied Pane tree that this transaction detached; every other orphan remains invalid.
[[nodiscard]] auto
NormalizeWorkspaceLayout(WorkspaceLayout& layout,
                               std::span<const WorkspaceNodeId> productRoots,
                               std::span<const WorkspaceNodeId> discardedEmptyPaneTrees = {})
    -> Result<WorkspaceNodeRemap>;

[[nodiscard]] auto WorkspaceSubtreeContainsNode(const WorkspaceLayout& layout,
                                                      WorkspaceNodeId root,
                                                      WorkspaceNodeId candidate)
    -> Result<bool>;

// Layout operations apply to a caller-owned candidate. Discard the candidate after an error;
// structural normalization belongs to the workspace session transaction.
[[nodiscard]] auto ActivateWorkspacePaneTab(WorkspaceLayout& layout,
                                                  WorkspaceNodeId paneGroup,
                                                  const PaneStableKey& pane) -> Result<void>;

[[nodiscard]] auto RemoveWorkspacePaneTab(WorkspaceLayout& layout,
                                                WorkspaceNodeId paneGroup,
                                                const PaneStableKey& pane)
    -> Result<WorkspacePaneTabRemoval>;

[[nodiscard]] auto ExtractWorkspacePaneTab(WorkspaceLayout& layout,
                                                 WorkspaceNodeId sourceGroup,
                                                 const PaneStableKey& pane)
    -> Result<WorkspaceNodeId>;

[[nodiscard]] auto ExtractWorkspacePaneGroup(WorkspaceLayout& layout,
                                                   WorkspaceNodeId sourceGroup)
    -> Result<WorkspaceNodeId>;

[[nodiscard]] auto InsertWorkspacePaneTab(WorkspaceLayout& layout,
                                                WorkspaceNodeId paneGroup,
                                                const PaneStableKey& pane,
                                                std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto
SplitWorkspacePane(WorkspaceLayout& layout, const PaneStableKey& pane,
                         WorkspaceNodeId targetNode, WorkspaceSplitAxis axis,
                         WorkspaceSplitPlacement placement, float firstChildRatio)
    -> Result<WorkspacePaneSplit>;

[[nodiscard]] auto ClearWorkspacePaneTree(WorkspaceLayout& layout,
                                                WorkspaceNodeId root) -> Result<void>;

[[nodiscard]] auto MoveWorkspacePaneTab(WorkspaceLayout& layout,
                                              WorkspaceNodeId paneGroup,
                                              const PaneStableKey& pane,
                                              std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto TransferWorkspacePaneTab(WorkspaceLayout& layout,
                                                  WorkspaceNodeId sourceGroup,
                                                  WorkspaceNodeId destinationGroup,
                                                  const PaneStableKey& pane,
                                                  std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto MergeWorkspacePaneGroups(WorkspaceLayout& layout,
                                                  WorkspaceNodeId sourceGroup,
                                                  WorkspaceNodeId destinationGroup,
                                                  std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto SetWorkspaceSplitRatio(WorkspaceLayout& layout,
                                                WorkspaceNodeId splitNode, float ratio)
    -> Result<void>;

[[nodiscard]] auto
SplitWorkspacePaneTab(WorkspaceLayout& layout, WorkspaceNodeId sourceGroup,
                            const PaneStableKey& pane, WorkspaceNodeId targetNode,
                            WorkspaceSplitAxis axis, WorkspaceSplitPlacement placement,
                            float firstChildRatio) -> Result<WorkspacePaneTabSplit>;

[[nodiscard]] auto
SplitWorkspacePaneGroup(WorkspaceLayout& layout, WorkspaceNodeId sourceGroup,
                              WorkspaceNodeId targetNode, WorkspaceSplitAxis axis,
                              WorkspaceSplitPlacement placement, float firstChildRatio)
    -> Result<WorkspacePaneSplit>;

} // namespace duct::editor
