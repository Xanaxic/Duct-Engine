#include "editor-app/app/manager/project_manager/project_manager_finalized_action_queue.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <variant>

namespace {

using namespace duct::editor;

TEST(ProjectManagerFinalizedActionQueue, FinalizedActionsPreserveOrderAndConsumeExactlyOnce) {
    ProjectManagerFinalizedActionQueue queue;

    ASSERT_TRUE(queue.BeginFrame().IsOk());
    ASSERT_TRUE(queue.Stage(ProjectManagerRequestImportProject{}).IsOk());
    ASSERT_TRUE(queue.Stage(ProjectManagerRequestScanFolder{}).IsOk());
    ASSERT_TRUE(queue.FinalizeFrame().IsOk());

    auto consumed = queue.ConsumeFinalized();
    ASSERT_TRUE(consumed.IsOk()) << consumed.GetError().Message();
    ASSERT_EQ(consumed.Unwrap().size(), 2U);
    EXPECT_TRUE(std::holds_alternative<ProjectManagerRequestImportProject>(consumed.Unwrap()[0]));
    EXPECT_TRUE(std::holds_alternative<ProjectManagerRequestScanFolder>(consumed.Unwrap()[1]));

    auto consumedAgain = queue.ConsumeFinalized();
    ASSERT_TRUE(consumedAgain.IsErr());
    EXPECT_EQ(consumedAgain.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ProjectManagerFinalizedActionQueue, AbortedFrameDiscardsStagedActions) {
    ProjectManagerFinalizedActionQueue queue;

    ASSERT_TRUE(queue.BeginFrame().IsOk());
    ASSERT_TRUE(queue.Stage(ProjectManagerRequestResetRecentIndex{}).IsOk());
    ASSERT_TRUE(queue.AbortFrame().IsOk());

    ASSERT_TRUE(queue.BeginFrame().IsOk());
    ASSERT_TRUE(queue.FinalizeFrame().IsOk());
    auto consumed = queue.ConsumeFinalized();
    ASSERT_TRUE(consumed.IsOk()) << consumed.GetError().Message();
    EXPECT_TRUE(consumed.Unwrap().empty());
}

TEST(ProjectManagerFinalizedActionQueue, InvalidStateTransitionsFailExplicitly) {
    ProjectManagerFinalizedActionQueue queue;

    EXPECT_TRUE(queue.Stage(ProjectManagerRequestImportProject{}).IsErr());
    EXPECT_TRUE(queue.FinalizeFrame().IsErr());
    EXPECT_TRUE(queue.AbortFrame().IsErr());

    ASSERT_TRUE(queue.BeginFrame().IsOk());
    EXPECT_TRUE(queue.BeginFrame().IsErr());
    ASSERT_TRUE(queue.FinalizeFrame().IsOk());
    EXPECT_TRUE(queue.Stage(ProjectManagerRequestScanFolder{}).IsErr());
    EXPECT_TRUE(queue.AbortFrame().IsErr());
}

} // namespace
