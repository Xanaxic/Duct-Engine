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

    const auto normalized = NormalizeEditorWorkspaceLayout(state.layout, roots);

    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(state.layout, roots, registry).IsOk());
}

TEST(EditorWorkspaceLayoutOps, WholeRootGroupMoveReportsBothContainerRootChanges) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto sourceRoot = *state.anchors.bottomStrip.root;
    const auto targetRoot = state.anchors.mainWorkAreaRoot;

    const auto applied = SplitEditorWorkspacePaneGroup(state.layout, sourceRoot, targetRoot,
                                                       EditorWorkspaceSplitAxis::LeftRight,
                                                       EditorWorkspaceSplitPlacement::After, 0.7F);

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
        {.key = "test.utility.a", .category = EditorPaneCategory::Utility},
        {.key = "test.utility.b", .category = EditorPaneCategory::Utility},
        {.key = "test.utility.c", .category = EditorPaneCategory::Utility},
    });
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto target =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.utility.c")},
                                                .activePane = PaneKey("test.utility.c")});
    const auto source = AddNode(
        nodes,
        EditorWorkspacePaneGroup{.tabs = {PaneKey("test.utility.a"), PaneKey("test.utility.b")},
                                 .activePane = PaneKey("test.utility.a")});
    EditorWorkspaceAcceptedState state{
        .layout = {.floatingRoots = {{.windowId = EditorFloatingWindowId{1},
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

    const auto applied = SplitEditorWorkspacePaneGroup(state.layout, source, target,
                                                       EditorWorkspaceSplitAxis::LeftRight,
                                                       EditorWorkspaceSplitPlacement::Before, 0.5F);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    EXPECT_TRUE(state.layout.floatingRoots.empty());
    EXPECT_FALSE(applied.Unwrap().vacatedRoot.has_value());
    ASSERT_TRUE(applied.Unwrap().occupiedRoot.has_value());
    EXPECT_EQ(applied.Unwrap().occupiedRoot->previousRoot, target);
    EXPECT_EQ(applied.Unwrap().occupiedRoot->replacementRoot, applied.Unwrap().split);
    state.anchors.bottomStrip.root = applied.Unwrap().split;
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(state.layout,
                                              SceneWorkspaceProductRoots(state.anchors), registry)
                    .IsOk());
}

TEST(EditorWorkspaceLayoutOps, NormalizationDropsEmptiedDetachedFloatingSourceTrees) {
    EditorWorkspaceAcceptedState state;
    state.anchors.viewportLeaf = AddNode(state.layout.nodes, EditorWorkspaceViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    const auto emptiedFirst =
        AddNode(state.layout.nodes, EditorWorkspacePaneGroup{.tabs = {}, .activePane = {}});
    const auto emptiedSecond =
        AddNode(state.layout.nodes, EditorWorkspacePaneGroup{.tabs = {}, .activePane = {}});
    const auto visiblePane = PaneKey("test.plugin.visible");
    const auto visible =
        AddNode(state.layout.nodes,
                EditorWorkspacePaneGroup{.tabs = {visiblePane}, .activePane = visiblePane});
    const auto emptiedSplit = AddNode(
        state.layout.nodes, EditorWorkspaceBinarySplit{.axis = EditorWorkspaceSplitAxis::LeftRight,
                                                       .first = emptiedFirst,
                                                       .second = emptiedSecond,
                                                       .ratio = 0.5F});
    (void)emptiedSplit;
    state.layout.floatingRoots = {
        {.windowId = EditorFloatingWindowId{1},
         .root = visible,
         .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 320.0F, .height = 240.0F}},
    };

    const auto roots = SceneWorkspaceProductRoots(state.anchors);
    EXPECT_TRUE(NormalizeEditorWorkspaceLayout(state.layout, roots).IsErr());

    const std::array discardedTrees{emptiedSplit};
    const auto normalized = NormalizeEditorWorkspaceLayout(state.layout, roots, discardedTrees);
    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    ASSERT_EQ(state.layout.floatingRoots.size(), 1U);
    EXPECT_TRUE(FindPaneGroup(state.layout, state.layout.floatingRoots.front().root) != nullptr);
    EXPECT_EQ(state.layout.nodes.Nodes().size(), 2U);
}

TEST(EditorWorkspaceLayoutOps, ExplicitEmptyTreeDiscardStillValidatesSplitTopology) {
    EditorWorkspaceAcceptedState state;
    state.anchors.viewportLeaf = AddNode(state.layout.nodes, EditorWorkspaceViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    const auto emptiedFirst =
        AddNode(state.layout.nodes, EditorWorkspacePaneGroup{.tabs = {}, .activePane = {}});
    const auto emptiedSecond =
        AddNode(state.layout.nodes, EditorWorkspacePaneGroup{.tabs = {}, .activePane = {}});
    const auto malformedSplit = AddNode(
        state.layout.nodes, EditorWorkspaceBinarySplit{.axis = EditorWorkspaceSplitAxis::LeftRight,
                                                       .first = emptiedFirst,
                                                       .second = emptiedSecond,
                                                       .ratio = 1.0F});
    const auto roots = SceneWorkspaceProductRoots(state.anchors);
    const std::array discardedTrees{malformedSplit};

    EXPECT_TRUE(NormalizeEditorWorkspaceLayout(state.layout, roots, discardedTrees).IsErr());
}

TEST(EditorWorkspaceLayoutOps, NestedGroupMovePreservesSourceContainerMembership) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel.a", .category = EditorPaneCategory::Panel},
        {.key = "test.panel.b", .category = EditorPaneCategory::Panel},
        {.key = "test.panel.c", .category = EditorPaneCategory::Panel},
        {.key = "test.utility", .category = EditorPaneCategory::Utility},
    });
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto sourceGroup = AddNode(
        nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.panel.a"), PaneKey("test.panel.b")},
                                        .activePane = PaneKey("test.panel.a")});
    const auto remainingRightGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.panel.c")},
                                                .activePane = PaneKey("test.panel.c")});
    const auto previousRightRoot =
        AddNode(nodes, EditorWorkspaceBinarySplit{.axis = EditorWorkspaceSplitAxis::TopBottom,
                                                  .first = sourceGroup,
                                                  .second = remainingRightGroup,
                                                  .ratio = 0.5F});
    const auto bottomRoot =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.utility")},
                                                .activePane = PaneKey("test.utility")});
    EditorWorkspaceAcceptedState state{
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

    const auto applied = SplitEditorWorkspacePaneGroup(state.layout, sourceGroup, previousMainRoot,
                                                       EditorWorkspaceSplitAxis::LeftRight,
                                                       EditorWorkspaceSplitPlacement::After, 0.7F);

    ASSERT_TRUE(applied.IsOk()) << applied.GetError().Message();
    ASSERT_TRUE(applied.Unwrap().vacatedRoot.has_value());
    EXPECT_EQ(applied.Unwrap().vacatedRoot->previousRoot, previousRightRoot);
    EXPECT_EQ(applied.Unwrap().vacatedRoot->replacementRoot, remainingRightGroup);
    ASSERT_TRUE(applied.Unwrap().occupiedRoot.has_value());
    state.anchors.rightSideRoot = remainingRightGroup;
    state.anchors.mainWorkAreaRoot = applied.Unwrap().split;
    const auto roots = SceneWorkspaceProductRoots(state.anchors);
    EXPECT_TRUE(ValidateEditorWorkspaceLayout(state.layout, roots, registry).IsOk());
}

