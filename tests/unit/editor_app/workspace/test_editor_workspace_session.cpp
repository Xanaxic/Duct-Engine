#include "editor_workspace_session_fixture.h"

#include "editor-app/app/workspace/editor_workspace_session.h"

#include "editor-app/app/workspace/editor_workspace_layout_ops.h"
#include "editor_workspace_test_fixture.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <limits>

namespace duct::editor::workspace_session_test {

TEST(EditorWorkspaceSession, RepeatedLocalSideResizeUsesStableGeometry) {
    constexpr ::duct::editor::workspace::LogicalRect kWorkspace{
        .x = 0.0F,
        .y = 0.0F,
        .width = 1690.0F,
        .height = 900.0F,
    };
    auto registry = MakeProductSizedRegistry();
    auto state = BuildConcurrentRightWorkspace();
    const auto localSplit = state.anchors.mainWorkAreaRoot;
    auto geometry = SolveGeometry(state, registry, kWorkspace);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto pointer = Center(SplitterRect(geometry.Unwrap(), localSplit));
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();

    ASSERT_TRUE(
        session
            .PressResize(
                {.target = ::duct::editor::workspace::TreeSplitterTarget{.splitNode = localSplit},
                 .pointer = pointer,
                 .baseRevision = 0,
                 .geometryGeneration = 1},
                geometry.Unwrap())
            .IsOk());
    ASSERT_TRUE(
        session.MoveResize({.pointer = pointer, .acceptedRevision = 0, .geometryGeneration = 1})
            .IsOk());
    geometry = SolveGeometry(session.AcceptedState(), registry, kWorkspace);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto afterFirst = SplitterRect(geometry.Unwrap(), localSplit);

    ASSERT_TRUE(
        session.MoveResize({.pointer = pointer, .acceptedRevision = 1, .geometryGeneration = 2})
            .IsOk());
    geometry = SolveGeometry(session.AcceptedState(), registry, kWorkspace);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto afterSecond = SplitterRect(geometry.Unwrap(), localSplit);
    EXPECT_FLOAT_EQ(afterFirst.x, afterSecond.x);
    EXPECT_FLOAT_EQ(afterFirst.width, afterSecond.width);
    session.ReleaseResize({.acceptedRevision = 2});
}

TEST(EditorWorkspaceSession, MatchingPaneTargetMovesBetweenContainers) {
    const auto localPane = PaneKey("test.scene.local");
    auto registry = MakePaneRegistry({
        {.key = "test.scene.hierarchy", .category = PaneCategory::Panel},
        {.key = "test.scene.inspector", .category = PaneCategory::Panel},
        {.key = "test.scene.local", .category = PaneCategory::Panel},
        {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
        {.key = "test.scene.console", .category = PaneCategory::Utility},
        {.key = "test.scene.output", .category = PaneCategory::Utility},
    });
    auto state = BuildDefaultWorkspace(registry);
    const auto localGroup =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {localPane}, .activePane = localPane});
    state.anchors.mainWorkAreaRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = localGroup,
                                        .second = state.anchors.viewportLeaf,
                                        .ratio = 0.25F});
    const auto destination = FindPaneGroupContaining(state.layout, ScenePaneKeys().inspector);
    ASSERT_TRUE(destination.has_value());
    ASSERT_TRUE(state.anchors.bottomStrip.root.has_value());
    const auto originalBottomCoverage = state.anchors.bottomStrip.coverage;
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = localPane,
                                   .sourcePaneGroup = localGroup,
                                   .pointer = {.x = 0.0F, .y = 0.0F},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = PaneTargetPoint(geometry.Unwrap(), *destination,
                                                             SceneDockPlacement::Tab),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());

    const auto& accepted = session.AcceptedState();
    const auto mergedGroup = FindPaneGroupContaining(accepted.layout, localPane);
    ASSERT_TRUE(mergedGroup.has_value());
    ASSERT_TRUE(accepted.anchors.rightSideRoot.has_value());
    EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                    accepted.layout, *accepted.anchors.rightSideRoot, *mergedGroup)
                    .Unwrap());
    EXPECT_FALSE(::duct::editor::workspace::SubtreeContainsNode(
                     accepted.layout, accepted.anchors.mainWorkAreaRoot, *mergedGroup)
                     .Unwrap());
    EXPECT_EQ(accepted.anchors.mainWorkAreaRoot, accepted.anchors.viewportLeaf);
    ASSERT_TRUE(accepted.anchors.bottomStrip.root.has_value());
    EXPECT_EQ(accepted.anchors.bottomStrip.coverage, originalBottomCoverage);
}

