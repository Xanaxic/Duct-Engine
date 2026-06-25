#include "labs/ui_lab/ui_lab_app_state.h"

namespace duct::ui_lab {

auto ScreenName(UiLabScreen screen) noexcept -> const char* {
    switch (screen) {
    case UiLabScreen::ThemeGallery:
        return "Theme";
    case UiLabScreen::ButtonGallery:
        return "Buttons";
    case UiLabScreen::IconGallery:
        return "Icons";
    case UiLabScreen::ToolbarGallery:
        return "Toolbar";
    }
    return "Unknown";
}

} // namespace duct::ui_lab
