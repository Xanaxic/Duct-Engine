#include "editor_scene_workspace_docking.h"

#include "editor_scene_workspace_defaults.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <ranges>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

template <typename T> [[nodiscard]] auto InvalidState(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto ValidateSceneProductDocument(const EditorWorkspaceLayoutDocument& document)
    -> Result<void> {
    DUCT_TRY(ValidateEditorWorkspaceLayoutDocument(document));
    if (document.workspaces.size() != 1 ||
        document.workspaces.front().kind != EditorWorkspaceKind::Scene ||
        document.workspaceRuntime.hosts.size() != 1 ||
        !document.workspaceRuntime.hosts.front().primary || document.hosts.size() != 1 ||
        document.hosts.front().kind != EditorWindowHostKind::PrimaryEditor) {
        return Result<void>::Err(
            ErrorCode::SchemaVersionMismatch,
            "This Editor build restores one primary Scene workspace with three dock regions",
            ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] constexpr auto RegionIndex(EditorDockRegion region) noexcept -> std::size_t {
    return static_cast<std::size_t>(region);
}

[[nodiscard]] auto FindNode(dgui::DguiDockTopologySnapshot& topology,
                            dgui::DguiDockSemanticNodeId id) -> dgui::DguiDockSemanticNode* {
    const auto found = std::ranges::find(topology.nodes, id, &dgui::DguiDockSemanticNode::id);
    return found == topology.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindNode(const dgui::DguiDockTopologySnapshot& topology,
                            dgui::DguiDockSemanticNodeId id) -> const dgui::DguiDockSemanticNode* {
    const auto found = std::ranges::find(topology.nodes, id, &dgui::DguiDockSemanticNode::id);
    return found == topology.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindDockPane(dgui::DguiDockTopologySnapshot& topology, dgui::DguiDockPaneId id)
    -> dgui::DguiDockPaneTopology* {
    const auto found = std::ranges::find(topology.panes, id, &dgui::DguiDockPaneTopology::id);
    return found == topology.panes.end() ? nullptr : &*found;
}

[[nodiscard]] auto ActivatePane(dgui::DguiDockTopologySnapshot& topology, dgui::DguiDockPaneId pane)
    -> Result<bool> {
    auto* dockPane = FindDockPane(topology, pane);
    if (dockPane == nullptr || !dockPane->docked || dockPane->rawFloating ||
        !dockPane->semanticNode.has_value()) {
        return InvalidState<bool>("Pane activation requires docked topology membership");
    }
    auto* node = FindNode(topology, *dockPane->semanticNode);
    auto* leaf = node != nullptr ? std::get_if<dgui::DguiDockLeafNode>(&node->content) : nullptr;
    if (leaf == nullptr || std::ranges::find(leaf->tabs, pane) == leaf->tabs.end()) {
        return InvalidState<bool>("Pane activation requires matching leaf membership");
    }
    const bool changed = leaf->activeTab != pane;
    leaf->activeTab = pane;
    DUCT_TRY(dgui::ValidateDguiDockTopology(topology));
    return Result<bool>::Ok(changed);
}

[[nodiscard]] auto InsertPaneAtReturnAnchor(dgui::DguiDockTopologySnapshot topology,
                                            const FrozenEditorPaneRegistry& registry,
                                            EditorWorkspaceKind workspaceKind,
                                            std::span<const EditorPaneInstanceState> panes,
                                            EditorPaneInstanceId pane,
                                            const EditorDockReturnAnchor& anchor)
    -> Result<dgui::DguiDockTopologySnapshot> {
    const auto returning = std::ranges::find(panes, pane, &EditorPaneInstanceState::id);
    if (returning == panes.end() || !anchor.sibling.has_value() ||
        FindDockPane(topology, returning->dockPane) != nullptr) {
        return InvalidState<dgui::DguiDockTopologySnapshot>(
            "Pane return anchor requires a stable sibling and a closed pane");
    }
    const auto sibling = std::ranges::find(panes, *anchor.sibling, &EditorPaneInstanceState::id);
    if (sibling == panes.end() || !sibling->open || sibling->workspace != returning->workspace) {
        return InvalidState<dgui::DguiDockTopologySnapshot>(
            "Pane return anchor sibling is not open in the target workspace");
    }

    dgui::DguiDockPaneInsertionPlacement placement =
        dgui::DguiDockTabInsertion{.tabIndex = anchor.tabIndex};
    if (anchor.placement != EditorDockPlacementRelative::Tab) {
        DUCT_TRY_ASSIGN(auto contract,
                        ResolveEditorPaneLayoutContract(registry, returning->stableKey));
        const auto& panePlacement = contract.defaultPlacement;
        DUCT_TRY_ASSIGN(auto preset,
                        BuildEditorWorkspaceRegionPreset(registry, {.workspaceKind = workspaceKind,
                                                                    .region = anchor.region,
                                                                    .dockHost = topology.host,
                                                                    .panes = panes}));
        if (!preset.root.has_value()) {
            return InvalidState<dgui::DguiDockTopologySnapshot>(
                "Pane return split requires a deterministic region root");
        }
        placement = dgui::DguiDockSplitInsertion{
            .paneNode = panePlacement.semanticNode,
            .splitNode = *preset.root,
            .axis = anchor.splitDirection == EditorDockSplitDirection::Horizontal
                        ? dgui::DguiDockSplitAxis::Horizontal
                        : dgui::DguiDockSplitAxis::Vertical,
            .placement = anchor.placement == EditorDockPlacementRelative::Before
                             ? dgui::DguiDockSplitPlacement::Before
                             : dgui::DguiDockSplitPlacement::After,
            .paneRatio = anchor.splitRatio,
        };
    }
    DUCT_TRY_ASSIGN(auto inserted,
                    dgui::InsertDguiDockPaneRelative(topology, {.pane = returning->dockPane,
                                                                .sibling = sibling->dockPane,
                                                                .placement = placement}));
    return Result<dgui::DguiDockTopologySnapshot>::Ok(std::move(inserted.next));
}

[[nodiscard]] auto ClonePaneRuntime(const EditorPaneRuntime& source) -> Result<EditorPaneRuntime> {
    return EditorPaneRuntime::Create(source.PaneRegistry(), source.State());
}

[[nodiscard]] auto ValidateObservedRegionMembership(const EditorPaneRuntime& paneRuntime,
                                                    EditorWorkspaceInstanceId workspace,
                                                    EditorDockRegion region,
                                                    dgui::DguiDockHostId host,
                                                    const dgui::DguiDockTopologySnapshot& topology)
    -> Result<void> {
    if (topology.host != host) {
        return InvalidState<void>("Observed topology belongs to another dock region");
    }

    std::size_t expectedPaneCount = 0;
    for (const auto& pane : paneRuntime.State().panes) {
        DUCT_TRY_ASSIGN(auto contract, ResolveEditorPaneLayoutContract(paneRuntime.PaneRegistry(),
                                                                       pane.stableKey));
        if (!pane.open || pane.workspace != workspace || contract.region != region) {
            continue;
        }
        ++expectedPaneCount;
        if (std::ranges::find(topology.panes, pane.dockPane, &dgui::DguiDockPaneTopology::id) ==
            topology.panes.end()) {
            return InvalidState<void>("Observed topology omitted an open region pane");
        }
    }
    if (topology.panes.size() != expectedPaneCount) {
        return InvalidState<void>("Observed topology contains a pane outside its product region");
    }
    return Result<void>::Ok();
}

} // namespace

auto EditorSceneWorkspaceDocking::Create(
    EditorWorkspaceLayoutDocument document, const FrozenEditorPaneRegistry& paneRegistry,
    std::optional<EditorPaneStableKey> preferredInitialUtilityPane)
    -> Result<EditorSceneWorkspaceDocking> {
    DUCT_TRY(ValidateSceneProductDocument(document));
    EditorPaneRuntimeState paneState;
    paneState.panes.reserve(document.panes.size());
    for (const auto& pane : document.panes) {
        paneState.panes.push_back(pane.state);
    }
    DUCT_TRY_ASSIGN(auto panes, EditorPaneRuntime::Create(paneRegistry, std::move(paneState)));
    DUCT_TRY_ASSIGN(auto workspaces, EditorWorkspaceRuntime::Create(document.workspaceRuntime));

    std::array<RegionState, 3> regions{};
    std::array<bool, 3> assigned{};
    for (const auto& record : document.workspaces.front().dockRegions) {
        const auto index = RegionIndex(record.region);
        if (index >= regions.size() || assigned[index]) {
            return InvalidState<EditorSceneWorkspaceDocking>(
                "Scene workspace region identity is invalid or duplicated");
        }
        regions[index] = {
            .region = record.region, .host = record.dockHost, .stableId = record.dockHostStableId};
        assigned[index] = true;
    }
    if (!std::ranges::all_of(assigned, std::identity{})) {
        return InvalidState<EditorSceneWorkspaceDocking>(
            "Scene workspace does not own all three dock regions");
    }
    if (preferredInitialUtilityPane.has_value()) {
        DUCT_TRY_ASSIGN(auto contract, ResolveEditorPaneLayoutContract(
                                           panes.PaneRegistry(), *preferredInitialUtilityPane));
        if (contract.region != EditorDockRegion::Utilities) {
            return InvalidState<EditorSceneWorkspaceDocking>(
                "Preferred initial utility pane is outside the Utilities region");
        }
    }
    return Result<EditorSceneWorkspaceDocking>::Ok(
        EditorSceneWorkspaceDocking{std::move(document), std::move(workspaces), std::move(panes),
                                    std::move(regions), preferredInitialUtilityPane});
}

auto EditorSceneWorkspaceDocking::Region(EditorDockRegion region)
    -> Result<std::reference_wrapper<RegionState>> {
    if (!IsValidEditorDockRegion(region)) {
        return InvalidState<std::reference_wrapper<RegionState>>("Dock region is invalid");
    }
    return Result<std::reference_wrapper<RegionState>>::Ok(std::ref(regions_[RegionIndex(region)]));
}

auto EditorSceneWorkspaceDocking::Region(EditorDockRegion region) const
    -> Result<std::reference_wrapper<const RegionState>> {
    if (!IsValidEditorDockRegion(region)) {
        return InvalidState<std::reference_wrapper<const RegionState>>("Dock region is invalid");
    }
    return Result<std::reference_wrapper<const RegionState>>::Ok(
        std::cref(regions_[RegionIndex(region)]));
}

auto EditorSceneWorkspaceDocking::Workspace() -> EditorWorkspaceRecord& {
    return document_.workspaces.front();
}

auto EditorSceneWorkspaceDocking::Workspace() const -> const EditorWorkspaceRecord& {
    return document_.workspaces.front();
}

auto EditorSceneWorkspaceDocking::Document() const -> EditorWorkspaceLayoutDocument {
    auto document = document_;
    document.workspaceRuntime = workspaceRuntime_.State();
    document.panes.clear();
    for (const auto& pane : paneRuntime_.State().panes) {
        const auto original = std::ranges::find_if(
            document_.panes, [&](const auto& candidate) { return candidate.state.id == pane.id; });
        document.panes.push_back(
            {.stableId = original == document_.panes.end()
                             ? "workspace.scene.pane." + std::to_string(pane.id.Value())
                             : original->stableId,
             .state = pane});
    }
    const auto active =
        document.activePane.has_value()
            ? std::ranges::find_if(document.panes,
                                   [&](const auto& pane) {
                                       return pane.state.id == *document.activePane &&
                                              pane.state.open;
                                   })
            : document.panes.end();
    if (active == document.panes.end()) {
        const auto viewport = std::ranges::find_if(document.panes, [](const auto& pane) {
            return IsEditorSceneViewportStableKey(pane.state.stableKey) && pane.state.open;
        });
        const auto firstOpen =
            std::ranges::find_if(document.panes, [](const auto& pane) { return pane.state.open; });
        document.activePane = viewport != document.panes.end() ? std::optional{viewport->state.id}
                              : firstOpen != document.panes.end()
                                  ? std::optional{firstOpen->state.id}
                                  : std::nullopt;
    }
    return document;
}

auto EditorSceneWorkspaceDocking::PaneState() const noexcept -> const EditorPaneRuntimeState& {
    return paneRuntime_.State();
}

auto EditorSceneWorkspaceDocking::Pane(const EditorPaneStableKey& stableKey) const
    -> Result<std::reference_wrapper<const EditorPaneInstanceState>> {
    const auto found = std::ranges::find_if(paneRuntime_.State().panes, [&](const auto& pane) {
        return pane.workspace == Workspace().id && pane.stableKey == stableKey;
    });
    if (found == paneRuntime_.State().panes.end()) {
        return InvalidState<std::reference_wrapper<const EditorPaneInstanceState>>(
            "Scene workspace is missing a required pane");
    }
    return Result<std::reference_wrapper<const EditorPaneInstanceState>>::Ok(std::cref(*found));
}

auto EditorSceneWorkspaceDocking::Panes(EditorDockRegion region) const
    -> Result<std::vector<std::reference_wrapper<const EditorPaneInstanceState>>> {
    DUCT_TRY_ASSIGN(const auto validRegion, Region(region));
    static_cast<void>(validRegion);
    std::vector<std::reference_wrapper<const EditorPaneInstanceState>> result;
    for (const auto& pane : paneRuntime_.State().panes) {
        DUCT_TRY_ASSIGN(auto contract, ResolveEditorPaneLayoutContract(paneRuntime_.PaneRegistry(),
                                                                       pane.stableKey));
        if (pane.workspace == Workspace().id && pane.open && contract.region == region) {
            result.emplace_back(std::cref(pane));
        }
    }
    return Result<std::vector<std::reference_wrapper<const EditorPaneInstanceState>>>::Ok(
        std::move(result));
}

auto EditorSceneWorkspaceDocking::EnsurePresets() -> Result<void> {
    for (auto& region : regions_) {
        if (!region.presetDirty && region.topology.has_value()) {
            continue;
        }
        DUCT_TRY_ASSIGN(region.topology, BuildEditorWorkspaceRegionPreset(
                                             paneRuntime_.PaneRegistry(),
                                             {.workspaceKind = EditorWorkspaceKind::Scene,
                                              .region = region.region,
                                              .dockHost = region.host,
                                              .panes = paneRuntime_.State().panes}));
        if (region.region == EditorDockRegion::Utilities &&
            preferredInitialUtilityPane_.has_value()) {
            DUCT_TRY_ASSIGN(auto preferred, Pane(*preferredInitialUtilityPane_));
            const auto leaf = std::ranges::find_if(region.topology->nodes, [](const auto& node) {
                return std::holds_alternative<dgui::DguiDockLeafNode>(node.content);
            });
            auto* content = leaf == region.topology->nodes.end()
                                ? nullptr
                                : std::get_if<dgui::DguiDockLeafNode>(&leaf->content);
            if (content == nullptr ||
                std::ranges::find(content->tabs, preferred.get().dockPane) == content->tabs.end()) {
                return InvalidState<void>(
                    "Preferred utility pane is absent from the Utilities preset");
            }
            content->activeTab = preferred.get().dockPane;
            preferredInitialUtilityPane_.reset();
        }
        region.presetDirty = false;
        ++region.topologyRevision;
    }
    return Result<void>::Ok();
}

auto EditorSceneWorkspaceDocking::Host(EditorDockRegion region) const
    -> Result<dgui::DguiDockHostId> {
    DUCT_TRY_ASSIGN(auto state, Region(region));
    return Result<dgui::DguiDockHostId>::Ok(state.get().host);
}

auto EditorSceneWorkspaceDocking::HostStableId(EditorDockRegion region) const
    -> Result<std::string_view> {
    DUCT_TRY_ASSIGN(auto state, Region(region));
    return Result<std::string_view>::Ok(state.get().stableId);
}

auto EditorSceneWorkspaceDocking::Topology(EditorDockRegion region) const
    -> Result<std::reference_wrapper<const dgui::DguiDockTopologySnapshot>> {
    DUCT_TRY_ASSIGN(auto state, Region(region));
    if (!state.get().topology.has_value()) {
        return InvalidState<std::reference_wrapper<const dgui::DguiDockTopologySnapshot>>(
            "Dock region topology has not been materialized");
    }
    return Result<std::reference_wrapper<const dgui::DguiDockTopologySnapshot>>::Ok(
        std::cref(*state.get().topology));
}

auto EditorSceneWorkspaceDocking::TopologyRevision(EditorDockRegion region) const
    -> Result<std::uint64_t> {
    DUCT_TRY_ASSIGN(auto state, Region(region));
    return Result<std::uint64_t>::Ok(state.get().topologyRevision);
}

auto EditorSceneWorkspaceDocking::ObserveTopology(EditorDockRegion region,
                                                  dgui::DguiDockTopologySnapshot topology)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto state, Region(region));
    state.get().acceptedNativeRevision.reset();
    DUCT_TRY(dgui::ValidateDguiDockTopology(topology));
    DUCT_TRY(ValidateObservedRegionMembership(paneRuntime_, Workspace().id, region,
                                              state.get().host, topology));
    const bool hasRawFloatingPane = std::ranges::any_of(
        topology.panes, [](const auto& pane) { return pane.rawFloating && !pane.docked; });
    if (hasRawFloatingPane) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto candidate, ClonePaneRuntime(paneRuntime_));
    for (const auto& pane : candidate.State().panes) {
        DUCT_TRY_ASSIGN(auto contract,
                        ResolveEditorPaneLayoutContract(candidate.PaneRegistry(), pane.stableKey));
        if (!pane.open || contract.region != region) {
            continue;
        }
        const auto native =
            std::ranges::find(topology.panes, pane.dockPane, &dgui::DguiDockPaneTopology::id);
        if (native != topology.panes.end() && native->docked && !native->rawFloating) {
            DUCT_TRY(candidate.RecordStableDockCommit(pane.id, topology));
        }
    }
    paneRuntime_ = std::move(candidate);
    state.get().topology = std::move(topology);
    state.get().acceptedNativeRevision = state.get().topologyRevision;
    return Result<void>::Ok();
}

auto EditorSceneWorkspaceDocking::ClosePane(EditorPaneInstanceId pane,
                                            const dgui::DguiDockTopologySnapshot& topology)
    -> Result<void> {
    const auto found =
        std::ranges::find(paneRuntime_.State().panes, pane, &EditorPaneInstanceState::id);
    if (found == paneRuntime_.State().panes.end()) {
        return InvalidState<void>("Pane close requested an unknown pane");
    }
    DUCT_TRY_ASSIGN(auto contract,
                    ResolveEditorPaneLayoutContract(paneRuntime_.PaneRegistry(), found->stableKey));
    DUCT_TRY_ASSIGN(auto region, Region(contract.region));
    if (topology.host != region.get().host) {
        return InvalidState<void>("Pane close topology belongs to another dock region");
    }
    DUCT_TRY_ASSIGN(auto candidate, ClonePaneRuntime(paneRuntime_));
    DUCT_TRY_ASSIGN(auto mutation,
                    candidate.ClosePane(pane, EditorWindowHostKind::PrimaryEditor, topology));
    std::optional<dgui::DguiDockTopologySnapshot> next;
    for (auto& effect : mutation.effects) {
        if (auto* applied = std::get_if<EditorApplyPaneDockTopologyEffect>(&effect)) {
            next = std::move(applied->topology);
        } else if (!std::holds_alternative<EditorPersistPaneLayoutEffect>(effect)) {
            return InvalidState<void>("Primary pane close produced an unsupported host effect");
        }
    }
    if (!next.has_value()) {
        return InvalidState<void>("Primary pane close did not produce a topology");
    }
    DUCT_TRY(dgui::ValidateDguiDockTopology(*next));
    paneRuntime_ = std::move(candidate);
    region.get().topology = std::move(next);
    ++region.get().topologyRevision;
    return Result<void>::Ok();
}

auto EditorSceneWorkspaceDocking::HidePane(EditorPaneInstanceId pane) -> Result<void> {
    const auto found =
        std::ranges::find(paneRuntime_.State().panes, pane, &EditorPaneInstanceState::id);
    if (found == paneRuntime_.State().panes.end() || found->workspace != Workspace().id) {
        return InvalidState<void>("Pane hide requested an unknown active-workspace pane");
    }
    DUCT_TRY_ASSIGN(auto contract,
                    ResolveEditorPaneLayoutContract(paneRuntime_.PaneRegistry(), found->stableKey));
    if (contract.region == EditorDockRegion::Documents ||
        contract.multiplicity != EditorPaneMultiplicity::SinglePerWorkspace || !contract.canClose) {
        return InvalidState<void>("Window menu can only hide singleton Tool or Utility panes");
    }
    if (!found->open) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto topology, Topology(contract.region));
    return ClosePane(pane, topology.get());
}

