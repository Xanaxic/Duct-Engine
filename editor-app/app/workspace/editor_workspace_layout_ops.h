#pragma once

#include "editor_workspace_state.h"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace duct::editor {

class EditorWorkspaceNodeRemap final {
  public:
    [[nodiscard]] auto Resolve(EditorWorkspaceNodeId sourceNodeId) const
        -> Result<EditorWorkspaceNodeId>;

  private:
    explicit EditorWorkspaceNodeRemap(std::vector<EditorWorkspaceNodeId> normalizedNodeIds);

    std::vector<EditorWorkspaceNodeId> normalizedNodeIds_;

    friend auto
    NormalizeEditorWorkspaceLayout(EditorWorkspaceLayout& layout,
                                   std::span<const EditorWorkspaceNodeId> productRoots,
                                   std::span<const EditorWorkspaceNodeId> discardedEmptyPaneTrees)
        -> Result<EditorWorkspaceNodeRemap>;
};

struct EditorWorkspacePaneTabSplit {
    EditorWorkspaceNodeId paneGroup{};
    EditorWorkspaceNodeId split{};
};

struct EditorWorkspaceRootChange {
    EditorWorkspaceNodeId previousRoot{};
    std::optional<EditorWorkspaceNodeId> replacementRoot{};
};

struct EditorWorkspacePaneTabParentSplit {
    EditorWorkspaceNodeId siblingNode;
    EditorWorkspaceSplitAxis axis = EditorWorkspaceSplitAxis::LeftRight;
    EditorWorkspaceSplitPlacement placement = EditorWorkspaceSplitPlacement::After;
    float firstChildRatio = 0.5F;
};

struct EditorWorkspacePaneTabRemoval {
    EditorWorkspaceNodeId sourceGroup{};
    std::size_t sourceIndex = 0;
    std::optional<EditorWorkspacePaneTabParentSplit> parentSplit{};
};

struct EditorWorkspacePaneSplit {
    EditorWorkspaceNodeId paneGroup{};
    EditorWorkspaceNodeId split{};
    std::optional<EditorWorkspaceRootChange> vacatedRoot{};
    std::optional<EditorWorkspaceRootChange> occupiedRoot{};
};

// Product roots remain disjoint container boundaries while empty nodes are removed and unrelated
// same-axis branches inside each container are canonicalized. A caller may explicitly identify an
// emptied Pane tree that this transaction detached; every other orphan remains invalid.
[[nodiscard]] auto
NormalizeEditorWorkspaceLayout(EditorWorkspaceLayout& layout,
                               std::span<const EditorWorkspaceNodeId> productRoots,
                               std::span<const EditorWorkspaceNodeId> discardedEmptyPaneTrees = {})
    -> Result<EditorWorkspaceNodeRemap>;

[[nodiscard]] auto EditorWorkspaceSubtreeContainsNode(const EditorWorkspaceLayout& layout,
                                                      EditorWorkspaceNodeId root,
                                                      EditorWorkspaceNodeId candidate)
    -> Result<bool>;

// Layout operations apply to a caller-owned candidate. Discard the candidate after an error;
// structural normalization belongs to the workspace session transaction.
[[nodiscard]] auto ActivateEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                                  EditorWorkspaceNodeId paneGroup,
                                                  const EditorPaneStableKey& pane) -> Result<void>;

[[nodiscard]] auto RemoveEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                                EditorWorkspaceNodeId paneGroup,
                                                const EditorPaneStableKey& pane)
    -> Result<EditorWorkspacePaneTabRemoval>;

[[nodiscard]] auto ExtractEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                                 EditorWorkspaceNodeId sourceGroup,
                                                 const EditorPaneStableKey& pane)
    -> Result<EditorWorkspaceNodeId>;

[[nodiscard]] auto ExtractEditorWorkspacePaneGroup(EditorWorkspaceLayout& layout,
                                                   EditorWorkspaceNodeId sourceGroup)
    -> Result<EditorWorkspaceNodeId>;

[[nodiscard]] auto InsertEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                                EditorWorkspaceNodeId paneGroup,
                                                const EditorPaneStableKey& pane,
                                                std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto
SplitEditorWorkspacePane(EditorWorkspaceLayout& layout, const EditorPaneStableKey& pane,
                         EditorWorkspaceNodeId targetNode, EditorWorkspaceSplitAxis axis,
                         EditorWorkspaceSplitPlacement placement, float firstChildRatio)
    -> Result<EditorWorkspacePaneSplit>;

[[nodiscard]] auto ClearEditorWorkspacePaneTree(EditorWorkspaceLayout& layout,
                                                EditorWorkspaceNodeId root) -> Result<void>;

[[nodiscard]] auto MoveEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                              EditorWorkspaceNodeId paneGroup,
                                              const EditorPaneStableKey& pane,
                                              std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto TransferEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                                  EditorWorkspaceNodeId sourceGroup,
                                                  EditorWorkspaceNodeId destinationGroup,
                                                  const EditorPaneStableKey& pane,
                                                  std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto MergeEditorWorkspacePaneGroups(EditorWorkspaceLayout& layout,
                                                  EditorWorkspaceNodeId sourceGroup,
                                                  EditorWorkspaceNodeId destinationGroup,
                                                  std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto SetEditorWorkspaceSplitRatio(EditorWorkspaceLayout& layout,
                                                EditorWorkspaceNodeId splitNode, float ratio)
    -> Result<void>;

[[nodiscard]] auto
SplitEditorWorkspacePaneTab(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId sourceGroup,
                            const EditorPaneStableKey& pane, EditorWorkspaceNodeId targetNode,
                            EditorWorkspaceSplitAxis axis, EditorWorkspaceSplitPlacement placement,
                            float firstChildRatio) -> Result<EditorWorkspacePaneTabSplit>;

[[nodiscard]] auto
SplitEditorWorkspacePaneGroup(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId sourceGroup,
                              EditorWorkspaceNodeId targetNode, EditorWorkspaceSplitAxis axis,
                              EditorWorkspaceSplitPlacement placement, float firstChildRatio)
    -> Result<EditorWorkspacePaneSplit>;

} // namespace duct::editor
