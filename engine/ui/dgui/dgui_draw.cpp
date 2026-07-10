#include "engine/ui/dgui/dgui_draw.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <imgui.h>

#include <cmath>
#include <string>

namespace duct::dgui {

namespace {

[[nodiscard]] auto IsFinite(float value) noexcept -> bool {
    return std::isfinite(value);
}

[[nodiscard]] auto IsFiniteRect(DguiRect rect) noexcept -> bool {
    return IsFinite(rect.min.x) && IsFinite(rect.min.y) && IsFinite(rect.max.x) &&
           IsFinite(rect.max.y);
}

[[nodiscard]] auto IsNonEmptyRect(DguiRect rect) noexcept -> bool {
    return rect.max.x > rect.min.x && rect.max.y > rect.min.y;
}

[[nodiscard]] auto IsSurfaceRoleValid(DguiSurfaceRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < kDguiSurfaceRoleCount;
}

[[nodiscard]] auto IsStrokeRoleValid(DguiStrokeRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < kDguiStrokeRoleCount;
}

[[nodiscard]] auto IsTextRoleValid(DguiTextRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < kDguiTextRoleCount;
}

[[nodiscard]] auto IsFontRoleValid(imgui_theme::EditorFontRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < imgui_theme::kEditorFontRoleCount;
}

[[nodiscard]] auto IsTextAlignValid(DguiTextAlign align) noexcept -> bool {
    switch (align) {
    case DguiTextAlign::Left:
    case DguiTextAlign::Center:
    case DguiTextAlign::Right:
        return true;
    }
    return false;
}

[[nodiscard]] auto ValidateContext(const DguiContext& ctx) -> Result<void> {
    if (ctx.ui == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI draw requires a DguiContext");
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI draw requires a live ImGui context");
    }
    if (ImGui::GetWindowDrawList() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI draw requires an active ImGui window");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveFontBinding(const DguiContext& ctx, imgui_theme::EditorFontRole role,
                                      const char* owner) -> Result<imgui_theme::EditorFontBinding> {
    if (ctx.ui == nullptr) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, std::string(owner) + ": DguiContext is unavailable");
    }
    if (ctx.ui->theme == nullptr) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, std::string(owner) + ": theme store is unavailable");
    }
    const imgui_theme::EditorThemeRuntimeTokens* theme = ctx.ui->theme->Current();
    if (theme == nullptr) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, std::string(owner) + ": theme store is empty");
    }
    if (!IsFontRoleValid(role)) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, std::string(owner) + ": font role out of range");
    }

    const imgui_theme::EditorFontBinding binding = theme->fonts[static_cast<std::size_t>(role)];
    if (binding.font == nullptr) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, std::string(owner) + ": font binding is null");
    }
    if (!IsFinite(binding.sizePx) || binding.sizePx <= 0.0F) {
        return Result<imgui_theme::EditorFontBinding>::Err(
            ErrorCode::InvalidData, std::string(owner) + ": font size must be positive");
    }
    return Result<imgui_theme::EditorFontBinding>::Ok(binding);
}

