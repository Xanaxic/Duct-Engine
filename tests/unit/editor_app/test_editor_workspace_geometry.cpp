#include "editor-app/app/workspace/editor_workspace_geometry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
#include <span>

namespace duct::editor {
namespace {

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

} // namespace
} // namespace duct::editor
