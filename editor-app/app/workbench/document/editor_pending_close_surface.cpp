#include "editor_pending_close_surface.h"

#include "editor_dirty_document_dialog.h"

#include "engine/core/error/error_code.h"

#include <string_view>

namespace duct::editor {

namespace {

[[nodiscard]] auto PendingErrorMessage(const EditorPendingCloseSurfaceDesc& desc)
    -> std::string_view {
    if (desc.pendingClose != nullptr && !desc.pendingClose->errorMessage.empty()) {
        return desc.pendingClose->errorMessage;
    }
    if (desc.pendingDocumentAction != nullptr &&
        !desc.pendingDocumentAction->errorMessage.empty()) {
        return desc.pendingDocumentAction->errorMessage;
    }
    return {};
}

[[nodiscard]] auto PromptText(const EditorPendingCloseSurfaceDesc& desc) noexcept
    -> std::string_view {
    if (desc.pendingDocumentAction != nullptr) {
        return "Save changes before opening another scene?";
    }
    return "This scene has unsaved changes.";
}

} // namespace

auto DrawEditorPendingCloseSurface(const EditorPendingCloseSurfaceDesc& desc)
    -> Result<EditorPendingCloseSurfaceResult> {
    if (desc.pendingClose == nullptr && desc.pendingDocumentAction == nullptr) {
        return Result<EditorPendingCloseSurfaceResult>::Ok({});
    }

    if (desc.frame == nullptr) {
        return Result<EditorPendingCloseSurfaceResult>::Err(
            ErrorCode::InvalidData, "Pending dirty decision surface requires the active DGUI frame",
            ErrorSubsystem::Editor);
    }

    auto dialog = DrawEditorDirtyDocumentDialog(EditorDirtyDocumentDialogDesc{
        .frame = desc.frame,
        .documentName = desc.documentName,
        .prompt = PromptText(desc),
        .errorMessage = PendingErrorMessage(desc),
    });
    if (dialog.IsErr()) {
        return Result<EditorPendingCloseSurfaceResult>::Err(std::move(dialog).TakeError());
    }
    return Result<EditorPendingCloseSurfaceResult>::Ok(EditorPendingCloseSurfaceResult{
        .visible = true, .action = std::move(dialog).Unwrap().action});
}

} // namespace duct::editor
