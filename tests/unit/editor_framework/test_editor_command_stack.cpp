#include "engine/ui/editor_framework/editor_command.h"
#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <string_view>

namespace {

/// Test-local mock context so framework tests do not need to pull in the
/// documents target.  The test commands below ignore the context entirely.
class MockCommandContext final : public duct::editor_framework::ICommandContext {
  public:
    auto DocumentType() const noexcept -> duct::editor_framework::DocumentType override {
        return duct::editor_framework::DocumentType::Scene;
    }
};

class AddValueCommand final : public duct::editor_framework::ICommand {
  public:
    AddValueCommand(int& value, int delta, bool shouldFail = false, bool sourceInput = true)
        : value_(value), delta_(delta), shouldFail_(shouldFail), sourceInput_(sourceInput) {}

    auto Apply(duct::editor_framework::ICommandContext&) -> duct::Result<void> override {
        if (shouldFail_) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "apply failed",
                                           duct::ErrorSubsystem::Editor);
        }
        value_ += delta_;
        applied_ = true;
        return duct::Result<void>::Ok();
    }

    auto Revert(duct::editor_framework::ICommandContext&) -> duct::Result<void> override {
        if (!applied_) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "not applied",
                                           duct::ErrorSubsystem::Editor);
        }
        value_ -= delta_;
        applied_ = false;
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto Label() const -> std::string_view override { return "AddValue"; }
    auto ChangesSourceInputs() const noexcept -> bool override { return sourceInput_; }

  private:
    int& value_;
    int delta_ = 0;
    bool shouldFail_ = false;
    bool sourceInput_ = true;
    bool applied_ = false;
};

class TrackedAddCommand final : public duct::editor_framework::ICommand {
  public:
    TrackedAddCommand(int& value, int delta, int& liveCount, int& destroyedCount)
        : value_(value), delta_(delta), liveCount_(liveCount), destroyedCount_(destroyedCount) {
        ++liveCount_;
    }

    ~TrackedAddCommand() override {
        --liveCount_;
        ++destroyedCount_;
    }

    auto Apply(duct::editor_framework::ICommandContext&) -> duct::Result<void> override {
        value_ += delta_;
        return duct::Result<void>::Ok();
    }

    auto Revert(duct::editor_framework::ICommandContext&) -> duct::Result<void> override {
        value_ -= delta_;
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto Label() const -> std::string_view override { return "TrackedAdd"; }

  private:
    int& value_;
    int delta_ = 0;
    int& liveCount_;
    int& destroyedCount_;
};

class MergeSetValueCommand final : public duct::editor_framework::ICommand {
  public:
    MergeSetValueCommand(int& value, int key, int newValue)
        : value_(value), key_(key), oldValue_(value), newValue_(newValue) {}

    auto Apply(duct::editor_framework::ICommandContext&) -> duct::Result<void> override {
        value_ = newValue_;
        return duct::Result<void>::Ok();
    }

    auto Revert(duct::editor_framework::ICommandContext&) -> duct::Result<void> override {
        value_ = oldValue_;
        return duct::Result<void>::Ok();
    }

    auto MergeWith(const ICommand& other) -> bool override {
        const auto* rhs = dynamic_cast<const MergeSetValueCommand*>(&other);
        if (rhs == nullptr || rhs->key_ != key_) {
            return false;
        }
        newValue_ = rhs->newValue_;
        return true;
    }

    [[nodiscard]] auto Label() const -> std::string_view override { return "MergeSetValue"; }

  private:
    int& value_;
    int key_ = 0;
    int oldValue_ = 0;
    int newValue_ = 0;
};

class FailRevertCommand final : public duct::editor_framework::ICommand {
  public:
    explicit FailRevertCommand(int& value, int newValue) : value_(value), newValue_(newValue) {}

    auto Apply(duct::editor_framework::ICommandContext&) -> duct::Result<void> override {
        value_ = newValue_;
        return duct::Result<void>::Ok();
    }

    auto Revert(duct::editor_framework::ICommandContext&) -> duct::Result<void> override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "revert failed",
                                       duct::ErrorSubsystem::Editor);
    }

    [[nodiscard]] auto Label() const -> std::string_view override { return "FailRevert"; }

  private:
    int& value_;
    int newValue_ = 0;
};

