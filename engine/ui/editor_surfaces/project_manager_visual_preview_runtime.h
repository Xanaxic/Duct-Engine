#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_theme/ui_theme.h"

namespace duct::editor {

struct ProjectManagerVisualPreviewFonts {
    ui_theme::UiFontBinding heading{};
    ui_theme::UiFontBinding ui{};
    ui_theme::UiFontBinding small{};
};

[[nodiscard]] auto
ResolveProjectManagerVisualPreviewFonts(ui_theme::IUiFontResolver& resolver, float dpiScale)
    -> Result<ProjectManagerVisualPreviewFonts>;

} // namespace duct::editor
