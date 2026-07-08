#include "labs/ui/dgui_lab/windows/theme_gallery_window.h"

#include "engine/ui/imgui_theme/imgui_theme.h"

#include <imgui.h>

#include <string>

namespace duct::dgui_lab {

namespace {

void ApplyWindowPlacement(const DguiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{16.0F, 360.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{280.0F, 300.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{280.0F, 300.0F}, ImGuiCond_FirstUseEver);
}

void DrawColorSwatch(DguiLabAppState& state, const char* label,
                     const imgui_theme::EditorThemeRuntimeStore& theme,
                     imgui_theme::EditorColorRole role) {
    auto color = imgui_theme::TryColor(theme, role);
    if (color.IsErr()) {
        if (state.diagnostics.theme.empty()) {
            state.diagnostics.theme = std::string(color.GetMessage());
        }
        ImGui::TextUnformatted(std::string(color.GetMessage()).c_str());
        return;
    }
    const auto value = color.Unwrap();
    ImGui::ColorButton(label, ImVec4{value.x, value.y, value.z, value.w},
                       ImGuiColorEditFlags_NoTooltip, ImVec2{48.0F, 28.0F});
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
}

void DrawSpacingRow(DguiLabAppState& state, const char* label,
                    const imgui_theme::EditorThemeRuntimeStore& theme,
                    imgui_theme::EditorSpacingRole role) {
    const auto spacing = imgui_theme::TrySpacing(theme, role);
    if (spacing.IsErr()) {
        if (state.diagnostics.theme.empty()) {
            state.diagnostics.theme = std::string(spacing.GetMessage());
        }
        ImGui::TextUnformatted(std::string(spacing.GetMessage()).c_str());
        return;
    }
    ImGui::Text("%s: %.1f", label, spacing.Unwrap());
}

} // namespace

void DrawThemeGalleryWindow(DguiLabAppState& state, const ui_runtime::UiDrawContext& ui) {
    if (!state.windows.themeGallery) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("Theme Gallery", &state.windows.themeGallery)) {
        ImGui::End();
        return;
    }

    state.diagnostics.theme.clear();
    if (ui.theme == nullptr || ui.theme->Current() == nullptr) {
        state.diagnostics.theme = "Theme runtime is unavailable";
        ImGui::TextUnformatted(state.diagnostics.theme.c_str());
        ImGui::End();
        return;
    }

    ImGui::TextUnformatted("Colors");
    DrawColorSwatch(state, "Window", *ui.theme, imgui_theme::EditorColorRole::WindowBg);
    DrawColorSwatch(state, "Panel", *ui.theme, imgui_theme::EditorColorRole::PanelBg);
    DrawColorSwatch(state, "Accent", *ui.theme, imgui_theme::EditorColorRole::Accent);
    DrawColorSwatch(state, "Warning", *ui.theme, imgui_theme::EditorColorRole::Warning);
    DrawColorSwatch(state, "Error", *ui.theme, imgui_theme::EditorColorRole::Error);
    DrawColorSwatch(state, "Success", *ui.theme, imgui_theme::EditorColorRole::Success);

    ImGui::Spacing();
    ImGui::TextUnformatted("Spacing");
    DrawSpacingRow(state, "Panel padding", *ui.theme, imgui_theme::EditorSpacingRole::PanelPadding);
    DrawSpacingRow(state, "Item spacing", *ui.theme, imgui_theme::EditorSpacingRole::ItemSpacing);
    DrawSpacingRow(state, "Toolbar padding", *ui.theme,
                   imgui_theme::EditorSpacingRole::ToolbarPadding);
    DrawSpacingRow(state, "Inspector row", *ui.theme,
                   imgui_theme::EditorSpacingRole::InspectorRowHeight);

    ImGui::End();
}

} // namespace duct::dgui_lab