TEST(EditorWorkspaceSession, OccupiedLocalBottomDisablesTargetAndReleaseIsNoOp) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto hierarchyGroup = FindPaneGroupContaining(state.layout, ScenePaneKeys().hierarchy);
    ASSERT_TRUE(hierarchyGroup.has_value());
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().hierarchy,
                                   .sourcePaneGroup = *hierarchyGroup,
                                   .pointer = {.x = 0.0F, .y = 0.0F},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab(
                        {.pointer = LocalTargetPoint(geometry.Unwrap(), SceneDockPlacement::Bottom),
                         .acceptedRevision = 0},
                        &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());
    ASSERT_EQ(session.Revision(), 1U);

    const auto occupiedGeometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(occupiedGeometry.IsOk()) << occupiedGeometry.GetError().Message();
    const auto inspectorGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().inspector);
    ASSERT_TRUE(inspectorGroup.has_value());
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().inspector,
                                   .sourcePaneGroup = *inspectorGroup,
                                   .pointer = {.x = 0.0F, .y = 0.0F},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 1})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = LocalTargetPoint(occupiedGeometry.Unwrap(),
                                                              SceneDockPlacement::Bottom),
                                  .acceptedRevision = 1},
                                 &occupiedGeometry.Unwrap())
                    .IsOk());

    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    const auto localBottom = std::ranges::find_if(feedback->dockTargets, [](const auto& target) {
        const auto* edge = std::get_if<SceneDockEdgeTarget>(&target.target);
        return edge != nullptr && edge->scope == SceneDockScope::Local &&
               edge->edge == SceneDockEdge::Bottom;
    });
    ASSERT_NE(localBottom, feedback->dockTargets.end());
    EXPECT_FALSE(localBottom->enabled);
    EXPECT_FALSE(feedback->highlightedTarget.has_value());
    EXPECT_FALSE(feedback->preview.has_value());
    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 1}, &occupiedGeometry.Unwrap()).IsOk());
    EXPECT_EQ(session.Revision(), 1U);
    const auto retainedInspector =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().inspector);
    ASSERT_TRUE(retainedInspector.has_value());
    ASSERT_TRUE(session.AcceptedState().anchors.rightSideRoot.has_value());
    EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                    session.AcceptedState().layout, *session.AcceptedState().anchors.rightSideRoot,
                    *retainedInspector)
                    .Unwrap());
}

TEST(EditorWorkspaceSession, ShellSideResizePersistsOnlyTheSelectedProductExtent) {
    for (const auto edge : {SceneDockEdge::Left, SceneDockEdge::Right}) {
        SCOPED_TRACE(static_cast<int>(edge));
        auto registry = MakeScenePaneRegistry();
        auto state = BuildDefaultWorkspace(registry);
        if (edge == SceneDockEdge::Left) {
            state.anchors.leftSideRoot = state.anchors.rightSideRoot;
            state.anchors.rightSideRoot.reset();
        }
        const auto sideRoot = edge == SceneDockEdge::Left ? *state.anchors.leftSideRoot
                                                          : *state.anchors.rightSideRoot;
        const float internalRatio = FindSplit(state.layout, sideRoot)->ratio;
        const float otherRemembered = edge == SceneDockEdge::Left
                                          ? state.anchors.rightSideRememberedWidth
                                          : state.anchors.leftSideRememberedWidth;
        const auto coverage = state.anchors.bottomStrip.coverage;
        const auto geometry = SolveGeometry(state, registry);
        ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
        auto session =
            std::move(::duct::editor::workspace::Session::Create(std::move(state), registry))
                .Unwrap();

        const auto splitterKind = edge == SceneDockEdge::Left
                                      ? ::duct::editor::workspace::ShellSplitter::LeftSide
                                      : ::duct::editor::workspace::ShellSplitter::RightSide;
        const auto shell =
            std::ranges::find(geometry.Unwrap().shellSplitters, splitterKind,
                              &::duct::editor::workspace::ShellSplitterGeometry::splitter);
        ASSERT_NE(shell, geometry.Unwrap().shellSplitters.end());
        const auto& sideRect = edge == SceneDockEdge::Left ? *geometry.Unwrap().scopes.leftSide
                                                           : *geometry.Unwrap().scopes.rightSide;
        const auto pressPointer = Center(shell->rect);
        const float widthDelta = 400.0F - sideRect.width;
        const float pointerX =
            pressPointer.x + (edge == SceneDockEdge::Left ? widthDelta : -widthDelta);
        ASSERT_TRUE(session
                        .PressResize({.target =
                                          ::duct::editor::workspace::ShellSplitterTarget{
                                              .splitter = splitterKind},
                                      .pointer = pressPointer,
                                      .baseRevision = 0,
                                      .geometryGeneration = 1},
                                     geometry.Unwrap())
                        .IsOk());
        ASSERT_TRUE(session
                        .MoveResize({.pointer = {.x = pointerX, .y = 100.0F},
                                     .acceptedRevision = 0,
                                     .geometryGeneration = 1})
                        .IsOk());
        session.ReleaseResize({.acceptedRevision = 1});

        const auto& anchors = session.AcceptedState().anchors;
        EXPECT_FLOAT_EQ(edge == SceneDockEdge::Left ? anchors.leftSideRememberedWidth
                                                    : anchors.rightSideRememberedWidth,
                        400.0F);
        EXPECT_FLOAT_EQ(edge == SceneDockEdge::Left ? anchors.rightSideRememberedWidth
                                                    : anchors.leftSideRememberedWidth,
                        otherRemembered);
        EXPECT_FLOAT_EQ(FindSplit(session.AcceptedState().layout, sideRoot)->ratio, internalRatio);
        EXPECT_EQ(anchors.bottomStrip.coverage, coverage);
        EXPECT_TRUE(session.PersistenceDirty());
    }
}

