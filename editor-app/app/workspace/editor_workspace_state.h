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
class WorkspaceNodeRemap;

class WorkspaceNodeId final {
  public:
    constexpr WorkspaceNodeId() noexcept = default;
    explicit constexpr WorkspaceNodeId(std::uint32_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint32_t { return value_; }
    friend constexpr auto operator==(WorkspaceNodeId, WorkspaceNodeId) noexcept
        -> bool = default;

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

enum class WorkspaceSplitAxis : std::uint8_t {
    LeftRight,
    TopBottom,
};

enum class WorkspaceSplitPlacement : std::uint8_t {
    Before,
    After,
};

[[nodiscard]] constexpr auto IsSplitAxis(WorkspaceSplitAxis axis) noexcept -> bool {
    return axis == WorkspaceSplitAxis::LeftRight ||
           axis == WorkspaceSplitAxis::TopBottom;
}

[[nodiscard]] constexpr auto IsSplitPlacement(WorkspaceSplitPlacement placement) noexcept
    -> bool {
    return placement == WorkspaceSplitPlacement::Before ||
           placement == WorkspaceSplitPlacement::After;
}

struct WorkspaceLogicalPoint {
    float x = 0.0F;
    float y = 0.0F;
};

struct WorkspaceLogicalRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;

    friend auto operator==(const WorkspaceLogicalRect&, const WorkspaceLogicalRect&)
        -> bool = default;
};

struct WorkspaceViewportLeaf {};

struct WorkspacePaneGroup {
    std::vector<PaneStableKey> tabs;
    PaneStableKey activePane;
};

struct WorkspaceBinarySplit {
    WorkspaceSplitAxis axis = WorkspaceSplitAxis::LeftRight;
    WorkspaceNodeId first;
    WorkspaceNodeId second;
    float ratio = 0.5F;
};

using WorkspaceNodeContent =
    std::variant<WorkspaceViewportLeaf, WorkspacePaneGroup, WorkspaceBinarySplit>;

struct WorkspaceNode {
    WorkspaceNodeId id;
    WorkspaceNodeContent content;
};

struct WorkspaceLayout;
struct WorkspacePaneTabSplit;
struct WorkspacePaneTabRemoval;
struct WorkspacePaneSplit;

struct WorkspaceFloatingRoot {
    FloatingWindowId windowId{};
    WorkspaceNodeId root{};
    WorkspaceLogicalRect logicalRect{};

    friend auto operator==(const WorkspaceFloatingRoot&, const WorkspaceFloatingRoot&)
        -> bool = default;
};

class WorkspaceNodeArena final {
  public:
    [[nodiscard]] auto AddNode(WorkspaceNodeContent content) -> Result<WorkspaceNodeId>;
    [[nodiscard]] auto Nodes() const noexcept -> std::span<const WorkspaceNode> {
        return nodes_;
    }

  private:
    friend auto
    NormalizeWorkspaceLayout(WorkspaceLayout& layout,
                                   std::span<const WorkspaceNodeId> productRoots,
                                   std::span<const WorkspaceNodeId> discardedEmptyPaneTrees)
        -> Result<WorkspaceNodeRemap>;
    friend auto ActivateWorkspacePaneTab(WorkspaceLayout& layout,
                                               WorkspaceNodeId paneGroup,
                                               const PaneStableKey& pane) -> Result<void>;
    friend auto RemoveWorkspacePaneTab(WorkspaceLayout& layout,
                                             WorkspaceNodeId paneGroup,
                                             const PaneStableKey& pane)
        -> Result<WorkspacePaneTabRemoval>;
    friend auto ExtractWorkspacePaneTab(WorkspaceLayout& layout,
                                              WorkspaceNodeId sourceGroup,
                                              const PaneStableKey& pane)
        -> Result<WorkspaceNodeId>;
    friend auto ExtractWorkspacePaneGroup(WorkspaceLayout& layout,
                                                WorkspaceNodeId sourceGroup)
        -> Result<WorkspaceNodeId>;
    friend auto InsertWorkspacePaneTab(WorkspaceLayout& layout,
                                             WorkspaceNodeId paneGroup,
                                             const PaneStableKey& pane,
                                             std::size_t destinationIndex) -> Result<void>;
    friend auto
    SplitWorkspacePane(WorkspaceLayout& layout, const PaneStableKey& pane,
                             WorkspaceNodeId targetNode, WorkspaceSplitAxis axis,
                             WorkspaceSplitPlacement placement, float firstChildRatio)
        -> Result<WorkspacePaneSplit>;
    friend auto ClearWorkspacePaneTree(WorkspaceLayout& layout,
                                             WorkspaceNodeId root) -> Result<void>;
    friend auto MoveWorkspacePaneTab(WorkspaceLayout& layout,
                                           WorkspaceNodeId paneGroup,
                                           const PaneStableKey& pane,
                                           std::size_t destinationIndex) -> Result<void>;
    friend auto TransferWorkspacePaneTab(WorkspaceLayout& layout,
                                               WorkspaceNodeId sourceGroup,
                                               WorkspaceNodeId destinationGroup,
                                               const PaneStableKey& pane,
                                               std::size_t destinationIndex) -> Result<void>;
    friend auto MergeWorkspacePaneGroups(WorkspaceLayout& layout,
                                               WorkspaceNodeId sourceGroup,
                                               WorkspaceNodeId destinationGroup,
                                               std::size_t destinationIndex) -> Result<void>;
    friend auto SetWorkspaceSplitRatio(WorkspaceLayout& layout,
                                             WorkspaceNodeId splitNode, float ratio)
        -> Result<void>;
    friend auto
    SplitWorkspacePaneTab(WorkspaceLayout& layout, WorkspaceNodeId sourceGroup,
                                const PaneStableKey& pane, WorkspaceNodeId targetNode,
                                WorkspaceSplitAxis axis,
                                WorkspaceSplitPlacement placement, float firstChildRatio)
        -> Result<WorkspacePaneTabSplit>;
    friend auto
    SplitWorkspacePaneGroup(WorkspaceLayout& layout, WorkspaceNodeId sourceGroup,
                                  WorkspaceNodeId targetNode, WorkspaceSplitAxis axis,
                                  WorkspaceSplitPlacement placement, float firstChildRatio)
        -> Result<WorkspacePaneSplit>;
    [[nodiscard]] auto ResolveNode(WorkspaceNodeId id)
        -> Result<std::reference_wrapper<WorkspaceNode>>;

    std::vector<WorkspaceNode> nodes_;
};

struct WorkspaceLayout {
    std::vector<WorkspaceFloatingRoot> floatingRoots{};
    WorkspaceNodeArena nodes{};
};

[[nodiscard]] auto
ValidateWorkspaceLayout(const WorkspaceLayout& layout,
                              std::span<const WorkspaceNodeId> productRoots,
                              const FrozenPaneRegistry& paneRegistry) -> Result<void>;

} // namespace duct::editor
