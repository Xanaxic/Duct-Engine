#include "labs/ui_lab/screens/button_gallery.h"

#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include <imgui.h>

#include <string>

namespace duct::ui_lab {

namespace {

void DrawButtonResultDiagnostic(UiLabAppState& state,
                                const Result<editor_widgets::DuctButtonResult>& result) {
    if (result.IsOk()) {
        return;
    }
    state.lastIconError = std::string(result.GetMessage());
    ImGui::TextUnformatted("Button primitive error:");
    ImGui::TextUnformatted(state.lastIconError.c_str());
}

void DrawTextButton(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                    editor_widgets::DuctButtonDesc desc) {
    DrawButtonResultDiagnostic(state, editor_widgets::DuctTextButton(ui, desc));
}

void DrawIconDiagnostic(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                        editor_widgets::DuctButtonDesc desc) {
    const auto result = editor_widgets::DuctIconButton(ui, desc);
    if (result.IsOk()) {
        return;
    }
    state.lastIconError = std::string(result.GetMessage());
    ImGui::TextUnformatted("Icon button diagnostic:");
    ImGui::TextUnformatted(state.lastIconError.c_str());
}

} // namespace

void DrawButtonGallery(UiLabAppState& state, const ui_runtime::UiDrawContext& ui) {
    ImGui::TextUnformatted("Button Gallery");
    ImGui::Separator();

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
    DrawIconDiagnostic(state, ui,
                       editor_widgets::DuctButtonDesc{
                           .label = "New file",
                           .variant = editor_widgets::DuctButtonVariant::Primary,
                           .iconRole = imgui_theme::EditorIconRole::NewFile,
                       });
    DrawButtonResultDiagnostic(state,
                               editor_widgets::DuctToolButton(
                                   ui, editor_widgets::DuctButtonDesc{
                                           .label = "Open folder",
                                           .variant = editor_widgets::DuctButtonVariant::Secondary,
                                           .state = editor_widgets::DuctButtonStateFlags::Selected,
                                           .iconRole = imgui_theme::EditorIconRole::OpenFolder,
                                       }));
}

} // namespace duct::ui_lab
