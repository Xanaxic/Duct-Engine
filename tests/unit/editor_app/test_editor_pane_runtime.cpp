#include "editor-app/app/workspace/editor_pane_runtime.h"
#include "editor-app/app/workspace/editor_workspace_presets.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <type_traits>
#include <variant>
#include <vector>

namespace {

using namespace duct::editor;

constexpr auto Workspace(std::uint64_t value) -> EditorWorkspaceInstanceId {
    return EditorWorkspaceInstanceId{value};
}

constexpr auto Pane(std::uint64_t value) -> EditorPaneInstanceId {
    return EditorPaneInstanceId{value};
}

constexpr auto Window(std::uint64_t value) -> EditorWindowHostId {
    return EditorWindowHostId{value};
}

constexpr auto DockHost(std::uint64_t value) -> duct::dgui::DguiDockHostId {
    return duct::dgui::DguiDockHostId{value};
}

constexpr auto DockPane(std::uint64_t value) -> duct::dgui::DguiDockPaneId {
    return duct::dgui::DguiDockPaneId{value};
}

constexpr auto Node(std::uint64_t value) -> duct::dgui::DguiDockSemanticNodeId {
    return duct::dgui::DguiDockSemanticNodeId{value};
}

auto ScenePane(std::uint64_t value, EditorPaneKind kind) -> EditorPaneInstanceState {
    return {
        .id = Pane(value),
        .kind = kind,
        .workspaceKind = EditorWorkspaceKind::Scene,
        .workspace = Workspace(1),
        .dockPane = DockPane(1000 + value),
        .windowHost = Window(11),
        .dockHost = DockHost(21),
        .open = true,
    };
}

auto ScenePanes() -> std::vector<EditorPaneInstanceState> {
    return {
        ScenePane(1, EditorPaneKind::Toolbox),      ScenePane(2, EditorPaneKind::SceneViewport),
        ScenePane(3, EditorPaneKind::Hierarchy),    ScenePane(4, EditorPaneKind::Inspector),
        ScenePane(5, EditorPaneKind::AssetBrowser), ScenePane(6, EditorPaneKind::Console),
        ScenePane(7, EditorPaneKind::OutputLog),
    };
}

auto BuiltInCatalog() -> EditorPaneCatalog {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    EXPECT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    return std::move(catalog).Unwrap();
}

auto SceneTopology(const EditorPaneCatalog& catalog,
                   const std::vector<EditorPaneInstanceState>& panes)
    -> duct::dgui::DguiDockTopologySnapshot {
    auto topology = BuildEditorSceneWorkspacePreset(
        catalog,
        {.dockHost = DockHost(21), .hostExtent = {.x = 2560.0F, .y = 1200.0F}, .panes = panes});
    EXPECT_TRUE(topology.IsOk()) << topology.GetError().Message();
    return std::move(topology).Unwrap();
}

auto CreateSceneRuntime() -> EditorPaneRuntime {
    auto created = EditorPaneRuntime::Create(BuiltInCatalog(), {.panes = ScenePanes()});
    EXPECT_TRUE(created.IsOk()) << created.GetError().Message();
    return std::move(created).Unwrap();
}

template <typename Effect>
auto FindEffect(const EditorPaneRuntimeMutation& mutation) -> const Effect* {
    const auto found = std::ranges::find_if(mutation.effects, [](const auto& effect) {
        return std::holds_alternative<Effect>(effect);
    });
    return found == mutation.effects.end() ? nullptr : &std::get<Effect>(*found);
}

static_assert(!std::is_convertible_v<EditorPaneInstanceId, duct::dgui::DguiDockPaneId>);
static_assert(!std::is_convertible_v<duct::dgui::DguiDockPaneId, EditorPaneInstanceId>);

TEST(EditorPaneCatalog, BuiltInsDeclareStablePoliciesAndWorkspaceCompatibility) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto viewport = catalog.Unwrap().Definition(EditorPaneKind::SceneViewport);
    ASSERT_TRUE(viewport.IsOk()) << viewport.GetError().Message();
    EXPECT_EQ(viewport.Unwrap().get().stableName, "scene.viewport");
    EXPECT_EQ(viewport.Unwrap().get().multiplicity, EditorPaneMultiplicity::MultiplePerWorkspace);
    EXPECT_TRUE(viewport.Unwrap().get().canClose);
    EXPECT_TRUE(viewport.Unwrap().get().canDock);
    EXPECT_TRUE(viewport.Unwrap().get().canFloat);
    auto scene =
        catalog.Unwrap().SupportsWorkspace(EditorPaneKind::Hierarchy, EditorWorkspaceKind::Scene);
    auto materials = catalog.Unwrap().SupportsWorkspace(EditorPaneKind::Hierarchy,
                                                        EditorWorkspaceKind::Materials);
    ASSERT_TRUE(scene.IsOk());
    ASSERT_TRUE(materials.IsOk());
    EXPECT_TRUE(scene.Unwrap());
    EXPECT_FALSE(materials.Unwrap());
}

