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

    const auto validated = ValidateWorkspaceLayout(state.layout, roots, registry);

    EXPECT_TRUE(validated.IsOk()) << validated.GetError().Message();
}

TEST(EditorWorkspaceLayoutValidation, RejectsOneNodeOwnedByTwoRoots) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(state.anchors.rightSideRoot.has_value());
    const std::array roots{state.anchors.mainWorkAreaRoot, *state.anchors.rightSideRoot,
                           *state.anchors.rightSideRoot};

    const auto validated = ValidateWorkspaceLayout(state.layout, roots, registry);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsNodeOutsideEveryRoot) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto orphan =
        AddNode(state.layout.nodes, WorkspacePaneGroup{.tabs = {PaneKey("test.orphan")},
                                                             .activePane = PaneKey("test.orphan")});
    (void)orphan;
    auto registryWithOrphan = MakePaneRegistry({
        {.key = "test.scene.hierarchy", .category = PaneCategory::Panel},
        {.key = "test.scene.inspector", .category = PaneCategory::Panel},
        {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
        {.key = "test.scene.console", .category = PaneCategory::Utility},
        {.key = "test.scene.output", .category = PaneCategory::Utility},
        {.key = "test.orphan", .category = PaneCategory::Panel},
    });
    const auto roots = SceneWorkspaceProductRoots(state.anchors);

    const auto validated = ValidateWorkspaceLayout(state.layout, roots, registryWithOrphan);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsViewportOutsideMainWorkAreaRoot) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(state.anchors.rightSideRoot.has_value());
    const std::array roots{*state.anchors.rightSideRoot, state.anchors.mainWorkAreaRoot,
                           *state.anchors.bottomStrip.root};

    const auto validated = ValidateWorkspaceLayout(state.layout, roots, registry);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsMixedPaneCategoriesInOneGroup) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel", .category = PaneCategory::Panel},
        {.key = "test.utility", .category = PaneCategory::Utility},
    });
    WorkspaceLayout layout;
    const auto viewport = AddNode(layout.nodes, WorkspaceViewportLeaf{});
    const auto mixedGroup =
        AddNode(layout.nodes,
                WorkspacePaneGroup{.tabs = {PaneKey("test.panel"), PaneKey("test.utility")},
                                         .activePane = PaneKey("test.panel")});
    const std::array roots{viewport, mixedGroup};

    const auto validated = ValidateWorkspaceLayout(layout, roots, registry);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsBrokenSplitTopology) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel.a", .category = PaneCategory::Panel},
        {.key = "test.panel.b", .category = PaneCategory::Panel},
    });

    {
        WorkspaceLayout layout;
        const auto viewport = AddNode(layout.nodes, WorkspaceViewportLeaf{});
        const auto root =
            AddNode(layout.nodes, WorkspaceBinarySplit{.first = viewport,
                                                             .second = WorkspaceNodeId{99}});
        const std::array roots{root};
        EXPECT_TRUE(ValidateWorkspaceLayout(layout, roots, registry).IsErr());
    }
    {
        WorkspaceLayout layout;
        const auto viewport = AddNode(layout.nodes, WorkspaceViewportLeaf{});
        const auto root = AddNode(
            layout.nodes, WorkspaceBinarySplit{.first = viewport, .second = viewport});
        const std::array roots{root};
        EXPECT_TRUE(ValidateWorkspaceLayout(layout, roots, registry).IsErr());
    }
    {
        WorkspaceLayout layout;
        const auto viewport = AddNode(layout.nodes, WorkspaceViewportLeaf{});
        const auto shared =
            AddNode(layout.nodes, WorkspacePaneGroup{.tabs = {PaneKey("test.panel.a")},
                                                           .activePane = PaneKey("test.panel.a")});
        const auto other =
            AddNode(layout.nodes, WorkspacePaneGroup{.tabs = {PaneKey("test.panel.b")},
                                                           .activePane = PaneKey("test.panel.b")});
        const auto main =
            AddNode(layout.nodes, WorkspaceBinarySplit{.first = viewport, .second = shared});
        const auto side =
            AddNode(layout.nodes, WorkspaceBinarySplit{.first = shared, .second = other});
        const std::array roots{main, side};
        EXPECT_TRUE(ValidateWorkspaceLayout(layout, roots, registry).IsErr());
    }
}

