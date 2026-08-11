#include "editor-app/app/workspace/editor_workspace_presets.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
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

constexpr auto DockHost(EditorDockRegion region) -> duct::dgui::DguiDockHostId {
    return duct::dgui::DguiDockHostId{21U + static_cast<std::uint64_t>(region)};
}

constexpr auto DockPane(std::uint64_t value) -> duct::dgui::DguiDockPaneId {
    return duct::dgui::DguiDockPaneId{1000U + value};
}

auto MakePane(const EditorPaneCatalog& catalog, std::uint64_t value, EditorPaneKind kind,
              EditorWorkspaceKind workspaceKind) -> EditorPaneInstanceState {
    auto definition = catalog.Definition(kind);
    EXPECT_TRUE(definition.IsOk()) << definition.GetError().Message();
    return {
        .id = Pane(value),
        .kind = kind,
        .workspaceKind = workspaceKind,
        .workspace = Workspace(static_cast<std::uint64_t>(workspaceKind) + 1U),
        .dockPane = DockPane(value),
        .windowHost = Window(11),
        .dockHost = DockHost(definition.Unwrap().get().region),
        .open = true,
    };
}

auto BuiltInCatalog() -> EditorPaneCatalog {
    auto catalog = EditorPaneCatalog::CreateBuiltIn();
    EXPECT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    return std::move(catalog).Unwrap();
}

auto ScenePanes(const EditorPaneCatalog& catalog) -> std::vector<EditorPaneInstanceState> {
    return {
        MakePane(catalog, 1, EditorPaneKind::SceneViewport, EditorWorkspaceKind::Scene),
        MakePane(catalog, 2, EditorPaneKind::Hierarchy, EditorWorkspaceKind::Scene),
        MakePane(catalog, 3, EditorPaneKind::Inspector, EditorWorkspaceKind::Scene),
        MakePane(catalog, 4, EditorPaneKind::AssetBrowser, EditorWorkspaceKind::Scene),
        MakePane(catalog, 5, EditorPaneKind::Console, EditorWorkspaceKind::Scene),
        MakePane(catalog, 6, EditorPaneKind::OutputLog, EditorWorkspaceKind::Scene),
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

auto Build(const EditorPaneCatalog& catalog, EditorWorkspaceKind workspace, EditorDockRegion region,
           std::span<const EditorPaneInstanceState> panes)
    -> duct::Result<duct::dgui::DguiDockTopologySnapshot> {
    return BuildEditorWorkspaceRegionPreset(catalog, {.workspaceKind = workspace,
                                                      .region = region,
                                                      .dockHost = DockHost(region),
                                                      .panes = panes});
}

TEST(EditorWorkspacePresets, SceneUsesThreeIndependentRegionHosts) {
    auto catalog = BuiltInCatalog();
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
    auto catalog = BuiltInCatalog();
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

struct WorkspaceCase {
    EditorWorkspaceKind workspace;
    std::array<EditorPaneKind, 5> panes;
    std::size_t paneCount;
    duct::dgui::DguiDockSemanticNodeId documentsRoot;
    duct::dgui::DguiDockSemanticNodeId panelsRoot;
    duct::dgui::DguiDockSemanticNodeId utilitiesRoot;
};

TEST(EditorWorkspacePresets, EveryFormalWorkspaceUsesRegionLocalTrees) {
    auto catalog = BuiltInCatalog();
    const std::array cases{
        WorkspaceCase{.workspace = EditorWorkspaceKind::Materials,
                      .panes = {EditorPaneKind::MaterialGraph, EditorPaneKind::MaterialPreview,
                                EditorPaneKind::MaterialParameters,
                                EditorPaneKind::MaterialNodeInspector,
                                EditorPaneKind::MaterialAssetPicker},
                      .paneCount = 5,
                      .documentsRoot = materials_preset_nodes::Documents,
                      .panelsRoot = materials_preset_nodes::Panels,
                      .utilitiesRoot = materials_preset_nodes::Utilities},
        WorkspaceCase{.workspace = EditorWorkspaceKind::Animation,
                      .panes = {EditorPaneKind::RigPreview, EditorPaneKind::TrackList,
                                EditorPaneKind::Timeline, EditorPaneKind::CurveEditor,
                                EditorPaneKind::KeyInspector},
                      .paneCount = 5,
                      .documentsRoot = animation_preset_nodes::Documents,
                      .panelsRoot = animation_preset_nodes::Panels,
                      .utilitiesRoot = animation_preset_nodes::Utilities},
        WorkspaceCase{.workspace = EditorWorkspaceKind::Profiler,
                      .panes = {EditorPaneKind::FrameGraph, EditorPaneKind::ThreadTimeline,
                                EditorPaneKind::Hotspots, EditorPaneKind::FrameInspector,
                                EditorPaneKind::FrameInspector},
                      .paneCount = 4,
                      .documentsRoot = profiler_preset_nodes::Documents,
                      .panelsRoot = profiler_preset_nodes::Panels,
                      .utilitiesRoot = profiler_preset_nodes::Utilities},
    };

    std::uint64_t nextId = 20;
    for (const auto& item : cases) {
        std::vector<EditorPaneInstanceState> panes;
        for (std::size_t index = 0; index < item.paneCount; ++index) {
            panes.push_back(MakePane(catalog, nextId++, item.panes[index], item.workspace));
        }
        auto documents = Build(catalog, item.workspace, EditorDockRegion::Documents, panes);
        auto panels = Build(catalog, item.workspace, EditorDockRegion::Panels, panes);
        auto utilities = Build(catalog, item.workspace, EditorDockRegion::Utilities, panes);
        ASSERT_TRUE(documents.IsOk()) << documents.GetError().Message();
        ASSERT_TRUE(panels.IsOk()) << panels.GetError().Message();
        ASSERT_TRUE(utilities.IsOk()) << utilities.GetError().Message();
        EXPECT_EQ(documents.Unwrap().root, item.documentsRoot);
        EXPECT_EQ(panels.Unwrap().root, item.panelsRoot);
        EXPECT_EQ(utilities.Unwrap().root, item.utilitiesRoot);
        EXPECT_EQ(documents.Unwrap().host, DockHost(EditorDockRegion::Documents));
        EXPECT_EQ(panels.Unwrap().host, DockHost(EditorDockRegion::Panels));
        EXPECT_EQ(utilities.Unwrap().host, DockHost(EditorDockRegion::Utilities));
        EXPECT_EQ(documents.Unwrap().panes.size() + panels.Unwrap().panes.size() +
                      utilities.Unwrap().panes.size(),
                  item.paneCount);
    }
}

TEST(EditorWorkspacePresets, RejectsInvalidRegionAndWrongRegionHostOwnership) {
    auto catalog = BuiltInCatalog();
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