TEST(EditorWorkspaceSession, ShellResizeRejectsUnknownIdentityWithoutMutation) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk());
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk());
    auto session = std::move(sessionResult).Unwrap();

    EXPECT_TRUE(
        session
            .PressResize(
                {.target =
                     ::duct::editor::workspace::ShellSplitterTarget{
                         .splitter = static_cast<::duct::editor::workspace::ShellSplitter>(255)},
                 .pointer = {.x = 800.0F, .y = 450.0F},
                 .baseRevision = 0,
                 .geometryGeneration = 1},
                geometry.Unwrap())
            .IsErr());
    EXPECT_EQ(session.Revision(), 0U);
    EXPECT_FALSE(session.PersistenceDirty());
}

TEST(EditorWorkspaceSession, TabReorderAndInternalResizePreserveContainerRoots) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto bottomRoot = *state.anchors.bottomStrip.root;
    const auto rightRoot = *state.anchors.rightSideRoot;
    const auto mainRoot = state.anchors.mainWorkAreaRoot;
    const float leftRememberedWidth = state.anchors.leftSideRememberedWidth;
    const float rightRememberedWidth = state.anchors.rightSideRememberedWidth;
    const auto* rightSplit = FindSplit(state.layout, rightRoot);
    ASSERT_NE(rightSplit, nullptr);
    const float originalRatio = rightSplit->ratio;
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk());
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk());
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().output,
                                   .sourcePaneGroup = bottomRoot,
                                   .pointer = {.x = 10.0F, .y = 10.0F},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = 20.0F, .y = 10.0F},
                                  .destinationIndex = 0U,
                                  .acceptedRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}).IsOk());
    const auto* reordered = FindPaneGroup(session.AcceptedState().layout, bottomRoot);
    ASSERT_NE(reordered, nullptr);
    EXPECT_EQ(reordered->tabs.front(), ScenePaneKeys().output);

    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk());
    const auto rightRect = NodeRect(geometry.Unwrap(), rightRoot);
    ASSERT_TRUE(
        session
            .PressResize(
                {.target = ::duct::editor::workspace::TreeSplitterTarget{.splitNode = rightRoot},
                 .pointer = Center(SplitterRect(geometry.Unwrap(), rightRoot)),
                 .baseRevision = 1,
                 .geometryGeneration = 2},
                geometry.Unwrap())
            .IsOk());
    ASSERT_TRUE(session
                    .MoveResize({.pointer = {.x = rightRect.x + rightRect.width * 0.5F,
                                             .y = rightRect.y + rightRect.height * 0.35F},
                                 .acceptedRevision = 1,
                                 .geometryGeneration = 2})
                    .IsOk());
    session.ReleaseResize({.acceptedRevision = 2});

    EXPECT_NE(FindSplit(session.AcceptedState().layout, rightRoot)->ratio, originalRatio);
    EXPECT_EQ(session.AcceptedState().anchors.mainWorkAreaRoot, mainRoot);
    EXPECT_EQ(session.AcceptedState().anchors.rightSideRoot, rightRoot);
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.root, bottomRoot);
    EXPECT_FLOAT_EQ(session.AcceptedState().anchors.leftSideRememberedWidth, leftRememberedWidth);
    EXPECT_FLOAT_EQ(session.AcceptedState().anchors.rightSideRememberedWidth, rightRememberedWidth);
}

TEST(EditorWorkspaceSession, ContextDeckChangesOnlyToolStationState) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto anchors = state.anchors;
    const auto nodeCount = state.layout.nodes.Nodes().size();
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk());
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk());
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(
        session
            .SetContextDeckExpanded({.expanded = true, .baseRevision = 0, .geometryGeneration = 1},
                                    geometry.Unwrap())
            .IsOk());
    EXPECT_TRUE(session.AcceptedState().toolStation.contextDeckExpanded);
    EXPECT_EQ(session.AcceptedState().anchors.mainWorkAreaRoot, anchors.mainWorkAreaRoot);
    EXPECT_EQ(session.AcceptedState().anchors.leftSideRoot, anchors.leftSideRoot);
    EXPECT_EQ(session.AcceptedState().anchors.rightSideRoot, anchors.rightSideRoot);
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.root, anchors.bottomStrip.root);
    EXPECT_EQ(session.AcceptedState().layout.nodes.Nodes().size(), nodeCount);

    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk());
    ASSERT_TRUE(
        session
            .SetContextDeckExpanded({.expanded = false, .baseRevision = 1, .geometryGeneration = 2},
                                    geometry.Unwrap())
            .IsOk());
    EXPECT_FALSE(session.AcceptedState().toolStation.contextDeckExpanded);
}

