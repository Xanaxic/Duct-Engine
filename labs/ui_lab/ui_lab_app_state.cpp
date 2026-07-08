#include "labs/ui_lab/ui_lab_app_state.h"

#include "labs/ui_lab/surfaces/editor_shell_lab_host.h"
#include "labs/ui_lab/windows/widget_inspector_persist.h"

#include <array>
#include <cstddef>
#include <utility>

namespace duct::ui_lab {

namespace {

constexpr std::array<const char*, static_cast<std::size_t>(UiLabCertificationMatrix::Count)>
    kCertificationMatrixNames{{
        "Icon Matrix",
        "Button Matrix",
        "Toolbar Matrix",
        "Panel Shell Matrix",
        "Viewport Chrome Matrix",
        "Dialog and Feedback Matrix",
        "DGUI Quality Matrix",
    }};

} // namespace

UiLabAppState::UiLabAppState() {
    ResetUiLabCertificationRecords(*this);
}

UiLabAppState::~UiLabAppState() = default;

auto UiLabModeLabel(UiLabMode mode) noexcept -> const char* {
    switch (mode) {
    case UiLabMode::ComponentGallery:
        return "Component Gallery";
    case UiLabMode::ProductSurfaces:
        return "Product Surfaces";
    case UiLabMode::ProjectShowcase:
        return "Project Showcase";
    case UiLabMode::EditorShellHarness:
        return "Editor Shell";
    case UiLabMode::ChromeVisualMatrix:
        return "Chrome Matrix";
    case UiLabMode::AllDiagnostics:
        return "Diagnostics";
    }
    return "Component Gallery";
}

auto CertificationIndex(UiLabCertificationMatrix matrix) noexcept -> std::size_t {
    return static_cast<std::size_t>(matrix);
}

auto CertificationStateLabel(UiLabCertificationState state) noexcept -> const char* {
    switch (state) {
    case UiLabCertificationState::Pass:
        return "PASS";
    case UiLabCertificationState::Warn:
        return "WARN";
    case UiLabCertificationState::Error:
        return "ERROR";
    }
    return "ERROR";
}

auto CertificationStateIsFailing(UiLabCertificationState state) noexcept -> bool {
    return state == UiLabCertificationState::Warn || state == UiLabCertificationState::Error;
}

void ClearUiLabFrameDiagnostics(UiLabAppState& state) {
    const bool showOnlyFailing = state.diagnostics.showOnlyFailing;
    std::string dguiFrameStats = std::move(state.diagnostics.dguiFrameStats);
    state.diagnostics = UiLabDiagnostics{};
    state.diagnostics.showOnlyFailing = showOnlyFailing;
    state.diagnostics.dguiFrameStats = std::move(dguiFrameStats);
}

void ResetUiLabCertificationRecords(UiLabAppState& state) {
    for (std::size_t i = 0; i < state.certifications.size(); ++i) {
        state.certifications[i].matrixName = kCertificationMatrixNames[i];
        state.certifications[i].state = UiLabCertificationState::Warn;
        state.certifications[i].firstDiagnostic = "Matrix not drawn this frame";
    }
}

void SetUiLabCertification(UiLabAppState& state, UiLabCertificationMatrix matrix,
                           UiLabCertificationState certificationState,
                           std::string firstDiagnostic) {
    const std::size_t index = CertificationIndex(matrix);
    if (index >= state.certifications.size()) {
        return;
    }

    UiLabCertificationRecord& record = state.certifications[index];
    record.matrixName = kCertificationMatrixNames[index];
    record.state = certificationState;
    record.firstDiagnostic = std::move(firstDiagnostic);
}

void SetAllUiLabGalleryWindowsVisible(UiLabAppState& state, bool visible) noexcept {
    state.windows.projectManagerPage = true;
    state.windows.editorWorkspacePage = true;
    state.windows.windowChromePage = true;
    state.windows.dguiFoundation = visible;
    state.windows.iconGallery = visible;
    state.windows.buttonGallery = visible;
    state.windows.toolbarGallery = visible;
    state.windows.panelShellMatrix = visible;
    state.windows.viewportChromeMatrix = visible;
    state.windows.dialogFeedbackMatrix = visible;
    state.windows.dguiQualityMatrix = visible;
    state.windows.themeGallery = visible;
    state.windows.widgetInspector = visible;
    state.windows.diagnostics = true;
}

void ResetUiLabWindowLayout(UiLabAppState& state) noexcept {
    state.resetWindowLayout = true;
}

void ResetUiLabControls(UiLabAppState& state) {
    state.windows = UiLabWindowVisibility{};
    state.activeMode = UiLabMode::ComponentGallery;
    state.iconPreview = UiLabIconPreviewSettings{};
    state.diagnostics = UiLabDiagnostics{};
    ResetUiLabCertificationRecords(state);
    for (UiLabCertificationRecord& record : state.certifications) {
        record.manualNotes = {};
    }
    state.dguiPreviewTier = dgui::DguiVisualTier::Refined;
    state.previousDguiFrameStats = dgui::DguiFrameStats{};
    state.dguiSearch = {};
    state.toolbar = editor_widgets::DuctToolbarState{};
    ResetUiLabWorkspaceState(state.workspace);
    // Reseed the widget-inspector draft back to the compiled theme/geometry
    // defaults. Keep `initialized` so the render path does not reload from disk.
    const bool wasInitialized = state.inspector.initialized;
    (void)SeedWidgetInspectorDraft(state.inspector);
    state.inspector.livePreview = true;
    state.inspector.exportValid = false;
    state.inspector.initialized = wasInitialized;
    state.resetWindowLayout = true;
}

} // namespace duct::ui_lab