TEST(EditorWorkspaceLayoutOps, EmptySourceContainerIsRemovedByNormalizationNotRelocated) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto target =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.utility.c")},
                                                .activePane = PaneKey("test.utility.c")});
    const auto bottomRoot = AddNode(
        nodes,
        EditorWorkspacePaneGroup{.tabs = {PaneKey("test.utility.a"), PaneKey("test.utility.b")},
                                 .activePane = PaneKey("test.utility.a")});
    EditorWorkspaceAcceptedState state{
        .layout = {.nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport,
                    .mainWorkAreaRoot = viewport,
                    .rightSideRoot = target,
                    .leftSideRememberedWidth = 320.0F,
                    .rightSideRememberedWidth = 320.0F,
                    .bottomStrip =
                        SceneWorkspaceBottomStrip{.root = bottomRoot, .rememberedHeight = 240.0F}},
    };

    ASSERT_TRUE(MergeEditorWorkspacePaneGroups(state.layout, bottomRoot, target, 1U).IsOk());
    const auto roots = SceneWorkspaceProductRoots(state.anchors);
    const auto normalized = NormalizeEditorWorkspaceLayout(state.layout, roots);

    ASSERT_TRUE(normalized.IsOk()) << normalized.GetError().Message();
    EXPECT_TRUE(normalized.Unwrap().Resolve(bottomRoot).IsErr());
}

TEST(EditorWorkspaceLayoutOps, InternalResizeChangesOnlyRequestedSplitRatio) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto mainRoot = state.anchors.mainWorkAreaRoot;
    const auto rightRoot = *state.anchors.rightSideRoot;
    const auto bottomRoot = state.anchors.bottomStrip.root;

    ASSERT_TRUE(SetEditorWorkspaceSplitRatio(state.layout, rightRoot, 0.62F).IsOk());

    EXPECT_EQ(state.anchors.mainWorkAreaRoot, mainRoot);
    EXPECT_EQ(state.anchors.rightSideRoot, rightRoot);
    EXPECT_EQ(state.anchors.bottomStrip.root, bottomRoot);
    EXPECT_NEAR(FindSplit(state.layout, rightRoot)->ratio, 0.62F, 0.0001F);
}

TEST(EditorWorkspaceLayoutOps, SubtreeQueryRejectsUnknownNode) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);

    const auto contains = EditorWorkspaceSubtreeContainsNode(
        state.layout, state.anchors.mainWorkAreaRoot, state.anchors.viewportLeaf);
    const auto unknown = EditorWorkspaceSubtreeContainsNode(
        state.layout, state.anchors.mainWorkAreaRoot, EditorWorkspaceNodeId{999});

    ASSERT_TRUE(contains.IsOk());
    EXPECT_TRUE(contains.Unwrap());
    EXPECT_TRUE(unknown.IsErr());
}

