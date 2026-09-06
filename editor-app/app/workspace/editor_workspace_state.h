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

class FrozenEditorPaneRegistry;
class EditorWorkspaceNodeRemap;

class EditorWorkspaceNodeId final {
  public:
    constexpr EditorWorkspaceNodeId() noexcept = default;
    explicit constexpr EditorWorkspaceNodeId(std::uint32_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint32_t { return value_; }
    friend constexpr auto operator==(EditorWorkspaceNodeId, EditorWorkspaceNodeId) noexcept
        -> bool = default;

  private:
    std::uint32_t value_ = 0;
};

// Process-local product identity for one native floating Tool Window. It is deliberately
// independent from EditorWorkspaceNodeId (which normalization may remap) and from the platform
// WindowId (which belongs to the backend). The floating tree and placement persist; this runtime
// identity is reassigned when a Workspace Session restores them.
class EditorFloatingWindowId final {
  public:
    constexpr EditorFloatingWindowId() noexcept = default;
    explicit constexpr EditorFloatingWindowId(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator==(EditorFloatingWindowId, EditorFloatingWindowId) noexcept
        -> bool = default;

  private:
    std::uint64_t value_ = 0;
};

enum class EditorWorkspaceSplitAxis : std::uint8_t {
    LeftRight,
    TopBottom,
};

enum class EditorWorkspaceSplitPlacement : std::uint8_t {
    Before,
    After,
};

[[nodiscard]] constexpr auto IsSplitAxis(EditorWorkspaceSplitAxis axis) noexcept -> bool {
    return axis == EditorWorkspaceSplitAxis::LeftRight ||
           axis == EditorWorkspaceSplitAxis::TopBottom;
}

[[nodiscard]] constexpr auto IsSplitPlacement(EditorWorkspaceSplitPlacement placement) noexcept
    -> bool {
    return placement == EditorWorkspaceSplitPlacement::Before ||
           placement == EditorWorkspaceSplitPlacement::After;
}

struct EditorWorkspaceLogicalPoint {
    float x = 0.0F;
    float y = 0.0F;
};

struct EditorWorkspaceLogicalRect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;

    friend auto operator==(const EditorWorkspaceLogicalRect&, const EditorWorkspaceLogicalRect&)
        -> bool = default;
};

struct EditorWorkspaceViewportLeaf {};

struct EditorWorkspacePaneGroup {
    std::vector<EditorPaneStableKey> tabs;
    EditorPaneStableKey activePane;
};

struct EditorWorkspaceBinarySplit {
    EditorWorkspaceSplitAxis axis = EditorWorkspaceSplitAxis::LeftRight;
    EditorWorkspaceNodeId first;
    EditorWorkspaceNodeId second;
    float ratio = 0.5F;
};

using EditorWorkspaceNodeContent =
    std::variant<EditorWorkspaceViewportLeaf, EditorWorkspacePaneGroup, EditorWorkspaceBinarySplit>;

struct EditorWorkspaceNode {
    EditorWorkspaceNodeId id;
    EditorWorkspaceNodeContent content;
};

struct EditorWorkspaceLayout;
struct EditorWorkspacePaneTabSplit;
struct EditorWorkspacePaneTabRemoval;
struct EditorWorkspacePaneSplit;

struct EditorWorkspaceFloatingRoot {
    EditorFloatingWindowId windowId{};
    EditorWorkspaceNodeId root{};
    EditorWorkspaceLogicalRect logicalRect{};

    friend auto operator==(const EditorWorkspaceFloatingRoot&, const EditorWorkspaceFloatingRoot&)
        -> bool = default;
};

class EditorWorkspaceNodeArena final {
  public:
    [[nodiscard]] auto AddNode(EditorWorkspaceNodeContent content) -> Result<EditorWorkspaceNodeId>;
    [[nodiscard]] auto Nodes() const noexcept -> std::span<const EditorWorkspaceNode> {
        return nodes_;
    }

