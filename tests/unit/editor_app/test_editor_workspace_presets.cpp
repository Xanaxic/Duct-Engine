#include "editor-app/app/workspace/editor_workspace_presets.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <optional>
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

const auto* FindNode(const duct::dgui::DguiDockTopologySnapshot& topology,
                     duct::dgui::DguiDockSemanticNodeId id) {
    const auto found =
        std::ranges::find_if(topology.nodes, [id](const auto& node) { return node.id == id; });
    return found == topology.nodes.end() ? nullptr : &*found;
}

const auto* Split(const duct::dgui::DguiDockTopologySnapshot& topology,
                  duct::dgui::DguiDockSemanticNodeId id) {
    const auto* node = FindNode(topology, id);
    return node == nullptr ? nullptr : std::get_if<duct::dgui::DguiDockSplitNode>(&node->content);
}

const auto* Leaf(const duct::dgui::DguiDockTopologySnapshot& topology,
                 duct::dgui::DguiDockSemanticNodeId id) {
    const auto* node = FindNode(topology, id);
    return node == nullptr ? nullptr : std::get_if<duct::dgui::DguiDockLeafNode>(&node->content);
}

auto Build(const EditorPaneCatalog& catalog, const std::vector<EditorPaneInstanceState>& panes,
           float width = 2560.0F, float height = 1200.0F)
    -> duct::Result<duct::dgui::DguiDockTopologySnapshot> {
    return BuildEditorSceneWorkspacePreset(
        catalog,
        {.dockHost = DockHost(21), .hostExtent = {.x = width, .y = height}, .panes = panes});
}

void RemoveFromHost(EditorPaneInstanceState& pane) {
    pane.windowHost.reset();
    pane.dockHost.reset();
    pane.open = false;
}

TEST(EditorWorkspacePresets, SceneDefaultBuildsExactSemanticTreeAndCodeDerivedSizes) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    const auto panes = ScenePanes();

    auto preset = Build(catalog.Unwrap(), panes);

    ASSERT_TRUE(preset.IsOk()) << preset.GetError().Message();
    const auto& topology = preset.Unwrap();
    EXPECT_EQ(topology.root, scene_preset_nodes::Root);
    const auto* root = Split(topology, scene_preset_nodes::Root);
    const auto* main = Split(topology, scene_preset_nodes::Main);
    const auto* center = Split(topology, scene_preset_nodes::CenterRight);
    const auto* right = Split(topology, scene_preset_nodes::RightStack);
    ASSERT_NE(root, nullptr);
    ASSERT_NE(main, nullptr);
    ASSERT_NE(center, nullptr);
    ASSERT_NE(right, nullptr);
    EXPECT_EQ(root->axis, duct::dgui::DguiDockSplitAxis::Vertical);
    EXPECT_EQ(root->firstChild, scene_preset_nodes::Main);
    EXPECT_EQ(root->secondChild, scene_preset_nodes::Bottom);
    EXPECT_NEAR((1.0F - root->splitRatio) * 1200.0F, 300.0F, 0.01F);
    EXPECT_EQ(main->firstChild, scene_preset_nodes::Toolbox);
    EXPECT_EQ(main->secondChild, scene_preset_nodes::CenterRight);
    EXPECT_NEAR(main->splitRatio * 2560.0F, 263.0F, 0.01F);
    EXPECT_EQ(center->firstChild, scene_preset_nodes::Documents);
    EXPECT_EQ(center->secondChild, scene_preset_nodes::RightStack);
    EXPECT_NEAR((1.0F - center->splitRatio) * (2560.0F - 263.0F), 334.0F, 0.01F);
    EXPECT_EQ(right->axis, duct::dgui::DguiDockSplitAxis::Vertical);
    EXPECT_FLOAT_EQ(right->splitRatio, 0.32F);
    const auto* documents = Leaf(topology, scene_preset_nodes::Documents);
    const auto* bottom = Leaf(topology, scene_preset_nodes::Bottom);
    ASSERT_NE(documents, nullptr);
    ASSERT_NE(bottom, nullptr);
    EXPECT_TRUE(documents->persistent);
    EXPECT_EQ(bottom->tabs, (std::vector{DockPane(1005), DockPane(1006), DockPane(1007)}));
}

TEST(EditorWorkspacePresets, LogicalPaneSizesStayStableAtFullHdAndTwoK) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    const auto panes = ScenePanes();
    for (const float width : {1920.0F, 2560.0F}) {
        auto preset = Build(catalog.Unwrap(), panes, width, 1080.0F);
        ASSERT_TRUE(preset.IsOk()) << preset.GetError().Message();
        const auto* main = Split(preset.Unwrap(), scene_preset_nodes::Main);
        const auto* center = Split(preset.Unwrap(), scene_preset_nodes::CenterRight);
        ASSERT_NE(main, nullptr);
        ASSERT_NE(center, nullptr);
        EXPECT_NEAR(main->splitRatio * width, 263.0F, 0.01F);
        EXPECT_NEAR((1.0F - center->splitRatio) * (width - 263.0F), 334.0F, 0.01F);
    }
}

