#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

namespace duct::editor_widgets {

struct PaneTabStyle {
    ui_theme::ColorRole backdropRole = ui_theme::ColorRole::SurfaceCanvas;
    ui_theme::FontBinding font{};
    float horizontalPadding = 0.0F;
    float interTabGap = 0.0F;
    float iconSize = 0.0F;
    float iconLabelGap = 0.0F;
    float tabHeight = 0.0F;
    float rounding = 0.0F;
};

[[nodiscard]] auto ResolvePaneTabStyle(const ui_theme::RuntimeTokens& tokens)
    -> Result<PaneTabStyle>;
[[nodiscard]] auto ResolvePaneTabStyle(const dgui::Context& context)
    -> Result<PaneTabStyle>;

} // namespace duct::editor_widgets
