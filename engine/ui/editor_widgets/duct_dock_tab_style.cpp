#include "engine/ui/editor_widgets/duct_dock_tab_style.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto IsFiniteRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.max.x > rect.min.x && rect.max.y > rect.min.y;
}

} // namespace

auto ResolveDuctDockTabStyle(const ui_theme::UiThemeRuntimeTokens& tokens)
    -> Result<DuctDockTabStyle> {
    const auto font = tokens.fonts[static_cast<std::size_t>(ui_theme::UiFontRole::Ui)];
    const float padding =
        tokens.metrics[static_cast<std::size_t>(ui_theme::UiMetricRole::DockTabPadding)];
    const float controlHeight =
        tokens.metrics[static_cast<std::size_t>(ui_theme::UiMetricRole::ControlHeight)];
    const float rounding =
        tokens.metrics[static_cast<std::size_t>(ui_theme::UiMetricRole::BorderRadius)];
    if (!font.handle.IsValid() || !std::isfinite(font.sizePx) || font.sizePx <= 0.0F ||
        !std::isfinite(padding) || padding < 0.0F || !std::isfinite(controlHeight) ||
        controlHeight <= 0.0F || !std::isfinite(rounding) || rounding < 0.0F) {
        return Result<DuctDockTabStyle>::Err(
            ErrorCode::InvalidData, "Duct dock tab style requires resolved theme metrics and font",
            ErrorSubsystem::Editor);
    }

    return Result<DuctDockTabStyle>::Ok(DuctDockTabStyle{
        .font = font,
        .iconSize = font.sizePx,
        .horizontalPadding = padding,
        .tabHeight = std::max(controlHeight, font.sizePx + padding * 2.0F),
        .rounding = rounding,
        .selectedRailThickness = 0.0F,
    });
}

auto BuildDuctDockTabStripLayout(const DuctDockTabStripDesc& desc)
    -> Result<DuctDockTabStripLayout> {
    if (!IsFiniteRect(desc.stripRect) || desc.tabCount == 0) {
        return Result<DuctDockTabStripLayout>::Err(
            ErrorCode::InvalidData, "Duct dock tab strip requires geometry and at least one tab",
            ErrorSubsystem::Editor);
    }
    return Result<DuctDockTabStripLayout>::Ok(DuctDockTabStripLayout{
        .stripRect = desc.stripRect,
        .dragTargetRect = desc.stripRect,
        .singleTab = desc.tabCount == 1,
    });
}

} // namespace duct::editor_widgets
