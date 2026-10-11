#include "editor-app/app/workspace/editor_workspace_session.h"

#include "editor-app/app/workspace/editor_workspace_layout_ops.h"
#include "editor_workspace_test_fixture.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <limits>

namespace {

using duct::Result;
using namespace duct::editor;
using namespace duct::editor::test;

[[nodiscard]] auto
SolveGeometry(const ::duct::editor::workspace::AcceptedState& state,
              const FrozenPaneRegistry& registry,
              ::duct::editor::workspace::LogicalRect workspaceRect = {.x = 0.0F,
                                                                      .y = 0.0F,
                                                                      .width = 1600.0F,
                                                                      .height = 900.0F},
              duct::ui_runtime::LayoutScale uiScale = duct::test::MakeLayoutScale(),
              workspace::SizeTier sizeTier = workspace::SizeTier::UsableMinimum)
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

[[nodiscard]] auto EdgeTargetPoint(const ::duct::editor::workspace::Geometry& geometry,
                                   SceneDockScope scope, SceneDockEdge edge)
    -> ::duct::editor::workspace::LogicalPoint {
    const std::array targets{SceneDockTarget{SceneDockEdgeTarget{.scope = scope, .edge = edge}}};
    auto resolved = ::duct::editor::workspace::ResolveDockTargets(geometry, targets);
    EXPECT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    const auto found = std::ranges::find(resolved.Unwrap(), targets.front(),
                                         &::duct::editor::workspace::DockTargetGeometry::target);
    EXPECT_NE(found, resolved.Unwrap().end());
    return Center(found->hitRect);
}

[[nodiscard]] auto LocalTargetPoint(const ::duct::editor::workspace::Geometry& geometry,
                                    SceneDockPlacement placement)
    -> ::duct::editor::workspace::LogicalPoint {
    if (placement == SceneDockPlacement::Left) {
        return EdgeTargetPoint(geometry, SceneDockScope::Local, SceneDockEdge::Left);
    }
    if (placement == SceneDockPlacement::Right) {
        return EdgeTargetPoint(geometry, SceneDockScope::Local, SceneDockEdge::Right);
    }
    return EdgeTargetPoint(geometry, SceneDockScope::Local, SceneDockEdge::Bottom);
}

[[nodiscard]] auto PaneTargetPoint(const ::duct::editor::workspace::Geometry& geometry,
                                   ::duct::editor::workspace::NodeId paneGroup,
                                   SceneDockPlacement placement)
    -> ::duct::editor::workspace::LogicalPoint {
    const std::array targets{
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Tab,
        }},
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Left,
        }},
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Right,
        }},
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Top,
        }},
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Bottom,
        }},
    };
    auto resolved = ::duct::editor::workspace::ResolveDockTargets(geometry, targets);
    EXPECT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    const auto found = std::ranges::find_if(resolved.Unwrap(), [&](const auto& target) {
        const auto* pane = std::get_if<SceneDockPaneTarget>(&target.target);
        return pane != nullptr && pane->paneGroup == paneGroup && pane->placement == placement;
    });
    EXPECT_NE(found, resolved.Unwrap().end());
    return Center(found->hitRect);
}

[[nodiscard]] auto NodeRect(const ::duct::editor::workspace::Geometry& geometry,
                            ::duct::editor::workspace::NodeId nodeId)
    -> ::duct::editor::workspace::LogicalRect {
    const auto found = std::ranges::find(geometry.tree.nodes, nodeId,
                                         &::duct::editor::workspace::NodeGeometry::nodeId);
    EXPECT_NE(found, geometry.tree.nodes.end());
    return found == geometry.tree.nodes.end() ? ::duct::editor::workspace::LogicalRect{}
                                              : found->rect;
}

[[nodiscard]] auto FindPaneGroupContaining(const ::duct::editor::workspace::Layout& layout,
                                           const PaneStableKey& pane)
    -> std::optional<::duct::editor::workspace::NodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<::duct::editor::workspace::PaneGroup>(&node.content);
        if (group != nullptr && std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return node.id;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto BuildUtilityWorkspace() -> ::duct::editor::workspace::AcceptedState {
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.bottomStrip.root = AddNode(
        state.layout.nodes,
        ::duct::editor::workspace::PaneGroup{
            .tabs = {ScenePaneKeys().assetBrowser, ScenePaneKeys().console, ScenePaneKeys().output},
            .activePane = ScenePaneKeys().assetBrowser});
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    return state;
}

[[nodiscard]] auto BuildConcurrentRightWorkspace() -> ::duct::editor::workspace::AcceptedState {
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    const auto utility = AddNode(
        state.layout.nodes,
        ::duct::editor::workspace::PaneGroup{
            .tabs = {ScenePaneKeys().assetBrowser, ScenePaneKeys().console, ScenePaneKeys().output},
            .activePane = ScenePaneKeys().console});
    state.anchors.mainWorkAreaRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = state.anchors.viewportLeaf,
                                        .second = utility,
                                        .ratio = 0.557F});
    state.anchors.rightSideRoot =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().inspector},
                                                     .activePane = ScenePaneKeys().inspector});
    const auto bottomPane = PaneKey("test.scene.bottom");
    state.anchors.bottomStrip.root =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {bottomPane},
                                                                         .activePane = bottomPane});
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 500.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    return state;
}

[[nodiscard]] auto SplitterRect(const ::duct::editor::workspace::Geometry& geometry,
                                ::duct::editor::workspace::NodeId splitNode)
    -> ::duct::editor::workspace::LogicalRect {
    const auto found = std::ranges::find(geometry.tree.splitters, splitNode,
                                         &::duct::editor::workspace::SplitterGeometry::splitNodeId);
    EXPECT_NE(found, geometry.tree.splitters.end());
    return found == geometry.tree.splitters.end() ? ::duct::editor::workspace::LogicalRect{}
                                                  : found->rect;
}

