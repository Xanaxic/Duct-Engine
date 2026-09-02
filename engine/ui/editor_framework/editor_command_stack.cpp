#include "engine/ui/editor_framework/editor_command_stack.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"

#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <utility>

namespace duct::editor_framework {

auto EditorCommandStack::BeginMergeGesture(EditorCommandMergeKey mergeKey) -> Result<void> {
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

auto EditorCommandStack::CommitMergeGesture(EditorCommandMergeKey mergeKey) -> Result<void> {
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
    return Result<void>::Ok();
}

auto EditorCommandStack::CancelMergeGesture(EditorCommandMergeKey mergeKey,
                                            IEditorCommandContext& ctx) -> Result<void> {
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

auto EditorCommandStack::IsMergeGestureActive() const noexcept -> bool {
    return activeMergeGesture_.has_value();
}

auto EditorCommandStack::Execute(std::unique_ptr<IEditorCommand> command,
                                 IEditorCommandContext& ctx) -> Result<void> {
    return Execute(std::move(command), ctx, EditorCommandMergeKey{});
}

auto EditorCommandStack::Execute(std::unique_ptr<IEditorCommand> command,
                                 IEditorCommandContext& ctx, EditorCommandMergeKey mergeKey)
    -> Result<void> {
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
    return Result<void>::Ok();
}

auto EditorCommandStack::Undo(IEditorCommandContext& ctx) -> Result<void> {
    if (activeMergeGesture_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor command undo is blocked during a merge gesture",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!CanUndo()) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorCommandStack::Undo has no command",
                                 duct::ErrorSubsystem::Editor);
    }

    if (auto result = commands_[cursor_ - 1].command->Revert(ctx); result.IsErr()) {
        return result;
    }
    --cursor_;
    return Result<void>::Ok();
}

auto EditorCommandStack::Redo(IEditorCommandContext& ctx) -> Result<void> {
    if (activeMergeGesture_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Editor command redo is blocked during a merge gesture",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!CanRedo()) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorCommandStack::Redo has no command",
                                 duct::ErrorSubsystem::Editor);
    }

    if (auto result = commands_[cursor_].command->Apply(ctx); result.IsErr()) {
        return result;
    }
    ++cursor_;
    return Result<void>::Ok();
}

auto EditorCommandStack::CanUndo() const noexcept -> bool {
    return !activeMergeGesture_.has_value() && cursor_ > 0;
}

auto EditorCommandStack::CanRedo() const noexcept -> bool {
    return !activeMergeGesture_.has_value() && cursor_ < commands_.size();
}

void EditorCommandStack::MarkSavePoint() {
    savePoint_ = cursor_;
}

auto EditorCommandStack::IsDirty() const noexcept -> bool {
    return !savePoint_.has_value() || cursor_ != *savePoint_;
}

} // namespace duct::editor_framework
