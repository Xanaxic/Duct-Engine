#pragma once

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

namespace duct::editor {

struct EditorWorkTrayFonts {
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorWorkTrayStyle {
    dgui::DguiColor canvas = 0;
    dgui::DguiColor browser = 0;
    dgui::DguiColor panel = 0;
    dgui::DguiColor toolbar = 0;
    dgui::DguiColor raised = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor divider = 0;
    dgui::DguiColor shadow = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHigh = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor warning = 0;
    dgui::DguiColor error = 0;
    dgui::DguiColor success = 0;
};

} // namespace duct::editor