[[nodiscard]] auto MakeProductSizedRegistry() -> FrozenPaneRegistry {
    const auto keys = ScenePaneKeys();
    return MakePaneRegistry({
        {.key = keys.hierarchy.value,
         .category = PaneCategory::Panel,
         .sizeContract =
             {
                 .ideal = {.width = 320.0F, .height = 320.0F},
                 .usableMinimum = {.width = 240.0F, .height = 180.0F},
                 .emergencyMinimum = {.width = 180.0F, .height = 100.0F},
             }},
        {.key = keys.inspector.value,
         .category = PaneCategory::Panel,
         .sizeContract =
             {
                 .ideal = {.width = 340.0F, .height = 480.0F},
                 .usableMinimum = {.width = 280.0F, .height = 260.0F},
                 .emergencyMinimum = {.width = 220.0F, .height = 140.0F},
             }},
        {.key = keys.assetBrowser.value,
         .category = PaneCategory::Utility,
         .sizeContract =
             {
                 .ideal = {.width = 720.0F, .height = 320.0F},
                 .usableMinimum = {.width = 360.0F, .height = 220.0F},
                 .emergencyMinimum = {.width = 300.0F, .height = 140.0F},
             }},
        {.key = keys.console.value,
         .category = PaneCategory::Utility,
         .sizeContract =
             {
                 .ideal = {.width = 640.0F, .height = 260.0F},
                 .usableMinimum = {.width = 280.0F, .height = 160.0F},
                 .emergencyMinimum = {.width = 280.0F, .height = 120.0F},
             }},
        {.key = keys.output.value,
         .category = PaneCategory::Utility,
         .sizeContract =
             {
                 .ideal = {.width = 640.0F, .height = 260.0F},
                 .usableMinimum = {.width = 280.0F, .height = 160.0F},
                 .emergencyMinimum = {.width = 280.0F, .height = 120.0F},
             }},
        {.key = "test.scene.bottom",
         .category = PaneCategory::Utility,
         .sizeContract =
             {
                 .ideal = {.width = 640.0F, .height = 260.0F},
                 .usableMinimum = {.width = 280.0F, .height = 160.0F},
                 .emergencyMinimum = {.width = 280.0F, .height = 120.0F},
             }},
    });
}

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

void ExpectSameRect(const ::duct::editor::workspace::LogicalRect& actual,
                    const ::duct::editor::workspace::LogicalRect& expected) {
    EXPECT_FLOAT_EQ(actual.x, expected.x);
    EXPECT_FLOAT_EQ(actual.y, expected.y);
    EXPECT_FLOAT_EQ(actual.width, expected.width);
    EXPECT_FLOAT_EQ(actual.height, expected.height);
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

TEST(EditorWorkspaceSession, FloatingPaneRecoveryRoundTrips) {
    const auto plugin = PaneKey("test.plugin.panel");
    auto registry = MakePaneRegistry({
        {.key = "test.scene.hierarchy", .category = PaneCategory::Panel},
        {.key = "test.scene.inspector", .category = PaneCategory::Panel},
        {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
        {.key = "test.scene.console", .category = PaneCategory::Utility},
        {.key = "test.scene.output", .category = PaneCategory::Utility},
        {.key = plugin.value,
         .category = PaneCategory::Panel,
         .capabilities = PaneCapabilities::Close | PaneCapabilities::Tab | PaneCapabilities::Split |
                         PaneCapabilities::Float},
    });
    auto state = BuildDefaultWorkspace(registry);
    const auto floating =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {plugin}, .activePane = plugin});
    state.layout.floatingRoots.push_back(
        {.root = floating,
         .logicalRect = {.x = 80.0F, .y = 80.0F, .width = 320.0F, .height = 280.0F}});
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk());
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk());
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .ClosePane({.pane = plugin, .baseRevision = 0, .geometryGeneration = 1},
                               geometry.Unwrap())
                    .IsOk());
    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    ASSERT_EQ(session.AcceptedState().hidden.floatingGroups.size(), 1U);

    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk());
    const auto shown =
        session.ShowPane({.pane = plugin, .baseRevision = 1, .geometryGeneration = 2},
                         geometry.Unwrap(), ScenePaneKeys());
    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    EXPECT_TRUE(session.AcceptedState().hidden.floatingGroups.empty());
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    EXPECT_TRUE(FindPaneGroupContaining(session.AcceptedState().layout, plugin).has_value());
}

TEST(EditorWorkspaceSession, NativeFloatingCloseRecoversItsSplitTreeProgressively) {
    const auto firstPane = PaneKey("test.plugin.first");
    const auto secondPane = PaneKey("test.plugin.second");
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = firstPane.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = secondPane.value, .category = PaneCategory::Panel, .capabilities = floating},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto firstGroup =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {firstPane}, .activePane = firstPane});
    const auto secondGroup =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {secondPane},
                                                                         .activePane = secondPane});
    const auto floatingRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = firstGroup,
                                        .second = secondGroup,
                                        .ratio = 0.4F});
    state.layout.floatingRoots = {
        {.root = floatingRoot,
         .logicalRect = {.x = 240.0F, .y = 180.0F, .width = 720.0F, .height = 420.0F}},
    };
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto window = session.AcceptedState().layout.floatingRoots.front().windowId;

    ASSERT_TRUE(session.CloseFloatingWindow({.window = window, .baseRevision = 0}).IsOk());
    ASSERT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    ASSERT_EQ(session.AcceptedState().hidden.panes.size(), 2U);
    ASSERT_EQ(session.AcceptedState().hidden.floatingGroups.size(), 1U);

    auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    ASSERT_TRUE(session
                    .ShowPane({.pane = firstPane, .baseRevision = 1, .geometryGeneration = 1},
                              geometry.Unwrap(), ScenePaneKeys())
                    .IsOk());
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    const auto recoveredWindow = session.AcceptedState().layout.floatingRoots.front().windowId;
    EXPECT_TRUE(recoveredWindow.IsValid());
    EXPECT_TRUE(FindPaneGroupContaining(session.AcceptedState().layout, firstPane).has_value());
    EXPECT_FALSE(FindPaneGroupContaining(session.AcceptedState().layout, secondPane).has_value());

    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    ASSERT_TRUE(session
                    .ShowPane({.pane = secondPane, .baseRevision = 2, .geometryGeneration = 2},
                              geometry.Unwrap(), ScenePaneKeys())
                    .IsOk());

    ASSERT_TRUE(session.AcceptedState().hidden.panes.empty());
    ASSERT_TRUE(session.AcceptedState().hidden.floatingGroups.empty());
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().windowId, recoveredWindow);
    const auto rootId = session.AcceptedState().layout.floatingRoots.front().root;
    const auto rootNode = std::ranges::find(session.AcceptedState().layout.nodes.Nodes(), rootId,
                                            &::duct::editor::workspace::Node::id);
    ASSERT_NE(rootNode, session.AcceptedState().layout.nodes.Nodes().end());
    const auto* split = std::get_if<::duct::editor::workspace::BinarySplit>(&rootNode->content);
    ASSERT_NE(split, nullptr);
    EXPECT_EQ(split->axis, ::duct::editor::workspace::SplitAxis::LeftRight);
    EXPECT_FLOAT_EQ(split->ratio, 0.4F);
    EXPECT_NE(FindPaneGroupContaining(session.AcceptedState().layout, firstPane),
              FindPaneGroupContaining(session.AcceptedState().layout, secondPane));
}

