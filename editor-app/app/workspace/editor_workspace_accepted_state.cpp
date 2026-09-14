#include "editor_workspace_accepted_state.h"

#include "editor_pane_registry.h"
#include "editor_scene_workspace_policy.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor::workspace {

namespace {

[[nodiscard]] auto LogicalRectIsValid(const LogicalRect& rect) noexcept -> bool {
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && rect.width > 0.0F && rect.height > 0.0F;
}

[[nodiscard]] auto SplitRatioIsValid(float ratio) noexcept -> bool {
    return std::isfinite(ratio) && ratio > 0.0F && ratio < 1.0F;
}

[[nodiscard]] auto ResolveNode(std::span<const Node> nodes, NodeId id) -> const Node* {
    if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > nodes.size()) {
        return nullptr;
    }
    const auto& node = nodes[static_cast<std::size_t>(id.Value() - 1U)];
    return node.id == id ? &node : nullptr;
}

[[nodiscard]] auto CollectPaneKeysFromTree(std::span<const Node> nodes, NodeId root)
    -> Result<std::unordered_set<std::string>> {
    if (ResolveNode(nodes, root) == nullptr) {
        return Result<std::unordered_set<std::string>>::Err(
            ErrorCode::InvalidData, "Workspace recovery tree references an unknown root",
            ErrorSubsystem::Editor);
    }

    std::unordered_set<std::string> paneKeys;
    std::unordered_set<std::uint32_t> visited;
    std::vector<NodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!visited.insert(current.Value()).second) {
            return Result<std::unordered_set<std::string>>::Err(
                ErrorCode::InvalidData,
                "Workspace recovery tree contains a cycle or shared subtree",
                ErrorSubsystem::Editor);
        }
        const auto* node = ResolveNode(nodes, current);
        if (node == nullptr) {
            return Result<std::unordered_set<std::string>>::Err(
                ErrorCode::InvalidData, "Workspace recovery tree references an unknown node",
                ErrorSubsystem::Editor);
        }
        if (std::holds_alternative<ViewportLeaf>(node->content)) {
            return Result<std::unordered_set<std::string>>::Err(
                ErrorCode::InvalidData,
                "Workspace floating recovery tree cannot contain a viewport",
                ErrorSubsystem::Editor);
        }
        if (const auto* group = std::get_if<PaneGroup>(&node->content)) {
            if (group->tabs.empty()) {
                return Result<std::unordered_set<std::string>>::Err(
                    ErrorCode::InvalidData, "Workspace recovery pane group must contain a pane",
                    ErrorSubsystem::Editor);
            }
            bool activePaneFound = false;
            for (const auto& pane : group->tabs) {
                if (!paneKeys.insert(pane.value).second) {
                    return Result<std::unordered_set<std::string>>::Err(
                        ErrorCode::InvalidData,
                        "Workspace recovery tree contains a pane more than once",
                        ErrorSubsystem::Editor);
                }
                activePaneFound = activePaneFound || pane == group->activePane;
            }
            if (!activePaneFound) {
                return Result<std::unordered_set<std::string>>::Err(
                    ErrorCode::InvalidData,
                    "Workspace recovery pane group active pane must belong to its tabs",
                    ErrorSubsystem::Editor);
            }
            continue;
        }
        const auto* split = std::get_if<BinarySplit>(&node->content);
        if (split == nullptr || !IsSplitAxis(split->axis) || !SplitRatioIsValid(split->ratio) ||
            split->first == split->second) {
            return Result<std::unordered_set<std::string>>::Err(
                ErrorCode::InvalidData, "Workspace recovery tree contains an invalid split",
                ErrorSubsystem::Editor);
        }
        pending.push_back(split->second);
        pending.push_back(split->first);
    }
    if (visited.size() != nodes.size()) {
        return Result<std::unordered_set<std::string>>::Err(
            ErrorCode::InvalidData, "Workspace recovery tree contains an orphan node",
            ErrorSubsystem::Editor);
    }
    return Result<std::unordered_set<std::string>>::Ok(std::move(paneKeys));
}