TEST(EditorCommandStack, ExecuteUndoRedoAndSavePointDirtyState) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    int value = 0;

    EXPECT_FALSE(stack.IsDirty());

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), ctx).IsOk());
    EXPECT_EQ(value, 1);
    EXPECT_TRUE(stack.CanUndo());
    EXPECT_FALSE(stack.CanRedo());
    EXPECT_TRUE(stack.IsDirty());

    stack.MarkSavePoint();
    EXPECT_FALSE(stack.IsDirty());

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 2), ctx).IsOk());
    EXPECT_EQ(value, 3);
    EXPECT_TRUE(stack.IsDirty());

    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(value, 1);
    EXPECT_FALSE(stack.IsDirty());

    ASSERT_TRUE(stack.Redo(ctx).IsOk());
    EXPECT_EQ(value, 3);
    EXPECT_TRUE(stack.IsDirty());
}

TEST(EditorCommandStack, ExecuteFailureDoesNotMutateStack) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    int value = 0;

    auto result = stack.Execute(std::make_unique<AddValueCommand>(value, 1, true), ctx);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(value, 0);
    EXPECT_FALSE(stack.CanUndo());
    EXPECT_FALSE(stack.IsDirty());
}

TEST(EditorCommandStack, ExecuteAfterUndoClearsRedo) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    int value = 0;

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), ctx).IsOk());
    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 2), ctx).IsOk());
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    ASSERT_EQ(value, 1);
    ASSERT_TRUE(stack.CanRedo());

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 4), ctx).IsOk());
    EXPECT_EQ(value, 5);
    EXPECT_FALSE(stack.CanRedo());
}

// 40 edits stay under the default 256-step cap, so the whole sequence must
// remain walkable backwards and forwards without truncation.
TEST(EditorCommandStack, ShortHistoryRemainsFullyWalkableUnderDefaultLimit) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    int value = 0;
    constexpr int kCommandCount = 40;

    for (int index = 0; index < kCommandCount; ++index) {
        ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), ctx).IsOk());
    }
    ASSERT_EQ(value, kCommandCount);
    ASSERT_TRUE(stack.CanUndo());

    for (int index = 0; index < kCommandCount; ++index) {
        ASSERT_TRUE(stack.Undo(ctx).IsOk());
    }
    EXPECT_EQ(value, 0);
    EXPECT_FALSE(stack.CanUndo());
    EXPECT_TRUE(stack.CanRedo());

    for (int index = 0; index < kCommandCount; ++index) {
        ASSERT_TRUE(stack.Redo(ctx).IsOk());
    }
    EXPECT_EQ(value, kCommandCount);
    EXPECT_FALSE(stack.CanRedo());
}

TEST(EditorCommandStack, DefaultHistoryLimitKeepsTwoHundredFiftySixNewestEntries) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    int value = 0;

    EXPECT_EQ(stack.GetHistoryLimit(), duct::editor_framework::CommandStack::kDefaultHistoryLimit);
    EXPECT_EQ(stack.GetHistoryLimit(), 256U);

    constexpr int kCommandCount = 257;
    for (int index = 0; index < kCommandCount; ++index) {
        ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), ctx).IsOk());
    }

    EXPECT_EQ(value, kCommandCount);
    EXPECT_EQ(stack.GetHistoryCount(), 256U);
    EXPECT_EQ(stack.GetUndoCursor(), 256U);
    EXPECT_EQ(stack.GetRedoCount(), 0U);

    for (int index = 0; index < 256; ++index) {
        ASSERT_TRUE(stack.Undo(ctx).IsOk());
    }
    // Only the dropped oldest entry added 1, so the surviving history unwinds to 1.
    EXPECT_EQ(value, 1);
    EXPECT_FALSE(stack.CanUndo());
}

