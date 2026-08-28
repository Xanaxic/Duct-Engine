#include "editor-app/app/workspace/editor_workspace_geometry.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include "editor-app/app/workspace/editor_pane_registry.h"
#include "editor-app/app/workspace/editor_workspace_accepted_state.h"
#include "editor-app/app/workspace/editor_workspace_layout_ops.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <span>
#include <string>

namespace duct::editor {
namespace {

const EditorWorkspaceToolStationState kHiddenToolStation{
    .placement = EditorWorkspaceDockedToolStationPlacement{},
    .visible = false,
};

class GeometryPaneProvider final : public IEditorPaneProvider {
  public:
    [[nodiscard]] auto EvaluateAvailability(const EditorPaneAvailabilityContext&) const
        -> Result<EditorSurfaceAvailability> override {
        return Result<EditorSurfaceAvailability>::Ok(
            {.state = EditorSurfaceAvailabilityState::Ready});
    }

    [[nodiscard]] auto Draw(const EditorPaneDrawContext&) const -> Result<void> override {
        return Result<void>::Ok();
    }
};

auto RegisterGeometryPane(EditorPaneRegistry& registry, const EditorPaneStableKey& paneKey,
                          EditorWorkspaceSizeContract sizeContract) -> void {
    auto registered = registry.RegisterPane({
        .stableKey = paneKey,
        .title = "Pane",
        .icon = ui_theme::EditorIconRole::EditorPanel,
        .category = EditorPaneCategory::Panel,
        .capabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                        EditorPaneCapabilities::Split,
        .sizeContract = sizeContract,
        .provider = std::make_unique<GeometryPaneProvider>(),
    });
    ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
}

[[nodiscard]] auto MakeGeometryPaneRegistry(const EditorPaneStableKey& paneKey,
                                            EditorWorkspaceSizeContract sizeContract)
    -> FrozenEditorPaneRegistry {
    EditorPaneRegistry registry;
    RegisterGeometryPane(registry, paneKey, sizeContract);
    auto frozen = registry.Freeze();
    EXPECT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    return std::move(frozen).Unwrap();
}

[[nodiscard]] auto FindNodeGeometry(std::span<const EditorWorkspaceNodeGeometry> nodes,
                                    EditorWorkspaceNodeId nodeId)
    -> const EditorWorkspaceNodeGeometry* {
    const auto found = std::ranges::find(nodes, nodeId, &EditorWorkspaceNodeGeometry::nodeId);
    return found == nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindSplitterGeometry(std::span<const EditorWorkspaceSplitterGeometry> splitters,
                                        EditorWorkspaceNodeId splitNodeId)
    -> const EditorWorkspaceSplitterGeometry* {
    const auto found =
        std::ranges::find(splitters, splitNodeId, &EditorWorkspaceSplitterGeometry::splitNodeId);
    return found == splitters.end() ? nullptr : &*found;
}

[[nodiscard]] auto FindNodeSizeContract(std::span<const EditorWorkspaceNodeSizeContract> contracts,
                                        EditorWorkspaceNodeId nodeId)
    -> const EditorWorkspaceNodeSizeContract* {
    const auto found =
        std::ranges::find(contracts, nodeId, &EditorWorkspaceNodeSizeContract::nodeId);
    return found == contracts.end() ? nullptr : &*found;
}

[[nodiscard]] auto
FindPaneTargetGeometry(std::span<const EditorWorkspaceDockTargetGeometry> targets,
                       EditorWorkspaceNodeId paneGroup, SceneDockPlacement placement)
    -> const EditorWorkspaceDockTargetGeometry* {
    const auto found = std::ranges::find_if(targets, [&](const auto& geometry) {
        const auto* target = std::get_if<SceneDockPaneLeafTarget>(&geometry.target);
        return target != nullptr && target->paneGroup == paneGroup &&
               target->placement == placement;
    });
    return found == targets.end() ? nullptr : &*found;
}

template <typename Target>
[[nodiscard]] auto
FindScopeTargetGeometry(std::span<const EditorWorkspaceDockTargetGeometry> targets,
                        SceneDockPlacement placement) -> const EditorWorkspaceDockTargetGeometry* {
    const auto found = std::ranges::find_if(targets, [&](const auto& geometry) {
        const auto* target = std::get_if<Target>(&geometry.target);
        return target != nullptr && target->placement == placement;
    });
    return found == targets.end() ? nullptr : &*found;
}

auto ExpectRect(const EditorWorkspaceLogicalRect& actual,
                const EditorWorkspaceLogicalRect& expected) -> void {
    EXPECT_FLOAT_EQ(actual.x, expected.x);
    EXPECT_FLOAT_EQ(actual.y, expected.y);
    EXPECT_FLOAT_EQ(actual.width, expected.width);
    EXPECT_FLOAT_EQ(actual.height, expected.height);
}

TEST(EditorWorkspaceGeometry, RequiresExplicitPaneTabHeight) {
    EditorPaneRegistry registry;
    auto frozen = registry.Freeze();
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    auto paneRegistry = std::move(frozen).Unwrap();

    EditorWorkspaceLayout layout;
    auto viewport = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewport.IsOk()) << viewport.GetError().Message();
    layout.primaryRoot = viewport.Unwrap();

    auto geometry = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = {.viewportLeaf = layout.primaryRoot, .mainWorkAreaRoot = layout.primaryRoot},
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.width = 1000.0F, .height = 700.0F},
        .viewportSizeContract = {.ideal = {.width = 640.0F, .height = 480.0F},
                                 .usableMinimum = {.width = 320.0F, .height = 240.0F},
                                 .emergencyMinimum = {.width = 240.0F, .height = 160.0F}},
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
    });

    ASSERT_TRUE(geometry.IsErr());
    EXPECT_EQ(geometry.GetError().Message(),
              "Workspace geometry requires a positive Pane Tab height");
}

TEST(EditorWorkspaceGeometry, DockedToolStationReservesOnlyMainWorkAreaContent) {
    const EditorPaneStableKey utilityPane{"test.geometry.tool_station.utility"};
    auto paneRegistry = MakeGeometryPaneRegistry(
        utilityPane, {.ideal = {.width = 500.0F, .height = 240.0F},
                      .usableMinimum = {.width = 240.0F, .height = 160.0F},
                      .emergencyMinimum = {.width = 180.0F, .height = 120.0F}});

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    const auto viewport = viewportResult.Unwrap();
    auto utilityResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {utilityPane},
        .activePane = utilityPane,
    });
    ASSERT_TRUE(utilityResult.IsOk());
    const auto utility = utilityResult.Unwrap();
    auto rootResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::TopBottom,
        .first = viewport,
        .second = utility,
        .ratio = 0.7F,
    });
    ASSERT_TRUE(rootResult.IsOk());
    layout.primaryRoot = rootResult.Unwrap();

    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = viewport,
        .mainWorkAreaRoot = viewport,
        .bottomStrip = SceneWorkspaceBottomStrip{.root = utility},
    };
    const EditorWorkspaceToolStationState toolStation{
        .placement =
            EditorWorkspaceDockedToolStationPlacement{
                .side = EditorWorkspaceToolStationSide::Left,
            },
        .visible = true,
        .contextDeckExpanded = true,
    };
    auto geometryResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = toolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 1200.0F, .height = 800.0F},
        .viewportSizeContract = {.ideal = {.width = 800.0F, .height = 500.0F},
                                 .usableMinimum = {.width = 400.0F, .height = 320.0F},
                                 .emergencyMinimum = {.width = 280.0F, .height = 180.0F}},
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });

    ASSERT_TRUE(geometryResult.IsOk()) << geometryResult.GetError().Message();
    const auto& geometry = geometryResult.Unwrap();
    ASSERT_TRUE(geometry.scopes.toolStation.has_value());
    ExpectRect(*geometry.scopes.toolStation,
               {.x = 0.0F, .y = 0.0F, .width = 320.0F, .height = 557.2F});
    ExpectRect(geometry.scopes.viewport,
               {.x = 320.0F, .y = 0.0F, .width = 880.0F, .height = 557.2F});
    ASSERT_TRUE(geometry.scopes.bottomStrip.has_value());
    ExpectRect(*geometry.scopes.bottomStrip,
               {.x = 0.0F, .y = 561.2F, .width = 1200.0F, .height = 238.8F});

    auto viewportOnlyAnchors = anchors;
    viewportOnlyAnchors.bottomStrip->span.left = EditorBottomStripLeftBoundary::Viewport;
    auto viewportOnlyResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = viewportOnlyAnchors,
        .toolStation = toolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 1200.0F, .height = 800.0F},
        .viewportSizeContract = {.ideal = {.width = 800.0F, .height = 500.0F},
                                 .usableMinimum = {.width = 400.0F, .height = 320.0F},
                                 .emergencyMinimum = {.width = 280.0F, .height = 180.0F}},
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });
    ASSERT_TRUE(viewportOnlyResult.IsOk()) << viewportOnlyResult.GetError().Message();
    const auto& viewportOnly = viewportOnlyResult.Unwrap();
    ASSERT_TRUE(viewportOnly.scopes.toolStation.has_value());
    ExpectRect(*viewportOnly.scopes.toolStation,
               {.x = 0.0F, .y = 0.0F, .width = 320.0F, .height = 800.0F});
    ASSERT_TRUE(viewportOnly.scopes.bottomStrip.has_value());
    ExpectRect(*viewportOnly.scopes.bottomStrip,
               {.x = 320.0F, .y = 561.2F, .width = 880.0F, .height = 238.8F});
}

TEST(EditorWorkspaceGeometry, SolvesDockedToolStationWhenMainWorkAreaRootIsASplit) {
    const EditorPaneStableKey incoming{"test.geometry.main.split.incoming"};
    EditorPaneRegistry mutableRegistry;
    RegisterGeometryPane(mutableRegistry, incoming,
                         {.ideal = {.width = 260.0F, .height = 300.0F},
                          .usableMinimum = {.width = 180.0F, .height = 160.0F},
                          .emergencyMinimum = {.width = 140.0F, .height = 100.0F}});
    auto frozen = mutableRegistry.Freeze();
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    auto paneRegistry = std::move(frozen).Unwrap();

    EditorWorkspaceLayout layout;
    auto viewport = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewport.IsOk()) << viewport.GetError().Message();
    auto incomingGroup = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {incoming},
        .activePane = incoming,
    });
    ASSERT_TRUE(incomingGroup.IsOk()) << incomingGroup.GetError().Message();
    auto mainWorkArea = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = incomingGroup.Unwrap(),
        .second = viewport.Unwrap(),
        .ratio = 0.35F,
    });
    ASSERT_TRUE(mainWorkArea.IsOk()) << mainWorkArea.GetError().Message();
    layout.primaryRoot = mainWorkArea.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = viewport.Unwrap(),
        .mainWorkAreaRoot = mainWorkArea.Unwrap(),
    };
    const EditorWorkspaceToolStationState toolStation{
        .placement =
            EditorWorkspaceDockedToolStationPlacement{
                .side = EditorWorkspaceToolStationSide::Left,
            },
        .visible = true,
    };

    auto geometry = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = toolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 1000.0F, .height = 700.0F},
        .viewportSizeContract = {.ideal = {.width = 640.0F, .height = 480.0F},
                                 .usableMinimum = {.width = 320.0F, .height = 240.0F},
                                 .emergencyMinimum = {.width = 240.0F, .height = 160.0F}},
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    ASSERT_TRUE(geometry.Unwrap().scopes.toolStation.has_value());
    EXPECT_LT(geometry.Unwrap().scopes.toolStation->x + geometry.Unwrap().scopes.toolStation->width,
              geometry.Unwrap().scopes.viewport.x + 1.0F);
}