TEST(EditorWorkspaceSession, ResetRestoresCurrentDefaultContainers) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk());
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk());
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(
        session
            .ClosePane({.pane = ScenePaneKeys().output, .baseRevision = 0, .geometryGeneration = 1},
                       geometry.Unwrap())
            .IsOk());
    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk());
    ASSERT_TRUE(session
                    .ResetWorkspace({.baseRevision = 1, .geometryGeneration = 2}, geometry.Unwrap(),
                                    ScenePaneKeys(), DefaultMetrics())
                    .IsOk());

    EXPECT_EQ(session.Revision(), 2U);
    EXPECT_TRUE(session.AcceptedState().anchors.rightSideRoot.has_value());
    EXPECT_TRUE(session.AcceptedState().anchors.bottomStrip.root.has_value());
    EXPECT_TRUE(FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().output)
                    .has_value());
    EXPECT_TRUE(session.AcceptedState().hidden.panes.empty());
}

TEST(EditorWorkspaceSession, BottomStripCollapseRoundTripPreservesProductState) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto bottom = SplitBottomStripUtilityPane(
        state, ScenePaneKeys().output, ::duct::editor::workspace::SplitAxis::TopBottom);
    state.anchors.bottomStrip.coverage = BottomStripCoverage::Full;
    state.anchors.bottomStrip.rememberedHeight = 340.0F;
    const auto* originalSplitNode = FindSplit(state.layout, bottom.root);
    const auto* originalRetainedGroupNode = FindPaneGroup(state.layout, bottom.retainedGroup);
    const auto* originalMovedGroupNode = FindPaneGroup(state.layout, bottom.movedGroup);
    ASSERT_NE(originalSplitNode, nullptr);
    ASSERT_NE(originalRetainedGroupNode, nullptr);
    ASSERT_NE(originalMovedGroupNode, nullptr);
    const auto originalSplit = *originalSplitNode;
    const auto originalRetainedGroup = *originalRetainedGroupNode;
    const auto originalMovedGroup = *originalMovedGroupNode;
    const auto originalNodeCount = state.layout.nodes.Nodes().size();
    const auto expandedGeometry = SolveGeometry(state, registry);
    ASSERT_TRUE(expandedGeometry.IsOk()) << expandedGeometry.GetError().Message();
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .SetBottomStripCollapsed(
                        {.collapsed = true, .baseRevision = 0, .geometryGeneration = 1},
                        expandedGeometry.Unwrap())
                    .IsOk());

    ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.root.has_value());
    EXPECT_TRUE(session.AcceptedState().anchors.bottomStrip.collapsed);
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.root, bottom.root);
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.coverage, BottomStripCoverage::Full);
    EXPECT_FLOAT_EQ(session.AcceptedState().anchors.bottomStrip.rememberedHeight, 340.0F);
    EXPECT_EQ(session.AcceptedState().layout.nodes.Nodes().size(), originalNodeCount);
    const auto collapsedGeometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(collapsedGeometry.IsOk()) << collapsedGeometry.GetError().Message();
    EXPECT_FALSE(
        std::ranges::any_of(collapsedGeometry.Unwrap().tree.splitters, [&](const auto& splitter) {
            return splitter.splitNodeId == bottom.root;
        }));

    ASSERT_TRUE(session
                    .SetBottomStripCollapsed(
                        {.collapsed = false, .baseRevision = 1, .geometryGeneration = 2},
                        collapsedGeometry.Unwrap())
                    .IsOk());

    const auto& accepted = session.AcceptedState();
    ASSERT_TRUE(accepted.anchors.bottomStrip.root.has_value());
    EXPECT_FALSE(accepted.anchors.bottomStrip.collapsed);
    EXPECT_EQ(accepted.anchors.bottomStrip.root, bottom.root);
    EXPECT_EQ(accepted.anchors.bottomStrip.coverage, BottomStripCoverage::Full);
    EXPECT_FLOAT_EQ(accepted.anchors.bottomStrip.rememberedHeight, 340.0F);
    EXPECT_EQ(accepted.layout.nodes.Nodes().size(), originalNodeCount);
    const auto* retainedSplit = FindSplit(accepted.layout, bottom.root);
    ASSERT_NE(retainedSplit, nullptr);
    EXPECT_EQ(retainedSplit->axis, originalSplit.axis);
    EXPECT_EQ(retainedSplit->first, originalSplit.first);
    EXPECT_EQ(retainedSplit->second, originalSplit.second);
    EXPECT_FLOAT_EQ(retainedSplit->ratio, originalSplit.ratio);
    const auto* retainedGroup = FindPaneGroup(accepted.layout, bottom.retainedGroup);
    const auto* movedGroup = FindPaneGroup(accepted.layout, bottom.movedGroup);
    ASSERT_NE(retainedGroup, nullptr);
    ASSERT_NE(movedGroup, nullptr);
    EXPECT_EQ(retainedGroup->tabs, originalRetainedGroup.tabs);
    EXPECT_EQ(retainedGroup->activePane, originalRetainedGroup.activePane);
    EXPECT_EQ(movedGroup->tabs, originalMovedGroup.tabs);
    EXPECT_EQ(movedGroup->activePane, originalMovedGroup.activePane);
    const auto restoredGeometry = SolveGeometry(accepted, registry);
    ASSERT_TRUE(restoredGeometry.IsOk()) << restoredGeometry.GetError().Message();
    EXPECT_TRUE(
        std::ranges::any_of(restoredGeometry.Unwrap().tree.splitters, [&](const auto& splitter) {
            return splitter.splitNodeId == bottom.root;
        }));
    ASSERT_TRUE(restoredGeometry.Unwrap().scopes.bottomStrip.has_value());
    EXPECT_FLOAT_EQ(restoredGeometry.Unwrap().scopes.bottomStrip->height, 340.0F);
    EXPECT_EQ(session.Revision(), 2U);
    EXPECT_TRUE(session.PersistenceDirty());
}