TEST(EditorCommandStack, HistoryBeyondLimitDropsOldestAndKeepsRemainingHistoryUndoable) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    int value = 0;

    stack.SetHistoryLimit(4);
    for (int index = 0; index < 6; ++index) {
        ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), ctx).IsOk());
    }

    EXPECT_EQ(value, 6);
    EXPECT_EQ(stack.GetHistoryCount(), 4U);
    EXPECT_EQ(stack.GetUndoCursor(), 4U);
    EXPECT_EQ(stack.GetRedoCount(), 0U);

    for (int index = 0; index < 4; ++index) {
        ASSERT_TRUE(stack.Undo(ctx).IsOk());
    }
    EXPECT_EQ(value, 2);
    EXPECT_EQ(stack.GetUndoCursor(), 0U);
    EXPECT_FALSE(stack.CanUndo());

    for (int index = 0; index < 4; ++index) {
        ASSERT_TRUE(stack.Redo(ctx).IsOk());
    }
    EXPECT_EQ(value, 6);
    EXPECT_FALSE(stack.CanRedo());
}

TEST(EditorCommandStack, HistoryLimitReleasesDroppedCommandPayloads) {
    // Counters must outlive the stack: commands read them from their destructors, and locals are
    // destroyed in reverse declaration order.
    int value = 0;
    int liveCommands = 0;
    int destroyedCommands = 0;
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;

    stack.SetHistoryLimit(2);
    for (int index = 0; index < 2; ++index) {
        ASSERT_TRUE(stack
                        .Execute(std::make_unique<TrackedAddCommand>(value, 1, liveCommands,
                                                                     destroyedCommands),
                                 ctx)
                        .IsOk());
    }
    EXPECT_EQ(liveCommands, 2);
    EXPECT_EQ(destroyedCommands, 0);

    ASSERT_TRUE(
        stack
            .Execute(std::make_unique<TrackedAddCommand>(value, 1, liveCommands, destroyedCommands),
                     ctx)
            .IsOk());
    EXPECT_EQ(liveCommands, 2);
    EXPECT_EQ(destroyedCommands, 1);

    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    ASSERT_TRUE(
        stack
            .Execute(std::make_unique<TrackedAddCommand>(value, 1, liveCommands, destroyedCommands),
                     ctx)
            .IsOk());
    // The undone command is gone along with the replaced redo branch.
    EXPECT_EQ(liveCommands, 2);
    EXPECT_EQ(destroyedCommands, 2);

    stack.SetHistoryLimit(1);
    EXPECT_EQ(stack.GetHistoryCount(), 1U);
    EXPECT_EQ(liveCommands, 1);
    EXPECT_EQ(destroyedCommands, 3);
}

TEST(EditorCommandStack, ZeroHistoryLimitDisablesTruncation) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    int value = 0;

    stack.SetHistoryLimit(0);
    EXPECT_EQ(stack.GetHistoryLimit(), 0U);

    constexpr int kCommandCount = 300;
    for (int index = 0; index < kCommandCount; ++index) {
        ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), ctx).IsOk());
    }

    EXPECT_EQ(stack.GetHistoryCount(), static_cast<std::size_t>(kCommandCount));
    EXPECT_EQ(stack.GetUndoCursor(), static_cast<std::size_t>(kCommandCount));

    // Re-applying a cap trims immediately down to the newest entries.
    stack.SetHistoryLimit(10);
    EXPECT_EQ(stack.GetHistoryCount(), 10U);
    EXPECT_EQ(stack.GetUndoCursor(), 10U);
    EXPECT_TRUE(stack.CanUndo());
}

TEST(EditorCommandStack, DroppingTheSavedEntryInvalidatesTheSavePoint) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    int value = 0;

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), ctx).IsOk());
    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 2), ctx).IsOk());
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    stack.MarkSavePoint();
    ASSERT_FALSE(stack.IsDirty());

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 4), ctx).IsOk());
    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 8), ctx).IsOk());
    ASSERT_TRUE(stack.IsDirty());

    stack.SetHistoryLimit(1);
    EXPECT_EQ(stack.GetHistoryCount(), 1U);
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(value, 5);
    EXPECT_FALSE(stack.CanUndo());
    // The saved state was dropped with the oldest entries; reaching the oldest
    // surviving state must not be reported as returning to it.
    EXPECT_TRUE(stack.IsDirty());
}

