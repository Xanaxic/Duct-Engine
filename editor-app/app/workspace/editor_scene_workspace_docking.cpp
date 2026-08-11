#include "editor_scene_workspace_docking.h"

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

[[nodiscard]] auto InsertPaneAtTabAnchor(dgui::DguiDockTopologySnapshot topology,
                                         dgui::DguiDockPaneId pane,
                                         const EditorDockReturnAnchor& anchor)
    -> Result<dgui::DguiDockTopologySnapshot> {
    if (anchor.placement != EditorDockPlacementRelative::Tab ||
        FindDockPane(topology, pane) != nullptr) {
        return InvalidState<dgui::DguiDockTopologySnapshot>(
            "Pane return anchor is not an insertable tab anchor");
    }
    auto* node = FindNode(topology, anchor.parentNode);
    auto* leaf = node != nullptr ? std::get_if<dgui::DguiDockLeafNode>(&node->content) : nullptr;
    if (leaf == nullptr || anchor.tabIndex > leaf->tabs.size()) {
        return InvalidState<dgui::DguiDockTopologySnapshot>(
            "Pane return tab anchor no longer exists");
    }
    leaf->tabs.insert(leaf->tabs.begin() + static_cast<std::ptrdiff_t>(anchor.tabIndex), pane);
    leaf->activeTab = pane;
    topology.panes.push_back(
        {.id = pane, .semanticNode = anchor.parentNode, .docked = true, .rawFloating = false});
    std::ranges::sort(topology.panes, {}, [](const auto& item) { return item.id.Value(); });
    DUCT_TRY(dgui::ValidateDguiDockTopology(topology));
    return Result<dgui::DguiDockTopologySnapshot>::Ok(std::move(topology));
}

[[nodiscard]] auto ClonePaneRuntime(const EditorPaneRuntime& source) -> Result<EditorPaneRuntime> {
    return EditorPaneRuntime::Create(source.Catalog(), source.State());
}

} // namespace

