#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/workspace/editor_pane_identity.h"
#include "editor-app/app/workspace/editor_scene_workspace_defaults.h"
#include "editor-app/app/workspace/editor_scene_workspace_docking.h"
#include "editor_formal_pane_registry_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <ranges>
#include <string>
#include <string_view>

namespace {

using namespace duct::editor;
using duct::editor::test_support::SharedFormalFrozenEditorPaneRegistry;

constexpr EditorWindowHostId kWindow{1};
constexpr EditorWorkspaceHostId kWorkspaceHost{2};
constexpr EditorWorkspaceInstanceId kWorkspace{3};

constexpr std::array kAcceptedRegions{EditorDockRegion::Documents, EditorDockRegion::Panels,
                                      EditorDockRegion::Utilities};

struct AcceptedRegionSnapshot {
    EditorDockRegion region = EditorDockRegion::Documents;
    duct::dgui::DguiDockTopologySnapshot topology{};
    std::uint64_t revision = 0;
    bool nativeBlobPresent = false;
};

// AcceptedWorkspaceSnapshot is deliberately test-only. Its field list freezes the accepted
// workspace boundary: product document, Pane runtime state, all three Region topology/revision
// pairs, shell state, active Pane, per-Region native blob presence, and a serialized v3 bundle.
struct AcceptedWorkspaceSnapshot {
    EditorWorkspaceLayoutDocument document{};
    EditorPaneRuntimeState paneState{};
    std::array<AcceptedRegionSnapshot, kAcceptedRegions.size()> regions{};
    EditorWorkspaceShellState shell{};
    std::optional<EditorPaneInstanceId> activePane{};
    std::string serializedLayout{};
};

constexpr auto DockHost(EditorDockRegion region) -> duct::dgui::DguiDockHostId {
    return duct::dgui::DguiDockHostId{101U + static_cast<std::uint64_t>(region)};
}

auto MakeDocument() -> EditorWorkspaceLayoutDocument {
    const auto& registry = SharedFormalFrozenEditorPaneRegistry();
    constexpr std::array keys{kEditorSceneViewportStableKey, kEditorHierarchyStableKey,
                              kEditorInspectorStableKey,     kEditorAssetBrowserStableKey,
                              kEditorConsoleStableKey,       kEditorOutputLogStableKey};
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
    for (const auto key : keys) {
        auto contract = ResolveEditorPaneLayoutContract(registry, MakeEditorPaneStableKey(key));
        EXPECT_TRUE(contract.IsOk()) << contract.GetError().Message();
        const auto dockHost = DockHost(contract.Unwrap().region);
        document.panes.push_back({
            .stableId = "workspace.scene." + std::string{key},
            .state = {.id = EditorPaneInstanceId{id},
                      .stableKey = MakeEditorPaneStableKey(key),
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
    auto docking =
        EditorSceneWorkspaceDocking::Create(MakeDocument(), SharedFormalFrozenEditorPaneRegistry());
    EXPECT_TRUE(docking.IsOk()) << docking.GetError().Message();
    auto result = std::move(docking).Unwrap();
    auto presets = result.EnsurePresets();
    EXPECT_TRUE(presets.IsOk()) << presets.GetError().Message();
    return result;
}

auto CaptureAcceptedWorkspaceSnapshot(const EditorSceneWorkspaceDocking& docking)
    -> duct::Result<AcceptedWorkspaceSnapshot> {
    auto captured = docking.CaptureLayout();
    if (captured.IsErr()) {
        return duct::Result<AcceptedWorkspaceSnapshot>::Err(std::move(captured).TakeError());
    }

    AcceptedWorkspaceSnapshot snapshot{
        .document = captured.Unwrap().product,
        .paneState = docking.PaneState(),
        .shell = docking.ShellState(),
        .activePane = docking.Document().activePane,
    };
    for (std::size_t index = 0; index < kAcceptedRegions.size(); ++index) {
        const auto region = kAcceptedRegions[index];
        auto topology = docking.Topology(region);
        if (topology.IsErr()) {
            return duct::Result<AcceptedWorkspaceSnapshot>::Err(std::move(topology).TakeError());
        }
        auto revision = docking.TopologyRevision(region);
        if (revision.IsErr()) {
            return duct::Result<AcceptedWorkspaceSnapshot>::Err(std::move(revision).TakeError());
        }
        auto host = docking.Host(region);
        if (host.IsErr()) {
            return duct::Result<AcceptedWorkspaceSnapshot>::Err(std::move(host).TakeError());
        }
        const auto persistedHost = std::ranges::find(captured.Unwrap().dockHosts, host.Unwrap(),
                                                     &EditorDockHostLayoutRecord::dockHost);
        if (persistedHost == captured.Unwrap().dockHosts.end()) {
            return duct::Result<AcceptedWorkspaceSnapshot>::Err(
                duct::ErrorCode::InvalidState, "Accepted workspace snapshot omitted a dock host",
                duct::ErrorSubsystem::Editor);
        }
        snapshot.regions[index] = {
            .region = region,
            .topology = topology.Unwrap().get(),
            .revision = revision.Unwrap(),
            .nativeBlobPresent = persistedHost->blob.has_value(),
        };
    }

    auto serialized = SerializeEditorWorkspaceLayout(captured.Unwrap());
    if (serialized.IsErr()) {
        return duct::Result<AcceptedWorkspaceSnapshot>::Err(std::move(serialized).TakeError());
    }
    snapshot.serializedLayout = std::move(serialized).Unwrap();
    return duct::Result<AcceptedWorkspaceSnapshot>::Ok(std::move(snapshot));
}

auto AcceptedRegion(const AcceptedWorkspaceSnapshot& snapshot, EditorDockRegion region)
    -> duct::Result<std::reference_wrapper<const AcceptedRegionSnapshot>> {
    const auto found = std::ranges::find(snapshot.regions, region, &AcceptedRegionSnapshot::region);
    if (found == snapshot.regions.end()) {
        return duct::Result<std::reference_wrapper<const AcceptedRegionSnapshot>>::Err(
            duct::ErrorCode::InvalidState, "Accepted workspace snapshot omitted a Region",
            duct::ErrorSubsystem::Editor);
    }
    return duct::Result<std::reference_wrapper<const AcceptedRegionSnapshot>>::Ok(*found);
}

auto Close(EditorSceneWorkspaceDocking& docking, std::string_view key) {
    const auto stableKey = MakeEditorPaneStableKey(key);
    auto pane = docking.Pane(stableKey);
    EXPECT_TRUE(pane.IsOk()) << pane.GetError().Message();
    auto contract = ResolveEditorPaneLayoutContract(docking.PaneRegistry(), stableKey);
    EXPECT_TRUE(contract.IsOk()) << contract.GetError().Message();
    auto topology = docking.Topology(contract.Unwrap().region);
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

TEST(EditorProductMainMenu, ProjectsCatalogNamesAndRuntimeOpenState) {
    auto docking = MakeDocking();
    Close(docking, kEditorHierarchyStableKey);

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
    auto defaults =
        BuildDefaultEditorSceneWorkspaceDocument(SharedFormalFrozenEditorPaneRegistry());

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
    EXPECT_EQ(active->state.stableKey.View(), kEditorSceneViewportStableKey);
    EXPECT_TRUE(std::ranges::all_of(defaults.Unwrap().panes,
                                    [](const auto& pane) { return pane.state.open; }));
}

TEST(EditorSceneWorkspaceDocking, DefaultAcceptedSnapshotOwnsTheCompleteWorkspaceBoundary) {
    auto docking = MakeDocking();

    auto captured = CaptureAcceptedWorkspaceSnapshot(docking);

    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    const auto& snapshot = captured.Unwrap();
    EXPECT_EQ(snapshot.document.schemaVersion, EditorWorkspaceLayoutDocument::kSchemaVersion);
    EXPECT_EQ(snapshot.document.panes.size(), 6U);
    EXPECT_EQ(snapshot.paneState.panes.size(), 6U);
    EXPECT_EQ(snapshot.activePane, snapshot.document.activePane);
    ASSERT_TRUE(snapshot.activePane.has_value());
    EXPECT_EQ(snapshot.shell.contextDeckOpen, EditorWorkspaceShellState{}.contextDeckOpen);
    EXPECT_EQ(snapshot.shell.utilitiesOpen, EditorWorkspaceShellState{}.utilitiesOpen);
    EXPECT_FLOAT_EQ(snapshot.shell.panelWidthLogical,
                    EditorWorkspaceShellState{}.panelWidthLogical);
    EXPECT_FLOAT_EQ(snapshot.shell.utilityHeightLogical,
                    EditorWorkspaceShellState{}.utilityHeightLogical);
    for (std::size_t index = 0; index < snapshot.regions.size(); ++index) {
        EXPECT_EQ(snapshot.regions[index].region, kAcceptedRegions[index]);
        EXPECT_TRUE(snapshot.regions[index].topology.host.IsValid());
        EXPECT_GT(snapshot.regions[index].revision, 0U);
        EXPECT_FALSE(snapshot.regions[index].nativeBlobPresent);
    }
    EXPECT_TRUE(snapshot.serializedLayout.starts_with("DUCT_EDITOR_WORKSPACE_LAYOUT 4\n"));
}

TEST(EditorSceneWorkspaceDocking, AcceptedSnapshotTracksHideShowAndResetAsOneState) {
    auto docking = MakeDocking();
    auto baseline = CaptureAcceptedWorkspaceSnapshot(docking);
    ASSERT_TRUE(baseline.IsOk()) << baseline.GetError().Message();
    auto output = docking.Pane(MakeEditorPaneStableKey(kEditorOutputLogStableKey));
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    const auto outputId = output.Unwrap().get().id;

    ASSERT_TRUE(docking.HidePane(outputId).IsOk());
    auto hidden = CaptureAcceptedWorkspaceSnapshot(docking);
    ASSERT_TRUE(hidden.IsOk()) << hidden.GetError().Message();
    auto hiddenUtilities = AcceptedRegion(hidden.Unwrap(), EditorDockRegion::Utilities);
    ASSERT_TRUE(hiddenUtilities.IsOk()) << hiddenUtilities.GetError().Message();
    const auto hiddenPane =
        std::ranges::find(hidden.Unwrap().paneState.panes, outputId, &EditorPaneInstanceState::id);
    ASSERT_NE(hiddenPane, hidden.Unwrap().paneState.panes.end());
    EXPECT_FALSE(hiddenPane->open);
    auto baselineUtilities = AcceptedRegion(baseline.Unwrap(), EditorDockRegion::Utilities);
    ASSERT_TRUE(baselineUtilities.IsOk()) << baselineUtilities.GetError().Message();
    EXPECT_EQ(hiddenUtilities.Unwrap().get().revision,
              baselineUtilities.Unwrap().get().revision + 1U);
    EXPECT_NE(hidden.Unwrap().serializedLayout, baseline.Unwrap().serializedLayout);

    auto shown = docking.ShowPane(outputId);
    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    auto shownSnapshot = CaptureAcceptedWorkspaceSnapshot(docking);
    ASSERT_TRUE(shownSnapshot.IsOk()) << shownSnapshot.GetError().Message();
    auto shownUtilities = AcceptedRegion(shownSnapshot.Unwrap(), EditorDockRegion::Utilities);
    ASSERT_TRUE(shownUtilities.IsOk()) << shownUtilities.GetError().Message();
    const auto shownPane = std::ranges::find(shownSnapshot.Unwrap().paneState.panes, outputId,
                                             &EditorPaneInstanceState::id);
    ASSERT_NE(shownPane, shownSnapshot.Unwrap().paneState.panes.end());
    EXPECT_TRUE(shownPane->open);
    EXPECT_EQ(shownSnapshot.Unwrap().activePane, outputId);
    EXPECT_GT(shownUtilities.Unwrap().get().revision, hiddenUtilities.Unwrap().get().revision);

    ASSERT_TRUE(docking.ResetWorkspaceLayout().IsOk());
    auto reset = CaptureAcceptedWorkspaceSnapshot(docking);
    ASSERT_TRUE(reset.IsOk()) << reset.GetError().Message();
    auto resetUtilities = AcceptedRegion(reset.Unwrap(), EditorDockRegion::Utilities);
    ASSERT_TRUE(resetUtilities.IsOk()) << resetUtilities.GetError().Message();
    EXPECT_EQ(reset.Unwrap().serializedLayout, baseline.Unwrap().serializedLayout);
    EXPECT_GT(resetUtilities.Unwrap().get().revision, shownUtilities.Unwrap().get().revision);
    EXPECT_EQ(reset.Unwrap().activePane, baseline.Unwrap().activePane);
    EXPECT_TRUE(std::ranges::all_of(reset.Unwrap().paneState.panes,
                                    [](const auto& pane) { return pane.open; }));
}

TEST(EditorSceneWorkspaceDocking, HidePaneUsesStableInstanceAndIsIdempotent) {
    auto docking = MakeDocking();
    auto output = docking.Pane(MakeEditorPaneStableKey(kEditorOutputLogStableKey));
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    const auto instance = output.Unwrap().get().id;
    const auto dockPane = output.Unwrap().get().dockPane;
    const auto beforeRevision = docking.TopologyRevision(EditorDockRegion::Utilities).Unwrap();

    auto hidden = docking.HidePane(instance);
    ASSERT_TRUE(hidden.IsOk()) << hidden.GetError().Message();
    output = docking.Pane(MakeEditorPaneStableKey(kEditorOutputLogStableKey));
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
    output = docking.Pane(MakeEditorPaneStableKey(kEditorOutputLogStableKey));
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    EXPECT_EQ(output.Unwrap().get().id, instance);
    EXPECT_EQ(output.Unwrap().get().dockPane, dockPane);
    EXPECT_TRUE(output.Unwrap().get().open);
}

TEST(EditorSceneWorkspaceDocking, RequiredViewportCannotEnterHideVisibilityControl) {
    auto docking = MakeDocking();
    auto viewport = docking.Pane(MakeEditorPaneStableKey(kEditorSceneViewportStableKey));
    ASSERT_TRUE(viewport.IsOk()) << viewport.GetError().Message();

    auto hidden = docking.HidePane(viewport.Unwrap().get().id);
    EXPECT_TRUE(hidden.IsErr());
    viewport = docking.Pane(MakeEditorPaneStableKey(kEditorSceneViewportStableKey));
    ASSERT_TRUE(viewport.IsOk()) << viewport.GetError().Message();
    EXPECT_TRUE(viewport.Unwrap().get().open);
}

TEST(EditorSceneWorkspaceDocking, DockedTopologyObservationCommitsStablePaneState) {
    auto docking = MakeDocking();
    auto before = CaptureAcceptedWorkspaceSnapshot(docking);
    ASSERT_TRUE(before.IsOk()) << before.GetError().Message();
    const auto hierarchy = docking.Pane(MakeEditorPaneStableKey(kEditorHierarchyStableKey));
    const auto inspector = docking.Pane(MakeEditorPaneStableKey(kEditorInspectorStableKey));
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

    auto observed = docking.ObserveTopology(EditorDockRegion::Panels, merged);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    auto after = CaptureAcceptedWorkspaceSnapshot(docking);
    ASSERT_TRUE(after.IsOk()) << after.GetError().Message();
    auto beforePanels = AcceptedRegion(before.Unwrap(), EditorDockRegion::Panels);
    auto afterPanels = AcceptedRegion(after.Unwrap(), EditorDockRegion::Panels);
    ASSERT_TRUE(beforePanels.IsOk()) << beforePanels.GetError().Message();
    ASSERT_TRUE(afterPanels.IsOk()) << afterPanels.GetError().Message();

    const auto committed = docking.Topology(EditorDockRegion::Panels);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    ASSERT_EQ(committed.Unwrap().get().nodes.size(), 1U);
    const auto* leaf =
        std::get_if<duct::dgui::DguiDockLeafNode>(&committed.Unwrap().get().nodes.front().content);
    ASSERT_NE(leaf, nullptr);
    EXPECT_EQ(leaf->tabs, (std::vector{inspectorDockPane, hierarchyDockPane}));
    EXPECT_EQ(leaf->activeTab, hierarchyDockPane);
    EXPECT_EQ(afterPanels.Unwrap().get().revision, beforePanels.Unwrap().get().revision);
    EXPECT_EQ(afterPanels.Unwrap().get().topology.nodes.size(), 1U);
    EXPECT_EQ(after.Unwrap().document.panes.size(), before.Unwrap().document.panes.size());
    EXPECT_FALSE(afterPanels.Unwrap().get().nativeBlobPresent);
}

TEST(EditorSceneWorkspaceDocking, ShowOpenPaneActivatesAndIsOtherwiseIdempotent) {
    auto docking = MakeDocking();
    auto output = docking.Pane(MakeEditorPaneStableKey(kEditorOutputLogStableKey));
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
    auto output = docking.Pane(MakeEditorPaneStableKey(kEditorOutputLogStableKey));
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
    auto created =
        EditorSceneWorkspaceDocking::Create(MakeDocument(), SharedFormalFrozenEditorPaneRegistry());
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
                                        .topologyRevision = revision.Unwrap()},
    };
    ASSERT_TRUE(docking.FinalizeFrameMaterialization(materialized).IsOk());

    auto captured = docking.CaptureLayout();

    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    EXPECT_TRUE(std::ranges::none_of(captured.Unwrap().dockHosts,
                                     [](const auto& host) { return host.blob.has_value(); }));
}

TEST(EditorSceneWorkspaceDocking, ShowClosedPaneReusesIdentityAndValidTabAnchor) {
    auto docking = MakeDocking();
    auto output = docking.Pane(MakeEditorPaneStableKey(kEditorOutputLogStableKey));
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    const auto instance = output.Unwrap().get().id;
    const auto dockPane = output.Unwrap().get().dockPane;
    Close(docking, kEditorOutputLogStableKey);

    auto shown = docking.ShowPane(instance);
    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    EXPECT_TRUE(shown.Unwrap().topologyChanged);
    EXPECT_FALSE(shown.Unwrap().recoveryReason.has_value());
    output = docking.Pane(MakeEditorPaneStableKey(kEditorOutputLogStableKey));
    ASSERT_TRUE(output.IsOk()) << output.GetError().Message();
    EXPECT_EQ(output.Unwrap().get().id, instance);
    EXPECT_EQ(output.Unwrap().get().dockPane, dockPane);
    EXPECT_TRUE(output.Unwrap().get().open);
}

TEST(EditorSceneWorkspaceDocking, ClosedPanelRestoresBesideSiblingWithRememberedRatio) {
    auto docking = MakeDocking();
    auto hierarchy = docking.Pane(MakeEditorPaneStableKey(kEditorHierarchyStableKey));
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
    ASSERT_TRUE(docking.ObserveTopology(EditorDockRegion::Panels, std::move(arranged)).IsOk());
    Close(docking, kEditorHierarchyStableKey);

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
    auto inspector = docking.Pane(MakeEditorPaneStableKey(kEditorInspectorStableKey));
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
    ASSERT_TRUE(docking.ObserveTopology(EditorDockRegion::Panels, std::move(arranged)).IsOk());
    Close(docking, kEditorInspectorStableKey);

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
    auto created = EditorSceneWorkspaceDocking::Create(std::move(document),
                                                       SharedFormalFrozenEditorPaneRegistry());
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
    Close(docking, kEditorHierarchyStableKey);
    Close(docking, kEditorInspectorStableKey);
    Close(docking, kEditorAssetBrowserStableKey);
    Close(docking, kEditorConsoleStableKey);
    Close(docking, kEditorOutputLogStableKey);

    auto inspector = docking.Pane(MakeEditorPaneStableKey(kEditorInspectorStableKey));
    auto output = docking.Pane(MakeEditorPaneStableKey(kEditorOutputLogStableKey));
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
    auto viewport = docking.Pane(MakeEditorPaneStableKey(kEditorSceneViewportStableKey));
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
    Close(docking, kEditorHierarchyStableKey);
    Close(docking, kEditorInspectorStableKey);
    Close(docking, kEditorAssetBrowserStableKey);
    Close(docking, kEditorConsoleStableKey);
    Close(docking, kEditorOutputLogStableKey);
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

    auto viewport = docking.Pane(MakeEditorPaneStableKey(kEditorSceneViewportStableKey));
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