TEST(EditorWorkspaceSession, FloatingWindowPlacementsUpdateAtomicallyAndPersistOnlyRealChanges) {
    const auto firstPane = PaneKey("test.plugin.first");
    const auto secondPane = PaneKey("test.plugin.second");
    auto registry = MakePaneRegistry({
        {.key = firstPane.value, .category = PaneCategory::Panel},
        {.key = secondPane.value, .category = PaneCategory::Panel},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto firstRoot =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {firstPane}, .activePane = firstPane});
    const auto secondRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {secondPane},
                                                                         .activePane = secondPane});
    state.layout.floatingRoots = {
        {.root = firstRoot,
         .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 320.0F, .height = 280.0F}},
        {.root = secondRoot,
         .logicalRect = {.x = 440.0F, .y = 120.0F, .width = 360.0F, .height = 300.0F}},
    };
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto firstWindow = session.AcceptedState().layout.floatingRoots[0].windowId;
    const auto secondWindow = session.AcceptedState().layout.floatingRoots[1].windowId;
    const std::array placements{
        ::duct::editor::workspace::FloatingWindowPlacement{
            .window = firstWindow,
            .logicalRect = {.x = 150.0F, .y = 160.0F, .width = 500.0F, .height = 380.0F}},
        ::duct::editor::workspace::FloatingWindowPlacement{
            .window = secondWindow,
            .logicalRect = {.x = 720.0F, .y = 180.0F, .width = 420.0F, .height = 340.0F}},
    };

    ASSERT_TRUE(session.UpdateFloatingWindowPlacements(placements).IsOk());
    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_TRUE(session.PersistenceDirty());
    ExpectSameRect(session.AcceptedState().layout.floatingRoots[0].logicalRect,
                   placements[0].logicalRect);
    ExpectSameRect(session.AcceptedState().layout.floatingRoots[1].logicalRect,
                   placements[1].logicalRect);

    ASSERT_TRUE(session.UpdateFloatingWindowPlacements(placements).IsOk());
    EXPECT_EQ(session.Revision(), 1U);
    const std::array duplicated{placements[0], placements[0]};
    const auto invalid = session.UpdateFloatingWindowPlacements(duplicated);
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(session.Revision(), 1U);
}

TEST(EditorWorkspaceSession, FloatingTabRedocksThroughThePrimaryPaneTarget) {
    const auto keys = ScenePaneKeys();
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = keys.hierarchy.value, .category = PaneCategory::Panel},
        {.key = keys.inspector.value, .category = PaneCategory::Panel},
        {.key = keys.assetBrowser.value,
         .category = PaneCategory::Utility,
         .capabilities = floating},
        {.key = keys.console.value, .category = PaneCategory::Utility, .capabilities = floating},
        {.key = keys.output.value, .category = PaneCategory::Utility, .capabilities = floating},
    });
    auto state = BuildUtilityWorkspace();
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto source = *state.anchors.bottomStrip.root;
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().console,
                                   .sourcePaneGroup = source,
                                   .pointer = Center(NodeRect(geometry.Unwrap(), source)),
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1750.0F, .y = 220.0F};
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = outside,
                                  .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = outside,
                                     .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                    .IsOk());

    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.front().windowId.IsValid());
    EXPECT_NE(
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().console),
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser));

    auto detachedGeometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(detachedGeometry.IsOk()) << detachedGeometry.GetError().Message();
    const auto sourceGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().console);
    const auto destinationGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser);
    ASSERT_TRUE(sourceGroup.has_value());
    ASSERT_TRUE(destinationGroup.has_value());
    const auto destination =
        PaneTargetPoint(detachedGeometry.Unwrap(), *destinationGroup, SceneDockPlacement::Tab);
    ASSERT_TRUE(
        session
            .PressPaneTab({.pane = ScenePaneKeys().console,
                           .sourcePaneGroup = *sourceGroup,
                           .pointer = Center(NodeRect(detachedGeometry.Unwrap(), *sourceGroup)),
                           .dragThreshold = 1.0F,
                           .baseRevision = 1})
            .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = destination,
                                  .pointerHost = ::duct::editor::workspace::HostId::Primary(),
                                  .acceptedRevision = 1},
                                 &detachedGeometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = destination,
                                     .pointerHost = ::duct::editor::workspace::HostId::Primary(),
                                     .baseRevision = 1},
                                    &detachedGeometry.Unwrap())
                    .IsOk());
    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    EXPECT_EQ(
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().console),
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser));
}

TEST(EditorWorkspaceSession, FloatingGroupRedocksThroughThePrimaryViewportTarget) {
    const auto keys = ScenePaneKeys();
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = keys.hierarchy.value, .category = PaneCategory::Panel},
        {.key = keys.inspector.value, .category = PaneCategory::Panel},
        {.key = keys.assetBrowser.value,
         .category = PaneCategory::Utility,
         .capabilities = floating},
        {.key = keys.console.value, .category = PaneCategory::Utility, .capabilities = floating},
        {.key = keys.output.value, .category = PaneCategory::Utility, .capabilities = floating},
    });
    auto state = BuildUtilityWorkspace();
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto source = *state.anchors.bottomStrip.root;
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = source,
                                         .pointer = Center(NodeRect(geometry.Unwrap(), source)),
                                         .dragThreshold = 1.0F,
                                         .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1700.0F, .y = 320.0F};
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = outside,
                                        .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                        .acceptedRevision = 0},
                                       &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneGroupDrag({.pointer = outside,
                                   .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                   .baseRevision = 0},
                                  &geometry.Unwrap())
            .IsOk());
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);

    auto detachedGeometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(detachedGeometry.IsOk()) << detachedGeometry.GetError().Message();
    const auto floatingRoot = session.AcceptedState().layout.floatingRoots.front().root;
    const auto destination =
        EdgeTargetPoint(detachedGeometry.Unwrap(), SceneDockScope::Local, SceneDockEdge::Left);
    ASSERT_TRUE(session
                    .PressPaneGroupDrag(
                        {.sourcePaneGroup = floatingRoot,
                         .pointer = Center(NodeRect(detachedGeometry.Unwrap(), floatingRoot)),
                         .dragThreshold = 1.0F,
                         .baseRevision = 1})
                    .IsOk());
    const auto move =
        session.MovePaneGroupDrag({.pointer = destination,
                                   .pointerHost = ::duct::editor::workspace::HostId::Primary(),
                                   .acceptedRevision = 1},
                                  &detachedGeometry.Unwrap());
    ASSERT_TRUE(move.IsOk()) << move.GetError().Message();
    ASSERT_TRUE(
        session
            .ReleasePaneGroupDrag({.pointer = destination,
                                   .pointerHost = ::duct::editor::workspace::HostId::Primary(),
                                   .baseRevision = 1},
                                  &detachedGeometry.Unwrap())
            .IsOk());

    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    EXPECT_FALSE(session.AcceptedState().anchors.bottomStrip.root.has_value());
    EXPECT_NE(session.AcceptedState().anchors.mainWorkAreaRoot,
              session.AcceptedState().anchors.viewportLeaf);
}

