#include "editor_pending_close_surface.h"

#include "editor_dirty_document_dialog.h"

#include "engine/core/error/error_code.h"

#include <string_view>

namespace duct::editor {

namespace {

[[nodiscard]] auto PendingErrorMessage(const PendingCloseSurfaceDesc& desc)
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

[[nodiscard]] auto PromptText(const PendingCloseSurfaceDesc& desc) noexcept
    -> std::string_view {
    if (desc.pendingDocumentAction != nullptr) {
        return "Save changes before opening another scene?";
    }
    return "This scene has unsaved changes.";
}

} // namespace

auto DrawPendingCloseSurface(const PendingCloseSurfaceDesc& desc)
    -> Result<PendingCloseSurfaceResult> {
    if (desc.pendingClose == nullptr && desc.pendingDocumentAction == nullptr) {
        return Result<PendingCloseSurfaceResult>::Ok({});
    }

    if (desc.frame == nullptr) {
        return Result<PendingCloseSurfaceResult>::Err(
            ErrorCode::InvalidData, "Pending dirty decision surface requires the active DGUI frame",
            ErrorSubsystem::Editor);
    }

    auto dialog = DrawDirtyDocumentDialog(DirtyDocumentDialogDesc{
        .frame = desc.frame,
        .documentName = desc.documentName,
        .prompt = PromptText(desc),
        .errorMessage = PendingErrorMessage(desc),
    });
    if (dialog.IsErr()) {
        return Result<PendingCloseSurfaceResult>::Err(std::move(dialog).TakeError());
    }
    return Result<PendingCloseSurfaceResult>::Ok(PendingCloseSurfaceResult{
        .visible = true, .action = std::move(dialog).Unwrap().action});
}

} // namespace duct::editor