TEST(EditorWorkspaceGeometry, ScalesDockedToolRailColumnWithUiScale) {
    EditorPaneRegistry registry;
    auto frozen = registry.Freeze();
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    auto paneRegistry = std::move(frozen).Unwrap();

    EditorWorkspaceLayout layout;
    auto viewport = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewport.IsOk());
    layout.primaryRoot = viewport.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = layout.primaryRoot,
        .mainWorkAreaRoot = layout.primaryRoot,
    };
    EditorWorkspaceToolStationState toolStation{
        .placement =
            EditorWorkspaceDockedToolStationPlacement{
                .side = EditorWorkspaceToolStationSide::Left,
            },
        .visible = true,
    };
    const EditorWorkspaceSizeContract viewportSize{
        .ideal = {.width = 640.0F, .height = 480.0F},
        .usableMinimum = {.width = 320.0F, .height = 240.0F},
        .emergencyMinimum = {.width = 240.0F, .height = 160.0F},
    };

    auto collapsed = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = toolStation,
        .workspaceRect = {.width = 1000.0F, .height = 700.0F},
        .viewportSizeContract = viewportSize,
        .splitterThickness = 6.0F,
        .uiScale = duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent150),
        .paneTabHeight =
            19.0F *
            duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent150).Value(),
    });
    ASSERT_TRUE(collapsed.IsOk()) << collapsed.GetError().Message();
    ASSERT_TRUE(collapsed.Unwrap().scopes.toolStation.has_value());
    EXPECT_FLOAT_EQ(collapsed.Unwrap().scopes.toolStation->width, 60.0F);
    EXPECT_FLOAT_EQ(collapsed.Unwrap().uiScale.Value(), 1.5F);

    toolStation.contextDeckExpanded = true;
    auto expanded = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = toolStation,
        .workspaceRect = {.width = 1000.0F, .height = 700.0F},
        .viewportSizeContract = viewportSize,
        .splitterThickness = 6.0F,
        .uiScale = duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent150),
        .paneTabHeight =
            19.0F *
            duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent150).Value(),
    });
    ASSERT_TRUE(expanded.IsOk()) << expanded.GetError().Message();
    ASSERT_TRUE(expanded.Unwrap().scopes.toolStation.has_value());
    EXPECT_FLOAT_EQ(expanded.Unwrap().scopes.toolStation->width, 480.0F);
    EXPECT_FLOAT_EQ(expanded.Unwrap().scopes.toolStation->x,
                    collapsed.Unwrap().scopes.toolStation->x);
}

TEST(EditorWorkspaceGeometry, ScalesWorkspaceContractsCorridorsAndDockTargetsWithUiScale) {
    const EditorPaneStableKey paneKey{"test.geometry.scaled_contracts"};
    const EditorWorkspaceSizeContract authoredContract{
        .ideal = {.width = 200.0F, .height = 160.0F},
        .usableMinimum = {.width = 120.0F, .height = 100.0F},
        .emergencyMinimum = {.width = 80.0F, .height = 60.0F},
    };
    auto paneRegistry = MakeGeometryPaneRegistry(paneKey, authoredContract);

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    const auto viewport = viewportResult.Unwrap();
    auto paneResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {paneKey},
        .activePane = paneKey,
    });
    ASSERT_TRUE(paneResult.IsOk());
    const auto paneGroup = paneResult.Unwrap();
    auto rootResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = viewport,
        .second = paneGroup,
        .ratio = 0.75F,
    });
    ASSERT_TRUE(rootResult.IsOk());
    layout.primaryRoot = rootResult.Unwrap();

    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = viewport,
        .mainWorkAreaRoot = layout.primaryRoot,
    };
    auto geometryResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.width = 1600.0F, .height = 1000.0F},
        .viewportSizeContract = authoredContract,
        .splitterThickness = 6.0F,
        .uiScale = duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent150),
        .paneTabHeight =
            19.0F *
            duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent150).Value(),
    });

    ASSERT_TRUE(geometryResult.IsOk()) << geometryResult.GetError().Message();
    const auto& geometry = geometryResult.Unwrap();
    const auto* viewportContract = FindNodeSizeContract(geometry.nodeSizeContracts, viewport);
    const auto* paneContract = FindNodeSizeContract(geometry.nodeSizeContracts, paneGroup);
    ASSERT_NE(viewportContract, nullptr);
    ASSERT_NE(paneContract, nullptr);
    EXPECT_FLOAT_EQ(viewportContract->contract.usableMinimum.width, 180.0F);
    EXPECT_FLOAT_EQ(viewportContract->contract.usableMinimum.height, 150.0F);
    EXPECT_FLOAT_EQ(paneContract->contract.ideal.width, 300.0F);
    EXPECT_FLOAT_EQ(paneContract->contract.emergencyMinimum.height, 90.0F);
    EXPECT_FLOAT_EQ(geometry.scopeCorridors.workspace.left.width, 18.0F);
    EXPECT_FLOAT_EQ(geometry.scopeCorridors.mainWorkArea.left.width, 24.0F);

    const std::array<SceneDockTarget, 1> targets{
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Tab},
    };
    auto targetsResult = ResolveWorkspaceDockTargets(geometry, targets);
    ASSERT_TRUE(targetsResult.IsOk()) << targetsResult.GetError().Message();
    ASSERT_EQ(targetsResult.Unwrap().size(), 1U);
    EXPECT_FLOAT_EQ(targetsResult.Unwrap().front().visibleRect.width, 48.0F);
    EXPECT_FLOAT_EQ(targetsResult.Unwrap().front().hitRect.width, 60.0F);
}

TEST(EditorWorkspaceGeometry, RejectsUnknownDockedToolStationSide) {
    EditorPaneRegistry registry;
    auto frozen = registry.Freeze();
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    auto paneRegistry = std::move(frozen).Unwrap();

    EditorWorkspaceLayout layout;
    auto viewport = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewport.IsOk());
    layout.primaryRoot = viewport.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = layout.primaryRoot,
        .mainWorkAreaRoot = layout.primaryRoot,
    };
    const EditorWorkspaceToolStationState toolStation{
        .placement =
            EditorWorkspaceDockedToolStationPlacement{
                .side = static_cast<EditorWorkspaceToolStationSide>(255U),
            },
        .visible = true,
    };

    auto geometry = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = toolStation,
        .workspaceRect = {.width = 1000.0F, .height = 700.0F},
        .viewportSizeContract = {.ideal = {.width = 640.0F, .height = 480.0F},
                                 .usableMinimum = {.width = 320.0F, .height = 240.0F},
                                 .emergencyMinimum = {.width = 240.0F, .height = 160.0F}},
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });

    EXPECT_TRUE(geometry.IsErr());
}

TEST(EditorWorkspaceGeometry, SolvesLeftRightSplitExactly) {
    EditorWorkspaceLayout layout;

    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    const auto viewport = viewportResult.Unwrap();

    auto paneGroupResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {EditorPaneStableKey{"test.geometry.panel"}},
        .activePane = EditorPaneStableKey{"test.geometry.panel"},
    });
    ASSERT_TRUE(paneGroupResult.IsOk());
    const auto paneGroup = paneGroupResult.Unwrap();

    auto rootResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = viewport,
        .second = paneGroup,
        .ratio = 0.75F,
    });
    ASSERT_TRUE(rootResult.IsOk());
    layout.primaryRoot = rootResult.Unwrap();

    auto geometryResult = SolveWorkspaceTreeGeometry(
        layout, layout.primaryRoot,
        EditorWorkspaceLogicalRect{.x = 10.0F, .y = 20.0F, .width = 1000.0F, .height = 600.0F},
        4.0F);

    ASSERT_TRUE(geometryResult.IsOk());
    const auto& geometry = geometryResult.Unwrap();
    ASSERT_EQ(geometry.nodes.size(), 3U);
    ASSERT_EQ(geometry.splitters.size(), 1U);

    const auto* rootGeometry = FindNodeGeometry(geometry.nodes, layout.primaryRoot);
    const auto* viewportGeometry = FindNodeGeometry(geometry.nodes, viewport);
    const auto* paneGroupGeometry = FindNodeGeometry(geometry.nodes, paneGroup);
    ASSERT_NE(rootGeometry, nullptr);
    ASSERT_NE(viewportGeometry, nullptr);
    ASSERT_NE(paneGroupGeometry, nullptr);

    EXPECT_FLOAT_EQ(rootGeometry->rect.x, 10.0F);
    EXPECT_FLOAT_EQ(rootGeometry->rect.y, 20.0F);
    EXPECT_FLOAT_EQ(rootGeometry->rect.width, 1000.0F);
    EXPECT_FLOAT_EQ(rootGeometry->rect.height, 600.0F);

    EXPECT_FLOAT_EQ(viewportGeometry->rect.x, 10.0F);
    EXPECT_FLOAT_EQ(viewportGeometry->rect.y, 20.0F);
    EXPECT_FLOAT_EQ(viewportGeometry->rect.width, 747.0F);
    EXPECT_FLOAT_EQ(viewportGeometry->rect.height, 600.0F);

    EXPECT_EQ(geometry.splitters[0].splitNodeId, layout.primaryRoot);
    EXPECT_FLOAT_EQ(geometry.splitters[0].rect.x, 757.0F);
    EXPECT_FLOAT_EQ(geometry.splitters[0].rect.y, 20.0F);
    EXPECT_FLOAT_EQ(geometry.splitters[0].rect.width, 4.0F);
    EXPECT_FLOAT_EQ(geometry.splitters[0].rect.height, 600.0F);

    EXPECT_FLOAT_EQ(paneGroupGeometry->rect.x, 761.0F);
    EXPECT_FLOAT_EQ(paneGroupGeometry->rect.y, 20.0F);
    EXPECT_FLOAT_EQ(paneGroupGeometry->rect.width, 249.0F);
    EXPECT_FLOAT_EQ(paneGroupGeometry->rect.height, 600.0F);
}

TEST(EditorWorkspaceGeometry, ResolvesSplitterDragWithinChildMinimums) {
    EditorWorkspaceLayout layout;
    const auto viewport = std::move(layout.nodes.AddNode(EditorWorkspaceViewportLeaf{})).Unwrap();
    const auto paneGroup = std::move(layout.nodes.AddNode(EditorWorkspacePaneGroup{
                                         .tabs = {EditorPaneStableKey{"test.geometry.resize"}},
                                         .activePane = EditorPaneStableKey{"test.geometry.resize"},
                                     }))
                               .Unwrap();
    const auto splitNode = std::move(layout.nodes.AddNode(EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = paneGroup,
                                         .ratio = 0.5F,
                                     }))
                               .Unwrap();
    layout.primaryRoot = splitNode;
    const EditorWorkspaceGeometry geometry{
        .tree = {.nodes = {{.nodeId = splitNode,
                            .rect = {.x = 0.0F, .y = 0.0F, .width = 1000.0F, .height = 600.0F}}}},
        .nodeSizeContracts =
            {
                {.nodeId = viewport,
                 .contract = {.ideal = {.width = 640.0F, .height = 480.0F},
                              .usableMinimum = {.width = 200.0F, .height = 200.0F},
                              .emergencyMinimum = {.width = 100.0F, .height = 100.0F}}},
                {.nodeId = paneGroup,
                 .contract = {.ideal = {.width = 400.0F, .height = 300.0F},
                              .usableMinimum = {.width = 300.0F, .height = 200.0F},
                              .emergencyMinimum = {.width = 150.0F, .height = 100.0F}}},
            },
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
    };

    auto ratio = ResolveWorkspaceSplitRatio({
        .layout = layout,
        .geometry = geometry,
        .splitNode = splitNode,
        .pointer = {.x = 900.0F, .y = 300.0F},
        .sizeTier = EditorWorkspaceSizeTier::UsableMinimum,
    });

    ASSERT_TRUE(ratio.IsOk()) << ratio.GetError().Message();
    EXPECT_FLOAT_EQ(ratio.Unwrap(), 696.0F / 996.0F);
}

