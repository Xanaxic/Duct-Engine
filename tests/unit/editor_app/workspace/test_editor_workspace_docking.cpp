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

[[nodiscard]] constexpr auto ExpectedOuterCoverage(BottomStripCoverage coverage, SceneDockEdge edge)
    -> BottomStripCoverage {
    if (edge == SceneDockEdge::Left) {
        if (coverage == BottomStripCoverage::LeftAndMain) {
            return BottomStripCoverage::Main;
        }
        if (coverage == BottomStripCoverage::Full) {
            return BottomStripCoverage::MainAndRight;
        }
    }
    if (edge == SceneDockEdge::Right) {
        if (coverage == BottomStripCoverage::MainAndRight) {
            return BottomStripCoverage::Main;
        }
        if (coverage == BottomStripCoverage::Full) {
            return BottomStripCoverage::LeftAndMain;
        }
    }
    return coverage;
}

TEST(EditorWorkspaceSession, SinglePaneViewportDockSupportsLeftRightBottom) {
    for (const auto placement :
         {SceneDockPlacement::Left, SceneDockPlacement::Right, SceneDockPlacement::Bottom}) {
        auto registry = MakeScenePaneRegistry();
        auto state = BuildDefaultWorkspace(registry);
        const auto sourceGroup = *state.anchors.bottomStrip.root;
        const auto geometry = SolveGeometry(state, registry);
        ASSERT_TRUE(geometry.IsOk());
        auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
        ASSERT_TRUE(sessionResult.IsOk());
        auto session = std::move(sessionResult).Unwrap();
        const auto pointer = LocalTargetPoint(geometry.Unwrap(), placement);

        ASSERT_TRUE(session
                        .PressPaneTab({.pane = ScenePaneKeys().assetBrowser,
                                       .sourcePaneGroup = sourceGroup,
                                       .pointer = {.x = 0.0F, .y = 0.0F},
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 0})
                        .IsOk());
        ASSERT_TRUE(
            session.MovePaneTab({.pointer = pointer, .acceptedRevision = 0}, &geometry.Unwrap())
                .IsOk());
        ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());

        EXPECT_EQ(session.Revision(), 1U);
        ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.root.has_value());
        const auto incoming =
            FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser);
        ASSERT_TRUE(incoming.has_value());
        EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                        session.AcceptedState().layout,
                        session.AcceptedState().anchors.mainWorkAreaRoot, *incoming)
                        .Unwrap());
    }
}

TEST(EditorWorkspaceSession, WholeGroupLocalDockKeepsBottomStripState) {
    for (const auto placement :
         {SceneDockPlacement::Left, SceneDockPlacement::Right, SceneDockPlacement::Bottom}) {
        auto registry = MakeScenePaneRegistry();
        auto state = BuildDefaultWorkspace(registry);
        const auto sourceGroup = *state.anchors.bottomStrip.root;
        state.anchors.bottomStrip.coverage = BottomStripCoverage::Full;
        const auto stripHeight = state.anchors.bottomStrip.rememberedHeight;
        const auto geometry = SolveGeometry(state, registry);
        ASSERT_TRUE(geometry.IsOk());
        auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
        ASSERT_TRUE(sessionResult.IsOk());
        auto session = std::move(sessionResult).Unwrap();
        const auto pointer = LocalTargetPoint(geometry.Unwrap(), placement);

        ASSERT_TRUE(session
                        .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                             .pointer = {.x = 0.0F, .y = 0.0F},
                                             .dragThreshold = 1.0F,
                                             .baseRevision = 0})
                        .IsOk());
        ASSERT_TRUE(
            session
                .MovePaneGroupDrag({.pointer = pointer, .acceptedRevision = 0}, &geometry.Unwrap())
                .IsOk());
        ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = 0}).IsOk());

        EXPECT_EQ(session.Revision(), 1U);
        EXPECT_FALSE(session.AcceptedState().anchors.bottomStrip.root.has_value());
        EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.coverage, BottomStripCoverage::Full);
        EXPECT_FLOAT_EQ(session.AcceptedState().anchors.bottomStrip.rememberedHeight, stripHeight);
        EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                        session.AcceptedState().layout,
                        session.AcceptedState().anchors.mainWorkAreaRoot,
                        session.AcceptedState().anchors.viewportLeaf)
                        .Unwrap());
        EXPECT_TRUE(
            ::duct::editor::workspace::ValidateAcceptedState(session.AcceptedState(), registry)
                .IsOk());
    }
}

TEST(EditorWorkspaceSession, WholeGroupSideDockPromotesWidthToGroupMinimum) {
    for (const auto scope : {SceneDockScope::Local, SceneDockScope::Outer}) {
        for (const auto edge : {SceneDockEdge::Left, SceneDockEdge::Right}) {
            auto registry = MakeProductSizedRegistry();
            auto state = BuildUtilityWorkspace();
            state.anchors.leftSideRememberedWidth = 340.0F;
            state.anchors.rightSideRememberedWidth = 340.0F;
            const auto sourceGroup = *state.anchors.bottomStrip.root;
            const auto geometry = SolveGeometry(state, registry);
            ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
            auto session =
                std::move(::duct::editor::workspace::Session::Create(std::move(state), registry))
                    .Unwrap();

            ASSERT_TRUE(session
                            .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                                 .pointer = {},
                                                 .dragThreshold = 1.0F,
                                                 .baseRevision = 0})
                            .IsOk());
            ASSERT_TRUE(
                session
                    .MovePaneGroupDrag({.pointer = EdgeTargetPoint(geometry.Unwrap(), scope, edge),
                                        .acceptedRevision = 0},
                                       &geometry.Unwrap())
                    .IsOk());
            const auto* feedback = session.Feedback().PaneGroupDragGesture();
            ASSERT_NE(feedback, nullptr);
            ASSERT_TRUE(feedback->preview.has_value());
            EXPECT_FLOAT_EQ(feedback->preview->incomingRect.width, 360.0F);
            ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = 0}).IsOk());

            EXPECT_EQ(session.Revision(), 1U);
            const float remembered = edge == SceneDockEdge::Left
                                         ? session.AcceptedState().anchors.leftSideRememberedWidth
                                         : session.AcceptedState().anchors.rightSideRememberedWidth;
            EXPECT_FLOAT_EQ(remembered, 360.0F);
            const auto group = FindPaneGroupContaining(session.AcceptedState().layout,
                                                       ScenePaneKeys().assetBrowser);
            ASSERT_TRUE(group.has_value());
            const auto committed = SolveGeometry(session.AcceptedState(), registry);
            ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
            EXPECT_FLOAT_EQ(NodeRect(committed.Unwrap(), *group).width, 360.0F);
        }
    }
}

TEST(EditorWorkspaceSession, PaneMergePromotesLocalSideWidthToMergedMinimum) {
    auto registry = MakeProductSizedRegistry();
    auto state = BuildUtilityWorkspace();
    state.anchors.leftSideRememberedWidth = 340.0F;
    const auto bottomGroup = *state.anchors.bottomStrip.root;
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().console,
                                   .sourcePaneGroup = bottomGroup,
                                   .pointer = {},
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
    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());

    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto localGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().console);
    const auto sourceGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser);
    ASSERT_TRUE(localGroup.has_value());
    ASSERT_TRUE(sourceGroup.has_value());
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().assetBrowser,
                                   .sourcePaneGroup = *sourceGroup,
                                   .pointer = {},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 1})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = PaneTargetPoint(geometry.Unwrap(), *localGroup,
                                                             SceneDockPlacement::Tab),
                                  .acceptedRevision = 1},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 1}, &geometry.Unwrap()).IsOk());

    EXPECT_EQ(session.Revision(), 2U);
    EXPECT_FLOAT_EQ(session.AcceptedState().anchors.leftSideRememberedWidth, 360.0F);
    const auto mergedGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser);
    ASSERT_TRUE(mergedGroup.has_value());
    const auto committed = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_FLOAT_EQ(NodeRect(committed.Unwrap(), *mergedGroup).width, 360.0F);
}

