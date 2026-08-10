#include "editor-app/app/workspace/editor_workspace_constraints.h"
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

auto WorkspacePane(std::uint64_t value, EditorPaneKind kind, EditorWorkspaceKind workspaceKind)
    -> EditorPaneInstanceState {
    return {
        .id = Pane(value),
        .kind = kind,
        .workspaceKind = workspaceKind,
        .workspace = Workspace(static_cast<std::uint64_t>(workspaceKind) + 1),
        .dockPane = DockPane(1000 + value),
        .windowHost = Window(11),
        .dockHost = DockHost(21),
        .open = true,
    };
}

auto MaterialsPanes() -> std::vector<EditorPaneInstanceState> {
    return {
        WorkspacePane(11, EditorPaneKind::Toolbox, EditorWorkspaceKind::Materials),
        WorkspacePane(12, EditorPaneKind::MaterialGraph, EditorWorkspaceKind::Materials),
        WorkspacePane(13, EditorPaneKind::MaterialPreview, EditorWorkspaceKind::Materials),
        WorkspacePane(14, EditorPaneKind::MaterialParameters, EditorWorkspaceKind::Materials),
        WorkspacePane(15, EditorPaneKind::MaterialNodeInspector, EditorWorkspaceKind::Materials),
        WorkspacePane(16, EditorPaneKind::MaterialAssetPicker, EditorWorkspaceKind::Materials),
    };
}

auto AnimationPanes() -> std::vector<EditorPaneInstanceState> {
    return {
        WorkspacePane(21, EditorPaneKind::Toolbox, EditorWorkspaceKind::Animation),
        WorkspacePane(22, EditorPaneKind::RigPreview, EditorWorkspaceKind::Animation),
        WorkspacePane(23, EditorPaneKind::TrackList, EditorWorkspaceKind::Animation),
        WorkspacePane(24, EditorPaneKind::Timeline, EditorWorkspaceKind::Animation),
        WorkspacePane(25, EditorPaneKind::CurveEditor, EditorWorkspaceKind::Animation),
        WorkspacePane(26, EditorPaneKind::KeyInspector, EditorWorkspaceKind::Animation),
    };
}

