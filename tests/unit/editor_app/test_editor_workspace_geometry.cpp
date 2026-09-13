#include "editor-app/app/workspace/editor_workspace_geometry.h"

#include "editor_workspace_test_fixture.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <limits>

namespace {

using duct::Result;
using namespace duct::editor;
using namespace duct::editor::test;

[[nodiscard]] auto
SolveDefaultGeometry(const ::duct::editor::workspace::AcceptedState& state,
                     const FrozenPaneRegistry& registry,
                     ::duct::editor::workspace::LogicalRect workspaceRect =
                         {
                             .x = 0.0F,
                             .y = 0.0F,
                             .width = 1600.0F,
                             .height = 900.0F,
                         },
                     duct::ui_runtime::LayoutScale uiScale = duct::test::MakeLayoutScale(),
                     ::duct::editor::workspace::SizeTier sizeTier =
                         ::duct::editor::workspace::SizeTier::UsableMinimum)
    -> Result<::duct::editor::workspace::Geometry> {
    return ::duct::editor::workspace::SolveGeometry({
        .layout = state.layout,
        .paneRegistry = registry,
        .anchors = state.anchors,
        .toolStation = state.toolStation,
        .workspaceRect = workspaceRect,
        .viewportSizeContract =
            {
                .ideal = {.width = 960.0F, .height = 640.0F},
                .usableMinimum = {.width = 640.0F, .height = 360.0F},
                .emergencyMinimum = {.width = 480.0F, .height = 270.0F},
            },
        .splitterThickness = 4.0F,
        .uiScale = uiScale,
        .sizeTier = sizeTier,
        .paneTabHeight = 28.0F,
    });
}

[[nodiscard]] auto Center(const ::duct::editor::workspace::LogicalRect& rect)
    -> ::duct::editor::workspace::LogicalPoint {
    return {.x = rect.x + rect.width * 0.5F, .y = rect.y + rect.height * 0.5F};
}

[[nodiscard]] auto BuildWorkspaceWithBothSides() -> ::duct::editor::workspace::AcceptedState {
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRoot =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().hierarchy},
                                                     .activePane = ScenePaneKeys().hierarchy});
    state.anchors.rightSideRoot =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().inspector},
                                                     .activePane = ScenePaneKeys().inspector});
    state.anchors.bottomStrip.root = AddNode(
        state.layout.nodes,
        ::duct::editor::workspace::PaneGroup{
            .tabs = {ScenePaneKeys().assetBrowser, ScenePaneKeys().console, ScenePaneKeys().output},
            .activePane = ScenePaneKeys().assetBrowser});
    state.anchors.leftSideRememberedWidth = 240.0F;
    state.anchors.rightSideRememberedWidth = 280.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    return state;
}

TEST(EditorWorkspaceGeometry, SolvesShellThenEachContainerTreeIndependently) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto solved = SolveDefaultGeometry(state, registry);

    ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
    const auto& geometry = solved.Unwrap();
    ASSERT_TRUE(geometry.scopes.toolStation.has_value());
    ASSERT_TRUE(geometry.scopes.rightSide.has_value());
    ASSERT_TRUE(geometry.scopes.bottomStrip.has_value());
    EXPECT_EQ(geometry.shellSplitters.size(), 2U);
    EXPECT_EQ(geometry.tree.splitters.size(), 1U);
    EXPECT_EQ(geometry.shellSplitters[0].splitter,
              ::duct::editor::workspace::ShellSplitter::RightSide);
    EXPECT_EQ(geometry.shellSplitters[1].splitter,
              ::duct::editor::workspace::ShellSplitter::BottomStrip);
    EXPECT_FLOAT_EQ(geometry.scopes.rightSide->width, state.anchors.rightSideRememberedWidth);
    EXPECT_FLOAT_EQ(geometry.scopes.bottomStrip->height,
                    state.anchors.bottomStrip.rememberedHeight);
    EXPECT_GE(geometry.scopes.bottomStrip->y,
              geometry.scopes.mainWorkArea.y + geometry.scopes.mainWorkArea.height);
}

TEST(EditorWorkspaceGeometry, CollapsedBottomStripUsesTabRowsWithoutInternalSplitters) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto bottom = SplitBottomStripUtilityPane(
        state, ScenePaneKeys().output, ::duct::editor::workspace::SplitAxis::TopBottom);
    state.anchors.bottomStrip.collapsed = true;

    const auto solved = SolveDefaultGeometry(state, registry);

    ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
    ASSERT_TRUE(solved.Unwrap().scopes.bottomStrip.has_value());
    EXPECT_FLOAT_EQ(solved.Unwrap().scopes.bottomStrip->height, 28.0F);
    EXPECT_FALSE(std::ranges::any_of(solved.Unwrap().tree.splitters, [&](const auto& splitter) {
        return splitter.splitNodeId == bottom.root;
    }));
    for (const auto child : {bottom.retainedGroup, bottom.movedGroup}) {
        const auto node = std::ranges::find(solved.Unwrap().tree.nodes, child,
                                            &::duct::editor::workspace::NodeGeometry::nodeId);
        ASSERT_NE(node, solved.Unwrap().tree.nodes.end());
        EXPECT_FLOAT_EQ(node->rect.y, solved.Unwrap().scopes.bottomStrip->y);
        EXPECT_FLOAT_EQ(node->rect.height, 28.0F);
    }
}