TEST(EditorPaneRuntime, CapturesSemanticSplitAndTabReturnAnchors) {
    auto runtime = CreateSceneRuntime();
    const auto topology = SceneTopology(runtime.Catalog(), runtime.State().panes);

    ASSERT_TRUE(runtime.RecordStableDockCommit(Pane(3), topology).IsOk());
    ASSERT_TRUE(runtime.RecordStableDockCommit(Pane(6), topology).IsOk());

    const auto& hierarchy = runtime.State().panes[2].returnAnchor;
    ASSERT_TRUE(hierarchy.has_value());
    EXPECT_EQ(hierarchy->parentNode, scene_preset_nodes::RightStack);
    EXPECT_EQ(hierarchy->sibling, Pane(4));
    EXPECT_EQ(hierarchy->splitDirection, EditorDockSplitDirection::Vertical);
    EXPECT_EQ(hierarchy->placement, EditorDockPlacementRelative::Before);
    EXPECT_FLOAT_EQ(hierarchy->splitRatio, 0.42F);
    const auto& console = runtime.State().panes[5].returnAnchor;
    ASSERT_TRUE(console.has_value());
    EXPECT_EQ(console->parentNode, scene_preset_nodes::Bottom);
    EXPECT_EQ(console->sibling, Pane(5));
    EXPECT_EQ(console->placement, EditorDockPlacementRelative::Tab);
    EXPECT_EQ(console->tabIndex, 1U);
}

TEST(EditorPaneRuntime, BottomPaneReturnAnchorRestoresItsOriginalTabOrder) {
    auto runtime = CreateSceneRuntime();
    const auto topology = SceneTopology(runtime.Catalog(), runtime.State().panes);
    ASSERT_TRUE(runtime.RecordStableDockCommit(Pane(6), topology).IsOk());

    auto closed = runtime.ClosePane(Pane(6), EditorWindowHostKind::PrimaryEditor, topology);
    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    const auto* applied = FindEffect<EditorApplyPaneDockTopologyEffect>(closed.Unwrap());
    ASSERT_NE(applied, nullptr);

    auto returned = runtime.ResolveReturnAnchor(Pane(6), Workspace(1), EditorWorkspaceKind::Scene,
                                                applied->topology);
    ASSERT_TRUE(returned.IsOk()) << returned.GetError().Message();
    EXPECT_FALSE(returned.Unwrap().usedPreset);
    EXPECT_EQ(returned.Unwrap().anchor.parentNode, scene_preset_nodes::Bottom);
    EXPECT_EQ(returned.Unwrap().anchor.placement, EditorDockPlacementRelative::Tab);
    EXPECT_EQ(returned.Unwrap().anchor.tabIndex, 1U);
}