auto ProfilerPanes() -> std::vector<EditorPaneInstanceState> {
    return {
        WorkspacePane(31, EditorPaneKind::Toolbox, EditorWorkspaceKind::Profiler),
        WorkspacePane(32, EditorPaneKind::FrameGraph, EditorWorkspaceKind::Profiler),
        WorkspacePane(33, EditorPaneKind::ThreadTimeline, EditorWorkspaceKind::Profiler),
        WorkspacePane(34, EditorPaneKind::Hotspots, EditorWorkspaceKind::Profiler),
        WorkspacePane(35, EditorPaneKind::FrameInspector, EditorWorkspaceKind::Profiler),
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

const auto* Constraint(const std::vector<duct::dgui::DguiDockSplitConstraint>& constraints,
                       duct::dgui::DguiDockSemanticNodeId id) {
    const auto found =
        std::ranges::find(constraints, id, &duct::dgui::DguiDockSplitConstraint::node);
    return found == constraints.end() ? nullptr : &*found;
}

const auto* PaneTopology(const duct::dgui::DguiDockTopologySnapshot& topology,
                         duct::dgui::DguiDockPaneId id) {
    const auto found = std::ranges::find(topology.panes, id, &duct::dgui::DguiDockPaneTopology::id);
    return found == topology.panes.end() ? nullptr : &*found;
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
    const auto* workArea = Split(topology, scene_preset_nodes::WorkArea);
    const auto* main = Split(topology, scene_preset_nodes::Main);
    const auto* right = Split(topology, scene_preset_nodes::RightStack);
    ASSERT_NE(root, nullptr);
    ASSERT_NE(workArea, nullptr);
    ASSERT_NE(main, nullptr);
    ASSERT_NE(right, nullptr);
    EXPECT_EQ(root->axis, duct::dgui::DguiDockSplitAxis::Horizontal);
    EXPECT_EQ(root->firstChild, scene_preset_nodes::WorkArea);
    EXPECT_EQ(root->secondChild, scene_preset_nodes::RightStack);
    EXPECT_NEAR((1.0F - root->splitRatio) * 2560.0F, 334.0F, 0.01F);
    EXPECT_EQ(workArea->axis, duct::dgui::DguiDockSplitAxis::Vertical);
    EXPECT_EQ(workArea->firstChild, scene_preset_nodes::Main);
    EXPECT_EQ(workArea->secondChild, scene_preset_nodes::Bottom);
    EXPECT_NEAR((1.0F - workArea->splitRatio) * 1200.0F, 420.0F, 0.01F);
    EXPECT_EQ(main->firstChild, scene_preset_nodes::Toolbox);
    EXPECT_EQ(main->secondChild, scene_preset_nodes::Documents);
    EXPECT_NEAR(main->splitRatio * (2560.0F - 334.0F), 263.0F, 0.01F);
    EXPECT_EQ(right->axis, duct::dgui::DguiDockSplitAxis::Vertical);
    EXPECT_FLOAT_EQ(right->splitRatio, 0.42F);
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
        const auto* root = Split(preset.Unwrap(), scene_preset_nodes::Root);
        const auto* main = Split(preset.Unwrap(), scene_preset_nodes::Main);
        ASSERT_NE(root, nullptr);
        ASSERT_NE(main, nullptr);
        EXPECT_NEAR((1.0F - root->splitRatio) * width, 334.0F, 0.01F);
        EXPECT_NEAR(main->splitRatio * (width - 334.0F), 263.0F, 0.01F);
    }
}

TEST(EditorWorkspacePresets, SceneConstraintsProjectEveryPaneMinimumThroughTheSemanticTree) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    const auto panes = ScenePanes();
    auto topology = Build(catalog.Unwrap(), panes, 2560.0F, 1200.0F);
    ASSERT_TRUE(topology.IsOk()) << topology.GetError().Message();

    auto model = BuildEditorWorkspaceDockModel({
        .catalog = &catalog.Unwrap(),
        .topology = &topology.Unwrap(),
        .panes = panes,
        .workspaceKind = EditorWorkspaceKind::Scene,
        .uiScale = 1.25F,
        .hostExtent = {.x = 2560.0F, .y = 1000.0F},
        .collapsedWorkTrayExtent = 24.0F,
        .workTrayOpen = true,
    });

    ASSERT_TRUE(model.IsOk()) << model.GetError().Message();
    auto constraints = duct::dgui::ResolveDguiDockTopologySplitConstraints(model.Unwrap(), 0.0F);
    ASSERT_TRUE(constraints.IsOk()) << constraints.GetError().Message();
    ASSERT_EQ(constraints.Unwrap().size(), 4U);
    ASSERT_EQ(model.Unwrap().panes.size(), panes.size());
    const auto* main = Constraint(constraints.Unwrap(), scene_preset_nodes::Main);
    const auto* workArea = Constraint(constraints.Unwrap(), scene_preset_nodes::WorkArea);
    const auto* rightStack = Constraint(constraints.Unwrap(), scene_preset_nodes::RightStack);
    const auto* root = Constraint(constraints.Unwrap(), scene_preset_nodes::Root);
    ASSERT_NE(main, nullptr);
    ASSERT_NE(workArea, nullptr);
    ASSERT_NE(rightStack, nullptr);
    ASSERT_NE(root, nullptr);
    EXPECT_FLOAT_EQ(main->first.minimum, 263.0F * 1.25F);
    ASSERT_TRUE(main->first.maximum.has_value());
    EXPECT_FLOAT_EQ(*main->first.maximum, main->first.minimum);
    EXPECT_FLOAT_EQ(main->second.minimum, 480.0F * 1.25F);
    EXPECT_FLOAT_EQ(workArea->first.minimum, 270.0F * 1.25F);
    EXPECT_FLOAT_EQ(workArea->second.minimum, 260.0F * 1.25F);
    ASSERT_TRUE(workArea->second.maximum.has_value());
    EXPECT_FLOAT_EQ(*workArea->second.maximum, 420.0F * 1.25F);
    EXPECT_FLOAT_EQ(rightStack->first.minimum, 180.0F * 1.25F);
    EXPECT_FLOAT_EQ(rightStack->second.minimum, 240.0F * 1.25F);
    EXPECT_FLOAT_EQ(root->first.minimum, (263.0F + 480.0F) * 1.25F);
    EXPECT_FLOAT_EQ(root->second.minimum, 334.0F * 1.25F);
    ASSERT_TRUE(root->second.maximum.has_value());
    EXPECT_FLOAT_EQ(*root->second.maximum, 520.0F * 1.25F);
    const auto* toolbox = PaneTopology(model.Unwrap(), DockPane(1001));
    const auto* assetBrowser = PaneTopology(model.Unwrap(), DockPane(1005));
    ASSERT_NE(toolbox, nullptr);
    ASSERT_NE(assetBrowser, nullptr);
    EXPECT_FLOAT_EQ(toolbox->sizeConstraints.width.minimum, 40.0F * 1.25F);
    EXPECT_FALSE(toolbox->sizeConstraints.width.maximum.has_value());
    EXPECT_FLOAT_EQ(assetBrowser->sizeConstraints.height.minimum, 260.0F * 1.25F);
    EXPECT_FALSE(assetBrowser->sizeConstraints.height.maximum.has_value());
    const auto* toolboxNode = FindNode(model.Unwrap(), scene_preset_nodes::Toolbox);
    const auto* bottomNode = FindNode(model.Unwrap(), scene_preset_nodes::Bottom);
    ASSERT_NE(toolboxNode, nullptr);
    ASSERT_NE(bottomNode, nullptr);
    ASSERT_TRUE(toolboxNode->sizeConstraints.width.has_value());
    ASSERT_TRUE(bottomNode->sizeConstraints.height.has_value());
    EXPECT_FLOAT_EQ(toolboxNode->sizeConstraints.width->minimum, 263.0F * 1.25F);
    EXPECT_FLOAT_EQ(*bottomNode->sizeConstraints.height->maximum, 420.0F * 1.25F);
}