[[nodiscard]] auto ValidateRect(DguiRect rect, const char* owner) -> Result<void> {
    if (!IsFiniteRect(rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + ": rect values must be finite");
    }
    if (!IsNonEmptyRect(rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + ": rect must be non-empty");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateRadius(float radius, const char* owner) -> Result<void> {
    if (!IsFinite(radius) || radius < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + ": radius must be finite and non-negative");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ToImVec2(DguiVec2 value) noexcept -> ImVec2 {
    return ImVec2{value.x, value.y};
}

[[nodiscard]] auto ToDguiVec2(ImVec2 value) noexcept -> DguiVec2 {
    return DguiVec2{.x = value.x, .y = value.y};
}

[[nodiscard]] auto ToImColor(const math::float4& color) noexcept -> ImU32 {
    return ImGui::ColorConvertFloat4ToU32(ImVec4{color.x, color.y, color.z, color.w});
}

[[nodiscard]] auto SurfaceColor(const DguiStyle& style, DguiSurfaceRole role) noexcept
    -> math::float4 {
    return style.surfaces[static_cast<std::size_t>(role)];
}

[[nodiscard]] auto StrokeColor(const DguiStyle& style, DguiStrokeRole role) noexcept
    -> math::float4 {
    return style.strokes[static_cast<std::size_t>(role)];
}

[[nodiscard]] auto TextColor(const DguiStyle& style, DguiTextRole role) noexcept -> math::float4 {
    return style.texts[static_cast<std::size_t>(role)];
}

[[nodiscard]] auto ResolveSurfaceRole(const DguiSurfaceDesc& desc) noexcept -> DguiSurfaceRole {
    if (desc.selected) {
        return DguiSurfaceRole::CardSelected;
    }
    if (desc.elevated) {
        return DguiSurfaceRole::PanelRaised;
    }
    return desc.surface;
}

[[nodiscard]] auto TextXForAlign(DguiRect rect, const ImVec2& textSize,
                                 DguiTextAlign align) noexcept -> float {
    switch (align) {
    case DguiTextAlign::Left:
        return rect.min.x;
    case DguiTextAlign::Center:
        return rect.min.x + (rect.Width() - textSize.x) * 0.5F;
    case DguiTextAlign::Right:
        return rect.max.x - textSize.x;
    }
    return rect.min.x;
}

class ScopedFontBinding {
  public:
    explicit ScopedFontBinding(const imgui_theme::EditorFontBinding& binding) {
        ImGui::PushFont(binding.font, binding.sizePx);
    }
    ~ScopedFontBinding() { ImGui::PopFont(); }

    ScopedFontBinding(const ScopedFontBinding&) = delete;
    auto operator=(const ScopedFontBinding&) -> ScopedFontBinding& = delete;
    ScopedFontBinding(ScopedFontBinding&&) = delete;
    auto operator=(ScopedFontBinding&&) -> ScopedFontBinding& = delete;
};

} // namespace

auto DrawSurface(const DguiContext& ctx, const DguiSurfaceDesc& desc) -> Result<void> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validRect = ValidateRect(desc.rect, "DrawSurface");
    if (validRect.IsErr()) {
        return validRect;
    }
    auto validRadius = ValidateRadius(desc.radius, "DrawSurface");
    if (validRadius.IsErr()) {
        return validRadius;
    }
    if (!IsSurfaceRoleValid(desc.surface) || !IsSurfaceRoleValid(ResolveSurfaceRole(desc))) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawSurface: surface role out of range");
    }
    if (!IsStrokeRoleValid(desc.stroke)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawSurface: stroke role out of range");
    }

    const DguiRect rect = SnapRectToPixelGrid(desc.rect);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(ToImVec2(rect.min), ToImVec2(rect.max),
                            ToImColor(SurfaceColor(ctx.style, ResolveSurfaceRole(desc))),
                            desc.radius);
    const float border = ctx.style.metrics.border;
    if (border > 0.0F) {
        drawList->AddRect(ToImVec2(rect.min), ToImVec2(rect.max),
                          ToImColor(StrokeColor(ctx.style, desc.stroke)), desc.radius, 0, border);
    }
    return Result<void>::Ok();
}

auto DrawBorder(const DguiContext& ctx, const DguiRect& rect, DguiStrokeRole stroke, float radius,
                float thickness) -> Result<void> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validRect = ValidateRect(rect, "DrawBorder");
    if (validRect.IsErr()) {
        return validRect;
    }
    auto validRadius = ValidateRadius(radius, "DrawBorder");
    if (validRadius.IsErr()) {
        return validRadius;
    }
    if (!IsStrokeRoleValid(stroke)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawBorder: stroke role out of range");
    }
    if (!IsFinite(thickness) || thickness <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawBorder: thickness must be finite and positive");
    }

    const DguiRect snapped = SnapRectToPixelGrid(rect);
    ImGui::GetWindowDrawList()->AddRect(ToImVec2(snapped.min), ToImVec2(snapped.max),
                                        ToImColor(StrokeColor(ctx.style, stroke)), radius, 0,
                                        thickness);
    return Result<void>::Ok();
}

auto DrawVerticalAccent(const DguiContext& ctx, const DguiRect& rect, DguiStrokeRole stroke,
                        float width) -> Result<void> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validRect = ValidateRect(rect, "DrawVerticalAccent");
    if (validRect.IsErr()) {
        return validRect;
    }
    if (!IsStrokeRoleValid(stroke)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawVerticalAccent: stroke role out of range");
    }
    if (!IsFinite(width) || width <= 0.0F || width > rect.Width()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawVerticalAccent: width must fit inside rect");
    }

    const DguiRect accent = SnapRectToPixelGrid(DguiRect{
        .min = rect.min,
        .max = DguiVec2{.x = rect.min.x + width, .y = rect.max.y},
    });
    ImGui::GetWindowDrawList()->AddRectFilled(ToImVec2(accent.min), ToImVec2(accent.max),
                                              ToImColor(StrokeColor(ctx.style, stroke)));
    return Result<void>::Ok();
}

