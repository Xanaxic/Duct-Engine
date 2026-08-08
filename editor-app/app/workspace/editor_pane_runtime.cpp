#include "editor_pane_runtime.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace duct::editor {

namespace {

template <typename T> [[nodiscard]] auto InvalidData(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

template <typename T> [[nodiscard]] auto InvalidState(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto FindPane(EditorPaneRuntimeState& state, EditorPaneInstanceId id)
    -> EditorPaneInstanceState* {
    const auto found =
        std::ranges::find_if(state.panes, [id](const auto& pane) { return pane.id == id; });
    return found == state.panes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindPane(const EditorPaneRuntimeState& state, EditorPaneInstanceId id)
    -> const EditorPaneInstanceState* {
    const auto found =
        std::ranges::find_if(state.panes, [id](const auto& pane) { return pane.id == id; });
    return found == state.panes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindPane(const EditorPaneRuntimeState& state, dgui::DguiDockPaneId id)
    -> const EditorPaneInstanceState* {
    const auto found =
        std::ranges::find_if(state.panes, [id](const auto& pane) { return pane.dockPane == id; });
    return found == state.panes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindNode(const dgui::DguiDockTopologySnapshot& topology,
                            dgui::DguiDockSemanticNodeId id) -> const dgui::DguiDockSemanticNode* {
    const auto found =
        std::ranges::find_if(topology.nodes, [id](const auto& node) { return node.id == id; });
    return found == topology.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindParent(const dgui::DguiDockTopologySnapshot& topology,
                              dgui::DguiDockSemanticNodeId child)
    -> const dgui::DguiDockSemanticNode* {
    const auto found = std::ranges::find_if(topology.nodes, [child](const auto& node) {
        const auto* split = std::get_if<dgui::DguiDockSplitNode>(&node.content);
        return split != nullptr && (split->firstChild == child || split->secondChild == child);
    });
    return found == topology.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindDockPane(const dgui::DguiDockTopologySnapshot& topology,
                                dgui::DguiDockPaneId id) -> const dgui::DguiDockPaneTopology* {
    const auto found =
        std::ranges::find_if(topology.panes, [id](const auto& pane) { return pane.id == id; });
    return found == topology.panes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FirstPaneInSubtree(const dgui::DguiDockTopologySnapshot& topology,
                                      dgui::DguiDockSemanticNodeId node)
    -> std::optional<dgui::DguiDockPaneId> {
    const auto* item = FindNode(topology, node);
    if (item == nullptr) {
        return std::nullopt;
    }
    if (const auto* leaf = std::get_if<dgui::DguiDockLeafNode>(&item->content)) {
        return leaf->tabs.empty() ? std::nullopt
                                  : std::optional<dgui::DguiDockPaneId>{leaf->tabs.front()};
    }
    const auto& split = std::get<dgui::DguiDockSplitNode>(item->content);
    auto first = FirstPaneInSubtree(topology, split.firstChild);
    return first.has_value() ? first : FirstPaneInSubtree(topology, split.secondChild);
}

[[nodiscard]] auto SubtreeContainsNode(const dgui::DguiDockTopologySnapshot& topology,
                                       dgui::DguiDockSemanticNodeId root,
                                       dgui::DguiDockSemanticNodeId candidate) -> bool {
    if (root == candidate) {
        return true;
    }
    const auto* node = FindNode(topology, root);
    const auto* split =
        node != nullptr ? std::get_if<dgui::DguiDockSplitNode>(&node->content) : nullptr;
    return split != nullptr && (SubtreeContainsNode(topology, split->firstChild, candidate) ||
                                SubtreeContainsNode(topology, split->secondChild, candidate));
}

[[nodiscard]] auto BasicAnchorValid(const EditorDockReturnAnchor& anchor) noexcept -> bool {
    const bool tab = anchor.placement == EditorDockPlacementRelative::Tab;
    return anchor.workspace.IsValid() && anchor.parentNode.IsValid() &&
           std::isfinite(anchor.splitRatio) && anchor.splitRatio > 0.0F &&
           anchor.splitRatio < 1.0F &&
           ((tab && anchor.splitDirection == EditorDockSplitDirection::None) ||
            (!tab && anchor.splitDirection != EditorDockSplitDirection::None));
}

[[nodiscard]] auto ValidateState(const EditorPaneCatalog& catalog,
                                 const EditorPaneRuntimeState& state) -> Result<void> {
    if (state.panes.empty()) {
        return InvalidData<void>("Editor pane runtime requires at least one pane instance");
    }
    std::unordered_set<EditorPaneInstanceId> paneIds;
    std::unordered_set<dgui::DguiDockPaneId> dockPaneIds;
    std::set<std::tuple<EditorWorkspaceInstanceId, EditorPaneKind>> singletonInstances;
    std::unordered_map<dgui::DguiDockHostId, EditorWindowHostId> dockWindows;
    for (const auto& pane : state.panes) {
        auto definition = catalog.Definition(pane.kind);
        auto supported = catalog.SupportsWorkspace(pane.kind, pane.workspaceKind);
        if (definition.IsErr()) {
            return Result<void>::Err(std::move(definition).TakeError());
        }
        if (supported.IsErr()) {
            return Result<void>::Err(std::move(supported).TakeError());
        }
        const bool hasWindow = pane.windowHost.has_value() && pane.windowHost->IsValid();
        const bool hasDock = pane.dockHost.has_value() && pane.dockHost->IsValid();
        if (!pane.id.IsValid() || !pane.workspace.IsValid() || !pane.dockPane.IsValid() ||
            !supported.Unwrap() || !paneIds.insert(pane.id).second ||
            !dockPaneIds.insert(pane.dockPane).second || hasWindow != hasDock ||
            pane.open != hasWindow ||
            (pane.kind != EditorPaneKind::Toolbox && !pane.toolboxContextDeckExpanded) ||
            (pane.returnAnchor.has_value() && !BasicAnchorValid(*pane.returnAnchor))) {
            return InvalidData<void>(
                "Editor pane instances require unique IDs and consistent open ownership");
        }
        if (definition.Unwrap().get().multiplicity == EditorPaneMultiplicity::SinglePerWorkspace &&
            !singletonInstances.emplace(pane.workspace, pane.kind).second) {
            return InvalidData<void>(
                "A single-per-workspace pane kind cannot have duplicate instances");
        }
        if (pane.open) {
            const auto [found, inserted] = dockWindows.emplace(*pane.dockHost, *pane.windowHost);
            if (!inserted && found->second != *pane.windowHost) {
                return InvalidData<void>(
                    "One pane dock host cannot belong to multiple window hosts");
            }
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CaptureAnchor(const EditorPaneRuntimeState& state,
                                 const EditorPaneInstanceState& pane,
                                 const dgui::DguiDockTopologySnapshot& topology)
    -> Result<EditorDockReturnAnchor> {
    auto valid = dgui::ValidateDguiDockTopology(topology);
    if (valid.IsErr()) {
        return Result<EditorDockReturnAnchor>::Err(std::move(valid).TakeError());
    }
    if (!pane.open || pane.dockHost != topology.host) {
        return InvalidData<EditorDockReturnAnchor>(
            "Stable pane dock commit does not match current pane ownership");
    }
    const auto* dockPane = FindDockPane(topology, pane.dockPane);
    if (dockPane == nullptr || !dockPane->docked || dockPane->rawFloating ||
        !dockPane->semanticNode.has_value()) {
        return InvalidData<EditorDockReturnAnchor>(
            "Stable pane dock commit requires a docked non-floating pane");
    }
    const auto* node = FindNode(topology, *dockPane->semanticNode);
    const auto* leaf =
        node != nullptr ? std::get_if<dgui::DguiDockLeafNode>(&node->content) : nullptr;
    if (leaf == nullptr) {
        return InvalidData<EditorDockReturnAnchor>(
            "Stable pane dock commit requires semantic leaf membership");
    }
    const auto tab = std::ranges::find(leaf->tabs, pane.dockPane);
    if (tab == leaf->tabs.end()) {
        return InvalidData<EditorDockReturnAnchor>(
            "Stable pane dock commit lost pane tab membership");
    }
    const std::size_t tabIndex = static_cast<std::size_t>(std::distance(leaf->tabs.begin(), tab));
    EditorDockReturnAnchor anchor{
        .workspace = pane.workspace,
        .parentNode = node->id,
        .splitDirection = EditorDockSplitDirection::None,
        .placement = EditorDockPlacementRelative::Tab,
        .splitRatio = 0.5F,
        .tabIndex = tabIndex,
    };
    if (leaf->tabs.size() > 1) {
        const std::size_t siblingIndex = tabIndex > 0 ? tabIndex - 1 : tabIndex + 1;
        const auto* sibling = FindPane(state, leaf->tabs[siblingIndex]);
        if (sibling == nullptr) {
            return InvalidData<EditorDockReturnAnchor>(
                "Stable pane tab sibling is not owned by the pane runtime");
        }
        anchor.sibling = sibling->id;
        return Result<EditorDockReturnAnchor>::Ok(std::move(anchor));
    }

    const auto* parent = FindParent(topology, node->id);
    const auto* split =
        parent != nullptr ? std::get_if<dgui::DguiDockSplitNode>(&parent->content) : nullptr;
    if (split == nullptr) {
        return Result<EditorDockReturnAnchor>::Ok(std::move(anchor));
    }
    const bool first = split->firstChild == node->id;
    const auto siblingPane =
        FirstPaneInSubtree(topology, first ? split->secondChild : split->firstChild);
    if (siblingPane.has_value()) {
        const auto* sibling = FindPane(state, *siblingPane);
        if (sibling == nullptr) {
            return InvalidData<EditorDockReturnAnchor>(
                "Stable pane split sibling is not owned by the pane runtime");
        }
        anchor.sibling = sibling->id;
    }
    anchor.parentNode = parent->id;
    anchor.splitDirection = split->axis == dgui::DguiDockSplitAxis::Horizontal
                                ? EditorDockSplitDirection::Horizontal
                                : EditorDockSplitDirection::Vertical;
    anchor.placement =
        first ? EditorDockPlacementRelative::Before : EditorDockPlacementRelative::After;
    anchor.splitRatio = first ? split->splitRatio : 1.0F - split->splitRatio;
    return Result<EditorDockReturnAnchor>::Ok(std::move(anchor));
}

[[nodiscard]] auto AnchorValidInTopology(const EditorPaneRuntimeState& state,
                                         const EditorDockReturnAnchor& anchor,
                                         EditorWorkspaceInstanceId workspace,
                                         const dgui::DguiDockTopologySnapshot& topology) -> bool {
    if (!BasicAnchorValid(anchor) || anchor.workspace != workspace) {
        return false;
    }
    const auto* node = FindNode(topology, anchor.parentNode);
    if (node == nullptr) {
        return false;
    }
    if (anchor.placement == EditorDockPlacementRelative::Tab) {
        const auto* leaf = std::get_if<dgui::DguiDockLeafNode>(&node->content);
        if (leaf == nullptr || anchor.tabIndex > leaf->tabs.size()) {
            return false;
        }
        if (!anchor.sibling.has_value()) {
            return true;
        }
        const auto* sibling = FindPane(state, *anchor.sibling);
        return sibling != nullptr &&
               std::ranges::find(leaf->tabs, sibling->dockPane) != leaf->tabs.end();
    }
    const auto* split = std::get_if<dgui::DguiDockSplitNode>(&node->content);
    const auto expectedAxis = anchor.splitDirection == EditorDockSplitDirection::Horizontal
                                  ? dgui::DguiDockSplitAxis::Horizontal
                                  : dgui::DguiDockSplitAxis::Vertical;
    if (split == nullptr || split->axis != expectedAxis || !anchor.sibling.has_value()) {
        return false;
    }
    const auto* sibling = FindPane(state, *anchor.sibling);
    const auto* siblingDock =
        sibling != nullptr ? FindDockPane(topology, sibling->dockPane) : nullptr;
    return siblingDock != nullptr && siblingDock->semanticNode.has_value() &&
           SubtreeContainsNode(topology, node->id, *siblingDock->semanticNode);
}

} // namespace

auto EditorPaneRuntime::Create(EditorPaneCatalog catalog, EditorPaneRuntimeState initialState)
    -> Result<EditorPaneRuntime> {
    auto valid = ValidateState(catalog, initialState);
    if (valid.IsErr()) {
        return Result<EditorPaneRuntime>::Err(std::move(valid).TakeError());
    }
    return Result<EditorPaneRuntime>::Ok(
        EditorPaneRuntime(std::move(catalog), std::move(initialState)));
}

auto EditorPaneRuntime::RecordStableDockCommit(EditorPaneInstanceId pane,
                                               const dgui::DguiDockTopologySnapshot& topology)
    -> Result<void> {
    if (normalizationState_ != EditorRawFloatingNormalizationState::Idle) {
        return InvalidState<void>("Stable dock commits are blocked during pane normalization");
    }
    auto* instance = FindPane(state_, pane);
    if (instance == nullptr) {
        return InvalidData<void>("Stable dock commit references an unknown pane instance");
    }
    auto anchor = CaptureAnchor(state_, *instance, topology);
    if (anchor.IsErr()) {
        return Result<void>::Err(std::move(anchor).TakeError());
    }
    instance->returnAnchor = std::move(anchor).Unwrap();
    return Result<void>::Ok();
}

auto EditorPaneRuntime::ResolveReturnAnchor(
    EditorPaneInstanceId pane, EditorWorkspaceInstanceId targetWorkspace,
    EditorWorkspaceKind targetWorkspaceKind,
    const dgui::DguiDockTopologySnapshot& currentTopology) const
    -> Result<EditorPaneReturnResolution> {
    auto valid = dgui::ValidateDguiDockTopology(currentTopology);
    if (valid.IsErr()) {
        return Result<EditorPaneReturnResolution>::Err(std::move(valid).TakeError());
    }
    const auto* instance = FindPane(state_, pane);
    if (instance == nullptr || !targetWorkspace.IsValid()) {
        return InvalidData<EditorPaneReturnResolution>(
            "Pane return requires a known pane and valid target workspace");
    }
    auto definition = catalog_.Definition(instance->kind);
    auto placement = catalog_.Placement(instance->kind, targetWorkspaceKind);
    if (definition.IsErr()) {
        return Result<EditorPaneReturnResolution>::Err(std::move(definition).TakeError());
    }
    if (placement.IsErr()) {
        return Result<EditorPaneReturnResolution>::Err(std::move(placement).TakeError());
    }
    if (definition.Unwrap().get().returnAnchorPolicy ==
            EditorPaneReturnAnchorPolicy::PreviousDockOrPreset &&
        instance->returnAnchor.has_value() &&
        AnchorValidInTopology(state_, *instance->returnAnchor, targetWorkspace, currentTopology)) {
        return Result<EditorPaneReturnResolution>::Ok({.anchor = *instance->returnAnchor});
    }
    const auto reason = instance->returnAnchor.has_value()
                            ? EditorPaneRecoveryReason::InvalidReturnAnchor
                            : EditorPaneRecoveryReason::MissingReturnAnchor;
    return Result<EditorPaneReturnResolution>::Ok({
        .anchor = {.workspace = targetWorkspace,
                   .parentNode = placement.Unwrap().semanticNode,
                   .splitDirection = EditorDockSplitDirection::None,
                   .placement = EditorDockPlacementRelative::Tab,
                   .splitRatio = 0.5F,
                   .tabIndex = placement.Unwrap().tabIndex},
        .usedPreset = true,
        .recoveryReason = reason,
    });
}

auto EditorPaneRuntime::ClosePane(EditorPaneInstanceId pane, EditorWindowHostKind hostKind,
                                  const dgui::DguiDockTopologySnapshot& topology)
    -> Result<EditorPaneRuntimeMutation> {
    if (normalizationState_ != EditorRawFloatingNormalizationState::Idle) {
        return InvalidState<EditorPaneRuntimeMutation>(
            "Pane close is blocked during raw-floating normalization");
    }
    auto* instance = FindPane(state_, pane);
    if (instance == nullptr || !instance->open || instance->dockHost != topology.host) {
        return InvalidData<EditorPaneRuntimeMutation>(
            "Pane close requires an open pane in the supplied dock host");
    }
    auto definition = catalog_.Definition(instance->kind);
    if (definition.IsErr()) {
        return Result<EditorPaneRuntimeMutation>::Err(std::move(definition).TakeError());
    }
    if (!definition.Unwrap().get().canClose) {
        return InvalidData<EditorPaneRuntimeMutation>("Pane definition does not allow close");
    }
    EditorDockReturnAnchor anchor;
    const auto* observedPane = FindDockPane(topology, instance->dockPane);
    if (observedPane != nullptr && observedPane->rawFloating && !observedPane->docked) {
        if (!instance->returnAnchor.has_value() || !BasicAnchorValid(*instance->returnAnchor)) {
            return InvalidData<EditorPaneRuntimeMutation>(
                "Raw-floating pane close requires its last stable dock anchor");
        }
        anchor = *instance->returnAnchor;
    } else {
        auto captured = CaptureAnchor(state_, *instance, topology);
        if (captured.IsErr()) {
            return Result<EditorPaneRuntimeMutation>::Err(std::move(captured).TakeError());
        }
        anchor = std::move(captured).Unwrap();
    }
    auto removed = dgui::RemoveDguiDockPane(topology, instance->dockPane);
    if (removed.IsErr()) {
        return Result<EditorPaneRuntimeMutation>::Err(std::move(removed).TakeError());
    }
    const auto sourceWindow = *instance->windowHost;
    const auto sourceDock = *instance->dockHost;
    instance->returnAnchor = std::move(anchor);
    instance->open = false;
    instance->windowHost.reset();
    instance->dockHost.reset();

    EditorPaneRuntimeMutation mutation;
    if (hostKind == EditorWindowHostKind::Tool &&
        dgui::ClassifyDguiDockHost(removed.Unwrap().next) ==
            dgui::DguiDockHostClassification::Empty) {
        mutation.effects.emplace_back(
            EditorDestroyPaneToolHostEffect{.windowHost = sourceWindow, .dockHost = sourceDock});
    } else {
        mutation.effects.emplace_back(
            EditorApplyPaneDockTopologyEffect{.topology = std::move(removed).Unwrap().next});
    }
    mutation.effects.emplace_back(EditorPersistPaneLayoutEffect{});
    return Result<EditorPaneRuntimeMutation>::Ok(std::move(mutation));
}

auto EditorPaneRuntime::SetToolboxContextDeckExpanded(EditorPaneInstanceId pane, bool expanded)
    -> Result<EditorPaneRuntimeMutation> {
    if (normalizationState_ != EditorRawFloatingNormalizationState::Idle) {
        return InvalidState<EditorPaneRuntimeMutation>(
            "Toolbox layout changes are blocked during pane normalization");
    }
    auto* instance = FindPane(state_, pane);
    if (instance == nullptr || instance->kind != EditorPaneKind::Toolbox || !instance->open) {
        return InvalidData<EditorPaneRuntimeMutation>(
            "Context Deck expansion requires an open Toolbox pane");
    }
    if (instance->toolboxContextDeckExpanded == expanded) {
        return Result<EditorPaneRuntimeMutation>::Ok({});
    }
    auto definition = catalog_.Definition(EditorPaneKind::Toolbox);
    if (definition.IsErr()) {
        return Result<EditorPaneRuntimeMutation>::Err(std::move(definition).TakeError());
    }
    instance->toolboxContextDeckExpanded = expanded;
    const auto& paneDefinition = definition.Unwrap().get();
    const EditorPaneExtent preferred{
        .width =
            expanded ? paneDefinition.preferredExtent.width : paneDefinition.minimumExtent.width,
        .height = paneDefinition.preferredExtent.height,
    };
    return Result<EditorPaneRuntimeMutation>::Ok({
        .effects = {EditorSetPanePreferredExtentEffect{.pane = pane, .preferredExtent = preferred},
                    EditorPersistPaneLayoutEffect{}},
    });
}

auto EditorPaneRuntime::PrepareRawFloatingNormalization(
    EditorRawFloatingNormalizationRequest request) -> Result<EditorPaneRuntimeMutation> {
    if (normalizationState_ != EditorRawFloatingNormalizationState::Idle) {
        return InvalidState<EditorPaneRuntimeMutation>(
            "A raw-floating pane normalization is already active");
    }
    auto validSource = dgui::ValidateDguiDockTopology(request.sourceTopology);
    if (validSource.IsErr()) {
        return Result<EditorPaneRuntimeMutation>::Err(std::move(validSource).TakeError());
    }
    auto* pane = FindPane(state_, request.pane);
    auto definition = pane != nullptr
                          ? catalog_.Definition(pane->kind)
                          : InvalidData<std::reference_wrapper<const EditorPaneDefinition>>(
                                "Raw-floating normalization pane is unknown");
    const auto* observed =
        pane != nullptr ? FindDockPane(request.sourceTopology, pane->dockPane) : nullptr;
    const bool targetInUse = std::ranges::any_of(state_.panes, [&](const auto& candidate) {
        return candidate.open && (candidate.windowHost == request.targetWindowHost ||
                                  candidate.dockHost == request.targetDockHost);
    });
    if (pane == nullptr || definition.IsErr() || !pane->open ||
        pane->dockHost != request.sourceTopology.host || !definition.Unwrap().get().canFloat ||
        observed == nullptr || observed->docked || !observed->rawFloating ||
        !request.targetWindowHost.IsValid() || !request.targetDockHost.IsValid() ||
        !request.targetRoot.IsValid() || request.targetDockHost == request.sourceTopology.host ||
        targetInUse) {
        return InvalidData<EditorPaneRuntimeMutation>(
            "Raw-floating pane normalization requires a unique managed Tool Host target");
    }

    dgui::DguiDockTopologySnapshot target{
        .host = request.targetDockHost,
        .root = request.targetRoot,
        .nodes = {{.id = request.targetRoot,
                   .content = dgui::DguiDockLeafNode{.tabs = {pane->dockPane},
                                                     .activeTab = pane->dockPane,
                                                     .persistent = false}}},
        .panes = {{.id = pane->dockPane,
                   .semanticNode = request.targetRoot,
                   .docked = true,
                   .rawFloating = false}},
    };
    auto validTarget = dgui::ValidateDguiDockTopology(target);
    if (validTarget.IsErr()) {
        return Result<EditorPaneRuntimeMutation>::Err(std::move(validTarget).TakeError());
    }
    auto sourceCleanup = dgui::RemoveDguiDockPane(request.sourceTopology, pane->dockPane);
    if (sourceCleanup.IsErr()) {
        return Result<EditorPaneRuntimeMutation>::Err(std::move(sourceCleanup).TakeError());
    }
    pendingNormalization_ = std::move(request);
    pendingSourceCleanup_ = std::move(sourceCleanup).Unwrap().next;
    normalizationState_ = EditorRawFloatingNormalizationState::AwaitingToolHostCreation;
    return Result<EditorPaneRuntimeMutation>::Ok({
        .effects = {EditorCreatePaneToolHostEffect{
            .windowHost = pendingNormalization_->targetWindowHost,
            .dockHost = pendingNormalization_->targetDockHost,
            .initialTopology = std::move(target),
            .pane = pendingNormalization_->pane,
        }},
    });
}

auto EditorPaneRuntime::ConfirmRawFloatingNormalization() -> Result<EditorPaneRuntimeMutation> {
    if (normalizationState_ != EditorRawFloatingNormalizationState::AwaitingToolHostCreation ||
        !pendingNormalization_.has_value() || !pendingSourceCleanup_.has_value()) {
        return InvalidState<EditorPaneRuntimeMutation>(
            "Raw-floating normalization has no prepared Tool Host");
    }
    auto* pane = FindPane(state_, pendingNormalization_->pane);
    if (pane == nullptr) {
        return InvalidState<EditorPaneRuntimeMutation>(
            "Raw-floating normalization lost its pane instance");
    }
    pane->windowHost = pendingNormalization_->targetWindowHost;
    pane->dockHost = pendingNormalization_->targetDockHost;
    auto sourceCleanup = std::move(*pendingSourceCleanup_);
    ResetNormalization();
    return Result<EditorPaneRuntimeMutation>::Ok({
        .effects = {EditorApplyPaneDockTopologyEffect{.topology = std::move(sourceCleanup)},
                    EditorPersistPaneLayoutEffect{}},
    });
}

auto EditorPaneRuntime::RejectRawFloatingNormalization() -> Result<void> {
    if (normalizationState_ != EditorRawFloatingNormalizationState::AwaitingToolHostCreation) {
        return InvalidState<void>("No raw-floating normalization can be rejected");
    }
    ResetNormalization();
    return Result<void>::Ok();
}

auto EditorPaneRuntime::AbortRawFloatingNormalizationAfterCreation()
    -> Result<EditorPaneRuntimeMutation> {
    if (normalizationState_ != EditorRawFloatingNormalizationState::AwaitingToolHostCreation ||
        !pendingNormalization_.has_value()) {
        return InvalidState<EditorPaneRuntimeMutation>(
            "No created Tool Host normalization can be aborted");
    }
    const auto targetWindow = pendingNormalization_->targetWindowHost;
    const auto targetDock = pendingNormalization_->targetDockHost;
    ResetNormalization();
    return Result<EditorPaneRuntimeMutation>::Ok({
        .effects = {EditorDestroyPaneToolHostEffect{.windowHost = targetWindow,
                                                    .dockHost = targetDock}},
    });
}

void EditorPaneRuntime::ResetNormalization() noexcept {
    normalizationState_ = EditorRawFloatingNormalizationState::Idle;
    pendingNormalization_.reset();
    pendingSourceCleanup_.reset();
}

} // namespace duct::editor
