#include "engine/ui/dgui/dgui_style.h"

#include "engine/core/error/error_code.h"

#include <string>

namespace duct::dgui {

namespace {

using imgui_theme::EditorColorRole;
using imgui_theme::EditorSpacingRole;

template <typename Enum> [[nodiscard]] auto RoleIndex(Enum role) noexcept -> std::size_t {
    return static_cast<std::size_t>(role);
}

[[nodiscard]] auto FetchColor(const imgui_theme::EditorThemeRuntimeStore& theme,
                              EditorColorRole role) -> Result<math::float4> {
    auto color = imgui_theme::TryColor(theme, role);
    if (color.IsErr()) {
        return Result<math::float4>::Err(color.GetError(),
                                         "ResolveDguiStyle: color role unavailable: " +
                                             std::string(color.GetMessage()));
    }
    return color;
}

[[nodiscard]] auto FetchSpacing(const imgui_theme::EditorThemeRuntimeStore& theme,
                                EditorSpacingRole role) -> Result<float> {
    auto spacing = imgui_theme::TrySpacing(theme, role);
    if (spacing.IsErr()) {
        return Result<float>::Err(spacing.GetError(),
                                  "ResolveDguiStyle: spacing role unavailable: " +
                                      std::string(spacing.GetMessage()));
    }
    return spacing;
}

} // namespace

auto ResolveDguiStyle(const imgui_theme::EditorThemeRuntimeStore& theme) -> Result<DguiStyle> {
    const auto* current = theme.Current();
    if (current == nullptr) {
        return Result<DguiStyle>::Err(ErrorCode::InvalidData,
                                      "ResolveDguiStyle: theme runtime store is empty");
    }

    auto panelPadding = FetchSpacing(theme, EditorSpacingRole::PanelPadding);
    if (panelPadding.IsErr()) {
        return Result<DguiStyle>::Err(panelPadding.GetError(),
                                      std::string(panelPadding.GetMessage()));
    }
    auto itemSpacing = FetchSpacing(theme, EditorSpacingRole::ItemSpacing);
    if (itemSpacing.IsErr()) {
        return Result<DguiStyle>::Err(itemSpacing.GetError(),
                                      std::string(itemSpacing.GetMessage()));
    }
    auto toolbarPadding = FetchSpacing(theme, EditorSpacingRole::ToolbarPadding);
    if (toolbarPadding.IsErr()) {
        return Result<DguiStyle>::Err(toolbarPadding.GetError(),
                                      std::string(toolbarPadding.GetMessage()));
    }
    auto rowHeight = FetchSpacing(theme, EditorSpacingRole::InspectorRowHeight);
    if (rowHeight.IsErr()) {
        return Result<DguiStyle>::Err(rowHeight.GetError(), std::string(rowHeight.GetMessage()));
    }

    DguiStyle style{};
    const auto setSurface = [&](DguiSurfaceRole target, EditorColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(color.GetError(), std::string(color.GetMessage()));
        }
        style.surfaces[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };
    const auto setStroke = [&](DguiStrokeRole target, EditorColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(color.GetError(), std::string(color.GetMessage()));
        }
        style.strokes[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };
    const auto setText = [&](DguiTextRole target, EditorColorRole source) -> Result<void> {
        auto color = FetchColor(theme, source);
        if (color.IsErr()) {
            return Result<void>::Err(color.GetError(), std::string(color.GetMessage()));
        }
        style.texts[RoleIndex(target)] = color.Unwrap();
        return Result<void>::Ok();
    };

    const Result<void> mappings[] = {
        setSurface(DguiSurfaceRole::AppBg, EditorColorRole::WindowBg),
        setSurface(DguiSurfaceRole::Panel, EditorColorRole::PanelBg),
        setSurface(DguiSurfaceRole::PanelAlt, EditorColorRole::PanelBgAlt),
        setSurface(DguiSurfaceRole::PanelRaised, EditorColorRole::Header),
        setSurface(DguiSurfaceRole::Card, EditorColorRole::PanelBgAlt),
        setSurface(DguiSurfaceRole::CardHover, EditorColorRole::HeaderHovered),
        setSurface(DguiSurfaceRole::CardSelected, EditorColorRole::HeaderActive),
        setSurface(DguiSurfaceRole::Inset, EditorColorRole::ViewportBg),
        setSurface(DguiSurfaceRole::Overlay, EditorColorRole::PopupBg),
        setStroke(DguiStrokeRole::Subtle, EditorColorRole::Border),
        setStroke(DguiStrokeRole::Strong, EditorColorRole::BorderStrong),
        setStroke(DguiStrokeRole::Accent, EditorColorRole::Accent),
        setStroke(DguiStrokeRole::Success, EditorColorRole::Success),
        setStroke(DguiStrokeRole::Warning, EditorColorRole::Warning),
        setStroke(DguiStrokeRole::Error, EditorColorRole::Error),
        setStroke(DguiStrokeRole::Info, EditorColorRole::Info),
        setText(DguiTextRole::Primary, EditorColorRole::TextPrimary),
        setText(DguiTextRole::Secondary, EditorColorRole::TextSecondary),
        setText(DguiTextRole::Muted, EditorColorRole::TextSecondary),
        setText(DguiTextRole::Disabled, EditorColorRole::TextDisabled),
        setText(DguiTextRole::Accent, EditorColorRole::Accent),
        setText(DguiTextRole::Success, EditorColorRole::Success),
        setText(DguiTextRole::Warning, EditorColorRole::Warning),
        setText(DguiTextRole::Error, EditorColorRole::Error),
        setText(DguiTextRole::Info, EditorColorRole::Info),
    };
    for (const auto& mapping : mappings) {
        if (mapping.IsErr()) {
            return Result<DguiStyle>::Err(mapping.GetError(), std::string(mapping.GetMessage()));
        }
    }

    const float grid = itemSpacing.Unwrap();
    const float row = rowHeight.Unwrap();
    const float padding = panelPadding.Unwrap();
    const float toolbar = toolbarPadding.Unwrap();
    const float rounding = current->rounding;
    style.metrics = DguiMetrics{
        .grid = grid,
        .radiusXs = rounding * 0.5F,
        .radiusSm = rounding,
        .radiusMd = rounding * 2.0F,
        .radiusLg = rounding * 3.0F,
        .border = current->borderSize,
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
