#include "labs/ui/dgui_lab/windows/dialog_feedback_matrix_window.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_widgets.h"

#include <imgui.h>

#include <string>

namespace duct::dgui_lab {

namespace {

void ApplyWindowPlacement(const DguiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{1730.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{430.0F, 410.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{430.0F, 410.0F}, ImGuiCond_FirstUseEver);
}

template <typename T>
void CaptureFeedbackDiagnostic(DguiLabAppState& state, const char* label, const Result<T>& result) {
    if (result.IsOk()) {
        return;
    }

    const std::string message = std::string(label) + ": " + std::string(result.GetMessage());
    if (state.diagnostics.dialogFeedback.empty()) {
        state.diagnostics.dialogFeedback = message;
    }
    ImGui::TextUnformatted(message.c_str());
}

void DrawManualNotes(DguiLabAppState& state) {
    DguiLabCertificationRecord& record =
        state.certifications[CertificationIndex(DguiLabCertificationMatrix::DialogFeedback)];
    ImGui::InputTextMultiline("Inspection notes", record.manualNotes.data(),
                              record.manualNotes.size(), ImVec2{-1.0F, 48.0F});
}

} // namespace

void DrawDialogFeedbackMatrixWindow(DguiLabAppState& state, const dgui::DguiContext* dgui) {
    if (!state.windows.dialogFeedbackMatrix) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("Dialog and Feedback Matrix", &state.windows.dialogFeedbackMatrix)) {
        ImGui::End();
        return;
    }

    state.diagnostics.dialogFeedback.clear();
    if (dgui == nullptr) {
        state.diagnostics.dialogFeedback = "DGUI frame unavailable for Dialog and Feedback Matrix";
        SetDguiLabCertification(state, DguiLabCertificationMatrix::DialogFeedback,
                                DguiLabCertificationState::Error, state.diagnostics.dialogFeedback);
        ImGui::TextUnformatted(state.diagnostics.dialogFeedback.c_str());
        ImGui::End();
        return;
    }

    ImGui::TextUnformatted("Modal shell");
    CaptureFeedbackDiagnostic(
        state, "Modal card",
        dgui::Card(*dgui, dgui::DguiCardDesc{
                              .label = "Delete unsaved scene?",
                              .detail = "This preview validates modal copy and "
                                        "button spacing only.",
                              .width = ImGui::GetContentRegionAvail().x,
                          }));
    CaptureFeedbackDiagnostic(state, "Cancel",
                              dgui::Button(*dgui, dgui::DguiButtonDesc{
                                                      .label = "Cancel",
                                                      .variant = dgui::DguiButtonVariant::Secondary,
                                                      .width = 90.0F,
                                                  }));
    ImGui::SameLine();
    CaptureFeedbackDiagnostic(state, "Confirm",
                              dgui::Button(*dgui, dgui::DguiButtonDesc{
                                                      .label = "Delete",
                                                      .variant = dgui::DguiButtonVariant::Danger,
                                                      .width = 90.0F,
                                                  }));

    ImGui::SeparatorText("Toast and banner");
    CaptureFeedbackDiagnostic(state, "Toast success",
                              dgui::DenseRow(*dgui, dgui::DguiDenseRowDesc{
                                                        .label = "Saved project",
                                                        .detail = "toast notification preview",
                                                        .status = "success",
                                                        .width = ImGui::GetContentRegionAvail().x,
                                                    }));
    CaptureFeedbackDiagnostic(state, "Warning banner",
                              dgui::DenseRow(*dgui, dgui::DguiDenseRowDesc{
                                                        .label = "Asset database unavailable",
                                                        .detail = "blocking banner preview",
                                                        .status = "warning",
                                                        .width = ImGui::GetContentRegionAvail().x,
                                                    }));

    ImGui::SeparatorText("Tooltip, progress, and badges");
    CaptureFeedbackDiagnostic(state, "Tooltip trigger",
                              dgui::Button(*dgui, dgui::DguiButtonDesc{
                                                      .label = "Hover target",
                                                      .variant = dgui::DguiButtonVariant::Ghost,
                                                  }));
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Tooltip preview: concise, readable, and not a fallback.");
    }
    ImGui::ProgressBar(0.62F, ImVec2{-1.0F, 0.0F}, "Importing 62%");
    CaptureFeedbackDiagnostic(state, "Error badge",
                              dgui::StatusBadge(*dgui, dgui::DguiStatusBadgeDesc{
                                                           .label = "Error",
                                                           .kind = dgui::DguiStatusKind::Error,
                                                       }));
    ImGui::SameLine();
    CaptureFeedbackDiagnostic(state, "Progress badge",
                              dgui::StatusBadge(*dgui, dgui::DguiStatusBadgeDesc{
                                                           .label = "Working",
                                                           .kind = dgui::DguiStatusKind::Neutral,
                                                       }));

    ImGui::TextWrapped("Manual gate: modal hierarchy, toast/banner severity, tooltip placement, "
                       "progress text, and error badge contrast require visual inspection.");
    DrawManualNotes(state);

    if (state.diagnostics.dialogFeedback.empty()) {
        SetDguiLabCertification(state, DguiLabCertificationMatrix::DialogFeedback,
                                DguiLabCertificationState::Warn,
                                "Manual feedback/dialog inspection required");
    } else {
        SetDguiLabCertification(state, DguiLabCertificationMatrix::DialogFeedback,
                                DguiLabCertificationState::Error, state.diagnostics.dialogFeedback);
    }

    ImGui::End();
}

} // namespace duct::dgui_lab