auto EditorSceneWorkspaceDocking::ShowPane(EditorPaneInstanceId pane)
    -> Result<EditorShowPaneResult> {
    const auto found =
        std::ranges::find(paneRuntime_.State().panes, pane, &EditorPaneInstanceState::id);
    if (found == paneRuntime_.State().panes.end() || found->workspace != Workspace().id) {
        return InvalidState<EditorShowPaneResult>(
            "Pane show requested an unknown active-workspace pane");
    }
    DUCT_TRY_ASSIGN(auto contract,
                    ResolveEditorPaneLayoutContract(paneRuntime_.PaneRegistry(), found->stableKey));
    const auto paneRegion = contract.region;
    if (paneRegion == EditorDockRegion::Documents ||
        contract.multiplicity != EditorPaneMultiplicity::SinglePerWorkspace) {
        return InvalidState<EditorShowPaneResult>(
            "Window menu can only show singleton Tool or Utility panes");
    }
    DUCT_TRY(EnsurePresets());
    DUCT_TRY_ASSIGN(auto region, Region(paneRegion));
    if (!region.get().topology.has_value()) {
        return InvalidState<EditorShowPaneResult>(
            "Pane show requires materialized region topology");
    }

    auto nextTopology = *region.get().topology;
    EditorShowPaneResult result;
    if (found->open) {
        DUCT_TRY_ASSIGN(result.topologyChanged, ActivatePane(nextTopology, found->dockPane));
        if (result.topologyChanged) {
            region.get().topology = std::move(nextTopology);
            ++region.get().topologyRevision;
        }
    } else {
        DUCT_TRY_ASSIGN(auto resolution, paneRuntime_.ResolveReturnAnchor(
                                             pane, Workspace().id, Workspace().kind, nextTopology));
        DUCT_TRY_ASSIGN(auto candidate, ClonePaneRuntime(paneRuntime_));
        DUCT_TRY_ASSIGN(const bool opened,
                        candidate.ShowPane(pane, document_.hosts.front().id, region.get().host));
        if (!opened) {
            return InvalidState<EditorShowPaneResult>("Closed pane show did not restore ownership");
        }

        bool usePreset = resolution.usedPreset;
        if (!usePreset) {
            auto inserted = InsertPaneAtReturnAnchor(
                std::move(nextTopology), candidate.PaneRegistry(), Workspace().kind,
                candidate.State().panes, pane, resolution.anchor);
            if (inserted.IsOk()) {
                auto candidateTopology = std::move(inserted).Unwrap();
                auto productValid = ValidateObservedRegionMembership(
                    candidate, Workspace().id, paneRegion, region.get().host, candidateTopology);
                if (productValid.IsOk()) {
                    nextTopology = std::move(candidateTopology);
                } else {
                    usePreset = true;
                    result.recoveryReason = EditorPaneRecoveryReason::InvalidReturnAnchor;
                }
            } else {
                usePreset = true;
                result.recoveryReason = EditorPaneRecoveryReason::InvalidReturnAnchor;
            }
        }
        if (usePreset) {
            DUCT_TRY_ASSIGN(nextTopology,
                            BuildEditorWorkspaceRegionPreset(candidate.PaneRegistry(),
                                                             {.workspaceKind = Workspace().kind,
                                                              .region = paneRegion,
                                                              .dockHost = region.get().host,
                                                              .panes = candidate.State().panes}));
            DUCT_TRY_ASSIGN(nextTopology, dgui::CanonicalizeDguiDockTopology(nextTopology));
            DUCT_TRY_ASSIGN(const bool activated, ActivatePane(nextTopology, found->dockPane));
            static_cast<void>(activated);
            if (!result.recoveryReason.has_value()) {
                result.recoveryReason = resolution.recoveryReason;
            }
        }
        DUCT_TRY(dgui::ValidateDguiDockTopology(nextTopology));
        DUCT_TRY(ValidateObservedRegionMembership(candidate, Workspace().id, paneRegion,
                                                  region.get().host, nextTopology));
        paneRuntime_ = std::move(candidate);
        region.get().topology = std::move(nextTopology);
        ++region.get().topologyRevision;
        result.topologyChanged = true;
    }

    document_.activePane = pane;
    pendingPaneFocus_ = pane;
    if (paneRegion == EditorDockRegion::Utilities) {
        Workspace().shellState.utilitiesOpen = true;
    }
    return Result<EditorShowPaneResult>::Ok(result);
}

