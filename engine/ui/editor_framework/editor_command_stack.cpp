#include "engine/ui/editor_framework/editor_command_stack.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"

#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

namespace duct::editor_framework {

auto CommandStack::BeginMergeGesture(CommandMergeKey mergeKey) -> Result<void> {
    if (!mergeKey.IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor command merge gesture requires a non-zero key",
                                 duct::ErrorSubsystem::Editor);
    }
    if (activeMergeGesture_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor command merge gesture is already active",
                                 duct::ErrorSubsystem::Editor);
    }
    ActiveMergeGesture gesture{
        .key = mergeKey,
        .startCursor = cursor_,
        .originalSavePoint = savePoint_,
    };
    gesture.displacedRedo.insert(
        gesture.displacedRedo.end(),
        std::make_move_iterator(commands_.begin() + static_cast<std::ptrdiff_t>(cursor_)),
        std::make_move_iterator(commands_.end()));
    commands_.erase(commands_.begin() + static_cast<std::ptrdiff_t>(cursor_), commands_.end());
    activeMergeGesture_.emplace(std::move(gesture));
    return Result<void>::Ok();
}

auto CommandStack::CommitMergeGesture(CommandMergeKey mergeKey) -> Result<void> {
    if (!activeMergeGesture_.has_value() ||
        activeMergeGesture_->key.gestureId != mergeKey.gestureId) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor command merge commit does not match the active gesture",
                                 duct::ErrorSubsystem::Editor);
    }
    if (cursor_ == activeMergeGesture_->startCursor) {
        commands_.insert(commands_.end(),
                         std::make_move_iterator(activeMergeGesture_->displacedRedo.begin()),
                         std::make_move_iterator(activeMergeGesture_->displacedRedo.end()));
        savePoint_ = activeMergeGesture_->originalSavePoint;
    }
    activeMergeGesture_.reset();
    TrimToHistoryLimit();
    return Result<void>::Ok();
}

auto CommandStack::CancelMergeGesture(CommandMergeKey mergeKey, ICommandContext& ctx)
    -> Result<void> {
    if (!activeMergeGesture_.has_value() ||
        activeMergeGesture_->key.gestureId != mergeKey.gestureId) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor command merge cancel does not match the active gesture",
                                 duct::ErrorSubsystem::Editor);
    }
    const std::size_t start = activeMergeGesture_->startCursor;
    auto displacedRedo = std::move(activeMergeGesture_->displacedRedo);
    const auto originalSavePoint = activeMergeGesture_->originalSavePoint;
    activeMergeGesture_.reset();

    while (cursor_ > start) {
        ++editSequence_;
        if (commands_[cursor_ - 1].command->ChangesSourceInputs())
            ++sourceEditSequence_;
        auto reverted = commands_[cursor_ - 1].command->Revert(ctx);
        if (reverted.IsErr()) {
            savePoint_.reset();
            commands_.insert(commands_.end(), std::make_move_iterator(displacedRedo.begin()),
                             std::make_move_iterator(displacedRedo.end()));
            return Result<void>::Err(std::move(reverted).TakeError());
        }
        --cursor_;
    }

    commands_.erase(commands_.begin() + static_cast<std::ptrdiff_t>(start), commands_.end());
    commands_.insert(commands_.end(), std::make_move_iterator(displacedRedo.begin()),
                     std::make_move_iterator(displacedRedo.end()));
    cursor_ = start;
    savePoint_ = originalSavePoint;
    return Result<void>::Ok();
}

auto CommandStack::IsMergeGestureActive() const noexcept -> bool {
    return activeMergeGesture_.has_value();
}

auto CommandStack::Execute(std::unique_ptr<ICommand> command, ICommandContext& ctx)
    -> Result<void> {
    return Execute(std::move(command), ctx, CommandMergeKey{});
}

auto CommandStack::Execute(std::unique_ptr<ICommand> command, ICommandContext& ctx,
                           CommandMergeKey mergeKey) -> Result<void> {
    if (!command) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorCommandStack::Execute received null command",
                                 duct::ErrorSubsystem::Editor);
    }
    if (activeMergeGesture_.has_value() &&
        (!mergeKey.IsActive() || mergeKey.gestureId != activeMergeGesture_->key.gestureId)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor command execution must use the active merge gesture key",
                                 duct::ErrorSubsystem::Editor);
    }

    ++editSequence_;
    if (command->ChangesSourceInputs())
        ++sourceEditSequence_;
    if (auto result = command->Apply(ctx); result.IsErr()) {
        return result;
    }

    if (savePoint_.has_value() && *savePoint_ > cursor_) {
        savePoint_.reset();
    }
    if (cursor_ < commands_.size()) {
        commands_.erase(commands_.begin() + static_cast<std::ptrdiff_t>(cursor_), commands_.end());
    }

    if (mergeKey.IsActive() && cursor_ > 0 &&
        (!activeMergeGesture_ || cursor_ > activeMergeGesture_->startCursor) &&
        commands_[cursor_ - 1].mergeKey.gestureId == mergeKey.gestureId &&
        commands_[cursor_ - 1].command->MergeWith(*command)) {
        // Merging rewrites the command at the active cursor. If that cursor was
        // the saved state, the saved bytes no longer describe the current stack.
        if (savePoint_.has_value() && *savePoint_ == cursor_) {
            savePoint_.reset();
        }
        return Result<void>::Ok();
    }

    commands_.push_back(Entry{.command = std::move(command), .mergeKey = mergeKey});
    ++cursor_;
    TrimToHistoryLimit();
    return Result<void>::Ok();
}

