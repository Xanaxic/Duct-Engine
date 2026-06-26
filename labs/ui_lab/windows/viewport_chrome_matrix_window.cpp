#include "labs/ui_lab/windows/viewport_chrome_matrix_window.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_widgets.h"

#include <imgui.h>

#include <string>

namespace duct::ui_lab {

namespace {

void ApplyWindowPlacement(const UiLabAppState& state) {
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
void CaptureViewportDiagnostic(UiLabAppState& state, const char* label, const Result<T>& result) {
    if (result.IsOk()) {
        return;
    }

    const std::string message = std::string(label) + ": " + std::string(result.GetMessage());
    if (state.diagnostics.viewportChrome.empty()) {
        state.diagnostics.viewportChrome = message;
    }
    ImGui::TextUnformatted(message.c_str());
}

void DrawManualNotes(UiLabAppState& state) {
    UiLabCertificationRecord& record =
        state.certifications[CertificationIndex(UiLabCertificationMatrix::ViewportChrome)];
    ImGui::InputTextMultiline("Inspection notes", record.manualNotes.data(),
                              record.manualNotes.size(), ImVec2{-1.0F, 48.0F});
}

} // namespace

void DrawViewportChromeMatrixWindow(UiLabAppState& state, const dgui::DguiContext* dgui) {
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
        SetUiLabCertification(state, UiLabCertificationMatrix::ViewportChrome,
                              UiLabCertificationState::Error, state.diagnostics.viewportChrome);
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

    ImGui::TextUnformatted("Overlay badges");
    CaptureViewportDiagnostic(state, "Live badge",
                              dgui::StatusBadge(*dgui, dgui::DguiStatusBadgeDesc{
                                                           .label = "Perspective",
                                                           .kind = dgui::DguiStatusKind::Neutral,
                                                       }));
    ImGui::SameLine();
    CaptureViewportDiagnostic(state, "Render warning",
                              dgui::StatusBadge(*dgui, dgui::DguiStatusBadgeDesc{
                                                           .label = "No texture",
                                                           .kind = dgui::DguiStatusKind::Warning,
                                                       }));

    ImGui::Spacing();
    ImGui::TextUnformatted("Camera mode controls");
    CaptureViewportDiagnostic(state, "Orbit",
                              dgui::Button(*dgui, dgui::DguiButtonDesc{
                                                      .label = "Orbit",
                                                      .variant = dgui::DguiButtonVariant::Primary,
                                                      .selected = true,
                                                  }));
    ImGui::SameLine();
    CaptureViewportDiagnostic(state, "Fly",
                              dgui::Button(*dgui, dgui::DguiButtonDesc{
                                                      .label = "Fly",
                                                      .variant = dgui::DguiButtonVariant::Ghost,
                                                  }));
    ImGui::SameLine();
    CaptureViewportDiagnostic(state, "Pan",
                              dgui::Button(*dgui, dgui::DguiButtonDesc{
                                                      .label = "Pan",
                                                      .variant = dgui::DguiButtonVariant::Secondary,
                                                  }));

    ImGui::Spacing();
    CaptureViewportDiagnostic(state, "Stats block",
                              dgui::DenseRow(*dgui, dgui::DguiDenseRowDesc{
                                                        .label = "Frame stats",
                                                        .detail = "draws 128 | tris 94k | 16.6 ms",
                                                        .status = "visible",
                                                        .width = ImGui::GetContentRegionAvail().x,
                                                    }));
    ImGui::TextUnformatted("Gizmo chrome");
    CaptureViewportDiagnostic(state, "Translate gizmo",
                              dgui::Button(*dgui, dgui::DguiButtonDesc{
                                                      .label = "Move",
                                                      .variant = dgui::DguiButtonVariant::Secondary,
                                                      .selected = true,
                                                  }));
    ImGui::SameLine();
    CaptureViewportDiagnostic(state, "Rotate gizmo",
                              dgui::Button(*dgui, dgui::DguiButtonDesc{
                                                      .label = "Rotate",
                                                      .variant = dgui::DguiButtonVariant::Secondary,
                                                  }));
    ImGui::SameLine();
    CaptureViewportDiagnostic(state, "Scale gizmo",
                              dgui::Button(*dgui, dgui::DguiButtonDesc{
                                                      .label = "Scale",
                                                      .variant = dgui::DguiButtonVariant::Secondary,
                                                      .disabled = true,
                                                  }));

    const std::string missingTexture =
        "Missing viewport texture probe: viewport chrome must surface this as a visible diagnostic";
    if (state.diagnostics.viewportChrome.empty()) {
        state.diagnostics.viewportChrome = missingTexture;
    }
    ImGui::TextWrapped("%s", missingTexture.c_str());
    DrawManualNotes(state);

    if (state.diagnostics.viewportChrome == missingTexture) {
        SetUiLabCertification(state, UiLabCertificationMatrix::ViewportChrome,
                              UiLabCertificationState::Warn, missingTexture);
    } else {
        SetUiLabCertification(state, UiLabCertificationMatrix::ViewportChrome,
                              UiLabCertificationState::Error, state.diagnostics.viewportChrome);
    }

    ImGui::End();
}

} // namespace duct::ui_lab
