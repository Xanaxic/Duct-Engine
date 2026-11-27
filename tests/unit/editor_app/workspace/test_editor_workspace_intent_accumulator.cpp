#include "editor-app/app/product/composition/editor_workspace_intent_accumulator.h"

#include <gtest/gtest.h>

#include <variant>

namespace duct::editor {
namespace {

TEST(EditorWorkspaceIntentAccumulator, FinishEmitsOrdinaryIntentsThenMovesThenReleases) {
    WorkspaceIntentAccumulator accumulator;
    accumulator.Absorb(workspace::FrameResult{
        .intents = {
            workspace::CloseFloatingWindowIntent{.window = workspace::FloatingWindowId{1}},
            workspace::MovePaneTabIntent{},
            workspace::ReleasePaneTabIntent{},
        }});

    const auto finished = accumulator.Finish();
    ASSERT_EQ(finished.size(), 3U);
    EXPECT_TRUE(std::holds_alternative<workspace::CloseFloatingWindowIntent>(finished[0]));
    EXPECT_TRUE(std::holds_alternative<workspace::MovePaneTabIntent>(finished[1]));
    EXPECT_TRUE(std::holds_alternative<workspace::ReleasePaneTabIntent>(finished[2]));
}

TEST(EditorWorkspaceIntentAccumulator, TargetedTabMoveReplacesUntargetedTabMove) {
    const workspace::NodeId target{7};
    WorkspaceIntentAccumulator accumulator;
    accumulator.Absorb(workspace::FrameResult{
        .intents = {workspace::MovePaneTabIntent{}},
    });
    accumulator.Absorb(workspace::FrameResult{
        .intents = {workspace::MovePaneTabIntent{.destinationPaneGroup = target}},
    });

    const auto finished = accumulator.Finish();
    ASSERT_EQ(finished.size(), 1U);
    const auto* move = std::get_if<workspace::MovePaneTabIntent>(&finished.front());
    ASSERT_NE(move, nullptr);
    ASSERT_TRUE(move->destinationPaneGroup.has_value());
    EXPECT_EQ(*move->destinationPaneGroup, target);
}

TEST(EditorWorkspaceIntentAccumulator, UntargetedTabMoveDoesNotReplaceTargetedTabMove) {
    const workspace::NodeId target{7};
    WorkspaceIntentAccumulator accumulator;
    accumulator.Absorb(workspace::FrameResult{
        .intents = {workspace::MovePaneTabIntent{.destinationPaneGroup = target}},
    });
    accumulator.Absorb(workspace::FrameResult{
        .intents = {workspace::MovePaneTabIntent{}},
    });

    const auto finished = accumulator.Finish();
    ASSERT_EQ(finished.size(), 1U);
    const auto* move = std::get_if<workspace::MovePaneTabIntent>(&finished.front());
    ASSERT_NE(move, nullptr);
    ASSERT_TRUE(move->destinationPaneGroup.has_value());
    EXPECT_EQ(*move->destinationPaneGroup, target);
}

TEST(EditorWorkspaceIntentAccumulator, AbsorbFromTwoHostsKeepsOneMoveBeforeRelease) {
    WorkspaceIntentAccumulator accumulator;
    accumulator.Absorb(workspace::FrameResult{
        .intents = {
            workspace::CloseFloatingWindowIntent{.window = workspace::FloatingWindowId{2}},
            workspace::MovePaneTabIntent{.destinationPaneGroup = workspace::NodeId{3}},
        }});
    accumulator.Absorb(workspace::FrameResult{.intents = {
                                                  workspace::ReleasePaneTabIntent{},
                                              }});

    const auto finished = accumulator.Finish();
    ASSERT_EQ(finished.size(), 3U);
    EXPECT_TRUE(std::holds_alternative<workspace::CloseFloatingWindowIntent>(finished[0]));
    EXPECT_TRUE(std::holds_alternative<workspace::MovePaneTabIntent>(finished[1]));
    EXPECT_TRUE(std::holds_alternative<workspace::ReleasePaneTabIntent>(finished[2]));
}

TEST(EditorWorkspaceIntentAccumulator, TabAndGroupMovesAreRetainedIndependently) {
    const workspace::NodeId tabTarget{4};
    const workspace::NodeId groupTarget{5};
    WorkspaceIntentAccumulator accumulator;
    accumulator.Absorb(workspace::FrameResult{
        .intents = {
            workspace::MovePaneTabIntent{.destinationPaneGroup = tabTarget},
            workspace::MovePaneGroupDragIntent{.destinationPaneGroup = groupTarget},
        }});

    const auto finished = accumulator.Finish();
    ASSERT_EQ(finished.size(), 2U);
    const auto* tabMove = std::get_if<workspace::MovePaneTabIntent>(&finished[0]);
    const auto* groupMove = std::get_if<workspace::MovePaneGroupDragIntent>(&finished[1]);
    ASSERT_NE(tabMove, nullptr);
    ASSERT_NE(groupMove, nullptr);
    ASSERT_TRUE(tabMove->destinationPaneGroup.has_value());
    ASSERT_TRUE(groupMove->destinationPaneGroup.has_value());
    EXPECT_EQ(*tabMove->destinationPaneGroup, tabTarget);
    EXPECT_EQ(*groupMove->destinationPaneGroup, groupTarget);
}

} // namespace
} // namespace duct::editor
