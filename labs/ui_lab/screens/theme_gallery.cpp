#include "labs/ui_lab/screens/theme_gallery.h"

#include "engine/ui/imgui_theme/imgui_theme.h"

#include <imgui.h>

namespace duct::ui_lab {

namespace {

void DrawColorSwatch(const char* label, const imgui_theme::EditorThemeRuntimeStore& theme,
                     imgui_theme::EditorColorRole role) {
    auto color = imgui_theme::TryColor(theme, role);
    if (color.IsErr()) {
        ImGui::TextUnformatted(color.GetMessage().data());
        return;
    }
    const auto value = color.Unwrap();
    ImGui::ColorButton(label, ImVec4{value.x, value.y, value.z, value.w},
                       ImGuiColorEditFlags_NoTooltip, ImVec2{48.0F, 28.0F});
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
}

} // namespace

void DrawThemeGallery(UiLabAppState&, const ui_runtime::UiDrawContext& ui) {
    if (ui.theme == nullptr || ui.theme->Current() == nullptr) {
        ImGui::TextUnformatted("Theme runtime is unavailable.");
        return;
    }

    ImGui::TextUnformatted("Theme Gallery");
    ImGui::Separator();

    DrawColorSwatch("Window", *ui.theme, imgui_theme::EditorColorRole::WindowBg);
    DrawColorSwatch("Panel", *ui.theme, imgui_theme::EditorColorRole::PanelBg);
    DrawColorSwatch("Accent", *ui.theme, imgui_theme::EditorColorRole::Accent);
    DrawColorSwatch("Warning", *ui.theme, imgui_theme::EditorColorRole::Warning);
    DrawColorSwatch("Error", *ui.theme, imgui_theme::EditorColorRole::Error);
    DrawColorSwatch("Success", *ui.theme, imgui_theme::EditorColorRole::Success);
}

} // namespace duct::ui_lab
