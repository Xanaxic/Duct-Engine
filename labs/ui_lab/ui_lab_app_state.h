#pragma once

#include "engine/ui/dgui/dgui_frame_stats.h"
#include "engine/ui/dgui/dgui_visual_budget.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"

#include <array>
#include <string>

namespace duct::ui_lab {

struct UiLabWindowVisibility {
    bool dguiFoundation = true;
    bool iconGallery = true;
    bool buttonGallery = true;
    bool toolbarGallery = true;
    bool themeGallery = true;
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
    std::string theme;
};

struct UiLabAppState {
    UiLabWindowVisibility windows;
    UiLabIconPreviewSettings iconPreview;
    UiLabDiagnostics diagnostics;
    dgui::DguiVisualTier dguiPreviewTier = dgui::DguiVisualTier::Refined;
    dgui::DguiFrameStats previousDguiFrameStats;
    std::array<char, 64> dguiSearch{};
    editor_widgets::DuctToolbarState toolbar;
    bool resetWindowLayout = true;
};

void SetAllUiLabGalleryWindowsVisible(UiLabAppState& state, bool visible) noexcept;
void ResetUiLabWindowLayout(UiLabAppState& state) noexcept;
void ResetUiLabControls(UiLabAppState& state);

} // namespace duct::ui_lab
