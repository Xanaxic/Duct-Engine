#include "labs/ui_lab/windows/diagnostics_window.h"

#include <imgui.h>

namespace duct::ui_lab {

namespace {

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{320.0F, 530.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{560.0F, 170.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{560.0F, 170.0F}, ImGuiCond_FirstUseEver);
}

void DrawDiagnosticRow(const char* label, const std::string& message, bool& hasMessages) {
    if (message.empty()) {
        return;
    }
    hasMessages = true;
    ImGui::Text("%s:", label);
    ImGui::SameLine();
    ImGui::TextUnformatted(message.c_str());
}

void DrawCertificationRow(const UiLabCertificationRecord& record, bool showOnlyFailing,
                          bool& hasMessages) {
    if (record.matrixName == nullptr) {
        return;
    }
    if (showOnlyFailing && !CertificationStateIsFailing(record.state)) {
        return;
    }

    hasMessages = true;
    ImGui::Text("%s: %s", record.matrixName, CertificationStateLabel(record.state));
    if (!record.firstDiagnostic.empty()) {
        ImGui::SameLine();
        ImGui::TextUnformatted(record.firstDiagnostic.c_str());
    }
}

} // namespace

void DrawDiagnosticsWindow(UiLabAppState& state, const ui_runtime::UiDrawContext& ui) {
    if (!state.windows.diagnostics) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("Diagnostics", &state.windows.diagnostics)) {
        ImGui::End();
        return;
    }

    ImGui::Text("Theme service: %s", ui.theme != nullptr ? "ready" : "missing");
    ImGui::SameLine();
    ImGui::Text("Icon registry: %s", ui.icons != nullptr ? "ready" : "missing");
    ImGui::SameLine();
    ImGui::Text("Filter: %s", state.diagnostics.showOnlyFailing ? "failing only" : "all");
    ImGui::Separator();

    bool hasMessages = false;
    for (const UiLabCertificationRecord& record : state.certifications) {
        DrawCertificationRow(record, state.diagnostics.showOnlyFailing, hasMessages);
    }
    ImGui::Separator();
    DrawDiagnosticRow("Runtime", state.diagnostics.runtime, hasMessages);
    DrawDiagnosticRow("DGUI", state.diagnostics.dgui, hasMessages);
    DrawDiagnosticRow("DGUI Stats", state.diagnostics.dguiFrameStats, hasMessages);
    DrawDiagnosticRow("Icons", state.diagnostics.icon, hasMessages);
    DrawDiagnosticRow("Buttons", state.diagnostics.button, hasMessages);
    DrawDiagnosticRow("Toolbar", state.diagnostics.toolbar, hasMessages);
    DrawDiagnosticRow("Panel Shell", state.diagnostics.panelShell, hasMessages);
    DrawDiagnosticRow("Viewport Chrome", state.diagnostics.viewportChrome, hasMessages);
    DrawDiagnosticRow("Dialog Feedback", state.diagnostics.dialogFeedback, hasMessages);
    DrawDiagnosticRow("DGUI Quality", state.diagnostics.dguiQuality, hasMessages);
    DrawDiagnosticRow("Theme", state.diagnostics.theme, hasMessages);
    DrawDiagnosticRow("Workspace", state.diagnostics.workspace, hasMessages);
    if (!hasMessages) {
        ImGui::TextUnformatted("No diagnostics.");
    }

    ImGui::End();
}

} // namespace duct::ui_lab
