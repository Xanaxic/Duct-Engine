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

namespace duct::editor {

namespace {

template <typename Value>
[[nodiscard]] auto InvalidAcceptedState(std::string message) -> Result<Value> {
    return Result<Value>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto LogicalRectIsValid(const EditorWorkspaceLogicalRect& rect) noexcept -> bool {
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && rect.width > 0.0F && rect.height > 0.0F;
}

[[nodiscard]] constexpr auto SplitAxisIsKnown(EditorWorkspaceSplitAxis axis) noexcept -> bool {
    return axis == EditorWorkspaceSplitAxis::LeftRight ||
           axis == EditorWorkspaceSplitAxis::TopBottom;
}

[[nodiscard]] constexpr auto SplitPlacementIsKnown(EditorWorkspaceSplitPlacement placement) noexcept
    -> bool {
    return placement == EditorWorkspaceSplitPlacement::Before ||
           placement == EditorWorkspaceSplitPlacement::After;
}

[[nodiscard]] auto SplitRatioIsValid(float ratio) noexcept -> bool {
    return std::isfinite(ratio) && ratio > 0.0F && ratio < 1.0F;
}

[[nodiscard]] auto ResolveNode(std::span<const EditorWorkspaceNode> nodes, EditorWorkspaceNodeId id)
    -> const EditorWorkspaceNode* {
    if (!id.IsValid() || static_cast<std::size_t>(id.Value()) > nodes.size()) {
        return nullptr;
    }
    const auto& node = nodes[static_cast<std::size_t>(id.Value() - 1U)];
    return node.id == id ? &node : nullptr;
}

[[nodiscard]] auto CollectPaneKeysFromTree(std::span<const EditorWorkspaceNode> nodes,
                                           EditorWorkspaceNodeId root)
    -> Result<std::unordered_set<std::string>> {
    if (ResolveNode(nodes, root) == nullptr) {
        return InvalidAcceptedState<std::unordered_set<std::string>>(
            "Workspace recovery tree references an unknown root");
    }

    std::unordered_set<std::string> paneKeys;
    std::unordered_set<std::uint32_t> visited;
    std::vector<EditorWorkspaceNodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        if (!visited.insert(current.Value()).second) {
            return InvalidAcceptedState<std::unordered_set<std::string>>(
                "Workspace recovery tree contains a cycle or shared subtree");
        }
        const auto* node = ResolveNode(nodes, current);
        if (node == nullptr) {
            return InvalidAcceptedState<std::unordered_set<std::string>>(
                "Workspace recovery tree references an unknown node");
        }
        if (std::holds_alternative<EditorWorkspaceViewportLeaf>(node->content)) {
            return InvalidAcceptedState<std::unordered_set<std::string>>(
                "Workspace floating recovery tree cannot contain a viewport");
        }
        if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node->content)) {
            if (group->tabs.empty()) {
                return InvalidAcceptedState<std::unordered_set<std::string>>(
                    "Workspace recovery pane group must contain a pane");
            }
            bool activePaneFound = false;
            for (const auto& pane : group->tabs) {
                if (!paneKeys.insert(pane.value).second) {
                    return InvalidAcceptedState<std::unordered_set<std::string>>(
                        "Workspace recovery tree contains a pane more than once");
                }
                activePaneFound = activePaneFound || pane == group->activePane;
            }
            if (!activePaneFound) {
                return InvalidAcceptedState<std::unordered_set<std::string>>(
                    "Workspace recovery pane group active pane must belong to its tabs");
            }
            continue;
        }
        const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node->content);
        if (split == nullptr || !SplitAxisIsKnown(split->axis) ||
            !SplitRatioIsValid(split->ratio) || split->first == split->second) {
            return InvalidAcceptedState<std::unordered_set<std::string>>(
                "Workspace recovery tree contains an invalid split");
        }
        pending.push_back(split->second);
        pending.push_back(split->first);
    }
    if (visited.size() != nodes.size()) {
        return InvalidAcceptedState<std::unordered_set<std::string>>(
            "Workspace recovery tree contains an orphan node");
    }
    return Result<std::unordered_set<std::string>>::Ok(std::move(paneKeys));
}

[[nodiscard]] auto CollectPaneKeysFromLayoutRoot(const EditorWorkspaceLayout& layout,
                                                 EditorWorkspaceNodeId root)
    -> Result<std::unordered_set<std::string>> {
    const auto nodes = layout.nodes.Nodes();
    if (ResolveNode(nodes, root) == nullptr) {
        return InvalidAcceptedState<std::unordered_set<std::string>>(
            "Workspace floating recovery references an unknown visible root");
    }
    std::unordered_set<std::string> paneKeys;
    std::vector<EditorWorkspaceNodeId> pending{root};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        const auto* node = ResolveNode(nodes, current);
        if (node == nullptr) {
            return InvalidAcceptedState<std::unordered_set<std::string>>(
                "Workspace visible tree references an unknown node");
        }
        if (const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node->content)) {
            for (const auto& pane : group->tabs) {
                paneKeys.insert(pane.value);
            }
        } else if (const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node->content)) {
            pending.push_back(split->second);
            pending.push_back(split->first);
        }
    }
    return Result<std::unordered_set<std::string>>::Ok(std::move(paneKeys));
}