TEST(EditorWorkspaceGeometry, LiteralPaneLeafTooNarrowOmitsTargetSet) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    state.anchors.bottomStrip.collapsed = true;
    const auto solved = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
    ASSERT_TRUE(state.anchors.bottomStrip.root.has_value());
    const auto bottomGroup = *state.anchors.bottomStrip.root;
    const std::array approved{
        SceneDockTarget{
            SceneDockPaneTarget{.paneGroup = bottomGroup, .placement = SceneDockPlacement::Tab}},
        SceneDockTarget{
            SceneDockPaneTarget{.paneGroup = bottomGroup, .placement = SceneDockPlacement::Left}},
        SceneDockTarget{
            SceneDockPaneTarget{.paneGroup = bottomGroup, .placement = SceneDockPlacement::Right}},
        SceneDockTarget{
            SceneDockPaneTarget{.paneGroup = bottomGroup, .placement = SceneDockPlacement::Top}},
        SceneDockTarget{
            SceneDockPaneTarget{.paneGroup = bottomGroup, .placement = SceneDockPlacement::Bottom}},
    };

    const auto targets = ::duct::editor::workspace::ResolveDockTargets(solved.Unwrap(), approved);

    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    EXPECT_TRUE(targets.Unwrap().empty());
}

TEST(EditorWorkspaceGeometry, EmergencyMinimumSolvesWhenUsableMinimumCannot) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const ::duct::editor::workspace::LogicalRect constrained{
        .x = 0.0F, .y = 0.0F, .width = 800.0F, .height = 600.0F};

    const auto usable = SolveDefaultGeometry(state, registry, constrained);
    const auto emergency =
        SolveDefaultGeometry(state, registry, constrained, duct::test::MakeLayoutScale(),
                             ::duct::editor::workspace::SizeTier::EmergencyMinimum);

    EXPECT_TRUE(usable.IsErr());
    ASSERT_TRUE(emergency.IsOk()) << emergency.GetError().Message();
    EXPECT_EQ(emergency.Unwrap().sizeTier, ::duct::editor::workspace::SizeTier::EmergencyMinimum);
    EXPECT_GE(emergency.Unwrap().scopes.viewport.width, 480.0F);
    EXPECT_GE(emergency.Unwrap().scopes.viewport.height, 270.0F);
}

TEST(EditorWorkspaceGeometry, CandidateReportsCapacityWithoutMaskingSolverFaults) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const ::duct::editor::workspace::LogicalRect constrained{
        .x = 0.0F, .y = 0.0F, .width = 800.0F, .height = 600.0F};

    const auto candidate = ::duct::editor::workspace::SolveCandidateGeometry({
        .layout = state.layout,
        .paneRegistry = registry,
        .anchors = state.anchors,
        .toolStation = state.toolStation,
        .workspaceRect = constrained,
        .viewportSizeContract =
            {
                .ideal = {.width = 960.0F, .height = 640.0F},
                .usableMinimum = {.width = 640.0F, .height = 360.0F},
                .emergencyMinimum = {.width = 480.0F, .height = 270.0F},
            },
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeLayoutScale(),
        .sizeTier = ::duct::editor::workspace::SizeTier::UsableMinimum,
        .paneTabHeight = 28.0F,
    });
    const auto invalid = ::duct::editor::workspace::SolveCandidateGeometry({
        .layout = state.layout,
        .paneRegistry = registry,
        .anchors = state.anchors,
        .toolStation = state.toolStation,
        .workspaceRect = {},
        .viewportSizeContract =
            {
                .ideal = {.width = 960.0F, .height = 640.0F},
                .usableMinimum = {.width = 640.0F, .height = 360.0F},
                .emergencyMinimum = {.width = 480.0F, .height = 270.0F},
            },
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeLayoutScale(),
        .sizeTier = ::duct::editor::workspace::SizeTier::UsableMinimum,
        .paneTabHeight = 28.0F,
    });

    ASSERT_TRUE(candidate.IsOk()) << candidate.GetError().Message();
    EXPECT_TRUE(std::holds_alternative<::duct::editor::workspace::CandidateUnavailable>(
        candidate.Unwrap()));
    EXPECT_TRUE(invalid.IsErr());
}