TEST(EditorCommandStack, HistoryLimitKeepsMergeGestureCancelConsistent) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    const duct::editor_framework::CommandMergeKey gesture{.gestureId = 601};
    int value = 0;

    stack.SetHistoryLimit(3);
    for (int index = 0; index < 3; ++index) {
        ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), ctx).IsOk());
    }

    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 5, 100), ctx, gesture).IsOk());
    EXPECT_EQ(stack.GetHistoryCount(), 3U);

    ASSERT_TRUE(stack.CancelMergeGesture(gesture, ctx).IsOk());
    EXPECT_EQ(value, 3);
    EXPECT_EQ(stack.GetHistoryCount(), 2U);

    // Cancel kept the remaining history revertible even though the gesture
    // pushed out the oldest entry.
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(value, 1);
    EXPECT_FALSE(stack.CanUndo());
}

TEST(EditorCommandStack, HistoryLimitTrimsWhenEmptyMergeGestureRestoresRedoBranch) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    const duct::editor_framework::CommandMergeKey gesture{.gestureId = 602};
    int value = 0;

    stack.SetHistoryLimit(2);
    for (int index = 0; index < 3; ++index) {
        ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), ctx).IsOk());
    }
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    ASSERT_EQ(value, 2);

    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    stack.SetHistoryLimit(1);
    ASSERT_TRUE(stack.CommitMergeGesture(gesture).IsOk());

    EXPECT_EQ(stack.GetHistoryCount(), 1U);
    EXPECT_EQ(stack.GetUndoCursor(), 0U);
    EXPECT_TRUE(stack.CanRedo());
    ASSERT_TRUE(stack.Redo(ctx).IsOk());
    EXPECT_EQ(value, 3);
}

TEST(EditorCommandStack, MergedCommandKeepsSingleUndoStep) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    const duct::editor_framework::CommandMergeKey dragGesture{.gestureId = 42};
    int value = 0;

    ASSERT_TRUE(stack.Execute(std::make_unique<MergeSetValueCommand>(value, 7, 1), ctx, dragGesture)
                    .IsOk());
    ASSERT_TRUE(stack.Execute(std::make_unique<MergeSetValueCommand>(value, 7, 2), ctx, dragGesture)
                    .IsOk());
    EXPECT_EQ(value, 2);

    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(value, 0);
    EXPECT_FALSE(stack.CanUndo());
}

TEST(EditorCommandStack, SamePropertyDifferentGesturesDoNotMerge) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    int value = 0;

    ASSERT_TRUE(stack
                    .Execute(std::make_unique<MergeSetValueCommand>(value, 7, 1), ctx,
                             duct::editor_framework::CommandMergeKey{.gestureId = 101})
                    .IsOk());
    ASSERT_TRUE(stack
                    .Execute(std::make_unique<MergeSetValueCommand>(value, 7, 2), ctx,
                             duct::editor_framework::CommandMergeKey{.gestureId = 102})
                    .IsOk());
    EXPECT_EQ(value, 2);

    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(value, 1);
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(value, 0);
}

TEST(EditorCommandStack, DiscreteCheckboxStyleEditsDoNotMergeWithoutGestureKey) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    int checked = 0;

    ASSERT_TRUE(stack.Execute(std::make_unique<MergeSetValueCommand>(checked, 1, 1), ctx).IsOk());
    ASSERT_TRUE(stack.Execute(std::make_unique<MergeSetValueCommand>(checked, 1, 0), ctx).IsOk());
    EXPECT_EQ(checked, 0);

    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(checked, 1);
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(checked, 0);
}

TEST(EditorCommandStack, UndoBackToSavePointAfterGestureMergeClearsDirty) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    const duct::editor_framework::CommandMergeKey dragGesture{.gestureId = 9001};
    int value = 0;

    ASSERT_TRUE(stack.Execute(std::make_unique<MergeSetValueCommand>(value, 1, 1), ctx).IsOk());
    stack.MarkSavePoint();
    ASSERT_FALSE(stack.IsDirty());

    ASSERT_TRUE(stack.Execute(std::make_unique<MergeSetValueCommand>(value, 1, 2), ctx, dragGesture)
                    .IsOk());
    ASSERT_TRUE(stack.Execute(std::make_unique<MergeSetValueCommand>(value, 1, 3), ctx, dragGesture)
                    .IsOk());
    EXPECT_TRUE(stack.IsDirty());

    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(value, 1);
    EXPECT_FALSE(stack.IsDirty());
}

