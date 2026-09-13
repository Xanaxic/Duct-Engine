#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>

namespace duct::dgui {

enum class TextAlign : std::uint8_t {
    Left,
    Center,
    Right,
};

struct SurfaceDesc {
    Rect rect{};
    SurfaceRole surface = SurfaceRole::Panel;
    StrokeRole stroke = StrokeRole::Subtle;
    float radius = 0.0F;
    bool selected = false;
    bool elevated = false;
};

[[nodiscard]] auto DrawSurface(const Context& ctx, const SurfaceDesc& desc) -> Result<void>;

[[nodiscard]] auto DrawThemeSurface(const Context& ctx, const Rect& rect,
                                    ui_theme::ColorRole fillRole, ui_theme::ColorRole strokeRole,
                                    float radius) -> Result<void>;

[[nodiscard]] auto DrawBorder(const Context& ctx, const Rect& rect, StrokeRole stroke, float radius,
                              float thickness) -> Result<void>;

[[nodiscard]] auto DrawVerticalAccent(const Context& ctx, const Rect& rect, StrokeRole stroke,
                                      float width) -> Result<void>;

[[nodiscard]] auto MeasureText(const Context& ctx, const char* text,
                               ui_theme::FontRole fontRole = ui_theme::FontRole::Ui)
    -> Result<Vec2>;

[[nodiscard]] auto DrawTextClipped(const Context& ctx, const Rect& rect, TextRole role,
                                   const char* text, TextAlign align,
                                   ui_theme::FontRole fontRole = ui_theme::FontRole::Ui)
    -> Result<void>;

[[nodiscard]] auto DrawThemeTextClipped(const Context& ctx, const Rect& rect,
                                        ui_theme::ColorRole colorRole, const char* text,
                                        TextAlign align,
                                        ui_theme::FontRole fontRole = ui_theme::FontRole::Ui)
    -> Result<void>;

[[nodiscard]] auto DrawIcon(const Context& ctx, ui_theme::EditorIconRole role, const Rect& rect,
                            TextRole tint) -> Result<void>;

} // namespace duct::dgui
