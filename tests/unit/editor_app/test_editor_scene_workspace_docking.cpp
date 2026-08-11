#include "editor-app/app/product/composition/editor_product_main_menu.h"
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

TEST(EditorProductMainMenu, ProjectsCatalogNamesAndRuntimeOpenState) {
    auto docking = MakeDocking();
    Close(docking, EditorPaneKind::Hierarchy);

    auto model = ProjectEditorProductMainMenu(docking);
    ASSERT_TRUE(model.IsOk()) << model.GetError().Message();
    ASSERT_EQ(model.Unwrap().panels.size(), 2U);
    ASSERT_EQ(model.Unwrap().utilities.size(), 3U);
    EXPECT_EQ(model.Unwrap().panels[0].title, "Hierarchy");
    EXPECT_FALSE(model.Unwrap().panels[0].open);
    EXPECT_EQ(model.Unwrap().panels[1].title, "Inspector");
    EXPECT_EQ(model.Unwrap().utilities[0].title, "Asset Browser");
    EXPECT_EQ(model.Unwrap().utilities[1].title, "Console");
    EXPECT_EQ(model.Unwrap().utilities[2].title, "Output Log");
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

TEST(EditorSceneWorkspaceDocking, InvalidReturnAnchorUsesPresetWithoutFrameRecovery) {
    auto docking = MakeDocking();
    auto hierarchy = docking.Pane(EditorPaneKind::Hierarchy);
    ASSERT_TRUE(hierarchy.IsOk()) << hierarchy.GetError().Message();
    const auto instance = hierarchy.Unwrap().get().id;
    const auto dockPane = hierarchy.Unwrap().get().dockPane;
    Close(docking, EditorPaneKind::Hierarchy);

    auto shown = docking.ShowPane(instance);
    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    ASSERT_TRUE(shown.Unwrap().recoveryReason.has_value());
    EXPECT_EQ(*shown.Unwrap().recoveryReason, EditorPaneRecoveryReason::InvalidReturnAnchor);
    auto topology = docking.Topology(EditorDockRegion::Panels);
    ASSERT_TRUE(topology.IsOk()) << topology.GetError().Message();
    EXPECT_TRUE(ActiveTab(topology.Unwrap().get(), dockPane));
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
    ASSERT_TRUE(docking.ShowPane(inspectorId).IsOk());
    ASSERT_TRUE(docking.ShowPane(outputId).IsOk());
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

TEST(EditorSceneWorkspaceDocking, ResetPreservesVisibilityAndResetsShellExtents) {
    auto docking = MakeDocking();
    Close(docking, EditorPaneKind::Hierarchy);
    auto shell = docking.ShellState();
    shell.panelWidthLogical = 222.0F;
    shell.utilityHeightLogical = 333.0F;
    ASSERT_TRUE(docking.SetShellState(shell).IsOk());

    ASSERT_TRUE(docking.ResetWorkspaceLayout().IsOk());
    auto hierarchy = docking.Pane(EditorPaneKind::Hierarchy);
    ASSERT_TRUE(hierarchy.IsOk());
    EXPECT_FALSE(hierarchy.Unwrap().get().open);
    EXPECT_FLOAT_EQ(docking.ShellState().panelWidthLogical,
                    EditorWorkspaceShellState{}.panelWidthLogical);
    EXPECT_FLOAT_EQ(docking.ShellState().utilityHeightLogical,
                    EditorWorkspaceShellState{}.utilityHeightLogical);
}

} // namespace
