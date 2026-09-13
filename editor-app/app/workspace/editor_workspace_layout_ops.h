#pragma once

#include "editor_workspace_state.h"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace duct::editor::workspace {

class NodeRemap final {
  public:
    [[nodiscard]] auto Resolve(NodeId sourceNodeId) const -> Result<NodeId>;

  private:
    explicit NodeRemap(std::vector<NodeId> normalizedNodeIds);

    std::vector<NodeId> normalizedNodeIds_;

    friend auto NormalizeLayout(Layout& layout, std::span<const NodeId> productRoots,
                                std::span<const NodeId> discardedEmptyPaneTrees)
        -> Result<NodeRemap>;
};

struct PaneTabSplit {
    NodeId paneGroup{};
    NodeId split{};
};

struct RootChange {
    NodeId previousRoot{};
    std::optional<NodeId> replacementRoot{};
};

struct PaneTabParentSplit {
    NodeId siblingNode;
    SplitAxis axis = SplitAxis::LeftRight;
    SplitPlacement placement = SplitPlacement::After;
    float firstChildRatio = 0.5F;
};

struct PaneTabRemoval {
    NodeId sourceGroup{};
    std::size_t sourceIndex = 0;
    std::optional<PaneTabParentSplit> parentSplit{};
};

struct PaneSplit {
    NodeId paneGroup{};
    NodeId split{};
    std::optional<RootChange> vacatedRoot{};
    std::optional<RootChange> occupiedRoot{};
};

// Product roots remain disjoint container boundaries while empty nodes are removed and unrelated
// same-axis branches inside each container are canonicalized. A caller may explicitly identify an
// emptied Pane tree that this transaction detached; every other orphan remains invalid.
[[nodiscard]] auto NormalizeLayout(Layout& layout, std::span<const NodeId> productRoots,
                                   std::span<const NodeId> discardedEmptyPaneTrees = {})
    -> Result<NodeRemap>;

[[nodiscard]] auto SubtreeContainsNode(const Layout& layout, NodeId root, NodeId candidate)
    -> Result<bool>;

// Const layout lookups; structural mutation lives in the operations below.
[[nodiscard]] auto FindNode(const Layout& layout, NodeId nodeId) -> const Node*;

[[nodiscard]] auto FindParentSplit(const Layout& layout, NodeId child) -> std::optional<NodeId>;

// Layout operations apply to a caller-owned candidate. Discard the candidate after an error;
// structural normalization belongs to the workspace session transaction.
[[nodiscard]] auto ActivatePaneTab(Layout& layout, NodeId paneGroup, const PaneStableKey& pane)
    -> Result<void>;

[[nodiscard]] auto RemovePaneTab(Layout& layout, NodeId paneGroup, const PaneStableKey& pane)
    -> Result<PaneTabRemoval>;

[[nodiscard]] auto ExtractPaneTab(Layout& layout, NodeId sourceGroup, const PaneStableKey& pane)
    -> Result<NodeId>;

[[nodiscard]] auto ExtractPaneGroup(Layout& layout, NodeId sourceGroup) -> Result<NodeId>;

[[nodiscard]] auto InsertPaneTab(Layout& layout, NodeId paneGroup, const PaneStableKey& pane,
                                 std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto SplitPane(Layout& layout, const PaneStableKey& pane, NodeId targetNode,
                             SplitAxis axis, SplitPlacement placement, float firstChildRatio)
    -> Result<PaneSplit>;

[[nodiscard]] auto ClearPaneTree(Layout& layout, NodeId root) -> Result<void>;

[[nodiscard]] auto MovePaneTab(Layout& layout, NodeId paneGroup, const PaneStableKey& pane,
                               std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto TransferPaneTab(Layout& layout, NodeId sourceGroup, NodeId destinationGroup,
                                   const PaneStableKey& pane, std::size_t destinationIndex)
    -> Result<void>;

[[nodiscard]] auto MergePaneGroups(Layout& layout, NodeId sourceGroup, NodeId destinationGroup,
                                   std::size_t destinationIndex) -> Result<void>;

[[nodiscard]] auto SetSplitRatio(Layout& layout, NodeId splitNode, float ratio) -> Result<void>;

[[nodiscard]] auto SplitPaneTab(Layout& layout, NodeId sourceGroup, const PaneStableKey& pane,
                                NodeId targetNode, SplitAxis axis, SplitPlacement placement,
                                float firstChildRatio) -> Result<PaneTabSplit>;

[[nodiscard]] auto SplitPaneGroup(Layout& layout, NodeId sourceGroup, NodeId targetNode,
                                  SplitAxis axis, SplitPlacement placement, float firstChildRatio)
    -> Result<PaneSplit>;

} // namespace duct::editor::workspace
