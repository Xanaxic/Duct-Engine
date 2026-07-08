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
#include "labs/ui_lab/windows/widget_inspector_window.h"
#include "labs/ui_lab/surfaces/project_manager_showcase_fixture.h"
#include "labs/ui_lab/workspace/ui_lab_workspace.h"

#include <string>

namespace duct::ui_lab {

namespace {

void RecordWorkspaceError(UiLabAppState& state, const char* surfaceName,
                          const Result<void>& result) {
    if (result.IsErr()) {
        state.diagnostics.workspace =
            std::string(surfaceName) + ": " + std::string(result.GetMessage());
    }
}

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

void DrawProductSurfaces(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                         const dgui::DguiContext* dgui) {
    auto manager = DrawUiLabProjectManagerPage(state, ui, dgui);
    RecordWorkspaceError(state, "Project Manager page", manager);
}

void DrawProjectShowcase(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                         const dgui::DguiContext* dgui) {
    auto showcase = DrawUiLabProjectManagerShowcasePage(state, ui, dgui);
    RecordWorkspaceError(state, "Project Manager showcase", showcase);
    // The inspector drives this showcase's widgets; co-draw it with the page.
    DrawWidgetInspectorWindow(state);
}

void DrawEditorShellHarness(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                            const dgui::DguiContext* dgui) {
    auto editor = DrawUiLabEditorWorkspacePage(state, ui, dgui);
    RecordWorkspaceError(state, "Editor Workspace page", editor);
}

void DrawChromeVisualMatrix(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                            const dgui::DguiContext* dgui) {
    auto chrome = DrawUiLabWindowChromePage(state, ui, dgui);
    RecordWorkspaceError(state, "Window Chrome page", chrome);
    DrawViewportChromeMatrixWindow(state, ui, dgui);
}

} // namespace

auto UiLabRouter::Draw(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                       const dgui::DguiContext* dgui) -> Result<void> {
    const bool layoutResetWasPending = state.resetWindowLayout;

    DrawUiLabControlWindow(state);
    state.workspace.diagnostic.clear();
    ResetUiLabCertificationRecords(state);

    switch (state.activeMode) {
    case UiLabMode::ComponentGallery:
        DrawComponentGallery(state, ui, dgui);
        break;
    case UiLabMode::ProductSurfaces:
        DrawProductSurfaces(state, ui, dgui);
        break;
    case UiLabMode::ProjectShowcase:
        DrawProjectShowcase(state, ui, dgui);
        break;
    case UiLabMode::EditorShellHarness:
        DrawEditorShellHarness(state, ui, dgui);
        break;
    case UiLabMode::ChromeVisualMatrix:
        DrawChromeVisualMatrix(state, ui, dgui);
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
