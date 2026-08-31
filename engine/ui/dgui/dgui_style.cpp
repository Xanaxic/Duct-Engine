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
        return duct::PropagateError(std::move(color).TakeError(),
                                    "ResolveDguiStyle: color role unavailable");
    }
    return color;
}

[[nodiscard]] auto FetchMetric(const ui_theme::UiThemeRuntimeStore& theme, UiMetricRole role)
    -> Result<float> {
    auto spacing = ui_theme::TryMetric(theme, role);
    if (spacing.IsErr()) {
        return duct::PropagateError(std::move(spacing).TakeError(),
                                    "ResolveDguiStyle: spacing role unavailable");
    }
    return spacing;
}

} // namespace

auto ResolveDguiStyle(const ui_theme::UiThemeRuntimeStore& theme) -> Result<DguiStyle> {
    const auto* current = theme.Current();
    if (current == nullptr) {
        return Result<DguiStyle>::Err(ErrorCode::InvalidData,
                                      "ResolveDguiStyle: theme runtime store is empty",
                                      duct::ErrorSubsystem::Editor);
    }

    auto panelPadding = FetchMetric(theme, UiMetricRole::PanelPadding);
    if (panelPadding.IsErr()) {
        return Result<DguiStyle>::Err(std::move(panelPadding).TakeError());
    }
    auto itemSpacing = FetchMetric(theme, UiMetricRole::ItemSpacing);
    if (itemSpacing.IsErr()) {
        return Result<DguiStyle>::Err(std::move(itemSpacing).TakeError());
    }
    auto toolbarPadding = FetchMetric(theme, UiMetricRole::ToolbarPadding);
    if (toolbarPadding.IsErr()) {
        return Result<DguiStyle>::Err(std::move(toolbarPadding).TakeError());
    }
    auto rowHeight = FetchMetric(theme, UiMetricRole::RowHeight);
    if (rowHeight.IsErr()) {
        return Result<DguiStyle>::Err(std::move(rowHeight).TakeError());
    }
    DguiStyle style{};
    const auto setSurface = [&](DguiSurfaceRole target, UiColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        style.surfaces[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };
    const auto setStroke = [&](DguiStrokeRole target, UiColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        style.strokes[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };
    const auto setText = [&](DguiTextRole target, UiColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        style.texts[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };

    Result<void> mappings[] = {
        setSurface(DguiSurfaceRole::AppBg, UiColorRole::SurfaceCanvas),
        setSurface(DguiSurfaceRole::Panel, UiColorRole::SurfacePanel),
        setSurface(DguiSurfaceRole::PanelAlt, UiColorRole::SurfaceToolbar),
        setSurface(DguiSurfaceRole::PanelRaised, UiColorRole::SurfaceRaised),
        setSurface(DguiSurfaceRole::Card, UiColorRole::SurfaceRaised),
        setSurface(DguiSurfaceRole::CardHover, UiColorRole::SurfaceRaisedHover),
        setSurface(DguiSurfaceRole::CardSelected, UiColorRole::SurfaceControlHover),
        setSurface(DguiSurfaceRole::Inset, UiColorRole::SurfaceInset),
        setSurface(DguiSurfaceRole::Overlay, UiColorRole::SurfaceChrome),
        setSurface(DguiSurfaceRole::Control, UiColorRole::SurfaceControl),
        setSurface(DguiSurfaceRole::ControlHover, UiColorRole::SurfaceControlHover),
        setSurface(DguiSurfaceRole::ControlActive, UiColorRole::SurfaceActive),
        setSurface(DguiSurfaceRole::Accent, UiColorRole::Accent),
        setSurface(DguiSurfaceRole::AccentHover, UiColorRole::AccentHovered),
        setSurface(DguiSurfaceRole::AccentActive, UiColorRole::AccentActive),
        setSurface(DguiSurfaceRole::Danger, UiColorRole::Danger),
        setSurface(DguiSurfaceRole::DangerHover, UiColorRole::DangerHovered),
        setSurface(DguiSurfaceRole::DangerActive, UiColorRole::DangerActive),
        setSurface(DguiSurfaceRole::Transparent, UiColorRole::OverlayTransparent),
        setStroke(DguiStrokeRole::Subtle, UiColorRole::Border),
        setStroke(DguiStrokeRole::Strong, UiColorRole::BorderStrong),
        setStroke(DguiStrokeRole::Accent, UiColorRole::Accent),
        setStroke(DguiStrokeRole::Success, UiColorRole::Success),
        setStroke(DguiStrokeRole::Warning, UiColorRole::Warning),
        setStroke(DguiStrokeRole::Error, UiColorRole::Error),
        setStroke(DguiStrokeRole::Info, UiColorRole::Info),
        setStroke(DguiStrokeRole::Danger, UiColorRole::Danger),
        setStroke(DguiStrokeRole::Transparent, UiColorRole::OverlayTransparent),
        setText(DguiTextRole::Primary, UiColorRole::TextPrimary),
        setText(DguiTextRole::Secondary, UiColorRole::TextSecondary),
        setText(DguiTextRole::Muted, UiColorRole::TextSecondary),
        setText(DguiTextRole::Disabled, UiColorRole::TextDisabled),
        setText(DguiTextRole::Accent, UiColorRole::Accent),
        setText(DguiTextRole::Success, UiColorRole::Success),
        setText(DguiTextRole::Warning, UiColorRole::Warning),
        setText(DguiTextRole::Error, UiColorRole::Error),
        setText(DguiTextRole::Info, UiColorRole::Info),
        setText(DguiTextRole::Danger, UiColorRole::Danger),
        setText(DguiTextRole::OnAccent, UiColorRole::TextOnAccent),
    };
    for (auto& mapping : mappings) {
        if (mapping.IsErr()) {
            return Result<DguiStyle>::Err(std::move(mapping).TakeError());
        }
    }

    auto gizmoX = FetchColor(theme, UiColorRole::GizmoX);
    auto gizmoY = FetchColor(theme, UiColorRole::GizmoY);
    auto gizmoZ = FetchColor(theme, UiColorRole::GizmoZ);
    if (gizmoX.IsErr() || gizmoY.IsErr() || gizmoZ.IsErr()) {
        auto& failure = gizmoX.IsErr() ? gizmoX : (gizmoY.IsErr() ? gizmoY : gizmoZ);
        return Result<DguiStyle>::Err(std::move(failure).TakeError());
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
        return Result<DguiStyle>::Err(std::move(borderRadius).TakeError());
    }
    auto borderWidth = FetchMetric(theme, UiMetricRole::BorderWidth);
    if (borderWidth.IsErr()) {
        return Result<DguiStyle>::Err(std::move(borderWidth).TakeError());
    }
    auto controlHeight = FetchMetric(theme, UiMetricRole::ControlHeight);
    if (controlHeight.IsErr()) {
        return Result<DguiStyle>::Err(std::move(controlHeight).TakeError());
    }
    auto sectionSpacing = FetchMetric(theme, UiMetricRole::SectionSpacing);
    if (sectionSpacing.IsErr()) {
        return Result<DguiStyle>::Err(std::move(sectionSpacing).TakeError());
    }
    const float rounding = borderRadius.Unwrap();
    // Unique chain: authored UiMetricRole → DguiMetrics (visual approval 2026-08-13).
    // DockTabPadding stays on the Dock theme path until Dock unfreeze.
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
        .gapMd = sectionSpacing.Unwrap(),
        .controlHeight = controlHeight.Unwrap(),
        .toolbarHeight = row + toolbar * 2.0F,
        .rowHeight = row,
    };

    return Result<DguiStyle>::Ok(style);
}

} // namespace duct::dgui
