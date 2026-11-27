#include "editor-app/app/workspace/editor_workspace_layout_ops.h"

#include "editor_workspace_test_fixture.h"

#include <gtest/gtest.h>

#include <array>

namespace {

using namespace duct::editor;
using namespace duct::editor::test;

TEST(EditorWorkspaceLayoutOps, NormalizationPreservesIndependentContainerRoots) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto roots = SceneWorkspaceProductRoots(state.anchors);

    const auto normalized = ::duct::editor::workspace::NormalizeLayout(state.layout, roots);

    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    EXPECT_TRUE(::duct::editor::workspace::ValidateLayout(state.layout, roots, registry).IsOk());
}

TEST(EditorWorkspaceLayoutOps, WholeRootGroupMoveReportsBothContainerRootChanges) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto sourceRoot = *state.anchors.bottomStrip.root;
    const auto targetRoot = state.anchors.mainWorkAreaRoot;

    const auto applied = ::duct::editor::workspace::SplitPaneGroup(
        state.layout, sourceRoot, targetRoot, ::duct::editor::workspace::SplitAxis::LeftRight,
        ::duct::editor::workspace::SplitPlacement::After, 0.7F);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_TRUE(applied.Unwrap().vacatedRoot.has_value());
    EXPECT_EQ(applied.Unwrap().vacatedRoot->previousRoot, sourceRoot);
    EXPECT_FALSE(applied.Unwrap().vacatedRoot->replacementRoot.has_value());
    ASSERT_TRUE(applied.Unwrap().occupiedRoot.has_value());
    EXPECT_EQ(applied.Unwrap().occupiedRoot->previousRoot, targetRoot);
    EXPECT_EQ(applied.Unwrap().occupiedRoot->replacementRoot, applied.Unwrap().split);
}

TEST(EditorWorkspaceLayoutOps, FloatingRootGroupMoveConsumesItsWindowAttachment) {
    auto registry = MakePaneRegistry({
        {.key = "test.utility.a", .category = PaneCategory::Utility},
        {.key = "test.utility.b", .category = PaneCategory::Utility},
        {.key = "test.utility.c", .category = PaneCategory::Utility},
    });
    ::duct::editor::workspace::NodeArena nodes;
    const auto viewport = AddNode(nodes, ::duct::editor::workspace::ViewportLeaf{});
    const auto target = AddNode(
        nodes, ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.utility.c")},
                                                    .activePane = PaneKey("test.utility.c")});
    const auto source =
        AddNode(nodes, ::duct::editor::workspace::PaneGroup{
                           .tabs = {PaneKey("test.utility.a"), PaneKey("test.utility.b")},
                           .activePane = PaneKey("test.utility.a")});
    ::duct::editor::workspace::AcceptedState state{
        .layout = {.floatingRoots = {{.windowId = ::duct::editor::workspace::FloatingWindowId{1},
                                      .root = source,
                                      .logicalRect = {.x = 100.0F,
                                                      .y = 100.0F,
                                                      .width = 420.0F,
                                                      .height = 280.0F}}},
                   .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport,
                    .mainWorkAreaRoot = viewport,
                    .bottomStrip =
                        SceneWorkspaceBottomStrip{.root = target, .rememberedHeight = 240.0F}},
    };

    const auto applied = ::duct::editor::workspace::SplitPaneGroup(
        state.layout, source, target, ::duct::editor::workspace::SplitAxis::LeftRight,
        ::duct::editor::workspace::SplitPlacement::Before, 0.5F);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_TRUE(state.layout.floatingRoots.empty());
    EXPECT_FALSE(applied.Unwrap().vacatedRoot.has_value());
    ASSERT_TRUE(applied.Unwrap().occupiedRoot.has_value());
    EXPECT_EQ(applied.Unwrap().occupiedRoot->previousRoot, target);
    EXPECT_EQ(applied.Unwrap().occupiedRoot->replacementRoot, applied.Unwrap().split);
    state.anchors.bottomStrip.root = applied.Unwrap().split;
    EXPECT_TRUE(::duct::editor::workspace::ValidateLayout(
                    state.layout, SceneWorkspaceProductRoots(state.anchors), registry)
                    .IsOk());
}