auto EditorSceneWorkspaceDocking::ObservePaneFocus(EditorPaneFocusObservation observation)
    -> Result<bool> {
    if (!pendingPaneFocus_.has_value() || *pendingPaneFocus_ != observation.pane) {
        return InvalidState<bool>("Pane focus observation does not match the pending request");
    }
    if (!observation.focused && !observation.activeTab) {
        return Result<bool>::Ok(false);
    }
    pendingPaneFocus_.reset();
    return Result<bool>::Ok(true);
}

auto EditorSceneWorkspaceDocking::FinalizeFrameMaterialization(
    std::span<const EditorDockRegionMaterialization> materializedRegions) -> Result<void> {
    std::array<std::optional<EditorDockRegionMaterialization>, 3> observations{};
    for (const auto& observation : materializedRegions) {
        DUCT_TRY_ASSIGN(const auto region, Region(observation.region));
        static_cast<void>(region);
        const auto index = RegionIndex(observation.region);
        if (observation.topologyRevision == 0 || observations[index].has_value()) {
            return InvalidState<void>(
                "Dock region materialization must identify one positive revision per region");
        }
        observations[index] = observation;
    }
    for (std::size_t index = 0; index < regions_.size(); ++index) {
        auto& region = regions_[index];
        const auto& observation = observations[index];
        if (observation.has_value() && observation->topologyRevision == region.topologyRevision &&
            region.acceptedNativeRevision == observation->topologyRevision) {
            region.capturableNativeRevision = observation->topologyRevision;
        } else {
            region.capturableNativeRevision.reset();
        }
    }
    return Result<void>::Ok();
}