TEST(EditorWorkspaceSession, PaneMergeUsesThePreparedCandidateInBothDirections) {
    constexpr ::duct::editor::workspace::LogicalRect kWorkspace{
        .x = 0.0F,
        .y = 0.0F,
        .width = 1696.0F,
        .height = 900.0F,
    };
    for (const bool moveAssetIntoOutput : {false, true}) {
        SCOPED_TRACE(moveAssetIntoOutput);
        auto registry = MakeProductSizedRegistry();
        ::duct::editor::workspace::AcceptedState state;
        state.anchors.viewportLeaf =
            AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
        const auto consoleGroup =
            AddNode(state.layout.nodes,
                    ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().console},
                                                         .activePane = ScenePaneKeys().console});
        const auto assetGroup = AddNode(
            state.layout.nodes,
            ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().assetBrowser},
                                                 .activePane = ScenePaneKeys().assetBrowser});
        const auto outputGroup =
            AddNode(state.layout.nodes,
                    ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().output},
                                                         .activePane = ScenePaneKeys().output});
        const auto utilityColumn =
            AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                            .axis = ::duct::editor::workspace::SplitAxis::TopBottom,
                                            .first = assetGroup,
                                            .second = outputGroup,
                                            .ratio = 0.5F});
        const auto viewportAndConsole =
            AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                            .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                            .first = state.anchors.viewportLeaf,
                                            .second = consoleGroup,
                                            .ratio = 0.70F});
        state.anchors.mainWorkAreaRoot =
            AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                            .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                            .first = viewportAndConsole,
                                            .second = utilityColumn,
                                            .ratio = 0.73F});
        state.anchors.rightSideRoot =
            AddNode(state.layout.nodes,
                    ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().inspector},
                                                         .activePane = ScenePaneKeys().inspector});
        state.anchors.leftSideRememberedWidth = 360.0F;
        state.anchors.rightSideRememberedWidth = 360.0F;
        state.anchors.bottomStrip.rememberedHeight = 220.0F;

        const auto geometry = SolveGeometry(state, registry, kWorkspace);
        ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
        const auto movingPane =
            moveAssetIntoOutput ? ScenePaneKeys().assetBrowser : ScenePaneKeys().output;
        const auto sourceGroup = moveAssetIntoOutput ? assetGroup : outputGroup;
        const auto destinationGroup = moveAssetIntoOutput ? outputGroup : assetGroup;
        auto session =
            std::move(::duct::editor::workspace::Session::Create(std::move(state), registry))
                .Unwrap();

        ASSERT_TRUE(session
                        .PressPaneTab({.pane = movingPane,
                                       .sourcePaneGroup = sourceGroup,
                                       .pointer = {},
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 0})
                        .IsOk());
        const auto moved =
            session.MovePaneTab({.pointer = PaneTargetPoint(geometry.Unwrap(), destinationGroup,
                                                            SceneDockPlacement::Tab),
                                 .acceptedRevision = 0},
                                &geometry.Unwrap());
        ASSERT_TRUE(moved.IsOk()) << moved.GetError().Message();
        const auto* feedback = session.Feedback().PaneTabGesture();
        ASSERT_NE(feedback, nullptr);
        ASSERT_TRUE(feedback->highlightedTarget.has_value());
        ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());

        EXPECT_EQ(session.Revision(), 1U);
        const auto mergedGroup =
            FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser);
        ASSERT_TRUE(mergedGroup.has_value());
        EXPECT_EQ(mergedGroup,
                  FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().output));
    }
}

TEST(EditorWorkspaceSession, GroupMergeUsesTheSamePreparedCandidate) {
    auto registry = MakeProductSizedRegistry();
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    const auto sourceGroup = AddNode(
        state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                .tabs = {ScenePaneKeys().assetBrowser, ScenePaneKeys().console},
                                .activePane = ScenePaneKeys().assetBrowser});
    const auto destinationGroup =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().output},
                                                     .activePane = ScenePaneKeys().output});
    const auto utilityColumn =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::TopBottom,
                                        .first = sourceGroup,
                                        .second = destinationGroup,
                                        .ratio = 0.5F});
    state.anchors.mainWorkAreaRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = state.anchors.viewportLeaf,
                                        .second = utilityColumn,
                                        .ratio = 0.64F});
    state.anchors.rightSideRoot =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().inspector},
                                                     .activePane = ScenePaneKeys().inspector});
    state.anchors.leftSideRememberedWidth = 360.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    constexpr ::duct::editor::workspace::LogicalRect kWorkspace{
        .x = 0.0F,
        .y = 0.0F,
        .width = 1696.0F,
        .height = 900.0F,
    };
    const auto geometry = SolveGeometry(state, registry, kWorkspace);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                         .pointer = {},
                                         .dragThreshold = 1.0F,
                                         .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(
        session
            .MovePaneGroupDrag({.pointer = PaneTargetPoint(geometry.Unwrap(), destinationGroup,
                                                           SceneDockPlacement::Tab),
                                .acceptedRevision = 0},
                               &geometry.Unwrap())
            .IsOk());
    const auto* feedback = session.Feedback().PaneGroupDragGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_TRUE(feedback->highlightedTarget.has_value());
    ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = 0}).IsOk());

    EXPECT_EQ(session.Revision(), 1U);
    const auto mergedGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser);
    ASSERT_TRUE(mergedGroup.has_value());
    EXPECT_EQ(mergedGroup,
              FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().console));
    EXPECT_EQ(mergedGroup,
              FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().output));
}

TEST(EditorWorkspaceSession, SideGroupDockBorrowsFromTheOppositeOuterSide) {
    constexpr ::duct::editor::workspace::LogicalRect kTightWorkspace{
        .x = 0.0F,
        .y = 0.0F,
        .width = 1350.0F,
        .height = 900.0F,
    };
    for (const auto scope : {SceneDockScope::Local, SceneDockScope::Outer}) {
        for (const auto edge : {SceneDockEdge::Left, SceneDockEdge::Right}) {
            SCOPED_TRACE(static_cast<int>(scope));
            SCOPED_TRACE(static_cast<int>(edge));
            auto registry = MakeProductSizedRegistry();
            auto state = BuildDefaultWorkspace(registry);
            if (edge == SceneDockEdge::Left) {
                state.anchors.leftSideRememberedWidth = 360.0F;
                state.anchors.rightSideRememberedWidth = 520.0F;
            } else {
                state.anchors.leftSideRoot = state.anchors.rightSideRoot;
                state.anchors.rightSideRoot.reset();
                state.anchors.leftSideRememberedWidth = 520.0F;
                state.anchors.rightSideRememberedWidth = 360.0F;
            }
            const auto sourceGroup = *state.anchors.bottomStrip.root;
            const auto geometry = SolveGeometry(state, registry, kTightWorkspace);
            ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
            EXPECT_LT(NodeRect(geometry.Unwrap(), state.anchors.viewportLeaf).width, 1004.0F);
            auto session =
                std::move(::duct::editor::workspace::Session::Create(std::move(state), registry))
                    .Unwrap();

            ASSERT_TRUE(session
                            .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                                 .pointer = {},
                                                 .dragThreshold = 1.0F,
                                                 .baseRevision = 0})
                            .IsOk());
            ASSERT_TRUE(
                session
                    .MovePaneGroupDrag({.pointer = EdgeTargetPoint(geometry.Unwrap(), scope, edge),
                                        .acceptedRevision = 0},
                                       &geometry.Unwrap())
                    .IsOk());
            const auto* feedback = session.Feedback().PaneGroupDragGesture();
            ASSERT_NE(feedback, nullptr);
            ASSERT_TRUE(feedback->preview.has_value());
            EXPECT_FLOAT_EQ(feedback->preview->incomingRect.width, 360.0F);
            ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = 0}).IsOk());

            EXPECT_EQ(session.Revision(), 1U);
            const auto committed =
                SolveGeometry(session.AcceptedState(), registry, kTightWorkspace);
            ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
            const auto movedGroup = FindPaneGroupContaining(session.AcceptedState().layout,
                                                            ScenePaneKeys().assetBrowser);
            ASSERT_TRUE(movedGroup.has_value());
            EXPECT_FLOAT_EQ(NodeRect(committed.Unwrap(), *movedGroup).width, 360.0F);
            const auto& oppositeSide = edge == SceneDockEdge::Left
                                           ? committed.Unwrap().scopes.rightSide
                                           : committed.Unwrap().scopes.leftSide;
            ASSERT_TRUE(oppositeSide.has_value());
            EXPECT_GE(oppositeSide->width, 280.0F);
            EXPECT_LT(oppositeSide->width, 520.0F);
        }
    }
}