TEST(EditorWorkspaceLayoutOps, NormalizationDropsEmptiedDetachedFloatingSourceTrees) {
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    const auto emptiedFirst = AddNode(
        state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {}, .activePane = {}});
    const auto emptiedSecond = AddNode(
        state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {}, .activePane = {}});
    const auto visiblePane = PaneKey("test.plugin.visible");
    const auto visible = AddNode(
        state.layout.nodes,
        ::duct::editor::workspace::PaneGroup{.tabs = {visiblePane}, .activePane = visiblePane});
    const auto emptiedSplit =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = emptiedFirst,
                                        .second = emptiedSecond,
                                        .ratio = 0.5F});
    (void)emptiedSplit;
    state.layout.floatingRoots = {
        {.windowId = ::duct::editor::workspace::FloatingWindowId{1},
         .root = visible,
         .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 320.0F, .height = 240.0F}},
    };

    const auto roots = SceneWorkspaceProductRoots(state.anchors);
    EXPECT_TRUE(::duct::editor::workspace::NormalizeLayout(state.layout, roots).IsErr());

    const std::array discardedTrees{emptiedSplit};
    const auto normalized =
        ::duct::editor::workspace::NormalizeLayout(state.layout, roots, discardedTrees);
    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    ASSERT_EQ(state.layout.floatingRoots.size(), 1U);
    EXPECT_TRUE(FindPaneGroup(state.layout, state.layout.floatingRoots.front().root) != nullptr);
    EXPECT_EQ(state.layout.nodes.Nodes().size(), 2U);
}

TEST(EditorWorkspaceLayoutOps, ExplicitEmptyTreeDiscardStillValidatesSplitTopology) {
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    const auto emptiedFirst = AddNode(
        state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {}, .activePane = {}});
    const auto emptiedSecond = AddNode(
        state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {}, .activePane = {}});
    const auto malformedSplit =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = emptiedFirst,
                                        .second = emptiedSecond,
                                        .ratio = 1.0F});
    const auto roots = SceneWorkspaceProductRoots(state.anchors);
    const std::array discardedTrees{malformedSplit};

    EXPECT_TRUE(
        ::duct::editor::workspace::NormalizeLayout(state.layout, roots, discardedTrees).IsErr());
}

TEST(EditorWorkspaceLayoutOps, NestedGroupMovePreservesSourceContainerMembership) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel.a", .category = PaneCategory::Panel},
        {.key = "test.panel.b", .category = PaneCategory::Panel},
        {.key = "test.panel.c", .category = PaneCategory::Panel},
        {.key = "test.utility", .category = PaneCategory::Utility},
    });
    ::duct::editor::workspace::NodeArena nodes;
    const auto viewport = AddNode(nodes, ::duct::editor::workspace::ViewportLeaf{});
    const auto sourceGroup =
        AddNode(nodes, ::duct::editor::workspace::PaneGroup{
                           .tabs = {PaneKey("test.panel.a"), PaneKey("test.panel.b")},
                           .activePane = PaneKey("test.panel.a")});
    const auto remainingRightGroup =
        AddNode(nodes, ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.panel.c")},
                                                            .activePane = PaneKey("test.panel.c")});
    const auto previousRightRoot =
        AddNode(nodes, ::duct::editor::workspace::BinarySplit{
                           .axis = ::duct::editor::workspace::SplitAxis::TopBottom,
                           .first = sourceGroup,
                           .second = remainingRightGroup,
                           .ratio = 0.5F});
    const auto bottomRoot =
        AddNode(nodes, ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.utility")},
                                                            .activePane = PaneKey("test.utility")});
    ::duct::editor::workspace::AcceptedState state{
        .layout = {.nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport,
                    .mainWorkAreaRoot = viewport,
                    .rightSideRoot = previousRightRoot,
                    .leftSideRememberedWidth = 320.0F,
                    .rightSideRememberedWidth = 320.0F,
                    .bottomStrip =
                        SceneWorkspaceBottomStrip{.root = bottomRoot, .rememberedHeight = 240.0F}},
    };
    const auto previousMainRoot = state.anchors.mainWorkAreaRoot;

    const auto applied = ::duct::editor::workspace::SplitPaneGroup(
        state.layout, sourceGroup, previousMainRoot,
        ::duct::editor::workspace::SplitAxis::LeftRight,
        ::duct::editor::workspace::SplitPlacement::After, 0.7F);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_TRUE(applied.Unwrap().vacatedRoot.has_value());
    EXPECT_EQ(applied.Unwrap().vacatedRoot->previousRoot, previousRightRoot);
    EXPECT_EQ(applied.Unwrap().vacatedRoot->replacementRoot, remainingRightGroup);
    ASSERT_TRUE(applied.Unwrap().occupiedRoot.has_value());
    state.anchors.rightSideRoot = remainingRightGroup;
    state.anchors.mainWorkAreaRoot = applied.Unwrap().split;
    const auto roots = SceneWorkspaceProductRoots(state.anchors);
    EXPECT_TRUE(::duct::editor::workspace::ValidateLayout(state.layout, roots, registry).IsOk());
}