TEST(EditorWorkspacePresets, CollapsedToolboxAndWorkTrayBecomeExactSemanticExtents) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto panes = ScenePanes();
    panes.front().toolboxContextDeckExpanded = false;
    auto topology = Build(catalog.Unwrap(), panes, 2560.0F, 1200.0F);
    ASSERT_TRUE(topology.IsOk()) << topology.GetError().Message();

    auto model = BuildEditorWorkspaceDockModel({
        .catalog = &catalog.Unwrap(),
        .topology = &topology.Unwrap(),
        .panes = panes,
        .workspaceKind = EditorWorkspaceKind::Scene,
        .uiScale = 1.25F,
        .hostExtent = {.x = 2560.0F, .y = 1000.0F},
        .collapsedWorkTrayExtent = 24.0F,
        .workTrayOpen = false,
    });

    ASSERT_TRUE(model.IsOk()) << model.GetError().Message();
    auto constraints = duct::dgui::ResolveDguiDockTopologySplitConstraints(model.Unwrap(), 0.0F);
    ASSERT_TRUE(constraints.IsOk()) << constraints.GetError().Message();
    const auto* main = Constraint(constraints.Unwrap(), scene_preset_nodes::Main);
    const auto* workArea = Constraint(constraints.Unwrap(), scene_preset_nodes::WorkArea);
    const auto* root = Constraint(constraints.Unwrap(), scene_preset_nodes::Root);
    ASSERT_NE(main, nullptr);
    ASSERT_NE(workArea, nullptr);
    ASSERT_NE(root, nullptr);
    EXPECT_FLOAT_EQ(main->first.minimum, 40.0F * 1.25F);
    ASSERT_TRUE(main->first.maximum.has_value());
    EXPECT_FLOAT_EQ(*main->first.maximum, main->first.minimum);
    EXPECT_FLOAT_EQ(workArea->second.minimum, 24.0F * 1.25F);
    ASSERT_TRUE(workArea->second.maximum.has_value());
    EXPECT_FLOAT_EQ(*workArea->second.maximum, workArea->second.minimum);
    EXPECT_FLOAT_EQ(root->first.minimum, (40.0F + 480.0F) * 1.25F);
    const auto* toolboxNode = FindNode(model.Unwrap(), scene_preset_nodes::Toolbox);
    const auto* bottomNode = FindNode(model.Unwrap(), scene_preset_nodes::Bottom);
    ASSERT_NE(toolboxNode, nullptr);
    ASSERT_NE(bottomNode, nullptr);
    ASSERT_TRUE(toolboxNode->sizeConstraints.width.has_value());
    ASSERT_TRUE(bottomNode->sizeConstraints.height.has_value());
    EXPECT_FLOAT_EQ(toolboxNode->sizeConstraints.width->minimum, 40.0F * 1.25F);
    EXPECT_FLOAT_EQ(*toolboxNode->sizeConstraints.width->maximum,
                    toolboxNode->sizeConstraints.width->minimum);
    EXPECT_FLOAT_EQ(bottomNode->sizeConstraints.height->minimum, 24.0F * 1.25F);
    EXPECT_FLOAT_EQ(*bottomNode->sizeConstraints.height->maximum,
                    bottomNode->sizeConstraints.height->minimum);
}