TEST(EditorCommandStack, ExplicitMergeGestureCommitsAsOneUndoStep) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    const duct::editor_framework::CommandMergeKey gesture{.gestureId = 501};
    int value = 0;

    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 4, 3), ctx, gesture).IsOk());
    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 4, 9), ctx, gesture).IsOk());
    EXPECT_FALSE(stack.CanUndo());
    ASSERT_TRUE(stack.CommitMergeGesture(gesture).IsOk());

    EXPECT_EQ(value, 9);
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(value, 0);
    EXPECT_FALSE(stack.CanUndo());
}

TEST(EditorCommandStack, CancelMergeGestureRevertsValueAndRestoresRedoBranch) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    const duct::editor_framework::CommandMergeKey gesture{.gestureId = 502};
    int value = 0;

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 2), ctx).IsOk());
    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 5), ctx).IsOk());
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    ASSERT_EQ(value, 2);
    ASSERT_TRUE(stack.CanRedo());

    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 8, 11), ctx, gesture).IsOk());
    ASSERT_TRUE(stack.CancelMergeGesture(gesture, ctx).IsOk());

    EXPECT_EQ(value, 2);
    EXPECT_TRUE(stack.CanRedo());
    ASSERT_TRUE(stack.Redo(ctx).IsOk());
    EXPECT_EQ(value, 7);
}

TEST(EditorCommandStack, EmptyMergeGesturePreservesRedoAndSavePoint) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    const duct::editor_framework::CommandMergeKey gesture{.gestureId = 503};
    int value = 0;

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 2), ctx).IsOk());
    stack.MarkSavePoint();
    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 5), ctx).IsOk());
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    ASSERT_FALSE(stack.IsDirty());

    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(stack.CommitMergeGesture(gesture).IsOk());

    EXPECT_TRUE(stack.CanRedo());
    EXPECT_FALSE(stack.IsDirty());
}

TEST(EditorCommandStack, CancelMergeGestureReleasesActiveStateWhenRevertFails) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    const duct::editor_framework::CommandMergeKey gesture{.gestureId = 504};
    int value = 0;

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 2), ctx).IsOk());
    stack.MarkSavePoint();
    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(stack.Execute(std::make_unique<FailRevertCommand>(value, 11), ctx, gesture).IsOk());
    EXPECT_EQ(value, 11);

    const auto cancelled = stack.CancelMergeGesture(gesture, ctx);
    ASSERT_TRUE(cancelled.IsErr());
    EXPECT_EQ(cancelled.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_FALSE(stack.IsMergeGestureActive());
    EXPECT_EQ(value, 11);
    EXPECT_TRUE(stack.IsDirty());
    EXPECT_TRUE(stack.CanUndo());
    EXPECT_FALSE(stack.CanRedo());
}

TEST(EditorCommandStack, CancelMergeGestureKeepsDisplacedRedoWhenRevertFails) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    const duct::editor_framework::CommandMergeKey gesture{.gestureId = 505};
    int value = 0;

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 2), ctx).IsOk());
    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 3), ctx).IsOk());
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(value, 2);
    EXPECT_TRUE(stack.CanRedo());
    stack.MarkSavePoint();

    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(stack.Execute(std::make_unique<FailRevertCommand>(value, 11), ctx, gesture).IsOk());

    const auto cancelled = stack.CancelMergeGesture(gesture, ctx);
    ASSERT_TRUE(cancelled.IsErr());
    EXPECT_FALSE(stack.IsMergeGestureActive());
    EXPECT_EQ(value, 11);
    EXPECT_TRUE(stack.IsDirty());
    EXPECT_TRUE(stack.CanRedo());
    ASSERT_TRUE(stack.Redo(ctx).IsOk());
    EXPECT_EQ(value, 14);
}