TEST(EditorWorkspaceSession, SpanGestureChangesOnlyCoverage) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto rightWidth = state.anchors.rightSideRememberedWidth;
    const auto bottomHeight = state.anchors.bottomStrip.rememberedHeight;
    const auto bottomRoot = state.anchors.bottomStrip.root;
    const auto mainRoot = state.anchors.mainWorkAreaRoot;
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk());
    const auto coverageTargets = ::duct::editor::workspace::ResolveBottomStripCoverageTargets(
        geometry.Unwrap(), kBottomStripCoverages);
    ASSERT_TRUE(coverageTargets.IsOk());
    const auto full =
        std::ranges::find(coverageTargets.Unwrap(), BottomStripCoverage::Full,
                          &::duct::editor::workspace::BottomStripCoverageTargetGeometry::coverage);
    ASSERT_NE(full, coverageTargets.Unwrap().end());
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk());
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressBottomStripSpanGrip(
                        {.pointer = Center(*geometry.Unwrap().scopes.bottomStripSpanGrip),
                         .dragThreshold = 1.0F,
                         .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MoveBottomStripSpanGrip({.pointer = Center(full->hitRect),
                                              .acceptedRevision = 0,
                                              .frameDeltaSeconds = 0.3F},
                                             geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session.ReleaseBottomStripSpanGrip({.baseRevision = 0}).IsOk());

    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.coverage, BottomStripCoverage::Full);
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.root, bottomRoot);
    EXPECT_EQ(session.AcceptedState().anchors.mainWorkAreaRoot, mainRoot);
    EXPECT_FLOAT_EQ(session.AcceptedState().anchors.bottomStrip.rememberedHeight, bottomHeight);
    EXPECT_FLOAT_EQ(session.AcceptedState().anchors.rightSideRememberedWidth, rightWidth);
}

TEST(EditorWorkspaceSession,
     LocalPaneBottomStripToolStationAndStatusBarAreOpaqueToViewportHitTesting) {
    auto registry = MakePaneRegistry({
        {.key = "test.scene.hierarchy", .category = PaneCategory::Panel},
        {.key = "test.scene.inspector", .category = PaneCategory::Panel},
        {.key = "test.scene.local", .category = PaneCategory::Panel},
        {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
        {.key = "test.scene.console", .category = PaneCategory::Utility},
        {.key = "test.scene.output", .category = PaneCategory::Utility},
    });
    auto state = BuildDefaultWorkspace(registry);
    const auto local =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.scene.local")},
                                                     .activePane = PaneKey("test.scene.local")});
    state.anchors.mainWorkAreaRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = local,
                                        .second = state.anchors.viewportLeaf,
                                        .ratio = 0.25F});
    const auto source = FindSplit(state.layout, *state.anchors.rightSideRoot)->first;
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk());
    const auto localGeometry = std::ranges::find(geometry.Unwrap().tree.nodes, local,
                                                 &::duct::editor::workspace::NodeGeometry::nodeId);
    ASSERT_NE(localGeometry, geometry.Unwrap().tree.nodes.end());
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk());
    auto session = std::move(sessionResult).Unwrap();
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().hierarchy,
                                   .sourcePaneGroup = source,
                                   .pointer = {.x = 0.0F, .y = 0.0F},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());

    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = Center(localGeometry->rect), .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    const auto* overLocal = session.Feedback().PaneTabGesture();
    ASSERT_NE(overLocal, nullptr);
    ASSERT_EQ(overLocal->dockTargets.size(), 5U);
    for (const auto& target : overLocal->dockTargets) {
        EXPECT_TRUE(std::holds_alternative<SceneDockPaneTarget>(target.target));
    }

    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = Center(*geometry.Unwrap().scopes.bottomStrip),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    EXPECT_TRUE(session.Feedback().PaneTabGesture()->dockTargets.empty());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = Center(*geometry.Unwrap().scopes.toolStation),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    EXPECT_TRUE(session.Feedback().PaneTabGesture()->dockTargets.empty());
    const auto& workspace = geometry.Unwrap().scopes.workspace;
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = workspace.x + workspace.width * 0.5F,
                                              .y = workspace.y + workspace.height + 1.0F},
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    EXPECT_TRUE(session.Feedback().PaneTabGesture()->dockTargets.empty());
}