TEST(EditorWorkspacePresets, WorkTrayMaximumDoesNotContractBelowItsCatalogPreferredHeight) {
    auto catalogResult = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalogResult.IsOk()) << catalogResult.GetError().Message();
    const auto& catalog = catalogResult.Unwrap();
    const auto panes = ScenePanes();
    auto topologyResult = Build(catalog, panes, 1600.0F, 800.0F);
    ASSERT_TRUE(topologyResult.IsOk()) << topologyResult.GetError().Message();

    auto model = BuildEditorWorkspaceDockModel({
        .catalog = &catalog,
        .topology = &topologyResult.Unwrap(),
        .panes = panes,
        .workspaceKind = EditorWorkspaceKind::Scene,
        .uiScale = 1.0F,
        .hostExtent = {.x = 1600.0F, .y = 800.0F},
        .collapsedWorkTrayExtent = 24.0F,
        .workTrayOpen = true,
    });
    ASSERT_TRUE(model.IsOk()) << model.GetError().Message();

    const auto* bottom = FindNode(model.Unwrap(), scene_preset_nodes::Bottom);
    ASSERT_NE(bottom, nullptr);
    ASSERT_TRUE(bottom->sizeConstraints.height.has_value());
    ASSERT_TRUE(bottom->sizeConstraints.height->maximum.has_value());
    EXPECT_FLOAT_EQ(*bottom->sizeConstraints.height->maximum, 420.0F);
}

TEST(EditorWorkspacePresets, RawFloatingPaneKeepsCatalogConstraintsOutsideSemanticLeaves) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    const auto panes = ScenePanes();
    auto topology = Build(catalog.Unwrap(), panes, 2560.0F, 1200.0F);
    ASSERT_TRUE(topology.IsOk()) << topology.GetError().Message();

    auto bottomNode = std::ranges::find(topology.Unwrap().nodes, scene_preset_nodes::Bottom,
                                        &duct::dgui::DguiDockSemanticNode::id);
    ASSERT_NE(bottomNode, topology.Unwrap().nodes.end());
    auto* bottom = std::get_if<duct::dgui::DguiDockLeafNode>(&bottomNode->content);
    ASSERT_NE(bottom, nullptr);
    std::erase(bottom->tabs, DockPane(1005));
    bottom->activeTab = bottom->tabs.front();
    auto floating = std::ranges::find(topology.Unwrap().panes, DockPane(1005),
                                      &duct::dgui::DguiDockPaneTopology::id);
    ASSERT_NE(floating, topology.Unwrap().panes.end());
    floating->semanticNode.reset();
    floating->docked = false;
    floating->rawFloating = true;
    ASSERT_TRUE(duct::dgui::ValidateDguiDockTopology(topology.Unwrap()).IsOk());

    auto model = BuildEditorWorkspaceDockModel({
        .catalog = &catalog.Unwrap(),
        .topology = &topology.Unwrap(),
        .panes = panes,
        .workspaceKind = EditorWorkspaceKind::Scene,
        .uiScale = 1.25F,
        .hostExtent = {.x = 2560.0F, .y = 1000.0F},
        .collapsedWorkTrayExtent = 24.0F,
        .workTrayOpen = true,
    });

    ASSERT_TRUE(model.IsOk()) << model.GetError().Message();
    ASSERT_EQ(model.Unwrap().panes.size(), panes.size());
    const auto* assetBrowser = PaneTopology(model.Unwrap(), DockPane(1005));
    ASSERT_NE(assetBrowser, nullptr);
    auto definition = catalog.Unwrap().Definition(EditorPaneKind::AssetBrowser);
    ASSERT_TRUE(definition.IsOk()) << definition.GetError().Message();
    EXPECT_FLOAT_EQ(assetBrowser->sizeConstraints.width.minimum,
                    definition.Unwrap().get().minimumExtent.width * 1.25F);
    EXPECT_FLOAT_EQ(assetBrowser->sizeConstraints.height.minimum,
                    definition.Unwrap().get().minimumExtent.height * 1.25F);
    EXPECT_FALSE(assetBrowser->sizeConstraints.width.maximum.has_value());
    EXPECT_FALSE(assetBrowser->sizeConstraints.height.maximum.has_value());
}