TEST(EditorWorkspaceSession, CompactFloatingGroupUsesPostMoveMinimumsAndGrowsOnlyOnCommit) {
    namespace ws = duct::editor::workspace;
    const auto staying = PaneKey("test.hierarchy");
    const auto moving = PaneKey("test.inspector");
    const auto capabilities = PaneCapabilities::Close | PaneCapabilities::Tab |
                              PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = staying.value,
         .capabilities = capabilities,
         .sizeContract = {.ideal = {320, 320},
                          .usableMinimum = {240, 180},
                          .emergencyMinimum = {180, 100}}},
        {.key = moving.value,
         .capabilities = capabilities,
         .sizeContract = {.ideal = {340, 480},
                          .usableMinimum = {280, 260},
                          .emergencyMinimum = {220, 140}}},
    });
    for (const auto placement : {SceneDockPlacement::Left, SceneDockPlacement::Right,
                                 SceneDockPlacement::Top, SceneDockPlacement::Bottom}) {
        for (const bool commit : {false, true}) {
            SCOPED_TRACE(static_cast<int>(placement));
            SCOPED_TRACE(commit);
            const ws::LogicalRect original{.x = 1700, .y = 100, .width = 340, .height = 446};
            auto state =
                BuildFloatingWorkspace({.tabs = {staying, moving}, .activePane = moving}, original);
            const auto group = state.layout.floatingRoots.front().root;
            auto created = ws::Session::Create(std::move(state), registry);
            ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
            auto session = std::move(created).Unwrap();
            const auto window = session.AcceptedState().layout.floatingRoots.front().windowId;
            auto geometry = SolveGeometry(session.AcceptedState(), registry);
            ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
            geometry.Unwrap().floatingHosts.front().contentWorkArea =
                ws::LogicalRect{.x = 0, .y = 28, .width = 2040, .height = 1052};
            const auto pointer = PaneTargetPoint(geometry.Unwrap(), group, placement);
            ASSERT_TRUE(session
                            .PressPaneTab({.pane = moving,
                                           .sourcePaneGroup = group,
                                           .pointer = Center(original),
                                           .dragThreshold = 1,
                                           .baseRevision = 0})
                            .IsOk());
            ASSERT_TRUE(session
                            .MovePaneTab({.pointer = pointer,
                                          .pointerHost = ws::HostId::Floating(window),
                                          .acceptedRevision = 0},
                                         &geometry.Unwrap())
                            .IsOk());
            const auto* feedback = session.Feedback().PaneTabGesture();
            ASSERT_NE(feedback, nullptr);
            ASSERT_TRUE(feedback->highlightedTarget.has_value());
            ASSERT_TRUE(feedback->preview.has_value());
            const auto preview = *feedback->preview;
            EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().logicalRect, original);
            if (!commit) {
                session.CancelWorkspaceGesture();
                EXPECT_EQ(session.Revision(), 0U);
                EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().logicalRect,
                          original);
                continue;
            }
            ASSERT_TRUE(session
                            .ReleasePaneTab({.pointer = pointer,
                                             .pointerHost = ws::HostId::Floating(window),
                                             .baseRevision = 0},
                                            &geometry.Unwrap())
                            .IsOk());
            const auto& accepted = session.AcceptedState();
            const auto solved = SolveGeometry(accepted, registry);
            ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
            const auto incoming = FindPaneGroupContaining(accepted.layout, moving);
            ASSERT_TRUE(incoming.has_value());
            EXPECT_EQ(NodeRect(solved.Unwrap(), *incoming), preview.incomingRect);
            const bool horizontal =
                placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Right;
            const auto& rect = accepted.layout.floatingRoots.front().logicalRect;
            EXPECT_FLOAT_EQ(rect.width, horizontal ? 404.0F : 340.0F);
            EXPECT_FLOAT_EQ(rect.height, 446.0F);
            EXPECT_LE(rect.x + rect.width, 2040.0F);
            EXPECT_EQ(solved.Unwrap().sizeTier, ws::SizeTier::UsableMinimum);
            const auto* node = ws::FindNodeGeometry(solved.Unwrap(), *incoming);
            EXPECT_EQ(node->sizeTier,
                      horizontal ? ws::SizeTier::EmergencyMinimum : ws::SizeTier::UsableMinimum);
        }
    }
}

TEST(EditorWorkspaceSession, FloatingSplitRequiresEnoughMonitorSpaceAndNeverGrowsOnHover) {
    namespace ws = duct::editor::workspace;
    const auto staying = PaneKey("test.staying");
    const auto moving = PaneKey("test.moving");
    const auto caps = PaneCapabilities::Tab | PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({{.key = staying.value, .capabilities = caps},
                                      {.key = moving.value, .capabilities = caps}});
    const ws::LogicalRect original{.x = 0, .y = 28, .width = 300, .height = 260};
    auto state =
        BuildFloatingWorkspace({.tabs = {staying, moving}, .activePane = moving}, original);
    const auto group = state.layout.floatingRoots.front().root;
    auto created = ws::Session::Create(std::move(state), registry);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto session = std::move(created).Unwrap();
    auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto window = session.AcceptedState().layout.floatingRoots.front().windowId;
    geometry.Unwrap().floatingHosts.front().contentWorkArea = original;
    const auto pointer = PaneTargetPoint(geometry.Unwrap(), group, SceneDockPlacement::Right);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = moving,
                                   .sourcePaneGroup = group,
                                   .pointer = Center(original),
                                   .dragThreshold = 1,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = pointer,
                                  .pointerHost = ws::HostId::Floating(window),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_NE(session.Feedback().PaneTabGesture(), nullptr);
    EXPECT_FALSE(session.Feedback().PaneTabGesture()->highlightedTarget.has_value());
    EXPECT_FALSE(session.Feedback().PaneTabGesture()->preview.has_value());
    EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().logicalRect, original);
}