[[nodiscard]] auto CollectPaneKeysFromLayoutRoot(const Layout& layout, NodeId root)
    -> Result<std::unordered_set<std::string>> {
    const auto nodes = layout.nodes.Nodes();
    if (ResolveNode(nodes, root) == nullptr) {
        return Result<std::unordered_set<std::string>>::Err(
            ErrorCode::InvalidData,
            "Workspace floating recovery references an unknown visible root",
            ErrorSubsystem::Editor);
    }
    std::unordered_set<std::string> paneKeys;
    std::vector<NodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        const auto* node = ResolveNode(nodes, current);
        if (node == nullptr) {
            return Result<std::unordered_set<std::string>>::Err(
                ErrorCode::InvalidData, "Workspace visible tree references an unknown node",
                ErrorSubsystem::Editor);
        }
        if (const auto* group = std::get_if<PaneGroup>(&node->content)) {
            for (const auto& pane : group->tabs) {
                paneKeys.insert(pane.value);
            }
        } else if (const auto* split = std::get_if<BinarySplit>(&node->content)) {
            pending.push_back(split->second);
            pending.push_back(split->first);
        }
    }
    return Result<std::unordered_set<std::string>>::Ok(std::move(paneKeys));
}

[[nodiscard]] auto ValidateDockedRecovery(const DockedPaneRecovery& recovery, const Layout& layout)
    -> Result<void> {
    const auto nodes = layout.nodes.Nodes();
    for (const auto& candidate : recovery.candidates) {
        if (const auto* tab = std::get_if<TabRecoveryCandidate>(&candidate)) {
            const auto* node = ResolveNode(nodes, tab->paneGroup);
            const auto* group = node == nullptr ? nullptr : std::get_if<PaneGroup>(&node->content);
            if (group == nullptr || tab->tabIndex > group->tabs.size()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Workspace Tab recovery candidate must reference a valid insertion position",
                    ErrorSubsystem::Editor);
            }
            continue;
        }
        if (const auto* container = std::get_if<ContainerRecoveryCandidate>(&candidate)) {
            if (!IsContainer(container->container)) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Workspace Container recovery candidate is invalid",
                                         ErrorSubsystem::Editor);
            }
            continue;
        }
        const auto* split = std::get_if<SplitRecoveryCandidate>(&candidate);
        if (split == nullptr || ResolveNode(nodes, split->targetNode) == nullptr ||
            !IsSplitAxis(split->axis) || !IsSplitPlacement(split->placement) ||
            !SplitRatioIsValid(split->firstChildRatio)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Workspace Split recovery candidate is invalid",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

using PaneKeySet = std::unordered_set<std::string>;
using HiddenPanesByGroup = std::unordered_map<std::uint32_t, PaneKeySet>;

[[nodiscard]] auto CollectVisiblePaneKeys(const Layout& layout) -> PaneKeySet {
    PaneKeySet paneKeys;
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<PaneGroup>(&node.content);
        if (group == nullptr) {
            continue;
        }
        for (const auto& pane : group->tabs) {
            paneKeys.insert(pane.value);
        }
    }
    return paneKeys;
}

[[nodiscard]] auto ValidateHiddenPanes(const AcceptedState& state,
                                       const FrozenPaneRegistry& paneRegistry,
                                       const PaneKeySet& visiblePaneKeys)
    -> Result<HiddenPanesByGroup> {
    PaneKeySet hiddenPaneKeys;
    HiddenPanesByGroup hiddenPanesByGroup;
    for (const auto& hiddenPane : state.hidden.panes) {
        if (paneRegistry.Find(hiddenPane.pane).IsErr()) {
            return Result<HiddenPanesByGroup>::Err(
                ErrorCode::InvalidData, "Workspace hidden state references an unregistered pane",
                ErrorSubsystem::Editor);
        }
        if (!hiddenPaneKeys.insert(hiddenPane.pane.value).second ||
            visiblePaneKeys.contains(hiddenPane.pane.value)) {
            return Result<HiddenPanesByGroup>::Err(
                ErrorCode::InvalidData,
                "Workspace pane must appear exactly once across visible and hidden state",
                ErrorSubsystem::Editor);
        }
        if (const auto* docked = std::get_if<DockedPaneRecovery>(&hiddenPane.recovery)) {
            DUCT_TRY(ValidateDockedRecovery(*docked, state.layout));
            continue;
        }
        const auto* floating = std::get_if<FloatingPaneRecovery>(&hiddenPane.recovery);
        if (floating == nullptr || !floating->group.IsValid()) {
            return Result<HiddenPanesByGroup>::Err(
                ErrorCode::InvalidData,
                "Workspace floating Pane recovery must reference a valid group",
                ErrorSubsystem::Editor);
        }
        hiddenPanesByGroup[floating->group.Value()].insert(hiddenPane.pane.value);
    }
    return Result<HiddenPanesByGroup>::Ok(std::move(hiddenPanesByGroup));
}

