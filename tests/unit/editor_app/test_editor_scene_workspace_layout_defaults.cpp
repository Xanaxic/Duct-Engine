#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"

#include "editor_workspace_test_fixture.h"

#include <gtest/gtest.h>

namespace {

using namespace duct::editor;
using namespace duct::editor::test;

TEST(EditorSceneWorkspaceLayoutDefaults, BuildsThreeIndependentProductRoots) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);

    EXPECT_TRUE(state.layout.floatingRoots.empty());
    EXPECT_EQ(state.layout.nodes.Nodes().size(), 5U);
    EXPECT_EQ(state.anchors.mainWorkAreaRoot, state.anchors.viewportLeaf);
    ASSERT_TRUE(state.anchors.rightSideRoot.has_value());
    ASSERT_TRUE(state.anchors.bottomStrip.root.has_value());
    EXPECT_NE(state.anchors.mainWorkAreaRoot, *state.anchors.rightSideRoot);
    EXPECT_NE(state.anchors.mainWorkAreaRoot, *state.anchors.bottomStrip.root);
    EXPECT_NE(*state.anchors.rightSideRoot, *state.anchors.bottomStrip.root);
    EXPECT_GT(state.anchors.rightSideRememberedWidth, 0.0F);
    EXPECT_GT(state.anchors.bottomStrip.rememberedHeight, 0.0F);
    EXPECT_EQ(state.anchors.bottomStrip.coverage, EditorBottomStripCoverage::LeftAndMain);
    EXPECT_TRUE(state.toolStation.visible);
    EXPECT_FALSE(state.toolStation.contextDeckExpanded);
}

TEST(EditorSceneWorkspaceLayoutDefaults, KeepsPanelAndUtilityMembershipSeparate) {
    auto registry = MakeScenePaneRegistry();
    const auto keys = ScenePaneKeys();
    const auto state = BuildDefaultWorkspace(registry);

    const auto* right = FindSplit(state.layout, *state.anchors.rightSideRoot);
    ASSERT_NE(right, nullptr);
    const auto* hierarchy = FindPaneGroup(state.layout, right->first);
    const auto* inspector = FindPaneGroup(state.layout, right->second);
    const auto* bottom = FindPaneGroup(state.layout, *state.anchors.bottomStrip.root);
    ASSERT_NE(hierarchy, nullptr);
    ASSERT_NE(inspector, nullptr);
    ASSERT_NE(bottom, nullptr);
    EXPECT_EQ(hierarchy->tabs, std::vector<EditorPaneStableKey>{keys.hierarchy});
    EXPECT_EQ(inspector->tabs, std::vector<EditorPaneStableKey>{keys.inspector});
    EXPECT_EQ(bottom->tabs,
              (std::vector<EditorPaneStableKey>{keys.assetBrowser, keys.console, keys.output}));
}

TEST(EditorSceneWorkspaceLayoutDefaults, PersistsIdealShellExtentsWithoutEmbeddingShellSplits) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);

    EXPECT_NEAR(state.anchors.rightSideRememberedWidth, 320.0F, 0.001F);
    EXPECT_NEAR(state.anchors.bottomStrip.rememberedHeight, 280.0F, 0.001F);
    const auto* main = FindNode(state.layout, state.anchors.mainWorkAreaRoot);
    ASSERT_NE(main, nullptr);
    EXPECT_TRUE(std::holds_alternative<EditorWorkspaceViewportLeaf>(main->content));
}

} // namespace
