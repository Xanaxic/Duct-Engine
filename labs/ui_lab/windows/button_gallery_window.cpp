#include "labs/ui_lab/windows/button_gallery_window.h"

#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include <imgui.h>

#include <array>
#include <string>

namespace duct::ui_lab {

namespace {

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{900.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{520.0F, 460.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{520.0F, 460.0F}, ImGuiCond_FirstUseEver);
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

void CaptureDguiButtonDiagnostic(UiLabAppState& state, const char* label,
                                 const Result<dgui::DguiButtonResult>& result) {
    if (result.IsOk()) {
        return;
    }

    const std::string message = std::string(label) + ": " + std::string(result.GetMessage());
    if (state.diagnostics.button.empty()) {
        state.diagnostics.button = message;
    }
    ImGui::TextUnformatted(message.c_str());
}

[[nodiscard]] auto DguiVariantName(dgui::DguiButtonVariant variant) noexcept -> const char* {
    switch (variant) {
    case dgui::DguiButtonVariant::Primary:
        return "Primary";
    case dgui::DguiButtonVariant::Secondary:
        return "Secondary";
    case dgui::DguiButtonVariant::Danger:
        return "Danger";
    case dgui::DguiButtonVariant::Ghost:
        return "Ghost";
    }
    return "Unknown";
}

[[nodiscard]] auto DguiStateName(dgui::DguiButtonInteractionState state) noexcept -> const char* {
    switch (state) {
    case dgui::DguiButtonInteractionState::Idle:
        return "Idle";
    case dgui::DguiButtonInteractionState::Hovered:
        return "Hover";
    case dgui::DguiButtonInteractionState::Pressed:
        return "Pressed";
    case dgui::DguiButtonInteractionState::Disabled:
        return "Disabled";
    case dgui::DguiButtonInteractionState::Selected:
        return "Selected";
    }
    return "Unknown";
}

void DrawDguiButtonStateMatrix(UiLabAppState& state, const dgui::DguiContext& dguiContext) {
    constexpr std::array<dgui::DguiButtonVariant, 4> kVariants{{
        dgui::DguiButtonVariant::Primary,
        dgui::DguiButtonVariant::Secondary,
        dgui::DguiButtonVariant::Danger,
        dgui::DguiButtonVariant::Ghost,
    }};
    constexpr std::array<dgui::DguiButtonInteractionState, 5> kStates{{
        dgui::DguiButtonInteractionState::Idle,
        dgui::DguiButtonInteractionState::Hovered,
        dgui::DguiButtonInteractionState::Pressed,
        dgui::DguiButtonInteractionState::Selected,
        dgui::DguiButtonInteractionState::Disabled,
    }};

    if (!ImGui::BeginTable("button_state_matrix", 6,
                           ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg)) {
        return;
    }
    ImGui::TableSetupColumn("Variant");
    for (dgui::DguiButtonInteractionState stateValue : kStates) {
        ImGui::TableSetupColumn(DguiStateName(stateValue));
    }
    ImGui::TableHeadersRow();

    for (dgui::DguiButtonVariant variant : kVariants) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(DguiVariantName(variant));
        for (dgui::DguiButtonInteractionState stateValue : kStates) {
            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(variant) * 10 + static_cast<int>(stateValue));
            CaptureDguiButtonDiagnostic(
                state, DguiStateName(stateValue),
                dgui::Button(
                    dguiContext,
                    dgui::DguiButtonDesc{
                        .label = DguiStateName(stateValue),
                        .variant = variant,
                        .forcedState = stateValue,
                        .selected = stateValue == dgui::DguiButtonInteractionState::Selected,
                        .disabled = stateValue == dgui::DguiButtonInteractionState::Disabled,
                        .width = 82.0F,
                    }));
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

} // namespace

void DrawButtonGalleryWindow(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                             const dgui::DguiContext* dgui) {
    if (!state.windows.buttonGallery) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("Button Matrix", &state.windows.buttonGallery)) {
        ImGui::End();
        return;
    }

    state.diagnostics.button.clear();
    ImGui::TextUnformatted("Editor widget button forms");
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
                                        .label = "Icon + text",
                                        .variant = editor_widgets::DuctButtonVariant::Secondary,
                                        .state = editor_widgets::DuctButtonStateFlags::Selected,
                                        .iconRole = imgui_theme::EditorIconRole::OpenFolder,
                                    }));

    ImGui::Spacing();
    ImGui::TextUnformatted("Narrow and long-label cases");
    DrawTextButton(state, ui,
                   editor_widgets::DuctButtonDesc{
                       .label = "Narrow",
                       .variant = editor_widgets::DuctButtonVariant::Secondary,
                       .width = 54.0F,
                   });
    DrawTextButton(state, ui,
                   editor_widgets::DuctButtonDesc{
                       .label = "Long label requiring clipping inside a fixed button width",
                       .variant = editor_widgets::DuctButtonVariant::Primary,
                       .width = 180.0F,
                   });

    const auto missingIcon = editor_widgets::DuctIconButton(
        ui, editor_widgets::DuctButtonDesc{
                .label = "Missing icon probe",
                .variant = editor_widgets::DuctButtonVariant::Danger,
                .iconRole = static_cast<imgui_theme::EditorIconRole>(-1),
            });
    std::string missingIconMessage;
    if (missingIcon.IsErr()) {
        missingIconMessage =
            "Missing icon probe rejected: " + std::string(missingIcon.GetMessage());
        if (state.diagnostics.button.empty()) {
            state.diagnostics.button = missingIconMessage;
        }
        ImGui::TextUnformatted(missingIconMessage.c_str());
    } else if (state.diagnostics.button.empty()) {
        state.diagnostics.button = "Missing icon probe unexpectedly resolved";
    }

    ImGui::Spacing();
    ImGui::TextWrapped("Manual gate: compare idle, hover, pressed, selected, and disabled states; "
                       "long labels must clip cleanly inside the button frame.");
    if (dgui == nullptr) {
        if (state.diagnostics.button.empty()) {
            state.diagnostics.button = "DGUI frame unavailable for forced state matrix";
        }
        ImGui::TextUnformatted(state.diagnostics.button.c_str());
    } else {
        DrawDguiButtonStateMatrix(state, *dgui);
    }

    if (dgui == nullptr ||
        (!state.diagnostics.button.empty() && state.diagnostics.button != missingIconMessage)) {
        SetUiLabCertification(state, UiLabCertificationMatrix::Button,
                              UiLabCertificationState::Error, state.diagnostics.button);
    } else {
        SetUiLabCertification(
            state, UiLabCertificationMatrix::Button, UiLabCertificationState::Warn,
            !missingIconMessage.empty() ? missingIconMessage : "Manual visual inspection required");
    }

    ImGui::End();
}

} // namespace duct::ui_lab
