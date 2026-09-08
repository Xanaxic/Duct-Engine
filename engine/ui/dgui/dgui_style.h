#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/vec4.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <array>
#include <cstdint>

namespace duct::dgui {

enum class SurfaceRole : std::uint8_t {
    AppBg,
    Panel,
    PanelAlt,
    PanelRaised,
    Card,
    CardHover,
    CardSelected,
    Inset,
    Overlay,
    Control,
    ControlHover,
    ControlActive,
    Accent,
    AccentHover,
    AccentActive,
    Danger,
    DangerHover,
    DangerActive,
    Transparent,
};

inline constexpr std::size_t kSurfaceRoleCount =
    static_cast<std::size_t>(SurfaceRole::Transparent) + 1;

enum class StrokeRole : std::uint8_t {
    Subtle,
    Strong,
    Accent,
    Success,
    Warning,
    Error,
    Info,
    Danger,
    Transparent,
};

inline constexpr std::size_t kStrokeRoleCount =
    static_cast<std::size_t>(StrokeRole::Transparent) + 1;

enum class TextRole : std::uint8_t {
    Primary,
    Secondary,
    Muted,
    Disabled,
    Accent,
    Success,
    Warning,
    Error,
    Info,
    Danger,
    OnAccent,
};

inline constexpr std::size_t kTextRoleCount =
    static_cast<std::size_t>(TextRole::OnAccent) + 1;

struct Metrics {
    float grid = 0.0F;
    float radiusXs = 0.0F;
    float radiusSm = 0.0F;
    float radiusMd = 0.0F;
    float radiusLg = 0.0F;
    float border = 0.0F;
    float padXs = 0.0F;
    float padSm = 0.0F;
    float padMd = 0.0F;
    float padLg = 0.0F;
    float padXl = 0.0F;
    float gapXs = 0.0F;
    float gapSm = 0.0F;
    float gapMd = 0.0F;
    float controlHeight = 0.0F;
    float toolbarHeight = 0.0F;
    float rowHeight = 0.0F;
};

struct Style {
    std::array<math::float4, kSurfaceRoleCount> surfaces{};
    std::array<math::float4, kStrokeRoleCount> strokes{};
    std::array<math::float4, kTextRoleCount> texts{};
    math::float4 gizmoX{};
    math::float4 gizmoY{};
    math::float4 gizmoZ{};
    Metrics metrics{};
};

[[nodiscard]] auto ResolveStyle(const ui_theme::UiThemeRuntimeStore& theme)
    -> Result<Style>;

} // namespace duct::dgui
