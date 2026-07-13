#include "engine/ui/editor_framework/editor_command_stack.h"

#include "engine/core/error/error_code.h"

#include <cstddef>
#include <string>
#include <utility>

namespace duct::editor_framework {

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
    return cursor_ > 0;
}

auto EditorCommandStack::CanRedo() const noexcept -> bool {
    return cursor_ < commands_.size();
}

void EditorCommandStack::MarkSavePoint() {
    savePoint_ = cursor_;
}

auto EditorCommandStack::IsDirty() const noexcept -> bool {
    return !savePoint_.has_value() || cursor_ != *savePoint_;
}

} // namespace duct::editor_framework