TEST(EditorWorkspaceSession, CommandGeometryScalesViewportContractExactlyOnce) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto geometry =
        SolveGeometry(state, registry, {.x = 0.0F, .y = 0.0F, .width = 2100.0F, .height = 1100.0F},
                      duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent150));
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk());
    auto session = std::move(sessionResult).Unwrap();

    const auto expanded = session.SetContextDeckExpanded(
        {.expanded = true, .baseRevision = 0, .geometryGeneration = 1}, geometry.Unwrap());

    ASSERT_TRUE(expanded.IsOk()) << expanded.GetError().Message();
    EXPECT_TRUE(session.AcceptedState().toolStation.contextDeckExpanded);
}

TEST(EditorWorkspaceSession, LastUtilityPaneUsesTypedBottomStripRecovery) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(::duct::editor::workspace::RemovePaneTab(
                    state.layout, *state.anchors.bottomStrip.root, ScenePaneKeys().assetBrowser)
                    .IsOk());
    ASSERT_TRUE(::duct::editor::workspace::RemovePaneTab(
                    state.layout, *state.anchors.bottomStrip.root, ScenePaneKeys().console)
                    .IsOk());
    state.hidden.panes.push_back({.pane = ScenePaneKeys().assetBrowser,
                                  .recovery = ::duct::editor::workspace::DockedPaneRecovery{}});
    state.hidden.panes.push_back({.pane = ScenePaneKeys().console,
                                  .recovery = ::duct::editor::workspace::DockedPaneRecovery{}});
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk());
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk());
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(
        session
            .ClosePane({.pane = ScenePaneKeys().output, .baseRevision = 0, .geometryGeneration = 1},
                       geometry.Unwrap())
            .IsOk());
    EXPECT_FALSE(session.AcceptedState().anchors.bottomStrip.root.has_value());
    const auto hidden =
        std::ranges::find(session.AcceptedState().hidden.panes, ScenePaneKeys().output,
                          &::duct::editor::workspace::HiddenPaneState::pane);
    ASSERT_NE(hidden, session.AcceptedState().hidden.panes.end());
    const auto* recovery =
        std::get_if<::duct::editor::workspace::DockedPaneRecovery>(&hidden->recovery);
    ASSERT_NE(recovery, nullptr);
    EXPECT_TRUE(std::ranges::any_of(recovery->candidates, [](const auto& candidate) {
        const auto* container =
            std::get_if<::duct::editor::workspace::ContainerRecoveryCandidate>(&candidate);
        return container != nullptr &&
               container->container == ::duct::editor::workspace::Container::BottomStrip;
    }));

    ASSERT_TRUE(
        session
            .ShowPane({.pane = ScenePaneKeys().output, .baseRevision = 1, .geometryGeneration = 1},
                      geometry.Unwrap(), ScenePaneKeys())
            .IsOk());
    ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.root.has_value());
    EXPECT_TRUE(
        ::duct::editor::workspace::SubtreeContainsNode(
            session.AcceptedState().layout, *session.AcceptedState().anchors.bottomStrip.root,
            *FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().output))
            .Unwrap());
}

TEST(EditorWorkspaceSession, ClickGestureActivatesOnlyOnRelease) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto utilityGroup = *state.anchors.bottomStrip.root;
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().console,
                                   .sourcePaneGroup = utilityGroup,
                                   .pointer = {.x = 10.0F, .y = 10.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(
        session.MovePaneTab({.pointer = {.x = 12.0F, .y = 12.0F}, .acceptedRevision = 0}).IsOk());
    EXPECT_EQ(FindPaneGroup(session.AcceptedState().layout, utilityGroup)->activePane,
              ScenePaneKeys().assetBrowser);
    EXPECT_EQ(session.Revision(), 0U);

    ASSERT_TRUE(session.ReleasePaneTab({.releasedOverSourceTab = true, .baseRevision = 0}).IsOk());
    const auto consoleGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().console);
    ASSERT_TRUE(consoleGroup.has_value());
    EXPECT_EQ(FindPaneGroup(session.AcceptedState().layout, *consoleGroup)->activePane,
              ScenePaneKeys().console);
    EXPECT_EQ(session.Revision(), 1U);
}