TEST(EditorWorkspaceGeometry, ToolStationIsAlwaysTheFarLeftColumn) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    state.anchors.leftSideRoot = state.anchors.rightSideRoot;
    state.anchors.rightSideRoot.reset();

    const auto solved = SolveDefaultGeometry(state, registry);

    ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
    const auto& geometry = solved.Unwrap();
    ASSERT_TRUE(geometry.scopes.toolStation.has_value());
    ASSERT_TRUE(geometry.scopes.leftSide.has_value());
    ASSERT_TRUE(geometry.scopes.bottomStrip.has_value());
    EXPECT_FLOAT_EQ(geometry.scopes.toolStation->x, geometry.scopes.workspace.x);
    EXPECT_FLOAT_EQ(geometry.scopes.leftSide->x,
                    geometry.scopes.toolStation->x + geometry.scopes.toolStation->width);
    EXPECT_FLOAT_EQ(geometry.scopes.mainWorkArea.x,
                    geometry.scopes.leftSide->x + geometry.scopes.leftSide->width + 4.0F);
    EXPECT_FLOAT_EQ(geometry.scopes.bottomStrip->x, geometry.scopes.workspace.x);
    EXPECT_FLOAT_EQ(geometry.scopes.toolStation->height, geometry.scopes.mainWorkArea.height);
}

TEST(EditorWorkspaceGeometry, ExpandingToolStationPreservesSideWidthsAndRightEdge) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildWorkspaceWithBothSides();
    const auto compact = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(compact.IsOk()) << compact.GetError().Message();

    state.toolStation.contextDeckExpanded = true;
    const auto expanded = SolveDefaultGeometry(state, registry);

    ASSERT_TRUE(expanded.IsOk()) << expanded.GetError().Message();
    ASSERT_TRUE(compact.Unwrap().scopes.toolStation.has_value());
    ASSERT_TRUE(expanded.Unwrap().scopes.toolStation.has_value());
    ASSERT_TRUE(compact.Unwrap().scopes.rightSide.has_value());
    ASSERT_TRUE(expanded.Unwrap().scopes.rightSide.has_value());
    ASSERT_TRUE(compact.Unwrap().scopes.leftSide.has_value());
    ASSERT_TRUE(expanded.Unwrap().scopes.leftSide.has_value());
    EXPECT_GT(expanded.Unwrap().scopes.toolStation->width,
              compact.Unwrap().scopes.toolStation->width);
    EXPECT_FLOAT_EQ(expanded.Unwrap().scopes.rightSide->x, compact.Unwrap().scopes.rightSide->x);
    EXPECT_FLOAT_EQ(expanded.Unwrap().scopes.rightSide->width,
                    compact.Unwrap().scopes.rightSide->width);
    EXPECT_FLOAT_EQ(expanded.Unwrap().scopes.leftSide->width,
                    compact.Unwrap().scopes.leftSide->width);
    EXPECT_FLOAT_EQ(
        expanded.Unwrap().scopes.mainWorkArea.x + expanded.Unwrap().scopes.mainWorkArea.width,
        compact.Unwrap().scopes.mainWorkArea.x + compact.Unwrap().scopes.mainWorkArea.width);
    EXPECT_LT(expanded.Unwrap().scopes.mainWorkArea.width,
              compact.Unwrap().scopes.mainWorkArea.width);
}

TEST(EditorWorkspaceGeometry, HidingToolStationReturnsItsWidthToMain) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto visible = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();

    state.toolStation.visible = false;
    const auto hidden = SolveDefaultGeometry(state, registry);

    ASSERT_TRUE(hidden.IsOk()) << hidden.GetError().Message();
    ASSERT_TRUE(visible.Unwrap().scopes.toolStation.has_value());
    EXPECT_FALSE(hidden.Unwrap().scopes.toolStation.has_value());
    ASSERT_TRUE(visible.Unwrap().scopes.rightSide.has_value());
    ASSERT_TRUE(hidden.Unwrap().scopes.rightSide.has_value());
    EXPECT_FLOAT_EQ(hidden.Unwrap().scopes.rightSide->x, visible.Unwrap().scopes.rightSide->x);
    EXPECT_FLOAT_EQ(hidden.Unwrap().scopes.mainWorkArea.x, hidden.Unwrap().scopes.workspace.x);
    EXPECT_GT(hidden.Unwrap().scopes.mainWorkArea.width,
              visible.Unwrap().scopes.mainWorkArea.width);
}

TEST(EditorWorkspaceGeometry, BottomCoverageUsesFourStableOuterRanges) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildWorkspaceWithBothSides();
    const std::array coverages{
        BottomStripCoverage::Main,
        BottomStripCoverage::LeftAndMain,
        BottomStripCoverage::MainAndRight,
        BottomStripCoverage::Full,
    };

    for (const auto coverage : coverages) {
        state.anchors.bottomStrip.coverage = coverage;
        const auto solved = SolveDefaultGeometry(state, registry);

        ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
        const auto& scopes = solved.Unwrap().scopes;
        ASSERT_TRUE(scopes.toolStation.has_value());
        ASSERT_TRUE(scopes.leftSide.has_value());
        ASSERT_TRUE(scopes.rightSide.has_value());
        ASSERT_TRUE(scopes.bottomStrip.has_value());
        const bool includesLeft = coverage == BottomStripCoverage::LeftAndMain ||
                                  coverage == BottomStripCoverage::Full;
        const float expectedLeft = includesLeft ? scopes.workspace.x : scopes.mainWorkArea.x;
        const float expectedRight = coverage == BottomStripCoverage::Main ||
                                            coverage == BottomStripCoverage::LeftAndMain
                                        ? scopes.mainWorkArea.x + scopes.mainWorkArea.width
                                        : scopes.rightSide->x + scopes.rightSide->width;
        EXPECT_FLOAT_EQ(scopes.bottomStrip->x, expectedLeft);
        EXPECT_FLOAT_EQ(scopes.bottomStrip->width, expectedRight - expectedLeft);
        if (includesLeft) {
            EXPECT_FLOAT_EQ(scopes.toolStation->height, scopes.mainWorkArea.height);
        } else {
            EXPECT_FLOAT_EQ(scopes.toolStation->height, scopes.workspace.height);
        }
    }
}