TEST(EditorWorkspaceLayoutValidation, RejectsInvalidPaneGroupState) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel.a", .category = PaneCategory::Panel},
        {.key = "test.panel.b", .category = PaneCategory::Panel},
    });

    const auto validateSideGroup = [&](WorkspacePaneGroup group) {
        WorkspaceLayout layout;
        const auto viewport = AddNode(layout.nodes, WorkspaceViewportLeaf{});
        const auto side = AddNode(layout.nodes, std::move(group));
        const std::array roots{viewport, side};
        return ValidateWorkspaceLayout(layout, roots, registry);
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
        {.key = "test.panel", .category = PaneCategory::Panel},
    });
    WorkspaceLayout layout;
    const auto viewport = AddNode(layout.nodes, WorkspaceViewportLeaf{});
    const auto first =
        AddNode(layout.nodes, WorkspacePaneGroup{.tabs = {PaneKey("test.panel")},
                                                       .activePane = PaneKey("test.panel")});
    const auto second =
        AddNode(layout.nodes, WorkspacePaneGroup{.tabs = {PaneKey("test.panel")},
                                                       .activePane = PaneKey("test.panel")});
    const std::array roots{viewport, first, second};

    EXPECT_TRUE(ValidateWorkspaceLayout(layout, roots, registry).IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsInvalidSplitMetadata) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel", .category = PaneCategory::Panel},
    });
    const auto validateSplit = [&](WorkspaceSplitAxis axis, float ratio) {
        WorkspaceLayout layout;
        const auto viewport = AddNode(layout.nodes, WorkspaceViewportLeaf{});
        const auto panel =
            AddNode(layout.nodes, WorkspacePaneGroup{.tabs = {PaneKey("test.panel")},
                                                           .activePane = PaneKey("test.panel")});
        const auto root = AddNode(layout.nodes, WorkspaceBinarySplit{
                                                    .axis = axis,
                                                    .first = viewport,
                                                    .second = panel,
                                                    .ratio = ratio,
                                                });
        const std::array roots{root};
        return ValidateWorkspaceLayout(layout, roots, registry);
    };

    EXPECT_TRUE(validateSplit(static_cast<WorkspaceSplitAxis>(99), 0.5F).IsErr());
    EXPECT_TRUE(validateSplit(WorkspaceSplitAxis::LeftRight, 0.0F).IsErr());
    EXPECT_TRUE(
        validateSplit(WorkspaceSplitAxis::LeftRight, std::numeric_limits<float>::quiet_NaN())
            .IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsViewportOutsideTheSingleMainTree) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel", .category = PaneCategory::Panel},
    });

    {
        WorkspaceLayout layout;
        const auto first = AddNode(layout.nodes, WorkspaceViewportLeaf{});
        const auto second = AddNode(layout.nodes, WorkspaceViewportLeaf{});
        const auto root =
            AddNode(layout.nodes, WorkspaceBinarySplit{.first = first, .second = second});
        const std::array roots{root};
        EXPECT_TRUE(ValidateWorkspaceLayout(layout, roots, registry).IsErr());
    }
    {
        WorkspaceLayout layout;
        const auto main = AddNode(layout.nodes, WorkspaceViewportLeaf{});
        const auto floating = AddNode(layout.nodes, WorkspaceViewportLeaf{});
        layout.floatingRoots.push_back(
            {.root = floating,
             .logicalRect = {.x = 10.0F, .y = 10.0F, .width = 300.0F, .height = 200.0F}});
        const std::array roots{main};
        EXPECT_TRUE(ValidateWorkspaceLayout(layout, roots, registry).IsErr());
    }
}

} // namespace