TEST(EditorCommandStack, ObservationCountsTrackHistoryCursorRedoAndMergeDisplacedRedo) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    int value = 0;

    EXPECT_EQ(stack.GetHistoryCount(), 0U);
    EXPECT_EQ(stack.GetUndoCursor(), 0U);
    EXPECT_EQ(stack.GetRedoCount(), 0U);
    EXPECT_EQ(stack.GetMergeDisplacedRedoCount(), 0U);

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), ctx).IsOk());
    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 2), ctx).IsOk());
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(stack.GetHistoryCount(), 2U);
    EXPECT_EQ(stack.GetUndoCursor(), 1U);
    EXPECT_EQ(stack.GetRedoCount(), 1U);

    const duct::editor_framework::CommandMergeKey gesture{.gestureId = 77};
    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    EXPECT_EQ(stack.GetHistoryCount(), 1U);
    EXPECT_EQ(stack.GetUndoCursor(), 1U);
    EXPECT_EQ(stack.GetRedoCount(), 0U);
    EXPECT_EQ(stack.GetMergeDisplacedRedoCount(), 1U);

    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 3, 5), ctx, gesture).IsOk());
    EXPECT_EQ(stack.GetHistoryCount(), 2U);
    EXPECT_EQ(stack.GetUndoCursor(), 2U);
    EXPECT_EQ(stack.GetMergeDisplacedRedoCount(), 1U);

    ASSERT_TRUE(stack.CommitMergeGesture(gesture).IsOk());
    EXPECT_EQ(stack.GetHistoryCount(), 2U);
    EXPECT_EQ(stack.GetUndoCursor(), 2U);
    EXPECT_EQ(stack.GetRedoCount(), 0U);
    EXPECT_EQ(stack.GetMergeDisplacedRedoCount(), 0U);
}

class PartialFailureCommand final : public duct::editor_framework::ICommand {
  public:
    PartialFailureCommand(int& value, bool& failApply, bool& failRevert)
        : value_(value), failApply_(failApply), failRevert_(failRevert) {}
    auto Apply(duct::editor_framework::ICommandContext&) -> duct::Result<void> override {
        value_ += 5;
        return Outcome(failApply_);
    }
    auto Revert(duct::editor_framework::ICommandContext&) -> duct::Result<void> override {
        value_ -= 5;
        return Outcome(failRevert_);
    }
    auto Label() const -> std::string_view override { return "Partial failure"; }

  private:
    static auto Outcome(bool fail) -> duct::Result<void> {
        if (fail)
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "write left changes",
                                           duct::ErrorSubsystem::Editor);
        return duct::Result<void>::Ok();
    }
    int& value_;
    bool& failApply_;
    bool& failRevert_;
};

TEST(EditorCommandStack, EditSequenceTracksMergedWritesUndoRedoAndCancellation) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    const duct::editor_framework::CommandMergeKey gesture{.gestureId = 812};
    int value = 0;
    EXPECT_EQ(stack.EditSequence(), 0U);
    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 4, 5), ctx, gesture).IsOk());
    EXPECT_EQ(stack.EditSequence(), 1U);
    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 4, 9), ctx, gesture).IsOk());
    EXPECT_EQ(stack.GetHistoryCount(), 1U);
    EXPECT_EQ(stack.EditSequence(), 2U);
    ASSERT_TRUE(stack.CommitMergeGesture(gesture).IsOk());
    stack.MarkSavePoint();
    stack.SetHistoryLimit(8);
    EXPECT_EQ(stack.EditSequence(), 2U);
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    EXPECT_EQ(value, 0);
    EXPECT_EQ(stack.EditSequence(), 3U);
    ASSERT_TRUE(stack.Redo(ctx).IsOk());
    EXPECT_EQ(value, 9);
    EXPECT_EQ(stack.EditSequence(), 4U);
    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 4, 11), ctx, gesture).IsOk());
    ASSERT_TRUE(stack.CancelMergeGesture(gesture, ctx).IsOk());
    EXPECT_EQ(value, 9);
    EXPECT_EQ(stack.EditSequence(), 6U);
}

