#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_theme/ui_theme.h"

namespace duct::editor {

struct ProjectManagerSurfaceFonts {
    ui_theme::FontBinding heading{};
    ui_theme::FontBinding ui{};
    ui_theme::FontBinding small{};
    ui_theme::FontBinding mono{};
};

[[nodiscard]] auto ResolveProjectManagerSurfaceFonts(const ui_theme::RuntimeStore& theme)
    -> Result<ProjectManagerSurfaceFonts>;
[[nodiscard]] auto ResolveProjectManagerSurfaceFonts(const dgui::Context& context)
    -> Result<ProjectManagerSurfaceFonts>;

} // namespace duct::editor
