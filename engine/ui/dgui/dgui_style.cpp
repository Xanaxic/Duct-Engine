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
                                    "ResolveStyle: color role unavailable");
    }
    return color;
}

[[nodiscard]] auto FetchMetric(const ui_theme::UiThemeRuntimeStore& theme, UiMetricRole role)
    -> Result<float> {
    auto spacing = ui_theme::TryMetric(theme, role);
    if (spacing.IsErr()) {
        return duct::PropagateError(std::move(spacing).TakeError(),
                                    "ResolveStyle: spacing role unavailable");
    }
    return spacing;
}

} // namespace

auto ResolveStyle(const ui_theme::UiThemeRuntimeStore& theme) -> Result<Style> {
    const auto* current = theme.Current();
    if (current == nullptr) {
        return Result<Style>::Err(ErrorCode::InvalidData,
                                      "ResolveStyle: theme runtime store is empty",
                                      duct::ErrorSubsystem::Editor);
    }

    auto panelPadding = FetchMetric(theme, UiMetricRole::PanelPadding);
    if (panelPadding.IsErr()) {
        return Result<Style>::Err(std::move(panelPadding).TakeError());
    }
    auto itemSpacing = FetchMetric(theme, UiMetricRole::ItemSpacing);
    if (itemSpacing.IsErr()) {
        return Result<Style>::Err(std::move(itemSpacing).TakeError());
    }
    auto toolbarPadding = FetchMetric(theme, UiMetricRole::ToolbarPadding);
    if (toolbarPadding.IsErr()) {
        return Result<Style>::Err(std::move(toolbarPadding).TakeError());
    }
    auto rowHeight = FetchMetric(theme, UiMetricRole::RowHeight);
    if (rowHeight.IsErr()) {
        return Result<Style>::Err(std::move(rowHeight).TakeError());
    }
    Style style{};
    const auto setSurface = [&](SurfaceRole target, UiColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        style.surfaces[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };
    const auto setStroke = [&](StrokeRole target, UiColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        style.strokes[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };
    const auto setText = [&](TextRole target, UiColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        style.texts[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };

    Result<void> mappings[] = {
        setSurface(SurfaceRole::AppBg, UiColorRole::SurfaceCanvas),
        setSurface(SurfaceRole::Panel, UiColorRole::SurfacePanel),
        setSurface(SurfaceRole::PanelAlt, UiColorRole::SurfaceToolbar),
        setSurface(SurfaceRole::PanelRaised, UiColorRole::SurfaceRaised),
        setSurface(SurfaceRole::Card, UiColorRole::SurfaceRaised),
        setSurface(SurfaceRole::CardHover, UiColorRole::SurfaceRaisedHover),
        setSurface(SurfaceRole::CardSelected, UiColorRole::SurfaceControlHover),
        setSurface(SurfaceRole::Inset, UiColorRole::SurfaceInset),
        setSurface(SurfaceRole::Overlay, UiColorRole::SurfaceChrome),
        setSurface(SurfaceRole::Control, UiColorRole::SurfaceControl),
        setSurface(SurfaceRole::ControlHover, UiColorRole::SurfaceControlHover),
        setSurface(SurfaceRole::ControlActive, UiColorRole::SurfaceActive),
        setSurface(SurfaceRole::Accent, UiColorRole::Accent),
        setSurface(SurfaceRole::AccentHover, UiColorRole::AccentHovered),
        setSurface(SurfaceRole::AccentActive, UiColorRole::AccentActive),
        setSurface(SurfaceRole::Danger, UiColorRole::Danger),
        setSurface(SurfaceRole::DangerHover, UiColorRole::DangerHovered),
        setSurface(SurfaceRole::DangerActive, UiColorRole::DangerActive),
        setSurface(SurfaceRole::Transparent, UiColorRole::OverlayTransparent),
        setStroke(StrokeRole::Subtle, UiColorRole::Border),
        setStroke(StrokeRole::Strong, UiColorRole::BorderStrong),
        setStroke(StrokeRole::Accent, UiColorRole::Accent),
        setStroke(StrokeRole::Success, UiColorRole::Success),
        setStroke(StrokeRole::Warning, UiColorRole::Warning),
        setStroke(StrokeRole::Error, UiColorRole::Error),
        setStroke(StrokeRole::Info, UiColorRole::Info),
        setStroke(StrokeRole::Danger, UiColorRole::Danger),
        setStroke(StrokeRole::Transparent, UiColorRole::OverlayTransparent),
        setText(TextRole::Primary, UiColorRole::TextPrimary),
        setText(TextRole::Secondary, UiColorRole::TextSecondary),
        setText(TextRole::Muted, UiColorRole::TextSecondary),
        setText(TextRole::Disabled, UiColorRole::TextDisabled),
        setText(TextRole::Accent, UiColorRole::Accent),
        setText(TextRole::Success, UiColorRole::Success),
        setText(TextRole::Warning, UiColorRole::Warning),
        setText(TextRole::Error, UiColorRole::Error),
        setText(TextRole::Info, UiColorRole::Info),
        setText(TextRole::Danger, UiColorRole::Danger),
        setText(TextRole::OnAccent, UiColorRole::TextOnAccent),
    };
    for (auto& mapping : mappings) {
        if (mapping.IsErr()) {
            return Result<Style>::Err(std::move(mapping).TakeError());
        }
    }

    auto gizmoX = FetchColor(theme, UiColorRole::GizmoX);
    auto gizmoY = FetchColor(theme, UiColorRole::GizmoY);
    auto gizmoZ = FetchColor(theme, UiColorRole::GizmoZ);
    if (gizmoX.IsErr() || gizmoY.IsErr() || gizmoZ.IsErr()) {
        auto& failure = gizmoX.IsErr() ? gizmoX : (gizmoY.IsErr() ? gizmoY : gizmoZ);
        return Result<Style>::Err(std::move(failure).TakeError());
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
        return Result<Style>::Err(std::move(borderRadius).TakeError());
    }
    auto borderWidth = FetchMetric(theme, UiMetricRole::BorderWidth);
    if (borderWidth.IsErr()) {
        return Result<Style>::Err(std::move(borderWidth).TakeError());
    }
    auto controlHeight = FetchMetric(theme, UiMetricRole::ControlHeight);
    if (controlHeight.IsErr()) {
        return Result<Style>::Err(std::move(controlHeight).TakeError());
    }
    auto sectionSpacing = FetchMetric(theme, UiMetricRole::SectionSpacing);
    if (sectionSpacing.IsErr()) {
        return Result<Style>::Err(std::move(sectionSpacing).TakeError());
    }
    const float rounding = borderRadius.Unwrap();
    // Unique chain: authored UiMetricRole → Metrics (visual approval 2026-08-13).
    // DockTabPadding stays on the Dock theme path until Dock unfreeze.
    style.metrics = Metrics{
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

    return Result<Style>::Ok(style);
}

} // namespace duct::dgui