[[nodiscard]] auto ValidateToolStation(const EditorWorkspaceToolStationState& toolStation)
    -> Result<void> {
    if (const auto* docked =
            std::get_if<EditorWorkspaceDockedToolStationPlacement>(&toolStation.placement)) {
        if (docked->side != EditorWorkspaceToolStationSide::Left &&
            docked->side != EditorWorkspaceToolStationSide::Right) {
            return InvalidAcceptedState<void>("Workspace Tool Station dock side is invalid");
        }
        return Result<void>::Ok();
    }
    const auto* floating =
        std::get_if<EditorWorkspaceFloatingToolStationPlacement>(&toolStation.placement);
    if (floating == nullptr || !LogicalRectIsValid(floating->logicalRect)) {
        return InvalidAcceptedState<void>(
            "Workspace Tool Station floating rectangle must be finite and positive");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateDockedRecovery(const EditorWorkspaceDockedPaneRecovery& recovery,
                                          const EditorWorkspaceLayout& layout) -> Result<void> {
    const auto nodes = layout.nodes.Nodes();
    for (const auto& candidate : recovery.candidates) {
        if (const auto* tab = std::get_if<EditorWorkspaceTabRecoveryCandidate>(&candidate)) {
            const auto* node = ResolveNode(nodes, tab->paneGroup);
            const auto* group =
                node == nullptr ? nullptr : std::get_if<EditorWorkspacePaneGroup>(&node->content);
            if (group == nullptr || tab->tabIndex > group->tabs.size()) {
                return InvalidAcceptedState<void>(
                    "Workspace Tab recovery candidate must reference a valid insertion position");
            }
            continue;
        }
        const auto* split = std::get_if<EditorWorkspaceSplitRecoveryCandidate>(&candidate);
        if (split == nullptr || ResolveNode(nodes, split->targetNode) == nullptr ||
            !SplitAxisIsKnown(split->axis) || !SplitPlacementIsKnown(split->placement) ||
            !SplitRatioIsValid(split->firstChildRatio)) {
            return InvalidAcceptedState<void>("Workspace Split recovery candidate is invalid");
        }
    }
    return Result<void>::Ok();
}

using PaneKeySet = std::unordered_set<std::string>;
using HiddenPanesByGroup = std::unordered_map<std::uint32_t, PaneKeySet>;

[[nodiscard]] auto CollectVisiblePaneKeys(const EditorWorkspaceLayout& layout) -> PaneKeySet {
    PaneKeySet paneKeys;
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.content);
        if (group == nullptr) {
            continue;
        }
        for (const auto& pane : group->tabs) {
            paneKeys.insert(pane.value);
        }
    }
    return paneKeys;
}

[[nodiscard]] auto ValidateHiddenPanes(const EditorWorkspaceAcceptedState& state,
                                       const FrozenEditorPaneRegistry& paneRegistry,
                                       const PaneKeySet& visiblePaneKeys)
    -> Result<HiddenPanesByGroup> {
    PaneKeySet hiddenPaneKeys;
    HiddenPanesByGroup hiddenPanesByGroup;
    for (const auto& hiddenPane : state.hidden.panes) {
        if (paneRegistry.Find(hiddenPane.pane).IsErr()) {
            return InvalidAcceptedState<HiddenPanesByGroup>(
                "Workspace hidden state references an unregistered pane");
        }
        if (!hiddenPaneKeys.insert(hiddenPane.pane.value).second ||
            visiblePaneKeys.contains(hiddenPane.pane.value)) {
            return InvalidAcceptedState<HiddenPanesByGroup>(
                "Workspace pane must appear exactly once across visible and hidden state");
        }
        if (const auto* docked =
                std::get_if<EditorWorkspaceDockedPaneRecovery>(&hiddenPane.recovery)) {
            auto validRecovery = ValidateDockedRecovery(*docked, state.layout);
            if (validRecovery.IsErr()) {
                return Result<HiddenPanesByGroup>::Err(std::move(validRecovery).TakeError());
            }
            continue;
        }
        const auto* floating =
            std::get_if<EditorWorkspaceFloatingPaneRecovery>(&hiddenPane.recovery);
        if (floating == nullptr || !floating->group.IsValid()) {
            return InvalidAcceptedState<HiddenPanesByGroup>(
                "Workspace floating Pane recovery must reference a valid group");
        }
        hiddenPanesByGroup[floating->group.Value()].insert(hiddenPane.pane.value);
    }
    return Result<HiddenPanesByGroup>::Ok(std::move(hiddenPanesByGroup));
}

