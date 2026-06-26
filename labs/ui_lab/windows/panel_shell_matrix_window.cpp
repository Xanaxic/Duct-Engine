#include "labs/ui_lab/windows/panel_shell_matrix_window.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_widgets.h"

#include <imgui.h>

#include <string>

namespace duct::ui_lab {

namespace {

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{1280.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{430.0F, 360.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{430.0F, 360.0F}, ImGuiCond_FirstUseEver);
}

template <typename T>
void CapturePanelDiagnostic(UiLabAppState& state, const char* label, const Result<T>& result) {
    if (result.IsOk()) {
        return;
    }

    const std::string message = std::string(label) + ": " + std::string(result.GetMessage());
    if (state.diagnostics.panelShell.empty()) {
        state.diagnostics.panelShell = message;
    }
    ImGui::TextUnformatted(message.c_str());
}

void DrawManualNotes(UiLabAppState& state) {
    UiLabCertificationRecord& record =
        state.certifications[CertificationIndex(UiLabCertificationMatrix::PanelShell)];
    ImGui::InputTextMultiline("Inspection notes", record.manualNotes.data(),
                              record.manualNotes.size(), ImVec2{-1.0F, 54.0F});
}

} // namespace

void DrawPanelShellMatrixWindow(UiLabAppState& state, const dgui::DguiContext* dgui) {
    if (!state.windows.panelShellMatrix) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("Panel Shell Matrix", &state.windows.panelShellMatrix)) {
        ImGui::End();
        return;
    }

    state.diagnostics.panelShell.clear();
    if (dgui == nullptr) {
        state.diagnostics.panelShell = "DGUI frame unavailable for Panel Shell Matrix";
        SetUiLabCertification(state, UiLabCertificationMatrix::PanelShell,
                              UiLabCertificationState::Error, state.diagnostics.panelShell);
        ImGui::TextUnformatted(state.diagnostics.panelShell.c_str());
        ImGui::End();
        return;
    }

    ImGui::TextUnformatted("Panel title/header actions");
    CapturePanelDiagnostic(state, "Panel title badge",
                           dgui::StatusBadge(*dgui, dgui::DguiStatusBadgeDesc{
                                                        .label = "Hierarchy",
                                                        .kind = dgui::DguiStatusKind::Neutral,
                                                    }));
    ImGui::SameLine();
    CapturePanelDiagnostic(state, "Header action",
                           dgui::Button(*dgui, dgui::DguiButtonDesc{
                                                   .label = "Refresh",
                                                   .variant = dgui::DguiButtonVariant::Ghost,
                                                   .width = 86.0F,
                                               }));
    ImGui::SameLine();
    CapturePanelDiagnostic(state, "Disabled header action",
                           dgui::Button(*dgui, dgui::DguiButtonDesc{
                                                   .label = "Pin",
                                                   .variant = dgui::DguiButtonVariant::Secondary,
                                                   .disabled = true,
                                                   .width = 64.0F,
                                               }));

    ImGui::Spacing();
    if (ImGui::BeginTabBar("panel_shell_tabs")) {
        if (ImGui::BeginTabItem("Scene")) {
            ImGui::TextUnformatted("Scene tab content preview");
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Materials")) {
            ImGui::TextUnformatted("Materials tab content preview");
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Errors")) {
            ImGui::TextUnformatted("Error tab content preview");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::SeparatorText("States");
    const float width = ImGui::GetContentRegionAvail().x;
    CapturePanelDiagnostic(state, "Empty state",
                           dgui::Card(*dgui, dgui::DguiCardDesc{
                                                 .label = "No selection",
                                                 .detail = "Choose an entity to inspect.",
                                                 .width = width,
                                             }));
    CapturePanelDiagnostic(state, "Loading state",
                           dgui::DenseRow(*dgui, dgui::DguiDenseRowDesc{
                                                     .label = "Loading asset metadata",
                                                     .detail = "background task",
                                                     .status = "loading",
                                                     .width = width,
                                                 }));
    CapturePanelDiagnostic(state, "Error state",
                           dgui::DenseRow(*dgui, dgui::DguiDenseRowDesc{
                                                     .label = "Panel data unavailable",
                                                     .detail = "diagnostic is visible",
                                                     .status = "error",
                                                     .width = width,
                                                 }));
    ImGui::Separator();
    ImGui::TextUnformatted("Section divider");
    ImGui::Separator();
    ImGui::TextWrapped("Manual gate: verify panel title, actions, tabs, and empty/loading/error "
                       "states remain readable at compact widths.");
    DrawManualNotes(state);

    if (state.diagnostics.panelShell.empty()) {
        SetUiLabCertification(state, UiLabCertificationMatrix::PanelShell,
                              UiLabCertificationState::Warn,
                              "Manual panel shell inspection required");
    } else {
        SetUiLabCertification(state, UiLabCertificationMatrix::PanelShell,
                              UiLabCertificationState::Error, state.diagnostics.panelShell);
    }

    ImGui::End();
}

} // namespace duct::ui_lab