TEST(EditorWorkspacePresets, BottomGroupCollapsePreservesItsExpandedHeightAndViewportMinimum) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    const auto panes = ScenePanes();
    auto preset = Build(catalog.Unwrap(), panes, 2560.0F, 1200.0F);
    ASSERT_TRUE(preset.IsOk()) << preset.GetError().Message();

    auto topology = preset.Unwrap();
    auto* workArea = std::ranges::find(topology.nodes, scene_preset_nodes::WorkArea,
                                       &duct::dgui::DguiDockSemanticNode::id)
                         .operator->();
    auto* main = std::ranges::find(topology.nodes, scene_preset_nodes::Main,
                                   &duct::dgui::DguiDockSemanticNode::id)
                     .operator->();
    auto* bottom = std::ranges::find(topology.nodes, scene_preset_nodes::Bottom,
                                     &duct::dgui::DguiDockSemanticNode::id)
                       .operator->();
    workArea->rect = {.min = {.x = 0.0F, .y = 0.0F}, .max = {.x = 2226.0F, .y = 1200.0F}};
    main->rect = {.min = {.x = 0.0F, .y = 0.0F}, .max = {.x = 2226.0F, .y = 900.0F}};
    bottom->rect = {.min = {.x = 0.0F, .y = 900.0F}, .max = {.x = 2226.0F, .y = 1200.0F}};

    auto collapsed = ResizeEditorDockGroup({.topology = topology,
                                            .groupNode = scene_preset_nodes::Bottom,
                                            .expandedExtent = 300.0F,
                                            .collapsedExtent = 24.0F,
                                            .siblingMinimumExtent = 270.0F,
                                            .uiScale = 1.0F,
                                            .expanded = false});
    ASSERT_TRUE(collapsed.IsOk()) << collapsed.GetError().Message();
    EXPECT_FLOAT_EQ(collapsed.Unwrap().rememberedExpandedExtent, 300.0F);
    const auto* collapsedWorkArea =
        Split(collapsed.Unwrap().topology, scene_preset_nodes::WorkArea);
    ASSERT_NE(collapsedWorkArea, nullptr);
    EXPECT_NEAR((1.0F - collapsedWorkArea->splitRatio) * 1200.0F, 24.0F, 0.01F);

    auto collapsedTopology = collapsed.Unwrap().topology;
    auto collapsedBottom = std::ranges::find(collapsedTopology.nodes, scene_preset_nodes::Bottom,
                                             &duct::dgui::DguiDockSemanticNode::id);
    ASSERT_NE(collapsedBottom, collapsedTopology.nodes.end());
    collapsedBottom->rect = {.min = {.x = 0.0F, .y = 1176.0F}, .max = {.x = 2226.0F, .y = 1200.0F}};
    auto expanded = ResizeEditorDockGroup({.topology = std::move(collapsedTopology),
                                           .groupNode = scene_preset_nodes::Bottom,
                                           .expandedExtent = 300.0F,
                                           .collapsedExtent = 24.0F,
                                           .siblingMinimumExtent = 270.0F,
                                           .uiScale = 1.0F,
                                           .expanded = true});
    ASSERT_TRUE(expanded.IsOk()) << expanded.GetError().Message();
    const auto* expandedWorkArea = Split(expanded.Unwrap().topology, scene_preset_nodes::WorkArea);
    ASSERT_NE(expandedWorkArea, nullptr);
    EXPECT_NEAR((1.0F - expandedWorkArea->splitRatio) * 1200.0F, 300.0F, 0.01F);
}

