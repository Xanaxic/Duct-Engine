#pragma once

#include "engine/ui/dgui/dgui_frame_stats.h"
#include "engine/ui/dgui/dgui_visual_budget.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "labs/ui_lab/surfaces/project_manager_showcase_fixture.h"
#include "labs/ui_lab/windows/widget_inspector_state.h"
#include "labs/ui_lab/workspace/ui_lab_workspace_state.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace duct::ui_lab {

class EditorShellLabHost;

enum class UiLabMode : std::uint8_t {
    ComponentGallery,
    ProductSurfaces,
    ProjectShowcase,
    EditorShellHarness,
    ChromeVisualMatrix,
    AllDiagnostics,
};

enum class UiLabCertificationState : std::uint8_t {
    Pass,
    Warn,
    Error,
};

enum class UiLabCertificationMatrix : std::uint8_t {
    Icon,
    Button,
    Toolbar,
    PanelShell,
    ViewportChrome,
    DialogFeedback,
    DguiQuality,
    Count,
};

struct UiLabCertificationRecord {
    const char* matrixName = nullptr;
    UiLabCertificationState state = UiLabCertificationState::Pass;
    std::string firstDiagnostic;
    std::array<char, 160> manualNotes{};
};

struct UiLabWindowVisibility {
    bool projectManagerPage = true;
    bool editorWorkspacePage = true;
    bool windowChromePage = true;
    bool dguiFoundation = true;
    bool iconGallery = true;
    bool buttonGallery = true;
    bool toolbarGallery = true;
    bool panelShellMatrix = true;
    bool viewportChromeMatrix = true;
    bool dialogFeedbackMatrix = true;
    bool dguiQualityMatrix = true;
    bool themeGallery = true;
    bool widgetInspector = true;
    bool diagnostics = true;
};

struct UiLabIconPreviewSettings {
    float sizePx = 48.0F;
    bool showUv = true;
    std::array<float, 4> tint{1.0F, 1.0F, 1.0F, 1.0F};
    std::array<float, 4> background{0.0015F, 0.0018F, 0.0021F, 1.0F};
};

struct UiLabDiagnostics {
    std::string runtime;
    std::string dgui;
    std::string dguiFrameStats;
    std::string icon;
    std::string button;
    std::string toolbar;
    std::string panelShell;
    std::string viewportChrome;
    std::string dialogFeedback;
    std::string dguiQuality;
    std::string theme;
    std::string workspace;
    bool showOnlyFailing = false;
};

struct UiLabAppState {
    UiLabAppState();
    ~UiLabAppState();

    UiLabWindowVisibility windows;
    UiLabMode activeMode = UiLabMode::ComponentGallery;
    UiLabWorkspaceState workspace;
    UiLabIconPreviewSettings iconPreview;
    UiLabDiagnostics diagnostics;
    std::array<UiLabCertificationRecord, static_cast<std::size_t>(UiLabCertificationMatrix::Count)>
        certifications;
    dgui::DguiVisualTier dguiPreviewTier = dgui::DguiVisualTier::Refined;
    dgui::DguiFrameStats previousDguiFrameStats;
    std::array<char, 64> dguiSearch{};
    editor_widgets::DuctToolbarState toolbar;
    ProjectManagerShowcaseState showcase;
    UiLabWidgetInspectorState inspector;
    bool resetWindowLayout = true;
    std::unique_ptr<EditorShellLabHost> editorShellHost;
};

[[nodiscard]] auto UiLabModeLabel(UiLabMode mode) noexcept -> const char*;
[[nodiscard]] auto CertificationIndex(UiLabCertificationMatrix matrix) noexcept -> std::size_t;
[[nodiscard]] auto CertificationStateLabel(UiLabCertificationState state) noexcept -> const char*;
[[nodiscard]] auto CertificationStateIsFailing(UiLabCertificationState state) noexcept -> bool;
void ClearUiLabFrameDiagnostics(UiLabAppState& state);
void ResetUiLabCertificationRecords(UiLabAppState& state);
void SetUiLabCertification(UiLabAppState& state, UiLabCertificationMatrix matrix,
                           UiLabCertificationState certificationState,
                           std::string firstDiagnostic = {});
void SetAllUiLabGalleryWindowsVisible(UiLabAppState& state, bool visible) noexcept;
void ResetUiLabWindowLayout(UiLabAppState& state) noexcept;
void ResetUiLabControls(UiLabAppState& state);

} // namespace duct::ui_lab
