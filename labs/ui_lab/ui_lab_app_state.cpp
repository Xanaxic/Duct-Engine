#include "labs/ui_lab/ui_lab_app_state.h"

namespace duct::ui_lab {

void SetAllUiLabGalleryWindowsVisible(UiLabAppState& state, bool visible) noexcept {
    state.windows.dguiFoundation = visible;
    state.windows.iconGallery = visible;
    state.windows.buttonGallery = visible;
    state.windows.toolbarGallery = visible;
    state.windows.themeGallery = visible;
    state.windows.diagnostics = true;
}

void ResetUiLabWindowLayout(UiLabAppState& state) noexcept {
    state.resetWindowLayout = true;
}

void ResetUiLabControls(UiLabAppState& state) {
    state.windows = UiLabWindowVisibility{};
    state.iconPreview = UiLabIconPreviewSettings{};
    state.diagnostics = UiLabDiagnostics{};
    state.dguiPreviewTier = dgui::DguiVisualTier::Refined;
    state.previousDguiFrameStats = dgui::DguiFrameStats{};
    state.dguiSearch = {};
    state.toolbar = editor_widgets::DuctToolbarState{};
    state.resetWindowLayout = true;
}

} // namespace duct::ui_lab
