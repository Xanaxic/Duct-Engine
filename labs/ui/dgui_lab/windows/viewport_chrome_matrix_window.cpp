#include "labs/ui/dgui_lab/windows/viewport_chrome_matrix_window.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_viewport_chrome.h"

#include <imgui.h>

#include <string>

namespace duct::dgui_lab {

namespace {

void ApplyWindowPlacement(const DguiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{1280.0F, 394.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{430.0F, 390.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{430.0F, 390.0F}, ImGuiCond_FirstUseEver);
}

[[nodiscard]] auto ToRect(const ImVec2& min, const ImVec2& size) noexcept -> dgui::DguiRect {
    return dgui::DguiRect{
        .min = dgui::DguiVec2{.x = min.x, .y = min.y},
        .max = dgui::DguiVec2{.x = min.x + size.x, .y = min.y + size.y},
    };
}

template <typename T>
void CaptureViewportDiagnostic(DguiLabAppState& state, const char* label, const Result<T>& result) {
    if (result.IsOk()) {
        return;
    }

    const std::string message = std::string(label) + ": " + std::string(result.GetMessage());
    if (state.diagnostics.viewportChrome.empty()) {
        state.diagnostics.viewportChrome = message;
    }
    ImGui::TextUnformatted(message.c_str());
}

void DrawManualNotes(DguiLabAppState& state) {
    DguiLabCertificationRecord& record =
        state.certifications[CertificationIndex(DguiLabCertificationMatrix::ViewportChrome)];
    ImGui::InputTextMultiline("Inspection notes", record.manualNotes.data(),
                              record.manualNotes.size(), ImVec2{-1.0F, 48.0F});
}

} // namespace

void DrawViewportChromeMatrixWindow(DguiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                                    const dgui::DguiContext* dgui) {
    if (!state.windows.viewportChromeMatrix) {
        return;
    }

    ApplyWindowPlacement(state);
    if (!ImGui::Begin("Viewport Chrome Matrix", &state.windows.viewportChromeMatrix)) {
        ImGui::End();
        return;
    }

    state.diagnostics.viewportChrome.clear();
    if (dgui == nullptr) {
        state.diagnostics.viewportChrome = "DGUI frame unavailable for Viewport Chrome Matrix";
        SetDguiLabCertification(state, DguiLabCertificationMatrix::ViewportChrome,
                                DguiLabCertificationState::Error, state.diagnostics.viewportChrome);
        ImGui::TextUnformatted(state.diagnostics.viewportChrome.c_str());
        ImGui::End();
        return;
    }

    const ImVec2 viewportPos = ImGui::GetCursorScreenPos();
    const ImVec2 viewportSize{ImGui::GetContentRegionAvail().x, 180.0F};
    ImGui::Dummy(viewportSize);
    const dgui::DguiRect viewportRect = ToRect(viewportPos, viewportSize);
    CaptureViewportDiagnostic(state, "Viewport surface",
                              dgui::DrawSurface(*dgui, dgui::DguiSurfaceDesc{
                                                           .rect = viewportRect,
                                                           .surface = dgui::DguiSurfaceRole::AppBg,
                                                           .stroke = dgui::DguiStrokeRole::Accent,
                                                           .radius = dgui->style.metrics.radiusSm,
                                                       }));
    CaptureViewportDiagnostic(state, "Viewport label",
                              dgui::DrawTextClipped(*dgui, viewportRect, dgui::DguiTextRole::Muted,
                                                    "Missing viewport texture diagnostic preview",
                                                    dgui::DguiTextAlign::Center));

    ImGui::TextUnformatted("Certified viewport overlay");
    const editor_widgets::DuctViewportOverlayBadgeDesc badges[]{
        editor_widgets::DuctViewportOverlayBadgeDesc{.label = "Perspective"},
        editor_widgets::DuctViewportOverlayBadgeDesc{.label = "No texture"},
    };
    const editor_widgets::DuctViewportOverlayStatDesc stats[]{
        editor_widgets::DuctViewportOverlayStatDesc{.label = "Frame", .value = "16.6 ms"},
        editor_widgets::DuctViewportOverlayStatDesc{.label = "Draws", .value = "128"},
    };
    const editor_widgets::DuctWidgetActionDesc actions[]{
        editor_widgets::DuctWidgetActionDesc{
            .actionId = editor_widgets::DuctWidgetActionId{.value = 1U},
            .label = "Orbit",
        },
        editor_widgets::DuctWidgetActionDesc{
            .actionId = editor_widgets::DuctWidgetActionId{.value = 2U},
            .label = "Fly",
        },
        editor_widgets::DuctWidgetActionDesc{
            .actionId = editor_widgets::DuctWidgetActionId{.value = 3U},
            .label = "Scale",
            .disabled = true,
        },
    };
    CaptureViewportDiagnostic(
        state, "Viewport overlay",
        editor_widgets::DuctViewportOverlay(ui, editor_widgets::DuctViewportOverlayDesc{
                                                    .badges = badges,
                                                    .stats = stats,
                                                    .actions = actions,
                                                    .width = ImGui::GetContentRegionAvail().x,
                                                }));

    const std::string missingTexture =
        "Missing viewport texture probe: viewport chrome must surface this as a visible diagnostic";
    if (state.diagnostics.viewportChrome.empty()) {
        state.diagnostics.viewportChrome = missingTexture;
    }
    ImGui::TextWrapped("%s", missingTexture.c_str());
    DrawManualNotes(state);

    if (state.diagnostics.viewportChrome == missingTexture) {
        SetDguiLabCertification(state, DguiLabCertificationMatrix::ViewportChrome,
                                DguiLabCertificationState::Warn, missingTexture);
    } else {
        SetDguiLabCertification(state, DguiLabCertificationMatrix::ViewportChrome,
                                DguiLabCertificationState::Error, state.diagnostics.viewportChrome);
    }

    ImGui::End();
}

} // namespace duct::dgui_lab