TEST(EditorPaneRuntime, ClosingRawFloatingPaneUsesItsLastStableDockAnchor) {
    auto runtime = CreateSceneRuntime();
    auto topology = SceneTopology(runtime.Catalog(), runtime.State().panes);
    ASSERT_TRUE(runtime.RecordStableDockCommit(Pane(5), topology).IsOk());
    const auto stableAnchor = runtime.State().panes[4].returnAnchor;
    ASSERT_TRUE(stableAnchor.has_value());

    auto bottom = std::ranges::find(topology.nodes, scene_preset_nodes::Bottom,
                                    &duct::dgui::DguiDockSemanticNode::id);
    ASSERT_NE(bottom, topology.nodes.end());
    auto* leaf = std::get_if<duct::dgui::DguiDockLeafNode>(&bottom->content);
    ASSERT_NE(leaf, nullptr);
    std::erase(leaf->tabs, DockPane(1005));
    ASSERT_FALSE(leaf->tabs.empty());
    leaf->activeTab = leaf->tabs.front();
    auto pane =
        std::ranges::find(topology.panes, DockPane(1005), &duct::dgui::DguiDockPaneTopology::id);
    ASSERT_NE(pane, topology.panes.end());
    pane->semanticNode.reset();
    pane->docked = false;
    pane->rawFloating = true;
    ASSERT_TRUE(duct::dgui::ValidateDguiDockTopology(topology).IsOk());

    auto closed = runtime.ClosePane(Pane(5), EditorWindowHostKind::PrimaryEditor, topology);

    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    const auto* applied = FindEffect<EditorApplyPaneDockTopologyEffect>(closed.Unwrap());
    ASSERT_NE(applied, nullptr);
    EXPECT_EQ(std::ranges::find(applied->topology.panes, DockPane(1005),
                                &duct::dgui::DguiDockPaneTopology::id),
              applied->topology.panes.end());
    EXPECT_FALSE(runtime.State().panes[4].open);
    ASSERT_TRUE(runtime.State().panes[4].returnAnchor.has_value());
    EXPECT_EQ(runtime.State().panes[4].returnAnchor->parentNode, stableAnchor->parentNode);
    EXPECT_EQ(runtime.State().panes[4].returnAnchor->sibling, stableAnchor->sibling);
    EXPECT_EQ(runtime.State().panes[4].returnAnchor->tabIndex, stableAnchor->tabIndex);
}

TEST(EditorPaneRuntime, ClosingHierarchyCollapsesRightStackAndUsesPresetWhenAnchorExpires) {
    auto runtime = CreateSceneRuntime();
    const auto topology = SceneTopology(runtime.Catalog(), runtime.State().panes);

    auto closed = runtime.ClosePane(Pane(3), EditorWindowHostKind::PrimaryEditor, topology);

    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    const auto* applied = FindEffect<EditorApplyPaneDockTopologyEffect>(closed.Unwrap());
    ASSERT_NE(applied, nullptr);
    const auto rightStack = std::ranges::find_if(applied->topology.nodes, [](const auto& node) {
        return node.id == scene_preset_nodes::RightStack;
    });
    EXPECT_EQ(rightStack, applied->topology.nodes.end());
    const auto root = std::ranges::find_if(applied->topology.nodes, [](const auto& node) {
        return node.id == scene_preset_nodes::Root;
    });
    ASSERT_NE(root, applied->topology.nodes.end());
    const auto* split = std::get_if<duct::dgui::DguiDockSplitNode>(&root->content);
    ASSERT_NE(split, nullptr);
    EXPECT_EQ(split->secondChild, scene_preset_nodes::Inspector);
    EXPECT_FALSE(runtime.State().panes[2].open);

    auto returned = runtime.ResolveReturnAnchor(Pane(3), Workspace(1), EditorWorkspaceKind::Scene,
                                                applied->topology);
    ASSERT_TRUE(returned.IsOk()) << returned.GetError().Message();
    EXPECT_TRUE(returned.Unwrap().usedPreset);
    EXPECT_EQ(returned.Unwrap().recoveryReason, EditorPaneRecoveryReason::InvalidReturnAnchor);
    EXPECT_EQ(returned.Unwrap().anchor.parentNode, scene_preset_nodes::Hierarchy);
}

TEST(EditorPaneRuntime, ClosingTheLastToolPaneDestroysItsManagedHost) {
    auto pane = ScenePane(5, EditorPaneKind::AssetBrowser);
    pane.windowHost = Window(22);
    pane.dockHost = DockHost(22);
    auto created = EditorPaneRuntime::Create(BuiltInCatalog(), {.panes = {pane}});
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto runtime = std::move(created).Unwrap();
    const duct::dgui::DguiDockTopologySnapshot topology{
        .host = DockHost(22),
        .root = Node(500),
        .nodes = {{.id = Node(500),
                   .content = duct::dgui::DguiDockLeafNode{.tabs = {DockPane(1005)},
                                                           .activeTab = DockPane(1005)}}},
        .panes = {{.id = DockPane(1005), .semanticNode = Node(500), .docked = true}},
    };

    auto closed = runtime.ClosePane(Pane(5), EditorWindowHostKind::Tool, topology);

    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    EXPECT_NE(FindEffect<EditorDestroyPaneToolHostEffect>(closed.Unwrap()), nullptr);
    EXPECT_EQ(FindEffect<EditorApplyPaneDockTopologyEffect>(closed.Unwrap()), nullptr);
}

