#include "labs/ui_lab/windows/ui_lab_control_window.h"

#include <imgui.h>

namespace duct::ui_lab {

namespace {

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{16.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{280.0F, 320.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{280.0F, 320.0F}, ImGuiCond_FirstUseEver);
}

} // namespace

void DrawUiLabControlWindow(UiLabAppState& state) {
    ApplyWindowPlacement(state);
    if (!ImGui::Begin("UI Lab Control", nullptr, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }

    ImGui::TextUnformatted("Windows");
    ImGui::Separator();
    ImGui::Checkbox("DGUI Foundation", &state.windows.dguiFoundation);
    ImGui::Checkbox("Icon Gallery", &state.windows.iconGallery);
    ImGui::Checkbox("Button Gallery", &state.windows.buttonGallery);
    ImGui::Checkbox("Toolbar Gallery", &state.windows.toolbarGallery);
    ImGui::Checkbox("Theme Gallery", &state.windows.themeGallery);
    ImGui::Checkbox("Diagnostics", &state.windows.diagnostics);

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

    ImGui::End();
}

} // namespace duct::ui_lab