auto EditorSceneWorkspaceDocking::Create(EditorWorkspaceLayoutDocument document,
                                         std::optional<EditorPaneKind> preferredInitialUtilityPane)
    -> Result<EditorSceneWorkspaceDocking> {
    DUCT_TRY(ValidateSceneProductDocument(document));
    DUCT_TRY_ASSIGN(auto catalog, EditorPaneCatalog::CreateBuiltIn());
    EditorPaneRuntimeState paneState;
    paneState.panes.reserve(document.panes.size());
    for (const auto& pane : document.panes) {
        paneState.panes.push_back(pane.state);
    }
    DUCT_TRY_ASSIGN(auto panes,
                    EditorPaneRuntime::Create(std::move(catalog), std::move(paneState)));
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
        DUCT_TRY_ASSIGN(auto definition, panes.Catalog().Definition(*preferredInitialUtilityPane));
        if (definition.get().region != EditorDockRegion::Utilities) {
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
            return pane.state.kind == EditorPaneKind::SceneViewport && pane.state.open;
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

auto EditorSceneWorkspaceDocking::Pane(EditorPaneKind kind) const
    -> Result<std::reference_wrapper<const EditorPaneInstanceState>> {
    const auto found = std::ranges::find_if(paneRuntime_.State().panes, [&](const auto& pane) {
        return pane.workspace == Workspace().id && pane.kind == kind;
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
        DUCT_TRY_ASSIGN(auto definition, paneRuntime_.Catalog().Definition(pane.kind));
        if (pane.workspace == Workspace().id && pane.open && definition.get().region == region) {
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
        DUCT_TRY_ASSIGN(region.topology,
                        BuildEditorWorkspaceRegionPreset(
                            paneRuntime_.Catalog(), {.workspaceKind = EditorWorkspaceKind::Scene,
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

auto EditorSceneWorkspaceDocking::Capabilities(EditorDockRegion region) const
    -> Result<dgui::DguiDockHostCapability> {
    DUCT_TRY_ASSIGN(const auto validRegion, Region(region));
    static_cast<void>(validRegion);
    if (region == EditorDockRegion::Utilities) {
        return Result<dgui::DguiDockHostCapability>::Ok(dgui::DguiDockHostCapability::None);
    }
    return Result<dgui::DguiDockHostCapability>::Ok(dgui::DguiDockHostCapability::UserSplit);
}

auto EditorSceneWorkspaceDocking::ObserveTopology(EditorDockRegion region,
                                                  dgui::DguiDockTopologySnapshot topology)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto state, Region(region));
    if (topology.host != state.get().host) {
        return InvalidState<void>("Observed topology belongs to another dock region");
    }
    DUCT_TRY(dgui::ValidateDguiDockTopology(topology));
    DUCT_TRY_ASSIGN(auto candidate, ClonePaneRuntime(paneRuntime_));
    for (const auto& pane : candidate.State().panes) {
        DUCT_TRY_ASSIGN(auto definition, candidate.Catalog().Definition(pane.kind));
        if (!pane.open || definition.get().region != region) {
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
    DUCT_TRY_ASSIGN(auto definition, paneRuntime_.Catalog().Definition(found->kind));
    DUCT_TRY_ASSIGN(auto region, Region(definition.get().region));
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
    DUCT_TRY_ASSIGN(auto definition, paneRuntime_.Catalog().Definition(found->kind));
    if (definition.get().region == EditorDockRegion::Documents ||
        definition.get().multiplicity != EditorPaneMultiplicity::SinglePerWorkspace ||
        !definition.get().canClose) {
        return InvalidState<void>("Window menu can only hide singleton Tool or Utility panes");
    }
    if (!found->open) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto topology, Topology(definition.get().region));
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
    DUCT_TRY_ASSIGN(auto definition, paneRuntime_.Catalog().Definition(found->kind));
    const auto paneRegion = definition.get().region;
    if (paneRegion == EditorDockRegion::Documents ||
        definition.get().multiplicity != EditorPaneMultiplicity::SinglePerWorkspace) {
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
            auto inserted =
                InsertPaneAtTabAnchor(std::move(nextTopology), found->dockPane, resolution.anchor);
            if (inserted.IsOk()) {
                nextTopology = std::move(inserted).Unwrap();
            } else {
                usePreset = true;
                result.recoveryReason = EditorPaneRecoveryReason::InvalidReturnAnchor;
            }
        }
        if (usePreset) {
            DUCT_TRY_ASSIGN(nextTopology,
                            BuildEditorWorkspaceRegionPreset(candidate.Catalog(),
                                                             {.workspaceKind = Workspace().kind,
                                                              .region = paneRegion,
                                                              .dockHost = region.get().host,
                                                              .panes = candidate.State().panes}));
            DUCT_TRY_ASSIGN(const bool activated, ActivatePane(nextTopology, found->dockPane));
            static_cast<void>(activated);
            if (!result.recoveryReason.has_value()) {
                result.recoveryReason = resolution.recoveryReason;
            }
        }
        DUCT_TRY(dgui::ValidateDguiDockTopology(nextTopology));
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

auto EditorSceneWorkspaceDocking::ConfirmPaneFocus(EditorPaneInstanceId pane) -> Result<void> {
    if (!pendingPaneFocus_.has_value() || *pendingPaneFocus_ != pane) {
        return InvalidState<void>("Pane focus confirmation does not match the pending request");
    }
    pendingPaneFocus_.reset();
    return Result<void>::Ok();
}

auto EditorSceneWorkspaceDocking::ResetWorkspaceLayout() -> Result<void> {
    std::array<dgui::DguiDockTopologySnapshot, 3> topologies{};
    for (std::size_t index = 0; index < regions_.size(); ++index) {
        const auto& region = regions_[index];
        DUCT_TRY_ASSIGN(topologies[index],
                        BuildEditorWorkspaceRegionPreset(paneRuntime_.Catalog(),
                                                         {.workspaceKind = Workspace().kind,
                                                          .region = region.region,
                                                          .dockHost = region.host,
                                                          .panes = paneRuntime_.State().panes}));
    }
    DUCT_TRY(dockRuntime_.Reset());
    for (std::size_t index = 0; index < regions_.size(); ++index) {
        regions_[index].topology = std::move(topologies[index]);
        regions_[index].presetDirty = false;
        ++regions_[index].topologyRevision;
    }
    Workspace().shellState = {};
    pendingPaneFocus_.reset();
    const auto viewport = std::ranges::find_if(paneRuntime_.State().panes, [](const auto& item) {
        return item.kind == EditorPaneKind::SceneViewport && item.open;
    });
    document_.activePane =
        viewport == paneRuntime_.State().panes.end() ? std::nullopt : std::optional{viewport->id};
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
        sources[index] = {.dockHost = regions_[index].host, .runtime = &dockRuntime_};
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
