#pragma once

// Private implementation seam for feature-split Project Manager controls.

#include "engine/ui/editor_surfaces/project_manager_surface_controls.h"

#include <array>
#include <string_view>

namespace duct::editor::detail::controls {

inline constexpr float kProjectManagerButtonIconSize = 24.0F;
inline constexpr float kProjectManagerButtonIconTextGap = 10.0F;
inline constexpr float kProjectManagerButtonHorizontalInset = 8.0F;
inline constexpr float kProjectManagerToolbarActionHorizontalPadding = 12.0F;

[[nodiscard]] inline auto Scaled(const ProjectManagerCanvasContext& context, float value) noexcept
    -> float {
    return value * context.uiScale.Value();
}

[[nodiscard]] auto TextSize(const ui_theme::UiFontBinding& font, std::string_view text) noexcept
    -> dgui::DguiVec2;
void DrawText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
              const dgui::DguiVec2& pos, dgui::DguiColor color, std::string_view text) noexcept;
void DrawClippedText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                     const dgui::DguiVec2& pos, dgui::DguiColor color, std::string_view text,
                     const dgui::DguiVec2& clipMin, const dgui::DguiVec2& clipMax) noexcept;
[[nodiscard]] auto BadgeColors(const ProjectManagerCanvasContext& context,
                               ProjectManagerTagTone tone) noexcept
    -> std::array<dgui::DguiColor, 3>;
[[nodiscard]] auto DrawIcon(const ProjectManagerCanvasContext& context,
                            ui_theme::EditorIconRole role, const dgui::DguiVec2& min,
                            const dgui::DguiVec2& max, dgui::DguiColor tint) -> Result<void>;
void DrawControlFrame(const ProjectManagerCanvasContext& context, const dgui::DguiVec2& min,
                      const dgui::DguiVec2& max, bool hovered, bool active);

} // namespace duct::editor::detail::controls