TEST(EditorWorkspaceGeometry, ShellResizeProducesPersistentExtentNotInternalSplitRatio) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto solved = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(solved.IsOk());
    const auto& geometry = solved.Unwrap();

    const auto rightWidth = ::duct::editor::workspace::ResolveShellExtent(
        {.geometry = geometry,
         .splitter = ::duct::editor::workspace::ShellSplitter::RightSide,
         .pointer = {.x = 1200.0F, .y = 100.0F}});
    const auto bottomHeight = ::duct::editor::workspace::ResolveShellExtent(
        {.geometry = geometry,
         .splitter = ::duct::editor::workspace::ShellSplitter::BottomStrip,
         .pointer = {.x = 600.0F, .y = 650.0F}});

    ASSERT_TRUE(rightWidth.IsOk());
    ASSERT_TRUE(bottomHeight.IsOk());
    EXPECT_FLOAT_EQ(rightWidth.Unwrap(), 400.0F);
    EXPECT_FLOAT_EQ(bottomHeight.Unwrap(), 250.0F);
}

TEST(EditorWorkspaceGeometry, SideEdgePlansStartNeutralAndKeepBottomMinimumAware) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto solved = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
    ASSERT_TRUE(state.anchors.bottomStrip.root.has_value());
    const auto source = *state.anchors.bottomStrip.root;
    const auto viewport = std::ranges::find(solved.Unwrap().tree.nodes, state.anchors.viewportLeaf,
                                            &::duct::editor::workspace::NodeGeometry::nodeId);
    ASSERT_NE(viewport, solved.Unwrap().tree.nodes.end());
    const float verticalAvailable = viewport->rect.height - solved.Unwrap().splitterThickness;

    const auto left = ::duct::editor::workspace::ResolveEdgeSplit({
        .paneRegistry = registry,
        .anchors = state.anchors,
        .geometry = solved.Unwrap(),
        .sourceGroup = source,
        .movingPane = ScenePaneKeys().assetBrowser,
        .target = {.scope = SceneDockScope::Local, .edge = SceneDockEdge::Left},
    });
    const auto right = ::duct::editor::workspace::ResolveEdgeSplit({
        .paneRegistry = registry,
        .anchors = state.anchors,
        .geometry = solved.Unwrap(),
        .sourceGroup = source,
        .movingPane = ScenePaneKeys().assetBrowser,
        .target = {.scope = SceneDockScope::Local, .edge = SceneDockEdge::Right},
    });
    const auto bottom = ::duct::editor::workspace::ResolveEdgeSplit({
        .paneRegistry = registry,
        .anchors = state.anchors,
        .geometry = solved.Unwrap(),
        .sourceGroup = source,
        .movingPane = ScenePaneKeys().assetBrowser,
        .target = {.scope = SceneDockScope::Local, .edge = SceneDockEdge::Bottom},
    });

    ASSERT_TRUE(left.IsOk()) << left.GetError().Message();
    ASSERT_TRUE(right.IsOk()) << right.GetError().Message();
    ASSERT_TRUE(bottom.IsOk()) << bottom.GetError().Message();
    ASSERT_TRUE(std::holds_alternative<::duct::editor::workspace::SplitPlan>(left.Unwrap()));
    ASSERT_TRUE(std::holds_alternative<::duct::editor::workspace::SplitPlan>(right.Unwrap()));
    ASSERT_TRUE(std::holds_alternative<::duct::editor::workspace::SplitPlan>(bottom.Unwrap()));
    EXPECT_FLOAT_EQ(std::get<::duct::editor::workspace::SplitPlan>(left.Unwrap()).firstChildRatio,
                    0.5F);
    EXPECT_FLOAT_EQ(std::get<::duct::editor::workspace::SplitPlan>(right.Unwrap()).firstChildRatio,
                    0.5F);
    EXPECT_FLOAT_EQ(
        std::get<::duct::editor::workspace::SplitPlan>(bottom.Unwrap()).firstChildRatio *
            verticalAvailable,
        360.0F);
}