  private:
    friend auto
    NormalizeEditorWorkspaceLayout(EditorWorkspaceLayout& layout,
                                   std::span<const EditorWorkspaceNodeId> productRoots,
                                   std::span<const EditorWorkspaceNodeId> discardedEmptyPaneTrees)
        -> Result<EditorWorkspaceNodeRemap>;
    friend auto ActivateEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                               EditorWorkspaceNodeId paneGroup,
                                               const EditorPaneStableKey& pane) -> Result<void>;
    friend auto RemoveEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                             EditorWorkspaceNodeId paneGroup,
                                             const EditorPaneStableKey& pane)
        -> Result<EditorWorkspacePaneTabRemoval>;
    friend auto ExtractEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                              EditorWorkspaceNodeId sourceGroup,
                                              const EditorPaneStableKey& pane)
        -> Result<EditorWorkspaceNodeId>;
    friend auto ExtractEditorWorkspacePaneGroup(EditorWorkspaceLayout& layout,
                                                EditorWorkspaceNodeId sourceGroup)
        -> Result<EditorWorkspaceNodeId>;
    friend auto InsertEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                             EditorWorkspaceNodeId paneGroup,
                                             const EditorPaneStableKey& pane,
                                             std::size_t destinationIndex) -> Result<void>;
    friend auto
    SplitEditorWorkspacePane(EditorWorkspaceLayout& layout, const EditorPaneStableKey& pane,
                             EditorWorkspaceNodeId targetNode, EditorWorkspaceSplitAxis axis,
                             EditorWorkspaceSplitPlacement placement, float firstChildRatio)
        -> Result<EditorWorkspacePaneSplit>;
    friend auto ClearEditorWorkspacePaneTree(EditorWorkspaceLayout& layout,
                                             EditorWorkspaceNodeId root) -> Result<void>;
    friend auto MoveEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                           EditorWorkspaceNodeId paneGroup,
                                           const EditorPaneStableKey& pane,
                                           std::size_t destinationIndex) -> Result<void>;
    friend auto TransferEditorWorkspacePaneTab(EditorWorkspaceLayout& layout,
                                               EditorWorkspaceNodeId sourceGroup,
                                               EditorWorkspaceNodeId destinationGroup,
                                               const EditorPaneStableKey& pane,
                                               std::size_t destinationIndex) -> Result<void>;
    friend auto MergeEditorWorkspacePaneGroups(EditorWorkspaceLayout& layout,
                                               EditorWorkspaceNodeId sourceGroup,
                                               EditorWorkspaceNodeId destinationGroup,
                                               std::size_t destinationIndex) -> Result<void>;
    friend auto SetEditorWorkspaceSplitRatio(EditorWorkspaceLayout& layout,
                                             EditorWorkspaceNodeId splitNode, float ratio)
        -> Result<void>;
    friend auto
    SplitEditorWorkspacePaneTab(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId sourceGroup,
                                const EditorPaneStableKey& pane, EditorWorkspaceNodeId targetNode,
                                EditorWorkspaceSplitAxis axis,
                                EditorWorkspaceSplitPlacement placement, float firstChildRatio)
        -> Result<EditorWorkspacePaneTabSplit>;
    friend auto
    SplitEditorWorkspacePaneGroup(EditorWorkspaceLayout& layout, EditorWorkspaceNodeId sourceGroup,
                                  EditorWorkspaceNodeId targetNode, EditorWorkspaceSplitAxis axis,
                                  EditorWorkspaceSplitPlacement placement, float firstChildRatio)
        -> Result<EditorWorkspacePaneSplit>;
    [[nodiscard]] auto ResolveNode(EditorWorkspaceNodeId id)
        -> Result<std::reference_wrapper<EditorWorkspaceNode>>;

    std::vector<EditorWorkspaceNode> nodes_;
};

struct EditorWorkspaceLayout {
    std::vector<EditorWorkspaceFloatingRoot> floatingRoots{};
    EditorWorkspaceNodeArena nodes{};
};

[[nodiscard]] auto
ValidateEditorWorkspaceLayout(const EditorWorkspaceLayout& layout,
                              std::span<const EditorWorkspaceNodeId> productRoots,
                              const FrozenEditorPaneRegistry& paneRegistry) -> Result<void>;

} // namespace duct::editor