TEST(EditorWorkspaceSession, CancelingPreparedDockLeavesAcceptedStateUntouched) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto bottomRoot = *state.anchors.bottomStrip.root;
    const auto mainRoot = state.anchors.mainWorkAreaRoot;
    const auto rightRoot = state.anchors.rightSideRoot;
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().assetBrowser,
                                   .sourcePaneGroup = bottomRoot,
                                   .pointer = {.x = 0.0F, .y = 0.0F},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(
        session
            .MovePaneTab({.pointer = EdgeTargetPoint(geometry.Unwrap(), SceneDockScope::Local,
                                                     SceneDockEdge::Left),
                          .acceptedRevision = 0},
                         &geometry.Unwrap())
            .IsOk());
    ASSERT_NE(session.Feedback().PaneTabGesture(), nullptr);
    ASSERT_TRUE(session.Feedback().PaneTabGesture()->highlightedTarget.has_value());

    session.CancelWorkspaceGesture();

    EXPECT_EQ(session.Revision(), 0U);
    EXPECT_EQ(session.AcceptedState().anchors.mainWorkAreaRoot, mainRoot);
    EXPECT_EQ(session.AcceptedState().anchors.rightSideRoot, rightRoot);
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.root, bottomRoot);
    EXPECT_TRUE(
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser)
            .has_value());
    EXPECT_EQ(session.Feedback().PaneTabGesture(), nullptr);
}

TEST(EditorWorkspaceSession, CrossCategoryPaneAreaDoesNotBecomeAHostTarget) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto utilityGroup = *state.anchors.bottomStrip.root;
    const auto panelGroup = FindPaneGroupContaining(state.layout, ScenePaneKeys().hierarchy);
    ASSERT_TRUE(panelGroup.has_value());
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto panelRect = NodeRect(geometry.Unwrap(), *panelGroup);
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().assetBrowser,
                                   .sourcePaneGroup = utilityGroup,
                                   .pointer = {.x = 0.0F, .y = 0.0F},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(
        session
            .MovePaneTab({.pointer = Center(panelRect), .acceptedRevision = 0}, &geometry.Unwrap())
            .IsOk());

    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->state, ::duct::editor::workspace::GestureState::Dragging);
    EXPECT_TRUE(feedback->dockTargets.empty());
    EXPECT_FALSE(feedback->highlightedTarget.has_value());
    EXPECT_EQ(session.Revision(), 0U);
}

TEST(EditorWorkspaceSession, OlderPersistenceAcknowledgementKeepsDirtyState) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto utilityGroup = *state.anchors.bottomStrip.root;
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();

    ASSERT_TRUE(
        session
            .ActivatePaneTab(
                {.paneGroup = utilityGroup, .pane = ScenePaneKeys().console, .baseRevision = 0})
            .IsOk());
    ASSERT_TRUE(session.PersistenceDirty());
    EXPECT_EQ(session.CreatePersistenceSnapshot().revision, 1U);

    ASSERT_TRUE(session.AcknowledgePersistenceWrite(0U).IsOk());
    EXPECT_TRUE(session.PersistenceDirty());
    EXPECT_TRUE(session.AcknowledgePersistenceWrite(2U).IsErr());
    EXPECT_TRUE(session.PersistenceDirty());
    ASSERT_TRUE(session.AcknowledgePersistenceWrite(1U).IsOk());
    EXPECT_FALSE(session.PersistenceDirty());
}

TEST(EditorWorkspaceSession, ApplyShowPaneWithoutGeometryFails) {
    auto registry = MakeScenePaneRegistry();
    auto session = std::move(::duct::editor::workspace::Session::Create(
                                 BuildDefaultWorkspace(registry), registry))
                       .Unwrap();
    const auto keys = ScenePaneKeys();
    const auto shown = session.Apply(
        ::duct::editor::workspace::ShowPaneIntent{.pane = keys.hierarchy, .baseRevision = 0},
        {.paneKeys = &keys});
    ASSERT_TRUE(shown.IsErr());
    EXPECT_EQ(shown.GetError().Message(), "Workspace Pane show requires solved geometry");
}

TEST(EditorWorkspaceSession, ApplyDispatchesActivatePaneTab) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto utilityGroup = *state.anchors.bottomStrip.root;
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();
    const auto applied = session.Apply(::duct::editor::workspace::ActivatePaneTabIntent{
        .paneGroup = utilityGroup, .pane = ScenePaneKeys().console, .baseRevision = 0});
    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_TRUE(session.PersistenceDirty());
}

TEST(EditorWorkspaceSession, ApplyRoutesUnknownFloatingWindowClose) {
    auto registry = MakeScenePaneRegistry();
    auto session = std::move(::duct::editor::workspace::Session::Create(
                                 BuildDefaultWorkspace(registry), registry))
                       .Unwrap();
    const auto closed = session.Apply(
        ::duct::editor::workspace::CloseFloatingWindowIntent{.window = {}, .baseRevision = 0});
    ASSERT_TRUE(closed.IsErr());
    EXPECT_EQ(closed.GetError().Message(),
              "Floating Window close requires an idle initialized Workspace Session");
}

