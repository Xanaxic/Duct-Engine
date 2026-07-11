#include "engine/ui/dgui/dgui_style.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::dgui {

namespace {

using ui_theme::UiColorRole;
using ui_theme::UiMetricRole;

template <typename Enum> [[nodiscard]] auto RoleIndex(Enum role) noexcept -> std::size_t {
    return static_cast<std::size_t>(role);
}

[[nodiscard]] auto FetchColor(const ui_theme::UiThemeRuntimeStore& theme, UiColorRole role)
    -> Result<math::float4> {
    auto color = ui_theme::TryColor(theme, role);
    if (color.IsErr()) {
        return Result<math::float4>::Err(color.GetError(),
                                         "ResolveDguiStyle: color role unavailable: " +
                                             std::string(color.GetMessage()));
    }
    return color;
}

[[nodiscard]] auto FetchMetric(const ui_theme::UiThemeRuntimeStore& theme, UiMetricRole role)
    -> Result<float> {
    auto spacing = ui_theme::TryMetric(theme, role);
    if (spacing.IsErr()) {
        return Result<float>::Err(spacing.GetError(),
                                  "ResolveDguiStyle: spacing role unavailable: " +
                                      std::string(spacing.GetMessage()));
    }
    return spacing;
}

} // namespace

auto ResolveDguiStyle(const ui_theme::UiThemeRuntimeStore& theme) -> Result<DguiStyle> {
    const auto* current = theme.Current();
    if (current == nullptr) {
        return Result<DguiStyle>::Err(ErrorCode::InvalidData,
                                      "ResolveDguiStyle: theme runtime store is empty");
    }

    auto panelPadding = FetchMetric(theme, UiMetricRole::PanelPadding);
    if (panelPadding.IsErr()) {
        return Result<DguiStyle>::Err(panelPadding.GetError(),
                                      std::string(panelPadding.GetMessage()));
    }
    auto itemSpacing = FetchMetric(theme, UiMetricRole::ItemSpacing);
    if (itemSpacing.IsErr()) {
        return Result<DguiStyle>::Err(itemSpacing.GetError(),
                                      std::string(itemSpacing.GetMessage()));
    }
    auto toolbarPadding = FetchMetric(theme, UiMetricRole::ToolbarPadding);
    if (toolbarPadding.IsErr()) {
        return Result<DguiStyle>::Err(toolbarPadding.GetError(),
                                      std::string(toolbarPadding.GetMessage()));
    }
    auto rowHeight = FetchMetric(theme, UiMetricRole::RowHeight);
    if (rowHeight.IsErr()) {
        return Result<DguiStyle>::Err(rowHeight.GetError(), std::string(rowHeight.GetMessage()));
    }

    DguiStyle style{};
    const auto setSurface = [&](DguiSurfaceRole target, UiColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(color.GetError(), std::string(color.GetMessage()));
        }
        style.surfaces[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };
    const auto setStroke = [&](DguiStrokeRole target, UiColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(color.GetError(), std::string(color.GetMessage()));
        }
        style.strokes[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };
    const auto setText = [&](DguiTextRole target, UiColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(color.GetError(), std::string(color.GetMessage()));
        }
        style.texts[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };

    const Result<void> mappings[] = {
        setSurface(DguiSurfaceRole::AppBg, UiColorRole::SurfaceCanvas),
        setSurface(DguiSurfaceRole::Panel, UiColorRole::SurfacePanel),
        setSurface(DguiSurfaceRole::PanelAlt, UiColorRole::SurfaceToolbar),
        setSurface(DguiSurfaceRole::PanelRaised, UiColorRole::SurfaceRaised),
        setSurface(DguiSurfaceRole::Card, UiColorRole::SurfaceRaised),
        setSurface(DguiSurfaceRole::CardHover, UiColorRole::SurfaceRaisedHover),
        setSurface(DguiSurfaceRole::CardSelected, UiColorRole::SurfaceControlHover),
        setSurface(DguiSurfaceRole::Inset, UiColorRole::SurfaceInset),
        setSurface(DguiSurfaceRole::Overlay, UiColorRole::SurfaceChrome),
        setStroke(DguiStrokeRole::Subtle, UiColorRole::Border),
        setStroke(DguiStrokeRole::Strong, UiColorRole::BorderStrong),
        setStroke(DguiStrokeRole::Accent, UiColorRole::Accent),
        setStroke(DguiStrokeRole::Success, UiColorRole::Success),
        setStroke(DguiStrokeRole::Warning, UiColorRole::Warning),
        setStroke(DguiStrokeRole::Error, UiColorRole::Error),
        setStroke(DguiStrokeRole::Info, UiColorRole::Info),
        setText(DguiTextRole::Primary, UiColorRole::TextPrimary),
        setText(DguiTextRole::Secondary, UiColorRole::TextSecondary),
        setText(DguiTextRole::Muted, UiColorRole::TextSecondary),
        setText(DguiTextRole::Disabled, UiColorRole::TextDisabled),
        setText(DguiTextRole::Accent, UiColorRole::Accent),
        setText(DguiTextRole::Success, UiColorRole::Success),
        setText(DguiTextRole::Warning, UiColorRole::Warning),
        setText(DguiTextRole::Error, UiColorRole::Error),
        setText(DguiTextRole::Info, UiColorRole::Info),
    };
    for (const auto& mapping : mappings) {
        if (mapping.IsErr()) {
            return Result<DguiStyle>::Err(mapping.GetError(), std::string(mapping.GetMessage()));
        }
    }

    auto gizmoX = FetchColor(theme, UiColorRole::GizmoX);
    auto gizmoY = FetchColor(theme, UiColorRole::GizmoY);
    auto gizmoZ = FetchColor(theme, UiColorRole::GizmoZ);
    if (gizmoX.IsErr() || gizmoY.IsErr() || gizmoZ.IsErr()) {
        const auto& failure = gizmoX.IsErr() ? gizmoX : (gizmoY.IsErr() ? gizmoY : gizmoZ);
        return Result<DguiStyle>::Err(failure.GetError(), std::string(failure.GetMessage()));
    }
    style.gizmoX = gizmoX.Unwrap();
    style.gizmoY = gizmoY.Unwrap();
    style.gizmoZ = gizmoZ.Unwrap();

    const float grid = itemSpacing.Unwrap();
    const float row = rowHeight.Unwrap();
    const float padding = panelPadding.Unwrap();
    const float toolbar = toolbarPadding.Unwrap();
    auto borderRadius = FetchMetric(theme, UiMetricRole::BorderRadius);
    if (borderRadius.IsErr()) {
        return Result<DguiStyle>::Err(borderRadius.GetError(), std::string(borderRadius.GetMessage()));
    }
    auto borderWidth = FetchMetric(theme, UiMetricRole::BorderWidth);
    if (borderWidth.IsErr()) {
        return Result<DguiStyle>::Err(borderWidth.GetError(), std::string(borderWidth.GetMessage()));
    }
    const float rounding = borderRadius.Unwrap();
    style.metrics = DguiMetrics{
        .grid = grid,
        .radiusXs = rounding * 0.5F,
        .radiusSm = rounding,
        .radiusMd = rounding * 2.0F,
        .radiusLg = rounding * 3.0F,
        .border = borderWidth.Unwrap(),
        .padXs = grid * 0.5F,
        .padSm = grid,
        .padMd = padding,
        .padLg = padding + grid,
        .padXl = padding + grid * 2.0F,
        .gapXs = grid * 0.5F,
        .gapSm = grid,
        .gapMd = grid * 2.0F,
        .controlHeight = row,
        .toolbarHeight = row + toolbar * 2.0F,
        .rowHeight = row,
    };

    return Result<DguiStyle>::Ok(style);
}

} // namespace duct::dgui