TEST(EditorCommandStack, RejectedEntriesDoNotAdvanceEditSequence) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    EXPECT_TRUE(stack.Execute(nullptr, ctx).IsErr());
    EXPECT_TRUE(stack.Undo(ctx).IsErr());
    EXPECT_TRUE(stack.Redo(ctx).IsErr());
    EXPECT_TRUE(stack.BeginMergeGesture({}).IsErr());
    const duct::editor_framework::CommandMergeKey gesture{.gestureId = 813};
    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    int value = 0;
    EXPECT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), ctx).IsErr());
    EXPECT_TRUE(stack.CancelMergeGesture({.gestureId = 814}, ctx).IsErr());
    ASSERT_TRUE(stack.CancelMergeGesture(gesture, ctx).IsOk());
    EXPECT_EQ(value, 0);
    EXPECT_EQ(stack.EditSequence(), 0U);
}

TEST(EditorCommandStack, FailedWritesInvalidateEvenWhenHistoryDoesNotMove) {
    MockCommandContext ctx;
    bool failApply = true, failRevert = false;
    int value = 0;
    duct::editor_framework::CommandStack stack;
    EXPECT_TRUE(
        stack.Execute(std::make_unique<PartialFailureCommand>(value, failApply, failRevert), ctx)
            .IsErr());
    EXPECT_EQ(value, 5);
    EXPECT_EQ(stack.GetUndoCursor(), 0U);
    EXPECT_EQ(stack.EditSequence(), 1U);
    failApply = false;
    ASSERT_TRUE(
        stack.Execute(std::make_unique<PartialFailureCommand>(value, failApply, failRevert), ctx)
            .IsOk());
    failRevert = true;
    EXPECT_TRUE(stack.Undo(ctx).IsErr());
    EXPECT_EQ(value, 5);
    EXPECT_EQ(stack.GetUndoCursor(), 1U);
    EXPECT_EQ(stack.EditSequence(), 3U);
    failRevert = false;
    ASSERT_TRUE(stack.Undo(ctx).IsOk());
    failApply = true;
    EXPECT_TRUE(stack.Redo(ctx).IsErr());
    EXPECT_EQ(value, 5);
    EXPECT_EQ(stack.GetUndoCursor(), 0U);
    EXPECT_EQ(stack.EditSequence(), 5U);
}

TEST(EditorCommandStack, FailedCancelWithResidualWriteStillAdvancesEditSequence) {
    MockCommandContext ctx;
    duct::editor_framework::CommandStack stack;
    bool failApply = false, failRevert = true;
    int value = 0;
    const duct::editor_framework::CommandMergeKey gesture{.gestureId = 815};
    ASSERT_TRUE(stack.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(stack
                    .Execute(std::make_unique<PartialFailureCommand>(value, failApply, failRevert),
                             ctx, gesture)
                    .IsOk());
    EXPECT_TRUE(stack.CancelMergeGesture(gesture, ctx).IsErr());
    EXPECT_EQ(value, 0);
    EXPECT_TRUE(stack.IsDirty());
    EXPECT_EQ(stack.EditSequence(), 2U);
}

} // namespace

TEST(EditorCommandStack, DerivedAssociationsDirtyHistoryWithoutInvalidatingSourceInputs) {
    MockCommandContext context;
    duct::editor_framework::CommandStack stack;
    int value = 0;
    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), context).IsOk());
    const auto source = stack.SourceEditSequence();
    const auto full = stack.EditSequence();
    stack.MarkSavePoint();
    ASSERT_TRUE(
        stack.Execute(std::make_unique<AddValueCommand>(value, 2, false, false), context).IsOk());
    EXPECT_EQ(stack.SourceEditSequence(), source);
    EXPECT_EQ(stack.EditSequence(), full + 1);
    EXPECT_TRUE(stack.IsDirty());
    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_EQ(stack.SourceEditSequence(), source);
    EXPECT_FALSE(stack.IsDirty());
    ASSERT_TRUE(stack.Redo(context).IsOk());
    EXPECT_EQ(stack.SourceEditSequence(), source);
    EXPECT_TRUE(stack.IsDirty());
    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 3), context).IsOk());
    EXPECT_EQ(stack.SourceEditSequence(), source + 1);
}
