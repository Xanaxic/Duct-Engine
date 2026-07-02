#include "editor_pending_close_surface.h"

#include "engine/ui/editor_widgets/duct_feedback.h"

#include <imgui.h>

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

constexpr const char* kPopupLabel = "Unsaved Changes###duct.editor.pending_dirty_decision";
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
    if (desc.ui == nullptr) {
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
        *desc.ui, editor_widgets::DuctModalSurfaceDesc{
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

    EditorPendingCloseSurfaceResult result{.visible = true};
    ImGui::OpenPopup(kPopupLabel);
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    if (viewport != nullptr) {
        const ImVec2 center{viewport->Pos.x + viewport->Size.x * 0.5F,
                            viewport->Pos.y + viewport->Size.y * 0.5F};
        ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2{0.5F, 0.5F});
    }
    ImGui::SetNextWindowSize(ImVec2{420.0F, 0.0F}, ImGuiCond_Always);

    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize;
    if (ImGui::BeginPopupModal(kPopupLabel, nullptr, kFlags)) {
        auto certified = DrawCertifiedModal(desc);
        if (certified.IsErr()) {
            ImGui::EndPopup();
            return Result<EditorPendingCloseSurfaceResult>::Err(
                certified.GetError(), std::string(certified.GetMessage()));
        }
        result.action = certified.Unwrap();
        if (desc.ui == nullptr) {
            ImGui::TextUnformatted(PromptText(desc));
            if (const auto* error = PendingErrorMessage(desc); error != nullptr) {
                ImGui::Spacing();
                ImGui::TextColored(ImVec4{1.0F, 0.35F, 0.30F, 1.0F}, "%s", error->c_str());
            }

            ImGui::Spacing();
            if (ImGui::Button("Save")) {
                result.action = EditorDirtyDecisionAction::SaveAndContinue;
            }
            ImGui::SameLine();
            if (ImGui::Button("Discard")) {
                result.action = EditorDirtyDecisionAction::DiscardChanges;
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                result.action = EditorDirtyDecisionAction::Cancel;
            }
        }
        ImGui::EndPopup();
    }

    return Result<EditorPendingCloseSurfaceResult>::Ok(result);
}

} // namespace duct::editor
