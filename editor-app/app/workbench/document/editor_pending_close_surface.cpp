#include "editor_pending_close_surface.h"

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

} // namespace

auto DrawEditorPendingCloseSurface(const EditorPendingCloseSurfaceDesc& desc)
    -> Result<EditorPendingCloseSurfaceResult> {
    if (desc.pendingClose == nullptr && desc.pendingDocumentAction == nullptr) {
        return Result<EditorPendingCloseSurfaceResult>::Ok({});
    }

    EditorPendingCloseSurfaceResult result{.visible = true};
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    if (viewport != nullptr) {
        const ImVec2 center{viewport->Pos.x + viewport->Size.x * 0.5F,
                            viewport->Pos.y + viewport->Size.y * 0.5F};
        ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2{0.5F, 0.5F});
    }
    ImGui::SetNextWindowSize(ImVec2{420.0F, 0.0F}, ImGuiCond_Always);

    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize;
    if (ImGui::Begin("Unsaved Changes###duct.editor.pending_dirty_decision", nullptr, kFlags)) {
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
    ImGui::End();

    return Result<EditorPendingCloseSurfaceResult>::Ok(result);
}

} // namespace duct::editor