TEST(EditorWorkspaceSession, SideDockCanUseLessThanItsRememberedWidth) {
    constexpr ::duct::editor::workspace::LogicalRect kTightWorkspace{
        .x = 0.0F,
        .y = 0.0F,
        .width = 1000.0F,
        .height = 900.0F,
    };
    for (const auto scope : {SceneDockScope::Local, SceneDockScope::Outer}) {
        for (const auto edge : {SceneDockEdge::Left, SceneDockEdge::Right}) {
            SCOPED_TRACE(static_cast<int>(scope));
            SCOPED_TRACE(static_cast<int>(edge));
            auto registry = MakeProductSizedRegistry();
            auto state = BuildUtilityWorkspace();
            state.anchors.leftSideRememberedWidth = 340.0F;
            state.anchors.rightSideRememberedWidth = 280.0F;
            const auto sourceGroup = *state.anchors.bottomStrip.root;
            const auto geometry = SolveGeometry(state, registry, kTightWorkspace);
            ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
            auto session =
                std::move(::duct::editor::workspace::Session::Create(std::move(state), registry))
                    .Unwrap();

            ASSERT_TRUE(session
                            .PressPaneTab({.pane = ScenePaneKeys().console,
                                           .sourcePaneGroup = sourceGroup,
                                           .pointer = {},
                                           .dragThreshold = 1.0F,
                                           .baseRevision = 0})
                            .IsOk());
            ASSERT_TRUE(
                session
                    .MovePaneTab({.pointer = EdgeTargetPoint(geometry.Unwrap(), scope, edge),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
            const auto* feedback = session.Feedback().PaneTabGesture();
            ASSERT_NE(feedback, nullptr);
            ASSERT_TRUE(feedback->preview.has_value());
            const float expectedWidth = edge == SceneDockEdge::Left ? 316.0F : 280.0F;
            EXPECT_FLOAT_EQ(feedback->preview->incomingRect.width, expectedWidth);
            ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());

            EXPECT_EQ(session.Revision(), 1U);
            const float remembered = edge == SceneDockEdge::Left
                                         ? session.AcceptedState().anchors.leftSideRememberedWidth
                                         : session.AcceptedState().anchors.rightSideRememberedWidth;
            EXPECT_FLOAT_EQ(remembered, edge == SceneDockEdge::Left ? 340.0F : 280.0F);
            const auto committed =
                SolveGeometry(session.AcceptedState(), registry, kTightWorkspace);
            ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
            const auto movedGroup =
                FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().console);
            ASSERT_TRUE(movedGroup.has_value());
            EXPECT_FLOAT_EQ(NodeRect(committed.Unwrap(), *movedGroup).width, expectedWidth);
        }
    }
}

TEST(EditorWorkspaceSession, SideDockDisablesBothEdgesWhenMinimumsCannotFit) {
    constexpr ::duct::editor::workspace::LogicalRect kTooNarrowWorkspace{
        .x = 0.0F,
        .y = 0.0F,
        .width = 750.0F,
        .height = 900.0F,
    };
    for (const auto scope : {SceneDockScope::Local, SceneDockScope::Outer}) {
        for (const auto edge : {SceneDockEdge::Left, SceneDockEdge::Right}) {
            SCOPED_TRACE(static_cast<int>(scope));
            SCOPED_TRACE(static_cast<int>(edge));
            auto registry = MakeProductSizedRegistry();
            auto state = BuildUtilityWorkspace();
            state.anchors.leftSideRememberedWidth = 340.0F;
            state.anchors.rightSideRememberedWidth = 340.0F;
            const auto sourceGroup = *state.anchors.bottomStrip.root;
            const auto geometry = SolveGeometry(state, registry, kTooNarrowWorkspace);
            ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
            auto session =
                std::move(::duct::editor::workspace::Session::Create(std::move(state), registry))
                    .Unwrap();

            ASSERT_TRUE(session
                            .PressPaneTab({.pane = ScenePaneKeys().console,
                                           .sourcePaneGroup = sourceGroup,
                                           .pointer = {},
                                           .dragThreshold = 1.0F,
                                           .baseRevision = 0})
                            .IsOk());
            ASSERT_TRUE(
                session
                    .MovePaneTab({.pointer = EdgeTargetPoint(geometry.Unwrap(), scope, edge),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
            const auto* feedback = session.Feedback().PaneTabGesture();
            ASSERT_NE(feedback, nullptr);
            const auto target =
                std::ranges::find_if(feedback->dockTargets, [&](const auto& candidate) {
                    const auto* edgeTarget = std::get_if<SceneDockEdgeTarget>(&candidate.target);
                    return edgeTarget != nullptr && edgeTarget->scope == scope &&
                           edgeTarget->edge == edge;
                });
            ASSERT_NE(target, feedback->dockTargets.end());
            EXPECT_FALSE(target->enabled);
            EXPECT_FALSE(feedback->preview.has_value());
            ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());
            EXPECT_EQ(session.Revision(), 0U);
        }
    }
}

TEST(EditorWorkspaceSession, BottomStripGroupRoundTripsThroughOuterLeft) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto sourceGroup = *state.anchors.bottomStrip.root;
    state.anchors.bottomStrip.coverage = BottomStripCoverage::Full;
    state.anchors.bottomStrip.collapsed = true;
    const float rememberedHeight = state.anchors.bottomStrip.rememberedHeight;
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                         .pointer = {.x = 0.0F, .y = 0.0F},
                                         .dragThreshold = 1.0F,
                                         .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(
        session
            .MovePaneGroupDrag({.pointer = EdgeTargetPoint(geometry.Unwrap(), SceneDockScope::Outer,
                                                           SceneDockEdge::Left),
                                .acceptedRevision = 0},
                               &geometry.Unwrap())
            .IsOk());
    ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = 0}).IsOk());

    ASSERT_TRUE(session.AcceptedState().anchors.leftSideRoot.has_value());
    EXPECT_FALSE(session.AcceptedState().anchors.bottomStrip.root.has_value());
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.coverage,
              BottomStripCoverage::MainAndRight);
    EXPECT_TRUE(session.AcceptedState().anchors.bottomStrip.collapsed);
    EXPECT_FLOAT_EQ(session.AcceptedState().anchors.bottomStrip.rememberedHeight, rememberedHeight);

    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto leftGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser);
    ASSERT_TRUE(leftGroup.has_value());
    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = *leftGroup,
                                         .pointer = {.x = 0.0F, .y = 0.0F},
                                         .dragThreshold = 1.0F,
                                         .baseRevision = 1})
                    .IsOk());
    ASSERT_TRUE(
        session
            .MovePaneGroupDrag({.pointer = EdgeTargetPoint(geometry.Unwrap(), SceneDockScope::Outer,
                                                           SceneDockEdge::Bottom),
                                .acceptedRevision = 1},
                               &geometry.Unwrap())
            .IsOk());
    ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = 1}).IsOk());

    EXPECT_FALSE(session.AcceptedState().anchors.leftSideRoot.has_value());
    ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.root.has_value());
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.coverage,
              BottomStripCoverage::MainAndRight);
    EXPECT_TRUE(session.AcceptedState().anchors.bottomStrip.collapsed);
    EXPECT_FLOAT_EQ(session.AcceptedState().anchors.bottomStrip.rememberedHeight, rememberedHeight);
    EXPECT_TRUE(
        ::duct::editor::workspace::ValidateAcceptedState(session.AcceptedState(), registry).IsOk());
}

