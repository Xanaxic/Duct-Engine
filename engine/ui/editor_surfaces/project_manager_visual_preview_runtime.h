#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_theme/ui_theme.h"

namespace duct::editor {

struct ProjectManagerVisualPreviewFonts {
    ui_theme::UiFontBinding heading{};
    ui_theme::UiFontBinding ui{};
    ui_theme::UiFontBinding small{};
    ui_theme::UiFontBinding mono{};
};

[[nodiscard]] auto
ResolveProjectManagerVisualPreviewFonts(const ui_theme::UiThemeRuntimeStore& theme)
    -> Result<ProjectManagerVisualPreviewFonts>;

} // namespace duct::editor
