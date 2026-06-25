#pragma once

#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

#include <string>

namespace duct::ui_lab {

enum class UiLabScreen {
    ThemeGallery,
    ButtonGallery,
    IconGallery,
    ToolbarGallery,
};

struct UiLabAppState {
    UiLabScreen activeScreen = UiLabScreen::ThemeGallery;
    editor_widgets::DuctToolbarState toolbar;
    std::string lastIconError;
    std::string lastToolbarError;
};

[[nodiscard]] auto ScreenName(UiLabScreen screen) noexcept -> const char*;

} // namespace duct::ui_lab
