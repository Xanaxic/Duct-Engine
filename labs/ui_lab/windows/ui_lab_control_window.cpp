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
        UiLabModeLabel(UiLabMode::ProductSurfaces),
        UiLabModeLabel(UiLabMode::ProjectShowcase),
        UiLabModeLabel(UiLabMode::EditorShellHarness),
        UiLabModeLabel(UiLabMode::ChromeVisualMatrix),
        UiLabModeLabel(UiLabMode::AllDiagnostics),
    };
    if (ImGui::Combo("##ui_lab_mode", &activeMode, modes, IM_ARRAYSIZE(modes))) {
        state.activeMode = static_cast<UiLabMode>(activeMode);
        ResetUiLabWindowLayout(state);
    }
    ImGui::Separator();

    ImGui::TextUnformatted("Windows");
    ImGui::Separator();
    ImGui::TextDisabled("Pages");
    ImGui::Checkbox("Project Manager Page", &state.windows.projectManagerPage);
    ImGui::Checkbox("Editor Workspace Page", &state.windows.editorWorkspacePage);
    ImGui::Checkbox("Window Chrome Page", &state.windows.windowChromePage);
    ImGui::TextDisabled("Element galleries");
    ImGui::Checkbox("DGUI Foundation", &state.windows.dguiFoundation);
    ImGui::Checkbox("Icon Matrix", &state.windows.iconGallery);
    ImGui::Checkbox("Button Matrix", &state.windows.buttonGallery);
    ImGui::Checkbox("Toolbar Matrix", &state.windows.toolbarGallery);
    ImGui::Checkbox("Panel Shell Matrix", &state.windows.panelShellMatrix);
    ImGui::Checkbox("Viewport Chrome Matrix", &state.windows.viewportChromeMatrix);
    ImGui::Checkbox("Dialog and Feedback Matrix", &state.windows.dialogFeedbackMatrix);
    ImGui::Checkbox("DGUI Quality Matrix", &state.windows.dguiQualityMatrix);
    ImGui::Checkbox("Theme Gallery", &state.windows.themeGallery);
    ImGui::Checkbox("Widget Inspector (Project Showcase)", &state.windows.widgetInspector);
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

    ImGui::SeparatorText("Workspace Fixture");
    int preset = static_cast<int>(state.workspace.preset);
    const char* presets[] = {
        UiLabFixturePresetLabel(UiLabFixturePreset::CleanProject),
        UiLabFixturePresetLabel(UiLabFixturePreset::DirtyScene),
        UiLabFixturePresetLabel(UiLabFixturePreset::SaveAsRequired),
        UiLabFixturePresetLabel(UiLabFixturePreset::BlockingDiagnostic),
        UiLabFixturePresetLabel(UiLabFixturePreset::DpiChromeRestart),
    };
    if (ImGui::Combo("Fixture", &preset, presets, IM_ARRAYSIZE(presets))) {
        ApplyUiLabWorkspacePreset(state.workspace, static_cast<UiLabFixturePreset>(preset));
    }

    ImGui::SeparatorText("Action Recorder");
    if (ImGui::Button("Clear Actions")) {
        state.workspace.actions.Clear();
    }
    const auto& records = state.workspace.actions.Records();
    ImGui::Text("Recorded actions: %u", static_cast<unsigned>(records.size()));
    if (ImGui::BeginChild("ui_lab_action_recorder", ImVec2{0.0F, 120.0F},
                          ImGuiChildFlags_Borders)) {
        if (records.empty()) {
            ImGui::TextUnformatted("No actions recorded.");
        } else {
            for (const UiLabRecordedAction& record : records) {
                ImGui::Text("#%llu %s.%s %s", static_cast<unsigned long long>(record.sequence),
                            record.surface.c_str(), record.action.c_str(), record.detail.c_str());
            }
        }
    }
    ImGui::EndChild();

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
