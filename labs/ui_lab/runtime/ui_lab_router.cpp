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
#include "labs/ui_lab/workspace/ui_lab_workspace.h"

#include <string>

namespace duct::ui_lab {

auto UiLabRouter::Draw(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                       const dgui::DguiContext* dgui) -> Result<void> {
    const bool layoutResetWasPending = state.resetWindowLayout;

    DrawUiLabControlWindow(state);
    state.workspace.diagnostic.clear();
    if (auto manager = DrawUiLabProjectManagerPage(state, ui, dgui); manager.IsErr()) {
        state.diagnostics.workspace = "Project Manager page: " + std::string(manager.GetMessage());
    }
    if (auto editor = DrawUiLabEditorWorkspacePage(state, ui, dgui); editor.IsErr()) {
        state.diagnostics.workspace = "Editor Workspace page: " + std::string(editor.GetMessage());
    }
    if (auto chrome = DrawUiLabWindowChromePage(state, ui, dgui); chrome.IsErr()) {
        state.diagnostics.workspace = "Window Chrome page: " + std::string(chrome.GetMessage());
    }
    ResetUiLabCertificationRecords(state);
    DrawDguiFoundationWindow(state, dgui);
    DrawIconGalleryWindow(state, ui);
    DrawButtonGalleryWindow(state, ui, dgui);
    DrawToolbarGalleryWindow(state, ui);
    DrawPanelShellMatrixWindow(state, ui, dgui);
    DrawViewportChromeMatrixWindow(state, ui, dgui);
    DrawDialogFeedbackMatrixWindow(state, dgui);
    DrawDguiQualityMatrixWindow(state, dgui);
    DrawThemeGalleryWindow(state, ui);
    DrawDiagnosticsWindow(state, ui);
    if (layoutResetWasPending) {
        state.resetWindowLayout = false;
    }

    return Result<void>::Ok();
}

} // namespace duct::ui_lab