TEST(EditorWorkspacePresets, RightStackCollapsesForOneOrZeroRemainingPanes) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto panes = ScenePanes();
    RemoveFromHost(panes[2]);
    auto inspectorOnly = Build(catalog.Unwrap(), panes);
    ASSERT_TRUE(inspectorOnly.IsOk()) << inspectorOnly.GetError().Message();
    EXPECT_EQ(FindNode(inspectorOnly.Unwrap(), scene_preset_nodes::RightStack), nullptr);
    ASSERT_NE(Split(inspectorOnly.Unwrap(), scene_preset_nodes::CenterRight), nullptr);
    EXPECT_EQ(Split(inspectorOnly.Unwrap(), scene_preset_nodes::CenterRight)->secondChild,
              scene_preset_nodes::Inspector);

    panes = ScenePanes();
    RemoveFromHost(panes[3]);
    auto hierarchyOnly = Build(catalog.Unwrap(), panes);
    ASSERT_TRUE(hierarchyOnly.IsOk()) << hierarchyOnly.GetError().Message();
    EXPECT_EQ(Split(hierarchyOnly.Unwrap(), scene_preset_nodes::CenterRight)->secondChild,
              scene_preset_nodes::Hierarchy);

    RemoveFromHost(panes[2]);
    auto noRight = Build(catalog.Unwrap(), panes);
    ASSERT_TRUE(noRight.IsOk()) << noRight.GetError().Message();
    EXPECT_EQ(FindNode(noRight.Unwrap(), scene_preset_nodes::CenterRight), nullptr);
    EXPECT_EQ(Split(noRight.Unwrap(), scene_preset_nodes::Main)->secondChild,
              scene_preset_nodes::Documents);
}

TEST(EditorWorkspacePresets, ToolboxDeckCollapseAndDetachExpandTheCentralArea) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto panes = ScenePanes();
    panes[0].toolboxContextDeckExpanded = false;
    auto railOnly = Build(catalog.Unwrap(), panes);
    ASSERT_TRUE(railOnly.IsOk()) << railOnly.GetError().Message();
    EXPECT_NEAR(Split(railOnly.Unwrap(), scene_preset_nodes::Main)->splitRatio * 2560.0F, 33.0F,
                0.01F);

    panes = ScenePanes();
    panes[0].windowHost = Window(22);
    panes[0].dockHost = DockHost(22);
    auto detached = Build(catalog.Unwrap(), panes);
    ASSERT_TRUE(detached.IsOk()) << detached.GetError().Message();
    EXPECT_EQ(FindNode(detached.Unwrap(), scene_preset_nodes::Main), nullptr);
    EXPECT_EQ(Split(detached.Unwrap(), scene_preset_nodes::Root)->firstChild,
              scene_preset_nodes::CenterRight);
}

TEST(EditorWorkspacePresets, BottomGroupCollapsesOnlyAfterItsLastPaneLeaves) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto panes = ScenePanes();
    RemoveFromHost(panes[5]);
    auto twoTabs = Build(catalog.Unwrap(), panes);
    ASSERT_TRUE(twoTabs.IsOk()) << twoTabs.GetError().Message();
    ASSERT_NE(Leaf(twoTabs.Unwrap(), scene_preset_nodes::Bottom), nullptr);
    EXPECT_EQ(Leaf(twoTabs.Unwrap(), scene_preset_nodes::Bottom)->tabs.size(), 2U);

    RemoveFromHost(panes[4]);
    RemoveFromHost(panes[6]);
    auto noBottom = Build(catalog.Unwrap(), panes);
    ASSERT_TRUE(noBottom.IsOk()) << noBottom.GetError().Message();
    EXPECT_EQ(FindNode(noBottom.Unwrap(), scene_preset_nodes::Root), nullptr);
    EXPECT_EQ(FindNode(noBottom.Unwrap(), scene_preset_nodes::Bottom), nullptr);
    EXPECT_EQ(noBottom.Unwrap().root, scene_preset_nodes::Main);
}

TEST(EditorWorkspacePresets, DetachedViewportLeavesPersistentDocumentsDropTarget) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto panes = ScenePanes();
    panes[1].windowHost = Window(22);
    panes[1].dockHost = DockHost(22);

    auto detached = Build(catalog.Unwrap(), panes);

    ASSERT_TRUE(detached.IsOk()) << detached.GetError().Message();
    const auto* documents = Leaf(detached.Unwrap(), scene_preset_nodes::Documents);
    ASSERT_NE(documents, nullptr);
    EXPECT_TRUE(documents->persistent);
    EXPECT_TRUE(documents->tabs.empty());
    EXPECT_EQ(Split(detached.Unwrap(), scene_preset_nodes::CenterRight)->firstChild,
              scene_preset_nodes::Documents);
}

TEST(EditorWorkspacePresets, RejectsContradictoryOpenPaneOwnership) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto panes = ScenePanes();
    panes.front().dockHost.reset();

    auto invalid = Build(catalog.Unwrap(), panes);

    EXPECT_TRUE(invalid.IsErr());
}

} // namespace
