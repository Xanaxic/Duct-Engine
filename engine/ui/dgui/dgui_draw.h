#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_effects.h"
#include "engine/ui/dgui/dgui_visual_budget.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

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

[[nodiscard]] auto DrawBorder(const DguiContext& ctx, const DguiRect& rect, DguiStrokeRole stroke,
                              float radius, float thickness) -> Result<void>;

[[nodiscard]] auto DrawVerticalAccent(const DguiContext& ctx, const DguiRect& rect,
                                      DguiStrokeRole stroke, float width) -> Result<void>;

[[nodiscard]] auto
MeasureText(const DguiContext& ctx, const char* text,
            imgui_theme::EditorFontRole fontRole = imgui_theme::EditorFontRole::Ui)
    -> Result<DguiVec2>;

[[nodiscard]] auto
DrawTextClipped(const DguiContext& ctx, const DguiRect& rect, DguiTextRole role, const char* text,
                DguiTextAlign align,
                imgui_theme::EditorFontRole fontRole = imgui_theme::EditorFontRole::Ui)
    -> Result<void>;

[[nodiscard]] auto DrawIcon(const DguiContext& ctx, imgui_theme::EditorIconRole role,
                            const DguiRect& rect, DguiTextRole tint) -> Result<void>;

[[nodiscard]] auto DrawCheapShadow(const DguiContext& ctx, const DguiResolvedQuality& quality,
                                   const DguiCheapShadowDesc& desc) -> Result<void>;

[[nodiscard]] auto DrawGradientSurface(const DguiContext& ctx, const DguiResolvedQuality& quality,
                                       const DguiGradientSurfaceDesc& desc) -> Result<void>;

[[nodiscard]] auto DrawTextureShadow(const DguiContext& ctx, const DguiResolvedQuality& quality,
                                     const DguiTextureShadowDesc& desc) -> Result<void>;

[[nodiscard]] auto DrawNoiseOverlay(const DguiContext& ctx, const DguiResolvedQuality& quality,
                                    const DguiNoiseOverlayDesc& desc) -> Result<void>;

} // namespace duct::dgui
