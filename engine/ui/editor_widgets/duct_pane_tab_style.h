#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

namespace duct::editor_widgets {

struct DuctPaneTabStyle {
    ui_theme::UiColorRole backdropRole = ui_theme::UiColorRole::SurfaceCanvas;
    ui_theme::UiFontBinding font{};
    float horizontalPadding = 0.0F;
    float interTabGap = 0.0F;
    float iconSize = 0.0F;
    float iconLabelGap = 0.0F;
    float tabHeight = 0.0F;
    float rounding = 0.0F;
};

[[nodiscard]] auto ResolveDuctPaneTabStyle(const ui_theme::UiThemeRuntimeTokens& tokens)
    -> Result<DuctPaneTabStyle>;
[[nodiscard]] auto ResolveDuctPaneTabStyle(const dgui::DguiContext& context)
    -> Result<DuctPaneTabStyle>;

} // namespace duct::editor_widgets
