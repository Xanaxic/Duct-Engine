#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_composite_command.h"

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <vector>

namespace duct::editor_framework {
namespace {

class RecordingContext final : public ICommandContext {
  public:
    auto DocumentType() const noexcept -> editor_framework::DocumentType override {
        return editor_framework::DocumentType::Scene;
    }
};

struct ChildState {
    bool applied = false;
    bool failApply = false;
    bool failRevert = false;
    bool changesSourceInputs = true;
};

class RecordingCommand final : public ICommand {
  public:
    RecordingCommand(int id, ChildState& state, std::vector<int>& calls)
        : id_(id), state_(state), calls_(calls) {}

    auto Apply(ICommandContext&) -> Result<void> override {
        calls_.push_back(id_);
        if (state_.failApply) {
            return Result<void>::Err(ErrorCode::InvalidData, "child apply failed",
                                     ErrorSubsystem::Editor);
        }
        state_.applied = true;
        return Result<void>::Ok();
    }
    auto Revert(ICommandContext&) -> Result<void> override {
        calls_.push_back(-id_);
        if (state_.failRevert) {
            return Result<void>::Err(ErrorCode::InvalidState, "child revert failed",
                                     ErrorSubsystem::Editor);
        }
        state_.applied = false;
        return Result<void>::Ok();
    }
    auto Label() const -> std::string_view override { return "Child"; }
    auto ChangesSourceInputs() const noexcept -> bool override {
        return state_.changesSourceInputs;
    }

  private:
    int id_;
    ChildState& state_;
    std::vector<int>& calls_;
};

class CompositeCommandTest : public ::testing::Test {
  protected:
    void SetUp() override {
        std::vector<std::unique_ptr<ICommand>> children;
        for (std::size_t index = 0; index < states_.size(); ++index) {
            children.push_back(std::make_unique<RecordingCommand>(static_cast<int>(index) + 1,
                                                                  states_[index], calls_));
        }
        auto created = CompositeCommand::Create("Delete objects", std::move(children));
        ASSERT_TRUE(created.IsOk());
        composite_ = std::move(created).Unwrap();
    }
    RecordingContext context_;
    std::array<ChildState, 3> states_{};
    std::vector<int> calls_;
    std::unique_ptr<CompositeCommand> composite_;
};

TEST_F(CompositeCommandTest, AppliesChildrenInOrder) {
    ASSERT_TRUE(composite_->Apply(context_).IsOk());
    EXPECT_EQ(calls_, (std::vector<int>{1, 2, 3}));
}

TEST_F(CompositeCommandTest, RevertsChildrenInReverseOrder) {
    ASSERT_TRUE(composite_->Apply(context_).IsOk());
    calls_.clear();
    ASSERT_TRUE(composite_->Revert(context_).IsOk());
    EXPECT_EQ(calls_, (std::vector<int>{-3, -2, -1}));
}

TEST_F(CompositeCommandTest, FailedApplyRollsBackAndKeepsOriginalError) {
    states_[2].failApply = true;
    const auto result = composite_->Apply(context_);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().Message(), "child apply failed");
    EXPECT_EQ(calls_, (std::vector<int>{1, 2, 3, -2, -1}));
    for (const auto& state : states_) {
        EXPECT_FALSE(state.applied);
    }
}

TEST_F(CompositeCommandTest, FailedUndoReappliesRevertedChildrenAndKeepsCursor) {
    CommandStack stack;
    ASSERT_TRUE(stack.Execute(std::move(composite_), context_).IsOk());
    states_[0].failRevert = true;
    calls_.clear();
    const auto result = stack.Undo(context_);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_EQ(calls_, (std::vector<int>{-3, -2, -1, 2, 3}));
    for (const auto& state : states_) {
        EXPECT_TRUE(state.applied);
    }
    EXPECT_TRUE(stack.CanUndo());
    EXPECT_FALSE(stack.CanRedo());
}

TEST_F(CompositeCommandTest, FailedApplyAttachesRollbackError) {
    states_[2].failApply = true;
    states_[1].failRevert = true;
    const auto result = composite_->Apply(context_);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    ASSERT_EQ(result.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(result.GetError().RelatedErrors()[0].Code(), ErrorCode::InvalidState);
    EXPECT_FALSE(states_[0].applied);
}

TEST_F(CompositeCommandTest, FailedRevertAttachesReapplyError) {
    ASSERT_TRUE(composite_->Apply(context_).IsOk());
    states_[0].failRevert = true;
    states_[1].failApply = true;
    const auto result = composite_->Revert(context_);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidState);
    ASSERT_EQ(result.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(result.GetError().RelatedErrors()[0].Code(), ErrorCode::InvalidData);
    EXPECT_TRUE(states_[2].applied);
}

TEST_F(CompositeCommandTest, KeepsSuppliedLabelAndDoesNotMerge) {
    EXPECT_EQ(composite_->Label(), "Delete objects");
    EXPECT_FALSE(composite_->MergeWith(*composite_));
}

TEST(CompositeCommand, RejectsEmptyChildrenAtCreation) {
    const auto created = CompositeCommand::Create("Delete objects", {});
    ASSERT_TRUE(created.IsErr());
    EXPECT_EQ(created.GetError().Code(), ErrorCode::InvalidData);
}

} // namespace

TEST_F(CompositeCommandTest, DerivedOnlyCompositeDoesNotChangeSourceInputs) {
    for (auto& state : states_)
        state.changesSourceInputs = false;
    EXPECT_FALSE(composite_->ChangesSourceInputs());
    CommandStack stack;
    ASSERT_TRUE(stack.Execute(std::move(composite_), context_).IsOk());
    EXPECT_EQ(stack.SourceEditSequence(), 0U);
    EXPECT_EQ(stack.EditSequence(), 1U);
    ASSERT_TRUE(stack.Undo(context_).IsOk());
    EXPECT_EQ(stack.SourceEditSequence(), 0U);
    ASSERT_TRUE(stack.Redo(context_).IsOk());
    EXPECT_EQ(stack.SourceEditSequence(), 0U);
}
TEST_F(CompositeCommandTest, AnySourceChildMakesTheCompositeChangeSourceInputs) {
    for (auto& state : states_)
        state.changesSourceInputs = false;
    states_[1].changesSourceInputs = true;
    EXPECT_TRUE(composite_->ChangesSourceInputs());
}

} // namespace duct::editor_framework