auto MeasureText(const DguiContext& ctx, const char* text, imgui_theme::EditorFontRole fontRole)
    -> Result<DguiVec2> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return Result<DguiVec2>::Err(validContext.GetError(),
                                     std::string(validContext.GetMessage()));
    }
    if (text == nullptr) {
        return Result<DguiVec2>::Err(ErrorCode::InvalidData, "MeasureText: text is null");
    }
    auto binding = ResolveFontBinding(ctx, fontRole, "MeasureText");
    if (binding.IsErr()) {
        return Result<DguiVec2>::Err(binding.GetError(), std::string(binding.GetMessage()));
    }

    const ScopedFontBinding scopedFont{binding.Unwrap()};
    return Result<DguiVec2>::Ok(ToDguiVec2(ImGui::CalcTextSize(text)));
}

auto DrawTextClipped(const DguiContext& ctx, const DguiRect& rect, DguiTextRole role,
                     const char* text, DguiTextAlign align, imgui_theme::EditorFontRole fontRole)
    -> Result<void> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validRect = ValidateRect(rect, "DrawTextClipped");
    if (validRect.IsErr()) {
        return validRect;
    }
    if (!IsTextRoleValid(role)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawTextClipped: text role out of range");
    }
    if (text == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawTextClipped: text is null");
    }
    if (!IsTextAlignValid(align)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawTextClipped: align out of range");
    }
    auto binding = ResolveFontBinding(ctx, fontRole, "DrawTextClipped");
    if (binding.IsErr()) {
        return Result<void>::Err(binding.GetError(), std::string(binding.GetMessage()));
    }

    const DguiRect snapped = SnapRectToPixelGrid(rect);
    const ScopedFontBinding scopedFont{binding.Unwrap()};
    const ImVec2 textSize = ImGui::CalcTextSize(text);
    const float x = SnapToPixel(TextXForAlign(snapped, textSize, align));
    const float y = SnapToPixel(snapped.min.y + (snapped.Height() - textSize.y) * 0.5F);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->PushClipRect(ToImVec2(snapped.min), ToImVec2(snapped.max), true);
    drawList->AddText(ImVec2{x, y}, ToImColor(TextColor(ctx.style, role)), text);
    drawList->PopClipRect();
    return Result<void>::Ok();
}

auto DrawIcon(const DguiContext& ctx, imgui_theme::EditorIconRole role, const DguiRect& rect,
              DguiTextRole tint) -> Result<void> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validRect = ValidateRect(rect, "DrawIcon");
    if (validRect.IsErr()) {
        return validRect;
    }
    if (ctx.ui->icons == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawIcon: icon registry is unavailable");
    }
    if (!IsTextRoleValid(tint)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawIcon: tint role out of range");
    }

    auto icon = ctx.ui->icons->Icon(role);
    if (icon.IsErr()) {
        return Result<void>::Err(icon.GetError(), "DrawIcon: icon role unavailable: " +
                                                      std::string(icon.GetMessage()));
    }

    const DguiRect snapped = SnapRectToPixelGrid(rect);
    const ui_runtime::UiIconDesc iconDesc = icon.Unwrap();
    ImGui::GetWindowDrawList()->AddImage(
        static_cast<ImTextureID>(iconDesc.textureId), ToImVec2(snapped.min), ToImVec2(snapped.max),
        ImVec2{iconDesc.uv.u0, iconDesc.uv.v0}, ImVec2{iconDesc.uv.u1, iconDesc.uv.v1},
        ToImColor(TextColor(ctx.style, tint)));
    return Result<void>::Ok();
}

auto DrawCheapShadow(const DguiContext& ctx, const DguiResolvedQuality& quality,
                     const DguiCheapShadowDesc& desc) -> Result<void> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validDesc = ValidateDguiCheapShadowDesc(desc);
    if (validDesc.IsErr()) {
        return validDesc;
    }
    if (!quality.cheapShadow) {
        return Result<void>::Ok();
    }

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const DguiRect rect = SnapRectToPixelGrid(desc.screenRect);
    const int layers = desc.layers;
    for (int layer = layers; layer >= 1; --layer) {
        const float t = static_cast<float>(layer) / static_cast<float>(layers);
        const float spread = desc.spread * t;
        math::float4 color = StrokeColor(ctx.style, desc.color);
        color.w *= desc.opacity * (1.0F - t * 0.65F);
        drawList->AddRectFilled(
            ImVec2{rect.min.x + desc.offset.x - spread, rect.min.y + desc.offset.y - spread},
            ImVec2{rect.max.x + desc.offset.x + spread, rect.max.y + desc.offset.y + spread},
            ToImColor(color), desc.radius + spread);
    }
    return Result<void>::Ok();
}

