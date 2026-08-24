#include "editor_workspace_state.h"

#include "editor_pane_registry.h"
#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

template <typename Value> [[nodiscard]] auto InvalidLayout(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] constexpr auto SplitAxisIsValid(EditorWorkspaceSplitAxis axis) noexcept -> bool {
    return axis == EditorWorkspaceSplitAxis::LeftRight ||
           axis == EditorWorkspaceSplitAxis::TopBottom;
}

[[nodiscard]] auto SplitRatioIsValid(float ratio) noexcept -> bool {
    return std::isfinite(ratio) && ratio > 0.0F && ratio < 1.0F;
}

[[nodiscard]] auto ResolveNodeIndex(EditorWorkspaceNodeId id, std::size_t nodeCount)
    -> Result<std::size_t> {
    if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > nodeCount) {
        return InvalidLayout<std::size_t>("Workspace layout references an unknown node");
    }
    return Result<std::size_t>::Ok(static_cast<std::size_t>(id.Value() - 1U));
}

[[nodiscard]] auto ValidatePaneGroup(const EditorWorkspacePaneGroup& group,
                                     const FrozenEditorPaneRegistry& paneRegistry,
                                     std::unordered_set<std::string>& layoutPaneKeys)
    -> Result<void> {
    if (group.tabs.empty()) {
        return InvalidLayout<void>("Workspace pane group must contain at least one pane");
    }

    std::unordered_set<std::string> groupPaneKeys;
    bool activePaneFound = false;
    for (const auto& stableKey : group.tabs) {
        if (!groupPaneKeys.insert(stableKey.value).second) {
            return InvalidLayout<void>("Workspace pane group contains a duplicate stable key");
        }
        if (!layoutPaneKeys.insert(stableKey.value).second) {
            return InvalidLayout<void>(
                "Workspace layout contains a pane stable key more than once");
        }
        if (paneRegistry.Find(stableKey).IsErr()) {
            return InvalidLayout<void>(
                "Workspace layout references a pane stable key that is not registered");
        }
        activePaneFound = activePaneFound || stableKey == group.activePane;
    }
    if (!activePaneFound) {
        return InvalidLayout<void>("Workspace pane group active pane must belong to its tabs");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CountViewportsFromRoot(EditorWorkspaceNodeId root,
                                          std::span<const EditorWorkspaceNode> nodes,
                                          std::vector<bool>& reachedNodes) -> Result<std::size_t> {
    std::vector<EditorWorkspaceNodeId> pending{root};
    std::size_t viewportCount = 0;
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        auto indexResult = ResolveNodeIndex(current, nodes.size());
        if (indexResult.IsErr()) {
            return Result<std::size_t>::Err(std::move(indexResult).TakeError());
        }
        const auto index = indexResult.Unwrap();
        if (reachedNodes[index]) {
            return InvalidLayout<std::size_t>(
                "Workspace node must belong to exactly one product tree");
        }
        reachedNodes[index] = true;

        const auto& content = nodes[index].content;
        if (std::holds_alternative<EditorWorkspaceViewportLeaf>(content)) {
            ++viewportCount;
        } else if (const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&content)) {
            pending.push_back(split->second);
            pending.push_back(split->first);
        }
    }
    return Result<std::size_t>::Ok(viewportCount);
}

} // namespace

auto EditorWorkspaceNodeArena::AddNode(EditorWorkspaceNodeContent content)
    -> Result<EditorWorkspaceNodeId> {
    constexpr auto maximumNodeId = (std::numeric_limits<std::uint32_t>::max)();
    if (nodes_.size() >= static_cast<std::size_t>(maximumNodeId)) {
        return Result<EditorWorkspaceNodeId>::Err(ErrorCode::PoolExhausted,
                                                  "Workspace node identity space is exhausted",
                                                  ErrorSubsystem::Editor);
    }
    const EditorWorkspaceNodeId id{static_cast<std::uint32_t>(nodes_.size() + 1U)};
    nodes_.push_back(EditorWorkspaceNode{.id = id, .content = std::move(content)});
    return Result<EditorWorkspaceNodeId>::Ok(id);
}

