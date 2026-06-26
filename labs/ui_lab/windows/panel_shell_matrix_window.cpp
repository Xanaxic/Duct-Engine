#include "labs/ui_lab/windows/panel_shell_matrix_window.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_feedback.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_shell_chrome.h"

#include <imgui.h>

#include <string>

namespace duct::ui_lab {

namespace {

void ApplyWindowPlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{1280.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{430.0F, 360.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{430.0F, 360.0F}, ImGuiCond_FirstUseEver);
}

template <typename T>
void CapturePanelDiagnostic(UiLabAppState& state, const char* label, const Result<T>& result) {
    if (result.IsOk()) {
        return;
    }

    const std::string message = std::string(label) + ": " + std::string(result.GetMessage());
    if (state.diagnostics.panelShell.empty()) {
        state.diagnostics.panelShell = message;
    }
    ImGui::TextUnformatted(message.c_str());
}

void DrawManualNotes(UiLabAppState& state) {
    UiLabCertificationRecord& record =
        state.certifications[CertificationIndex(UiLabCertificationMatrix::PanelShell)];
    ImGui::InputTextMultiline("Inspection notes", record.manualNotes.data(),
                              record.manualNotes.size(), ImVec2{-1.0F, 54.0F});
}

} // namespace

void DrawPanelShellMatrixWindow(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                                const dgui::DguiContext* dgui) {
    if (!state.windows.panelShellMatrix) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("Panel Shell Matrix", &state.windows.panelShellMatrix)) {
        ImGui::End();
        return;
    }

    state.diagnostics.panelShell.clear();
    if (dgui == nullptr) {
        state.diagnostics.panelShell = "DGUI frame unavailable for Panel Shell Matrix";
        SetUiLabCertification(state, UiLabCertificationMatrix::PanelShell,
                              UiLabCertificationState::Error, state.diagnostics.panelShell);
        ImGui::TextUnformatted(state.diagnostics.panelShell.c_str());
        ImGui::End();
        return;
    }

    ImGui::TextUnformatted("Panel title/header actions");
    const editor_widgets::DuctWidgetActionDesc headerActions[]{
        editor_widgets::DuctWidgetActionDesc{
            .actionId = editor_widgets::DuctWidgetActionId{.value = 1U},
            .label = "Refresh",
        },
        editor_widgets::DuctWidgetActionDesc{
            .actionId = editor_widgets::DuctWidgetActionId{.value = 2U},
            .label = "Pin",
            .disabled = true,
        },
    };
    CapturePanelDiagnostic(state, "Panel header",
                           editor_widgets::DuctPanelHeader(
                               ui, editor_widgets::DuctPanelHeaderDesc{
                                       .title = "Hierarchy",
                                       .subtitle = "Scene tree",
                                       .state = editor_widgets::DuctPanelHeaderState::Active,
                                       .actions = headerActions,
                                       .width = ImGui::GetContentRegionAvail().x,
                                   }));

    ImGui::Spacing();
    if (ImGui::BeginTabBar("panel_shell_tabs")) {
        if (ImGui::BeginTabItem("Scene")) {
            ImGui::TextUnformatted("Scene tab content preview");
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Materials")) {
            ImGui::TextUnformatted("Materials tab content preview");
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Errors")) {
            ImGui::TextUnformatted("Error tab content preview");
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::SeparatorText("States");
    const float width = ImGui::GetContentRegionAvail().x;
    CapturePanelDiagnostic(state, "Empty state",
                           editor_widgets::DuctEmptyState(
                               ui, editor_widgets::DuctEmptyStateDesc{
                                       .iconRole = imgui_theme::EditorIconRole::DocumentList,
                                       .title = "No selection",
                                       .detail = "Choose an entity to inspect.",
                                       .width = width,
                                   }));
    CapturePanelDiagnostic(
        state, "Loading state",
        editor_widgets::DuctFeedbackBanner(ui, editor_widgets::DuctFeedbackBannerDesc{
                                                   .kind = editor_widgets::DuctFeedbackKind::Info,
                                                   .message = "Loading asset metadata",
                                                   .width = width,
                                               }));
    CapturePanelDiagnostic(
        state, "Error state",
        editor_widgets::DuctFeedbackBanner(ui, editor_widgets::DuctFeedbackBannerDesc{
                                                   .kind = editor_widgets::DuctFeedbackKind::Error,
                                                   .message = "Panel data unavailable",
                                                   .width = width,
                                               }));
    CapturePanelDiagnostic(
        state, "Shell status bar",
        editor_widgets::DuctShellBar(ui, editor_widgets::DuctShellBarDesc{
                                             .stableLabel = "ui_lab.panel_shell.status",
                                             .kind = editor_widgets::DuctShellBarKind::Status,
                                             .width = width,
                                         }));
    ImGui::Separator();
    ImGui::TextUnformatted("Section divider");
    ImGui::Separator();
    ImGui::TextWrapped("Manual gate: verify panel title, actions, tabs, and empty/loading/error "
                       "states remain readable at compact widths.");
    DrawManualNotes(state);

    if (state.diagnostics.panelShell.empty()) {
        SetUiLabCertification(state, UiLabCertificationMatrix::PanelShell,
                              UiLabCertificationState::Warn,
                              "Manual panel shell inspection required");
    } else {
        SetUiLabCertification(state, UiLabCertificationMatrix::PanelShell,
                              UiLabCertificationState::Error, state.diagnostics.panelShell);
    }

    ImGui::End();
}

} // namespace duct::ui_lab