TEST(EditorWorkspacePresets, RightStackCollapsesForOneOrZeroRemainingPanes) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto panes = ScenePanes();
    RemoveFromHost(panes[2]);
    auto inspectorOnly = Build(catalog.Unwrap(), panes);
    ASSERT_TRUE(inspectorOnly.IsOk()) << inspectorOnly.GetError().Message();
    EXPECT_EQ(FindNode(inspectorOnly.Unwrap(), scene_preset_nodes::RightStack), nullptr);
    ASSERT_NE(Split(inspectorOnly.Unwrap(), scene_preset_nodes::Root), nullptr);
    EXPECT_EQ(Split(inspectorOnly.Unwrap(), scene_preset_nodes::Root)->secondChild,
              scene_preset_nodes::Inspector);

    panes = ScenePanes();
    RemoveFromHost(panes[3]);
    auto hierarchyOnly = Build(catalog.Unwrap(), panes);
    ASSERT_TRUE(hierarchyOnly.IsOk()) << hierarchyOnly.GetError().Message();
    EXPECT_EQ(Split(hierarchyOnly.Unwrap(), scene_preset_nodes::Root)->secondChild,
              scene_preset_nodes::Hierarchy);

    RemoveFromHost(panes[2]);
    auto noRight = Build(catalog.Unwrap(), panes);
    ASSERT_TRUE(noRight.IsOk()) << noRight.GetError().Message();
    EXPECT_EQ(FindNode(noRight.Unwrap(), scene_preset_nodes::Root), nullptr);
    EXPECT_EQ(Split(noRight.Unwrap(), scene_preset_nodes::Main)->secondChild,
              scene_preset_nodes::Documents);
    EXPECT_EQ(noRight.Unwrap().root, scene_preset_nodes::WorkArea);
}

TEST(EditorWorkspacePresets, ToolboxDeckCollapseAndDetachExpandTheCentralArea) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    auto panes = ScenePanes();
    panes[0].toolboxContextDeckExpanded = false;
    auto railOnly = Build(catalog.Unwrap(), panes);
    ASSERT_TRUE(railOnly.IsOk()) << railOnly.GetError().Message();
    EXPECT_NEAR(Split(railOnly.Unwrap(), scene_preset_nodes::Main)->splitRatio * (2560.0F - 334.0F),
                40.0F, 0.01F);

    panes = ScenePanes();
    panes[0].windowHost = Window(22);
    panes[0].dockHost = DockHost(22);
    auto detached = Build(catalog.Unwrap(), panes);
    ASSERT_TRUE(detached.IsOk()) << detached.GetError().Message();
    EXPECT_EQ(FindNode(detached.Unwrap(), scene_preset_nodes::Main), nullptr);
    EXPECT_EQ(Split(detached.Unwrap(), scene_preset_nodes::Root)->firstChild,
              scene_preset_nodes::WorkArea);
    EXPECT_EQ(Split(detached.Unwrap(), scene_preset_nodes::WorkArea)->firstChild,
              scene_preset_nodes::Documents);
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
    EXPECT_EQ(FindNode(noBottom.Unwrap(), scene_preset_nodes::WorkArea), nullptr);
    EXPECT_EQ(FindNode(noBottom.Unwrap(), scene_preset_nodes::Bottom), nullptr);
    EXPECT_EQ(noBottom.Unwrap().root, scene_preset_nodes::Root);
    EXPECT_EQ(Split(noBottom.Unwrap(), scene_preset_nodes::Root)->firstChild,
              scene_preset_nodes::Main);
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
    EXPECT_EQ(Split(detached.Unwrap(), scene_preset_nodes::Main)->secondChild,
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

TEST(EditorWorkspacePresets, EveryFormalWorkspaceBuildsItsCodeOwnedPaneTree) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();

    const auto materialsPanes = MaterialsPanes();
    auto materials = BuildEditorWorkspacePreset(catalog.Unwrap(),
                                                {.workspaceKind = EditorWorkspaceKind::Materials,
                                                 .dockHost = DockHost(21),
                                                 .hostExtent = {.x = 2560.0F, .y = 1200.0F},
                                                 .panes = materialsPanes});
    ASSERT_TRUE(materials.IsOk()) << materials.GetError().Message();
    EXPECT_EQ(materials.Unwrap().root, materials_preset_nodes::Root);
    ASSERT_NE(Leaf(materials.Unwrap(), materials_preset_nodes::Documents), nullptr);
    EXPECT_EQ(Leaf(materials.Unwrap(), materials_preset_nodes::Documents)->tabs,
              (std::vector{DockPane(1012), DockPane(1013)}));
    ASSERT_NE(Leaf(materials.Unwrap(), materials_preset_nodes::Bottom), nullptr);
    EXPECT_EQ(Leaf(materials.Unwrap(), materials_preset_nodes::Bottom)->tabs,
              (std::vector{DockPane(1016)}));

    const auto animationPanes = AnimationPanes();
    auto animation = BuildEditorWorkspacePreset(catalog.Unwrap(),
                                                {.workspaceKind = EditorWorkspaceKind::Animation,
                                                 .dockHost = DockHost(21),
                                                 .hostExtent = {.x = 2560.0F, .y = 1200.0F},
                                                 .panes = animationPanes});
    ASSERT_TRUE(animation.IsOk()) << animation.GetError().Message();
    EXPECT_EQ(animation.Unwrap().root, animation_preset_nodes::Root);
    ASSERT_NE(Leaf(animation.Unwrap(), animation_preset_nodes::TimelineDocuments), nullptr);
    EXPECT_EQ(Leaf(animation.Unwrap(), animation_preset_nodes::TimelineDocuments)->tabs,
              (std::vector{DockPane(1024), DockPane(1025)}));

    const auto profilerPanes = ProfilerPanes();
    auto profiler = BuildEditorWorkspacePreset(catalog.Unwrap(),
                                               {.workspaceKind = EditorWorkspaceKind::Profiler,
                                                .dockHost = DockHost(21),
                                                .hostExtent = {.x = 2560.0F, .y = 1200.0F},
                                                .panes = profilerPanes});
    ASSERT_TRUE(profiler.IsOk()) << profiler.GetError().Message();
    EXPECT_EQ(profiler.Unwrap().root, profiler_preset_nodes::Root);
    const auto* central = Split(profiler.Unwrap(), profiler_preset_nodes::CentralStack);
    ASSERT_NE(central, nullptr);
    EXPECT_EQ(central->firstChild, profiler_preset_nodes::FrameGraph);
    EXPECT_EQ(central->secondChild, profiler_preset_nodes::ThreadTimeline);
}

