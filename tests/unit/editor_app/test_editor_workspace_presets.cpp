#include "editor-app/app/workspace/editor_pane_identity.h"
#include "editor-app/app/workspace/editor_workspace_presets.h"
#include "editor_formal_pane_registry_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using namespace duct::editor;
using duct::editor::test_support::SharedFormalFrozenEditorPaneRegistry;

constexpr auto Workspace(std::uint64_t value) -> EditorWorkspaceInstanceId {
    return EditorWorkspaceInstanceId{value};
}

constexpr auto Pane(std::uint64_t value) -> EditorPaneInstanceId {
    return EditorPaneInstanceId{value};
}

constexpr auto Window(std::uint64_t value) -> EditorWindowHostId {
    return EditorWindowHostId{value};
}

constexpr auto DockHost(EditorDockRegion region) -> duct::dgui::DguiDockHostId {
    return duct::dgui::DguiDockHostId{21U + static_cast<std::uint64_t>(region)};
}

constexpr auto DockPane(std::uint64_t value) -> duct::dgui::DguiDockPaneId {
    return duct::dgui::DguiDockPaneId{1000U + value};
}

auto MakePane(const FrozenEditorPaneRegistry& registry, std::uint64_t value, std::string_view key,
              EditorWorkspaceKind workspaceKind) -> EditorPaneInstanceState {
    auto contract = ResolveEditorPaneLayoutContract(registry, MakeEditorPaneStableKey(key));
    EXPECT_TRUE(contract.IsOk()) << contract.GetError().Message();
    return {
        .id = Pane(value),
        .stableKey = MakeEditorPaneStableKey(key),
        .workspaceKind = workspaceKind,
        .workspace = Workspace(static_cast<std::uint64_t>(workspaceKind) + 1U),
        .dockPane = DockPane(value),
        .windowHost = Window(11),
        .dockHost = DockHost(contract.Unwrap().region),
        .open = true,
    };
}

auto ScenePanes(const FrozenEditorPaneRegistry& registry) -> std::vector<EditorPaneInstanceState> {
    return {
        MakePane(registry, 1, kEditorSceneViewportStableKey, EditorWorkspaceKind::Scene),
        MakePane(registry, 2, kEditorHierarchyStableKey, EditorWorkspaceKind::Scene),
        MakePane(registry, 3, kEditorInspectorStableKey, EditorWorkspaceKind::Scene),
        MakePane(registry, 4, kEditorAssetBrowserStableKey, EditorWorkspaceKind::Scene),
        MakePane(registry, 5, kEditorConsoleStableKey, EditorWorkspaceKind::Scene),
        MakePane(registry, 6, kEditorOutputLogStableKey, EditorWorkspaceKind::Scene),
    };
}

const auto* FindNode(const duct::dgui::DguiDockTopologySnapshot& topology,
                     duct::dgui::DguiDockSemanticNodeId id) {
    const auto found = std::ranges::find(topology.nodes, id, &duct::dgui::DguiDockSemanticNode::id);
    return found == topology.nodes.end() ? nullptr : &*found;
}

const auto* Leaf(const duct::dgui::DguiDockTopologySnapshot& topology,
                 duct::dgui::DguiDockSemanticNodeId id) {
    const auto* node = FindNode(topology, id);
    return node == nullptr ? nullptr : std::get_if<duct::dgui::DguiDockLeafNode>(&node->content);
}

const auto* Split(const duct::dgui::DguiDockTopologySnapshot& topology,
                  duct::dgui::DguiDockSemanticNodeId id) {
    const auto* node = FindNode(topology, id);
    return node == nullptr ? nullptr : std::get_if<duct::dgui::DguiDockSplitNode>(&node->content);
}

auto Build(const FrozenEditorPaneRegistry& registry, EditorWorkspaceKind workspace,
           EditorDockRegion region, std::span<const EditorPaneInstanceState> panes)
    -> duct::Result<duct::dgui::DguiDockTopologySnapshot> {
    return BuildEditorWorkspaceRegionPreset(registry, {.workspaceKind = workspace,
                                                       .region = region,
                                                       .dockHost = DockHost(region),
                                                       .panes = panes});
}

