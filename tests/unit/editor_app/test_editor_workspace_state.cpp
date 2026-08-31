#include "editor-app/app/workspace/editor_workspace_state.h"

#include "editor_workspace_test_fixture.h"

#include <gtest/gtest.h>

#include <array>
#include <limits>

namespace {

using namespace duct::editor;
using namespace duct::editor::test;

TEST(EditorWorkspaceLayoutValidation, AcceptsDisjointExactlyReachableProductRoots) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto roots = SceneWorkspaceProductRoots(state.anchors);

    const auto validated = ValidateEditorWorkspaceLayout(state.layout, roots, registry);

    EXPECT_TRUE(validated.IsOk()) << validated.GetError().Message();
}

TEST(EditorWorkspaceLayoutValidation, RejectsOneNodeOwnedByTwoRoots) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(state.anchors.rightSideRoot.has_value());
    const std::array roots{state.anchors.mainWorkAreaRoot, *state.anchors.rightSideRoot,
                           *state.anchors.rightSideRoot};

    const auto validated = ValidateEditorWorkspaceLayout(state.layout, roots, registry);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsNodeOutsideEveryRoot) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto orphan =
        AddNode(state.layout.nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.orphan")},
                                                             .activePane = PaneKey("test.orphan")});
    (void)orphan;
    auto registryWithOrphan = MakePaneRegistry({
        {.key = "test.scene.hierarchy", .category = EditorPaneCategory::Panel},
        {.key = "test.scene.inspector", .category = EditorPaneCategory::Panel},
        {.key = "test.scene.asset_browser", .category = EditorPaneCategory::Utility},
        {.key = "test.scene.console", .category = EditorPaneCategory::Utility},
        {.key = "test.scene.output", .category = EditorPaneCategory::Utility},
        {.key = "test.orphan", .category = EditorPaneCategory::Panel},
    });
    const auto roots = SceneWorkspaceProductRoots(state.anchors);

    const auto validated = ValidateEditorWorkspaceLayout(state.layout, roots, registryWithOrphan);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsViewportOutsideMainWorkAreaRoot) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(state.anchors.rightSideRoot.has_value());
    const std::array roots{*state.anchors.rightSideRoot, state.anchors.mainWorkAreaRoot,
                           *state.anchors.bottomStrip.root};

    const auto validated = ValidateEditorWorkspaceLayout(state.layout, roots, registry);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsMixedPaneCategoriesInOneGroup) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel", .category = EditorPaneCategory::Panel},
        {.key = "test.utility", .category = EditorPaneCategory::Utility},
    });
    EditorWorkspaceLayout layout;
    const auto viewport = AddNode(layout.nodes, EditorWorkspaceViewportLeaf{});
    const auto mixedGroup =
        AddNode(layout.nodes,
                EditorWorkspacePaneGroup{.tabs = {PaneKey("test.panel"), PaneKey("test.utility")},
                                         .activePane = PaneKey("test.panel")});
    const std::array roots{viewport, mixedGroup};

    const auto validated = ValidateEditorWorkspaceLayout(layout, roots, registry);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsBrokenSplitTopology) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel.a", .category = EditorPaneCategory::Panel},
        {.key = "test.panel.b", .category = EditorPaneCategory::Panel},
    });

    {
        EditorWorkspaceLayout layout;
        const auto viewport = AddNode(layout.nodes, EditorWorkspaceViewportLeaf{});
        const auto root =
            AddNode(layout.nodes, EditorWorkspaceBinarySplit{.first = viewport,
                                                             .second = EditorWorkspaceNodeId{99}});
        const std::array roots{root};
        EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, roots, registry).IsErr());
    }
    {
        EditorWorkspaceLayout layout;
        const auto viewport = AddNode(layout.nodes, EditorWorkspaceViewportLeaf{});
        const auto root = AddNode(
            layout.nodes, EditorWorkspaceBinarySplit{.first = viewport, .second = viewport});
        const std::array roots{root};
        EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, roots, registry).IsErr());
    }
    {
        EditorWorkspaceLayout layout;
        const auto viewport = AddNode(layout.nodes, EditorWorkspaceViewportLeaf{});
        const auto shared =
            AddNode(layout.nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.panel.a")},
                                                           .activePane = PaneKey("test.panel.a")});
        const auto other =
            AddNode(layout.nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.panel.b")},
                                                           .activePane = PaneKey("test.panel.b")});
        const auto main =
            AddNode(layout.nodes, EditorWorkspaceBinarySplit{.first = viewport, .second = shared});
        const auto side =
            AddNode(layout.nodes, EditorWorkspaceBinarySplit{.first = shared, .second = other});
        const std::array roots{main, side};
        EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, roots, registry).IsErr());
    }
}