TEST(EditorWorkspaceSession, SingleUtilityPaneReturnsToBottomStrip) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto sourceGroup = *state.anchors.bottomStrip.root;
    const auto coverage = state.anchors.bottomStrip.coverage;
    const float height = state.anchors.bottomStrip.rememberedHeight;
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                         .pointer = {},
                                         .dragThreshold = 1.0F,
                                         .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(
        session
            .MovePaneGroupDrag({.pointer = EdgeTargetPoint(geometry.Unwrap(), SceneDockScope::Outer,
                                                           SceneDockEdge::Left),
                                .acceptedRevision = 0},
                               &geometry.Unwrap())
            .IsOk());
    ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = 0}).IsOk());
    ASSERT_FALSE(session.AcceptedState().anchors.bottomStrip.root.has_value());

    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto leftGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().console);
    ASSERT_TRUE(leftGroup.has_value());
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().console,
                                   .sourcePaneGroup = *leftGroup,
                                   .pointer = {},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 1})
                    .IsOk());
    ASSERT_TRUE(
        session
            .MovePaneTab({.pointer = EdgeTargetPoint(geometry.Unwrap(), SceneDockScope::Outer,
                                                     SceneDockEdge::Bottom),
                          .acceptedRevision = 1},
                         &geometry.Unwrap())
            .IsOk());
    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 1}, &geometry.Unwrap()).IsOk());

    const auto& accepted = session.AcceptedState();
    ASSERT_TRUE(accepted.anchors.bottomStrip.root.has_value());
    const auto bottomGroup = FindPaneGroupContaining(accepted.layout, ScenePaneKeys().console);
    ASSERT_TRUE(bottomGroup.has_value());
    EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                    accepted.layout, *accepted.anchors.bottomStrip.root, *bottomGroup)
                    .Unwrap());
    ASSERT_TRUE(accepted.anchors.leftSideRoot.has_value());
    EXPECT_FALSE(::duct::editor::workspace::SubtreeContainsNode(
                     accepted.layout, *accepted.anchors.leftSideRoot, *bottomGroup)
                     .Unwrap());
    EXPECT_EQ(accepted.anchors.bottomStrip.coverage,
              ExpectedOuterCoverage(coverage, SceneDockEdge::Left));
    EXPECT_FLOAT_EQ(accepted.anchors.bottomStrip.rememberedHeight, height);
    EXPECT_TRUE(::duct::editor::workspace::ValidateAcceptedState(accepted, registry).IsOk());
}

TEST(EditorWorkspaceSession, HostShowsStableLocalAndOuterChoices) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto inspectorGroup = FindPaneGroupContaining(state.layout, ScenePaneKeys().inspector);
    ASSERT_TRUE(inspectorGroup.has_value());
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().inspector,
                                   .sourcePaneGroup = *inspectorGroup,
                                   .pointer = {},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = Center(geometry.Unwrap().scopes.viewportDockHost),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());

    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_EQ(feedback->dockTargets.size(), 6U);
    const auto enabled = [&](SceneDockScope scope, SceneDockEdge edge) {
        const auto found = std::ranges::find_if(feedback->dockTargets, [&](const auto& target) {
            const auto* candidate = std::get_if<SceneDockEdgeTarget>(&target.target);
            return candidate != nullptr && candidate->scope == scope && candidate->edge == edge;
        });
        EXPECT_NE(found, feedback->dockTargets.end());
        return found != feedback->dockTargets.end() && found->enabled;
    };
    EXPECT_TRUE(enabled(SceneDockScope::Local, SceneDockEdge::Bottom));
    EXPECT_TRUE(enabled(SceneDockScope::Outer, SceneDockEdge::Left));
    EXPECT_FALSE(enabled(SceneDockScope::Outer, SceneDockEdge::Right));
    EXPECT_FALSE(enabled(SceneDockScope::Outer, SceneDockEdge::Bottom));
}

