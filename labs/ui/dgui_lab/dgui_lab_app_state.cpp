#include "labs/ui/dgui_lab/dgui_lab_app_state.h"

#include <array>
#include <cstddef>
#include <utility>

namespace duct::dgui_lab {

namespace {

constexpr std::array<const char*, static_cast<std::size_t>(DguiLabCertificationMatrix::Count)>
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

DguiLabAppState::DguiLabAppState() {
    ResetDguiLabCertificationRecords(*this);
}

DguiLabAppState::~DguiLabAppState() = default;

auto DguiLabModeLabel(DguiLabMode mode) noexcept -> const char* {
    switch (mode) {
    case DguiLabMode::ComponentGallery:
        return "Component Gallery";
    case DguiLabMode::AllDiagnostics:
        return "Diagnostics";
    }
    return "Component Gallery";
}

auto CertificationIndex(DguiLabCertificationMatrix matrix) noexcept -> std::size_t {
    return static_cast<std::size_t>(matrix);
}

auto CertificationStateLabel(DguiLabCertificationState state) noexcept -> const char* {
    switch (state) {
    case DguiLabCertificationState::Pass:
        return "PASS";
    case DguiLabCertificationState::Warn:
        return "WARN";
    case DguiLabCertificationState::Error:
        return "ERROR";
    }
    return "ERROR";
}

auto CertificationStateIsFailing(DguiLabCertificationState state) noexcept -> bool {
    return state == DguiLabCertificationState::Warn || state == DguiLabCertificationState::Error;
}

void ClearDguiLabFrameDiagnostics(DguiLabAppState& state) {
    const bool showOnlyFailing = state.diagnostics.showOnlyFailing;
    std::string dguiFrameStats = std::move(state.diagnostics.dguiFrameStats);
    state.diagnostics = DguiLabDiagnostics{};
    state.diagnostics.showOnlyFailing = showOnlyFailing;
    state.diagnostics.dguiFrameStats = std::move(dguiFrameStats);
}

void ResetDguiLabCertificationRecords(DguiLabAppState& state) {
    for (std::size_t i = 0; i < state.certifications.size(); ++i) {
        state.certifications[i].matrixName = kCertificationMatrixNames[i];
        state.certifications[i].state = DguiLabCertificationState::Warn;
        state.certifications[i].firstDiagnostic = "Matrix not drawn this frame";
    }
}

void SetDguiLabCertification(DguiLabAppState& state, DguiLabCertificationMatrix matrix,
                             DguiLabCertificationState certificationState,
                             std::string firstDiagnostic) {
    const std::size_t index = CertificationIndex(matrix);
    if (index >= state.certifications.size()) {
        return;
    }

    DguiLabCertificationRecord& record = state.certifications[index];
    record.matrixName = kCertificationMatrixNames[index];
    record.state = certificationState;
    record.firstDiagnostic = std::move(firstDiagnostic);
}

void SetAllDguiLabGalleryWindowsVisible(DguiLabAppState& state, bool visible) noexcept {
    state.windows.dguiFoundation = visible;
    state.windows.iconGallery = visible;
    state.windows.buttonGallery = visible;
    state.windows.toolbarGallery = visible;
    state.windows.panelShellMatrix = visible;
    state.windows.viewportChromeMatrix = visible;
    state.windows.dialogFeedbackMatrix = visible;
    state.windows.dguiQualityMatrix = visible;
    state.windows.themeGallery = visible;
    state.windows.diagnostics = true;
}

void ResetDguiLabWindowLayout(DguiLabAppState& state) noexcept {
    state.resetWindowLayout = true;
}

void ResetDguiLabControls(DguiLabAppState& state) {
    state.windows = DguiLabWindowVisibility{};
    state.activeMode = DguiLabMode::ComponentGallery;
    state.iconPreview = DguiLabIconPreviewSettings{};
    state.diagnostics = DguiLabDiagnostics{};
    ResetDguiLabCertificationRecords(state);
    for (DguiLabCertificationRecord& record : state.certifications) {
        record.manualNotes = {};
    }
    state.dguiPreviewTier = dgui::DguiVisualTier::Refined;
    state.previousDguiFrameStats = dgui::DguiFrameStats{};
    state.dguiSearch = {};
    state.toolbar = editor_widgets::DuctToolbarState{};
    state.resetWindowLayout = true;
}

} // namespace duct::dgui_lab
