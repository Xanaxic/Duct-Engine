#include "editor-app/app/workspace/editor_workspace_accepted_state.h"
#include "editor-app/app/workspace/editor_workspace_layout_ops.h"

#include "editor_workspace_test_fixture.h"

#include <gtest/gtest.h>

namespace {

using namespace duct::editor;
using namespace duct::editor::test;

TEST(EditorWorkspaceAcceptedStateValidation, AcceptsCurrentProductState) {
    auto registry = MakeScenePaneRegistry();
    const auto state = BuildDefaultWorkspace(registry);

    const auto validated = ::duct::editor::workspace::ValidateAcceptedState(state, registry);

    EXPECT_TRUE(validated.IsOk()) << validated.GetError().Message();
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsInvalidRememberedShellExtents) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    state.anchors.rightSideRememberedWidth = 0.0F;

    EXPECT_TRUE(::duct::editor::workspace::ValidateAcceptedState(state, registry).IsErr());

    state = BuildDefaultWorkspace(registry);
    state.anchors.bottomStrip.rememberedHeight = -1.0F;
    EXPECT_TRUE(::duct::editor::workspace::ValidateAcceptedState(state, registry).IsErr());

    state = BuildDefaultWorkspace(registry);
    state.anchors.bottomStrip.coverage = static_cast<BottomStripCoverage>(255);
    EXPECT_TRUE(::duct::editor::workspace::ValidateAcceptedState(state, registry).IsErr());
}

TEST(EditorWorkspaceAcceptedStateValidation, AcceptsTypedContainerRecovery) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(::duct::editor::workspace::RemovePaneTab(
                    state.layout, *state.anchors.bottomStrip.root, ScenePaneKeys().output)
                    .IsOk());
    state.hidden.panes.push_back({
        .pane = ScenePaneKeys().output,
        .recovery =
            ::duct::editor::workspace::DockedPaneRecovery{
                .candidates = {::duct::editor::workspace::ContainerRecoveryCandidate{
                    .container = ::duct::editor::workspace::Container::BottomStrip}},
            },
    });

    const auto validated = ::duct::editor::workspace::ValidateAcceptedState(state, registry);

    EXPECT_TRUE(validated.IsOk()) << validated.GetError().Message();
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsVisiblePaneDuplicatedInHiddenState) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    state.hidden.panes.push_back({
        .pane = ScenePaneKeys().hierarchy,
        .recovery = ::duct::editor::workspace::DockedPaneRecovery{},
    });

    EXPECT_TRUE(::duct::editor::workspace::ValidateAcceptedState(state, registry).IsErr());
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsInvalidRecoveryTarget) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(::duct::editor::workspace::RemovePaneTab(
                    state.layout, *state.anchors.bottomStrip.root, ScenePaneKeys().output)
                    .IsOk());
    state.hidden.panes.push_back({
        .pane = ScenePaneKeys().output,
        .recovery =
            ::duct::editor::workspace::DockedPaneRecovery{
                .candidates = {::duct::editor::workspace::TabRecoveryCandidate{
                    .paneGroup = state.anchors.viewportLeaf,
                    .tabIndex = 0U,
                }}},
    });

    EXPECT_TRUE(::duct::editor::workspace::ValidateAcceptedState(state, registry).IsErr());
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsUnknownFloatingRecoveryGroup) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildDefaultWorkspace(registry);
    ASSERT_TRUE(::duct::editor::workspace::RemovePaneTab(
                    state.layout, *state.anchors.bottomStrip.root, ScenePaneKeys().output)
                    .IsOk());
    state.hidden.panes.push_back({
        .pane = ScenePaneKeys().output,
        .recovery =
            ::duct::editor::workspace::FloatingPaneRecovery{
                .group = ::duct::editor::workspace::RecoveryGroupId{7},
            },
    });

    EXPECT_TRUE(::duct::editor::workspace::ValidateAcceptedState(state, registry).IsErr());
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsInvalidFloatingRootGeometry) {
    auto registry = MakePaneRegistry({
        {.key = "test.scene.hierarchy", .category = PaneCategory::Panel},
        {.key = "test.scene.inspector", .category = PaneCategory::Panel},
        {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
        {.key = "test.scene.console", .category = PaneCategory::Utility},
        {.key = "test.scene.output", .category = PaneCategory::Utility},
        {.key = "test.plugin.panel", .category = PaneCategory::Panel},
    });
    auto state = BuildDefaultWorkspace(registry);
    const auto floating =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {PaneKey("test.plugin.panel")},
                                                     .activePane = PaneKey("test.plugin.panel")});
    state.layout.floatingRoots.push_back(
        {.root = floating,
         .logicalRect = {.x = 20.0F, .y = 20.0F, .width = -1.0F, .height = 300.0F}});

    EXPECT_TRUE(::duct::editor::workspace::ValidateAcceptedState(state, registry).IsErr());
}

} // namespace