TEST(EditorWorkspaceSession, LocalAndOuterSidesShareRememberedWidths) {
    for (const auto edge : {SceneDockEdge::Left, SceneDockEdge::Right}) {
        SCOPED_TRACE(static_cast<int>(edge));
        auto registry = MakePaneRegistry({
            {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
            {.key = "test.scene.console", .category = PaneCategory::Utility},
            {.key = "test.scene.output", .category = PaneCategory::Utility},
        });
        const float expectedWidth = edge == SceneDockEdge::Left ? 300.0F : 360.0F;

        auto localState = BuildUtilityWorkspace();
        auto localGeometry = SolveGeometry(localState, registry);
        ASSERT_TRUE(localGeometry.IsOk()) << localGeometry.GetError().Message();
        const auto localSource = *localState.anchors.bottomStrip.root;
        auto localSessionResult =
            ::duct::editor::workspace::Session::Create(std::move(localState), registry);
        ASSERT_TRUE(localSessionResult.IsOk()) << localSessionResult.GetError().Message();
        auto localSession = std::move(localSessionResult).Unwrap();
        ASSERT_TRUE(localSession
                        .PressPaneTab({.pane = ScenePaneKeys().assetBrowser,
                                       .sourcePaneGroup = localSource,
                                       .pointer = {},
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 0})
                        .IsOk());
        ASSERT_TRUE(localSession
                        .MovePaneTab({.pointer = EdgeTargetPoint(localGeometry.Unwrap(),
                                                                 SceneDockScope::Local, edge),
                                      .acceptedRevision = 0},
                                     &localGeometry.Unwrap())
                        .IsOk());
        const auto* localFeedback = localSession.Feedback().PaneTabGesture();
        ASSERT_NE(localFeedback, nullptr);
        ASSERT_TRUE(localFeedback->preview.has_value());
        EXPECT_FLOAT_EQ(localFeedback->preview->incomingRect.width, expectedWidth);
        ASSERT_TRUE(
            localSession.ReleasePaneTab({.baseRevision = 0}, &localGeometry.Unwrap()).IsOk());
        const auto localPane = FindPaneGroupContaining(localSession.AcceptedState().layout,
                                                       ScenePaneKeys().assetBrowser);
        ASSERT_TRUE(localPane.has_value());
        const auto committedLocal = SolveGeometry(localSession.AcceptedState(), registry);
        ASSERT_TRUE(committedLocal.IsOk()) << committedLocal.GetError().Message();
        EXPECT_FLOAT_EQ(NodeRect(committedLocal.Unwrap(), *localPane).width, expectedWidth);

        auto outerState = BuildUtilityWorkspace();
        auto outerGeometry = SolveGeometry(outerState, registry);
        ASSERT_TRUE(outerGeometry.IsOk()) << outerGeometry.GetError().Message();
        const auto outerSource = *outerState.anchors.bottomStrip.root;
        auto outerSessionResult =
            ::duct::editor::workspace::Session::Create(std::move(outerState), registry);
        ASSERT_TRUE(outerSessionResult.IsOk()) << outerSessionResult.GetError().Message();
        auto outerSession = std::move(outerSessionResult).Unwrap();
        ASSERT_TRUE(outerSession
                        .PressPaneTab({.pane = ScenePaneKeys().assetBrowser,
                                       .sourcePaneGroup = outerSource,
                                       .pointer = {},
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 0})
                        .IsOk());
        ASSERT_TRUE(outerSession
                        .MovePaneTab({.pointer = EdgeTargetPoint(outerGeometry.Unwrap(),
                                                                 SceneDockScope::Outer, edge),
                                      .acceptedRevision = 0},
                                     &outerGeometry.Unwrap())
                        .IsOk());
        const auto* outerFeedback = outerSession.Feedback().PaneTabGesture();
        ASSERT_NE(outerFeedback, nullptr);
        ASSERT_TRUE(outerFeedback->preview.has_value());
        EXPECT_FLOAT_EQ(outerFeedback->preview->affectedRect.width, expectedWidth);
        ASSERT_TRUE(
            outerSession.ReleasePaneTab({.baseRevision = 0}, &outerGeometry.Unwrap()).IsOk());
        const auto committedOuter = SolveGeometry(outerSession.AcceptedState(), registry);
        ASSERT_TRUE(committedOuter.IsOk()) << committedOuter.GetError().Message();
        const auto& side = edge == SceneDockEdge::Left ? committedOuter.Unwrap().scopes.leftSide
                                                       : committedOuter.Unwrap().scopes.rightSide;
        ASSERT_TRUE(side.has_value());
        EXPECT_FLOAT_EQ(side->width, expectedWidth);
    }
}

TEST(EditorWorkspaceSession, LocalSideResizePersistsAcrossOuterDock) {
    for (const auto edge : {SceneDockEdge::Left, SceneDockEdge::Right}) {
        SCOPED_TRACE(static_cast<int>(edge));
        auto registry = MakePaneRegistry({
            {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
            {.key = "test.scene.console", .category = PaneCategory::Utility},
            {.key = "test.scene.output", .category = PaneCategory::Utility},
        });
        auto state = BuildUtilityWorkspace();
        const auto uiScale = duct::test::MakeLayoutScale(duct::ui_runtime::UserScale::Percent150);
        auto geometry = SolveGeometry(
            state, registry, {.x = 0.0F, .y = 0.0F, .width = 2400.0F, .height = 1350.0F}, uiScale);
        ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
        const auto source = *state.anchors.bottomStrip.root;
        auto session =
            std::move(::duct::editor::workspace::Session::Create(std::move(state), registry))
                .Unwrap();

        ASSERT_TRUE(session
                        .PressPaneTab({.pane = ScenePaneKeys().assetBrowser,
                                       .sourcePaneGroup = source,
                                       .pointer = {},
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 0})
                        .IsOk());
        ASSERT_TRUE(session
                        .MovePaneTab({.pointer = EdgeTargetPoint(geometry.Unwrap(),
                                                                 SceneDockScope::Local, edge),
                                      .acceptedRevision = 0},
                                     &geometry.Unwrap())
                        .IsOk());
        ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());

        geometry =
            SolveGeometry(session.AcceptedState(), registry,
                          {.x = 0.0F, .y = 0.0F, .width = 2400.0F, .height = 1350.0F}, uiScale);
        ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
        const auto localSplit = session.AcceptedState().anchors.mainWorkAreaRoot;
        const auto splitRect = NodeRect(geometry.Unwrap(), localSplit);
        constexpr float kRememberedWidth = 420.0F;
        const float resizedWidth = kRememberedWidth * uiScale.Value();
        const auto pressPointer = Center(SplitterRect(geometry.Unwrap(), localSplit));
        const auto localGroup =
            FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser);
        ASSERT_TRUE(localGroup.has_value());
        const float currentWidth = NodeRect(geometry.Unwrap(), *localGroup).width;
        const float widthDelta = resizedWidth - currentWidth;
        const float pointerX =
            pressPointer.x + (edge == SceneDockEdge::Left ? widthDelta : -widthDelta);
        ASSERT_TRUE(session
                        .PressResize({.target =
                                          ::duct::editor::workspace::TreeSplitterTarget{
                                              .splitNode = localSplit},
                                      .pointer = pressPointer,
                                      .baseRevision = 1,
                                      .geometryGeneration = 2},
                                     geometry.Unwrap())
                        .IsOk());
        ASSERT_TRUE(
            session
                .MoveResize({.pointer = {.x = pointerX, .y = splitRect.y + splitRect.height * 0.5F},
                             .acceptedRevision = 1,
                             .geometryGeneration = 2})
                .IsOk());
        session.ReleaseResize({.acceptedRevision = 2});

        const auto& resizedAnchors = session.AcceptedState().anchors;
        const float remembered = edge == SceneDockEdge::Left
                                     ? resizedAnchors.leftSideRememberedWidth
                                     : resizedAnchors.rightSideRememberedWidth;
        EXPECT_FLOAT_EQ(remembered, kRememberedWidth);
        const auto snapshot = session.CreatePersistenceSnapshot();
        EXPECT_FLOAT_EQ(edge == SceneDockEdge::Left
                            ? snapshot.acceptedState.anchors.leftSideRememberedWidth
                            : snapshot.acceptedState.anchors.rightSideRememberedWidth,
                        kRememberedWidth);

        geometry =
            SolveGeometry(session.AcceptedState(), registry,
                          {.x = 0.0F, .y = 0.0F, .width = 2400.0F, .height = 1350.0F}, uiScale);
        ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
        const auto resizedLocalGroup =
            FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser);
        ASSERT_TRUE(resizedLocalGroup.has_value());
        ASSERT_TRUE(session
                        .PressPaneTab({.pane = ScenePaneKeys().assetBrowser,
                                       .sourcePaneGroup = *resizedLocalGroup,
                                       .pointer = {},
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 2})
                        .IsOk());
        ASSERT_TRUE(session
                        .MovePaneTab({.pointer = EdgeTargetPoint(geometry.Unwrap(),
                                                                 SceneDockScope::Outer, edge),
                                      .acceptedRevision = 2},
                                     &geometry.Unwrap())
                        .IsOk());
        ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 2}, &geometry.Unwrap()).IsOk());

        const auto committed =
            SolveGeometry(session.AcceptedState(), registry,
                          {.x = 0.0F, .y = 0.0F, .width = 2400.0F, .height = 1350.0F}, uiScale);
        ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
        const auto& side = edge == SceneDockEdge::Left ? committed.Unwrap().scopes.leftSide
                                                       : committed.Unwrap().scopes.rightSide;
        ASSERT_TRUE(side.has_value());
        EXPECT_FLOAT_EQ(side->width, resizedWidth);
    }
}

TEST(EditorWorkspaceSession, OuterSideDockAtomicallyUpdatesAllCoverageStates) {
    for (const auto edge : {SceneDockEdge::Left, SceneDockEdge::Right}) {
        for (const auto coverage : kBottomStripCoverages) {
            SCOPED_TRACE(static_cast<int>(edge));
            SCOPED_TRACE(static_cast<int>(coverage));
            auto registry = MakePaneRegistry({
                {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
                {.key = "test.scene.console", .category = PaneCategory::Utility},
                {.key = "test.scene.output", .category = PaneCategory::Utility},
            });
            auto state = BuildUtilityWorkspace();
            state.anchors.bottomStrip.coverage = coverage;
            const auto geometry = SolveGeometry(state, registry);
            ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
            const auto source = *state.anchors.bottomStrip.root;
            auto sessionResult =
                ::duct::editor::workspace::Session::Create(std::move(state), registry);
            ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
            auto session = std::move(sessionResult).Unwrap();

            ASSERT_TRUE(session
                            .PressPaneTab({.pane = ScenePaneKeys().assetBrowser,
                                           .sourcePaneGroup = source,
                                           .pointer = {},
                                           .dragThreshold = 1.0F,
                                           .baseRevision = 0})
                            .IsOk());
            ASSERT_TRUE(session
                            .MovePaneTab({.pointer = EdgeTargetPoint(geometry.Unwrap(),
                                                                     SceneDockScope::Outer, edge),
                                          .acceptedRevision = 0},
                                         &geometry.Unwrap())
                            .IsOk());
            const auto* feedback = session.Feedback().PaneTabGesture();
            ASSERT_NE(feedback, nullptr);
            ASSERT_TRUE(feedback->preview.has_value());
            ASSERT_TRUE(feedback->preview->bottomStripRect.has_value());
            const auto previewBottom = *feedback->preview->bottomStripRect;
            ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());

            const auto expectedCoverage = ExpectedOuterCoverage(coverage, edge);
            EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.coverage, expectedCoverage);
            const auto committed = SolveGeometry(session.AcceptedState(), registry);
            ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
            ASSERT_TRUE(committed.Unwrap().scopes.bottomStrip.has_value());
            ExpectSameRect(previewBottom, *committed.Unwrap().scopes.bottomStrip);
        }
    }
}