TEST(EditorWorkspaceGeometry, ResolvesTopBottomSplitterDragWithinChildMinimums) {
    EditorWorkspaceLayout layout;
    const auto viewport = std::move(layout.nodes.AddNode(EditorWorkspaceViewportLeaf{})).Unwrap();
    const auto paneGroup =
        std::move(layout.nodes.AddNode(EditorWorkspacePaneGroup{
                      .tabs = {EditorPaneStableKey{"test.geometry.vertical_resize"}},
                      .activePane = EditorPaneStableKey{"test.geometry.vertical_resize"},
                  }))
            .Unwrap();
    const auto splitNode = std::move(layout.nodes.AddNode(EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = viewport,
                                         .second = paneGroup,
                                         .ratio = 0.5F,
                                     }))
                               .Unwrap();
    layout.primaryRoot = splitNode;
    const EditorWorkspaceGeometry geometry{
        .tree = {.nodes = {{.nodeId = splitNode,
                            .rect = {.x = 0.0F, .y = 0.0F, .width = 1000.0F, .height = 800.0F}}}},
        .nodeSizeContracts =
            {
                {.nodeId = viewport,
                 .contract = {.ideal = {.width = 640.0F, .height = 480.0F},
                              .usableMinimum = {.width = 200.0F, .height = 250.0F},
                              .emergencyMinimum = {.width = 100.0F, .height = 125.0F}}},
                {.nodeId = paneGroup,
                 .contract = {.ideal = {.width = 400.0F, .height = 360.0F},
                              .usableMinimum = {.width = 200.0F, .height = 300.0F},
                              .emergencyMinimum = {.width = 100.0F, .height = 150.0F}}},
            },
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
    };

    auto ratio = ResolveWorkspaceSplitRatio({
        .layout = layout,
        .geometry = geometry,
        .splitNode = splitNode,
        .pointer = {.x = 500.0F, .y = 100.0F},
        .sizeTier = EditorWorkspaceSizeTier::UsableMinimum,
    });

    ASSERT_TRUE(ratio.IsOk()) << ratio.GetError().Message();
    EXPECT_FLOAT_EQ(ratio.Unwrap(), 250.0F / 796.0F);
}

TEST(EditorWorkspaceGeometry, SolvesNestedTopBottomSplitExactly) {
    EditorWorkspaceLayout layout;

    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    const auto viewport = viewportResult.Unwrap();

    auto sidePaneResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {EditorPaneStableKey{"test.geometry.side"}},
        .activePane = EditorPaneStableKey{"test.geometry.side"},
    });
    ASSERT_TRUE(sidePaneResult.IsOk());
    const auto sidePane = sidePaneResult.Unwrap();

    auto innerSplitResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = viewport,
        .second = sidePane,
        .ratio = 0.25F,
    });
    ASSERT_TRUE(innerSplitResult.IsOk());
    const auto innerSplit = innerSplitResult.Unwrap();

    auto bottomPaneResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {EditorPaneStableKey{"test.geometry.bottom"}},
        .activePane = EditorPaneStableKey{"test.geometry.bottom"},
    });
    ASSERT_TRUE(bottomPaneResult.IsOk());
    const auto bottomPane = bottomPaneResult.Unwrap();

    auto rootResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::TopBottom,
        .first = innerSplit,
        .second = bottomPane,
        .ratio = 0.5F,
    });
    ASSERT_TRUE(rootResult.IsOk());
    layout.primaryRoot = rootResult.Unwrap();

    auto geometryResult = SolveWorkspaceTreeGeometry(
        layout, layout.primaryRoot,
        EditorWorkspaceLogicalRect{.x = 0.0F, .y = 0.0F, .width = 1000.0F, .height = 800.0F},
        10.0F);

    ASSERT_TRUE(geometryResult.IsOk());
    const auto& geometry = geometryResult.Unwrap();
    ASSERT_EQ(geometry.nodes.size(), 5U);
    ASSERT_EQ(geometry.splitters.size(), 2U);

    const auto* innerGeometry = FindNodeGeometry(geometry.nodes, innerSplit);
    const auto* viewportGeometry = FindNodeGeometry(geometry.nodes, viewport);
    const auto* sidePaneGeometry = FindNodeGeometry(geometry.nodes, sidePane);
    const auto* bottomPaneGeometry = FindNodeGeometry(geometry.nodes, bottomPane);
    const auto* rootSplitter = FindSplitterGeometry(geometry.splitters, layout.primaryRoot);
    const auto* innerSplitter = FindSplitterGeometry(geometry.splitters, innerSplit);
    ASSERT_NE(innerGeometry, nullptr);
    ASSERT_NE(viewportGeometry, nullptr);
    ASSERT_NE(sidePaneGeometry, nullptr);
    ASSERT_NE(bottomPaneGeometry, nullptr);
    ASSERT_NE(rootSplitter, nullptr);
    ASSERT_NE(innerSplitter, nullptr);

    EXPECT_FLOAT_EQ(innerGeometry->rect.width, 1000.0F);
    EXPECT_FLOAT_EQ(innerGeometry->rect.height, 395.0F);
    EXPECT_FLOAT_EQ(rootSplitter->rect.y, 395.0F);
    EXPECT_FLOAT_EQ(rootSplitter->rect.height, 10.0F);
    EXPECT_FLOAT_EQ(bottomPaneGeometry->rect.y, 405.0F);
    EXPECT_FLOAT_EQ(bottomPaneGeometry->rect.height, 395.0F);

    EXPECT_FLOAT_EQ(viewportGeometry->rect.width, 247.5F);
    EXPECT_FLOAT_EQ(innerSplitter->rect.x, 247.5F);
    EXPECT_FLOAT_EQ(innerSplitter->rect.width, 10.0F);
    EXPECT_FLOAT_EQ(sidePaneGeometry->rect.x, 257.5F);
    EXPECT_FLOAT_EQ(sidePaneGeometry->rect.width, 742.5F);
    EXPECT_FLOAT_EQ(sidePaneGeometry->rect.height, 395.0F);
}

TEST(EditorWorkspaceGeometry, ClampsSplitToUsableMinimum) {
    const EditorPaneStableKey paneKey{"test.geometry.minimum"};
    auto paneRegistry = MakeGeometryPaneRegistry(
        paneKey, EditorWorkspaceSizeContract{
                     .ideal = {.width = 400.0F, .height = 300.0F},
                     .usableMinimum = {.width = 300.0F, .height = 200.0F},
                     .emergencyMinimum = {.width = 150.0F, .height = 100.0F},
                 });

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    const auto viewport = viewportResult.Unwrap();
    auto paneGroupResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {paneKey},
        .activePane = paneKey,
    });
    ASSERT_TRUE(paneGroupResult.IsOk());
    const auto paneGroup = paneGroupResult.Unwrap();
    auto rootResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = viewport,
        .second = paneGroup,
        .ratio = 0.9F,
    });
    ASSERT_TRUE(rootResult.IsOk());
    layout.primaryRoot = rootResult.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = viewport,
        .mainWorkAreaRoot = layout.primaryRoot,
        .bottomStrip = std::nullopt,
    };

    auto geometryResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 1000.0F, .height = 600.0F},
        .viewportSizeContract =
            EditorWorkspaceSizeContract{
                .ideal = {.width = 800.0F, .height = 600.0F},
                .usableMinimum = {.width = 200.0F, .height = 200.0F},
                .emergencyMinimum = {.width = 100.0F, .height = 100.0F},
            },
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .sizeTier = EditorWorkspaceSizeTier::UsableMinimum,
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });

    ASSERT_TRUE(geometryResult.IsOk());
    const auto* viewportGeometry = FindNodeGeometry(geometryResult.Unwrap().tree.nodes, viewport);
    const auto* paneGroupGeometry = FindNodeGeometry(geometryResult.Unwrap().tree.nodes, paneGroup);
    ASSERT_NE(viewportGeometry, nullptr);
    ASSERT_NE(paneGroupGeometry, nullptr);
    EXPECT_FLOAT_EQ(viewportGeometry->rect.width, 696.0F);
    EXPECT_FLOAT_EQ(paneGroupGeometry->rect.x, 700.0F);
    EXPECT_FLOAT_EQ(paneGroupGeometry->rect.width, 300.0F);
    EXPECT_FALSE(geometryResult.Unwrap().scopes.bottomStrip.has_value());
}

TEST(EditorWorkspaceGeometry, UsesEmergencyMinimumForConstrainedWorkspace) {
    const EditorPaneStableKey paneKey{"test.geometry.emergency"};
    auto paneRegistry = MakeGeometryPaneRegistry(
        paneKey, EditorWorkspaceSizeContract{
                     .ideal = {.width = 400.0F, .height = 300.0F},
                     .usableMinimum = {.width = 300.0F, .height = 200.0F},
                     .emergencyMinimum = {.width = 150.0F, .height = 100.0F},
                 });

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    const auto viewport = viewportResult.Unwrap();
    auto paneGroupResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {paneKey},
        .activePane = paneKey,
    });
    ASSERT_TRUE(paneGroupResult.IsOk());
    const auto paneGroup = paneGroupResult.Unwrap();
    auto rootResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = viewport,
        .second = paneGroup,
        .ratio = 0.9F,
    });
    ASSERT_TRUE(rootResult.IsOk());
    layout.primaryRoot = rootResult.Unwrap();
    const EditorWorkspaceSizeContract viewportSize{
        .ideal = {.width = 800.0F, .height = 600.0F},
        .usableMinimum = {.width = 200.0F, .height = 200.0F},
        .emergencyMinimum = {.width = 100.0F, .height = 100.0F},
    };
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = viewport,
        .mainWorkAreaRoot = layout.primaryRoot,
        .bottomStrip = std::nullopt,
    };

    auto usableResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 500.0F, .height = 200.0F},
        .viewportSizeContract = viewportSize,
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .sizeTier = EditorWorkspaceSizeTier::UsableMinimum,
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });
    auto emergencyResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 500.0F, .height = 200.0F},
        .viewportSizeContract = viewportSize,
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .sizeTier = EditorWorkspaceSizeTier::EmergencyMinimum,
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });

    EXPECT_TRUE(usableResult.IsErr());
    ASSERT_TRUE(emergencyResult.IsOk());
    const auto* paneGroupGeometry =
        FindNodeGeometry(emergencyResult.Unwrap().tree.nodes, paneGroup);
    ASSERT_NE(paneGroupGeometry, nullptr);
    EXPECT_FLOAT_EQ(paneGroupGeometry->rect.x, 350.0F);
    EXPECT_FLOAT_EQ(paneGroupGeometry->rect.width, 150.0F);
}

