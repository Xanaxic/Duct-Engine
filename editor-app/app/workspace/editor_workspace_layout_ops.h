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

    friend auto NormalizeEditorWorkspaceLayout(EditorWorkspaceLayout& layout)
        -> Result<EditorWorkspaceNodeRemap>;
    friend auto NormalizeEditorWorkspaceLayout(
        EditorWorkspaceLayout& layout,
        std::span<const EditorWorkspaceNodeId> preservedSubtreeRoots)
        -> Result<EditorWorkspaceNodeRemap>;
};

struct EditorWorkspacePaneTabSplit {
    EditorWorkspaceNodeId paneGroup;
    EditorWorkspaceNodeId split;
};

struct EditorWorkspacePaneTabParentSplit {
    EditorWorkspaceNodeId siblingNode;
    EditorWorkspaceSplitAxis axis = EditorWorkspaceSplitAxis::LeftRight;
    EditorWorkspaceSplitPlacement placement = EditorWorkspaceSplitPlacement::After;
    float firstChildRatio = 0.5F;
};

struct EditorWorkspacePaneTabRemoval {
    EditorWorkspaceNodeId sourceGroup;
    std::size_t sourceIndex = 0;
    std::optional<EditorWorkspacePaneTabParentSplit> parentSplit;
};

struct EditorWorkspacePaneSplit {
    EditorWorkspaceNodeId paneGroup;
    EditorWorkspaceNodeId split;
};

[[nodiscard]] auto NormalizeEditorWorkspaceLayout(EditorWorkspaceLayout& layout)
    -> Result<EditorWorkspaceNodeRemap>;

// Preserved subtree roots remain product boundaries while empty nodes are removed and unrelated
// same-axis branches are canonicalized.
[[nodiscard]] auto NormalizeEditorWorkspaceLayout(
    EditorWorkspaceLayout& layout,
    std::span<const EditorWorkspaceNodeId> preservedSubtreeRoots)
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

struct EditorWorkspaceSameAxisTilePair {
    EditorWorkspaceNodeId split;
    EditorWorkspaceNodeId leading;
    EditorWorkspaceNodeId trailing;
};

[[nodiscard]] auto FindSameAxisTilePair(const EditorWorkspaceLayout& layout,
                                        EditorWorkspaceNodeId tile, EditorWorkspaceSplitAxis axis)
    -> Result<std::optional<EditorWorkspaceSameAxisTilePair>>;

[[nodiscard]] auto InsertEditorWorkspacePaneIntoSameAxisRun(
    EditorWorkspaceLayout& layout, EditorWorkspaceNodeId sourceGroup,
    const EditorPaneStableKey& pane, EditorWorkspaceNodeId leadingTile,
    EditorWorkspaceNodeId trailingTile, EditorWorkspaceSameAxisRunSlot slot,
    EditorWorkspaceSplitAxis axis, float firstChildRatio, float nestedChildRatio)
    -> Result<EditorWorkspacePaneTabSplit>;

// Moves one intact, bottom-aligned subtree beneath another primary-tree root. The existing
// TopBottom parent is reused so the Bottom Strip height and internal subtree remain unchanged.
[[nodiscard]] auto RelocateEditorWorkspaceBottomStrip(EditorWorkspaceLayout& layout,
                                                      EditorWorkspaceNodeId bottomStripRoot,
                                                      EditorWorkspaceNodeId targetRoot)
    -> Result<void>;

[[nodiscard]] auto SplitEditorWorkspacePaneGroup(EditorWorkspaceLayout& layout,
                                                 EditorWorkspaceNodeId sourceGroup,
                                                 EditorWorkspaceNodeId targetNode,
                                                 EditorWorkspaceSplitAxis axis,
                                                 EditorWorkspaceSplitPlacement placement,
                                                 float firstChildRatio)
    -> Result<EditorWorkspacePaneSplit>;

[[nodiscard]] auto InsertEditorWorkspacePaneGroupIntoSameAxisRun(
    EditorWorkspaceLayout& layout, EditorWorkspaceNodeId sourceGroup,
    EditorWorkspaceNodeId leadingTile, EditorWorkspaceNodeId trailingTile,
    EditorWorkspaceSameAxisRunSlot slot, EditorWorkspaceSplitAxis axis, float firstChildRatio,
    float nestedChildRatio) -> Result<EditorWorkspacePaneSplit>;

} // namespace duct::editor
