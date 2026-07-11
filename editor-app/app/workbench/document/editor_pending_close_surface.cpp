#include "editor_pending_close_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_widgets/duct_feedback.h"

#include <string>

namespace duct::editor {

namespace {

[[nodiscard]] auto PendingErrorMessage(const EditorPendingCloseSurfaceDesc& desc)
    -> const std::string* {
    if (desc.pendingClose != nullptr && !desc.pendingClose->errorMessage.empty()) {
        return &desc.pendingClose->errorMessage;
    }
    if (desc.pendingDocumentAction != nullptr &&
        !desc.pendingDocumentAction->errorMessage.empty()) {
        return &desc.pendingDocumentAction->errorMessage;
    }
    return nullptr;
}

[[nodiscard]] auto PromptText(const EditorPendingCloseSurfaceDesc& desc) noexcept -> const char* {
    if (desc.pendingDocumentAction != nullptr) {
        return "Save changes before opening another scene?";
    }
    return "Save changes before closing?";
}

constexpr editor_widgets::DuctWidgetActionId kSaveActionId{1};
constexpr editor_widgets::DuctWidgetActionId kDiscardActionId{2};
constexpr editor_widgets::DuctWidgetActionId kCancelActionId{3};

[[nodiscard]] auto ModalMessage(const EditorPendingCloseSurfaceDesc& desc) -> std::string {
    std::string message = PromptText(desc);
    if (const auto* error = PendingErrorMessage(desc); error != nullptr) {
        message += "\n";
        message += *error;
    }
    return message;
}

[[nodiscard]] auto MapClickedAction(editor_widgets::DuctWidgetActionId actionId)
    -> std::optional<EditorDirtyDecisionAction> {
    if (actionId.value == kSaveActionId.value) {
        return EditorDirtyDecisionAction::SaveAndContinue;
    }
    if (actionId.value == kDiscardActionId.value) {
        return EditorDirtyDecisionAction::DiscardChanges;
    }
    if (actionId.value == kCancelActionId.value) {
        return EditorDirtyDecisionAction::Cancel;
    }
    return std::nullopt;
}

[[nodiscard]] auto DrawCertifiedModal(const EditorPendingCloseSurfaceDesc& desc)
    -> Result<std::optional<EditorDirtyDecisionAction>> {
    if (desc.dgui == nullptr) {
        return Result<std::optional<EditorDirtyDecisionAction>>::Ok(std::nullopt);
    }

    const std::string message = ModalMessage(desc);
    const editor_widgets::DuctWidgetActionDesc save{
        .actionId = kSaveActionId,
        .label = "Save",
        .variant = editor_widgets::DuctButtonVariant::Primary,
    };
    const editor_widgets::DuctWidgetActionDesc discard{
        .actionId = kDiscardActionId,
        .label = "Discard",
        .variant = editor_widgets::DuctButtonVariant::Danger,
    };
    const editor_widgets::DuctWidgetActionDesc cancel{
        .actionId = kCancelActionId,
        .label = "Cancel",
        .variant = editor_widgets::DuctButtonVariant::Secondary,
    };
    auto modal = editor_widgets::DuctModalSurface(
        *desc.dgui, editor_widgets::DuctModalSurfaceDesc{
                      .title = "Unsaved Changes",
                      .message = message.c_str(),
                      .primaryAction = &save,
                      .secondaryAction = &discard,
                      .tertiaryAction = &cancel,
                      .danger = PendingErrorMessage(desc) != nullptr,
                      .width = 420.0F,
                  });
    if (modal.IsErr()) {
        return Result<std::optional<EditorDirtyDecisionAction>>::Err(
            modal.GetError(), "Pending dirty decision modal: " + std::string(modal.GetMessage()));
    }
    return Result<std::optional<EditorDirtyDecisionAction>>::Ok(
        MapClickedAction(modal.Unwrap().clickedActionId));
}

} // namespace

auto DrawEditorPendingCloseSurface(const EditorPendingCloseSurfaceDesc& desc)
    -> Result<EditorPendingCloseSurfaceResult> {
    if (desc.pendingClose == nullptr && desc.pendingDocumentAction == nullptr) {
        return Result<EditorPendingCloseSurfaceResult>::Ok({});
    }

    if (desc.dgui == nullptr) {
        return Result<EditorPendingCloseSurfaceResult>::Err(
            ErrorCode::InvalidData,
            "Pending dirty decision surface requires the active DguiContext");
    }

    auto certified = DrawCertifiedModal(desc);
    if (certified.IsErr()) {
        return Result<EditorPendingCloseSurfaceResult>::Err(
            certified.GetError(), std::string(certified.GetMessage()));
    }
    return Result<EditorPendingCloseSurfaceResult>::Ok(
        EditorPendingCloseSurfaceResult{.visible = true, .action = certified.Unwrap()});
}

} // namespace duct::editor
