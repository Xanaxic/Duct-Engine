#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_theme/ui_theme.h"

namespace duct::editor::project_manager {

struct SurfaceFonts {
    ui_theme::FontBinding heading{};
    ui_theme::FontBinding ui{};
    ui_theme::FontBinding small{};
    ui_theme::FontBinding mono{};
};

[[nodiscard]] auto ResolveSurfaceFonts(const ui_theme::RuntimeStore& theme) -> Result<SurfaceFonts>;
[[nodiscard]] auto ResolveSurfaceFonts(const dgui::Context& context) -> Result<SurfaceFonts>;

} // namespace duct::editor::project_manager