TEST(EditorWorkspaceGeometry, PaneGroupUsesLargestTabSizeContract) {
    const EditorPaneStableKey compactPane{"test.geometry.compact"};
    const EditorPaneStableKey widePane{"test.geometry.wide"};
    EditorPaneRegistry mutableRegistry;
    RegisterGeometryPane(mutableRegistry, compactPane,
                         {.ideal = {.width = 320.0F, .height = 300.0F},
                          .usableMinimum = {.width = 240.0F, .height = 200.0F},
                          .emergencyMinimum = {.width = 160.0F, .height = 100.0F}});
    RegisterGeometryPane(mutableRegistry, widePane,
                         {.ideal = {.width = 500.0F, .height = 260.0F},
                          .usableMinimum = {.width = 420.0F, .height = 180.0F},
                          .emergencyMinimum = {.width = 220.0F, .height = 90.0F}});
    auto frozen = mutableRegistry.Freeze();
    ASSERT_TRUE(frozen.IsOk());
    auto paneRegistry = std::move(frozen).Unwrap();

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    const auto viewport = viewportResult.Unwrap();
    auto paneGroupResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {compactPane, widePane},
        .activePane = compactPane,
    });
    ASSERT_TRUE(paneGroupResult.IsOk());
    const auto paneGroup = paneGroupResult.Unwrap();
    auto rootResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = viewport,
        .second = paneGroup,
        .ratio = 0.5F,
    });
    ASSERT_TRUE(rootResult.IsOk());
    layout.primaryRoot = rootResult.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = viewport,
        .mainWorkAreaRoot = layout.primaryRoot,
        .bottomStrip = std::nullopt,
    };

    auto geometryResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 1000.0F, .height = 600.0F},
        .viewportSizeContract = {.ideal = {.width = 600.0F, .height = 500.0F},
                                 .usableMinimum = {.width = 300.0F, .height = 240.0F},
                                 .emergencyMinimum = {.width = 180.0F, .height = 120.0F}},
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .sizeTier = EditorWorkspaceSizeTier::UsableMinimum,
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });

    ASSERT_TRUE(geometryResult.IsOk());
    const auto* groupContract =
        FindNodeSizeContract(geometryResult.Unwrap().nodeSizeContracts, paneGroup);
    ASSERT_NE(groupContract, nullptr);
    EXPECT_FLOAT_EQ(groupContract->contract.ideal.width, 500.0F);
    EXPECT_FLOAT_EQ(groupContract->contract.ideal.height, 300.0F);
    EXPECT_FLOAT_EQ(groupContract->contract.usableMinimum.width, 420.0F);
    EXPECT_FLOAT_EQ(groupContract->contract.usableMinimum.height, 200.0F);
    EXPECT_FLOAT_EQ(groupContract->contract.emergencyMinimum.width, 220.0F);
    EXPECT_FLOAT_EQ(groupContract->contract.emergencyMinimum.height, 100.0F);
}

TEST(EditorWorkspaceGeometry, AggregatesNestedSplitSizeContracts) {
    const EditorPaneStableKey sidePane{"test.geometry.nested.side"};
    const EditorPaneStableKey bottomPane{"test.geometry.nested.bottom"};
    EditorPaneRegistry mutableRegistry;
    RegisterGeometryPane(mutableRegistry, sidePane,
                         {.ideal = {.width = 400.0F, .height = 300.0F},
                          .usableMinimum = {.width = 300.0F, .height = 200.0F},
                          .emergencyMinimum = {.width = 150.0F, .height = 100.0F}});
    RegisterGeometryPane(mutableRegistry, bottomPane,
                         {.ideal = {.width = 500.0F, .height = 260.0F},
                          .usableMinimum = {.width = 400.0F, .height = 160.0F},
                          .emergencyMinimum = {.width = 220.0F, .height = 80.0F}});
    auto frozen = mutableRegistry.Freeze();
    ASSERT_TRUE(frozen.IsOk());
    auto paneRegistry = std::move(frozen).Unwrap();

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    const auto viewport = viewportResult.Unwrap();
    auto sideResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {sidePane},
        .activePane = sidePane,
    });
    ASSERT_TRUE(sideResult.IsOk());
    auto topResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = viewport,
        .second = sideResult.Unwrap(),
        .ratio = 0.5F,
    });
    ASSERT_TRUE(topResult.IsOk());
    auto bottomResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {bottomPane},
        .activePane = bottomPane,
    });
    ASSERT_TRUE(bottomResult.IsOk());
    auto rootResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::TopBottom,
        .first = topResult.Unwrap(),
        .second = bottomResult.Unwrap(),
        .ratio = 0.5F,
    });
    ASSERT_TRUE(rootResult.IsOk());
    layout.primaryRoot = rootResult.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = viewport,
        .mainWorkAreaRoot = topResult.Unwrap(),
        .bottomStrip = SceneWorkspaceBottomStrip{.root = bottomResult.Unwrap()},
    };

    auto geometryResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 1000.0F, .height = 700.0F},
        .viewportSizeContract = {.ideal = {.width = 800.0F, .height = 600.0F},
                                 .usableMinimum = {.width = 200.0F, .height = 200.0F},
                                 .emergencyMinimum = {.width = 100.0F, .height = 100.0F}},
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .sizeTier = EditorWorkspaceSizeTier::UsableMinimum,
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });

    ASSERT_TRUE(geometryResult.IsOk());
    const auto* rootContract =
        FindNodeSizeContract(geometryResult.Unwrap().nodeSizeContracts, layout.primaryRoot);
    ASSERT_NE(rootContract, nullptr);
    EXPECT_FLOAT_EQ(rootContract->contract.usableMinimum.width, 504.0F);
    EXPECT_FLOAT_EQ(rootContract->contract.usableMinimum.height, 364.0F);
    EXPECT_FLOAT_EQ(rootContract->contract.emergencyMinimum.width, 254.0F);
    EXPECT_FLOAT_EQ(rootContract->contract.emergencyMinimum.height, 184.0F);
}

TEST(EditorWorkspaceGeometry, ResolvesSceneWorkspaceScopeRectangles) {
    const EditorPaneStableKey bottomPane{"test.geometry.scope.bottom"};
    const EditorPaneStableKey sidePane{"test.geometry.scope.side"};
    EditorPaneRegistry mutableRegistry;
    const EditorWorkspaceSizeContract paneSizeContract{
        .ideal = {.width = 100.0F, .height = 100.0F},
        .usableMinimum = {.width = 50.0F, .height = 50.0F},
        .emergencyMinimum = {.width = 25.0F, .height = 25.0F},
    };
    RegisterGeometryPane(mutableRegistry, bottomPane, paneSizeContract);
    RegisterGeometryPane(mutableRegistry, sidePane, paneSizeContract);
    auto frozen = mutableRegistry.Freeze();
    ASSERT_TRUE(frozen.IsOk());
    auto paneRegistry = std::move(frozen).Unwrap();

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    const auto viewport = viewportResult.Unwrap();
    auto bottomResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {bottomPane},
        .activePane = bottomPane,
    });
    ASSERT_TRUE(bottomResult.IsOk());
    const auto bottom = bottomResult.Unwrap();
    auto mainWorkAreaResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::TopBottom,
        .first = viewport,
        .second = bottom,
        .ratio = 0.7F,
    });
    ASSERT_TRUE(mainWorkAreaResult.IsOk());
    const auto mainWorkArea = mainWorkAreaResult.Unwrap();
    auto sideResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {sidePane},
        .activePane = sidePane,
    });
    ASSERT_TRUE(sideResult.IsOk());
    auto rootResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = mainWorkArea,
        .second = sideResult.Unwrap(),
        .ratio = 0.8F,
    });
    ASSERT_TRUE(rootResult.IsOk());
    layout.primaryRoot = rootResult.Unwrap();

    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = viewport,
        .mainWorkAreaRoot = mainWorkArea,
        .bottomStrip = SceneWorkspaceBottomStrip{.root = bottom},
    };
    auto geometryResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 10.0F, .y = 20.0F, .width = 1000.0F, .height = 800.0F},
        .viewportSizeContract = paneSizeContract,
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });

    ASSERT_TRUE(geometryResult.IsOk());
    const auto& scopes = geometryResult.Unwrap().scopes;
    EXPECT_FLOAT_EQ(scopes.workspace.x, 10.0F);
    EXPECT_FLOAT_EQ(scopes.workspace.y, 20.0F);
    EXPECT_FLOAT_EQ(scopes.workspace.width, 1000.0F);
    EXPECT_FLOAT_EQ(scopes.workspace.height, 800.0F);
    EXPECT_FLOAT_EQ(scopes.mainWorkArea.x, 10.0F);
    EXPECT_FLOAT_EQ(scopes.mainWorkArea.y, 20.0F);
    EXPECT_FLOAT_EQ(scopes.mainWorkArea.width, 796.8F);
    EXPECT_FLOAT_EQ(scopes.mainWorkArea.height, 800.0F);
    EXPECT_FLOAT_EQ(scopes.viewport.x, 10.0F);
    EXPECT_FLOAT_EQ(scopes.viewport.y, 20.0F);
    EXPECT_NEAR(scopes.viewport.width, 796.8F, 0.0001F);
    EXPECT_NEAR(scopes.viewport.height, 557.2F, 0.0001F);
    ASSERT_TRUE(scopes.bottomStrip.has_value());
    EXPECT_FLOAT_EQ(scopes.bottomStrip->x, 10.0F);
    EXPECT_NEAR(scopes.bottomStrip->y, 581.2F, 0.0001F);
    EXPECT_NEAR(scopes.bottomStrip->width, 796.8F, 0.0001F);
    EXPECT_NEAR(scopes.bottomStrip->height, 238.8F, 0.0001F);

    const auto& corridors = geometryResult.Unwrap().scopeCorridors;
    EXPECT_FLOAT_EQ(corridors.workspace.left.x, 10.0F);
    EXPECT_FLOAT_EQ(corridors.workspace.left.width, 12.0F);
    EXPECT_FLOAT_EQ(corridors.workspace.right.x, 998.0F);
    EXPECT_FLOAT_EQ(corridors.workspace.right.width, 12.0F);
    EXPECT_FLOAT_EQ(corridors.workspace.bottom.y, 808.0F);
    EXPECT_FLOAT_EQ(corridors.workspace.bottom.height, 12.0F);

    EXPECT_FLOAT_EQ(corridors.mainWorkArea.left.x, 22.0F);
    EXPECT_FLOAT_EQ(corridors.mainWorkArea.left.width, 16.0F);
    EXPECT_NEAR(corridors.mainWorkArea.right.x, 790.8F, 0.0001F);
    EXPECT_FLOAT_EQ(corridors.mainWorkArea.right.width, 16.0F);
    EXPECT_FLOAT_EQ(corridors.mainWorkArea.bottom.y, 792.0F);
    EXPECT_FLOAT_EQ(corridors.mainWorkArea.bottom.height, 16.0F);
}

TEST(EditorWorkspaceGeometry, KeepsCoincidentScopeCorridorsAdjacentAtFullThickness) {
    const EditorPaneStableKey unusedPane{"test.geometry.scope.unused"};
    const EditorWorkspaceSizeContract sizeContract{
        .ideal = {.width = 100.0F, .height = 80.0F},
        .usableMinimum = {.width = 60.0F, .height = 40.0F},
        .emergencyMinimum = {.width = 30.0F, .height = 20.0F},
    };
    auto paneRegistry = MakeGeometryPaneRegistry(unusedPane, sizeContract);

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    layout.primaryRoot = viewportResult.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = layout.primaryRoot,
        .mainWorkAreaRoot = layout.primaryRoot,
        .bottomStrip = std::nullopt,
    };

    auto geometryResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 5.0F, .y = 7.0F, .width = 200.0F, .height = 120.0F},
        .viewportSizeContract = sizeContract,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });

    ASSERT_TRUE(geometryResult.IsOk()) << geometryResult.GetError().Message();
    const auto& corridors = geometryResult.Unwrap().scopeCorridors;
    EXPECT_FLOAT_EQ(corridors.workspace.left.x, 5.0F);
    EXPECT_FLOAT_EQ(corridors.workspace.right.x, 193.0F);
    EXPECT_FLOAT_EQ(corridors.workspace.bottom.y, 115.0F);
    EXPECT_FLOAT_EQ(corridors.mainWorkArea.left.x, 17.0F);
    EXPECT_FLOAT_EQ(corridors.mainWorkArea.right.x, 177.0F);
    EXPECT_FLOAT_EQ(corridors.mainWorkArea.bottom.y, 99.0F);
}