TEST(EditorWorkspaceSession, FloatingTabMergePreviewsTheSameGrowthAsItsCommit) {
    namespace ws = duct::editor::workspace;
    const auto targetPane = PaneKey("test.target");
    const auto moving = PaneKey("test.moving");
    const auto caps = PaneCapabilities::Tab | PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = targetPane.value, .capabilities = caps},
        {.key = moving.value,
         .capabilities = caps,
         .sizeContract = {.ideal = {340, 480},
                          .usableMinimum = {280, 260},
                          .emergencyMinimum = {220, 140}}},
    });
    for (const bool tabStrip : {false, true}) {
        SCOPED_TRACE(tabStrip);
        auto state = BuildFloatingWorkspace({.tabs = {targetPane}, .activePane = targetPane},
                                            {.x = 400, .y = 100, .width = 180, .height = 180});
        const auto targetGroup = state.layout.floatingRoots.front().root;
        const auto sourceGroup =
            AddNode(state.layout.nodes, ws::PaneGroup{.tabs = {moving}, .activePane = moving});
        state.layout.floatingRoots.push_back(
            {.root = sourceGroup,
             .logicalRect = {.x = 900, .y = 100, .width = 340, .height = 480}});
        auto created = ws::Session::Create(std::move(state), registry);
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        auto session = std::move(created).Unwrap();
        auto geometry = SolveGeometry(session.AcceptedState(), registry);
        ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
        const auto window = session.AcceptedState().layout.floatingRoots.front().windowId;
        geometry.Unwrap().floatingHosts.front().contentWorkArea = ws::LogicalRect{0, 28, 1600, 872};
        const auto pointer =
            tabStrip ? ws::LogicalPoint{440, 110}
                     : PaneTargetPoint(geometry.Unwrap(), targetGroup, SceneDockPlacement::Tab);
        ASSERT_TRUE(session
                        .PressPaneTab({.pane = moving,
                                       .sourcePaneGroup = sourceGroup,
                                       .pointer = {910, 110},
                                       .dragThreshold = 1,
                                       .baseRevision = 0})
                        .IsOk());
        ws::MovePaneTabIntent move{
            .pointer = pointer, .pointerHost = ws::HostId::Floating(window), .acceptedRevision = 0};
        if (tabStrip) {
            move.destinationPaneGroup = targetGroup;
            move.destinationIndex = 1;
        }
        ASSERT_TRUE(session.MovePaneTab(move, &geometry.Unwrap()).IsOk());
        const auto* feedback = session.Feedback().PaneTabGesture();
        ASSERT_NE(feedback, nullptr);
        ASSERT_TRUE(feedback->preview.has_value());
        const auto preview = feedback->preview->incomingRect;
        EXPECT_FLOAT_EQ(preview.width, 220);
        EXPECT_FLOAT_EQ(session.AcceptedState().layout.floatingRoots.front().logicalRect.width,
                        180);
        ASSERT_TRUE(session
                        .ReleasePaneTab({.pointer = pointer,
                                         .pointerHost = ws::HostId::Floating(window),
                                         .baseRevision = 0},
                                        &geometry.Unwrap())
                        .IsOk());
        ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
        EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().logicalRect, preview);
    }
}

TEST(EditorWorkspaceSession, FloatingTabRedocksIntoAnotherFloatingWindow) {
    const auto sourcePane = PaneKey("test.plugin.source");
    const auto destinationPane = PaneKey("test.plugin.destination");
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = sourcePane.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = destinationPane.value, .category = PaneCategory::Panel, .capabilities = floating},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto sourceGroup =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {sourcePane},
                                                                         .activePane = sourcePane});
    const auto destinationGroup =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                        .tabs = {destinationPane}, .activePane = destinationPane});
    state.layout.floatingRoots = {
        {.root = sourceGroup,
         .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 320.0F, .height = 280.0F}},
        {.root = destinationGroup,
         .logicalRect = {.x = 520.0F, .y = 120.0F, .width = 360.0F, .height = 300.0F}},
    };
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto destinationWindow = session.AcceptedState().layout.floatingRoots[1].windowId;
    auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto destination =
        PaneTargetPoint(geometry.Unwrap(), destinationGroup, SceneDockPlacement::Tab);

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = sourcePane,
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = Center(NodeRect(geometry.Unwrap(), sourceGroup)),
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = destination,
                                  .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                      destinationWindow),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = destination,
                                     .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                         destinationWindow),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                    .IsOk());

    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().windowId, destinationWindow);
    EXPECT_EQ(FindPaneGroupContaining(session.AcceptedState().layout, sourcePane),
              FindPaneGroupContaining(session.AcceptedState().layout, destinationPane));
}