TEST(EditorWorkspacePresets, SceneUsesThreeIndependentRegionHosts) {
    const auto& catalog = SharedFormalFrozenEditorPaneRegistry();
    const auto panes = ScenePanes(catalog);

    auto documents = Build(catalog, EditorWorkspaceKind::Scene, EditorDockRegion::Documents, panes);
    auto panels = Build(catalog, EditorWorkspaceKind::Scene, EditorDockRegion::Panels, panes);
    auto utilities = Build(catalog, EditorWorkspaceKind::Scene, EditorDockRegion::Utilities, panes);

    ASSERT_TRUE(documents.IsOk()) << documents.GetError().Message();
    ASSERT_TRUE(panels.IsOk()) << panels.GetError().Message();
    ASSERT_TRUE(utilities.IsOk()) << utilities.GetError().Message();
    EXPECT_EQ(documents.Unwrap().host, DockHost(EditorDockRegion::Documents));
    EXPECT_EQ(documents.Unwrap().root, scene_preset_nodes::Documents);
    ASSERT_NE(Leaf(documents.Unwrap(), scene_preset_nodes::Documents), nullptr);
    EXPECT_TRUE(Leaf(documents.Unwrap(), scene_preset_nodes::Documents)->persistent);
    EXPECT_EQ(Leaf(documents.Unwrap(), scene_preset_nodes::Documents)->tabs,
              std::vector{DockPane(1)});

    EXPECT_EQ(panels.Unwrap().host, DockHost(EditorDockRegion::Panels));
    const auto* panelSplit = Split(panels.Unwrap(), scene_preset_nodes::Panels);
    ASSERT_NE(panelSplit, nullptr);
    EXPECT_EQ(panelSplit->axis, duct::dgui::DguiDockSplitAxis::Vertical);
    EXPECT_FLOAT_EQ(panelSplit->splitRatio, 0.42F);
    EXPECT_EQ(Leaf(panels.Unwrap(), scene_preset_nodes::Hierarchy)->tabs, std::vector{DockPane(2)});
    EXPECT_EQ(Leaf(panels.Unwrap(), scene_preset_nodes::Inspector)->tabs, std::vector{DockPane(3)});

    EXPECT_EQ(utilities.Unwrap().host, DockHost(EditorDockRegion::Utilities));
    EXPECT_EQ(utilities.Unwrap().root, scene_preset_nodes::Utilities);
    ASSERT_NE(Leaf(utilities.Unwrap(), scene_preset_nodes::Utilities), nullptr);
    EXPECT_EQ(Leaf(utilities.Unwrap(), scene_preset_nodes::Utilities)->tabs,
              (std::vector{DockPane(4), DockPane(5), DockPane(6)}));
    EXPECT_FALSE(Leaf(utilities.Unwrap(), scene_preset_nodes::Utilities)->persistent);
}

TEST(EditorWorkspacePresets, ClosedPaneIsExcludedWithoutInvalidatingItsRegionPreset) {
    const auto& catalog = SharedFormalFrozenEditorPaneRegistry();
    auto panes = ScenePanes(catalog);
    panes[1].open = false;
    panes[1].windowHost.reset();
    panes[1].dockHost.reset();

    auto panels = Build(catalog, EditorWorkspaceKind::Scene, EditorDockRegion::Panels, panes);

    ASSERT_TRUE(panels.IsOk()) << panels.GetError().Message();
    ASSERT_NE(Leaf(panels.Unwrap(), scene_preset_nodes::Hierarchy), nullptr);
    EXPECT_TRUE(Leaf(panels.Unwrap(), scene_preset_nodes::Hierarchy)->tabs.empty());
    EXPECT_EQ(Leaf(panels.Unwrap(), scene_preset_nodes::Inspector)->tabs, std::vector{DockPane(3)});
    EXPECT_EQ(panels.Unwrap().panes.size(), 1U);
}

TEST(EditorWorkspacePresets, PlannedWorkspacesAreNotRegisteredOrdinaryPanes) {
    const auto& registry = SharedFormalFrozenEditorPaneRegistry();
    for (const auto key : {"materials.graph", "animation.timeline", "profiler.frame_graph"}) {
        auto resolved = registry.Resolve(MakeEditorPaneStableKey(key));
        ASSERT_TRUE(resolved.IsErr());
        EXPECT_EQ(resolved.GetError().Code(), duct::ErrorCode::InvalidData);
    }
}

TEST(EditorWorkspacePresets, RejectsInvalidRegionAndWrongRegionHostOwnership) {
    const auto& catalog = SharedFormalFrozenEditorPaneRegistry();
    auto panes = ScenePanes(catalog);
    auto invalidRegion = BuildEditorWorkspaceRegionPreset(
        catalog, {.workspaceKind = EditorWorkspaceKind::Scene,
                  .region = static_cast<EditorDockRegion>(3),
                  .dockHost = DockHost(EditorDockRegion::Documents),
                  .panes = panes});
    EXPECT_TRUE(invalidRegion.IsErr());
    EXPECT_EQ(invalidRegion.GetError().Code(), duct::ErrorCode::InvalidData);

    panes[3].dockHost = DockHost(EditorDockRegion::Panels);
    auto wrongHost = Build(catalog, EditorWorkspaceKind::Scene, EditorDockRegion::Utilities, panes);
    EXPECT_TRUE(wrongHost.IsErr());
    EXPECT_EQ(wrongHost.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