TEST(EditorWorkspaceSession, OuterGroupDockUpdatesDormantCoverage) {
    for (const auto edge : {SceneDockEdge::Left, SceneDockEdge::Right}) {
        for (const auto coverage : kBottomStripCoverages) {
            SCOPED_TRACE(static_cast<int>(edge));
            SCOPED_TRACE(static_cast<int>(coverage));
            auto registry = MakePaneRegistry({
                {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
                {.key = "test.scene.console", .category = PaneCategory::Utility},
                {.key = "test.scene.output", .category = PaneCategory::Utility},
            });
            auto state = BuildUtilityWorkspace();
            state.anchors.bottomStrip.coverage = coverage;
            state.anchors.bottomStrip.collapsed = true;
            const float rememberedHeight = state.anchors.bottomStrip.rememberedHeight;
            const auto geometry = SolveGeometry(state, registry);
            ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
            const auto source = *state.anchors.bottomStrip.root;
            auto sessionResult =
                ::duct::editor::workspace::Session::Create(std::move(state), registry);
            ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
            auto session = std::move(sessionResult).Unwrap();

            ASSERT_TRUE(session
                            .PressPaneGroupDrag({.sourcePaneGroup = source,
                                                 .pointer = {},
                                                 .dragThreshold = 1.0F,
                                                 .baseRevision = 0})
                            .IsOk());
            ASSERT_TRUE(session
                            .MovePaneGroupDrag({.pointer = EdgeTargetPoint(
                                                    geometry.Unwrap(), SceneDockScope::Outer, edge),
                                                .acceptedRevision = 0},
                                               &geometry.Unwrap())
                            .IsOk());
            ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = 0}).IsOk());

            EXPECT_FALSE(session.AcceptedState().anchors.bottomStrip.root.has_value());
            EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.coverage,
                      ExpectedOuterCoverage(coverage, edge));
            EXPECT_TRUE(session.AcceptedState().anchors.bottomStrip.collapsed);
            EXPECT_FLOAT_EQ(session.AcceptedState().anchors.bottomStrip.rememberedHeight,
                            rememberedHeight);
        }
    }
}

TEST(EditorWorkspaceSession, ExplicitCoverageGestureOverridesEarlierOuterDock) {
    auto registry = MakePaneRegistry({
        {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
        {.key = "test.scene.console", .category = PaneCategory::Utility},
        {.key = "test.scene.output", .category = PaneCategory::Utility},
    });
    auto state = BuildUtilityWorkspace();
    state.anchors.bottomStrip.coverage = BottomStripCoverage::Full;
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto source = *state.anchors.bottomStrip.root;
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().assetBrowser,
                                   .sourcePaneGroup = source,
                                   .pointer = {},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(
        session
            .MovePaneTab({.pointer = EdgeTargetPoint(geometry.Unwrap(), SceneDockScope::Outer,
                                                     SceneDockEdge::Left),
                          .acceptedRevision = 0},
                         &geometry.Unwrap())
            .IsOk());
    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.coverage,
              BottomStripCoverage::MainAndRight);

    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    ASSERT_TRUE(geometry.Unwrap().scopes.bottomStripSpanGrip.has_value());
    const auto targets = ::duct::editor::workspace::ResolveBottomStripCoverageTargets(
        geometry.Unwrap(), kBottomStripCoverages);
    ASSERT_TRUE(targets.IsOk()) << targets.GetError().Message();
    const auto full =
        std::ranges::find(targets.Unwrap(), BottomStripCoverage::Full,
                          &::duct::editor::workspace::BottomStripCoverageTargetGeometry::coverage);
    ASSERT_NE(full, targets.Unwrap().end());
    ASSERT_TRUE(session
                    .PressBottomStripSpanGrip(
                        {.pointer = Center(*geometry.Unwrap().scopes.bottomStripSpanGrip),
                         .dragThreshold = 1.0F,
                         .baseRevision = 1})
                    .IsOk());
    ASSERT_TRUE(session
                    .MoveBottomStripSpanGrip({.pointer = Center(full->hitRect),
                                              .acceptedRevision = 1,
                                              .frameDeltaSeconds = 0.3F},
                                             geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session.ReleaseBottomStripSpanGrip({.baseRevision = 1}).IsOk());

    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip.coverage, BottomStripCoverage::Full);
    EXPECT_TRUE(session.AcceptedState().anchors.leftSideRoot.has_value());
}

TEST(EditorWorkspaceSession, PanelViewportDockStaysLocalAndPreservesOuterContainers) {
    for (const auto placement :
         {SceneDockPlacement::Left, SceneDockPlacement::Right, SceneDockPlacement::Bottom}) {
        auto registry = MakeScenePaneRegistry();
        auto state = BuildDefaultWorkspace(registry);
        const auto sourceGroup = FindPaneGroupContaining(state.layout, ScenePaneKeys().hierarchy);
        ASSERT_TRUE(sourceGroup.has_value());
        ASSERT_TRUE(state.anchors.bottomStrip.root.has_value());
        const auto originalBottomCoverage = state.anchors.bottomStrip.coverage;
        const float originalBottomHeight = state.anchors.bottomStrip.rememberedHeight;
        const auto geometry = SolveGeometry(state, registry);
        ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
        auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
        ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
        auto session = std::move(sessionResult).Unwrap();

        ASSERT_TRUE(session
                        .PressPaneTab({.pane = ScenePaneKeys().hierarchy,
                                       .sourcePaneGroup = *sourceGroup,
                                       .pointer = {.x = 0.0F, .y = 0.0F},
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 0})
                        .IsOk());
        ASSERT_TRUE(session
                        .MovePaneTab({.pointer = LocalTargetPoint(geometry.Unwrap(), placement),
                                      .acceptedRevision = 0},
                                     &geometry.Unwrap())
                        .IsOk());
        ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());

        const auto& accepted = session.AcceptedState();
        const auto hierarchyGroup =
            FindPaneGroupContaining(accepted.layout, ScenePaneKeys().hierarchy);
        const auto inspectorGroup =
            FindPaneGroupContaining(accepted.layout, ScenePaneKeys().inspector);
        ASSERT_TRUE(hierarchyGroup.has_value());
        ASSERT_TRUE(inspectorGroup.has_value());
        ASSERT_TRUE(accepted.anchors.rightSideRoot.has_value());
        EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                        accepted.layout, accepted.anchors.mainWorkAreaRoot, *hierarchyGroup)
                        .Unwrap());
        EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                        accepted.layout, *accepted.anchors.rightSideRoot, *inspectorGroup)
                        .Unwrap());
        EXPECT_FALSE(::duct::editor::workspace::SubtreeContainsNode(
                         accepted.layout, accepted.anchors.mainWorkAreaRoot, *inspectorGroup)
                         .Unwrap());
        ASSERT_TRUE(accepted.anchors.bottomStrip.root.has_value());
        EXPECT_EQ(accepted.anchors.bottomStrip.coverage, originalBottomCoverage);
        EXPECT_FLOAT_EQ(accepted.anchors.bottomStrip.rememberedHeight, originalBottomHeight);
        for (const auto& utility :
             {ScenePaneKeys().assetBrowser, ScenePaneKeys().console, ScenePaneKeys().output}) {
            const auto utilityGroup = FindPaneGroupContaining(accepted.layout, utility);
            ASSERT_TRUE(utilityGroup.has_value());
            EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                            accepted.layout, *accepted.anchors.bottomStrip.root, *utilityGroup)
                            .Unwrap());
        }
    }
}