TEST(EditorWorkspaceSession, FloatingTabAndGroupSplitInsideAnotherFloatingWindow) {
    for (const bool groupDrag : {false, true}) {
        SCOPED_TRACE(groupDrag ? "Pane group" : "Pane tab");
        for (const auto placement : {SceneDockPlacement::Left, SceneDockPlacement::Right,
                                     SceneDockPlacement::Top, SceneDockPlacement::Bottom}) {
            SCOPED_TRACE(static_cast<int>(placement));
            const auto sourcePane = PaneKey("test.plugin.source");
            const auto sourceCompanion = PaneKey("test.plugin.source_companion");
            const auto destinationPane = PaneKey("test.plugin.destination");
            const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                                  PaneCapabilities::Split | PaneCapabilities::Float;
            auto registry = MakePaneRegistry({
                {.key = sourcePane.value,
                 .category = PaneCategory::Panel,
                 .capabilities = floating},
                {.key = sourceCompanion.value,
                 .category = PaneCategory::Panel,
                 .capabilities = floating},
                {.key = destinationPane.value,
                 .category = PaneCategory::Panel,
                 .capabilities = floating},
            });
            ::duct::editor::workspace::AcceptedState state;
            state.anchors.viewportLeaf =
                AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
            state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
            state.anchors.leftSideRememberedWidth = 300.0F;
            state.anchors.rightSideRememberedWidth = 360.0F;
            state.anchors.bottomStrip.rememberedHeight = 220.0F;
            const auto sourceGroup =
                AddNode(state.layout.nodes,
                        ::duct::editor::workspace::PaneGroup{.tabs = {sourcePane, sourceCompanion},
                                                             .activePane = sourcePane});
            const auto destinationGroup = AddNode(
                state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                        .tabs = {destinationPane}, .activePane = destinationPane});
            state.layout.floatingRoots = {
                {.root = sourceGroup,
                 .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 320.0F, .height = 280.0F}},
                {.root = destinationGroup,
                 .logicalRect = {.x = 520.0F, .y = 120.0F, .width = 480.0F, .height = 360.0F}},
            };
            auto sessionResult =
                ::duct::editor::workspace::Session::Create(std::move(state), registry);
            ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
            auto session = std::move(sessionResult).Unwrap();
            const auto destinationWindow = session.AcceptedState().layout.floatingRoots[1].windowId;
            auto geometry = SolveGeometry(session.AcceptedState(), registry);
            ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
            const auto destination =
                PaneTargetPoint(geometry.Unwrap(), destinationGroup, placement);

            if (groupDrag) {
                ASSERT_TRUE(session
                                .PressPaneGroupDrag(
                                    {.sourcePaneGroup = sourceGroup,
                                     .pointer = Center(NodeRect(geometry.Unwrap(), sourceGroup)),
                                     .dragThreshold = 1.0F,
                                     .baseRevision = 0})
                                .IsOk());
                ASSERT_TRUE(session
                                .MovePaneGroupDrag(
                                    {.pointer = destination,
                                     .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                         destinationWindow),
                                     .acceptedRevision = 0},
                                    &geometry.Unwrap())
                                .IsOk());
                const auto* feedback = session.Feedback().PaneGroupDragGesture();
                ASSERT_NE(feedback, nullptr);
                ASSERT_TRUE(feedback->highlightedTarget.has_value());
                ASSERT_TRUE(feedback->preview.has_value());
                ASSERT_TRUE(session
                                .ReleasePaneGroupDrag(
                                    {.pointer = destination,
                                     .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                         destinationWindow),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                                .IsOk());
            } else {
                ASSERT_TRUE(
                    session
                        .PressPaneTab({.pane = sourcePane,
                                       .sourcePaneGroup = sourceGroup,
                                       .pointer = Center(NodeRect(geometry.Unwrap(), sourceGroup)),
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 0})
                        .IsOk());
                ASSERT_TRUE(
                    session
                        .MovePaneTab({.pointer = destination,
                                      .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                          destinationWindow),
                                      .acceptedRevision = 0},
                                     &geometry.Unwrap())
                        .IsOk());
                const auto* feedback = session.Feedback().PaneTabGesture();
                ASSERT_NE(feedback, nullptr);
                ASSERT_TRUE(feedback->highlightedTarget.has_value());
                ASSERT_TRUE(feedback->preview.has_value());
                ASSERT_TRUE(
                    session
                        .ReleasePaneTab({.pointer = destination,
                                         .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                             destinationWindow),
                                         .baseRevision = 0},
                                        &geometry.Unwrap())
                        .IsOk());
            }

            ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), groupDrag ? 1U : 2U);
            const auto destinationRoot =
                std::ranges::find(session.AcceptedState().layout.floatingRoots, destinationWindow,
                                  &::duct::editor::workspace::FloatingRoot::windowId);
            ASSERT_NE(destinationRoot, session.AcceptedState().layout.floatingRoots.end());
            EXPECT_NE(FindPaneGroupContaining(session.AcceptedState().layout, sourcePane),
                      FindPaneGroupContaining(session.AcceptedState().layout, destinationPane));
            if (groupDrag) {
                EXPECT_EQ(FindPaneGroupContaining(session.AcceptedState().layout, sourcePane),
                          FindPaneGroupContaining(session.AcceptedState().layout, sourceCompanion));
            }
            const auto rootNode =
                std::ranges::find(session.AcceptedState().layout.nodes.Nodes(),
                                  destinationRoot->root, &::duct::editor::workspace::Node::id);
            ASSERT_NE(rootNode, session.AcceptedState().layout.nodes.Nodes().end());
            const auto* split =
                std::get_if<::duct::editor::workspace::BinarySplit>(&rootNode->content);
            ASSERT_NE(split, nullptr);
            const auto expectedAxis =
                placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Right
                    ? ::duct::editor::workspace::SplitAxis::LeftRight
                    : ::duct::editor::workspace::SplitAxis::TopBottom;
            EXPECT_EQ(split->axis, expectedAxis);
        }
    }
}

TEST(EditorWorkspaceSession, FloatingChildGroupRedocksWithoutClosingItsSourceWindow) {
    const auto movingPane = PaneKey("test.plugin.moving");
    const auto movingCompanion = PaneKey("test.plugin.moving_companion");
    const auto siblingPane = PaneKey("test.plugin.sibling");
    const auto destinationPane = PaneKey("test.plugin.destination");
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = movingPane.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = movingCompanion.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = siblingPane.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = destinationPane.value, .category = PaneCategory::Panel, .capabilities = floating},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto movingGroup = AddNode(
        state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                .tabs = {movingPane, movingCompanion}, .activePane = movingPane});
    const auto siblingGroup = AddNode(
        state.layout.nodes,
        ::duct::editor::workspace::PaneGroup{.tabs = {siblingPane}, .activePane = siblingPane});
    const auto sourceRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = movingGroup,
                                        .second = siblingGroup,
                                        .ratio = 0.5F});
    const auto destinationGroup =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                        .tabs = {destinationPane}, .activePane = destinationPane});
    state.layout.floatingRoots = {
        {.root = sourceRoot,
         .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 640.0F, .height = 360.0F}},
        {.root = destinationGroup,
         .logicalRect = {.x = 780.0F, .y = 120.0F, .width = 360.0F, .height = 300.0F}},
    };
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto sourceBefore =
        std::ranges::find(session.AcceptedState().layout.floatingRoots, sourceRoot,
                          &::duct::editor::workspace::FloatingRoot::root);
    const auto destinationBefore =
        std::ranges::find(session.AcceptedState().layout.floatingRoots, destinationGroup,
                          &::duct::editor::workspace::FloatingRoot::root);
    ASSERT_NE(sourceBefore, session.AcceptedState().layout.floatingRoots.end());
    ASSERT_NE(destinationBefore, session.AcceptedState().layout.floatingRoots.end());
    const auto sourceWindow = sourceBefore->windowId;
    const auto destinationWindow = destinationBefore->windowId;
    auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto destination =
        PaneTargetPoint(geometry.Unwrap(), destinationGroup, SceneDockPlacement::Tab);

    ASSERT_TRUE(
        session
            .PressPaneGroupDrag({.sourcePaneGroup = movingGroup,
                                 .pointer = Center(NodeRect(geometry.Unwrap(), movingGroup)),
                                 .dragThreshold = 1.0F,
                                 .baseRevision = 0})
            .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = destination,
                                        .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                            destinationWindow),
                                        .acceptedRevision = 0},
                                       &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneGroupDrag(
                {.pointer = destination,
                 .pointerHost = ::duct::editor::workspace::HostId::Floating(destinationWindow),
                 .baseRevision = 0},
                &geometry.Unwrap())
            .IsOk());

    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 2U);
    const auto sourceAttachment =
        std::ranges::find(session.AcceptedState().layout.floatingRoots, sourceWindow,
                          &::duct::editor::workspace::FloatingRoot::windowId);
    ASSERT_NE(sourceAttachment, session.AcceptedState().layout.floatingRoots.end());
    const auto retainedSibling =
        FindPaneGroupContaining(session.AcceptedState().layout, siblingPane);
    ASSERT_TRUE(retainedSibling.has_value());
    EXPECT_EQ(sourceAttachment->root, *retainedSibling);
    EXPECT_EQ(FindPaneGroupContaining(session.AcceptedState().layout, movingPane),
              FindPaneGroupContaining(session.AcceptedState().layout, destinationPane));
    EXPECT_NE(FindPaneGroupContaining(session.AcceptedState().layout, movingPane),
              FindPaneGroupContaining(session.AcceptedState().layout, siblingPane));
}

