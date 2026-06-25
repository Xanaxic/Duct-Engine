#include "labs/ui_lab/windows/button_gallery_window.h"

#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include <imgui.h>

#include <string>

namespace duct::ui_lab {

namespace {

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{900.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{360.0F, 260.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{360.0F, 260.0F}, ImGuiCond_FirstUseEver);
}

void CaptureButtonDiagnostic(UiLabAppState& state, const char* label,
                             const Result<editor_widgets::DuctButtonResult>& result) {
    if (result.IsOk()) {
        return;
    }

    const std::string message = std::string(label) + ": " + std::string(result.GetMessage());
    if (state.diagnostics.button.empty()) {
        state.diagnostics.button = message;
    }
    ImGui::TextUnformatted(message.c_str());
}

void DrawTextButton(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                    editor_widgets::DuctButtonDesc desc) {
    CaptureButtonDiagnostic(state, desc.label, editor_widgets::DuctTextButton(ui, desc));
}

} // namespace

void DrawButtonGalleryWindow(UiLabAppState& state, const ui_runtime::UiDrawContext& ui) {
    if (!state.windows.buttonGallery) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("Button Gallery", &state.windows.buttonGallery)) {
        ImGui::End();
        return;
    }

    state.diagnostics.button.clear();
    ImGui::TextUnformatted("Text Buttons");
    DrawTextButton(state, ui,
                   editor_widgets::DuctButtonDesc{
                       .label = "Primary",
                       .variant = editor_widgets::DuctButtonVariant::Primary,
                   });
    ImGui::SameLine();
    DrawTextButton(state, ui,
                   editor_widgets::DuctButtonDesc{
                       .label = "Secondary",
                       .variant = editor_widgets::DuctButtonVariant::Secondary,
                   });
    ImGui::SameLine();
    DrawTextButton(state, ui,
                   editor_widgets::DuctButtonDesc{
                       .label = "Danger",
                       .variant = editor_widgets::DuctButtonVariant::Danger,
                   });

    ImGui::Spacing();
    ImGui::TextUnformatted("States");
    DrawTextButton(state, ui,
                   editor_widgets::DuctButtonDesc{
                       .label = "Selected",
                       .variant = editor_widgets::DuctButtonVariant::Secondary,
                       .state = editor_widgets::DuctButtonStateFlags::Selected,
                   });
    ImGui::SameLine();
    DrawTextButton(state, ui,
                   editor_widgets::DuctButtonDesc{
                       .label = "Disabled",
                       .variant = editor_widgets::DuctButtonVariant::Primary,
                       .state = editor_widgets::DuctButtonStateFlags::Disabled,
                   });

    ImGui::Spacing();
    ImGui::TextUnformatted("Raster Icon Buttons");
    CaptureButtonDiagnostic(state, "New file",
                            editor_widgets::DuctIconButton(
                                ui, editor_widgets::DuctButtonDesc{
                                        .label = "New file",
                                        .variant = editor_widgets::DuctButtonVariant::Primary,
                                        .iconRole = imgui_theme::EditorIconRole::NewFile,
                                    }));
    CaptureButtonDiagnostic(state, "Open folder",
                            editor_widgets::DuctToolButton(
                                ui, editor_widgets::DuctButtonDesc{
                                        .label = "Open folder",
                                        .variant = editor_widgets::DuctButtonVariant::Secondary,
                                        .state = editor_widgets::DuctButtonStateFlags::Selected,
                                        .iconRole = imgui_theme::EditorIconRole::OpenFolder,
                                    }));

    ImGui::End();
}

} // namespace duct::ui_lab