TEST(EditorWorkspaceGeometry, RejectsWorkspaceThatCannotFitScopeCorridors) {
    const EditorPaneStableKey unusedPane{"test.geometry.scope.too_small"};
    const EditorWorkspaceSizeContract sizeContract{
        .ideal = {.width = 40.0F, .height = 80.0F},
        .usableMinimum = {.width = 20.0F, .height = 40.0F},
        .emergencyMinimum = {.width = 10.0F, .height = 20.0F},
    };
    auto paneRegistry = MakeGeometryPaneRegistry(unusedPane, sizeContract);

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    layout.primaryRoot = viewportResult.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = layout.primaryRoot,
        .mainWorkAreaRoot = layout.primaryRoot,
        .bottomStrip = std::nullopt,
    };

    auto geometryResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 50.0F, .height = 100.0F},
        .viewportSizeContract = sizeContract,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .sizeTier = EditorWorkspaceSizeTier::EmergencyMinimum,
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });

    ASSERT_TRUE(geometryResult.IsErr());
    EXPECT_EQ(geometryResult.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceGeometry, ResolvesPaneLeafDockTargetsAtFixedSlots) {
    const EditorWorkspaceNodeId paneGroup{1U};
    const EditorWorkspaceGeometry geometry{
        .tree = {.nodes = {{.nodeId = paneGroup,
                            .rect = {.x = 100.0F, .y = 50.0F, .width = 200.0F, .height = 200.0F}}}},
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    const std::array<SceneDockTarget, 5> targets{
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Tab},
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Left},
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Right},
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Top},
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Bottom},
    };

    auto result = ResolveWorkspaceDockTargets(geometry, targets);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& resolved = result.Unwrap();
    ASSERT_EQ(resolved.size(), targets.size());

    const auto* center = FindPaneTargetGeometry(resolved, paneGroup, SceneDockPlacement::Tab);
    const auto* left = FindPaneTargetGeometry(resolved, paneGroup, SceneDockPlacement::Left);
    const auto* right = FindPaneTargetGeometry(resolved, paneGroup, SceneDockPlacement::Right);
    const auto* top = FindPaneTargetGeometry(resolved, paneGroup, SceneDockPlacement::Top);
    const auto* bottom = FindPaneTargetGeometry(resolved, paneGroup, SceneDockPlacement::Bottom);
    ASSERT_NE(center, nullptr);
    ASSERT_NE(left, nullptr);
    ASSERT_NE(right, nullptr);
    ASSERT_NE(top, nullptr);
    ASSERT_NE(bottom, nullptr);

    ExpectRect(center->visibleRect, {.x = 184.0F, .y = 134.0F, .width = 32.0F, .height = 32.0F});
    ExpectRect(center->hitRect, {.x = 180.0F, .y = 130.0F, .width = 40.0F, .height = 40.0F});
    ExpectRect(left->visibleRect, {.x = 140.0F, .y = 134.0F, .width = 32.0F, .height = 32.0F});
    ExpectRect(left->hitRect, {.x = 136.0F, .y = 130.0F, .width = 40.0F, .height = 40.0F});
    ExpectRect(right->visibleRect, {.x = 228.0F, .y = 134.0F, .width = 32.0F, .height = 32.0F});
    ExpectRect(top->visibleRect, {.x = 184.0F, .y = 90.0F, .width = 32.0F, .height = 32.0F});
    ExpectRect(bottom->visibleRect, {.x = 184.0F, .y = 178.0F, .width = 32.0F, .height = 32.0F});
}

TEST(EditorWorkspaceGeometry, ResolvesBottomStripSpanGripAndFourFixedTargets) {
    const EditorWorkspaceGeometry geometry{
        .scopes =
            {
                .workspace = {.x = 10.0F, .y = 20.0F, .width = 800.0F, .height = 600.0F},
                .bottomStrip =
                    EditorWorkspaceLogicalRect{
                        .x = 10.0F, .y = 420.0F, .width = 640.0F, .height = 200.0F},
                .bottomStripSpanGrip =
                    EditorWorkspaceLogicalRect{
                        .x = 628.0F, .y = 420.0F, .width = 22.0F, .height = 19.0F},
            },
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    const std::array spans{
        EditorBottomStripSpan{.left = EditorBottomStripLeftBoundary::Viewport,
                              .right = EditorBottomStripRightBoundary::Viewport},
        EditorBottomStripSpan{},
        EditorBottomStripSpan{.left = EditorBottomStripLeftBoundary::Viewport,
                              .right = EditorBottomStripRightBoundary::Workspace},
        EditorBottomStripSpan{.left = EditorBottomStripLeftBoundary::Workspace,
                              .right = EditorBottomStripRightBoundary::Workspace},
    };

    auto result = ResolveBottomStripSpanTargets(geometry, spans);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& targets = result.Unwrap();
    ASSERT_EQ(targets.size(), 4U);
    EXPECT_EQ(targets[0].span, spans[0]);
    EXPECT_EQ(targets[3].span, spans[3]);
    EXPECT_FLOAT_EQ(targets[3].visibleRect.x + targets[3].visibleRect.width, 650.0F);
    EXPECT_FLOAT_EQ(targets[3].visibleRect.y + targets[3].visibleRect.height, 412.0F);
    for (std::size_t index = 1; index < targets.size(); ++index) {
        EXPECT_FLOAT_EQ(targets[index].hitRect.x - targets[index - 1U].hitRect.x, 44.0F);
    }
}

TEST(EditorWorkspaceGeometry, ResolvesWorkspaceDockTargetsFromCorridorInnerEdges) {
    const EditorWorkspaceGeometry geometry{
        .scopes = {.workspace = {.x = 10.0F, .y = 20.0F, .width = 1000.0F, .height = 800.0F}},
        .scopeCorridors =
            {
                .workspace =
                    {
                        .left = {.x = 10.0F, .y = 20.0F, .width = 12.0F, .height = 800.0F},
                        .right = {.x = 998.0F, .y = 20.0F, .width = 12.0F, .height = 800.0F},
                        .bottom = {.x = 10.0F, .y = 808.0F, .width = 1000.0F, .height = 12.0F},
                    },
            },
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    const std::array<SceneDockTarget, 3> targets{
        SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Left},
        SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Right},
        SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Bottom},
    };

    auto result = ResolveWorkspaceDockTargets(geometry, targets);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& resolved = result.Unwrap();
    ASSERT_EQ(resolved.size(), targets.size());

    const auto* left =
        FindScopeTargetGeometry<SceneDockWorkspaceTarget>(resolved, SceneDockPlacement::Left);
    const auto* right =
        FindScopeTargetGeometry<SceneDockWorkspaceTarget>(resolved, SceneDockPlacement::Right);
    const auto* bottom =
        FindScopeTargetGeometry<SceneDockWorkspaceTarget>(resolved, SceneDockPlacement::Bottom);
    ASSERT_NE(left, nullptr);
    ASSERT_NE(right, nullptr);
    ASSERT_NE(bottom, nullptr);

    ExpectRect(left->visibleRect, {.x = 22.0F, .y = 404.0F, .width = 32.0F, .height = 32.0F});
    ExpectRect(left->hitRect, {.x = 18.0F, .y = 400.0F, .width = 40.0F, .height = 40.0F});
    ExpectRect(right->visibleRect, {.x = 966.0F, .y = 404.0F, .width = 32.0F, .height = 32.0F});
    ExpectRect(bottom->visibleRect, {.x = 494.0F, .y = 776.0F, .width = 32.0F, .height = 32.0F});
    ExpectRect(bottom->hitRect, {.x = 490.0F, .y = 772.0F, .width = 40.0F, .height = 40.0F});
}

TEST(EditorWorkspaceGeometry, KeepsViewportDockTargetsOnLocalFixedSlots) {
    const EditorWorkspaceGeometry geometry{
        .scopes = {.viewport = {.x = 100.0F, .y = 50.0F, .width = 200.0F, .height = 200.0F}},
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    const std::array<SceneDockTarget, 3> targets{
        SceneDockViewportTarget{.placement = SceneDockPlacement::Left},
        SceneDockViewportTarget{.placement = SceneDockPlacement::Right},
        SceneDockViewportTarget{.placement = SceneDockPlacement::Bottom},
    };

    auto result = ResolveWorkspaceDockTargets(geometry, targets);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& resolved = result.Unwrap();
    ASSERT_EQ(resolved.size(), targets.size());
    const auto* left =
        FindScopeTargetGeometry<SceneDockViewportTarget>(resolved, SceneDockPlacement::Left);
    const auto* right =
        FindScopeTargetGeometry<SceneDockViewportTarget>(resolved, SceneDockPlacement::Right);
    const auto* bottom =
        FindScopeTargetGeometry<SceneDockViewportTarget>(resolved, SceneDockPlacement::Bottom);
    ASSERT_NE(left, nullptr);
    ASSERT_NE(right, nullptr);
    ASSERT_NE(bottom, nullptr);
    ExpectRect(left->visibleRect, {.x = 140.0F, .y = 134.0F, .width = 32.0F, .height = 32.0F});
    ExpectRect(right->visibleRect, {.x = 228.0F, .y = 134.0F, .width = 32.0F, .height = 32.0F});
    ExpectRect(bottom->visibleRect, {.x = 184.0F, .y = 178.0F, .width = 32.0F, .height = 32.0F});
}

TEST(EditorWorkspaceGeometry, ResolvesMainWorkAreaDockTargetsFromInnerCorridors) {
    const EditorWorkspaceGeometry geometry{
        .scopes =
            {
                .mainWorkArea = {.x = 100.0F, .y = 50.0F, .width = 600.0F, .height = 400.0F},
            },
        .scopeCorridors =
            {
                .mainWorkArea =
                    {
                        .left = {.x = 112.0F, .y = 50.0F, .width = 16.0F, .height = 400.0F},
                        .right = {.x = 672.0F, .y = 50.0F, .width = 16.0F, .height = 400.0F},
                        .bottom = {.x = 100.0F, .y = 422.0F, .width = 600.0F, .height = 16.0F},
                    },
            },
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    const std::array<SceneDockTarget, 3> targets{
        SceneDockMainWorkAreaTarget{.placement = SceneDockPlacement::Left},
        SceneDockMainWorkAreaTarget{.placement = SceneDockPlacement::Right},
        SceneDockMainWorkAreaTarget{.placement = SceneDockPlacement::Bottom},
    };

    auto result = ResolveWorkspaceDockTargets(geometry, targets);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& resolved = result.Unwrap();
    ASSERT_EQ(resolved.size(), targets.size());
    const auto* left =
        FindScopeTargetGeometry<SceneDockMainWorkAreaTarget>(resolved, SceneDockPlacement::Left);
    const auto* right =
        FindScopeTargetGeometry<SceneDockMainWorkAreaTarget>(resolved, SceneDockPlacement::Right);
    const auto* bottom =
        FindScopeTargetGeometry<SceneDockMainWorkAreaTarget>(resolved, SceneDockPlacement::Bottom);
    ASSERT_NE(left, nullptr);
    ASSERT_NE(right, nullptr);
    ASSERT_NE(bottom, nullptr);
    ExpectRect(left->visibleRect, {.x = 128.0F, .y = 234.0F, .width = 32.0F, .height = 32.0F});
    ExpectRect(right->visibleRect, {.x = 640.0F, .y = 234.0F, .width = 32.0F, .height = 32.0F});
    ExpectRect(bottom->visibleRect, {.x = 384.0F, .y = 390.0F, .width = 32.0F, .height = 32.0F});
}

TEST(EditorWorkspaceGeometry, OmitsDockTargetSetWhenFixedSlotsCannotFit) {
    const EditorWorkspaceNodeId paneGroup{1U};
    const EditorWorkspaceGeometry geometry{
        .tree = {.nodes = {{.nodeId = paneGroup,
                            .rect = {.x = 0.0F, .y = 0.0F, .width = 100.0F, .height = 100.0F}}}},
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    const std::array<SceneDockTarget, 5> targets{
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Tab},
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Left},
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Right},
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Top},
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = SceneDockPlacement::Bottom},
    };

    auto result = ResolveWorkspaceDockTargets(geometry, targets);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().empty());
}

