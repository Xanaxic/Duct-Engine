#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/workspace/editor_scene_workspace_defaults.h"
#include "editor-app/app/workspace/editor_scene_workspace_docking.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <ranges>
#include <string_view>

namespace {

using namespace duct::editor;

constexpr EditorWindowHostId kWindow{1};
constexpr EditorWorkspaceHostId kWorkspaceHost{2};
constexpr EditorWorkspaceInstanceId kWorkspace{3};

constexpr auto DockHost(EditorDockRegion region) -> duct::dgui::DguiDockHostId {
    return duct::dgui::DguiDockHostId{101U + static_cast<std::uint64_t>(region)};
}

auto MakeDocument() -> EditorWorkspaceLayoutDocument {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    EXPECT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    constexpr std::array kinds{EditorPaneKind::SceneViewport, EditorPaneKind::Hierarchy,
                               EditorPaneKind::Inspector,     EditorPaneKind::AssetBrowser,
                               EditorPaneKind::Console,       EditorPaneKind::OutputLog};
    EditorWorkspaceLayoutDocument document;
    document.hosts = {
        {.id = kWindow, .kind = EditorWindowHostKind::PrimaryEditor, .stableId = "editor.primary"}};
    document.workspaceRuntime.hosts = {{.id = kWorkspaceHost,
                                        .windowHost = kWindow,
                                        .orderedTabs = {kWorkspace},
                                        .activeTab = kWorkspace,
                                        .primary = true}};
    document.workspaces = {{
        .id = kWorkspace,
        .kind = EditorWorkspaceKind::Scene,
        .stableId = "workspace.scene.primary",
        .dockRegions = {{.region = EditorDockRegion::Documents,
                         .dockHost = DockHost(EditorDockRegion::Documents),
                         .dockHostStableId = "editor.scene.documents",
                         .presetId = "builtin.scene.documents.v2"},
                        {.region = EditorDockRegion::Panels,
                         .dockHost = DockHost(EditorDockRegion::Panels),
                         .dockHostStableId = "editor.scene.panels",
                         .presetId = "builtin.scene.panels.v2"},
                        {.region = EditorDockRegion::Utilities,
                         .dockHost = DockHost(EditorDockRegion::Utilities),
                         .dockHostStableId = "editor.scene.utilities",
                         .presetId = "builtin.scene.utilities.v2"}},
    }};
    std::uint64_t id = 1;
    for (const auto kind : kinds) {
        auto definition = catalog.Unwrap().Definition(kind);
        EXPECT_TRUE(definition.IsOk()) << definition.GetError().Message();
        const auto dockHost = DockHost(definition.Unwrap().get().region);
        document.panes.push_back({
            .stableId = "workspace.scene." + definition.Unwrap().get().stableName,
            .state = {.id = EditorPaneInstanceId{id},
                      .kind = kind,
                      .workspaceKind = EditorWorkspaceKind::Scene,
                      .workspace = kWorkspace,
                      .dockPane = duct::dgui::DguiDockPaneId{id},
                      .windowHost = kWindow,
                      .dockHost = dockHost,
                      .open = true},
        });
        ++id;
    }
    document.activeWorkspace = kWorkspace;
    document.activePane = EditorPaneInstanceId{1};
    return document;
}

auto MakeDocking() -> EditorSceneWorkspaceDocking {
    auto docking = EditorSceneWorkspaceDocking::Create(MakeDocument());
    EXPECT_TRUE(docking.IsOk()) << docking.GetError().Message();
    auto result = std::move(docking).Unwrap();
    auto presets = result.EnsurePresets();
    EXPECT_TRUE(presets.IsOk()) << presets.GetError().Message();
    return result;
}

auto Close(EditorSceneWorkspaceDocking& docking, EditorPaneKind kind) {
    auto pane = docking.Pane(kind);
    EXPECT_TRUE(pane.IsOk()) << pane.GetError().Message();
    auto definition = docking.Catalog().Definition(kind);
    EXPECT_TRUE(definition.IsOk()) << definition.GetError().Message();
    auto topology = docking.Topology(definition.Unwrap().get().region);
    EXPECT_TRUE(topology.IsOk()) << topology.GetError().Message();
    auto closed = docking.ClosePane(pane.Unwrap().get().id, topology.Unwrap().get());
    EXPECT_TRUE(closed.IsOk()) << closed.GetError().Message();
}

auto ActiveTab(const duct::dgui::DguiDockTopologySnapshot& topology,
               duct::dgui::DguiDockPaneId pane) -> bool {
    return std::ranges::any_of(topology.nodes, [pane](const auto& node) {
        const auto* leaf = std::get_if<duct::dgui::DguiDockLeafNode>(&node.content);
        return leaf != nullptr && leaf->activeTab == pane;
    });
}

auto RawFloatingTopology(const duct::dgui::DguiDockTopologySnapshot& accepted,
                         duct::dgui::DguiDockPaneId pane) -> duct::dgui::DguiDockTopologySnapshot {
    auto removed = duct::dgui::RemoveDguiDockPane(accepted, pane);
    EXPECT_TRUE(removed.IsOk()) << removed.GetError().Message();
    auto floating = std::move(removed).Unwrap().next;
    floating.panes.push_back(
        {.id = pane, .semanticNode = std::nullopt, .docked = false, .rawFloating = true});
    std::ranges::sort(floating.panes, {}, [](const auto& item) { return item.id.Value(); });
    EXPECT_TRUE(duct::dgui::ValidateDguiDockTopology(floating).IsOk());
    return floating;
}

TEST(EditorProductMainMenu, ProjectsCatalogNamesAndRuntimeOpenState) {
    auto docking = MakeDocking();
    Close(docking, EditorPaneKind::Hierarchy);

    auto model = ProjectEditorProductMainMenu(std::cref(docking));
    ASSERT_TRUE(model.IsOk()) << model.GetError().Message();
    ASSERT_TRUE(model.Unwrap().workspace.has_value());
    ASSERT_EQ(model.Unwrap().workspace->panels.size(), 2U);
    ASSERT_EQ(model.Unwrap().workspace->utilities.size(), 3U);
    EXPECT_EQ(model.Unwrap().workspace->panels[0].title, "Hierarchy");
    EXPECT_FALSE(model.Unwrap().workspace->panels[0].open);
    EXPECT_EQ(model.Unwrap().workspace->panels[1].title, "Inspector");
    EXPECT_EQ(model.Unwrap().workspace->utilities[0].title, "Asset Browser");
    EXPECT_EQ(model.Unwrap().workspace->utilities[1].title, "Console");
    EXPECT_EQ(model.Unwrap().workspace->utilities[2].title, "Output Log");
}

TEST(EditorProductMainMenu, HasNoWorkspaceCommandsWithoutAnActiveWorkspaceOwner) {
    auto model = ProjectEditorProductMainMenu(std::nullopt);

    ASSERT_TRUE(model.IsOk()) << model.GetError().Message();
    EXPECT_FALSE(model.Unwrap().workspace.has_value());
}

TEST(EditorSceneWorkspaceDefaults, BuildInitializesTheCanonicalSceneWorkspace) {
    auto defaults = BuildDefaultEditorSceneWorkspaceDocument();

    ASSERT_TRUE(defaults.IsOk()) << defaults.GetError().Message();
    ASSERT_EQ(defaults.Unwrap().workspaces.size(), 1U);
    ASSERT_EQ(defaults.Unwrap().panes.size(), 6U);
    EXPECT_EQ(defaults.Unwrap().workspaces.front().kind, EditorWorkspaceKind::Scene);
    EXPECT_EQ(defaults.Unwrap().workspaces.front().shellState.contextDeckOpen,
              EditorWorkspaceShellState{}.contextDeckOpen);
    EXPECT_EQ(defaults.Unwrap().workspaces.front().shellState.utilitiesOpen,
              EditorWorkspaceShellState{}.utilitiesOpen);
    ASSERT_TRUE(defaults.Unwrap().activePane.has_value());
    const auto active = std::ranges::find_if(defaults.Unwrap().panes, [&](const auto& pane) {
        return pane.state.id == *defaults.Unwrap().activePane;
    });
    ASSERT_NE(active, defaults.Unwrap().panes.end());
    EXPECT_EQ(active->state.kind, EditorPaneKind::SceneViewport);
    EXPECT_TRUE(std::ranges::all_of(defaults.Unwrap().panes,
                                    [](const auto& pane) { return pane.state.open; }));
}

TEST(EditorSceneWorkspaceDocking, HidePaneUsesStableInstanceAndIsIdempotent) {
    auto docking = MakeDocking();
    auto output = docking.Pane(EditorPaneKind::OutputLog);
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    const auto instance = output.Unwrap().get().id;
    const auto dockPane = output.Unwrap().get().dockPane;
    const auto beforeRevision = docking.TopologyRevision(EditorDockRegion::Utilities).Unwrap();

    auto hidden = docking.HidePane(instance);
    ASSERT_TRUE(hidden.IsOk()) << hidden.GetError().Message();
    output = docking.Pane(EditorPaneKind::OutputLog);
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    EXPECT_EQ(output.Unwrap().get().id, instance);
    EXPECT_EQ(output.Unwrap().get().dockPane, dockPane);
    EXPECT_FALSE(output.Unwrap().get().open);
    EXPECT_EQ(docking.TopologyRevision(EditorDockRegion::Utilities).Unwrap(), beforeRevision + 1U);

    hidden = docking.HidePane(instance);
    ASSERT_TRUE(hidden.IsOk()) << hidden.GetError().Message();
    EXPECT_EQ(docking.TopologyRevision(EditorDockRegion::Utilities).Unwrap(), beforeRevision + 1U);

    auto shown = docking.ShowPane(instance);
    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    output = docking.Pane(EditorPaneKind::OutputLog);
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    EXPECT_EQ(output.Unwrap().get().id, instance);
    EXPECT_EQ(output.Unwrap().get().dockPane, dockPane);
    EXPECT_TRUE(output.Unwrap().get().open);
}

TEST(EditorSceneWorkspaceDocking, RequiredViewportCannotEnterHideVisibilityControl) {
    auto docking = MakeDocking();
    auto viewport = docking.Pane(EditorPaneKind::SceneViewport);
    ASSERT_TRUE(viewport.IsOk()) << viewport.GetError().Message();

    auto hidden = docking.HidePane(viewport.Unwrap().get().id);
    EXPECT_TRUE(hidden.IsErr());
    viewport = docking.Pane(EditorPaneKind::SceneViewport);
    ASSERT_TRUE(viewport.IsOk()) << viewport.GetError().Message();
    EXPECT_TRUE(viewport.Unwrap().get().open);
}

TEST(EditorSceneWorkspaceDocking, RegionCapabilitiesSeparateNativeExtractionFromFloatingPolicy) {
    auto docking = MakeDocking();
    const auto documents = docking.Capabilities(EditorDockRegion::Documents);
    const auto panels = docking.Capabilities(EditorDockRegion::Panels);
    const auto utilities = docking.Capabilities(EditorDockRegion::Utilities);
    ASSERT_TRUE(documents.IsOk() && panels.IsOk() && utilities.IsOk());

    EXPECT_TRUE(
        duct::dgui::HasFlag(documents.Unwrap(), duct::dgui::DguiDockHostCapability::UserSplit));
    EXPECT_TRUE(duct::dgui::HasFlag(documents.Unwrap(),
                                    duct::dgui::DguiDockHostCapability::NativeTabExtraction));
    EXPECT_FALSE(
        duct::dgui::HasFlag(panels.Unwrap(), duct::dgui::DguiDockHostCapability::UserSplit));
    EXPECT_TRUE(duct::dgui::HasFlag(panels.Unwrap(),
                                    duct::dgui::DguiDockHostCapability::NativeTabExtraction));
    EXPECT_EQ(utilities.Unwrap(), duct::dgui::DguiDockHostCapability::None);
}

TEST(EditorSceneWorkspaceDocking, PanelDockIntentProducesOnlyVerticalTwoLeafShapes) {
    for (const auto placement :
         {EditorPaneDockPlacement::SplitBefore, EditorPaneDockPlacement::SplitAfter}) {
        SCOPED_TRACE(static_cast<int>(placement));
        auto docking = MakeDocking();
        const auto hierarchy = docking.Pane(EditorPaneKind::Hierarchy);
        const auto inspector = docking.Pane(EditorPaneKind::Inspector);
        ASSERT_TRUE(hierarchy.IsOk() && inspector.IsOk());
        const auto hierarchyId = hierarchy.Unwrap().get().id;
        const auto hierarchyDockPane = hierarchy.Unwrap().get().dockPane;
        const auto inspectorId = inspector.Unwrap().get().id;
        const auto inspectorDockPane = inspector.Unwrap().get().dockPane;

        const auto beforeRevision = docking.TopologyRevision(EditorDockRegion::Panels).Unwrap();
        auto applied = docking.ApplyPaneDockIntent(
            {.source = hierarchyId, .target = inspectorId, .placement = placement});
        ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
        EXPECT_EQ(docking.TopologyRevision(EditorDockRegion::Panels).Unwrap(), beforeRevision + 1U);

        const auto topology = docking.Topology(EditorDockRegion::Panels).Unwrap().get();
        ASSERT_TRUE(topology.root.has_value());
        EXPECT_EQ(topology.panes.size(), 2U);
        EXPECT_TRUE(std::ranges::all_of(topology.panes, [](const auto& pane) {
            return pane.docked && !pane.rawFloating && pane.semanticNode.has_value();
        }));
        ASSERT_EQ(topology.nodes.size(), 3U);
        const auto root = std::ranges::find(topology.nodes, *topology.root,
                                            &duct::dgui::DguiDockSemanticNode::id);
        ASSERT_NE(root, topology.nodes.end());
        const auto* split = std::get_if<duct::dgui::DguiDockSplitNode>(&root->content);
        ASSERT_NE(split, nullptr);
        EXPECT_EQ(split->axis, duct::dgui::DguiDockSplitAxis::Vertical);
        const auto expectedFirst = placement == EditorPaneDockPlacement::SplitBefore
                                       ? hierarchyDockPane
                                       : inspectorDockPane;
        const auto first = std::ranges::find(topology.nodes, split->firstChild,
                                             &duct::dgui::DguiDockSemanticNode::id);
        ASSERT_NE(first, topology.nodes.end());
        const auto* firstLeaf = std::get_if<duct::dgui::DguiDockLeafNode>(&first->content);
        ASSERT_NE(firstLeaf, nullptr);
        ASSERT_EQ(firstLeaf->tabs.size(), 1U);
        EXPECT_EQ(firstLeaf->tabs.front(), expectedFirst);
        EXPECT_EQ(docking.PendingPaneFocus(), hierarchyId);
    }
}

TEST(EditorSceneWorkspaceDocking, NativeTabObservationCommitsDuringReleaseSettlement) {
    auto docking = MakeDocking();
    const auto hierarchy = docking.Pane(EditorPaneKind::Hierarchy);
    const auto inspector = docking.Pane(EditorPaneKind::Inspector);
    ASSERT_TRUE(hierarchy.IsOk() && inspector.IsOk());
    const auto hierarchyDockPane = hierarchy.Unwrap().get().dockPane;
    const auto inspectorDockPane = inspector.Unwrap().get().dockPane;
    const auto accepted = docking.Topology(EditorDockRegion::Panels);
    ASSERT_TRUE(accepted.IsOk()) << accepted.GetError().Message();
    const auto acceptedInspector = std::ranges::find(
        accepted.Unwrap().get().panes, inspectorDockPane, &duct::dgui::DguiDockPaneTopology::id);
    ASSERT_NE(acceptedInspector, accepted.Unwrap().get().panes.end());
    ASSERT_TRUE(acceptedInspector->semanticNode.has_value());
    const auto targetNode = *acceptedInspector->semanticNode;

    auto merged = accepted.Unwrap().get();
    merged.root = targetNode;
    merged.nodes = {{
        .id = targetNode,
        .content =
            duct::dgui::DguiDockLeafNode{
                .tabs = {inspectorDockPane, hierarchyDockPane},
                .activeTab = hierarchyDockPane,
                .persistent = false,
            },
    }};
    for (auto& pane : merged.panes) {
        pane.semanticNode = targetNode;
        pane.docked = true;
        pane.rawFloating = false;
    }
    ASSERT_TRUE(duct::dgui::ValidateDguiDockTopology(merged).IsOk());

    const auto floating = RawFloatingTopology(accepted.Unwrap().get(), hierarchyDockPane);
    auto observed = docking.ObserveTopology(EditorDockRegion::Panels, floating,
                                            EditorDockObservationPhase::ReleasePending);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    observed = docking.ObserveTopology(EditorDockRegion::Panels, merged,
                                       EditorDockObservationPhase::Settled);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();

    const auto committed = docking.Topology(EditorDockRegion::Panels);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    ASSERT_EQ(committed.Unwrap().get().nodes.size(), 1U);
    const auto* leaf =
        std::get_if<duct::dgui::DguiDockLeafNode>(&committed.Unwrap().get().nodes.front().content);
    ASSERT_NE(leaf, nullptr);
    EXPECT_EQ(leaf->tabs, (std::vector{inspectorDockPane, hierarchyDockPane}));
    EXPECT_EQ(leaf->activeTab, hierarchyDockPane);
}

TEST(EditorSceneWorkspaceDocking, PanelDockIntentRejectsCrossRegionWithoutMutation) {
    auto docking = MakeDocking();
    const auto hierarchy = docking.Pane(EditorPaneKind::Hierarchy);
    const auto viewport = docking.Pane(EditorPaneKind::SceneViewport);
    ASSERT_TRUE(hierarchy.IsOk() && viewport.IsOk());
    const auto beforeRevision = docking.TopologyRevision(EditorDockRegion::Panels).Unwrap();
    const auto before = docking.Topology(EditorDockRegion::Panels).Unwrap().get();

    auto applied = docking.ApplyPaneDockIntent({.source = hierarchy.Unwrap().get().id,
                                                .target = viewport.Unwrap().get().id,
                                                .placement = EditorPaneDockPlacement::SplitBefore});
    EXPECT_TRUE(applied.IsErr());
    EXPECT_EQ(docking.TopologyRevision(EditorDockRegion::Panels).Unwrap(), beforeRevision);
    const auto after = docking.Topology(EditorDockRegion::Panels).Unwrap().get();
    EXPECT_EQ(after.root, before.root);
    EXPECT_EQ(after.nodes.size(), before.nodes.size());
    EXPECT_EQ(after.panes.size(), before.panes.size());
}

TEST(EditorSceneWorkspaceDocking, InvalidPanelSplitIsRejectedAndStableTopologyIsReplayed) {
    auto docking = MakeDocking();
    const auto beforeRevision = docking.TopologyRevision(EditorDockRegion::Panels).Unwrap();
    const auto before = docking.Topology(EditorDockRegion::Panels).Unwrap().get();
    auto invalid = before;
    const auto root =
        std::ranges::find(invalid.nodes, *invalid.root, &duct::dgui::DguiDockSemanticNode::id);
    ASSERT_NE(root, invalid.nodes.end());
    auto* split = std::get_if<duct::dgui::DguiDockSplitNode>(&root->content);
    ASSERT_NE(split, nullptr);
    split->axis = duct::dgui::DguiDockSplitAxis::Horizontal;
    ASSERT_TRUE(duct::dgui::ValidateDguiDockTopology(invalid).IsOk());

    auto observed = docking.ObserveTopology(EditorDockRegion::Panels, std::move(invalid),
                                            EditorDockObservationPhase::Settled);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    EXPECT_EQ(docking.TopologyRevision(EditorDockRegion::Panels).Unwrap(), beforeRevision + 1U);
    const auto after = docking.Topology(EditorDockRegion::Panels).Unwrap().get();
    EXPECT_EQ(after.root, before.root);
    EXPECT_EQ(after.nodes.size(), before.nodes.size());
    EXPECT_EQ(after.panes.size(), before.panes.size());
    const auto afterRoot =
        std::ranges::find(after.nodes, *after.root, &duct::dgui::DguiDockSemanticNode::id);
    ASSERT_NE(afterRoot, after.nodes.end());
    const auto* afterSplit = std::get_if<duct::dgui::DguiDockSplitNode>(&afterRoot->content);
    ASSERT_NE(afterSplit, nullptr);
    EXPECT_EQ(afterSplit->axis, duct::dgui::DguiDockSplitAxis::Vertical);
}

TEST(EditorSceneWorkspaceDocking, PanelContainerIdentityCannotMasqueradeAsMergedLeaf) {
    auto docking = MakeDocking();
    const auto beforeRevision = docking.TopologyRevision(EditorDockRegion::Panels).Unwrap();
    const auto before = docking.Topology(EditorDockRegion::Panels).Unwrap().get();
    ASSERT_TRUE(before.root.has_value());

    auto invalid = before;
    std::vector<duct::dgui::DguiDockPaneId> tabs;
    tabs.reserve(invalid.panes.size());
    for (auto& pane : invalid.panes) {
        tabs.push_back(pane.id);
        pane.semanticNode = *invalid.root;
        pane.docked = true;
        pane.rawFloating = false;
    }
    invalid.nodes = {{
        .id = *invalid.root,
        .content =
            duct::dgui::DguiDockLeafNode{
                .tabs = tabs,
                .activeTab = tabs.front(),
            },
    }};
    ASSERT_TRUE(duct::dgui::ValidateDguiDockTopology(invalid).IsOk());

    auto observed = docking.ObserveTopology(EditorDockRegion::Panels, std::move(invalid),
                                            EditorDockObservationPhase::Settled);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    EXPECT_EQ(docking.TopologyRevision(EditorDockRegion::Panels).Unwrap(), beforeRevision + 1U);
    const auto after = docking.Topology(EditorDockRegion::Panels).Unwrap().get();
    EXPECT_EQ(after.root, before.root);
    EXPECT_EQ(after.nodes.size(), before.nodes.size());
    const auto afterRoot =
        std::ranges::find(after.nodes, *after.root, &duct::dgui::DguiDockSemanticNode::id);
    ASSERT_NE(afterRoot, after.nodes.end());
    EXPECT_TRUE(std::holds_alternative<duct::dgui::DguiDockSplitNode>(afterRoot->content));
}

TEST(EditorSceneWorkspaceDocking, RawFloatingWaitsForNativeReleaseThenRollsBackAtomically) {
    auto docking = MakeDocking();
    const auto hierarchy = docking.Pane(EditorPaneKind::Hierarchy);
    ASSERT_TRUE(hierarchy.IsOk()) << hierarchy.GetError().Message();
    const auto hierarchyDockPane = hierarchy.Unwrap().get().dockPane;
    const auto accepted = docking.Topology(EditorDockRegion::Panels);
    ASSERT_TRUE(accepted.IsOk()) << accepted.GetError().Message();
    const auto acceptedRevision = docking.TopologyRevision(EditorDockRegion::Panels);
    ASSERT_TRUE(acceptedRevision.IsOk()) << acceptedRevision.GetError().Message();
    const auto floating = RawFloatingTopology(accepted.Unwrap().get(), hierarchyDockPane);

    auto observed = docking.ObserveTopology(EditorDockRegion::Panels, floating,
                                            EditorDockObservationPhase::Dragging);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    EXPECT_EQ(docking.TopologyRevision(EditorDockRegion::Panels).Unwrap(),
              acceptedRevision.Unwrap());
    EXPECT_TRUE(ActiveTab(docking.Topology(EditorDockRegion::Panels).Unwrap().get(),
                          hierarchy.Unwrap().get().dockPane));

    observed = docking.ObserveTopology(EditorDockRegion::Panels, floating,
                                       EditorDockObservationPhase::ReleasePending);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    EXPECT_EQ(docking.TopologyRevision(EditorDockRegion::Panels).Unwrap(),
              acceptedRevision.Unwrap());

    observed = docking.ObserveTopology(EditorDockRegion::Panels, floating,
                                       EditorDockObservationPhase::Settled);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    EXPECT_EQ(docking.TopologyRevision(EditorDockRegion::Panels).Unwrap(),
              acceptedRevision.Unwrap());

    observed = docking.ObserveTopology(EditorDockRegion::Panels, floating,
                                       EditorDockObservationPhase::Settled);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    EXPECT_EQ(docking.TopologyRevision(EditorDockRegion::Panels).Unwrap(),
              acceptedRevision.Unwrap() + 1U);
    EXPECT_TRUE(ActiveTab(docking.Topology(EditorDockRegion::Panels).Unwrap().get(),
                          hierarchy.Unwrap().get().dockPane));
}

TEST(EditorSceneWorkspaceDocking, LegalDockCommitWinsDuringNativeReleaseSettlement) {
    auto docking = MakeDocking();
    const auto hierarchy = docking.Pane(EditorPaneKind::Hierarchy);
    ASSERT_TRUE(hierarchy.IsOk()) << hierarchy.GetError().Message();
    const auto hierarchyDockPane = hierarchy.Unwrap().get().dockPane;
    const auto accepted = docking.Topology(EditorDockRegion::Panels);
    ASSERT_TRUE(accepted.IsOk()) << accepted.GetError().Message();
    const auto acceptedRevision = docking.TopologyRevision(EditorDockRegion::Panels);
    ASSERT_TRUE(acceptedRevision.IsOk()) << acceptedRevision.GetError().Message();
    const auto floating = RawFloatingTopology(accepted.Unwrap().get(), hierarchyDockPane);

    auto observed = docking.ObserveTopology(EditorDockRegion::Panels, floating,
                                            EditorDockObservationPhase::ReleasePending);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    observed = docking.ObserveTopology(EditorDockRegion::Panels, accepted.Unwrap().get(),
                                       EditorDockObservationPhase::Settled);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();

    EXPECT_EQ(docking.TopologyRevision(EditorDockRegion::Panels).Unwrap(),
              acceptedRevision.Unwrap());
    const auto settled = docking.Topology(EditorDockRegion::Panels);
    ASSERT_TRUE(settled.IsOk()) << settled.GetError().Message();
    const auto settledPane = std::ranges::find(settled.Unwrap().get().panes, hierarchyDockPane,
                                               &duct::dgui::DguiDockPaneTopology::id);
    ASSERT_NE(settledPane, settled.Unwrap().get().panes.end());
    EXPECT_TRUE(settledPane->docked);
    EXPECT_FALSE(settledPane->rawFloating);
}

TEST(EditorSceneWorkspaceDocking, ShowOpenPaneActivatesAndIsOtherwiseIdempotent) {
    auto docking = MakeDocking();
    auto output = docking.Pane(EditorPaneKind::OutputLog);
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();

    auto shown = docking.ShowPane(output.Unwrap().get().id);
    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    EXPECT_TRUE(shown.Unwrap().topologyChanged);
    auto topology = docking.Topology(EditorDockRegion::Utilities);
    ASSERT_TRUE(topology.IsOk()) << topology.GetError().Message();
    EXPECT_TRUE(ActiveTab(topology.Unwrap().get(), output.Unwrap().get().dockPane));

    const auto revision = docking.TopologyRevision(EditorDockRegion::Utilities).Unwrap();
    shown = docking.ShowPane(output.Unwrap().get().id);
    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    EXPECT_FALSE(shown.Unwrap().topologyChanged);
    EXPECT_EQ(docking.TopologyRevision(EditorDockRegion::Utilities).Unwrap(), revision);
    EXPECT_EQ(docking.PendingPaneFocus(), output.Unwrap().get().id);
}

TEST(EditorSceneWorkspaceDocking, FocusRequestSurvivesUntilNativeFactConfirmsIt) {
    auto docking = MakeDocking();
    auto output = docking.Pane(EditorPaneKind::OutputLog);
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    const auto pane = output.Unwrap().get().id;
    ASSERT_TRUE(docking.ShowPane(pane).IsOk());

    auto unconfirmed = docking.ObservePaneFocus({.pane = pane});
    ASSERT_TRUE(unconfirmed.IsOk()) << unconfirmed.GetError().Message();
    EXPECT_FALSE(unconfirmed.Unwrap());
    EXPECT_EQ(docking.PendingPaneFocus(), pane);

    auto confirmed = docking.ObservePaneFocus({.pane = pane, .activeTab = true});
    ASSERT_TRUE(confirmed.IsOk()) << confirmed.GetError().Message();
    EXPECT_TRUE(confirmed.Unwrap());
    EXPECT_FALSE(docking.PendingPaneFocus().has_value());
}

TEST(EditorSceneWorkspaceDocking, UnmaterializedRegionsCaptureProductStateWithoutNativeBlobs) {
    auto created = EditorSceneWorkspaceDocking::Create(MakeDocument());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto docking = std::move(created).Unwrap();
    ASSERT_TRUE(docking.EnsurePresets().IsOk());

    auto captured = docking.CaptureLayout();

    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    ASSERT_EQ(captured.Unwrap().dockHosts.size(), 3U);
    EXPECT_TRUE(std::ranges::none_of(captured.Unwrap().dockHosts,
                                     [](const auto& host) { return host.blob.has_value(); }));
}

TEST(EditorSceneWorkspaceDocking, MaterializationEvidenceCannotBypassAcceptedNativeTopology) {
    auto docking = MakeDocking();
    const auto revision = docking.TopologyRevision(EditorDockRegion::Panels);
    ASSERT_TRUE(revision.IsOk()) << revision.GetError().Message();
    const std::array materialized = {
        EditorDockRegionMaterialization{.region = EditorDockRegion::Panels,
                                        .topologyRevision = revision.Unwrap(),
                                        .phase = EditorDockObservationPhase::Settled},
    };
    ASSERT_TRUE(docking.FinalizeFrameMaterialization(materialized).IsOk());

    auto captured = docking.CaptureLayout();

    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    EXPECT_TRUE(std::ranges::none_of(captured.Unwrap().dockHosts,
                                     [](const auto& host) { return host.blob.has_value(); }));
}

TEST(EditorSceneWorkspaceDocking, ShowClosedPaneReusesIdentityAndValidTabAnchor) {
    auto docking = MakeDocking();
    auto output = docking.Pane(EditorPaneKind::OutputLog);
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    const auto instance = output.Unwrap().get().id;
    const auto dockPane = output.Unwrap().get().dockPane;
    Close(docking, EditorPaneKind::OutputLog);

    auto shown = docking.ShowPane(instance);
    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    EXPECT_TRUE(shown.Unwrap().topologyChanged);
    EXPECT_FALSE(shown.Unwrap().recoveryReason.has_value());
    output = docking.Pane(EditorPaneKind::OutputLog);
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    EXPECT_EQ(output.Unwrap().get().id, instance);
    EXPECT_EQ(output.Unwrap().get().dockPane, dockPane);
    EXPECT_TRUE(output.Unwrap().get().open);
}

TEST(EditorSceneWorkspaceDocking, ClosedPanelRestoresBesideSiblingWithRememberedRatio) {
    auto docking = MakeDocking();
    auto hierarchy = docking.Pane(EditorPaneKind::Hierarchy);
    ASSERT_TRUE(hierarchy.IsOk()) << hierarchy.GetError().Message();
    const auto instance = hierarchy.Unwrap().get().id;
    const auto dockPane = hierarchy.Unwrap().get().dockPane;
    auto arranged = docking.Topology(EditorDockRegion::Panels).Unwrap().get();
    const auto root = std::ranges::find(arranged.nodes, scene_preset_nodes::Panels,
                                        &duct::dgui::DguiDockSemanticNode::id);
    ASSERT_NE(root, arranged.nodes.end());
    auto* split = std::get_if<duct::dgui::DguiDockSplitNode>(&root->content);
    ASSERT_NE(split, nullptr);
    split->splitRatio = 0.63F;
    ASSERT_TRUE(docking
                    .ObserveTopology(EditorDockRegion::Panels, std::move(arranged),
                                     EditorDockObservationPhase::Settled)
                    .IsOk());
    Close(docking, EditorPaneKind::Hierarchy);

    auto shown = docking.ShowPane(instance);
    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    EXPECT_FALSE(shown.Unwrap().recoveryReason.has_value());
    auto topology = docking.Topology(EditorDockRegion::Panels);
    ASSERT_TRUE(topology.IsOk()) << topology.GetError().Message();
    EXPECT_TRUE(ActiveTab(topology.Unwrap().get(), dockPane));
    const auto restoredRoot =
        std::ranges::find(topology.Unwrap().get().nodes, scene_preset_nodes::Panels,
                          &duct::dgui::DguiDockSemanticNode::id);
    ASSERT_NE(restoredRoot, topology.Unwrap().get().nodes.end());
    const auto* restoredSplit = std::get_if<duct::dgui::DguiDockSplitNode>(&restoredRoot->content);
    ASSERT_NE(restoredSplit, nullptr);
    EXPECT_FLOAT_EQ(restoredSplit->splitRatio, 0.63F);
    EXPECT_EQ(restoredSplit->firstChild, scene_preset_nodes::Hierarchy);
    EXPECT_EQ(restoredSplit->secondChild, scene_preset_nodes::Inspector);
}

TEST(EditorSceneWorkspaceDocking, ClosedLowerPanelRestoresAfterSiblingWithRememberedRatio) {
    auto docking = MakeDocking();
    auto inspector = docking.Pane(EditorPaneKind::Inspector);
    ASSERT_TRUE(inspector.IsOk()) << inspector.GetError().Message();
    const auto instance = inspector.Unwrap().get().id;
    const auto dockPane = inspector.Unwrap().get().dockPane;
    auto arranged = docking.Topology(EditorDockRegion::Panels).Unwrap().get();
    const auto root = std::ranges::find(arranged.nodes, scene_preset_nodes::Panels,
                                        &duct::dgui::DguiDockSemanticNode::id);
    ASSERT_NE(root, arranged.nodes.end());
    auto* split = std::get_if<duct::dgui::DguiDockSplitNode>(&root->content);
    ASSERT_NE(split, nullptr);
    split->splitRatio = 0.63F;
    ASSERT_TRUE(docking
                    .ObserveTopology(EditorDockRegion::Panels, std::move(arranged),
                                     EditorDockObservationPhase::Settled)
                    .IsOk());
    Close(docking, EditorPaneKind::Inspector);

    auto shown = docking.ShowPane(instance);

    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    EXPECT_FALSE(shown.Unwrap().recoveryReason.has_value());
    auto topology = docking.Topology(EditorDockRegion::Panels);
    ASSERT_TRUE(topology.IsOk()) << topology.GetError().Message();
    EXPECT_TRUE(ActiveTab(topology.Unwrap().get(), dockPane));
    const auto restoredRoot =
        std::ranges::find(topology.Unwrap().get().nodes, scene_preset_nodes::Panels,
                          &duct::dgui::DguiDockSemanticNode::id);
    ASSERT_NE(restoredRoot, topology.Unwrap().get().nodes.end());
    const auto* restoredSplit = std::get_if<duct::dgui::DguiDockSplitNode>(&restoredRoot->content);
    ASSERT_NE(restoredSplit, nullptr);
    EXPECT_FLOAT_EQ(restoredSplit->splitRatio, 0.63F);
    EXPECT_EQ(restoredSplit->firstChild, scene_preset_nodes::Hierarchy);
    EXPECT_EQ(restoredSplit->secondChild, scene_preset_nodes::Inspector);
}

TEST(EditorSceneWorkspaceDocking, IllegalPersistedPanelAnchorUsesPresetWithoutPartialCommit) {
    auto document = MakeDocument();
    auto& hierarchy = document.panes[1].state;
    const auto hierarchyId = hierarchy.id;
    hierarchy.returnAnchor = {
        .workspace = kWorkspace,
        .region = EditorDockRegion::Panels,
        .sibling = document.panes[2].state.id,
        .splitDirection = EditorDockSplitDirection::Horizontal,
        .placement = EditorDockPlacementRelative::Before,
        .splitRatio = 0.63F,
    };
    hierarchy.open = false;
    hierarchy.windowHost.reset();
    hierarchy.dockHost.reset();
    auto created = EditorSceneWorkspaceDocking::Create(std::move(document));
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto docking = std::move(created).Unwrap();
    ASSERT_TRUE(docking.EnsurePresets().IsOk());

    auto shown = docking.ShowPane(hierarchyId);

    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    EXPECT_EQ(shown.Unwrap().recoveryReason, EditorPaneRecoveryReason::InvalidReturnAnchor);
    const auto topology = docking.Topology(EditorDockRegion::Panels);
    ASSERT_TRUE(topology.IsOk()) << topology.GetError().Message();
    const auto root = std::ranges::find(topology.Unwrap().get().nodes, scene_preset_nodes::Panels,
                                        &duct::dgui::DguiDockSemanticNode::id);
    ASSERT_NE(root, topology.Unwrap().get().nodes.end());
    const auto* split = std::get_if<duct::dgui::DguiDockSplitNode>(&root->content);
    ASSERT_NE(split, nullptr);
    EXPECT_EQ(split->axis, duct::dgui::DguiDockSplitAxis::Vertical);
    EXPECT_FLOAT_EQ(split->splitRatio, 0.42F);
}

TEST(EditorSceneWorkspaceDocking, EmptyRegionsRematerializeWithRememberedExtents) {
    auto docking = MakeDocking();
    auto shell = docking.ShellState();
    shell.panelWidthLogical = 271.0F;
    shell.utilityHeightLogical = 319.0F;
    shell.utilitiesOpen = false;
    ASSERT_TRUE(docking.SetShellState(shell).IsOk());
    Close(docking, EditorPaneKind::Hierarchy);
    Close(docking, EditorPaneKind::Inspector);
    Close(docking, EditorPaneKind::AssetBrowser);
    Close(docking, EditorPaneKind::Console);
    Close(docking, EditorPaneKind::OutputLog);

    auto inspector = docking.Pane(EditorPaneKind::Inspector);
    auto output = docking.Pane(EditorPaneKind::OutputLog);
    ASSERT_TRUE(inspector.IsOk() && output.IsOk());
    const auto inspectorId = inspector.Unwrap().get().id;
    const auto outputId = output.Unwrap().get().id;
    auto shownInspector = docking.ShowPane(inspectorId);
    ASSERT_TRUE(shownInspector.IsOk()) << shownInspector.GetError().Message();
    auto shownOutput = docking.ShowPane(outputId);
    ASSERT_TRUE(shownOutput.IsOk()) << shownOutput.GetError().Message();
    EXPECT_FLOAT_EQ(docking.ShellState().panelWidthLogical, 271.0F);
    EXPECT_FLOAT_EQ(docking.ShellState().utilityHeightLogical, 319.0F);
    EXPECT_TRUE(docking.ShellState().utilitiesOpen);
    EXPECT_EQ(docking.Panes(EditorDockRegion::Panels).Unwrap().size(), 1U);
    EXPECT_EQ(docking.Panes(EditorDockRegion::Utilities).Unwrap().size(), 1U);
}

TEST(EditorSceneWorkspaceDocking, RequiredViewportCannotEnterShowRecovery) {
    auto docking = MakeDocking();
    auto viewport = docking.Pane(EditorPaneKind::SceneViewport);
    ASSERT_TRUE(viewport.IsOk()) << viewport.GetError().Message();
    const auto before = docking.Document();

    auto shown = docking.ShowPane(viewport.Unwrap().get().id);
    EXPECT_TRUE(shown.IsErr());
    const auto after = docking.Document();
    EXPECT_EQ(after.panes.size(), before.panes.size());
    EXPECT_EQ(after.activePane, before.activePane);
}

TEST(EditorSceneWorkspaceDocking, ResetRestoresDefaultVisibilityGeometryAndFocus) {
    auto docking = MakeDocking();
    Close(docking, EditorPaneKind::Hierarchy);
    Close(docking, EditorPaneKind::Inspector);
    Close(docking, EditorPaneKind::AssetBrowser);
    Close(docking, EditorPaneKind::Console);
    Close(docking, EditorPaneKind::OutputLog);
    const auto before = docking.PaneState();
    auto shell = docking.ShellState();
    shell.contextDeckOpen = false;
    shell.utilitiesOpen = false;
    shell.panelWidthLogical = 222.0F;
    shell.utilityHeightLogical = 333.0F;
    ASSERT_TRUE(docking.SetShellState(shell).IsOk());

    ASSERT_TRUE(docking.ResetWorkspaceLayout().IsOk());
    for (const auto& pane : docking.PaneState().panes) {
        EXPECT_TRUE(pane.open);
        EXPECT_TRUE(pane.windowHost.has_value());
        EXPECT_TRUE(pane.dockHost.has_value());
        EXPECT_FALSE(pane.returnAnchor.has_value());
        const auto previous =
            std::ranges::find(before.panes, pane.id, &EditorPaneInstanceState::id);
        ASSERT_NE(previous, before.panes.end());
        EXPECT_EQ(pane.id, previous->id);
        EXPECT_EQ(pane.dockPane, previous->dockPane);
    }
    const EditorWorkspaceShellState defaults;
    EXPECT_EQ(docking.ShellState().contextDeckOpen, defaults.contextDeckOpen);
    EXPECT_EQ(docking.ShellState().utilitiesOpen, defaults.utilitiesOpen);
    EXPECT_FLOAT_EQ(docking.ShellState().panelWidthLogical, defaults.panelWidthLogical);
    EXPECT_FLOAT_EQ(docking.ShellState().utilityHeightLogical, defaults.utilityHeightLogical);

    auto viewport = docking.Pane(EditorPaneKind::SceneViewport);
    ASSERT_TRUE(viewport.IsOk()) << viewport.GetError().Message();
    EXPECT_EQ(docking.Document().activePane, viewport.Unwrap().get().id);
    EXPECT_EQ(docking.PendingPaneFocus(), viewport.Unwrap().get().id);
    EXPECT_TRUE(ActiveTab(docking.Topology(EditorDockRegion::Documents).Unwrap().get(),
                          viewport.Unwrap().get().dockPane));

    const auto panels = docking.Topology(EditorDockRegion::Panels);
    const auto utilities = docking.Topology(EditorDockRegion::Utilities);
    ASSERT_TRUE(panels.IsOk()) << panels.GetError().Message();
    ASSERT_TRUE(utilities.IsOk()) << utilities.GetError().Message();
    EXPECT_EQ(panels.Unwrap().get().panes.size(), 2U);
    EXPECT_EQ(utilities.Unwrap().get().panes.size(), 3U);

    auto captured = docking.CaptureLayout();
    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    ASSERT_EQ(captured.Unwrap().dockHosts.size(), 3U);
    for (const auto& host : captured.Unwrap().dockHosts) {
        EXPECT_FALSE(host.blob.has_value());
    }
}

} // namespace
