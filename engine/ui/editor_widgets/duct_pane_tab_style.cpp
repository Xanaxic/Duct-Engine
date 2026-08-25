#include "engine/ui/editor_widgets/duct_pane_tab_style.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace duct::editor_widgets {

auto ResolveDuctPaneTabStyle(const ui_theme::UiThemeRuntimeTokens& tokens)
    -> Result<DuctPaneTabStyle> {
    const auto font = tokens.fonts[static_cast<std::size_t>(ui_theme::UiFontRole::Body)];
    const float padding =
        tokens.metrics[static_cast<std::size_t>(ui_theme::UiMetricRole::DockTabPadding)];
    const float rounding =
        tokens.metrics[static_cast<std::size_t>(ui_theme::UiMetricRole::BorderRadius)];
    if (!font.handle.IsValid() || !std::isfinite(font.sizePx) || font.sizePx <= 0.0F ||
        !std::isfinite(padding) || padding < 0.0F || !std::isfinite(rounding) || rounding < 0.0F) {
        return Result<DuctPaneTabStyle>::Err(
            ErrorCode::InvalidData, "Duct dock tab style requires resolved theme metrics and font",
            ErrorSubsystem::Editor);
    }

    const float compactSpacing = padding * 0.5F;
    const float verticalPadding = std::max(2.0F, compactSpacing);
    return Result<DuctPaneTabStyle>::Ok(DuctPaneTabStyle{
        .font = font,
        .horizontalPadding = padding,
        .interTabGap = compactSpacing,
        .iconSize = font.sizePx,
        .iconLabelGap = compactSpacing,
        .tabHeight = font.sizePx + verticalPadding * 2.0F,
        .rounding = rounding,
    });
}

auto ResolveDuctPaneTabStyle(const dgui::DguiContext& context) -> Result<DuctPaneTabStyle> {
    DUCT_TRY_ASSIGN(auto font, context.ResolveFont(ui_theme::UiFontRole::Body));
    DUCT_TRY_ASSIGN(auto padding, context.ResolveMetric(ui_theme::UiMetricRole::DockTabPadding));
    DUCT_TRY_ASSIGN(auto rounding, context.ResolveMetric(ui_theme::UiMetricRole::BorderRadius));
    if (!font.handle.IsValid() || !std::isfinite(font.sizePx) || font.sizePx <= 0.0F ||
        !std::isfinite(padding) || padding < 0.0F || !std::isfinite(rounding) || rounding < 0.0F) {
        return Result<DuctPaneTabStyle>::Err(
            ErrorCode::InvalidData, "Duct dock tab style requires resolved theme metrics and font",
            ErrorSubsystem::Editor);
    }
    const float compactSpacing = padding * 0.5F;
    const float verticalPadding = std::max(2.0F, compactSpacing);
    return Result<DuctPaneTabStyle>::Ok(DuctPaneTabStyle{
        .font = font,
        .horizontalPadding = padding,
        .interTabGap = compactSpacing,
        .iconSize = font.sizePx,
        .iconLabelGap = compactSpacing,
        .tabHeight = font.sizePx + verticalPadding * 2.0F,
        .rounding = rounding,
    });
}

} // namespace duct::editor_widgets
