#include "labs/ui_lab/windows/ui_lab_control_window.h"

#include <imgui.h>

namespace duct::ui_lab {

namespace {

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{16.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{310.0F, 500.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{310.0F, 500.0F}, ImGuiCond_FirstUseEver);
}

} // namespace

void DrawUiLabControlWindow(UiLabAppState& state) {
    ApplyWindowPlacement(state);
    if (!ImGui::Begin("UI Lab Control", nullptr, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }

    ImGui::TextUnformatted("Mode");
    int activeMode = static_cast<int>(state.activeMode);
    const char* modes[] = {
        UiLabModeLabel(UiLabMode::ComponentGallery),
        UiLabModeLabel(UiLabMode::AllDiagnostics),
    };
    if (ImGui::Combo("##ui_lab_mode", &activeMode, modes, IM_ARRAYSIZE(modes))) {
        state.activeMode = static_cast<UiLabMode>(activeMode);
        ResetUiLabWindowLayout(state);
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
        SetAllUiLabGalleryWindowsVisible(state, true);
    }
    ImGui::SameLine();
    if (ImGui::Button("Hide Galleries")) {
        SetAllUiLabGalleryWindowsVisible(state, false);
    }

    if (ImGui::Button("Reset Layout")) {
        ResetUiLabWindowLayout(state);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset Controls")) {
        ResetUiLabControls(state);
    }

    ImGui::Spacing();
    ImGui::Text("Icon size: %.0f px", state.iconPreview.sizePx);
    ImGui::Text("Active toolbar item: %u", static_cast<unsigned>(state.toolbar.activeItemId.value));

    ImGui::SeparatorText("Certification");
    for (const UiLabCertificationRecord& record : state.certifications) {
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

} // namespace duct::ui_lab
