#pragma once

#include "editor_pane_identity.h"
#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <variant>
#include <vector>

namespace duct::editor {
class FrozenPaneRegistry;
}

namespace duct::editor::workspace {

class NodeRemap;

class NodeId final {
  public:
    constexpr NodeId() noexcept = default;
    explicit constexpr NodeId(std::uint32_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint32_t { return value_; }
    friend constexpr auto operator==(NodeId, NodeId) noexcept -> bool = default;

  private:
    std::uint32_t value_ = 0;
};

// Process-local product identity for one native floating Tool Window. It is deliberately
// independent from WorkspaceNodeId (which normalization may remap) and from the platform
// WindowId (which belongs to the backend). The floating tree and placement persist; this runtime
// identity is reassigned when a Workspace Session restores them.
class FloatingWindowId final {
  public:
    constexpr FloatingWindowId() noexcept = default;
    explicit constexpr FloatingWindowId(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator==(FloatingWindowId, FloatingWindowId) noexcept
        -> bool = default;

  private:
    std::uint64_t value_ = 0;
};

enum class SplitAxis : std::uint8_t {
    LeftRight,
    TopBottom,
};

enum class SplitPlacement : std::uint8_t {
    Before,
    After,
};

[[nodiscard]] constexpr auto IsSplitAxis(SplitAxis axis) noexcept -> bool {
    return axis == SplitAxis::LeftRight || axis == SplitAxis::TopBottom;
}

[[nodiscard]] constexpr auto IsSplitPlacement(SplitPlacement placement) noexcept -> bool {
    return placement == SplitPlacement::Before || placement == SplitPlacement::After;
}

struct LogicalPoint {
    float x = 0.0F;
    float y = 0.0F;
};

struct LogicalRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;

    friend auto operator==(const LogicalRect&, const LogicalRect&) -> bool = default;
};

struct ViewportLeaf {};

struct PaneGroup {
    std::vector<PaneStableKey> tabs;
    PaneStableKey activePane;
};

struct BinarySplit {
    SplitAxis axis = SplitAxis::LeftRight;
    NodeId first;
    NodeId second;
    float ratio = 0.5F;
};

using NodeContent = std::variant<ViewportLeaf, PaneGroup, BinarySplit>;

struct Node {
    NodeId id;
    NodeContent content;
};

struct Layout;
struct PaneTabSplit;
struct PaneTabRemoval;
struct PaneSplit;

struct FloatingRoot {
    FloatingWindowId windowId{};
    NodeId root{};
    LogicalRect logicalRect{};

    friend auto operator==(const FloatingRoot&, const FloatingRoot&) -> bool = default;
};

class NodeArena final {
  public:
    [[nodiscard]] auto AddNode(NodeContent content) -> Result<NodeId>;
    [[nodiscard]] auto Nodes() const noexcept -> std::span<const Node> { return nodes_; }

  private:
    friend auto NormalizeLayout(Layout& layout, std::span<const NodeId> productRoots,
                                std::span<const NodeId> discardedEmptyPaneTrees)
        -> Result<NodeRemap>;
    friend auto ActivatePaneTab(Layout& layout, NodeId paneGroup, const PaneStableKey& pane)
        -> Result<void>;
    friend auto RemovePaneTab(Layout& layout, NodeId paneGroup, const PaneStableKey& pane)
        -> Result<PaneTabRemoval>;
    friend auto ExtractPaneTab(Layout& layout, NodeId sourceGroup, const PaneStableKey& pane)
        -> Result<NodeId>;
    friend auto ExtractPaneGroup(Layout& layout, NodeId sourceGroup) -> Result<NodeId>;
    friend auto InsertPaneTab(Layout& layout, NodeId paneGroup, const PaneStableKey& pane,
                              std::size_t destinationIndex) -> Result<void>;
    friend auto SplitPane(Layout& layout, const PaneStableKey& pane, NodeId targetNode,
                          SplitAxis axis, SplitPlacement placement, float firstChildRatio)
        -> Result<PaneSplit>;
    friend auto ClearPaneTree(Layout& layout, NodeId root) -> Result<void>;
    friend auto MovePaneTab(Layout& layout, NodeId paneGroup, const PaneStableKey& pane,
                            std::size_t destinationIndex) -> Result<void>;
    friend auto TransferPaneTab(Layout& layout, NodeId sourceGroup, NodeId destinationGroup,
                                const PaneStableKey& pane, std::size_t destinationIndex)
        -> Result<void>;
    friend auto MergePaneGroups(Layout& layout, NodeId sourceGroup, NodeId destinationGroup,
                                std::size_t destinationIndex) -> Result<void>;
    friend auto SetSplitRatio(Layout& layout, NodeId splitNode, float ratio) -> Result<void>;
    friend auto SplitPaneTab(Layout& layout, NodeId sourceGroup, const PaneStableKey& pane,
                             NodeId targetNode, SplitAxis axis, SplitPlacement placement,
                             float firstChildRatio) -> Result<PaneTabSplit>;
    friend auto SplitPaneGroup(Layout& layout, NodeId sourceGroup, NodeId targetNode,
                               SplitAxis axis, SplitPlacement placement, float firstChildRatio)
        -> Result<PaneSplit>;
    [[nodiscard]] auto ResolveNode(NodeId id) -> Result<std::reference_wrapper<Node>>;

    std::vector<Node> nodes_;
};

struct Layout {
    std::vector<FloatingRoot> floatingRoots{};
    NodeArena nodes{};
};

[[nodiscard]] auto ValidateLayout(const Layout& layout, std::span<const NodeId> productRoots,
                                  const FrozenPaneRegistry& paneRegistry) -> Result<void>;

} // namespace duct::editor::workspace
