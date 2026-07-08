#include "labs/ui/dgui_lab/windows/dgui_lab_control_window.h"

#include <imgui.h>

namespace duct::dgui_lab {

namespace {

void ApplyWindowPlacement(const DguiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{16.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{310.0F, 500.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{310.0F, 500.0F}, ImGuiCond_FirstUseEver);
}

} // namespace

void DrawDguiLabControlWindow(DguiLabAppState& state) {
    ApplyWindowPlacement(state);
    if (!ImGui::Begin("DGUI Lab Control", nullptr, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }

    ImGui::TextUnformatted("Mode");
    int activeMode = static_cast<int>(state.activeMode);
    const char* modes[] = {
        DguiLabModeLabel(DguiLabMode::ComponentGallery),
        DguiLabModeLabel(DguiLabMode::AllDiagnostics),
    };
    if (ImGui::Combo("##dgui_lab_mode", &activeMode, modes, IM_ARRAYSIZE(modes))) {
        state.activeMode = static_cast<DguiLabMode>(activeMode);
        ResetDguiLabWindowLayout(state);
    }
    ImGui::Separator();

    ImGui::TextUnformatted("Windows");
    ImGui::Separator();
    ImGui::TextDisabled("DGUI QA");
    ImGui::Checkbox("DGUI Foundation", &state.windows.dguiFoundation);
    ImGui::Checkbox("Icon Matrix", &state.windows.iconGallery);
    ImGui::Checkbox("Button Matrix", &state.windows.buttonGallery);
    ImGui::Checkbox("Toolbar Matrix", &state.windows.toolbarGallery);
    ImGui::Checkbox("Panel Shell Matrix", &state.windows.panelShellMatrix);
    ImGui::Checkbox("Viewport Chrome Matrix", &state.windows.viewportChromeMatrix);
    ImGui::Checkbox("Dialog and Feedback Matrix", &state.windows.dialogFeedbackMatrix);
    ImGui::Checkbox("DGUI Quality Matrix", &state.windows.dguiQualityMatrix);
    ImGui::Checkbox("Theme Gallery", &state.windows.themeGallery);
    ImGui::Checkbox("Diagnostics", &state.windows.diagnostics);
    ImGui::Checkbox("Show only failing diagnostics", &state.diagnostics.showOnlyFailing);

    ImGui::Spacing();
    if (ImGui::Button("Show All")) {
        SetAllDguiLabGalleryWindowsVisible(state, true);
    }
    ImGui::SameLine();
    if (ImGui::Button("Hide Galleries")) {
        SetAllDguiLabGalleryWindowsVisible(state, false);
    }

    if (ImGui::Button("Reset Layout")) {
        ResetDguiLabWindowLayout(state);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset Controls")) {
        ResetDguiLabControls(state);
    }

    ImGui::Spacing();
    ImGui::Text("Icon size: %.0f px", state.iconPreview.sizePx);
    ImGui::Text("Active toolbar item: %u", static_cast<unsigned>(state.toolbar.activeItemId.value));

    ImGui::SeparatorText("Certification");
    for (const DguiLabCertificationRecord& record : state.certifications) {
        if (record.matrixName == nullptr) {
            continue;
        }
        ImGui::Text("%s: %s", record.matrixName, CertificationStateLabel(record.state));
        if (!record.firstDiagnostic.empty()) {
            ImGui::TextWrapped("%s", record.firstDiagnostic.c_str());
        }
    }

    ImGui::End();
}

} // namespace duct::dgui_lab