TEST(EditorWorkspaceGeometry, OmitsDockTargetSetWhenHitRectanglesConflict) {
    const EditorWorkspaceGeometry geometry{
        .scopes = {.workspace = {.x = 0.0F, .y = 0.0F, .width = 90.0F, .height = 90.0F}},
        .scopeCorridors =
            {
                .workspace =
                    {
                        .left = {.x = 0.0F, .y = 0.0F, .width = 12.0F, .height = 90.0F},
                        .right = {.x = 78.0F, .y = 0.0F, .width = 12.0F, .height = 90.0F},
                        .bottom = {.x = 0.0F, .y = 78.0F, .width = 90.0F, .height = 12.0F},
                    },
            },
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    const std::array<SceneDockTarget, 2> targets{
        SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Left},
        SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Right},
    };

    auto result = ResolveWorkspaceDockTargets(geometry, targets);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().empty());
}

TEST(EditorWorkspaceGeometry, RejectsUnsupportedViewportDockTargetPlacement) {
    const EditorWorkspaceGeometry geometry{
        .scopes = {.viewport = {.x = 0.0F, .y = 0.0F, .width = 200.0F, .height = 200.0F}},
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    const std::array<SceneDockTarget, 1> targets{
        SceneDockViewportTarget{.placement = SceneDockPlacement::Top},
    };

    auto result = ResolveWorkspaceDockTargets(geometry, targets);

    EXPECT_TRUE(result.IsErr());
}

TEST(EditorWorkspaceGeometry, RejectsDockTargetsFromDifferentScopes) {
    const EditorWorkspaceGeometry geometry{
        .scopes =
            {
                .workspace = {.x = 0.0F, .y = 0.0F, .width = 400.0F, .height = 300.0F},
                .viewport = {.x = 50.0F, .y = 40.0F, .width = 300.0F, .height = 200.0F},
            },
        .scopeCorridors =
            {
                .workspace =
                    {
                        .left = {.x = 0.0F, .y = 0.0F, .width = 12.0F, .height = 300.0F},
                        .right = {.x = 388.0F, .y = 0.0F, .width = 12.0F, .height = 300.0F},
                        .bottom = {.x = 0.0F, .y = 288.0F, .width = 400.0F, .height = 12.0F},
                    },
            },
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    const std::array<SceneDockTarget, 2> targets{
        SceneDockViewportTarget{.placement = SceneDockPlacement::Left},
        SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Left},
    };

    auto result = ResolveWorkspaceDockTargets(geometry, targets);

    EXPECT_TRUE(result.IsErr());
}

TEST(EditorWorkspaceGeometry, ResolvesSinglePaneDockSplitFromIdealExtent) {
    const EditorPaneStableKey movingPane{"test.geometry.preview.moving"};
    const EditorWorkspaceSizeContract movingSize{
        .ideal = {.width = 120.0F, .height = 240.0F},
        .usableMinimum = {.width = 80.0F, .height = 160.0F},
        .emergencyMinimum = {.width = 60.0F, .height = 120.0F},
    };
    auto paneRegistry = MakeGeometryPaneRegistry(movingPane, movingSize);

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    layout.primaryRoot = viewportResult.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = layout.primaryRoot,
        .mainWorkAreaRoot = layout.primaryRoot,
        .bottomStrip = std::nullopt,
    };
    const EditorWorkspaceGeometry geometry{
        .tree = {.nodes = {{.nodeId = layout.primaryRoot,
                            .rect = {.x = 10.0F, .y = 20.0F, .width = 500.0F, .height = 300.0F}}}},
        .nodeSizeContracts = {{
            .nodeId = layout.primaryRoot,
            .contract =
                {
                    .ideal = {.width = 500.0F, .height = 300.0F},
                    .usableMinimum = {.width = 300.0F, .height = 200.0F},
                    .emergencyMinimum = {.width = 240.0F, .height = 160.0F},
                },
        }},
        .scopes =
            {
                .workspace = {.x = 10.0F, .y = 20.0F, .width = 500.0F, .height = 300.0F},
                .viewport = {.x = 10.0F, .y = 20.0F, .width = 500.0F, .height = 300.0F},
                .mainWorkArea = {.x = 10.0F, .y = 20.0F, .width = 500.0F, .height = 300.0F},
            },
        .scopeSizeContracts =
            {
                .workspace = {.ideal = {.width = 500.0F, .height = 300.0F},
                              .usableMinimum = {.width = 300.0F, .height = 200.0F},
                              .emergencyMinimum = {.width = 240.0F, .height = 160.0F}},
                .viewport = {.ideal = {.width = 500.0F, .height = 300.0F},
                             .usableMinimum = {.width = 300.0F, .height = 200.0F},
                             .emergencyMinimum = {.width = 240.0F, .height = 160.0F}},
                .mainWorkArea = {.ideal = {.width = 500.0F, .height = 300.0F},
                                 .usableMinimum = {.width = 300.0F, .height = 200.0F},
                                 .emergencyMinimum = {.width = 240.0F, .height = 160.0F}},
            },
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    const SceneDockTarget target{SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Right}};

    auto result = ResolveWorkspaceDockSplit({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .geometry = geometry,
        .movingPane = movingPane,
        .target = target,
    });

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().targetNode, layout.primaryRoot);
    EXPECT_EQ(result.Unwrap().axis, EditorWorkspaceSplitAxis::LeftRight);
    EXPECT_NEAR(result.Unwrap().firstChildRatio, 376.0F / 496.0F, 0.000001F);
}

TEST(EditorWorkspaceGeometry, RejectsDockSplitThatCannotFitUsableMinimums) {
    const EditorPaneStableKey movingPane{"test.geometry.preview.constrained"};
    auto paneRegistry = MakeGeometryPaneRegistry(
        movingPane, {.ideal = {.width = 120.0F, .height = 240.0F},
                     .usableMinimum = {.width = 80.0F, .height = 160.0F},
                     .emergencyMinimum = {.width = 60.0F, .height = 120.0F}});

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    layout.primaryRoot = viewportResult.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = layout.primaryRoot,
        .mainWorkAreaRoot = layout.primaryRoot,
        .bottomStrip = std::nullopt,
    };
    const EditorWorkspaceGeometry geometry{
        .tree = {.nodes = {{.nodeId = layout.primaryRoot,
                            .rect = {.x = 0.0F, .y = 0.0F, .width = 380.0F, .height = 300.0F}}}},
        .nodeSizeContracts = {{
            .nodeId = layout.primaryRoot,
            .contract =
                {
                    .ideal = {.width = 380.0F, .height = 300.0F},
                    .usableMinimum = {.width = 300.0F, .height = 200.0F},
                    .emergencyMinimum = {.width = 240.0F, .height = 160.0F},
                },
        }},
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
    const SceneDockTarget target{SceneDockViewportTarget{.placement = SceneDockPlacement::Right}};

    auto result = ResolveWorkspaceDockSplit({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .geometry = geometry,
        .movingPane = movingPane,
        .target = target,
    });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceGeometry, ResolvesSplitPreviewFromCandidateGeometry) {
    const EditorPaneStableKey movingPane{"test.geometry.preview.moving"};
    const EditorPaneStableKey siblingPane{"test.geometry.preview.sibling"};
    EditorPaneRegistry registry;
    RegisterGeometryPane(registry, movingPane,
                         {.ideal = {.width = 120.0F, .height = 240.0F},
                          .usableMinimum = {.width = 80.0F, .height = 160.0F},
                          .emergencyMinimum = {.width = 60.0F, .height = 120.0F}});
    RegisterGeometryPane(registry, siblingPane,
                         {.ideal = {.width = 180.0F, .height = 180.0F},
                          .usableMinimum = {.width = 120.0F, .height = 140.0F},
                          .emergencyMinimum = {.width = 90.0F, .height = 100.0F}});
    auto frozen = registry.Freeze();
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    auto paneRegistry = std::move(frozen).Unwrap();

    EditorWorkspaceLayout accepted;
    auto viewportResult = accepted.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    const auto viewport = viewportResult.Unwrap();
    auto sourceGroupResult = accepted.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {movingPane, siblingPane},
        .activePane = movingPane,
    });
    ASSERT_TRUE(sourceGroupResult.IsOk());
    const auto sourceGroup = sourceGroupResult.Unwrap();
    auto rootResult = accepted.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::TopBottom,
        .first = viewport,
        .second = sourceGroup,
        .ratio = 0.6F,
    });
    ASSERT_TRUE(rootResult.IsOk());
    accepted.primaryRoot = rootResult.Unwrap();
    const SceneWorkspaceAnchors acceptedAnchors{
        .viewportLeaf = viewport,
        .mainWorkAreaRoot = accepted.primaryRoot,
        .bottomStrip = std::nullopt,
    };
    const EditorWorkspaceSizeContract viewportSize{
        .ideal = {.width = 800.0F, .height = 400.0F},
        .usableMinimum = {.width = 300.0F, .height = 200.0F},
        .emergencyMinimum = {.width = 240.0F, .height = 160.0F},
    };
    constexpr EditorWorkspaceLogicalRect kWorkspaceRect{
        .x = 0.0F,
        .y = 0.0F,
        .width = 800.0F,
        .height = 600.0F,
    };
    constexpr float kSplitterThickness = 4.0F;
    auto acceptedGeometry = SolveWorkspaceGeometry({
        .layout = accepted,
        .paneRegistry = paneRegistry,
        .anchors = acceptedAnchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = kWorkspaceRect,
        .viewportSizeContract = viewportSize,
        .splitterThickness = kSplitterThickness,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });
    ASSERT_TRUE(acceptedGeometry.IsOk()) << acceptedGeometry.GetError().Message();

    const SceneDockTarget target{SceneDockViewportTarget{.placement = SceneDockPlacement::Right}};
    auto split = ResolveWorkspaceDockSplit({
        .layout = accepted,
        .paneRegistry = paneRegistry,
        .anchors = acceptedAnchors,
        .geometry = acceptedGeometry.Unwrap(),
        .movingPane = movingPane,
        .target = target,
    });
    ASSERT_TRUE(split.IsOk()) << split.GetError().Message();

    auto candidate = accepted;
    auto applied = SplitEditorWorkspacePaneTab(
        candidate, sourceGroup, movingPane, split.Unwrap().targetNode, split.Unwrap().axis,
        EditorWorkspaceSplitPlacement::After, split.Unwrap().firstChildRatio);
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    auto normalized = NormalizeEditorWorkspaceLayout(candidate);
    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    auto movingGroup = normalized.Unwrap().Resolve(applied.Unwrap().paneGroup);
    ASSERT_TRUE(movingGroup.IsOk()) << movingGroup.GetError().Message();
    auto viewportAnchor = normalized.Unwrap().Resolve(acceptedAnchors.viewportLeaf);
    ASSERT_TRUE(viewportAnchor.IsOk()) << viewportAnchor.GetError().Message();
    auto mainWorkAreaAnchor = normalized.Unwrap().Resolve(acceptedAnchors.mainWorkAreaRoot);
    ASSERT_TRUE(mainWorkAreaAnchor.IsOk()) << mainWorkAreaAnchor.GetError().Message();
    const SceneWorkspaceAnchors candidateAnchors{
        .viewportLeaf = viewportAnchor.Unwrap(),
        .mainWorkAreaRoot = mainWorkAreaAnchor.Unwrap(),
        .bottomStrip = std::nullopt,
    };
    ASSERT_TRUE(ValidateEditorWorkspaceLayout(candidate, paneRegistry).IsOk());
    const std::array movingPanes{movingPane};
    auto policy = EvaluateSceneDockPolicy(candidate, candidateAnchors, paneRegistry,
                                          {.movingPanes = movingPanes, .target = target});
    ASSERT_TRUE(policy.IsOk()) << policy.GetError().Message();

    auto candidateGeometry = SolveWorkspaceGeometry({
        .layout = candidate,
        .paneRegistry = paneRegistry,
        .anchors = candidateAnchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = kWorkspaceRect,
        .viewportSizeContract = viewportSize,
        .splitterThickness = kSplitterThickness,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });
    ASSERT_TRUE(candidateGeometry.IsOk()) << candidateGeometry.GetError().Message();
    auto preview = ResolveWorkspaceDockSplitPreviewRect(candidate, candidateGeometry.Unwrap(),
                                                        movingGroup.Unwrap());
    ASSERT_TRUE(preview.IsOk()) << preview.GetError().Message();
    EXPECT_FLOAT_EQ(preview.Unwrap().width, 120.0F);

    auto committedGeometry = SolveWorkspaceGeometry({
        .layout = candidate,
        .paneRegistry = paneRegistry,
        .anchors = candidateAnchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = kWorkspaceRect,
        .viewportSizeContract = viewportSize,
        .splitterThickness = kSplitterThickness,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });
    ASSERT_TRUE(committedGeometry.IsOk()) << committedGeometry.GetError().Message();
    const auto* committedMovingGroup =
        FindNodeGeometry(committedGeometry.Unwrap().tree.nodes, movingGroup.Unwrap());
    ASSERT_NE(committedMovingGroup, nullptr);
    ExpectRect(preview.Unwrap(), committedMovingGroup->rect);
}

