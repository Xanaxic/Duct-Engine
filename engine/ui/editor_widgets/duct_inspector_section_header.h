#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"

#include <string_view>

namespace duct::editor_widgets {

struct InspectorSectionHeaderStyle {
    dgui::Color surface = 0;
    dgui::Color surfaceHovered = 0;
    dgui::Color surfacePressed = 0;
    dgui::Color shadow = 0;
    dgui::Color border = 0;
    dgui::Color accent = 0;
    dgui::Color text = 0;
    dgui::Color textMuted = 0;
};

struct InspectorSectionHeaderDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    dgui::Rect interactionClip{};
    std::string_view label{};
    ui_theme::UiFontBinding font{};
    InspectorSectionHeaderStyle style{};
    ui_runtime::UiLayoutScale uiScale;
    bool expanded = true;
    bool interactionEnabled = true;
};

struct InspectorSectionHeaderResult {
    bool toggleRequested = false;
    bool hovered = false;
    bool active = false;
};

/// Draws the approved Inspector section relief. This relief is intentionally scoped to
/// Inspector sections and must not be reused as a general panel/header treatment.
[[nodiscard]] auto DrawInspectorSectionHeader(dgui::Canvas& canvas,
                                                  const InspectorSectionHeaderDesc& desc)
    -> Result<InspectorSectionHeaderResult>;

} // namespace duct::editor_widgets
