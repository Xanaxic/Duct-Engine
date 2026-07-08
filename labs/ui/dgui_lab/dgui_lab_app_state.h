#pragma once

#include "engine/ui/dgui/dgui_frame_stats.h"
#include "engine/ui/dgui/dgui_visual_budget.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace duct::dgui_lab {

enum class DguiLabMode : std::uint8_t {
    ComponentGallery,
    AllDiagnostics,
};

enum class DguiLabCertificationState : std::uint8_t {
    Pass,
    Warn,
    Error,
};

enum class DguiLabCertificationMatrix : std::uint8_t {
    Icon,
    Button,
    Toolbar,
    PanelShell,
    ViewportChrome,
    DialogFeedback,
    DguiQuality,
    Count,
};

struct DguiLabCertificationRecord {
    const char* matrixName = nullptr;
    DguiLabCertificationState state = DguiLabCertificationState::Pass;
    std::string firstDiagnostic;
    std::array<char, 160> manualNotes{};
};

struct DguiLabWindowVisibility {
    bool dguiFoundation = true;
    bool iconGallery = true;
    bool buttonGallery = true;
    bool toolbarGallery = true;
    bool panelShellMatrix = true;
    bool viewportChromeMatrix = true;
    bool dialogFeedbackMatrix = true;
    bool dguiQualityMatrix = true;
    bool themeGallery = true;
    bool diagnostics = true;
};

struct DguiLabIconPreviewSettings {
    float sizePx = 48.0F;
    bool showUv = true;
    std::array<float, 4> tint{1.0F, 1.0F, 1.0F, 1.0F};
    std::array<float, 4> background{0.0015F, 0.0018F, 0.0021F, 1.0F};
};

struct DguiLabDiagnostics {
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
    bool showOnlyFailing = false;
};

struct DguiLabAppState {
    DguiLabAppState();
    ~DguiLabAppState();

    DguiLabWindowVisibility windows;
    DguiLabMode activeMode = DguiLabMode::ComponentGallery;
    DguiLabIconPreviewSettings iconPreview;
    DguiLabDiagnostics diagnostics;
    std::array<DguiLabCertificationRecord,
               static_cast<std::size_t>(DguiLabCertificationMatrix::Count)>
        certifications;
    dgui::DguiVisualTier dguiPreviewTier = dgui::DguiVisualTier::Refined;
    dgui::DguiFrameStats previousDguiFrameStats;
    std::array<char, 64> dguiSearch{};
    editor_widgets::DuctToolbarState toolbar;
    bool resetWindowLayout = true;
};

[[nodiscard]] auto DguiLabModeLabel(DguiLabMode mode) noexcept -> const char*;
[[nodiscard]] auto CertificationIndex(DguiLabCertificationMatrix matrix) noexcept -> std::size_t;
[[nodiscard]] auto CertificationStateLabel(DguiLabCertificationState state) noexcept -> const char*;
[[nodiscard]] auto CertificationStateIsFailing(DguiLabCertificationState state) noexcept -> bool;
void ClearDguiLabFrameDiagnostics(DguiLabAppState& state);
void ResetDguiLabCertificationRecords(DguiLabAppState& state);
void SetDguiLabCertification(DguiLabAppState& state, DguiLabCertificationMatrix matrix,
                             DguiLabCertificationState certificationState,
                             std::string firstDiagnostic = {});
void SetAllDguiLabGalleryWindowsVisible(DguiLabAppState& state, bool visible) noexcept;
void ResetDguiLabWindowLayout(DguiLabAppState& state) noexcept;
void ResetDguiLabControls(DguiLabAppState& state);

} // namespace duct::dgui_lab