TEST(EditorWorkspaceGeometry, RejectsUnknownSceneWorkspaceAnchor) {
    const EditorPaneStableKey paneKey{"test.geometry.anchor.unknown"};
    auto paneRegistry =
        MakeGeometryPaneRegistry(paneKey, {.ideal = {.width = 100.0F, .height = 100.0F},
                                           .usableMinimum = {.width = 50.0F, .height = 50.0F},
                                           .emergencyMinimum = {.width = 25.0F, .height = 25.0F}});

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    layout.primaryRoot = viewportResult.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = layout.primaryRoot,
        .mainWorkAreaRoot = EditorWorkspaceNodeId{2U},
        .bottomStrip = std::nullopt,
    };

    auto geometryResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 200.0F, .height = 200.0F},
        .viewportSizeContract = {.ideal = {.width = 100.0F, .height = 100.0F},
                                 .usableMinimum = {.width = 50.0F, .height = 50.0F},
                                 .emergencyMinimum = {.width = 25.0F, .height = 25.0F}},
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });

    EXPECT_TRUE(geometryResult.IsErr());
}

TEST(EditorWorkspaceGeometry, RejectsNonViewportSceneWorkspaceAnchor) {
    const EditorPaneStableKey paneKey{"test.geometry.anchor.non_viewport"};
    const EditorWorkspaceSizeContract sizeContract{
        .ideal = {.width = 100.0F, .height = 100.0F},
        .usableMinimum = {.width = 50.0F, .height = 50.0F},
        .emergencyMinimum = {.width = 25.0F, .height = 25.0F},
    };
    auto paneRegistry = MakeGeometryPaneRegistry(paneKey, sizeContract);

    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());
    auto paneGroupResult = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {paneKey},
        .activePane = paneKey,
    });
    ASSERT_TRUE(paneGroupResult.IsOk());
    auto rootResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = viewportResult.Unwrap(),
        .second = paneGroupResult.Unwrap(),
        .ratio = 0.5F,
    });
    ASSERT_TRUE(rootResult.IsOk());
    layout.primaryRoot = rootResult.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = paneGroupResult.Unwrap(),
        .mainWorkAreaRoot = layout.primaryRoot,
        .bottomStrip = std::nullopt,
    };

    auto geometryResult = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 300.0F, .height = 200.0F},
        .viewportSizeContract = sizeContract,
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });

    EXPECT_TRUE(geometryResult.IsErr());
}

TEST(EditorWorkspaceGeometry, RejectsUnknownRoot) {
    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());

    auto geometryResult = SolveWorkspaceTreeGeometry(
        layout, EditorWorkspaceNodeId{2U},
        EditorWorkspaceLogicalRect{.x = 0.0F, .y = 0.0F, .width = 100.0F, .height = 100.0F}, 4.0F);

    EXPECT_TRUE(geometryResult.IsErr());
}

TEST(EditorWorkspaceGeometry, RejectsNonFiniteRootRectangle) {
    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());

    auto geometryResult = SolveWorkspaceTreeGeometry(
        layout, viewportResult.Unwrap(),
        EditorWorkspaceLogicalRect{.x = 0.0F,
                                   .y = 0.0F,
                                   .width = std::numeric_limits<float>::infinity(),
                                   .height = 100.0F},
        4.0F);

    EXPECT_TRUE(geometryResult.IsErr());
}

TEST(EditorWorkspaceGeometry, RejectsNegativeSplitterThickness) {
    EditorWorkspaceLayout layout;
    auto viewportResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewportResult.IsOk());

    auto geometryResult = SolveWorkspaceTreeGeometry(
        layout, viewportResult.Unwrap(),
        EditorWorkspaceLogicalRect{.x = 0.0F, .y = 0.0F, .width = 100.0F, .height = 100.0F}, -1.0F);

    EXPECT_TRUE(geometryResult.IsErr());
}

TEST(EditorWorkspaceGeometry, RejectsSplitterThatConsumesSplitAxis) {
    EditorWorkspaceLayout layout;
    auto firstResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(firstResult.IsOk());
    auto secondResult = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(secondResult.IsOk());
    auto rootResult = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = firstResult.Unwrap(),
        .second = secondResult.Unwrap(),
        .ratio = 0.5F,
    });
    ASSERT_TRUE(rootResult.IsOk());

    auto geometryResult = SolveWorkspaceTreeGeometry(
        layout, rootResult.Unwrap(),
        EditorWorkspaceLogicalRect{.x = 0.0F, .y = 0.0F, .width = 4.0F, .height = 100.0F}, 4.0F);

    EXPECT_TRUE(geometryResult.IsErr());
}

TEST(EditorWorkspaceGeometry, ResolvesEqualTwoRegionPaneSplit) {
    const EditorPaneStableKey moving{"test.geometry.equal.moving"};
    const EditorPaneStableKey sibling{"test.geometry.equal.sibling"};
    const EditorWorkspaceSizeContract sizeContract{
        .ideal = {.width = 200.0F, .height = 180.0F},
        .usableMinimum = {.width = 80.0F, .height = 80.0F},
        .emergencyMinimum = {.width = 40.0F, .height = 40.0F},
    };
    EditorPaneRegistry registry;
    RegisterGeometryPane(registry, moving, sizeContract);
    RegisterGeometryPane(registry, sibling, sizeContract);
    auto paneRegistry = std::move(registry.Freeze()).Unwrap();

    EditorWorkspaceLayout layout;
    const auto viewport = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{}).Unwrap();
    const auto group =
        layout.nodes
            .AddNode(EditorWorkspacePaneGroup{.tabs = {moving, sibling}, .activePane = moving})
            .Unwrap();
    layout.primaryRoot =
        layout.nodes
            .AddNode(EditorWorkspaceBinarySplit{.axis = EditorWorkspaceSplitAxis::TopBottom,
                                                .first = viewport,
                                                .second = group,
                                                .ratio = 0.7F})
            .Unwrap();
    auto geometry = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = layout.primaryRoot},
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 800.0F, .height = 600.0F},
        .viewportSizeContract = sizeContract,
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();

    auto plan = ResolveWorkspaceEqualPaneSplit(layout, geometry.Unwrap(), paneRegistry, moving,
                                               group, SceneDockPlacement::Right);
    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    EXPECT_EQ(plan.Unwrap().axis, EditorWorkspaceSplitAxis::LeftRight);
    EXPECT_EQ(plan.Unwrap().leafPlacement, EditorWorkspaceSplitPlacement::After);
    EXPECT_FALSE(plan.Unwrap().requiresAlignedAncestorReflow);
    EXPECT_FLOAT_EQ(plan.Unwrap().firstChildRatio, 0.5F);
}

TEST(EditorWorkspaceGeometry, SplitsTheHitLeafOnAnAlignedRun) {
    const EditorPaneStableKey moving{"test.geometry.three.moving"};
    const EditorPaneStableKey leading{"test.geometry.three.leading"};
    const EditorPaneStableKey trailing{"test.geometry.three.trailing"};
    const EditorWorkspaceSizeContract sizeContract{
        .ideal = {.width = 200.0F, .height = 180.0F},
        .usableMinimum = {.width = 80.0F, .height = 80.0F},
        .emergencyMinimum = {.width = 40.0F, .height = 40.0F},
    };
    EditorPaneRegistry registry;
    RegisterGeometryPane(registry, moving, sizeContract);
    RegisterGeometryPane(registry, leading, sizeContract);
    RegisterGeometryPane(registry, trailing, sizeContract);
    auto paneRegistry = std::move(registry.Freeze()).Unwrap();

    EditorWorkspaceLayout layout;
    const auto viewport = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{}).Unwrap();
    const auto leadingGroup =
        layout.nodes
            .AddNode(EditorWorkspacePaneGroup{.tabs = {leading, moving}, .activePane = leading})
            .Unwrap();
    const auto trailingGroup =
        layout.nodes.AddNode(EditorWorkspacePaneGroup{.tabs = {trailing}, .activePane = trailing})
            .Unwrap();
    const auto run =
        layout.nodes
            .AddNode(EditorWorkspaceBinarySplit{.axis = EditorWorkspaceSplitAxis::LeftRight,
                                                .first = leadingGroup,
                                                .second = trailingGroup,
                                                .ratio = 0.5F})
            .Unwrap();
    layout.primaryRoot =
        layout.nodes
            .AddNode(EditorWorkspaceBinarySplit{.axis = EditorWorkspaceSplitAxis::TopBottom,
                                                .first = viewport,
                                                .second = run,
                                                .ratio = 0.65F})
            .Unwrap();
    auto geometry = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = layout.primaryRoot},
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 900.0F, .height = 600.0F},
        .viewportSizeContract = sizeContract,
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();

    auto left = ResolveWorkspaceEqualPaneSplit(layout, geometry.Unwrap(), paneRegistry, moving,
                                               leadingGroup, SceneDockPlacement::Left);
    ASSERT_TRUE(left.IsOk()) << left.GetError().Message();
    EXPECT_EQ(left.Unwrap().leafTarget, leadingGroup);
    EXPECT_EQ(left.Unwrap().leafPlacement, EditorWorkspaceSplitPlacement::Before);
    EXPECT_FLOAT_EQ(left.Unwrap().firstChildRatio, 0.5F);

    auto middle = ResolveWorkspaceEqualPaneSplit(layout, geometry.Unwrap(), paneRegistry, moving,
                                                 leadingGroup, SceneDockPlacement::Right);
    ASSERT_TRUE(middle.IsOk()) << middle.GetError().Message();
    EXPECT_EQ(middle.Unwrap().leafTarget, leadingGroup);
    EXPECT_EQ(middle.Unwrap().leafPlacement, EditorWorkspaceSplitPlacement::After);
    EXPECT_FLOAT_EQ(middle.Unwrap().firstChildRatio, 0.5F);

    auto trailingSlot = ResolveWorkspaceEqualPaneSplit(
        layout, geometry.Unwrap(), paneRegistry, moving, trailingGroup, SceneDockPlacement::Right);
    ASSERT_TRUE(trailingSlot.IsOk()) << trailingSlot.GetError().Message();
    EXPECT_EQ(trailingSlot.Unwrap().leafTarget, trailingGroup);
    EXPECT_FLOAT_EQ(trailingSlot.Unwrap().firstChildRatio, 0.5F);

    auto perpendicular = ResolveWorkspaceEqualPaneSplit(
        layout, geometry.Unwrap(), paneRegistry, moving, trailingGroup, SceneDockPlacement::Top);
    ASSERT_TRUE(perpendicular.IsOk()) << perpendicular.GetError().Message();
    EXPECT_EQ(perpendicular.Unwrap().axis, EditorWorkspaceSplitAxis::TopBottom);
    EXPECT_FLOAT_EQ(perpendicular.Unwrap().firstChildRatio, 0.5F);
}