TEST(EditorWorkspaceGeometry, NarrowLocalSidePlanDefersFeasibilityToCandidateGeometry) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto solved = SolveDefaultGeometry(
        state, registry, {.x = 0.0F, .y = 0.0F, .width = 1200.0F, .height = 900.0F});
    ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
    ASSERT_TRUE(state.anchors.bottomStrip.root.has_value());

    const auto plan = ::duct::editor::workspace::ResolveEdgeSplit({
        .paneRegistry = registry,
        .anchors = state.anchors,
        .geometry = solved.Unwrap(),
        .sourceGroup = *state.anchors.bottomStrip.root,
        .movingPane = ScenePaneKeys().assetBrowser,
        .target = {.scope = SceneDockScope::Local, .edge = SceneDockEdge::Left},
    });

    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    ASSERT_TRUE(std::holds_alternative<::duct::editor::workspace::SplitPlan>(plan.Unwrap()));
    EXPECT_FLOAT_EQ(std::get<::duct::editor::workspace::SplitPlan>(plan.Unwrap()).firstChildRatio,
                    0.5F);
}

TEST(EditorWorkspaceGeometry, ExistingOuterSideSplitRemainsEqualInsideTheSideColumn) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    state.anchors.rightSideRememberedWidth = 520.0F;
    const auto solved = SolveDefaultGeometry(
        state, registry, {.x = 0.0F, .y = 0.0F, .width = 2200.0F, .height = 1200.0F});
    ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
    ASSERT_TRUE(state.anchors.bottomStrip.root.has_value());

    const auto plan = ::duct::editor::workspace::ResolveEdgeSplit({
        .paneRegistry = registry,
        .anchors = state.anchors,
        .geometry = solved.Unwrap(),
        .sourceGroup = *state.anchors.bottomStrip.root,
        .movingPane = ScenePaneKeys().assetBrowser,
        .target = {.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Right},
    });

    ASSERT_TRUE(plan.IsOk()) << plan.GetError().Message();
    ASSERT_TRUE(std::holds_alternative<::duct::editor::workspace::SplitPlan>(plan.Unwrap()));
    EXPECT_FLOAT_EQ(std::get<::duct::editor::workspace::SplitPlan>(plan.Unwrap()).firstChildRatio,
                    0.5F);
    ASSERT_TRUE(solved.Unwrap().scopes.rightSide.has_value());
    EXPECT_FLOAT_EQ(solved.Unwrap().scopes.rightSide->width,
                    state.anchors.rightSideRememberedWidth);
}

TEST(EditorWorkspaceGeometry, SideWidthUsesUiScaleOnceAndPreservesTheRememberedExtent) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    state.anchors.leftSideRememberedWidth = 600.0F;
    for (const auto userScale :
         {duct::ui_runtime::UserScale::Percent100, duct::ui_runtime::UserScale::Percent125,
          duct::ui_runtime::UserScale::Percent150}) {
        const auto scale = duct::test::MakeLayoutScale(userScale);
        const auto solved = SolveDefaultGeometry(
            state, registry, {.x = 0.0F, .y = 0.0F, .width = 3000.0F, .height = 1400.0F}, scale);
        ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
        const auto width = ::duct::editor::workspace::ResolveSideWidth(
            state.anchors, solved.Unwrap(), SceneDockEdge::Left);
        ASSERT_TRUE(width.IsOk()) << width.GetError().Message();
        EXPECT_FLOAT_EQ(width.Unwrap(), 600.0F * scale.Value());
    }
}

TEST(EditorWorkspaceGeometry, ViewportHostUsesStableLocalAndOuterTargets) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto solved = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(solved.IsOk());
    const std::array approved{
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Left}},
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Left}},
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Right}},
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Right}},
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Bottom}},
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Bottom}},
    };

    const auto targets = ::duct::editor::workspace::ResolveDockTargets(solved.Unwrap(), approved);

    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), approved.size());
    const auto scopeCenter = Center(solved.Unwrap().scopes.viewportDockHost);
    const std::array expectedCenters{
        ::duct::editor::workspace::LogicalPoint{.x = scopeCenter.x - 44.0F, .y = scopeCenter.y},
        ::duct::editor::workspace::LogicalPoint{.x = scopeCenter.x - 88.0F, .y = scopeCenter.y},
        ::duct::editor::workspace::LogicalPoint{.x = scopeCenter.x + 44.0F, .y = scopeCenter.y},
        ::duct::editor::workspace::LogicalPoint{.x = scopeCenter.x + 88.0F, .y = scopeCenter.y},
        ::duct::editor::workspace::LogicalPoint{.x = scopeCenter.x, .y = scopeCenter.y + 44.0F},
        ::duct::editor::workspace::LogicalPoint{.x = scopeCenter.x, .y = scopeCenter.y + 88.0F},
    };
    for (std::size_t index = 0; index < targets.Unwrap().size(); ++index) {
        const auto center = Center(targets.Unwrap()[index].visibleRect);
        EXPECT_FLOAT_EQ(center.x, expectedCenters[index].x);
        EXPECT_FLOAT_EQ(center.y, expectedCenters[index].y);
    }
    for (const auto& target : targets.Unwrap()) {
        const auto* edge = std::get_if<SceneDockEdgeTarget>(&target.target);
        ASSERT_NE(edge, nullptr);
        const float expectedVisibleSize = edge->scope == SceneDockScope::Outer ? 32.0F : 24.0F;
        EXPECT_FLOAT_EQ(target.visibleRect.width, expectedVisibleSize);
        EXPECT_FLOAT_EQ(target.visibleRect.height, expectedVisibleSize);
        EXPECT_FLOAT_EQ(target.hitRect.width, 40.0F);
        EXPECT_FLOAT_EQ(target.hitRect.height, 40.0F);
    }
}

