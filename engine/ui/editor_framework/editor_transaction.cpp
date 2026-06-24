#include "engine/ui/editor_framework/editor_transaction.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_framework/editor_command.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"

namespace duct::editor_framework {

auto EditorTransaction::Begin(IEditorDocument& document, EditorTransactionDesc /*desc*/)
    -> Result<void> {
    if (active_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorTransaction::Begin: a transaction is already active — Cancel() first");
    }
    document_ = &document;
    preview_  = nullptr;
    active_   = true;
    return Result<void>::Ok();
}

auto EditorTransaction::Preview(std::unique_ptr<IEditorPreviewMutation> mutation)
    -> Result<void> {
    if (!active_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorTransaction::Preview: no active transaction");
    }
    if (mutation == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorTransaction::Preview: mutation must not be null");
    }

    // Revert and release the previous preview mutation before applying the new one.
    if (preview_ != nullptr) {
        auto revertResult = preview_->Revert();
        if (revertResult.IsErr()) {
            return Result<void>::Err(revertResult.GetError(),
                                     "EditorTransaction::Preview: Revert of previous preview "
                                     "failed: " + std::string(revertResult.GetMessage()));
        }
        preview_.reset();
    }

    auto applyResult = mutation->Apply();
    if (applyResult.IsErr()) {
        return Result<void>::Err(applyResult.GetError(),
                                 "EditorTransaction::Preview: Apply failed: " +
                                     std::string(applyResult.GetMessage()));
    }

    preview_ = std::move(mutation);
    return Result<void>::Ok();
}

auto EditorTransaction::Commit(std::unique_ptr<IEditorCommand> command) -> Result<void> {
    if (!active_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorTransaction::Commit: no active transaction");
    }
    if (command == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorTransaction::Commit: command must not be null");
    }

    // Revert the preview (restores before-state) before executing the command.
    if (preview_ != nullptr) {
        auto revertResult = preview_->Revert();
        if (revertResult.IsErr()) {
            // Exit active state even on error to avoid stuck transaction.
            active_ = false;
            preview_.reset();
            return Result<void>::Err(revertResult.GetError(),
                                     "EditorTransaction::Commit: Revert of preview failed: " +
                                         std::string(revertResult.GetMessage()));
        }
        preview_.reset();
    }

    // Execute the command through the document's command stack.
    // This calls command.Apply(ctx) and pushes it to the undo stack.
    auto execResult = document_->CommandStack().Execute(std::move(command),
                                                        document_->CommandContext());
    if (execResult.IsErr()) {
        active_ = false;
        return Result<void>::Err(execResult.GetError(),
                                 "EditorTransaction::Commit: Execute failed: " +
                                     std::string(execResult.GetMessage()));
    }

    active_ = false;
    return Result<void>::Ok();
}

auto EditorTransaction::Cancel() -> Result<void> {
    if (!active_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorTransaction::Cancel: no active transaction");
    }

    if (preview_ != nullptr) {
        auto revertResult = preview_->Revert();
        if (revertResult.IsErr()) {
            // Exit active state even on error.
            active_ = false;
            preview_.reset();
            return Result<void>::Err(revertResult.GetError(),
                                     "EditorTransaction::Cancel: Revert of preview failed: " +
                                         std::string(revertResult.GetMessage()));
        }
        preview_.reset();
    }

    active_ = false;
    return Result<void>::Ok();
}

} // namespace duct::editor_framework