auto CommandStack::Undo(ICommandContext& ctx) -> Result<void> {
    if (activeMergeGesture_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor command undo is blocked during a merge gesture",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!CanUndo()) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorCommandStack::Undo has no command",
                                 duct::ErrorSubsystem::Editor);
    }

    ++editSequence_;
    if (commands_[cursor_ - 1].command->ChangesSourceInputs())
        ++sourceEditSequence_;
    if (auto result = commands_[cursor_ - 1].command->Revert(ctx); result.IsErr()) {
        return result;
    }
    --cursor_;
    return Result<void>::Ok();
}

auto CommandStack::Redo(ICommandContext& ctx) -> Result<void> {
    if (activeMergeGesture_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor command redo is blocked during a merge gesture",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!CanRedo()) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorCommandStack::Redo has no command",
                                 duct::ErrorSubsystem::Editor);
    }

    ++editSequence_;
    if (commands_[cursor_].command->ChangesSourceInputs())
        ++sourceEditSequence_;
    if (auto result = commands_[cursor_].command->Apply(ctx); result.IsErr()) {
        return result;
    }
    ++cursor_;
    return Result<void>::Ok();
}

auto CommandStack::CanUndo() const noexcept -> bool {
    return !activeMergeGesture_.has_value() && cursor_ > 0;
}

auto CommandStack::CanRedo() const noexcept -> bool {
    return !activeMergeGesture_.has_value() && cursor_ < commands_.size();
}

void CommandStack::MarkSavePoint() {
    savePoint_ = cursor_;
}

auto CommandStack::IsDirty() const noexcept -> bool {
    return !savePoint_.has_value() || cursor_ != *savePoint_;
}

auto CommandStack::GetHistoryCount() const noexcept -> std::size_t {
    return commands_.size();
}

auto CommandStack::GetUndoCursor() const noexcept -> std::size_t {
    return cursor_;
}

auto CommandStack::GetRedoCount() const noexcept -> std::size_t {
    return commands_.size() - cursor_;
}

auto CommandStack::GetMergeDisplacedRedoCount() const noexcept -> std::size_t {
    return activeMergeGesture_.has_value() ? activeMergeGesture_->displacedRedo.size() : 0;
}

void CommandStack::SetHistoryLimit(std::size_t limit) {
    historyLimit_ = limit;
    TrimToHistoryLimit();
}

auto CommandStack::GetHistoryLimit() const noexcept -> std::size_t {
    return historyLimit_;
}

void CommandStack::TrimToHistoryLimit() {
    if (historyLimit_ == 0 || commands_.size() <= historyLimit_) {
        return;
    }

    std::size_t dropCount = commands_.size() - historyLimit_;
    const std::size_t droppable =
        activeMergeGesture_.has_value() ? activeMergeGesture_->startCursor : cursor_;
    if (dropCount > droppable) {
        dropCount = droppable;
    }
    if (dropCount == 0) {
        return;
    }

    commands_.erase(commands_.begin(), commands_.begin() + static_cast<std::ptrdiff_t>(dropCount));
    cursor_ -= dropCount;
    if (savePoint_.has_value()) {
        // A save point inside the dropped prefix is unreachable; shifting it
        // would report a dirty document as clean at the oldest surviving state.
        if (*savePoint_ < dropCount) {
            savePoint_.reset();
        } else {
            *savePoint_ -= dropCount;
        }
    }
    if (activeMergeGesture_.has_value()) {
        activeMergeGesture_->startCursor -= dropCount;
        if (activeMergeGesture_->originalSavePoint.has_value()) {
            if (*activeMergeGesture_->originalSavePoint < dropCount) {
                activeMergeGesture_->originalSavePoint.reset();
            } else {
                *activeMergeGesture_->originalSavePoint -= dropCount;
            }
        }
    }
}

} // namespace duct::editor_framework