TEST(EditorWorkspaceGeometry, NarrowViewportOmitsTheWholeTargetSet) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    auto solved = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(solved.IsOk());
    solved.Unwrap().scopes.viewportDockHost.width = 215.0F;
    const std::array approved{
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Left}},
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Left}},
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Right}},
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Right}},
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Bottom}},
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Bottom}},
    };

    const auto targets = ::duct::editor::workspace::ResolveDockTargets(solved.Unwrap(), approved);

    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    EXPECT_TRUE(targets.Unwrap().empty());
}

TEST(EditorWorkspaceGeometry, DockTargetDimensionsScaleAt125And150Percent) {
    struct ScaleExpectation {
        duct::ui_runtime::UserScale userScale;
        float localVisibleSize;
        float outerVisibleSize;
        float hitExtent;
    };
    const std::array expectations{
        ScaleExpectation{.userScale = duct::ui_runtime::UserScale::Percent125,
                         .localVisibleSize = 30.0F,
                         .outerVisibleSize = 40.0F,
                         .hitExtent = 50.0F},
        ScaleExpectation{.userScale = duct::ui_runtime::UserScale::Percent150,
                         .localVisibleSize = 36.0F,
                         .outerVisibleSize = 48.0F,
                         .hitExtent = 60.0F},
    };
    const std::array approved{
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Left}},
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = SceneDockEdge::Left}},
    };

    for (const auto& expectation : expectations) {
        const auto scale = duct::test::MakeLayoutScale(expectation.userScale);
        SCOPED_TRACE(scale.Value());
        auto registry = MakeScenePaneRegistry();
        const auto state = BuildDefaultWorkspace(registry);
        const auto solved = SolveDefaultGeometry(
            state, registry, {.x = 0.0F, .y = 0.0F, .width = 2400.0F, .height = 1400.0F}, scale);
        ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();

        const auto targets =
            ::duct::editor::workspace::ResolveDockTargets(solved.Unwrap(), approved);

        ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
        ASSERT_EQ(targets.Unwrap().size(), approved.size());
        EXPECT_FLOAT_EQ(targets.Unwrap()[0].visibleRect.width, expectation.localVisibleSize);
        EXPECT_FLOAT_EQ(targets.Unwrap()[0].visibleRect.height, expectation.localVisibleSize);
        EXPECT_FLOAT_EQ(targets.Unwrap()[1].visibleRect.width, expectation.outerVisibleSize);
        EXPECT_FLOAT_EQ(targets.Unwrap()[1].visibleRect.height, expectation.outerVisibleSize);
        EXPECT_FLOAT_EQ(targets.Unwrap()[0].hitRect.width, expectation.hitExtent);
        EXPECT_FLOAT_EQ(targets.Unwrap()[0].hitRect.height, expectation.hitExtent);
        EXPECT_FLOAT_EQ(targets.Unwrap()[1].hitRect.width, expectation.hitExtent);
        EXPECT_FLOAT_EQ(targets.Unwrap()[1].hitRect.height, expectation.hitExtent);

        const auto coverageTargets = ::duct::editor::workspace::ResolveBottomStripCoverageTargets(
            solved.Unwrap(), kBottomStripCoverages);
        ASSERT_TRUE(coverageTargets.IsOk()) << coverageTargets.GetError().Message();
        ASSERT_EQ(coverageTargets.Unwrap().size(), kBottomStripCoverages.size());
        for (const auto& target : coverageTargets.Unwrap()) {
            EXPECT_FLOAT_EQ(target.visibleRect.width, expectation.outerVisibleSize);
            EXPECT_FLOAT_EQ(target.visibleRect.height, expectation.outerVisibleSize);
            EXPECT_FLOAT_EQ(target.hitRect.width, expectation.hitExtent);
            EXPECT_FLOAT_EQ(target.hitRect.height, expectation.hitExtent);
        }
    }
}

