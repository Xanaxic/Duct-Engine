#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <string_view>

struct ImFont;

namespace duct::dgui::detail {

[[nodiscard]] auto ResolveNativeFont(ui_theme::UiFontHandle handle, std::string_view owner)
    -> Result<ImFont*>;

} // namespace duct::dgui::detail
