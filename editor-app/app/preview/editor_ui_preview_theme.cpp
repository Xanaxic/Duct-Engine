#include "editor_ui_preview_theme.h"

#include "engine/ui/ui_theme/ui_theme.h"

#include <cstddef>

namespace duct::editor {

namespace {

void SetColor(ui_theme::UiThemeSourceTokens& theme, ui_theme::UiColorRole role,
              std::uint8_t value) {
    theme.colors[static_cast<std::size_t>(role)] =
        ui_theme::UiSrgb8Color{.r = value, .g = value, .b = value, .a = 1.0F};
}

void SetColorRgb(ui_theme::UiThemeSourceTokens& theme, ui_theme::UiColorRole role, std::uint8_t r,
                 std::uint8_t g, std::uint8_t b) {
    theme.colors[static_cast<std::size_t>(role)] =
        ui_theme::UiSrgb8Color{.r = r, .g = g, .b = b, .a = 1.0F};
}

} // namespace

auto MakeEditorUiPreviewThemeSource() -> ui_theme::UiThemeSourceTokens {
    auto theme = ui_theme::MakePreviewGraphiteSource();

    // Preview-only graphite surface ramp. Values are intentionally spaced far
    // enough to preserve hierarchy across large, adjacent editor regions.
    SetColor(theme, ui_theme::UiColorRole::SurfaceChrome, 0x12);
    SetColor(theme, ui_theme::UiColorRole::SurfaceCanvas, 0x14);
    SetColor(theme, ui_theme::UiColorRole::SurfacePanel, 0x20);
    SetColor(theme, ui_theme::UiColorRole::SurfaceToolbar, 0x1C);
    SetColor(theme, ui_theme::UiColorRole::SurfaceRaised, 0x26);
    SetColor(theme, ui_theme::UiColorRole::SurfaceRaisedHover, 0x34);
    SetColor(theme, ui_theme::UiColorRole::SurfaceControl, 0x20);
    SetColor(theme, ui_theme::UiColorRole::SurfaceControlHover, 0x2A);
    SetColor(theme, ui_theme::UiColorRole::SurfaceInset, 0x17);
    SetColor(theme, ui_theme::UiColorRole::SurfacePreview, 0x1A);
    // Thumbnail wells sit above the card surface (0x26): content reads lighter
    // than chrome, so asset tiles stop looking like holes punched in the panel.
    SetColor(theme, ui_theme::UiColorRole::SurfaceThumbnail, 0x2E);
    SetColor(theme, ui_theme::UiColorRole::Border, 0x38);
    SetColor(theme, ui_theme::UiColorRole::BorderStrong, 0x50);
    SetColor(theme, ui_theme::UiColorRole::SurfaceActive, 0x22);
    SetColor(theme, ui_theme::UiColorRole::SurfacePopup, 0x24);
    SetColor(theme, ui_theme::UiColorRole::SurfacePopupBorder, 0x50);
    SetColor(theme, ui_theme::UiColorRole::SurfaceSearch, 0x18);
    SetColor(theme, ui_theme::UiColorRole::SurfacePathField, 0x18);
    SetColor(theme, ui_theme::UiColorRole::SurfaceMetadata, 0x18);
    SetColor(theme, ui_theme::UiColorRole::SurfaceStatusBar, 0x14);
    SetColor(theme, ui_theme::UiColorRole::Divider, 0x32);
    SetColor(theme, ui_theme::UiColorRole::TextPrimary, 0xD0);
    SetColor(theme, ui_theme::UiColorRole::TextSecondary, 0xA8);
    SetColor(theme, ui_theme::UiColorRole::TextDisabled, 0x78);

    // Selection surfaces stay neutral-cool: any dark orange fill reads as brown
    // on a graphite ramp. Orange identity comes from accent bars and borders
    // drawn on top, never from the fill itself.
    SetColorRgb(theme, ui_theme::UiColorRole::SurfaceSelected, 0x33, 0x38, 0x3F);

    return theme;
}

} // namespace duct::editor