TEST(EditorPaneRuntime, ContextDeckCollapseKeepsNativePaneWideEnoughForTheToolRail) {
    auto runtime = CreateSceneRuntime();

    auto collapsed = runtime.SetToolboxContextDeckExpanded(Pane(1), false);

    ASSERT_TRUE(collapsed.IsOk()) << collapsed.GetError().Message();
    const auto* extent = FindEffect<EditorSetPanePreferredExtentEffect>(collapsed.Unwrap());
    ASSERT_NE(extent, nullptr);
    EXPECT_FLOAT_EQ(extent->preferredExtent.width, 40.0F);
    EXPECT_FALSE(runtime.State().panes.front().toolboxContextDeckExpanded);
}

TEST(EditorPaneRuntime, RawFloatingPaneCreatesManagedToolHostBeforeOwnershipCommits) {
    auto pane = ScenePane(5, EditorPaneKind::AssetBrowser);
    auto created = EditorPaneRuntime::Create(BuiltInCatalog(), {.panes = {pane}});
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto runtime = std::move(created).Unwrap();
    const duct::dgui::DguiDockTopologySnapshot floating{
        .host = DockHost(21),
        .root = Node(500),
        .nodes = {{.id = Node(500), .content = duct::dgui::DguiDockLeafNode{}}},
        .panes = {{.id = DockPane(1005),
                   .semanticNode = Node(500),
                   .docked = false,
                   .rawFloating = true}},
    };

    auto prepared = runtime.PrepareRawFloatingNormalization({.pane = Pane(5),
                                                             .sourceTopology = floating,
                                                             .targetWindowHost = Window(22),
                                                             .targetDockHost = DockHost(22),
                                                             .targetRoot = Node(600)});

    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    const auto* create = FindEffect<EditorCreatePaneToolHostEffect>(prepared.Unwrap());
    ASSERT_NE(create, nullptr);
    ASSERT_EQ(create->initialTopology.panes.size(), 1U);
    EXPECT_TRUE(create->initialTopology.panes.front().docked);
    EXPECT_FALSE(create->initialTopology.panes.front().rawFloating);
    EXPECT_EQ(runtime.State().panes.front().windowHost, Window(11));
    EXPECT_EQ(runtime.State().panes.front().dockHost, DockHost(21));

    auto committed = runtime.ConfirmRawFloatingNormalization();
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    const auto* cleanup = FindEffect<EditorApplyPaneDockTopologyEffect>(committed.Unwrap());
    ASSERT_NE(cleanup, nullptr);
    EXPECT_EQ(cleanup->topology.host, DockHost(21));
    EXPECT_TRUE(cleanup->topology.panes.empty());
    EXPECT_EQ(runtime.State().panes.front().windowHost, Window(22));
    EXPECT_EQ(runtime.State().panes.front().dockHost, DockHost(22));
    EXPECT_EQ(runtime.RawFloatingState(), EditorRawFloatingNormalizationState::Idle);
}

TEST(EditorPaneRuntime, FailedToolHostCreationLeavesRawFloatingOwnershipUnchanged) {
    auto pane = ScenePane(5, EditorPaneKind::AssetBrowser);
    auto created = EditorPaneRuntime::Create(BuiltInCatalog(), {.panes = {pane}});
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto runtime = std::move(created).Unwrap();
    const duct::dgui::DguiDockTopologySnapshot floating{
        .host = DockHost(21),
        .root = Node(500),
        .nodes = {{.id = Node(500), .content = duct::dgui::DguiDockLeafNode{}}},
        .panes = {{.id = DockPane(1005),
                   .semanticNode = Node(500),
                   .docked = false,
                   .rawFloating = true}},
    };
    ASSERT_TRUE(runtime
                    .PrepareRawFloatingNormalization({.pane = Pane(5),
                                                      .sourceTopology = floating,
                                                      .targetWindowHost = Window(22),
                                                      .targetDockHost = DockHost(22),
                                                      .targetRoot = Node(600)})
                    .IsOk());

    ASSERT_TRUE(runtime.RejectRawFloatingNormalization().IsOk());

    EXPECT_EQ(runtime.State().panes.front().windowHost, Window(11));
    EXPECT_EQ(runtime.State().panes.front().dockHost, DockHost(21));
    EXPECT_EQ(runtime.RawFloatingState(), EditorRawFloatingNormalizationState::Idle);
}

} // namespace