TEST(EditorWorkspaceLayoutOps, EmptySourceContainerIsRemovedByNormalizationNotRelocated) {
    ::duct::editor::workspace::NodeArena nodes;
    const auto viewport = AddNode(nodes, ::duct::editor::workspace::ViewportLeaf{});
    const auto target = AddNode(
        nodes, ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.utility.c")},
                                                    .activePane = PaneKey("test.utility.c")});
    const auto bottomRoot =
        AddNode(nodes, ::duct::editor::workspace::PaneGroup{
                           .tabs = {PaneKey("test.utility.a"), PaneKey("test.utility.b")},
                           .activePane = PaneKey("test.utility.a")});
    ::duct::editor::workspace::AcceptedState state{
        .layout = {.nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport,
                    .mainWorkAreaRoot = viewport,
                    .rightSideRoot = target,
                    .leftSideRememberedWidth = 320.0F,
                    .rightSideRememberedWidth = 320.0F,
                    .bottomStrip =
                        SceneWorkspaceBottomStrip{.root = bottomRoot, .rememberedHeight = 240.0F}},
    };

    ASSERT_TRUE(
        ::duct::editor::workspace::MergePaneGroups(state.layout, bottomRoot, target, 1U).IsOk());
    const auto roots = SceneWorkspaceProductRoots(state.anchors);
    const auto normalized = ::duct::editor::workspace::NormalizeLayout(state.layout, roots);

    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    EXPECT_TRUE(normalized.Unwrap().Resolve(bottomRoot).IsErr());
}

TEST(EditorWorkspaceLayoutOps, InternalResizeChangesOnlyRequestedSplitRatio) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto mainRoot = state.anchors.mainWorkAreaRoot;
    const auto rightRoot = *state.anchors.rightSideRoot;
    const auto bottomRoot = state.anchors.bottomStrip.root;

    ASSERT_TRUE(::duct::editor::workspace::SetSplitRatio(state.layout, rightRoot, 0.62F).IsOk());

    EXPECT_EQ(state.anchors.mainWorkAreaRoot, mainRoot);
    EXPECT_EQ(state.anchors.rightSideRoot, rightRoot);
    EXPECT_EQ(state.anchors.bottomStrip.root, bottomRoot);
    EXPECT_NEAR(FindSplit(state.layout, rightRoot)->ratio, 0.62F, 0.0001F);
}

TEST(EditorWorkspaceLayoutOps, SubtreeQueryRejectsUnknownNode) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);

    const auto contains = ::duct::editor::workspace::SubtreeContainsNode(
        state.layout, state.anchors.mainWorkAreaRoot, state.anchors.viewportLeaf);
    const auto unknown = ::duct::editor::workspace::SubtreeContainsNode(
        state.layout, state.anchors.mainWorkAreaRoot, ::duct::editor::workspace::NodeId{999});

    ASSERT_TRUE(contains.IsOk());
    EXPECT_TRUE(contains.Unwrap());
    EXPECT_TRUE(unknown.IsErr());
}

TEST(EditorWorkspaceLayoutOps, TabCommandsMutateOnlyAfterValidInput) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto utilityGroup = *state.anchors.bottomStrip.root;
    const auto originalTabs = FindPaneGroup(state.layout, utilityGroup)->tabs;

    ASSERT_TRUE(::duct::editor::workspace::ActivatePaneTab(state.layout, utilityGroup,
                                                           ScenePaneKeys().console)
                    .IsOk());
    EXPECT_EQ(FindPaneGroup(state.layout, utilityGroup)->tabs, originalTabs);
    EXPECT_EQ(FindPaneGroup(state.layout, utilityGroup)->activePane, ScenePaneKeys().console);

    const auto activeBeforeFailure = FindPaneGroup(state.layout, utilityGroup)->activePane;
    ASSERT_TRUE(::duct::editor::workspace::ActivatePaneTab(state.layout, utilityGroup,
                                                           ScenePaneKeys().hierarchy)
                    .IsErr());
    EXPECT_EQ(FindPaneGroup(state.layout, utilityGroup)->tabs, originalTabs);
    EXPECT_EQ(FindPaneGroup(state.layout, utilityGroup)->activePane, activeBeforeFailure);

    ASSERT_TRUE(::duct::editor::workspace::MovePaneTab(state.layout, utilityGroup,
                                                       ScenePaneKeys().output, 0U)
                    .IsOk());
    const auto movedTabs = FindPaneGroup(state.layout, utilityGroup)->tabs;
    ASSERT_EQ(movedTabs.size(), 3U);
    EXPECT_EQ(movedTabs.front(), ScenePaneKeys().output);

    ASSERT_TRUE(::duct::editor::workspace::MovePaneTab(state.layout, utilityGroup,
                                                       ScenePaneKeys().output, 9U)
                    .IsErr());
    EXPECT_EQ(FindPaneGroup(state.layout, utilityGroup)->tabs, movedTabs);
    EXPECT_EQ(FindPaneGroup(state.layout, utilityGroup)->activePane, activeBeforeFailure);
}

