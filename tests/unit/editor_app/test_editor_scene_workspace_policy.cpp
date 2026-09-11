#include "editor-app/app/workspace/editor_scene_workspace_policy.h"

#include "editor_workspace_test_fixture.h"

#include <gtest/gtest.h>

#include <array>

namespace {

using namespace duct::editor;
using namespace duct::editor::test;

void ExpectAvailability(const duct::Result<SceneDockAvailability>& evaluated,
                        SceneDockAvailability expected) {
    ASSERT_TRUE(evaluated.IsOk()) << evaluated.GetError().Message();
    EXPECT_EQ(evaluated.Unwrap(), expected);
}

TEST(EditorSceneWorkspacePolicy, AcceptsLocalEdgesForPanelAndUtilitySingleOrGroup) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto keys = ScenePaneKeys();
    const std::array panelSingle{keys.hierarchy};
    const std::array panelGroup{keys.hierarchy, keys.inspector};
    const std::array utilitySingle{keys.assetBrowser};
    const std::array utilityGroup{keys.assetBrowser, keys.console};

    for (const auto edge : {SceneDockEdge::Left, SceneDockEdge::Right, SceneDockEdge::Bottom}) {
        for (const auto moving : {std::span<const PaneStableKey>{panelSingle},
                                  std::span<const PaneStableKey>{panelGroup},
                                  std::span<const PaneStableKey>{utilitySingle},
                                  std::span<const PaneStableKey>{utilityGroup}}) {
            const auto evaluated = EvaluateSceneDockPolicy(
                state.layout, state.anchors, registry,
                {.movingPanes = moving,
                 .target = SceneDockEdgeTarget{.scope = SceneDockScope::Local, .edge = edge}});
            ExpectAvailability(evaluated, SceneDockAvailability::Available);
        }
    }
}

TEST(EditorSceneWorkspacePolicy, BottomStripDoesNotCountAsLocalBottom) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const std::array moving{ScenePaneKeys().assetBrowser};

    const auto evaluated =
        EvaluateSceneDockPolicy(state.layout, state.anchors, registry,
                                {.movingPanes = moving,
                                 .target = SceneDockEdgeTarget{.scope = SceneDockScope::Local,
                                                               .edge = SceneDockEdge::Bottom}});

    ExpectAvailability(evaluated, SceneDockAvailability::Available);
}

TEST(EditorSceneWorkspacePolicy, OuterEdgesEnforceContainerCategoryRules) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const std::array panel{ScenePaneKeys().hierarchy};
    const std::array utility{ScenePaneKeys().assetBrowser};

    for (const auto edge : {SceneDockEdge::Left, SceneDockEdge::Right}) {
        ExpectAvailability(
            EvaluateSceneDockPolicy(
                state.layout, state.anchors, registry,
                {.movingPanes = panel,
                 .target = SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = edge}}),
            SceneDockAvailability::Available);
        ExpectAvailability(
            EvaluateSceneDockPolicy(
                state.layout, state.anchors, registry,
                {.movingPanes = utility,
                 .target = SceneDockEdgeTarget{.scope = SceneDockScope::Outer, .edge = edge}}),
            SceneDockAvailability::Available);
    }
    ExpectAvailability(
        EvaluateSceneDockPolicy(state.layout, state.anchors, registry,
                                {.movingPanes = utility,
                                 .target = SceneDockEdgeTarget{.scope = SceneDockScope::Outer,
                                                               .edge = SceneDockEdge::Bottom}}),
        SceneDockAvailability::Available);
    ExpectAvailability(
        EvaluateSceneDockPolicy(state.layout, state.anchors, registry,
                                {.movingPanes = panel,
                                 .target = SceneDockEdgeTarget{.scope = SceneDockScope::Outer,
                                                               .edge = SceneDockEdge::Bottom}}),
        SceneDockAvailability::Unavailable);
}

TEST(EditorSceneWorkspacePolicy, EdgeDockRequiresSplitCapability) {
    auto registry = MakePaneRegistry({
        {.key = "test.panel",
         .category = PaneCategory::Panel,
         .capabilities = PaneCapabilities::Close | PaneCapabilities::Tab},
    });
    ::duct::editor::workspace::NodeArena nodes;
    const auto viewport = AddNode(nodes, ::duct::editor::workspace::ViewportLeaf{});
    const ::duct::editor::workspace::Layout layout{.nodes = std::move(nodes)};
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = viewport,
        .mainWorkAreaRoot = viewport,
        .leftSideRememberedWidth = 320.0F,
        .rightSideRememberedWidth = 320.0F,
        .bottomStrip = SceneWorkspaceBottomStrip{.rememberedHeight = 280.0F},
    };
    const std::array moving{PaneKey("test.panel")};

    ExpectAvailability(
        EvaluateSceneDockPolicy(layout, anchors, registry,
                                {.movingPanes = moving,
                                 .target = SceneDockEdgeTarget{.scope = SceneDockScope::Local,
                                                               .edge = SceneDockEdge::Left}}),
        SceneDockAvailability::Unavailable);
}