TEST(EditorWorkspaceSession, NarrowLocalPaneBorrowsAlignedSpaceForEqualSplit) {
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
                                        .ratio = 0.15F});
    const auto sourceGroup = FindPaneGroupContaining(state.layout, ScenePaneKeys().inspector);
    ASSERT_TRUE(sourceGroup.has_value());
    ASSERT_TRUE(state.anchors.bottomStrip.root.has_value());
    const auto originalBottomCoverage = state.anchors.bottomStrip.coverage;
    const float originalBottomHeight = state.anchors.bottomStrip.rememberedHeight;
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto initialLocalRect = NodeRect(geometry.Unwrap(), localGroup);
    ASSERT_LT(initialLocalRect.width, 444.0F);
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().inspector,
                                   .sourcePaneGroup = *sourceGroup,
                                   .pointer = {.x = 0.0F, .y = 0.0F},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = PaneTargetPoint(geometry.Unwrap(), localGroup,
                                                             SceneDockPlacement::Right),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_TRUE(feedback->highlightedTarget.has_value());
    ASSERT_TRUE(feedback->preview.has_value());
    EXPECT_GT(feedback->preview->affectedRect.width, initialLocalRect.width);
    EXPECT_FALSE(feedback->preview->neighborRects.empty());
    EXPECT_FALSE(feedback->preview->splitterRects.empty());
    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());

    const auto& accepted = session.AcceptedState();
    const auto committedLocal = FindPaneGroupContaining(accepted.layout, localPane);
    const auto committedInspector =
        FindPaneGroupContaining(accepted.layout, ScenePaneKeys().inspector);
    const auto hierarchyGroup = FindPaneGroupContaining(accepted.layout, ScenePaneKeys().hierarchy);
    ASSERT_TRUE(committedLocal.has_value());
    ASSERT_TRUE(committedInspector.has_value());
    ASSERT_TRUE(hierarchyGroup.has_value());
    ASSERT_TRUE(accepted.anchors.rightSideRoot.has_value());
    EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                    accepted.layout, accepted.anchors.mainWorkAreaRoot, *committedLocal)
                    .Unwrap());
    EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                    accepted.layout, accepted.anchors.mainWorkAreaRoot, *committedInspector)
                    .Unwrap());
    EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                    accepted.layout, *accepted.anchors.rightSideRoot, *hierarchyGroup)
                    .Unwrap());
    ASSERT_TRUE(accepted.anchors.bottomStrip.root.has_value());
    EXPECT_EQ(accepted.anchors.bottomStrip.coverage, originalBottomCoverage);
    EXPECT_FLOAT_EQ(accepted.anchors.bottomStrip.rememberedHeight, originalBottomHeight);

    const auto committedGeometry = SolveGeometry(accepted, registry);
    ASSERT_TRUE(committedGeometry.IsOk()) << committedGeometry.GetError().Message();
    EXPECT_NEAR(NodeRect(committedGeometry.Unwrap(), *committedLocal).width,
                NodeRect(committedGeometry.Unwrap(), *committedInspector).width, 0.01F);
}

TEST(EditorWorkspaceSession, PaneSplitBorrowsFromOuterSideWhenViewportIsAtMinimum) {
    constexpr ::duct::editor::workspace::LogicalRect kWorkspace{
        .x = 0.0F,
        .y = 0.0F,
        .width = 1696.0F,
        .height = 900.0F,
    };
    auto registry = MakeProductSizedRegistry();
    auto state = BuildConcurrentRightWorkspace();
    const auto source = FindPaneGroupContaining(state.layout, ScenePaneKeys().output);
    ASSERT_TRUE(source.has_value());
    const auto geometry = SolveGeometry(state, registry, kWorkspace);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto viewportBefore = NodeRect(geometry.Unwrap(), state.anchors.viewportLeaf);
    ASSERT_FLOAT_EQ(viewportBefore.width, 640.0F);
    ASSERT_TRUE(geometry.Unwrap().scopes.rightSide.has_value());
    ASSERT_GT(geometry.Unwrap().scopes.rightSide->width, 280.0F);

    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().output,
                                   .sourcePaneGroup = *source,
                                   .pointer = {},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = PaneTargetPoint(geometry.Unwrap(), *source,
                                                             SceneDockPlacement::Right),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_TRUE(feedback->highlightedTarget.has_value());
    ASSERT_TRUE(feedback->preview.has_value());
    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());

    const auto committed = SolveGeometry(session.AcceptedState(), registry, kWorkspace);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    const auto output =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().output);
    const auto remaining =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser);
    ASSERT_TRUE(output.has_value());
    ASSERT_TRUE(remaining.has_value());
    EXPECT_FLOAT_EQ(NodeRect(committed.Unwrap(), *output).width, 280.0F);
    EXPECT_FLOAT_EQ(NodeRect(committed.Unwrap(), *remaining).width, 360.0F);
    ASSERT_TRUE(committed.Unwrap().scopes.rightSide.has_value());
    EXPECT_GE(committed.Unwrap().scopes.rightSide->width, 280.0F);
    EXPECT_LT(committed.Unwrap().scopes.rightSide->width,
              geometry.Unwrap().scopes.rightSide->width);
}

TEST(EditorWorkspaceSession, OuterLeftPaneSplitBorrowsWorkspaceCapacitySymmetrically) {
    constexpr ::duct::editor::workspace::LogicalRect kWorkspace{
        .x = 0.0F,
        .y = 0.0F,
        .width = 1696.0F,
        .height = 900.0F,
    };
    for (const auto placement : {SceneDockPlacement::Left, SceneDockPlacement::Right}) {
        SCOPED_TRACE(static_cast<int>(placement));
        auto registry = MakeProductSizedRegistry();
        ::duct::editor::workspace::AcceptedState state;
        state.anchors.viewportLeaf =
            AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
        state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
        const auto sourceGroup = AddNode(
            state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                    .tabs = {ScenePaneKeys().assetBrowser, ScenePaneKeys().console,
                                             ScenePaneKeys().output},
                                    .activePane = ScenePaneKeys().output});
        state.anchors.leftSideRoot = sourceGroup;
        state.anchors.rightSideRoot =
            AddNode(state.layout.nodes,
                    ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().inspector},
                                                         .activePane = ScenePaneKeys().inspector});
        state.anchors.leftSideRememberedWidth = 520.0F;
        state.anchors.rightSideRememberedWidth = 500.0F;
        state.anchors.bottomStrip.rememberedHeight = 220.0F;
        const auto geometry = SolveGeometry(state, registry, kWorkspace);
        ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
        ASSERT_TRUE(geometry.Unwrap().scopes.leftSide.has_value());
        ASSERT_LT(geometry.Unwrap().scopes.leftSide->width, 724.0F);
        auto session =
            std::move(::duct::editor::workspace::Session::Create(std::move(state), registry))
                .Unwrap();

        ASSERT_TRUE(session
                        .PressPaneTab({.pane = ScenePaneKeys().output,
                                       .sourcePaneGroup = sourceGroup,
                                       .pointer = {},
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 0})
                        .IsOk());
        ASSERT_TRUE(
            session
                .MovePaneTab({.pointer = PaneTargetPoint(geometry.Unwrap(), sourceGroup, placement),
                              .acceptedRevision = 0},
                             &geometry.Unwrap())
                .IsOk());
        const auto* feedback = session.Feedback().PaneTabGesture();
        ASSERT_NE(feedback, nullptr);
        ASSERT_TRUE(feedback->highlightedTarget.has_value());
        ASSERT_TRUE(feedback->preview.has_value());
        ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());

        const auto committed = SolveGeometry(session.AcceptedState(), registry, kWorkspace);
        ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
        const auto output =
            FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().output);
        const auto remaining =
            FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser);
        ASSERT_TRUE(output.has_value());
        ASSERT_TRUE(remaining.has_value());
        EXPECT_NEAR(NodeRect(committed.Unwrap(), *output).width,
                    NodeRect(committed.Unwrap(), *remaining).width, 0.01F);
        EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                        session.AcceptedState().layout,
                        *session.AcceptedState().anchors.leftSideRoot, *output)
                        .Unwrap());
    }
}

