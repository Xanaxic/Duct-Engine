#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_theme/ui_theme.h"

namespace duct::editor {

struct ProjectManagerSurfaceFonts {
    ui_theme::UiFontBinding heading{};
    ui_theme::UiFontBinding ui{};
    ui_theme::UiFontBinding small{};
    ui_theme::UiFontBinding mono{};
};

[[nodiscard]] auto ResolveProjectManagerSurfaceFonts(const ui_theme::UiThemeRuntimeStore& theme)
    -> Result<ProjectManagerSurfaceFonts>;
[[nodiscard]] auto ResolveProjectManagerSurfaceFonts(const dgui::DguiContext& context)
    -> Result<ProjectManagerSurfaceFonts>;

} // namespace duct::editor