auto ValidateEditorWorkspaceLayout(const EditorWorkspaceLayout& layout,
                                   const FrozenEditorPaneRegistry& paneRegistry) -> Result<void> {
    const auto nodes = layout.nodes.Nodes();
    const auto nodeCount = nodes.size();

    std::vector<bool> rootNodes(nodeCount, false);
    const auto markRoot = [&](EditorWorkspaceNodeId root) -> Result<void> {
        auto indexResult = ResolveNodeIndex(root, nodeCount);
        if (indexResult.IsErr()) {
            return Result<void>::Err(std::move(indexResult).TakeError());
        }
        const auto index = indexResult.Unwrap();
        if (rootNodes[index]) {
            return InvalidLayout<void>("Workspace root must be unique");
        }
        rootNodes[index] = true;
        return Result<void>::Ok();
    };

    auto primaryRoot = markRoot(layout.primaryRoot);
    if (primaryRoot.IsErr()) {
        return primaryRoot;
    }
    for (const auto& floatingRoot : layout.floatingRoots) {
        if (!std::isfinite(floatingRoot.logicalRect.x) ||
            !std::isfinite(floatingRoot.logicalRect.y) ||
            !std::isfinite(floatingRoot.logicalRect.width) ||
            !std::isfinite(floatingRoot.logicalRect.height) ||
            floatingRoot.logicalRect.width <= 0.0F || floatingRoot.logicalRect.height <= 0.0F) {
            return InvalidLayout<void>(
                "Workspace floating root logical rectangle must be finite and positive");
        }
        auto marked = markRoot(floatingRoot.root);
        if (marked.IsErr()) {
            return marked;
        }
    }

    std::vector<std::size_t> parentCounts(nodeCount, 0);
    std::unordered_set<std::string> layoutPaneKeys;
    for (const auto& node : nodes) {
        if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.content)) {
            auto validGroup = ValidatePaneGroup(*group, paneRegistry, layoutPaneKeys);
            if (validGroup.IsErr()) {
                return validGroup;
            }
            continue;
        }
        const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.content);
        if (split == nullptr) {
            continue;
        }
        if (!SplitAxisIsValid(split->axis)) {
            return InvalidLayout<void>("Workspace binary split axis is invalid");
        }
        if (!SplitRatioIsValid(split->ratio)) {
            return InvalidLayout<void>(
                "Workspace binary split ratio must be finite and strictly between zero and one");
        }
        if (split->first == split->second) {
            return InvalidLayout<void>("Workspace binary split children must be different nodes");
        }
        for (const auto child : {split->first, split->second}) {
            auto childIndexResult = ResolveNodeIndex(child, nodeCount);
            if (childIndexResult.IsErr()) {
                return Result<void>::Err(std::move(childIndexResult).TakeError());
            }
            auto& parentCount = parentCounts[childIndexResult.Unwrap()];
            ++parentCount;
            if (parentCount > 1U) {
                return InvalidLayout<void>(
                    "Workspace node must have exactly one parent outside the root set");
            }
        }
    }

    for (std::size_t index = 0; index < nodeCount; ++index) {
        const auto expectedParentCount = rootNodes[index] ? 0U : 1U;
        if (parentCounts[index] != expectedParentCount) {
            return InvalidLayout<void>(
                "Workspace node parent relationship does not match the root set");
        }
    }

    std::vector<bool> reachedNodes(nodeCount, false);
    auto primaryViewportCount = CountViewportsFromRoot(layout.primaryRoot, nodes, reachedNodes);
    if (primaryViewportCount.IsErr()) {
        return Result<void>::Err(std::move(primaryViewportCount).TakeError());
    }
    if (primaryViewportCount.Unwrap() != 1U) {
        return InvalidLayout<void>("Workspace primary tree must contain exactly one viewport leaf");
    }
    for (const auto& floatingRoot : layout.floatingRoots) {
        auto floatingViewportCount = CountViewportsFromRoot(floatingRoot.root, nodes, reachedNodes);
        if (floatingViewportCount.IsErr()) {
            return Result<void>::Err(std::move(floatingViewportCount).TakeError());
        }
        if (floatingViewportCount.Unwrap() != 0U) {
            return InvalidLayout<void>("Workspace floating tree cannot contain a viewport leaf");
        }
    }
    if (std::ranges::any_of(reachedNodes, [](bool reached) { return !reached; })) {
        return InvalidLayout<void>("Workspace node must be reachable from a product root");
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