TEST(EditorWorkspaceSession, OuterSidePaneSplitsAreSymmetricForTabAndGroupDrags) {
    constexpr ::duct::editor::workspace::LogicalRect kWorkspace{
        .x = 0.0F,
        .y = 0.0F,
        .width = 1696.0F,
        .height = 900.0F,
    };
    for (const auto side : {SceneDockEdge::Left, SceneDockEdge::Right}) {
        for (const auto placement : {SceneDockPlacement::Left, SceneDockPlacement::Right}) {
            for (const bool moveGroup : {false, true}) {
                SCOPED_TRACE(static_cast<int>(side));
                SCOPED_TRACE(static_cast<int>(placement));
                SCOPED_TRACE(moveGroup);
                auto registry = MakeProductSizedRegistry();
                ::duct::editor::workspace::AcceptedState state;
                state.anchors.viewportLeaf =
                    AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
                state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
                const auto targetGroup =
                    AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                                    .tabs = {ScenePaneKeys().assetBrowser},
                                                    .activePane = ScenePaneKeys().assetBrowser});
                const auto oppositeGroup = AddNode(
                    state.layout.nodes,
                    ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().inspector},
                                                         .activePane = ScenePaneKeys().inspector});
                if (side == SceneDockEdge::Left) {
                    state.anchors.leftSideRoot = targetGroup;
                    state.anchors.rightSideRoot = oppositeGroup;
                } else {
                    state.anchors.leftSideRoot = oppositeGroup;
                    state.anchors.rightSideRoot = targetGroup;
                }
                const auto sourceGroup =
                    AddNode(state.layout.nodes,
                            ::duct::editor::workspace::PaneGroup{
                                .tabs = {ScenePaneKeys().console, ScenePaneKeys().output},
                                .activePane = ScenePaneKeys().output});
                state.anchors.bottomStrip.root = sourceGroup;
                state.anchors.leftSideRememberedWidth = 500.0F;
                state.anchors.rightSideRememberedWidth = 500.0F;
                state.anchors.bottomStrip.rememberedHeight = 220.0F;
                const auto geometry = SolveGeometry(state, registry, kWorkspace);
                ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
                auto session = std::move(::duct::editor::workspace::Session::Create(
                                             std::move(state), registry))
                                   .Unwrap();
                const auto targetPoint = PaneTargetPoint(geometry.Unwrap(), targetGroup, placement);

                if (moveGroup) {
                    ASSERT_TRUE(session
                                    .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                                         .pointer = {},
                                                         .dragThreshold = 1.0F,
                                                         .baseRevision = 0})
                                    .IsOk());
                    ASSERT_TRUE(
                        session
                            .MovePaneGroupDrag({.pointer = targetPoint, .acceptedRevision = 0},
                                               &geometry.Unwrap())
                            .IsOk());
                    const auto* feedback = session.Feedback().PaneGroupDragGesture();
                    ASSERT_NE(feedback, nullptr);
                    ASSERT_TRUE(feedback->highlightedTarget.has_value());
                    ASSERT_TRUE(feedback->preview.has_value());
                    ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = 0}).IsOk());
                } else {
                    ASSERT_TRUE(session
                                    .PressPaneTab({.pane = ScenePaneKeys().output,
                                                   .sourcePaneGroup = sourceGroup,
                                                   .pointer = {},
                                                   .dragThreshold = 1.0F,
                                                   .baseRevision = 0})
                                    .IsOk());
                    ASSERT_TRUE(session
                                    .MovePaneTab({.pointer = targetPoint, .acceptedRevision = 0},
                                                 &geometry.Unwrap())
                                    .IsOk());
                    const auto* feedback = session.Feedback().PaneTabGesture();
                    ASSERT_NE(feedback, nullptr);
                    ASSERT_TRUE(feedback->highlightedTarget.has_value());
                    ASSERT_TRUE(feedback->preview.has_value());
                    ASSERT_TRUE(
                        session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());
                }

                const auto committed = SolveGeometry(session.AcceptedState(), registry, kWorkspace);
                ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
                const auto incoming =
                    FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().output);
                const auto retained = FindPaneGroupContaining(session.AcceptedState().layout,
                                                              ScenePaneKeys().assetBrowser);
                ASSERT_TRUE(incoming.has_value());
                ASSERT_TRUE(retained.has_value());
                EXPECT_NEAR(NodeRect(committed.Unwrap(), *incoming).width,
                            NodeRect(committed.Unwrap(), *retained).width, 0.01F);
                const auto sideRoot = side == SceneDockEdge::Left
                                          ? session.AcceptedState().anchors.leftSideRoot
                                          : session.AcceptedState().anchors.rightSideRoot;
                ASSERT_TRUE(sideRoot.has_value());
                EXPECT_TRUE(::duct::editor::workspace::SubtreeContainsNode(
                                session.AcceptedState().layout, *sideRoot, *incoming)
                                .Unwrap());
            }
        }
    }
}

TEST(EditorWorkspaceSession, DockCandidateFaultCancelsGestureInsteadOfDisablingTarget) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(state.anchors.bottomStrip.root.has_value());
    const auto sourceGroup = *state.anchors.bottomStrip.root;
    const auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto invalidGeometry = geometry.Unwrap();
    invalidGeometry.scopes.workspace.width = std::numeric_limits<float>::quiet_NaN();
    auto session =
        std::move(::duct::editor::workspace::Session::Create(std::move(state), registry)).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().output,
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = {},
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    const auto moved = session.MovePaneTab(
        {.pointer = LocalTargetPoint(geometry.Unwrap(), SceneDockPlacement::Left),
         .acceptedRevision = 0},
        &invalidGeometry);

    EXPECT_TRUE(moved.IsErr());
    EXPECT_EQ(session.Feedback().PaneTabGesture(), nullptr);
    EXPECT_EQ(session.Revision(), 0U);
}

TEST(EditorWorkspaceSession, PaneSplitDisablesBothDirectionsWhenWorkspaceMinimumsCannotFit) {
    constexpr ::duct::editor::workspace::LogicalRect kWorkspace{
        .x = 0.0F,
        .y = 0.0F,
        .width = 1200.0F,
        .height = 900.0F,
    };
    for (const auto placement : {SceneDockPlacement::Left, SceneDockPlacement::Right}) {
        SCOPED_TRACE(static_cast<int>(placement));
        auto registry = MakeProductSizedRegistry();
        ::duct::editor::workspace::AcceptedState state;
        state.anchors.viewportLeaf =
            AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
        state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
        const auto sourceGroup = AddNode(
            state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                    .tabs = {ScenePaneKeys().assetBrowser, ScenePaneKeys().console,
                                             ScenePaneKeys().output},
                                    .activePane = ScenePaneKeys().output});
        state.anchors.leftSideRoot = sourceGroup;
        state.anchors.rightSideRoot =
            AddNode(state.layout.nodes,
                    ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().inspector},
                                                         .activePane = ScenePaneKeys().inspector});
        state.anchors.leftSideRememberedWidth = 360.0F;
        state.anchors.rightSideRememberedWidth = 360.0F;
        state.anchors.bottomStrip.rememberedHeight = 220.0F;
        const auto geometry =
            SolveGeometry(state, registry, kWorkspace, duct::test::MakeLayoutScale(),
                          workspace::SizeTier::EmergencyMinimum);
        ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
        auto session =
            std::move(::duct::editor::workspace::Session::Create(std::move(state), registry))
                .Unwrap();

        ASSERT_TRUE(session
                        .PressPaneTab({.pane = ScenePaneKeys().output,
                                       .sourcePaneGroup = sourceGroup,
                                       .pointer = {},
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 0})
                        .IsOk());
        ASSERT_TRUE(
            session
                .MovePaneTab({.pointer = PaneTargetPoint(geometry.Unwrap(), sourceGroup, placement),
                              .acceptedRevision = 0},
                             &geometry.Unwrap())
                .IsOk());
        const auto* feedback = session.Feedback().PaneTabGesture();
        ASSERT_NE(feedback, nullptr);
        const auto target = std::ranges::find_if(feedback->dockTargets, [&](const auto& item) {
            const auto* paneTarget = std::get_if<SceneDockPaneTarget>(&item.target);
            return paneTarget != nullptr && paneTarget->paneGroup == sourceGroup &&
                   paneTarget->placement == placement;
        });
        ASSERT_NE(target, feedback->dockTargets.end());
        EXPECT_FALSE(target->enabled);
        EXPECT_FALSE(feedback->highlightedTarget.has_value());
        EXPECT_FALSE(feedback->preview.has_value());
        ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = 0}, &geometry.Unwrap()).IsOk());
        EXPECT_EQ(session.Revision(), 0U);
    }
}

} // namespace duct::editor::workspace_session_test