TEST(EditorWorkspaceLayoutOps, TransferRejectsInvalidDestinationWithoutPartialMutation) {
    ::duct::editor::workspace::NodeArena nodes;
    const auto viewport = AddNode(nodes, ::duct::editor::workspace::ViewportLeaf{});
    const auto source =
        AddNode(nodes, ::duct::editor::workspace::PaneGroup{
                           .tabs = {PaneKey("test.panel.a"), PaneKey("test.panel.b")},
                           .activePane = PaneKey("test.panel.a")});
    const auto destination =
        AddNode(nodes, ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.panel.c")},
                                                            .activePane = PaneKey("test.panel.c")});
    ::duct::editor::workspace::Layout layout{.nodes = std::move(nodes)};
    const auto sourceTabs = FindPaneGroup(layout, source)->tabs;
    const auto destinationTabs = FindPaneGroup(layout, destination)->tabs;

    ASSERT_TRUE(::duct::editor::workspace::TransferPaneTab(layout, source, destination,
                                                           PaneKey("test.panel.a"), 9U)
                    .IsErr());
    EXPECT_EQ(FindPaneGroup(layout, source)->tabs, sourceTabs);
    EXPECT_EQ(FindPaneGroup(layout, destination)->tabs, destinationTabs);

    ASSERT_TRUE(::duct::editor::workspace::TransferPaneTab(layout, source, destination,
                                                           PaneKey("test.panel.a"), 1U)
                    .IsOk());
    EXPECT_EQ(FindPaneGroup(layout, source)->tabs, std::vector{PaneKey("test.panel.b")});
    EXPECT_EQ(FindPaneGroup(layout, destination)->tabs,
              (std::vector{PaneKey("test.panel.c"), PaneKey("test.panel.a")}));
    (void)viewport;
}

TEST(EditorWorkspaceLayoutOps, PaneSplitRejectsInvalidMetadataWithoutPartialMutation) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto source = *state.anchors.bottomStrip.root;
    const auto tabs = FindPaneGroup(state.layout, source)->tabs;
    const auto nodeCount = state.layout.nodes.Nodes().size();

    ASSERT_TRUE(::duct::editor::workspace::SplitPaneTab(
                    state.layout, source, ScenePaneKeys().output, state.anchors.viewportLeaf,
                    static_cast<::duct::editor::workspace::SplitAxis>(99),
                    ::duct::editor::workspace::SplitPlacement::After, 0.5F)
                    .IsErr());
    EXPECT_EQ(state.layout.nodes.Nodes().size(), nodeCount);
    EXPECT_EQ(FindPaneGroup(state.layout, source)->tabs, tabs);

    ASSERT_TRUE(::duct::editor::workspace::SplitPaneTab(
                    state.layout, source, ScenePaneKeys().output, state.anchors.viewportLeaf,
                    ::duct::editor::workspace::SplitAxis::LeftRight,
                    ::duct::editor::workspace::SplitPlacement::After, 1.0F)
                    .IsErr());
    EXPECT_EQ(state.layout.nodes.Nodes().size(), nodeCount);
    EXPECT_EQ(FindPaneGroup(state.layout, source)->tabs, tabs);
}

TEST(EditorWorkspaceLayoutOps, NormalizationIsIdempotentForCurrentContainerForest) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    auto roots = SceneWorkspaceProductRoots(state.anchors);

    auto first = ::duct::editor::workspace::NormalizeLayout(state.layout, roots);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    for (auto& root : roots) {
        root = first.Unwrap().Resolve(root).Unwrap();
    }
    const auto nodeCount = state.layout.nodes.Nodes().size();

    auto second = ::duct::editor::workspace::NormalizeLayout(state.layout, roots);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(state.layout.nodes.Nodes().size(), nodeCount);
    for (const auto root : roots) {
        EXPECT_EQ(second.Unwrap().Resolve(root).Unwrap(), root);
    }
}

} // namespace