TEST(EditorWorkspaceSession, FloatingChildGroupDetachesButSoleRootUsesTheNativeCaption) {
    const auto movingPane = PaneKey("test.plugin.moving");
    const auto movingCompanion = PaneKey("test.plugin.moving_companion");
    const auto siblingPane = PaneKey("test.plugin.sibling");
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = movingPane.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = movingCompanion.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = siblingPane.value, .category = PaneCategory::Panel, .capabilities = floating},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto movingGroup = AddNode(
        state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                .tabs = {movingPane, movingCompanion}, .activePane = movingPane});
    const auto siblingGroup = AddNode(
        state.layout.nodes,
        ::duct::editor::workspace::PaneGroup{.tabs = {siblingPane}, .activePane = siblingPane});
    const auto sourceRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = movingGroup,
                                        .second = siblingGroup,
                                        .ratio = 0.5F});
    state.layout.floatingRoots = {
        {.root = sourceRoot,
         .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 640.0F, .height = 360.0F}},
    };
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto sourceWindow = session.AcceptedState().layout.floatingRoots.front().windowId;
    auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1700.0F, .y = 320.0F};

    ASSERT_TRUE(
        session
            .PressPaneGroupDrag({.sourcePaneGroup = movingGroup,
                                 .pointer = Center(NodeRect(geometry.Unwrap(), movingGroup)),
                                 .dragThreshold = 1.0F,
                                 .baseRevision = 0})
            .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = outside,
                                        .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                        .acceptedRevision = 0},
                                       &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneGroupDrag({.pointer = outside,
                                   .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                   .baseRevision = 0},
                                  &geometry.Unwrap())
            .IsOk());

    ASSERT_EQ(session.Revision(), 1U);
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 2U);
    const auto retainedSource =
        std::ranges::find(session.AcceptedState().layout.floatingRoots, sourceWindow,
                          &::duct::editor::workspace::FloatingRoot::windowId);
    ASSERT_NE(retainedSource, session.AcceptedState().layout.floatingRoots.end());
    const auto retainedSibling =
        FindPaneGroupContaining(session.AcceptedState().layout, siblingPane);
    ASSERT_TRUE(retainedSibling.has_value());
    EXPECT_EQ(retainedSource->root, *retainedSibling);

    const auto detachedGroup = FindPaneGroupContaining(session.AcceptedState().layout, movingPane);
    ASSERT_TRUE(detachedGroup.has_value());
    std::optional<::duct::editor::workspace::FloatingWindowId> detachedWindow;
    for (const auto& floatingRoot : session.AcceptedState().layout.floatingRoots) {
        const auto contains = ::duct::editor::workspace::SubtreeContainsNode(
            session.AcceptedState().layout, floatingRoot.root, *detachedGroup);
        ASSERT_TRUE(contains.IsOk()) << contains.GetError().Message();
        if (contains.Unwrap()) {
            detachedWindow = floatingRoot.windowId;
        }
    }
    ASSERT_TRUE(detachedWindow.has_value());
    EXPECT_NE(*detachedWindow, sourceWindow);

    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    ASSERT_TRUE(
        session
            .PressPaneGroupDrag({.sourcePaneGroup = *detachedGroup,
                                 .pointer = Center(NodeRect(geometry.Unwrap(), *detachedGroup)),
                                 .dragThreshold = 1.0F,
                                 .baseRevision = 1})
            .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = outside,
                                        .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                        .acceptedRevision = 1},
                                       &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneGroupDrag({.pointer = outside,
                                   .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                   .baseRevision = 1},
                                  &geometry.Unwrap())
            .IsOk());

    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_EQ(session.AcceptedState().layout.floatingRoots.size(), 2U);
    EXPECT_FALSE(session.Feedback().IsWorkspaceGestureActive());
    EXPECT_NE(std::ranges::find(session.AcceptedState().layout.floatingRoots, sourceWindow,
                                &::duct::editor::workspace::FloatingRoot::windowId),
              session.AcceptedState().layout.floatingRoots.end());
    EXPECT_NE(std::ranges::find(session.AcceptedState().layout.floatingRoots, *detachedWindow,
                                &::duct::editor::workspace::FloatingRoot::windowId),
              session.AcceptedState().layout.floatingRoots.end());
}

TEST(EditorWorkspaceSession, GroupDetachAndNativeCloseHideTheWholeFloatingWindowAtomically) {
    const auto keys = ScenePaneKeys();
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = keys.hierarchy.value, .category = PaneCategory::Panel},
        {.key = keys.inspector.value, .category = PaneCategory::Panel},
        {.key = keys.assetBrowser.value,
         .category = PaneCategory::Utility,
         .capabilities = floating},
        {.key = keys.console.value, .category = PaneCategory::Utility, .capabilities = floating},
        {.key = keys.output.value, .category = PaneCategory::Utility, .capabilities = floating},
    });
    auto state = BuildUtilityWorkspace();
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto source = *state.anchors.bottomStrip.root;
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = source,
                                         .pointer = Center(NodeRect(geometry.Unwrap(), source)),
                                         .dragThreshold = 1.0F,
                                         .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1700.0F, .y = 320.0F};
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = outside,
                                        .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                        .acceptedRevision = 0},
                                       &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneGroupDrag({.pointer = outside,
                                   .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                   .baseRevision = 0},
                                  &geometry.Unwrap())
            .IsOk());
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    const auto window = session.AcceptedState().layout.floatingRoots.front().windowId;

    ASSERT_TRUE(session.CloseFloatingWindow({.window = window, .baseRevision = 1}).IsOk());
    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    EXPECT_EQ(session.AcceptedState().hidden.panes.size(), 3U);
    EXPECT_FALSE(session.AcceptedState().anchors.bottomStrip.root.has_value());
}

