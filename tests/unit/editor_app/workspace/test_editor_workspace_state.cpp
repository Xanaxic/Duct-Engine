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

    const auto validated = ::duct::editor::workspace::ValidateLayout(state.layout, roots, registry);

    EXPECT_TRUE(validated.IsOk()) << validated.GetError().Message();
}

TEST(EditorWorkspaceLayoutValidation, RejectsOneNodeOwnedByTwoRoots) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(state.anchors.rightSideRoot.has_value());
    const std::array roots{state.anchors.mainWorkAreaRoot, *state.anchors.rightSideRoot,
                           *state.anchors.rightSideRoot};

    const auto validated = ::duct::editor::workspace::ValidateLayout(state.layout, roots, registry);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsNodeOutsideEveryRoot) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto orphan =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.orphan")},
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

    const auto validated =
        ::duct::editor::workspace::ValidateLayout(state.layout, roots, registryWithOrphan);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsViewportOutsideMainWorkAreaRoot) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(state.anchors.rightSideRoot.has_value());
    const std::array roots{*state.anchors.rightSideRoot, state.anchors.mainWorkAreaRoot,
                           *state.anchors.bottomStrip.root};

    const auto validated = ::duct::editor::workspace::ValidateLayout(state.layout, roots, registry);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsMixedPaneCategoriesInOneGroup) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel", .category = PaneCategory::Panel},
        {.key = "test.utility", .category = PaneCategory::Utility},
    });
    ::duct::editor::workspace::Layout layout;
    const auto viewport = AddNode(layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    const auto mixedGroup =
        AddNode(layout.nodes, ::duct::editor::workspace::PaneGroup{
                                  .tabs = {PaneKey("test.panel"), PaneKey("test.utility")},
                                  .activePane = PaneKey("test.panel")});
    const std::array roots{viewport, mixedGroup};

    const auto validated = ::duct::editor::workspace::ValidateLayout(layout, roots, registry);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsBrokenSplitTopology) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel.a", .category = PaneCategory::Panel},
        {.key = "test.panel.b", .category = PaneCategory::Panel},
    });

    {
        ::duct::editor::workspace::Layout layout;
        const auto viewport = AddNode(layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
        const auto root = AddNode(
            layout.nodes, ::duct::editor::workspace::BinarySplit{
                              .first = viewport, .second = ::duct::editor::workspace::NodeId{99}});
        const std::array roots{root};
        EXPECT_TRUE(::duct::editor::workspace::ValidateLayout(layout, roots, registry).IsErr());
    }
    {
        ::duct::editor::workspace::Layout layout;
        const auto viewport = AddNode(layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
        const auto root =
            AddNode(layout.nodes,
                    ::duct::editor::workspace::BinarySplit{.first = viewport, .second = viewport});
        const std::array roots{root};
        EXPECT_TRUE(::duct::editor::workspace::ValidateLayout(layout, roots, registry).IsErr());
    }
    {
        ::duct::editor::workspace::Layout layout;
        const auto viewport = AddNode(layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
        const auto shared =
            AddNode(layout.nodes,
                    ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.panel.a")},
                                                         .activePane = PaneKey("test.panel.a")});
        const auto other =
            AddNode(layout.nodes,
                    ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.panel.b")},
                                                         .activePane = PaneKey("test.panel.b")});
        const auto main =
            AddNode(layout.nodes,
                    ::duct::editor::workspace::BinarySplit{.first = viewport, .second = shared});
        const auto side = AddNode(
            layout.nodes, ::duct::editor::workspace::BinarySplit{.first = shared, .second = other});
        const std::array roots{main, side};
        EXPECT_TRUE(::duct::editor::workspace::ValidateLayout(layout, roots, registry).IsErr());
    }
}

TEST(EditorWorkspaceLayoutValidation, RejectsInvalidPaneGroupState) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel.a", .category = PaneCategory::Panel},
        {.key = "test.panel.b", .category = PaneCategory::Panel},
    });

    const auto validateSideGroup = [&](::duct::editor::workspace::PaneGroup group) {
        ::duct::editor::workspace::Layout layout;
        const auto viewport = AddNode(layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
        const auto side = AddNode(layout.nodes, std::move(group));
        const std::array roots{viewport, side};
        return ::duct::editor::workspace::ValidateLayout(layout, roots, registry);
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
    ::duct::editor::workspace::Layout layout;
    const auto viewport = AddNode(layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    const auto first = AddNode(
        layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.panel")},
                                                           .activePane = PaneKey("test.panel")});
    const auto second = AddNode(
        layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.panel")},
                                                           .activePane = PaneKey("test.panel")});
    const std::array roots{viewport, first, second};

    EXPECT_TRUE(::duct::editor::workspace::ValidateLayout(layout, roots, registry).IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsInvalidSplitMetadata) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel", .category = PaneCategory::Panel},
    });
    const auto validateSplit = [&](::duct::editor::workspace::SplitAxis axis, float ratio) {
        ::duct::editor::workspace::Layout layout;
        const auto viewport = AddNode(layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
        const auto panel =
            AddNode(layout.nodes,
                    ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.panel")},
                                                         .activePane = PaneKey("test.panel")});
        const auto root = AddNode(layout.nodes, ::duct::editor::workspace::BinarySplit{
                                                    .axis = axis,
                                                    .first = viewport,
                                                    .second = panel,
                                                    .ratio = ratio,
                                                });
        const std::array roots{root};
        return ::duct::editor::workspace::ValidateLayout(layout, roots, registry);
    };

    EXPECT_TRUE(validateSplit(static_cast<::duct::editor::workspace::SplitAxis>(99), 0.5F).IsErr());
    EXPECT_TRUE(validateSplit(::duct::editor::workspace::SplitAxis::LeftRight, 0.0F).IsErr());
    EXPECT_TRUE(validateSplit(::duct::editor::workspace::SplitAxis::LeftRight,
                              std::numeric_limits<float>::quiet_NaN())
                    .IsErr());
}

TEST(EditorWorkspaceLayoutValidation, RejectsViewportOutsideTheSingleMainTree) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel", .category = PaneCategory::Panel},
    });

    {
        ::duct::editor::workspace::Layout layout;
        const auto first = AddNode(layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
        const auto second = AddNode(layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
        const auto root = AddNode(
            layout.nodes, ::duct::editor::workspace::BinarySplit{.first = first, .second = second});
        const std::array roots{root};
        EXPECT_TRUE(::duct::editor::workspace::ValidateLayout(layout, roots, registry).IsErr());
    }
    {
        ::duct::editor::workspace::Layout layout;
        const auto main = AddNode(layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
        const auto floating = AddNode(layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
        layout.floatingRoots.push_back(
            {.root = floating,
             .logicalRect = {.x = 10.0F, .y = 10.0F, .width = 300.0F, .height = 200.0F}});
        const std::array roots{main};
        EXPECT_TRUE(::duct::editor::workspace::ValidateLayout(layout, roots, registry).IsErr());
    }
}

} // namespace
