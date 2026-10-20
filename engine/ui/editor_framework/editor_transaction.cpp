#include "engine/ui/editor_framework/editor_transaction.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_framework/editor_command.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"

namespace duct::editor_framework {

auto Transaction::Begin(IDocument& document, TransactionDesc /*desc*/) -> Result<void> {
    if (active_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorTransaction::Begin: a transaction is already active — Cancel() first",
            duct::ErrorSubsystem::Editor);
    }
    document_ = &document;
    preview_ = nullptr;
    active_ = true;
    return Result<void>::Ok();
}

auto Transaction::Preview(std::unique_ptr<IPreviewMutation> mutation) -> Result<void> {
    if (!active_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorTransaction::Preview: no active transaction",
                                 duct::ErrorSubsystem::Editor);
    }
    if (mutation == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorTransaction::Preview: mutation must not be null",
                                 duct::ErrorSubsystem::Editor);
    }

    // Revert and release the previous preview mutation before applying the new one.
    if (preview_ != nullptr) {
        document_->CommandStack().RecordPreviewEdit();
        auto revertResult = preview_->Revert();
        if (revertResult.IsErr()) {
            return duct::PropagateError(std::move(revertResult).TakeError(),
                                        "EditorTransaction::Preview: Revert of previous preview "
                                        "failed");
        }
        preview_.reset();
    }

    document_->CommandStack().RecordPreviewEdit();
    auto applyResult = mutation->Apply();
    if (applyResult.IsErr()) {
        return duct::PropagateError(std::move(applyResult).TakeError(),
                                    "EditorTransaction::Preview: Apply failed");
    }

    preview_ = std::move(mutation);
    return Result<void>::Ok();
}

auto Transaction::Commit(std::unique_ptr<ICommand> command) -> Result<void> {
    if (!active_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorTransaction::Commit: no active transaction",
                                 duct::ErrorSubsystem::Editor);
    }
    if (command == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorTransaction::Commit: command must not be null",
                                 duct::ErrorSubsystem::Editor);
    }

    // Revert the preview (restores before-state) before executing the command.
    if (preview_ != nullptr) {
        document_->CommandStack().RecordPreviewEdit();
        auto revertResult = preview_->Revert();
        if (revertResult.IsErr()) {
            // Exit active state even on error to avoid stuck transaction.
            active_ = false;
            preview_.reset();
            return duct::PropagateError(std::move(revertResult).TakeError(),
                                        "EditorTransaction::Commit: Revert of preview failed");
        }
        preview_.reset();
    }

    // Execute the command through the document's command stack.
    // This calls command.Apply(ctx) and pushes it to the undo stack.
    auto execResult =
        document_->CommandStack().Execute(std::move(command), document_->CommandContext());
    if (execResult.IsErr()) {
        active_ = false;
        return duct::PropagateError(std::move(execResult).TakeError(),
                                    "EditorTransaction::Commit: Execute failed");
    }

    active_ = false;
    return Result<void>::Ok();
}

auto Transaction::Cancel() -> Result<void> {
    if (!active_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorTransaction::Cancel: no active transaction",
                                 duct::ErrorSubsystem::Editor);
    }

    if (preview_ != nullptr) {
        document_->CommandStack().RecordPreviewEdit();
        auto revertResult = preview_->Revert();
        if (revertResult.IsErr()) {
            // Exit active state even on error.
            active_ = false;
            preview_.reset();
            return duct::PropagateError(std::move(revertResult).TakeError(),
                                        "EditorTransaction::Cancel: Revert of preview failed");
        }
        preview_.reset();
    }

    active_ = false;
    return Result<void>::Ok();
}

} // namespace duct::editor_framework