TEST(EditorWorkspacePresets, FormalWorkspacesShrinkSecondaryPanesBeforeRejectingCompactHosts) {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    constexpr float kHostWidth = 1088.0F;
    constexpr float kHostHeight = 640.0F;
    constexpr float kExpandedToolboxWidth = 263.0F;
    constexpr float kAvailableWidth = kHostWidth - kExpandedToolboxWidth;

    const auto materialsPanes = MaterialsPanes();
    auto materials = BuildEditorWorkspacePreset(catalog.Unwrap(),
                                                {.workspaceKind = EditorWorkspaceKind::Materials,
                                                 .dockHost = DockHost(21),
                                                 .hostExtent = {.x = kHostWidth, .y = kHostHeight},
                                                 .panes = materialsPanes});
    ASSERT_TRUE(materials.IsOk()) << materials.GetError().Message();
    const auto* materialsSplit = Split(materials.Unwrap(), materials_preset_nodes::CenterRight);
    ASSERT_NE(materialsSplit, nullptr);
    EXPECT_NEAR((1.0F - materialsSplit->splitRatio) * kAvailableWidth, 345.0F, 0.01F);

    const auto animationPanes = AnimationPanes();
    auto animation = BuildEditorWorkspacePreset(catalog.Unwrap(),
                                                {.workspaceKind = EditorWorkspaceKind::Animation,
                                                 .dockHost = DockHost(21),
                                                 .hostExtent = {.x = kHostWidth, .y = kHostHeight},
                                                 .panes = animationPanes});
    ASSERT_TRUE(animation.IsOk()) << animation.GetError().Message();
    const auto* animationSplit = Split(animation.Unwrap(), animation_preset_nodes::CenterRight);
    ASSERT_NE(animationSplit, nullptr);
    EXPECT_NEAR((1.0F - animationSplit->splitRatio) * kAvailableWidth, 320.0F, 0.01F);

    const auto profilerPanes = ProfilerPanes();
    auto profiler = BuildEditorWorkspacePreset(catalog.Unwrap(),
                                               {.workspaceKind = EditorWorkspaceKind::Profiler,
                                                .dockHost = DockHost(21),
                                                .hostExtent = {.x = kHostWidth, .y = kHostHeight},
                                                .panes = profilerPanes});
    ASSERT_TRUE(profiler.IsOk()) << profiler.GetError().Message();
    const auto* profilerSplit = Split(profiler.Unwrap(), profiler_preset_nodes::CenterRight);
    ASSERT_NE(profilerSplit, nullptr);
    EXPECT_NEAR((1.0F - profilerSplit->splitRatio) * kAvailableWidth, 405.0F, 0.01F);
}

} // namespace
