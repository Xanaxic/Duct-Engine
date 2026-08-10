#include "editor_pending_close_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_widgets/duct_feedback.h"

#include <string>
#include <string_view>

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
constexpr std::string_view kPendingCloseModalId{"editor.pending_close.modal"};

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
        .dangerEmphasis = editor_widgets::DuctButtonDangerEmphasis::Solid,
    };
    const editor_widgets::DuctWidgetActionDesc cancel{
        .actionId = kCancelActionId,
        .label = "Cancel",
        .variant = editor_widgets::DuctButtonVariant::Secondary,
    };
    auto opened = dgui::OpenPopup(*desc.dgui, kPendingCloseModalId);
    if (opened.IsErr()) {
        return duct::PropagateError(std::move(opened).TakeError(), "Pending dirty decision modal");
    }
    auto scopeResult = dgui::DguiPopupScope::BeginModal(
        *desc.dgui, dgui::DguiPopupDesc{.stableId = kPendingCloseModalId,
                                        .title = "Unsaved Changes",
                                        .initialSize = dgui::DguiVec2{420.0F, 220.0F},
                                        .noCollapse = true,
                                        .autoResize = true,
                                        .closeOnEscape = true,
                                        .activateDefaultActionOnEnter = true});
    if (scopeResult.IsErr()) {
        return duct::PropagateError(std::move(scopeResult).TakeError(),
                                    "Pending dirty decision modal");
    }
    auto scope = std::move(scopeResult).Unwrap();
    if (!scope.IsVisible()) {
        return Result<std::optional<EditorDirtyDecisionAction>>::Ok(std::nullopt);
    }
    auto modal = editor_widgets::DuctModalSurface(
        *desc.dgui, editor_widgets::DuctModalSurfaceDesc{
                        .id = dgui::DguiId{.value = "editor.pending_close.modal"},
                        .title = "Unsaved Changes",
                        .message = message.c_str(),
                        .primaryAction = &save,
                        .secondaryAction = &discard,
                        .tertiaryAction = &cancel,
                        .danger = PendingErrorMessage(desc) != nullptr,
                        .width = 420.0F,
                    });
    if (modal.IsErr()) {
        return duct::PropagateError(std::move(modal).TakeError(), "Pending dirty decision modal");
    }
    auto action = MapClickedAction(modal.Unwrap().clickedActionId);
    if (!action.has_value() && scope.Interaction().escapePressed) {
        action = EditorDirtyDecisionAction::Cancel;
    }
    if (!action.has_value() && scope.Interaction().enterPressed) {
        action = MapClickedAction(modal.Unwrap().confirmActionId);
    }
    auto ended = scope.End();
    if (ended.IsErr()) {
        return duct::PropagateError(std::move(ended).TakeError(), "Pending dirty decision modal");
    }
    return Result<std::optional<EditorDirtyDecisionAction>>::Ok(action);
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
            "Pending dirty decision surface requires the active DguiContext",
            duct::ErrorSubsystem::Editor);
    }

    auto certified = DrawCertifiedModal(desc);
    if (certified.IsErr()) {
        return Result<EditorPendingCloseSurfaceResult>::Err(std::move(certified).TakeError());
    }
    return Result<EditorPendingCloseSurfaceResult>::Ok(
        EditorPendingCloseSurfaceResult{.visible = true, .action = certified.Unwrap()});
}

} // namespace duct::editor