TEST(EditorWorkspaceSession, SoleFloatingTabOutsideUsesTheNativeCaption) {
    const auto pane = PaneKey("test.plugin.only");
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = pane.value, .category = PaneCategory::Panel, .capabilities = floating},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto group =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {pane}, .activePane = pane});
    state.layout.floatingRoots = {
        {.root = group, .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 420.0F, .height = 280.0F}},
    };
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto window = session.AcceptedState().layout.floatingRoots.front().windowId;

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = pane,
                                   .sourcePaneGroup = group,
                                   .pointer = Center(NodeRect(geometry.Unwrap(), group)),
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1700.0F, .y = 320.0F};
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = outside,
                                  .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = outside,
                                     .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                    .IsOk());

    EXPECT_EQ(session.Revision(), 0U);
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().windowId, window);
    EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().root, group);
    EXPECT_FALSE(session.Feedback().IsWorkspaceGestureActive());
}

TEST(EditorWorkspaceSession, TabCanDetachFromAMultiTabFloatingRoot) {
    const auto stayingPane = PaneKey("test.plugin.staying");
    const auto movingPane = PaneKey("test.plugin.moving");
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = stayingPane.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = movingPane.value, .category = PaneCategory::Panel, .capabilities = floating},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto group = AddNode(
        state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {stayingPane, movingPane},
                                                                 .activePane = movingPane});
    state.layout.floatingRoots = {
        {.root = group, .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 420.0F, .height = 280.0F}},
    };
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto sourceWindow = session.AcceptedState().layout.floatingRoots.front().windowId;

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = movingPane,
                                   .sourcePaneGroup = group,
                                   .pointer = Center(NodeRect(geometry.Unwrap(), group)),
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1700.0F, .y = 320.0F};
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = outside,
                                  .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = outside,
                                     .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                    .IsOk());

    EXPECT_EQ(session.Revision(), 1U);
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 2U);
    const auto sourceRoot =
        std::ranges::find(session.AcceptedState().layout.floatingRoots, sourceWindow,
                          &::duct::editor::workspace::FloatingRoot::windowId);
    ASSERT_NE(sourceRoot, session.AcceptedState().layout.floatingRoots.end());
    const auto* sourceGroup = FindPaneGroup(session.AcceptedState().layout, sourceRoot->root);
    ASSERT_NE(sourceGroup, nullptr);
    EXPECT_EQ(sourceGroup->tabs, std::vector{stayingPane});
    const auto movingGroup = FindPaneGroupContaining(session.AcceptedState().layout, movingPane);
    ASSERT_TRUE(movingGroup.has_value());
    EXPECT_NE(*movingGroup, sourceRoot->root);
    EXPECT_FALSE(session.Feedback().IsWorkspaceGestureActive());
}

TEST(EditorWorkspaceSession, OutsideReleaseWithoutFloatCancelsWithoutReorder) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildUtilityWorkspace();
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto source = *state.anchors.bottomStrip.root;
    const auto* group = FindPaneGroup(state.layout, source);
    ASSERT_NE(group, nullptr);
    const auto originalTabs = group->tabs;
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().console,
                                   .sourcePaneGroup = source,
                                   .pointer = Center(NodeRect(geometry.Unwrap(), source)),
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1750.0F, .y = 220.0F};
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = outside,
                                  .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = outside,
                                     .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                    .IsOk());

    EXPECT_EQ(session.Revision(), 0U);
    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    EXPECT_FALSE(session.Feedback().IsWorkspaceGestureActive());
    const auto* acceptedGroup = FindPaneGroup(session.AcceptedState().layout, source);
    ASSERT_NE(acceptedGroup, nullptr);
    EXPECT_EQ(acceptedGroup->tabs, originalTabs);
}

TEST(EditorWorkspaceSession, DetachedFloatingRectClampsSourceContentToItsSizeContract) {
    const auto keys = ScenePaneKeys();
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = keys.assetBrowser.value,
         .category = PaneCategory::Utility,
         .capabilities = floating},
        {.key = keys.console.value, .category = PaneCategory::Utility, .capabilities = floating},
        {.key = keys.output.value, .category = PaneCategory::Utility, .capabilities = floating},
    });
    auto state = BuildUtilityWorkspace();
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto source = *state.anchors.bottomStrip.root;
    const auto sourceRect = NodeRect(geometry.Unwrap(), source);
    const auto sourceContract =
        std::ranges::find(geometry.Unwrap().nodeSizeContracts, source,
                          &::duct::editor::workspace::NodeSizeContract::nodeId);
    ASSERT_NE(sourceContract, geometry.Unwrap().nodeSizeContracts.end());
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = keys.console,
                                   .sourcePaneGroup = source,
                                   .pointer = Center(sourceRect),
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1750.0F, .y = 220.0F};
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = outside,
                                  .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = outside,
                                     .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                    .IsOk());

    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    const auto& detached = session.AcceptedState().layout.floatingRoots.front().logicalRect;
    EXPECT_FLOAT_EQ(detached.width, sourceContract->contract.ideal.width);
    EXPECT_FLOAT_EQ(detached.height,
                    std::clamp(sourceRect.height, sourceContract->contract.emergencyMinimum.height,
                               sourceContract->contract.ideal.height));
    EXPECT_LT(detached.width, sourceRect.width);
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

    EXPECT_FALSE(session.AcceptedState().viewport.has_value());
    ASSERT_TRUE(
        session
            .ActivatePaneTab(
                {.paneGroup = utilityGroup, .pane = ScenePaneKeys().console, .baseRevision = 0})
            .IsOk());
    ASSERT_TRUE(session.PersistenceDirty());
    EXPECT_EQ(session.CreatePersistenceSnapshot().revision, 1U);
    EXPECT_FALSE(session.CreatePersistenceSnapshot().acceptedState.viewport.has_value());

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

} // namespace