[[nodiscard]] auto ValidateFloatingRecoveryGroups(const EditorWorkspaceAcceptedState& state,
                                                  const FrozenEditorPaneRegistry& paneRegistry,
                                                  const HiddenPanesByGroup& hiddenPanesByGroup)
    -> Result<void> {
    std::unordered_set<std::uint32_t> recoveryGroupIds;
    PaneKeySet blueprintPaneKeysAcrossGroups;
    for (const auto& group : state.hidden.floatingGroups) {
        if (!group.id.IsValid() || !recoveryGroupIds.insert(group.id.Value()).second) {
            return InvalidAcceptedState<void>(
                "Workspace floating recovery group identity is invalid or duplicated");
        }
        auto blueprintResult =
            CollectPaneKeysFromTree(group.blueprint.nodes.Nodes(), group.blueprint.root);
        if (blueprintResult.IsErr()) {
            return Result<void>::Err(std::move(blueprintResult).TakeError());
        }
        const auto& blueprintPaneKeys = blueprintResult.Unwrap();
        for (const auto& paneKey : blueprintPaneKeys) {
            if (paneRegistry.Find(EditorPaneStableKey{paneKey}).IsErr()) {
                return InvalidAcceptedState<void>(
                    "Workspace floating recovery blueprint references an unregistered pane");
            }
            if (!blueprintPaneKeysAcrossGroups.insert(paneKey).second) {
                return InvalidAcceptedState<void>(
                    "Workspace pane cannot belong to multiple floating recovery groups");
            }
        }

        PaneKeySet visibleGroupPaneKeys;
        if (const auto* stored =
                std::get_if<EditorWorkspaceStoredFloatingRecoveryPlacement>(&group.placement)) {
            if (!LogicalRectIsValid(stored->logicalRect)) {
                return InvalidAcceptedState<void>(
                    "Workspace stored floating recovery rectangle must be finite and positive");
            }
        } else {
            const auto* visible =
                std::get_if<EditorWorkspaceVisibleFloatingRecoveryPlacement>(&group.placement);
            const auto floatingRoot =
                visible == nullptr ? state.layout.floatingRoots.end()
                                   : std::ranges::find(state.layout.floatingRoots, visible->root,
                                                       &EditorWorkspaceFloatingRoot::root);
            if (floatingRoot == state.layout.floatingRoots.end()) {
                return InvalidAcceptedState<void>(
                    "Workspace visible floating recovery root must belong to the product layout");
            }
            auto visiblePaneResult = CollectPaneKeysFromLayoutRoot(state.layout, visible->root);
            if (visiblePaneResult.IsErr()) {
                return Result<void>::Err(std::move(visiblePaneResult).TakeError());
            }
            visibleGroupPaneKeys = std::move(visiblePaneResult).Unwrap();
        }

        const auto hiddenGroup = hiddenPanesByGroup.find(group.id.Value());
        if (hiddenGroup == hiddenPanesByGroup.end() || hiddenGroup->second.empty()) {
            return InvalidAcceptedState<void>(
                "Workspace floating recovery group must own at least one hidden pane");
        }
        for (const auto& paneKey : blueprintPaneKeys) {
            if (!hiddenGroup->second.contains(paneKey) && !visibleGroupPaneKeys.contains(paneKey)) {
                return InvalidAcceptedState<void>(
                    "Workspace floating recovery blueprint contains an unowned pane");
            }
        }
        for (const auto& paneKey : hiddenGroup->second) {
            if (!blueprintPaneKeys.contains(paneKey)) {
                return InvalidAcceptedState<void>(
                    "Workspace hidden pane is absent from its floating recovery blueprint");
            }
        }
        for (const auto& paneKey : visibleGroupPaneKeys) {
            if (!blueprintPaneKeys.contains(paneKey)) {
                return InvalidAcceptedState<void>(
                    "Workspace visible floating tree diverges from its recovery blueprint");
            }
        }
    }

    for (const auto& [groupId, paneKeys] : hiddenPanesByGroup) {
        if (!paneKeys.empty() && !recoveryGroupIds.contains(groupId)) {
            return InvalidAcceptedState<void>(
                "Workspace hidden Pane references an unknown floating recovery group");
        }
    }
    return Result<void>::Ok();
}

} // namespace

auto ValidateEditorWorkspaceAcceptedState(const EditorWorkspaceAcceptedState& state,
                                          const FrozenEditorPaneRegistry& paneRegistry)
    -> Result<void> {
    DUCT_TRY(ValidateEditorWorkspaceLayout(state.layout, paneRegistry));
    DUCT_TRY(ValidateSceneWorkspacePolicy(state.layout, state.anchors, paneRegistry));
    DUCT_TRY(ValidateToolStation(state.toolStation));
    const auto visiblePaneKeys = CollectVisiblePaneKeys(state.layout);
    DUCT_TRY_ASSIGN(auto hiddenPanesByGroup,
                    ValidateHiddenPanes(state, paneRegistry, visiblePaneKeys));
    return ValidateFloatingRecoveryGroups(state, paneRegistry, hiddenPanesByGroup);
}

} // namespace duct::editor