TEST(EditorWorkspaceGeometry, PaneLeafTargetsUseLiteralLeafCross) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto solved = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(solved.IsOk());
    ASSERT_TRUE(state.anchors.rightSideRoot.has_value());
    const auto* right = FindSplit(state.layout, *state.anchors.rightSideRoot);
    ASSERT_NE(right, nullptr);
    const std::array placements{SceneDockPlacement::Tab, SceneDockPlacement::Left,
                                SceneDockPlacement::Right, SceneDockPlacement::Top,
                                SceneDockPlacement::Bottom};
    std::array<SceneDockTarget, 5> approved;
    for (std::size_t index = 0; index < placements.size(); ++index) {
        approved[index] =
            SceneDockPaneTarget{.paneGroup = right->first, .placement = placements[index]};
    }

    const auto targets = ::duct::editor::workspace::ResolveDockTargets(solved.Unwrap(), approved);

    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), 5U);
    const auto center = Center(targets.Unwrap()[0].visibleRect);
    EXPECT_FLOAT_EQ(Center(targets.Unwrap()[1].visibleRect).x, center.x - 44.0F);
    EXPECT_FLOAT_EQ(Center(targets.Unwrap()[2].visibleRect).x, center.x + 44.0F);
    EXPECT_FLOAT_EQ(Center(targets.Unwrap()[3].visibleRect).y, center.y - 44.0F);
    EXPECT_FLOAT_EQ(Center(targets.Unwrap()[4].visibleRect).y, center.y + 44.0F);
    for (const auto& target : targets.Unwrap()) {
        EXPECT_FLOAT_EQ(target.visibleRect.width, 24.0F);
        EXPECT_FLOAT_EQ(target.visibleRect.height, 24.0F);
        EXPECT_FLOAT_EQ(target.hitRect.width, 40.0F);
        EXPECT_FLOAT_EQ(target.hitRect.height, 40.0F);
    }
}

TEST(EditorWorkspaceGeometry, OverlappingDockTargetSlotsSuppressTheWholeSet) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto solved = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(solved.IsOk());
    const std::array approved{
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Left}},
        SceneDockTarget{
            SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = SceneDockEdge::Left}},
    };

    const auto targets = ::duct::editor::workspace::ResolveDockTargets(solved.Unwrap(), approved);

    ASSERT_TRUE(targets.IsOk());
    EXPECT_TRUE(targets.Unwrap().empty());
}

TEST(EditorWorkspaceGeometry, RejectsUnknownHostTargetIdentity) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto solved = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(solved.IsOk());
    const std::array invalid{
        SceneDockTarget{SceneDockEdgeTarget{.scope = static_cast<SceneDockScope>(255),
                                            .edge = SceneDockEdge::Left}},
        SceneDockTarget{SceneDockEdgeTarget{.scope = SceneDockScope::Local,
                                            .edge = static_cast<SceneDockEdge>(255)}},
    };

    for (const auto& target : invalid) {
        const std::array one{target};
        EXPECT_TRUE(::duct::editor::workspace::ResolveDockTargets(solved.Unwrap(), one).IsErr());
    }
}

TEST(EditorWorkspaceGeometry, RejectsUnknownPublicGeometryIdentities) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto solved = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(solved.IsOk());
    const auto& geometry = solved.Unwrap();

    EXPECT_TRUE(::duct::editor::workspace::ResolveShellExtent(
                    {.geometry = geometry,
                     .splitter = static_cast<::duct::editor::workspace::ShellSplitter>(255),
                     .pointer = {.x = 600.0F, .y = 450.0F}})
                    .IsErr());
    EXPECT_TRUE(::duct::editor::workspace::ResolveSplitRatio(
                    {.layout = state.layout,
                     .geometry = geometry,
                     .splitNode = *state.anchors.rightSideRoot,
                     .pointer = {.x = 1400.0F, .y = 450.0F},
                     .sizeTier = static_cast<::duct::editor::workspace::SizeTier>(255)})
                    .IsErr());
    const std::array invalidCoverages{static_cast<BottomStripCoverage>(255)};
    EXPECT_TRUE(
        ::duct::editor::workspace::ResolveBottomStripCoverageTargets(geometry, invalidCoverages)
            .IsErr());
}

TEST(EditorWorkspaceGeometry, CoverageTargetsPreserveRequestedSlotsWithoutReordering) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto solved = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(solved.IsOk());
    const std::array coverages{
        BottomStripCoverage::Full,
        BottomStripCoverage::Main,
        BottomStripCoverage::Full,
        BottomStripCoverage::MainAndRight,
    };

    const auto targets =
        ::duct::editor::workspace::ResolveBottomStripCoverageTargets(solved.Unwrap(), coverages);

    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    ASSERT_EQ(targets.Unwrap().size(), coverages.size());
    const auto& workspace = solved.Unwrap().scopes.workspace;
    for (std::size_t index = 0; index < coverages.size(); ++index) {
        const auto& target = targets.Unwrap()[index];
        EXPECT_EQ(target.coverage, coverages[index]);
        EXPECT_FLOAT_EQ(target.visibleRect.width, 32.0F);
        EXPECT_FLOAT_EQ(target.visibleRect.height, 32.0F);
        EXPECT_FLOAT_EQ(target.hitRect.width, 40.0F);
        EXPECT_FLOAT_EQ(target.hitRect.height, 40.0F);
        EXPECT_GE(target.hitRect.x, workspace.x);
        EXPECT_GE(target.hitRect.y, workspace.y);
        EXPECT_LE(target.hitRect.x + target.hitRect.width, workspace.x + workspace.width);
        EXPECT_LE(target.hitRect.y + target.hitRect.height, workspace.y + workspace.height);
        if (index != 0U) {
            EXPECT_FLOAT_EQ(Center(target.visibleRect).x,
                            Center(targets.Unwrap()[index - 1U].visibleRect).x + 44.0F);
        }
    }
}

