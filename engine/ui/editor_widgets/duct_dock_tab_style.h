#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstddef>

namespace duct::editor_widgets {

struct DuctDockTabStyle {
    ui_theme::UiColorRole backdropRole = ui_theme::UiColorRole::SurfaceCanvas;
    ui_theme::UiColorRole inactiveRole = ui_theme::UiColorRole::TabInactive;
    ui_theme::UiColorRole hoveredRole = ui_theme::UiColorRole::SurfaceRaisedHover;
    ui_theme::UiColorRole selectedRole = ui_theme::UiColorRole::SurfaceSelected;
    ui_theme::UiColorRole separatorRole = ui_theme::UiColorRole::SurfaceCanvas;
    ui_theme::UiColorRole primaryTextRole = ui_theme::UiColorRole::TextPrimary;
    ui_theme::UiColorRole secondaryTextRole = ui_theme::UiColorRole::TextSecondary;
    ui_theme::UiColorRole iconTintRole = ui_theme::UiColorRole::TextSecondary;
    ui_theme::UiFontBinding font{};
    float iconSize = 0.0F;
    float horizontalPadding = 0.0F;
    float tabHeight = 0.0F;
    float rounding = 0.0F;
    float selectedRailThickness = 0.0F;
};

struct DuctDockTabStripDesc {
    dgui::DguiRect stripRect{};
    std::size_t tabCount = 0;
};

struct DuctDockTabStripLayout {
    dgui::DguiRect stripRect{};
    dgui::DguiRect dragTargetRect{};
    bool singleTab = false;
};

[[nodiscard]] auto ResolveDuctDockTabStyle(const ui_theme::UiThemeRuntimeTokens& tokens)
    -> Result<DuctDockTabStyle>;
[[nodiscard]] auto BuildDuctDockTabStripLayout(const DuctDockTabStripDesc& desc)
    -> Result<DuctDockTabStripLayout>;

} // namespace duct::editor_widgets