auto EditorSceneWorkspaceDocking::ResetWorkspaceLayout() -> Result<void> {
    DUCT_TRY_ASSIGN(auto defaults,
                    BuildDefaultEditorSceneWorkspaceDocument(paneRuntime_.PaneRegistry()));
    auto paneState = paneRuntime_.State();
    for (auto& pane : paneState.panes) {
        if (pane.workspace == Workspace().id) {
            pane.returnAnchor.reset();
        }
    }
    std::optional<EditorPaneInstanceId> defaultActivePane;
    for (const auto& defaultPane : defaults.panes) {
        auto pane = paneState.panes.end();
        const auto stableRecord =
            std::ranges::find(document_.panes, defaultPane.stableId, &EditorPaneRecord::stableId);
        if (stableRecord != document_.panes.end()) {
            pane = std::ranges::find(paneState.panes, stableRecord->state.id,
                                     &EditorPaneInstanceState::id);
        } else {
            const auto matchesDefaultRole = [&](const auto& candidate) {
                return candidate.workspace == Workspace().id &&
                       candidate.stableKey == defaultPane.state.stableKey;
            };
            if (std::ranges::count_if(paneState.panes, matchesDefaultRole) == 1) {
                pane = std::ranges::find_if(paneState.panes, matchesDefaultRole);
            }
        }
        if (pane == paneState.panes.end() || pane->workspace != Workspace().id ||
            pane->stableKey != defaultPane.state.stableKey) {
            return InvalidState<void>(
                "Scene workspace reset cannot resolve a stable default pane instance");
        }
        DUCT_TRY_ASSIGN(auto contract, ResolveEditorPaneLayoutContract(paneRuntime_.PaneRegistry(),
                                                                       pane->stableKey));
        DUCT_TRY_ASSIGN(auto region, Region(contract.region));
        pane->open = defaultPane.state.open;
        pane->windowHost =
            defaultPane.state.open ? std::optional{document_.hosts.front().id} : std::nullopt;
        pane->dockHost = defaultPane.state.open ? std::optional{region.get().host} : std::nullopt;
        if (defaults.activePane == defaultPane.state.id) {
            if (!defaultPane.state.open || defaultActivePane.has_value()) {
                return InvalidState<void>("Scene workspace defaults require one open active pane");
            }
            defaultActivePane = pane->id;
        }
    }
    if (!defaultActivePane.has_value()) {
        return InvalidState<void>("Scene workspace reset requires a required document pane");
    }
    DUCT_TRY_ASSIGN(auto candidate,
                    EditorPaneRuntime::Create(paneRuntime_.PaneRegistry(), std::move(paneState)));

    std::array<dgui::DguiDockTopologySnapshot, 3> topologies{};
    for (std::size_t index = 0; index < regions_.size(); ++index) {
        const auto& region = regions_[index];
        DUCT_TRY_ASSIGN(topologies[index],
                        BuildEditorWorkspaceRegionPreset(candidate.PaneRegistry(),
                                                         {.workspaceKind = Workspace().kind,
                                                          .region = region.region,
                                                          .dockHost = region.host,
                                                          .panes = candidate.State().panes}));
        DUCT_TRY(ValidateObservedRegionMembership(candidate, Workspace().id, region.region,
                                                  region.host, topologies[index]));
        if (region.region == EditorDockRegion::Documents) {
            const auto active = std::ranges::find(candidate.State().panes, *defaultActivePane,
                                                  &EditorPaneInstanceState::id);
            if (active == candidate.State().panes.end()) {
                return InvalidState<void>("Scene workspace reset active pane is unavailable");
            }
            DUCT_TRY_ASSIGN(const bool activated,
                            ActivatePane(topologies[index], active->dockPane));
            static_cast<void>(activated);
        }
    }
    DUCT_TRY(dockRuntime_.Reset());
    paneRuntime_ = std::move(candidate);
    for (std::size_t index = 0; index < regions_.size(); ++index) {
        regions_[index].topology = std::move(topologies[index]);
        regions_[index].presetDirty = false;
        regions_[index].acceptedNativeRevision.reset();
        regions_[index].capturableNativeRevision.reset();
        ++regions_[index].topologyRevision;
    }
    Workspace().shellState = defaults.workspaces.front().shellState;
    document_.activePane = defaultActivePane;
    pendingPaneFocus_ = defaultActivePane;
    return Result<void>::Ok();
}