TEST(EditorWorkspaceSession, CreateRejectsCyclicFloatingRecoveryBlueprint) {
    const auto pane = PaneKey("test.plugin.cyclic");
    auto registry = MakePaneRegistry({
        {.key = ScenePaneKeys().hierarchy.value, .category = PaneCategory::Panel},
        {.key = ScenePaneKeys().inspector.value, .category = PaneCategory::Panel},
        {.key = ScenePaneKeys().assetBrowser.value, .category = PaneCategory::Utility},
        {.key = ScenePaneKeys().console.value, .category = PaneCategory::Utility},
        {.key = ScenePaneKeys().output.value, .category = PaneCategory::Utility},
        {.key = pane.value,
         .category = PaneCategory::Panel,
         .capabilities = PaneCapabilities::Close | PaneCapabilities::Tab | PaneCapabilities::Split |
                         PaneCapabilities::Float},
    });
    auto state = BuildDefaultWorkspace(registry);

    ::duct::editor::workspace::NodeArena blueprintNodes;
    const auto group = AddNode(
        blueprintNodes, ::duct::editor::workspace::PaneGroup{.tabs = {pane}, .activePane = pane});
    const auto cyclicSplit =
        AddNode(blueprintNodes, ::duct::editor::workspace::BinarySplit{
                                    .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                    .first = group,
                                    .second = ::duct::editor::workspace::NodeId{2},
                                    .ratio = 0.5F,
                                });
    state.hidden.floatingGroups.push_back({
        .id = ::duct::editor::workspace::RecoveryGroupId{1},
        .blueprint =
            ::duct::editor::workspace::RecoveryTreeBlueprint{
                .root = cyclicSplit,
                .nodes = std::move(blueprintNodes),
            },
        .placement =
            ::duct::editor::workspace::StoredFloatingRecoveryPlacement{
                .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 320.0F, .height = 280.0F},
            },
    });
    state.hidden.panes.push_back({
        .pane = pane,
        .recovery =
            ::duct::editor::workspace::FloatingPaneRecovery{
                .group = ::duct::editor::workspace::RecoveryGroupId{1},
            },
    });

    const auto created = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(created.IsErr());
    EXPECT_NE(created.GetError().Message().find("cycle"), std::string_view::npos);
}

TEST(EditorWorkspaceSession, ShowPaneFallsThroughWhenTabRecoveryTargetIsUnavailable) {
    const auto pane = PaneKey("test.plugin.panel");
    auto registry = MakePaneRegistry({
        {.key = ScenePaneKeys().hierarchy.value, .category = PaneCategory::Panel},
        {.key = ScenePaneKeys().inspector.value, .category = PaneCategory::Panel},
        {.key = ScenePaneKeys().assetBrowser.value, .category = PaneCategory::Utility},
        {.key = ScenePaneKeys().console.value, .category = PaneCategory::Utility},
        {.key = ScenePaneKeys().output.value, .category = PaneCategory::Utility},
        {.key = pane.value, .category = PaneCategory::Panel},
    });
    auto state = BuildDefaultWorkspace(registry);
    const auto utilityGroup = *state.anchors.bottomStrip.root;
    state.hidden.panes.push_back({
        .pane = pane,
        .recovery =
            ::duct::editor::workspace::DockedPaneRecovery{
                .candidates =
                    {
                        ::duct::editor::workspace::TabRecoveryCandidate{
                            .paneGroup = utilityGroup,
                            .tabIndex = 0,
                        },
                    },
            },
    });
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    const auto shown = session.ShowPane({.pane = pane, .baseRevision = 0, .geometryGeneration = 1},
                                        geometry.Unwrap(), ScenePaneKeys());
    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    ASSERT_TRUE(session.AcceptedState().anchors.rightSideRoot.has_value());
    const auto recoveredGroup = FindPaneGroupContaining(session.AcceptedState().layout, pane);
    ASSERT_TRUE(recoveredGroup.has_value());
    EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                    session.AcceptedState().layout, *session.AcceptedState().anchors.rightSideRoot,
                    *recoveredGroup)
                    .Unwrap());
}

TEST(EditorWorkspaceSession, PreparedDockCommitClearsTheActiveGesture) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto sourceGroup = *state.anchors.bottomStrip.root;
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().assetBrowser,
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = {.x = 0.0F, .y = 0.0F},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(
        session
            .MovePaneTab({.pointer = LocalTargetPoint(geometry.Unwrap(), SceneDockPlacement::Left),
                          .acceptedRevision = 0},
                         &geometry.Unwrap())
            .IsOk());
    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_TRUE(feedback->highlightedTarget.has_value());
    ASSERT_TRUE(feedback->preview.has_value());

    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());

    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_FALSE(session.Feedback().IsWorkspaceGestureActive());
    EXPECT_EQ(session.Feedback().PaneTabGesture(), nullptr);
    EXPECT_TRUE(
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser)
            .has_value());
}

} // namespace duct::editor::workspace_session_test