TEST(EditorWorkspaceGeometry, EmptyBottomStripCoveragePolicyProducesNoTargets) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto solved = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(solved.IsOk());

    const auto targets =
        ::duct::editor::workspace::ResolveBottomStripCoverageTargets(solved.Unwrap(), {});

    ASSERT_TRUE(targets.IsOk());
    EXPECT_TRUE(targets.Unwrap().empty());
}

TEST(EditorWorkspaceGeometry, CoverageSlotsRemainSelectableWithoutSideRoots) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    auto solved = SolveDefaultGeometry(state, registry);
    ASSERT_TRUE(solved.IsOk());
    solved.Unwrap().scopes.toolStation.reset();
    solved.Unwrap().scopes.rightSide.reset();

    const auto targets = ::duct::editor::workspace::ResolveBottomStripCoverageTargets(
        solved.Unwrap(), kBottomStripCoverages);

    ASSERT_TRUE(targets.IsOk());
    ASSERT_EQ(targets.Unwrap().size(), kBottomStripCoverages.size());
    for (const auto& target : targets.Unwrap()) {
        EXPECT_TRUE(target.enabled);
    }
}

TEST(EditorWorkspaceGeometry, ExtremeNarrowWorkspaceRejectsWholeSolve) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);

    const auto solved = SolveDefaultGeometry(
        state, registry, {.x = 0.0F, .y = 0.0F, .width = 60.0F, .height = 900.0F});

    EXPECT_TRUE(solved.IsErr());
}

TEST(EditorWorkspaceGeometry, VeryTallWorkspaceSolvesWithBottomStripAtTheBottom) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const ::duct::editor::workspace::LogicalRect tall{
        .x = 0.0F, .y = 0.0F, .width = 1600.0F, .height = 20000.0F};

    const auto solved = SolveDefaultGeometry(state, registry, tall);

    ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
    const auto& geometry = solved.Unwrap();
    ASSERT_TRUE(geometry.scopes.toolStation.has_value());
    ASSERT_TRUE(geometry.scopes.rightSide.has_value());
    ASSERT_TRUE(geometry.scopes.bottomStrip.has_value());
    EXPECT_FLOAT_EQ(geometry.scopes.bottomStrip->y + geometry.scopes.bottomStrip->height,
                    tall.y + tall.height);
    EXPECT_GE(geometry.scopes.bottomStrip->y,
              geometry.scopes.mainWorkArea.y + geometry.scopes.mainWorkArea.height);
    EXPECT_FLOAT_EQ(geometry.scopes.toolStation->height, geometry.scopes.mainWorkArea.height);
    EXPECT_FLOAT_EQ(geometry.scopes.rightSide->height, tall.height);
}

TEST(EditorWorkspaceGeometry, RejectsNonFiniteWorkspaceRect) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);

    const auto nan = SolveDefaultGeometry(
        state, registry,
        {.x = std::numeric_limits<float>::quiet_NaN(),
         .y = 0.0F,
         .width = 1600.0F,
         .height = 900.0F});
    const auto infinite = SolveDefaultGeometry(
        state, registry,
        {.x = 0.0F,
         .y = 0.0F,
         .width = std::numeric_limits<float>::infinity(),
         .height = 900.0F});

    EXPECT_TRUE(nan.IsErr());
    EXPECT_TRUE(infinite.IsErr());
}

TEST(EditorWorkspaceGeometry, FloatingRootNegativePlacementKeepsItsLogicalRect) {
    const auto plugin = PaneKey("test.plugin.floating");
    auto registry = MakePaneRegistry({
        {.key = "test.scene.hierarchy", .category = PaneCategory::Panel},
        {.key = "test.scene.inspector", .category = PaneCategory::Panel},
        {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
        {.key = "test.scene.console", .category = PaneCategory::Utility},
        {.key = "test.scene.output", .category = PaneCategory::Utility},
        {.key = plugin.value, .category = PaneCategory::Panel},
    });
    auto state = BuildDefaultWorkspace(registry);
    const auto floating =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {plugin}, .activePane = plugin});
    const ::duct::editor::workspace::LogicalRect placement{
        .x = -480.0F, .y = -120.0F, .width = 420.0F, .height = 300.0F};
    state.layout.floatingRoots.push_back({
        .windowId = ::duct::editor::workspace::FloatingWindowId{71},
        .root = floating,
        .logicalRect = placement,
    });

    const auto solved = SolveDefaultGeometry(state, registry);

    ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
    const auto node = std::ranges::find(solved.Unwrap().tree.nodes, floating,
                                        &::duct::editor::workspace::NodeGeometry::nodeId);
    ASSERT_NE(node, solved.Unwrap().tree.nodes.end());
    EXPECT_FLOAT_EQ(node->rect.x, placement.x);
    EXPECT_FLOAT_EQ(node->rect.y, placement.y);
    EXPECT_FLOAT_EQ(node->rect.width, placement.width);
    EXPECT_FLOAT_EQ(node->rect.height, placement.height);
}

} // namespace
