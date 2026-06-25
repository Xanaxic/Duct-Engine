#pragma once

#include "engine/ui/imgui_theme/imgui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

#include <string>

namespace duct::ui_lab {

enum class UiLabScreen {
    ThemeGallery,
    ButtonGallery,
};

struct UiLabAppState {
    UiLabScreen activeScreen = UiLabScreen::ThemeGallery;
    std::string lastIconError;
};

[[nodiscard]] auto ScreenName(UiLabScreen screen) noexcept -> const char*;

} // namespace duct::ui_lab