TEST(EditorWorkspaceGeometry, RejectsEqualSplitWhenUsableMinimumsDoNotFit) {
    const EditorPaneStableKey moving{"test.geometry.equal.tight.moving"};
    const EditorPaneStableKey sibling{"test.geometry.equal.tight.sibling"};
    const EditorWorkspaceSizeContract sizeContract{
        .ideal = {.width = 400.0F, .height = 180.0F},
        .usableMinimum = {.width = 300.0F, .height = 80.0F},
        .emergencyMinimum = {.width = 200.0F, .height = 40.0F},
    };
    EditorPaneRegistry registry;
    RegisterGeometryPane(registry, moving, sizeContract);
    RegisterGeometryPane(registry, sibling, sizeContract);
    auto paneRegistry = std::move(registry.Freeze()).Unwrap();

    EditorWorkspaceLayout layout;
    const auto viewport = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{}).Unwrap();
    const auto group =
        layout.nodes
            .AddNode(EditorWorkspacePaneGroup{.tabs = {moving, sibling}, .activePane = moving})
            .Unwrap();
    layout.primaryRoot =
        layout.nodes
            .AddNode(EditorWorkspaceBinarySplit{.axis = EditorWorkspaceSplitAxis::TopBottom,
                                                .first = viewport,
                                                .second = group,
                                                .ratio = 0.8F})
            .Unwrap();
    auto geometry = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = layout.primaryRoot},
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 500.0F, .height = 400.0F},
        .viewportSizeContract =
            {
                .ideal = {.width = 400.0F, .height = 240.0F},
                .usableMinimum = {.width = 200.0F, .height = 120.0F},
                .emergencyMinimum = {.width = 100.0F, .height = 80.0F},
            },
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();

    auto plan = ResolveWorkspaceEqualPaneSplit(layout, geometry.Unwrap(), paneRegistry, moving,
                                               group, SceneDockPlacement::Right);
    EXPECT_TRUE(plan.IsErr());
}

TEST(EditorWorkspaceGeometry, RejectsUnequalFallbackWhenNoAlignedAncestorCanExpand) {
    const EditorPaneStableKey moving{"test.geometry.unequal.min.moving"};
    const EditorPaneStableKey sibling{"test.geometry.unequal.min.sibling"};
    const EditorWorkspaceSizeContract movingContract{
        .ideal = {.width = 320.0F, .height = 180.0F},
        .usableMinimum = {.width = 300.0F, .height = 80.0F},
        .emergencyMinimum = {.width = 200.0F, .height = 40.0F},
    };
    const EditorWorkspaceSizeContract targetContract{
        .ideal = {.width = 400.0F, .height = 180.0F},
        .usableMinimum = {.width = 400.0F, .height = 80.0F},
        .emergencyMinimum = {.width = 200.0F, .height = 40.0F},
    };
    EditorPaneRegistry registry;
    RegisterGeometryPane(registry, moving, movingContract);
    RegisterGeometryPane(registry, sibling, targetContract);
    auto paneRegistry = std::move(registry.Freeze()).Unwrap();

    EditorWorkspaceLayout layout;
    const auto viewport = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{}).Unwrap();
    const auto group =
        layout.nodes
            .AddNode(EditorWorkspacePaneGroup{.tabs = {moving, sibling}, .activePane = sibling})
            .Unwrap();
    layout.primaryRoot =
        layout.nodes
            .AddNode(EditorWorkspaceBinarySplit{.axis = EditorWorkspaceSplitAxis::TopBottom,
                                                .first = viewport,
                                                .second = group,
                                                .ratio = 0.55F})
            .Unwrap();
    auto geometry = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = layout.primaryRoot},
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 720.0F, .height = 600.0F},
        .viewportSizeContract = targetContract,
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale().Value(),
    });
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto groupGeometry = std::ranges::find(geometry.Unwrap().tree.nodes, group,
                                                 &EditorWorkspaceNodeGeometry::nodeId);
    ASSERT_NE(groupGeometry, geometry.Unwrap().tree.nodes.end());
    const float available = groupGeometry->rect.width - geometry.Unwrap().splitterThickness;
    ASSERT_GE(available, 300.0F + 400.0F);
    ASSERT_LT(available, 2.0F * std::max(300.0F, 400.0F));

    auto plan = ResolveWorkspaceEqualPaneSplit(layout, geometry.Unwrap(), paneRegistry, moving,
                                               group, SceneDockPlacement::Left);
    EXPECT_TRUE(plan.IsErr());
}

TEST(EditorWorkspaceGeometry, EqualSplitScalesTheMovingPaneMinimum) {
    const EditorPaneStableKey moving{"test.geometry.scaled.moving"};
    const EditorPaneStableKey sourceSibling{"test.geometry.scaled.source_sibling"};
    const EditorPaneStableKey target{"test.geometry.scaled.target"};
    const EditorWorkspaceSizeContract movingContract{
        .ideal = {.width = 300.0F, .height = 180.0F},
        .usableMinimum = {.width = 220.0F, .height = 80.0F},
        .emergencyMinimum = {.width = 160.0F, .height = 40.0F},
    };
    const EditorWorkspaceSizeContract compactContract{
        .ideal = {.width = 160.0F, .height = 140.0F},
        .usableMinimum = {.width = 80.0F, .height = 80.0F},
        .emergencyMinimum = {.width = 40.0F, .height = 40.0F},
    };
    EditorPaneRegistry registry;
    RegisterGeometryPane(registry, moving, movingContract);
    RegisterGeometryPane(registry, sourceSibling, compactContract);
    RegisterGeometryPane(registry, target, compactContract);
    auto paneRegistry = std::move(registry.Freeze()).Unwrap();

    EditorWorkspaceLayout layout;
    const auto sourceGroup = layout.nodes
                                 .AddNode(EditorWorkspacePaneGroup{.tabs = {moving, sourceSibling},
                                                                   .activePane = moving})
                                 .Unwrap();
    const auto viewport = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{}).Unwrap();
    const auto targetGroup =
        layout.nodes.AddNode(EditorWorkspacePaneGroup{.tabs = {target}, .activePane = target})
            .Unwrap();
    const auto rightColumn =
        layout.nodes
            .AddNode(EditorWorkspaceBinarySplit{.axis = EditorWorkspaceSplitAxis::TopBottom,
                                                .first = viewport,
                                                .second = targetGroup,
                                                .ratio = 0.5F})
            .Unwrap();
    layout.primaryRoot =
        layout.nodes
            .AddNode(EditorWorkspaceBinarySplit{.axis = EditorWorkspaceSplitAxis::LeftRight,
                                                .first = sourceGroup,
                                                .second = rightColumn,
                                                .ratio = 0.5F})
            .Unwrap();
    const auto layoutScale =
        duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent150);
    auto geometry = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 700.0F, .height = 700.0F},
        .viewportSizeContract = compactContract,
        .splitterThickness = 4.0F * layoutScale.Value(),
        .uiScale = layoutScale,
        .paneTabHeight = 19.0F * layoutScale.Value(),
    });
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();

    auto plan = ResolveWorkspaceEqualPaneSplit(layout, geometry.Unwrap(), paneRegistry, moving,
                                               targetGroup, SceneDockPlacement::Right);

    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    EXPECT_TRUE(plan.Unwrap().requiresAlignedAncestorReflow);
    EXPECT_FLOAT_EQ(plan.Unwrap().firstChildRatio, 0.5F);
}

TEST(EditorWorkspaceGeometry, CollapsedBottomStripUsesTabRowHeightAndReservesControlGroup) {
    const EditorPaneStableKey bottomPane{"test.geometry.collapsed.bottom"};
    EditorPaneRegistry mutableRegistry;
    RegisterGeometryPane(mutableRegistry, bottomPane,
                         {.ideal = {.width = 640.0F, .height = 260.0F},
                          .usableMinimum = {.width = 400.0F, .height = 160.0F},
                          .emergencyMinimum = {.width = 280.0F, .height = 120.0F}});
    auto frozen = mutableRegistry.Freeze();
    ASSERT_TRUE(frozen.IsOk());
    auto paneRegistry = std::move(frozen).Unwrap();

    EditorWorkspaceLayout layout;
    auto viewport = layout.nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewport.IsOk());
    auto bottom = layout.nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {bottomPane},
        .activePane = bottomPane,
    });
    ASSERT_TRUE(bottom.IsOk());
    auto root = layout.nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::TopBottom,
        .first = viewport.Unwrap(),
        .second = bottom.Unwrap(),
        .ratio = 0.7F,
    });
    ASSERT_TRUE(root.IsOk());
    layout.primaryRoot = root.Unwrap();
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = viewport.Unwrap(),
        .mainWorkAreaRoot = viewport.Unwrap(),
        .bottomStrip = SceneWorkspaceBottomStrip{.root = bottom.Unwrap(),
                                                 .collapsed = true,
                                                 .rememberedHeight = 240.0F},
    };

    auto geometry = SolveWorkspaceGeometry({
        .layout = layout,
        .paneRegistry = paneRegistry,
        .anchors = anchors,
        .toolStation = kHiddenToolStation,
        .workspaceRect = {.x = 0.0F, .y = 0.0F, .width = 1000.0F, .height = 700.0F},
        .viewportSizeContract = {.ideal = {.width = 800.0F, .height = 500.0F},
                                 .usableMinimum = {.width = 320.0F, .height = 240.0F},
                                 .emergencyMinimum = {.width = 240.0F, .height = 160.0F}},
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(),
        .paneTabHeight = 19.0F,
    });
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    ASSERT_TRUE(geometry.Unwrap().scopes.bottomStrip.has_value());
    EXPECT_FLOAT_EQ(geometry.Unwrap().scopes.bottomStrip->height, 19.0F);
    EXPECT_TRUE(geometry.Unwrap().tree.splitters.empty());
    ASSERT_TRUE(geometry.Unwrap().scopes.bottomStripCollapse.has_value());
    ASSERT_TRUE(geometry.Unwrap().scopes.bottomStripSpanGrip.has_value());
    EXPECT_FLOAT_EQ(geometry.Unwrap().scopes.bottomStripCollapse->width, 22.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().scopes.bottomStripSpanGrip->width, 22.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().scopes.bottomStripSpanGrip->x,
                    geometry.Unwrap().scopes.bottomStripCollapse->x - 22.0F);
}

} // namespace
} // namespace duct::editor
