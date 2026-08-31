#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"

#include <string_view>

namespace duct::editor_widgets {

struct DuctInspectorSectionHeaderStyle {
    dgui::DguiColor surface = 0;
    dgui::DguiColor surfaceHovered = 0;
    dgui::DguiColor surfacePressed = 0;
    dgui::DguiColor shadow = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textMuted = 0;
};

struct DuctInspectorSectionHeaderDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    dgui::DguiRect interactionClip{};
    std::string_view label{};
    ui_theme::UiFontBinding font{};
    DuctInspectorSectionHeaderStyle style{};
    ui_runtime::UiLayoutScale uiScale;
    bool expanded = true;
    bool interactionEnabled = true;
};

struct DuctInspectorSectionHeaderResult {
    bool toggleRequested = false;
    bool hovered = false;
    bool active = false;
};

/// Draws the approved Inspector section relief. This relief is intentionally scoped to
/// Inspector sections and must not be reused as a general panel/header treatment.
[[nodiscard]] auto DrawDuctInspectorSectionHeader(dgui::DguiCanvas& canvas,
                                                  const DuctInspectorSectionHeaderDesc& desc)
    -> Result<DuctInspectorSectionHeaderResult>;

} // namespace duct::editor_widgets
