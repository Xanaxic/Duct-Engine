#include "editor-app/app/manager/project_manager/project_manager_finalized_action_queue.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <variant>

namespace {

using namespace duct::editor;

TEST(ProjectManagerFinalizedActionQueue, FinalizedActionsPreserveOrderAndConsumeExactlyOnce) {
    project_manager::FinalizedActionQueue queue;

    ASSERT_TRUE(queue.BeginFrame().IsOk());
    ASSERT_TRUE(queue.Stage(project_manager::RequestImportProject{}).IsOk());
    ASSERT_TRUE(queue.Stage(project_manager::RequestScanFolder{}).IsOk());
    ASSERT_TRUE(queue.FinalizeFrame().IsOk());

    auto consumed = queue.ConsumeFinalized();
    ASSERT_TRUE(consumed.IsOk()) << consumed.GetError().Message();
    ASSERT_EQ(consumed.Unwrap().size(), 2U);
    EXPECT_TRUE(
        std::holds_alternative<project_manager::RequestImportProject>(consumed.Unwrap()[0]));
    EXPECT_TRUE(std::holds_alternative<project_manager::RequestScanFolder>(consumed.Unwrap()[1]));

    auto consumedAgain = queue.ConsumeFinalized();
    ASSERT_TRUE(consumedAgain.IsErr());
    EXPECT_EQ(consumedAgain.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerFinalizedActionQueue, AbortedFrameDiscardsStagedActions) {
    project_manager::FinalizedActionQueue queue;

    ASSERT_TRUE(queue.BeginFrame().IsOk());
    ASSERT_TRUE(queue.Stage(project_manager::RequestResetRecentIndex{}).IsOk());
    ASSERT_TRUE(queue.AbortFrame().IsOk());

    ASSERT_TRUE(queue.BeginFrame().IsOk());
    ASSERT_TRUE(queue.FinalizeFrame().IsOk());
    auto consumed = queue.ConsumeFinalized();
    ASSERT_TRUE(consumed.IsOk()) << consumed.GetError().Message();
    EXPECT_TRUE(consumed.Unwrap().empty());
}

TEST(ProjectManagerFinalizedActionQueue, InvalidStateTransitionsFailExplicitly) {
    project_manager::FinalizedActionQueue queue;

    EXPECT_TRUE(queue.Stage(project_manager::RequestImportProject{}).IsErr());
    EXPECT_TRUE(queue.FinalizeFrame().IsErr());
    EXPECT_TRUE(queue.AbortFrame().IsErr());

    ASSERT_TRUE(queue.BeginFrame().IsOk());
    EXPECT_TRUE(queue.BeginFrame().IsErr());
    ASSERT_TRUE(queue.FinalizeFrame().IsOk());
    EXPECT_TRUE(queue.Stage(project_manager::RequestScanFolder{}).IsErr());
    EXPECT_TRUE(queue.AbortFrame().IsErr());
}

} // namespace
