#include "labs/ui_lab/runtime/ui_lab_router.h"

#include "labs/ui_lab/windows/button_gallery_window.h"
#include "labs/ui_lab/windows/dgui_foundation_window.h"
#include "labs/ui_lab/windows/dgui_quality_matrix_window.h"
#include "labs/ui_lab/windows/diagnostics_window.h"
#include "labs/ui_lab/windows/dialog_feedback_matrix_window.h"
#include "labs/ui_lab/windows/icon_gallery_window.h"
#include "labs/ui_lab/windows/panel_shell_matrix_window.h"
#include "labs/ui_lab/windows/theme_gallery_window.h"
#include "labs/ui_lab/windows/toolbar_gallery_window.h"
#include "labs/ui_lab/windows/ui_lab_control_window.h"
#include "labs/ui_lab/windows/viewport_chrome_matrix_window.h"

namespace duct::ui_lab {

namespace {

void DrawComponentGallery(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                          const dgui::DguiContext* dgui) {
    DrawDguiFoundationWindow(state, dgui);
    DrawIconGalleryWindow(state, ui);
    DrawButtonGalleryWindow(state, ui, dgui);
    DrawToolbarGalleryWindow(state, ui);
    DrawPanelShellMatrixWindow(state, ui, dgui);
    DrawDialogFeedbackMatrixWindow(state, dgui);
    DrawDguiQualityMatrixWindow(state, dgui);
    DrawThemeGalleryWindow(state, ui);
}

} // namespace

auto UiLabRouter::Draw(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                       const dgui::DguiContext* dgui) -> Result<void> {
    const bool layoutResetWasPending = state.resetWindowLayout;

    DrawUiLabControlWindow(state);
    ResetUiLabCertificationRecords(state);

    switch (state.activeMode) {
    case UiLabMode::ComponentGallery:
        DrawComponentGallery(state, ui, dgui);
        break;
    case UiLabMode::AllDiagnostics:
        break;
    }

    if (state.activeMode == UiLabMode::AllDiagnostics || state.windows.diagnostics) {
        DrawDiagnosticsWindow(state, ui);
    }
    if (layoutResetWasPending) {
        state.resetWindowLayout = false;
    }

    return Result<void>::Ok();
}

} // namespace duct::ui_lab
