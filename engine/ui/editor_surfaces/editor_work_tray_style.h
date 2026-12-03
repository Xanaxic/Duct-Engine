#pragma once

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

namespace duct::editor {

struct WorkTrayFonts {
    ui_theme::FontBinding body{};
    ui_theme::FontBinding annotation{};
    ui_theme::FontBinding mono{};
};

struct WorkTrayStyle {
    dgui::Color canvas = 0;
    dgui::Color browser = 0;
    dgui::Color panel = 0;
    dgui::Color toolbar = 0;
    dgui::Color raised = 0;
    dgui::Color raisedHover = 0;
    dgui::Color inset = 0;
    dgui::Color border = 0;
    dgui::Color borderStrong = 0;
    dgui::Color divider = 0;
    dgui::Color shadow = 0;
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textMuted = 0;
    dgui::Color accent = 0;
    dgui::Color accentHigh = 0;
    dgui::Color surfaceSelected = 0;
    dgui::Color warning = 0;
    dgui::Color error = 0;
    dgui::Color success = 0;
};

} // namespace duct::editor