TEST(EditorWorkspaceLayoutValidation, RejectsInvalidPaneGroupState) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel.a", .category = EditorPaneCategory::Panel},
        {.key = "test.panel.b", .category = EditorPaneCategory::Panel},
    });

    const auto validateSideGroup = [&](EditorWorkspacePaneGroup group) {
        EditorWorkspaceLayout layout;
        const auto viewport = AddNode(layout.nodes, EditorWorkspaceViewportLeaf{});
        const auto side = AddNode(layout.nodes, std::move(group));
        const std::array roots{viewport, side};
        return ValidateEditorWorkspaceLayout(layout, roots, registry);
    };

    EXPECT_TRUE(validateSideGroup({}).IsErr());
    EXPECT_TRUE(validateSideGroup(
                    {.tabs = {PaneKey("test.panel.a")}, .activePane = PaneKey("test.panel.b")})
                    .IsErr());
    EXPECT_TRUE(validateSideGroup({.tabs = {PaneKey("test.panel.a"), PaneKey("test.panel.a")},
                                   .activePane = PaneKey("test.panel.a")})
                    .IsErr());
    EXPECT_TRUE(validateSideGroup({.tabs = {PaneKey("test.unregistered")},
                                   .activePane = PaneKey("test.unregistered")})
                    .IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsPaneOwnedByMultipleGroups) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel", .category = EditorPaneCategory::Panel},
    });
    EditorWorkspaceLayout layout;
    const auto viewport = AddNode(layout.nodes, EditorWorkspaceViewportLeaf{});
    const auto first =
        AddNode(layout.nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.panel")},
                                                       .activePane = PaneKey("test.panel")});
    const auto second =
        AddNode(layout.nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.panel")},
                                                       .activePane = PaneKey("test.panel")});
    const std::array roots{viewport, first, second};

    EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, roots, registry).IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsInvalidSplitMetadata) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel", .category = EditorPaneCategory::Panel},
    });
    const auto validateSplit = [&](EditorWorkspaceSplitAxis axis, float ratio) {
        EditorWorkspaceLayout layout;
        const auto viewport = AddNode(layout.nodes, EditorWorkspaceViewportLeaf{});
        const auto panel =
            AddNode(layout.nodes, EditorWorkspacePaneGroup{.tabs = {PaneKey("test.panel")},
                                                           .activePane = PaneKey("test.panel")});
        const auto root = AddNode(layout.nodes, EditorWorkspaceBinarySplit{
                                                    .axis = axis,
                                                    .first = viewport,
                                                    .second = panel,
                                                    .ratio = ratio,
                                                });
        const std::array roots{root};
        return ValidateEditorWorkspaceLayout(layout, roots, registry);
    };

    EXPECT_TRUE(validateSplit(static_cast<EditorWorkspaceSplitAxis>(99), 0.5F).IsErr());
    EXPECT_TRUE(validateSplit(EditorWorkspaceSplitAxis::LeftRight, 0.0F).IsErr());
    EXPECT_TRUE(
        validateSplit(EditorWorkspaceSplitAxis::LeftRight, std::numeric_limits<float>::quiet_NaN())
            .IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsViewportOutsideTheSingleMainTree) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel", .category = EditorPaneCategory::Panel},
    });

    {
        EditorWorkspaceLayout layout;
        const auto first = AddNode(layout.nodes, EditorWorkspaceViewportLeaf{});
        const auto second = AddNode(layout.nodes, EditorWorkspaceViewportLeaf{});
        const auto root =
            AddNode(layout.nodes, EditorWorkspaceBinarySplit{.first = first, .second = second});
        const std::array roots{root};
        EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, roots, registry).IsErr());
    }
    {
        EditorWorkspaceLayout layout;
        const auto main = AddNode(layout.nodes, EditorWorkspaceViewportLeaf{});
        const auto floating = AddNode(layout.nodes, EditorWorkspaceViewportLeaf{});
        layout.floatingRoots.push_back(
            {.root = floating,
             .logicalRect = {.x = 10.0F, .y = 10.0F, .width = 300.0F, .height = 200.0F}});
        const std::array roots{main};
        EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, roots, registry).IsErr());
    }
}

} // namespace
