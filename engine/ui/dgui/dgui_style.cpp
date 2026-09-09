#include "engine/ui/dgui/dgui_style.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::dgui {

namespace {

using ui_theme::ColorRole;
using ui_theme::MetricRole;

template <typename Enum> [[nodiscard]] auto RoleIndex(Enum role) noexcept -> std::size_t {
    return static_cast<std::size_t>(role);
}

[[nodiscard]] auto FetchColor(const ui_theme::RuntimeStore& theme, ColorRole role)
    -> Result<math::float4> {
    auto color = ui_theme::TryColor(theme, role);
    if (color.IsErr()) {
        return duct::PropagateError(std::move(color).TakeError(),
                                    "ResolveStyle: color role unavailable");
    }
    return color;
}

[[nodiscard]] auto FetchMetric(const ui_theme::RuntimeStore& theme, MetricRole role)
    -> Result<float> {
    auto spacing = ui_theme::TryMetric(theme, role);
    if (spacing.IsErr()) {
        return duct::PropagateError(std::move(spacing).TakeError(),
                                    "ResolveStyle: spacing role unavailable");
    }
    return spacing;
}

} // namespace

auto ResolveStyle(const ui_theme::RuntimeStore& theme) -> Result<Style> {
    const auto* current = theme.Current();
    if (current == nullptr) {
        return Result<Style>::Err(ErrorCode::InvalidData,
                                      "ResolveStyle: theme runtime store is empty",
                                      duct::ErrorSubsystem::Editor);
    }

    auto panelPadding = FetchMetric(theme, MetricRole::PanelPadding);
    if (panelPadding.IsErr()) {
        return Result<Style>::Err(std::move(panelPadding).TakeError());
    }
    auto itemSpacing = FetchMetric(theme, MetricRole::ItemSpacing);
    if (itemSpacing.IsErr()) {
        return Result<Style>::Err(std::move(itemSpacing).TakeError());
    }
    auto toolbarPadding = FetchMetric(theme, MetricRole::ToolbarPadding);
    if (toolbarPadding.IsErr()) {
        return Result<Style>::Err(std::move(toolbarPadding).TakeError());
    }
    auto rowHeight = FetchMetric(theme, MetricRole::RowHeight);
    if (rowHeight.IsErr()) {
        return Result<Style>::Err(std::move(rowHeight).TakeError());
    }
    Style style{};
    const auto setSurface = [&](SurfaceRole target, ColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        style.surfaces[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };
    const auto setStroke = [&](StrokeRole target, ColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        style.strokes[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };
    const auto setText = [&](TextRole target, ColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(std::move(color).TakeError());
        }
        style.texts[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };

    Result<void> mappings[] = {
        setSurface(SurfaceRole::AppBg, ColorRole::SurfaceCanvas),
        setSurface(SurfaceRole::Panel, ColorRole::SurfacePanel),
        setSurface(SurfaceRole::PanelAlt, ColorRole::SurfaceToolbar),
        setSurface(SurfaceRole::PanelRaised, ColorRole::SurfaceRaised),
        setSurface(SurfaceRole::Card, ColorRole::SurfaceRaised),
        setSurface(SurfaceRole::CardHover, ColorRole::SurfaceRaisedHover),
        setSurface(SurfaceRole::CardSelected, ColorRole::SurfaceControlHover),
        setSurface(SurfaceRole::Inset, ColorRole::SurfaceInset),
        setSurface(SurfaceRole::Overlay, ColorRole::SurfaceChrome),
        setSurface(SurfaceRole::Control, ColorRole::SurfaceControl),
        setSurface(SurfaceRole::ControlHover, ColorRole::SurfaceControlHover),
        setSurface(SurfaceRole::ControlActive, ColorRole::SurfaceActive),
        setSurface(SurfaceRole::Accent, ColorRole::Accent),
        setSurface(SurfaceRole::AccentHover, ColorRole::AccentHovered),
        setSurface(SurfaceRole::AccentActive, ColorRole::AccentActive),
        setSurface(SurfaceRole::Danger, ColorRole::Danger),
        setSurface(SurfaceRole::DangerHover, ColorRole::DangerHovered),
        setSurface(SurfaceRole::DangerActive, ColorRole::DangerActive),
        setSurface(SurfaceRole::Transparent, ColorRole::OverlayTransparent),
        setStroke(StrokeRole::Subtle, ColorRole::Border),
        setStroke(StrokeRole::Strong, ColorRole::BorderStrong),
        setStroke(StrokeRole::Accent, ColorRole::Accent),
        setStroke(StrokeRole::Success, ColorRole::Success),
        setStroke(StrokeRole::Warning, ColorRole::Warning),
        setStroke(StrokeRole::Error, ColorRole::Error),
        setStroke(StrokeRole::Info, ColorRole::Info),
        setStroke(StrokeRole::Danger, ColorRole::Danger),
        setStroke(StrokeRole::Transparent, ColorRole::OverlayTransparent),
        setText(TextRole::Primary, ColorRole::TextPrimary),
        setText(TextRole::Secondary, ColorRole::TextSecondary),
        setText(TextRole::Muted, ColorRole::TextSecondary),
        setText(TextRole::Disabled, ColorRole::TextDisabled),
        setText(TextRole::Accent, ColorRole::Accent),
        setText(TextRole::Success, ColorRole::Success),
        setText(TextRole::Warning, ColorRole::Warning),
        setText(TextRole::Error, ColorRole::Error),
        setText(TextRole::Info, ColorRole::Info),
        setText(TextRole::Danger, ColorRole::Danger),
        setText(TextRole::OnAccent, ColorRole::TextOnAccent),
    };
    for (auto& mapping : mappings) {
        if (mapping.IsErr()) {
            return Result<Style>::Err(std::move(mapping).TakeError());
        }
    }

    auto gizmoX = FetchColor(theme, ColorRole::GizmoX);
    auto gizmoY = FetchColor(theme, ColorRole::GizmoY);
    auto gizmoZ = FetchColor(theme, ColorRole::GizmoZ);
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
    auto borderRadius = FetchMetric(theme, MetricRole::BorderRadius);
    if (borderRadius.IsErr()) {
        return Result<Style>::Err(std::move(borderRadius).TakeError());
    }
    auto borderWidth = FetchMetric(theme, MetricRole::BorderWidth);
    if (borderWidth.IsErr()) {
        return Result<Style>::Err(std::move(borderWidth).TakeError());
    }
    auto controlHeight = FetchMetric(theme, MetricRole::ControlHeight);
    if (controlHeight.IsErr()) {
        return Result<Style>::Err(std::move(controlHeight).TakeError());
    }
    auto sectionSpacing = FetchMetric(theme, MetricRole::SectionSpacing);
    if (sectionSpacing.IsErr()) {
        return Result<Style>::Err(std::move(sectionSpacing).TakeError());
    }
    const float rounding = borderRadius.Unwrap();
    // Unique chain: authored MetricRole → Metrics (visual approval 2026-08-13).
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