[[nodiscard]] auto ValidateFloatingRecoveryGroups(const AcceptedState& state,
                                                  const FrozenPaneRegistry& paneRegistry,
                                                  const HiddenPanesByGroup& hiddenPanesByGroup)
    -> Result<void> {
    std::unordered_set<std::uint32_t> recoveryGroupIds;
    PaneKeySet blueprintPaneKeysAcrossGroups;
    for (const auto& group : state.hidden.floatingGroups) {
        if (!group.id.IsValid() || !recoveryGroupIds.insert(group.id.Value()).second) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Workspace floating recovery group identity is invalid or duplicated",
                ErrorSubsystem::Editor);
        }
        auto blueprintResult =
            CollectPaneKeysFromTree(group.blueprint.nodes.Nodes(), group.blueprint.root);
        if (blueprintResult.IsErr()) {
            return Result<void>::Err(std::move(blueprintResult).TakeError());
        }
        const auto& blueprintPaneKeys = blueprintResult.Unwrap();
        for (const auto& paneKey : blueprintPaneKeys) {
            if (paneRegistry.Find(PaneStableKey{paneKey}).IsErr()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Workspace floating recovery blueprint references an unregistered pane",
                    ErrorSubsystem::Editor);
            }
            if (!blueprintPaneKeysAcrossGroups.insert(paneKey).second) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Workspace pane cannot belong to multiple floating recovery groups",
                    ErrorSubsystem::Editor);
            }
        }

        PaneKeySet visibleGroupPaneKeys;
        if (const auto* stored = std::get_if<StoredFloatingRecoveryPlacement>(&group.placement)) {
            if (!LogicalRectIsValid(stored->logicalRect)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Workspace stored floating recovery rectangle must be finite and positive",
                    ErrorSubsystem::Editor);
            }
        } else {
            const auto* visible = std::get_if<VisibleFloatingRecoveryPlacement>(&group.placement);
            const auto floatingRoot = visible == nullptr
                                          ? state.layout.floatingRoots.end()
                                          : std::ranges::find(state.layout.floatingRoots,
                                                              visible->root, &FloatingRoot::root);
            if (floatingRoot == state.layout.floatingRoots.end()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Workspace visible floating recovery root must belong to the product layout",
                    ErrorSubsystem::Editor);
            }
            auto visiblePaneResult = CollectPaneKeysFromLayoutRoot(state.layout, visible->root);
            if (visiblePaneResult.IsErr()) {
                return Result<void>::Err(std::move(visiblePaneResult).TakeError());
            }
            visibleGroupPaneKeys = std::move(visiblePaneResult).Unwrap();
        }

        const auto hiddenGroup = hiddenPanesByGroup.find(group.id.Value());
        if (hiddenGroup == hiddenPanesByGroup.end() || hiddenGroup->second.empty()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Workspace floating recovery group must own at least one hidden pane",
                ErrorSubsystem::Editor);
        }
        for (const auto& paneKey : blueprintPaneKeys) {
            if (!hiddenGroup->second.contains(paneKey) && !visibleGroupPaneKeys.contains(paneKey)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Workspace floating recovery blueprint contains an unowned pane",
                    ErrorSubsystem::Editor);
            }
        }
        for (const auto& paneKey : hiddenGroup->second) {
            if (!blueprintPaneKeys.contains(paneKey)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Workspace hidden pane is absent from its floating recovery blueprint",
                    ErrorSubsystem::Editor);
            }
        }
        for (const auto& paneKey : visibleGroupPaneKeys) {
            if (!blueprintPaneKeys.contains(paneKey)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Workspace visible floating tree diverges from its recovery blueprint",
                    ErrorSubsystem::Editor);
            }
        }
    }

    for (const auto& [groupId, paneKeys] : hiddenPanesByGroup) {
        if (!paneKeys.empty() && !recoveryGroupIds.contains(groupId)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Workspace hidden Pane references an unknown floating recovery group",
                ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

} // namespace

auto ValidateAcceptedState(const AcceptedState& state, const FrozenPaneRegistry& paneRegistry)
    -> Result<void> {
    DUCT_TRY(ValidateSceneWorkspacePolicy(state.layout, state.anchors, paneRegistry));
    const auto visiblePaneKeys = CollectVisiblePaneKeys(state.layout);
    DUCT_TRY_ASSIGN(auto hiddenPanesByGroup,
                    ValidateHiddenPanes(state, paneRegistry, visiblePaneKeys));
    return ValidateFloatingRecoveryGroups(state, paneRegistry, hiddenPanesByGroup);
}

} // namespace duct::editor::workspace