auto EditorSceneWorkspaceDocking::ShellState() const noexcept -> const EditorWorkspaceShellState& {
    return Workspace().shellState;
}

auto EditorSceneWorkspaceDocking::SetShellState(EditorWorkspaceShellState state) -> Result<void> {
    if (!std::isfinite(state.panelWidthLogical) || state.panelWidthLogical <= 0.0F ||
        !std::isfinite(state.utilityHeightLogical) || state.utilityHeightLogical <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Workspace Shell preferences must be finite and positive",
                                 ErrorSubsystem::Editor);
    }
    Workspace().shellState = state;
    return Result<void>::Ok();
}

auto EditorSceneWorkspaceDocking::CaptureLayout() const -> Result<EditorWorkspaceLayoutBundle> {
    std::array<EditorDockHostCaptureSource, 3> sources{};
    for (std::size_t index = 0; index < regions_.size(); ++index) {
        const auto& region = regions_[index];
        const bool nativeSnapshotReady = region.capturableNativeRevision == region.topologyRevision;
        sources[index] = {
            .dockHost = region.host,
            .mode = nativeSnapshotReady ? EditorDockHostCaptureMode::NativeSnapshot
                                        : EditorDockHostCaptureMode::ProductOnly,
            .runtime = nativeSnapshotReady ? &dockRuntime_ : nullptr,
        };
    }
    return CaptureEditorWorkspaceLayout(Document(), sources);
}

auto EditorSceneWorkspaceDocking::RestoreNativeLayout(const EditorWorkspaceLayoutRestorePlan& plan)
    -> Result<void> {
    DUCT_TRY(dockRuntime_.Reset());
    for (auto& region : regions_) {
        const auto decision = std::ranges::find(plan.dockHosts, region.host,
                                                &EditorDockHostRestoreDecision::dockHost);
        if (decision == plan.dockHosts.end()) {
            return InvalidState<void>("Restore plan omitted a Scene dock region");
        }
        if (decision->mode == EditorDockHostRestoreMode::NativeBlob) {
            if (!decision->blob.has_value()) {
                return InvalidState<void>("Native restore decision omitted its layout blob");
            }
            DUCT_TRY(dockRuntime_.RestoreLayout(region.host, *decision->blob));
        }
        region.topology.reset();
        region.presetDirty = true;
        ++region.topologyRevision;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
