#pragma once

// Private implementation seam for feature-split Project Manager controls.

#include "engine/ui/editor_surfaces/project_manager_surface_controls.h"

#include <array>
#include <string_view>

namespace duct::editor::detail::controls {

inline constexpr float kButtonIconSize = 24.0F;
inline constexpr float kButtonIconTextGap = 10.0F;
inline constexpr float kButtonHorizontalInset = 8.0F;
inline constexpr float kToolbarActionHorizontalPadding = 12.0F;

[[nodiscard]] inline auto Scaled(const project_manager::CanvasContext& context,
                                 float value) noexcept -> float {
    return value * context.uiScale.Value();
}

[[nodiscard]] auto TextSize(const ui_theme::FontBinding& font, std::string_view text) noexcept
    -> dgui::Vec2;
[[nodiscard]] auto DrawText(dgui::Canvas& canvas, const ui_theme::FontBinding& font,
                            const dgui::Vec2& pos, dgui::Color color, std::string_view text)
    -> Result<void>;
[[nodiscard]] auto DrawClippedText(dgui::Canvas& canvas, const ui_theme::FontBinding& font,
                                   const dgui::Vec2& pos, dgui::Color color, std::string_view text,
                                   const dgui::Vec2& clipMin, const dgui::Vec2& clipMax)
    -> Result<void>;
[[nodiscard]] auto BadgeColors(const project_manager::CanvasContext& context,
                               project_manager::TagTone tone) noexcept
    -> std::array<dgui::Color, 3>;
[[nodiscard]] auto DrawIcon(const project_manager::CanvasContext& context,
                            ui_theme::EditorIconRole role, const dgui::Vec2& min,
                            const dgui::Vec2& max, dgui::Color tint) -> Result<void>;
[[nodiscard]] auto DrawControlFrame(const project_manager::CanvasContext& context,
                                    const dgui::Vec2& min, const dgui::Vec2& max, bool hovered,
                                    bool active) -> Result<void>;

} // namespace duct::editor::detail::controls