TEST(EditorWorkspaceLayoutOps, TabCommandsMutateOnlyAfterValidInput) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto utilityGroup = *state.anchors.bottomStrip.root;
    const auto originalTabs = FindPaneGroup(state.layout, utilityGroup)->tabs;

    ASSERT_TRUE(
        ActivateEditorWorkspacePaneTab(state.layout, utilityGroup, ScenePaneKeys().console).IsOk());
    EXPECT_EQ(FindPaneGroup(state.layout, utilityGroup)->tabs, originalTabs);
    EXPECT_EQ(FindPaneGroup(state.layout, utilityGroup)->activePane, ScenePaneKeys().console);

    const auto activeBeforeFailure = FindPaneGroup(state.layout, utilityGroup)->activePane;
    ASSERT_TRUE(
        ActivateEditorWorkspacePaneTab(state.layout, utilityGroup, ScenePaneKeys().hierarchy)
            .IsErr());
    EXPECT_EQ(FindPaneGroup(state.layout, utilityGroup)->tabs, originalTabs);
    EXPECT_EQ(FindPaneGroup(state.layout, utilityGroup)->activePane, activeBeforeFailure);

    ASSERT_TRUE(
        MoveEditorWorkspacePaneTab(state.layout, utilityGroup, ScenePaneKeys().output, 0U).IsOk());
    const auto movedTabs = FindPaneGroup(state.layout, utilityGroup)->tabs;
    ASSERT_EQ(movedTabs.size(), 3U);
    EXPECT_EQ(movedTabs.front(), ScenePaneKeys().output);

    ASSERT_TRUE(
        MoveEditorWorkspacePaneTab(state.layout, utilityGroup, ScenePaneKeys().output, 9U).IsErr());
    EXPECT_EQ(FindPaneGroup(state.layout, utilityGroup)->tabs, movedTabs);
    EXPECT_EQ(FindPaneGroup(state.layout, utilityGroup)->activePane, activeBeforeFailure);
}

TEST(EditorWorkspaceLayoutOps, TransferRejectsInvalidDestinationWithoutPartialMutation) {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto source = AddNode(
        nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.panel.a"), PaneKey("test.panel.b")},
                                        .activePane = PaneKey("test.panel.a")});
    const auto destination =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.panel.c")},
                                                .activePane = PaneKey("test.panel.c")});
    EditorWorkspaceLayout layout{.nodes = std::move(nodes)};
    const auto sourceTabs = FindPaneGroup(layout, source)->tabs;
    const auto destinationTabs = FindPaneGroup(layout, destination)->tabs;

    ASSERT_TRUE(
        TransferEditorWorkspacePaneTab(layout, source, destination, PaneKey("test.panel.a"), 9U)
            .IsErr());
    EXPECT_EQ(FindPaneGroup(layout, source)->tabs, sourceTabs);
    EXPECT_EQ(FindPaneGroup(layout, destination)->tabs, destinationTabs);

    ASSERT_TRUE(
        TransferEditorWorkspacePaneTab(layout, source, destination, PaneKey("test.panel.a"), 1U)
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

    ASSERT_TRUE(SplitEditorWorkspacePaneTab(state.layout, source, ScenePaneKeys().output,
                                            state.anchors.viewportLeaf,
                                            static_cast<EditorWorkspaceSplitAxis>(99),
                                            EditorWorkspaceSplitPlacement::After, 0.5F)
                    .IsErr());
    EXPECT_EQ(state.layout.nodes.Nodes().size(), nodeCount);
    EXPECT_EQ(FindPaneGroup(state.layout, source)->tabs, tabs);

    ASSERT_TRUE(SplitEditorWorkspacePaneTab(
                    state.layout, source, ScenePaneKeys().output, state.anchors.viewportLeaf,
                    EditorWorkspaceSplitAxis::LeftRight, EditorWorkspaceSplitPlacement::After, 1.0F)
                    .IsErr());
    EXPECT_EQ(state.layout.nodes.Nodes().size(), nodeCount);
    EXPECT_EQ(FindPaneGroup(state.layout, source)->tabs, tabs);
}

TEST(EditorWorkspaceLayoutOps, NormalizationIsIdempotentForCurrentContainerForest) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    auto roots = SceneWorkspaceProductRoots(state.anchors);

    auto first = NormalizeEditorWorkspaceLayout(state.layout, roots);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    for (auto& root : roots) {
        root = first.Unwrap().Resolve(root).Unwrap();
    }
    const auto nodeCount = state.layout.nodes.Nodes().size();

    auto second = NormalizeEditorWorkspaceLayout(state.layout, roots);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(state.layout.nodes.Nodes().size(), nodeCount);
    for (const auto root : roots) {
        EXPECT_EQ(second.Unwrap().Resolve(root).Unwrap(), root);
    }
}

} // namespace
