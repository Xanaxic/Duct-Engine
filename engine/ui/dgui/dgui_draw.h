#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>

namespace duct::dgui {

enum class DguiTextAlign : std::uint8_t {
    Left,
    Center,
    Right,
};

struct DguiSurfaceDesc {
    DguiRect rect{};
    DguiSurfaceRole surface = DguiSurfaceRole::Panel;
    DguiStrokeRole stroke = DguiStrokeRole::Subtle;
    float radius = 0.0F;
    bool selected = false;
    bool elevated = false;
};

[[nodiscard]] auto DrawSurface(const DguiContext& ctx, const DguiSurfaceDesc& desc) -> Result<void>;

[[nodiscard]] auto DrawThemeSurface(const DguiContext& ctx, const DguiRect& rect,
                                    ui_theme::UiColorRole fillRole,
                                    ui_theme::UiColorRole strokeRole, float radius)
    -> Result<void>;

[[nodiscard]] auto DrawBorder(const DguiContext& ctx, const DguiRect& rect, DguiStrokeRole stroke,
                              float radius, float thickness) -> Result<void>;

[[nodiscard]] auto DrawVerticalAccent(const DguiContext& ctx, const DguiRect& rect,
                                      DguiStrokeRole stroke, float width) -> Result<void>;

[[nodiscard]] auto
MeasureText(const DguiContext& ctx, const char* text,
            ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Ui)
    -> Result<DguiVec2>;

[[nodiscard]] auto
DrawTextClipped(const DguiContext& ctx, const DguiRect& rect, DguiTextRole role, const char* text,
                DguiTextAlign align,
                ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Ui)
    -> Result<void>;

[[nodiscard]] auto DrawThemeTextClipped(
    const DguiContext& ctx, const DguiRect& rect, ui_theme::UiColorRole colorRole,
    const char* text, DguiTextAlign align,
    ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Ui) -> Result<void>;

[[nodiscard]] auto DrawIcon(const DguiContext& ctx, ui_theme::EditorIconRole role,
                            const DguiRect& rect, DguiTextRole tint) -> Result<void>;

} // namespace duct::dgui