TEST(EditorSceneWorkspacePolicy, RejectsSecondLocalBottomAfterSideSplit) {
    auto registry = MakeScenePaneRegistry();
    ::duct::editor::workspace::NodeArena nodes;
    const auto viewport = AddNode(nodes, ::duct::editor::workspace::ViewportLeaf{});
    const auto sideUtility =
        AddNode(nodes, ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().console},
                                                            .activePane = ScenePaneKeys().console});
    const auto viewportRow =
        AddNode(nodes, ::duct::editor::workspace::BinarySplit{
                           .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                           .first = sideUtility,
                           .second = viewport,
                           .ratio = 0.3F});
    const auto ownedBottom =
        AddNode(nodes, ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().output},
                                                            .activePane = ScenePaneKeys().output});
    const auto mainRoot =
        AddNode(nodes, ::duct::editor::workspace::BinarySplit{
                           .axis = ::duct::editor::workspace::SplitAxis::TopBottom,
                           .first = viewportRow,
                           .second = ownedBottom,
                           .ratio = 0.7F});
    const auto bottomRoot = AddNode(
        nodes, ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().assetBrowser},
                                                    .activePane = ScenePaneKeys().assetBrowser});
    const auto hierarchy = AddNode(
        nodes, ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().hierarchy},
                                                    .activePane = ScenePaneKeys().hierarchy});
    const auto inspector = AddNode(
        nodes, ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().inspector},
                                                    .activePane = ScenePaneKeys().inspector});
    const auto rightRoot =
        AddNode(nodes, ::duct::editor::workspace::BinarySplit{
                           .axis = ::duct::editor::workspace::SplitAxis::TopBottom,
                           .first = hierarchy,
                           .second = inspector,
                           .ratio = 0.5F});
    const ::duct::editor::workspace::Layout layout{.nodes = std::move(nodes)};
    const SceneWorkspaceAnchors anchors{
        .viewportLeaf = viewport,
        .mainWorkAreaRoot = mainRoot,
        .rightSideRoot = rightRoot,
        .leftSideRememberedWidth = 320.0F,
        .rightSideRememberedWidth = 320.0F,
        .bottomStrip = SceneWorkspaceBottomStrip{.root = bottomRoot, .rememberedHeight = 280.0F},
    };
    const std::array moving{ScenePaneKeys().assetBrowser};

    const auto evaluated =
        EvaluateSceneDockPolicy(layout, anchors, registry,
                                {.movingPanes = moving,
                                 .target = SceneDockEdgeTarget{.scope = SceneDockScope::Local,
                                                               .edge = SceneDockEdge::Bottom}});

    ExpectAvailability(evaluated, SceneDockAvailability::Unavailable);
}

TEST(EditorSceneWorkspacePolicy, PaneTargetsRequireMatchingCategory) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const auto* right = FindSplit(state.layout, *state.anchors.rightSideRoot);
    ASSERT_NE(right, nullptr);
    const std::array panel{ScenePaneKeys().hierarchy};
    const std::array utility{ScenePaneKeys().assetBrowser};
    const SceneDockPaneTarget target{.paneGroup = right->first,
                                     .placement = SceneDockPlacement::Right};

    ExpectAvailability(EvaluateSceneDockPolicy(state.layout, state.anchors, registry,
                                               {.movingPanes = panel, .target = target}),
                       SceneDockAvailability::Available);
    ExpectAvailability(EvaluateSceneDockPolicy(state.layout, state.anchors, registry,
                                               {.movingPanes = utility, .target = target}),
                       SceneDockAvailability::Unavailable);
}

TEST(EditorSceneWorkspacePolicy, BottomStripRejectsPanelTrees) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    const auto right = *state.anchors.rightSideRoot;
    state.anchors.rightSideRoot = state.anchors.bottomStrip.root;
    state.anchors.bottomStrip.root = right;

    const auto validated = ValidateSceneWorkspacePolicy(state.layout, state.anchors, registry);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorSceneWorkspacePolicy, RejectsUnknownEdgeIdentity) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);
    const std::array moving{ScenePaneKeys().assetBrowser};
    const std::array targets{
        SceneDockEdgeTarget{.scope = static_cast<SceneDockScope>(255), .edge = SceneDockEdge::Left},
        SceneDockEdgeTarget{.scope = SceneDockScope::Local,
                            .edge = static_cast<SceneDockEdge>(255)},
    };

    for (const auto target : targets) {
        EXPECT_TRUE(EvaluateSceneDockPolicy(state.layout, state.anchors, registry,
                                            {.movingPanes = moving, .target = target})
                        .IsErr());
    }
}

} // namespace