auto DrawGradientSurface(const DguiContext& ctx, const DguiResolvedQuality& quality,
                         const DguiGradientSurfaceDesc& desc) -> Result<void> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validDesc = ValidateDguiGradientSurfaceDesc(desc);
    if (validDesc.IsErr()) {
        return validDesc;
    }
    if (!quality.gradient) {
        return Result<void>::Ok();
    }
    if (!IsSurfaceRoleValid(desc.top) || !IsSurfaceRoleValid(desc.bottom)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawGradientSurface: surface role out of range");
    }

    const DguiRect rect = SnapRectToPixelGrid(desc.screenRect);
    const ImU32 top = ToImColor(SurfaceColor(ctx.style, desc.top));
    const ImU32 bottom = ToImColor(SurfaceColor(ctx.style, desc.bottom));
    ImGui::GetWindowDrawList()->AddRectFilledMultiColor(ToImVec2(rect.min), ToImVec2(rect.max), top,
                                                        top, bottom, bottom);
    return Result<void>::Ok();
}

auto DrawTextureShadow(const DguiContext& ctx, const DguiResolvedQuality& quality,
                       const DguiTextureShadowDesc& desc) -> Result<void> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validDesc = ValidateDguiTextureShadowDesc(desc);
    if (validDesc.IsErr()) {
        return validDesc;
    }
    if (!quality.textureShadow) {
        return Result<void>::Ok();
    }
    if (ctx.ui->effectTextures == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawTextureShadow: effect texture catalog is unavailable");
    }
    if (!IsTextRoleValid(desc.tint)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawTextureShadow: tint role out of range");
    }

    auto texture = ctx.ui->effectTextures->Texture(ui_runtime::UiTextureRole::ShadowAtlas);
    if (texture.IsErr()) {
        return Result<void>::Err(texture.GetError(),
                                 "DrawTextureShadow: shadow atlas unavailable: " +
                                     std::string(texture.GetMessage()));
    }

    const DguiRect rect = SnapRectToPixelGrid(DguiRect{
        .min =
            DguiVec2{
                .x = desc.screenRect.min.x + desc.offset.x - desc.spread,
                .y = desc.screenRect.min.y + desc.offset.y - desc.spread,
            },
        .max =
            DguiVec2{
                .x = desc.screenRect.max.x + desc.offset.x + desc.spread,
                .y = desc.screenRect.max.y + desc.offset.y + desc.spread,
            },
    });
    math::float4 tint = TextColor(ctx.style, desc.tint);
    tint.w *= desc.opacity;
    const ui_runtime::UiEffectTextureView shadow = texture.Unwrap();
    ImGui::GetWindowDrawList()->AddImageQuad(
        static_cast<ImTextureID>(shadow.textureId), ToImVec2(rect.min),
        ImVec2{rect.max.x, rect.min.y}, ToImVec2(rect.max), ImVec2{rect.min.x, rect.max.y},
        ImVec2{0.0F, 0.0F}, ImVec2{1.0F, 0.0F}, ImVec2{1.0F, 1.0F}, ImVec2{0.0F, 1.0F},
        ToImColor(tint));
    return Result<void>::Ok();
}

auto DrawNoiseOverlay(const DguiContext& ctx, const DguiResolvedQuality& quality,
                      const DguiNoiseOverlayDesc& desc) -> Result<void> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validDesc = ValidateDguiNoiseOverlayDesc(desc);
    if (validDesc.IsErr()) {
        return validDesc;
    }
    if (!quality.noiseTexture) {
        return Result<void>::Ok();
    }
    if (ctx.ui->effectTextures == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawNoiseOverlay: effect texture catalog is unavailable");
    }
    if (!IsTextRoleValid(desc.tint)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawNoiseOverlay: tint role out of range");
    }

    auto texture = ctx.ui->effectTextures->Texture(ui_runtime::UiTextureRole::NoiseAtlas);
    if (texture.IsErr()) {
        return Result<void>::Err(texture.GetError(), "DrawNoiseOverlay: noise atlas unavailable: " +
                                                         std::string(texture.GetMessage()));
    }

    const DguiRect rect = SnapRectToPixelGrid(desc.screenRect);
    math::float4 tint = TextColor(ctx.style, desc.tint);
    tint.w *= desc.opacity;
    const ui_runtime::UiEffectTextureView noise = texture.Unwrap();
    ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(noise.textureId),
                                         ToImVec2(rect.min), ToImVec2(rect.max), ImVec2{0.0F, 0.0F},
                                         ImVec2{1.0F, 1.0F}, ToImColor(tint));
    return Result<void>::Ok();
}

} // namespace duct::dgui
