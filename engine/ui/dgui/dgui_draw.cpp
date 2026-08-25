#include "engine/ui/dgui/dgui_draw.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/dgui/internal/dgui_context_internal.h"
#include "engine/ui/dgui/internal/dgui_native_font.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>

#include <cmath>
#include <string>

namespace duct::dgui {

namespace {

[[nodiscard]] auto IsFinite(float value) noexcept -> bool {
    return std::isfinite(value);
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

[[nodiscard]] auto IsFontRoleValid(ui_theme::UiFontRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < ui_theme::kUiFontRoleCount;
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

struct ResolvedFontBinding {
    ui_theme::UiFontBinding binding{};
    ImFont* nativeFont = nullptr;
};

[[nodiscard]] auto ValidateContext(const DguiContext& ctx) -> Result<void> {
    if (!ctx.IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI draw requires a DguiContext",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI draw requires a live ImGui context",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI draw requires an active ImGui window",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveFontBinding(const DguiContext& ctx, ui_theme::UiFontRole role,
                                      const char* owner) -> Result<ResolvedFontBinding> {
    if (!ctx.IsActive()) {
        return Result<ResolvedFontBinding>::Err(ErrorCode::InvalidData,
                                                std::string(owner) + ": DguiContext is unavailable",
                                                duct::ErrorSubsystem::Editor);
    }
    const auto* ui = detail::DguiContextAccess::DrawContext(ctx);
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<ResolvedFontBinding>::Err(ErrorCode::InvalidData,
                                                std::string(owner) + ": theme store is unavailable",
                                                duct::ErrorSubsystem::Editor);
    }
    const ui_theme::UiThemeRuntimeTokens* theme = ui->theme->Current();
    if (theme == nullptr) {
        return Result<ResolvedFontBinding>::Err(ErrorCode::InvalidData,
                                                std::string(owner) + ": theme store is empty",
                                                duct::ErrorSubsystem::Editor);
    }
    if (!IsFontRoleValid(role)) {
        return Result<ResolvedFontBinding>::Err(ErrorCode::InvalidData,
                                                std::string(owner) + ": font role out of range",
                                                duct::ErrorSubsystem::Editor);
    }

    const ui_theme::UiFontBinding binding = theme->fonts[static_cast<std::size_t>(role)];
    if (!binding.handle.IsValid()) {
        return Result<ResolvedFontBinding>::Err(ErrorCode::InvalidData,
                                                std::string(owner) + ": font handle is invalid",
                                                duct::ErrorSubsystem::Editor);
    }
    if (!IsFinite(binding.sizePx) || binding.sizePx <= 0.0F) {
        return Result<ResolvedFontBinding>::Err(ErrorCode::InvalidData,
                                                std::string(owner) + ": font size must be positive",
                                                duct::ErrorSubsystem::Editor);
    }
    auto nativeFont = detail::ResolveNativeFont(binding.handle, owner);
    if (nativeFont.IsErr()) {
        return Result<ResolvedFontBinding>::Err(std::move(nativeFont).TakeError());
    }
    return Result<ResolvedFontBinding>::Ok(ResolvedFontBinding{
        .binding = binding,
        .nativeFont = nativeFont.Unwrap(),
    });
}

[[nodiscard]] auto ValidateRect(DguiRect rect, const char* owner) -> Result<void> {
    if (!IsFiniteRect(rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + ": rect values must be finite",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!IsNonEmptyRect(rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + ": rect must be non-empty",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateRadius(float radius, const char* owner) -> Result<void> {
    if (!IsFinite(radius) || radius < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + ": radius must be finite and non-negative",
                                 duct::ErrorSubsystem::Editor);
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
    ScopedFontBinding(ImFont* nativeFont, float sizePx) { ImGui::PushFont(nativeFont, sizePx); }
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
        return Result<void>::Err(ErrorCode::InvalidData, "DrawSurface: surface role out of range",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!IsStrokeRoleValid(desc.stroke)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawSurface: stroke role out of range",
                                 duct::ErrorSubsystem::Editor);
    }

    const DguiRect rect = SnapRectToPixelGrid(desc.rect);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(ToImVec2(rect.min), ToImVec2(rect.max),
                            ToImColor(SurfaceColor(ctx.Style(), ResolveSurfaceRole(desc))),
                            desc.radius);
    const float border = ctx.Style().metrics.border;
    if (border > 0.0F) {
        drawList->AddRect(ToImVec2(rect.min), ToImVec2(rect.max),
                          ToImColor(StrokeColor(ctx.Style(), desc.stroke)), desc.radius, 0, border);
    }
    return Result<void>::Ok();
}

auto DrawThemeSurface(const DguiContext& ctx, const DguiRect& rect, ui_theme::UiColorRole fillRole,
                      ui_theme::UiColorRole strokeRole, float radius) -> Result<void> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validRect = ValidateRect(rect, "DrawThemeSurface");
    if (validRect.IsErr()) {
        return validRect;
    }
    auto validRadius = ValidateRadius(radius, "DrawThemeSurface");
    if (validRadius.IsErr()) {
        return validRadius;
    }
    const auto* ui = detail::DguiContextAccess::DrawContext(ctx);
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DrawThemeSurface requires an active theme",
                                 duct::ErrorSubsystem::Editor);
    }
    auto fill = ui_theme::TryColor(*ui->theme, fillRole);
    if (fill.IsErr()) {
        return duct::PropagateError(std::move(fill).TakeError(), "DrawThemeSurface fill");
    }
    auto stroke = ui_theme::TryColor(*ui->theme, strokeRole);
    if (stroke.IsErr()) {
        return duct::PropagateError(std::move(stroke).TakeError(), "DrawThemeSurface stroke");
    }
    const DguiRect snapped = SnapRectToPixelGrid(rect);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(ToImVec2(snapped.min), ToImVec2(snapped.max), ToImColor(fill.Unwrap()),
                            radius);
    if (ctx.Style().metrics.border > 0.0F) {
        drawList->AddRect(ToImVec2(snapped.min), ToImVec2(snapped.max), ToImColor(stroke.Unwrap()),
                          radius, 0, ctx.Style().metrics.border);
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
        return Result<void>::Err(ErrorCode::InvalidData, "DrawBorder: stroke role out of range",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!IsFinite(thickness) || thickness <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawBorder: thickness must be finite and positive",
                                 duct::ErrorSubsystem::Editor);
    }

    const DguiRect snapped = SnapRectToPixelGrid(rect);
    ImGui::GetWindowDrawList()->AddRect(ToImVec2(snapped.min), ToImVec2(snapped.max),
                                        ToImColor(StrokeColor(ctx.Style(), stroke)), radius, 0,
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
                                 "DrawVerticalAccent: stroke role out of range",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!IsFinite(width) || width <= 0.0F || width > rect.Width()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawVerticalAccent: width must fit inside rect",
                                 duct::ErrorSubsystem::Editor);
    }

    const DguiRect accent = SnapRectToPixelGrid(DguiRect{
        .min = rect.min,
        .max = DguiVec2{.x = rect.min.x + width, .y = rect.max.y},
    });
    ImGui::GetWindowDrawList()->AddRectFilled(ToImVec2(accent.min), ToImVec2(accent.max),
                                              ToImColor(StrokeColor(ctx.Style(), stroke)));
    return Result<void>::Ok();
}

auto MeasureText(const DguiContext& ctx, const char* text, ui_theme::UiFontRole fontRole)
    -> Result<DguiVec2> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return Result<DguiVec2>::Err(std::move(validContext).TakeError());
    }
    if (text == nullptr) {
        return Result<DguiVec2>::Err(ErrorCode::InvalidData, "MeasureText: text is null",
                                     duct::ErrorSubsystem::Editor);
    }
    auto binding = ResolveFontBinding(ctx, fontRole, "MeasureText");
    if (binding.IsErr()) {
        return Result<DguiVec2>::Err(std::move(binding).TakeError());
    }

    const auto resolved = binding.Unwrap();
    const ScopedFontBinding scopedFont{resolved.nativeFont, resolved.binding.sizePx};
    return Result<DguiVec2>::Ok(ToDguiVec2(ImGui::CalcTextSize(text)));
}

auto DrawTextClipped(const DguiContext& ctx, const DguiRect& rect, DguiTextRole role,
                     const char* text, DguiTextAlign align, ui_theme::UiFontRole fontRole)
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
        return Result<void>::Err(ErrorCode::InvalidData, "DrawTextClipped: text role out of range",
                                 duct::ErrorSubsystem::Editor);
    }
    if (text == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawTextClipped: text is null",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!IsTextAlignValid(align)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawTextClipped: align out of range",
                                 duct::ErrorSubsystem::Editor);
    }
    auto binding = ResolveFontBinding(ctx, fontRole, "DrawTextClipped");
    if (binding.IsErr()) {
        return Result<void>::Err(std::move(binding).TakeError());
    }

    const auto resolved = binding.Unwrap();
    const auto* ui = detail::DguiContextAccess::DrawContext(ctx);
    if (ui == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DrawTextClipped requires an active draw context",
                                 duct::ErrorSubsystem::Editor);
    }
    const float framebufferScale = ui->scale.framebufferScale;
    const DguiRect snapped = SnapRectToFramebufferPixelGrid(rect, framebufferScale);
    const ScopedFontBinding scopedFont{resolved.nativeFont, resolved.binding.sizePx};
    const ImVec2 textSize = ImGui::CalcTextSize(text);
    const float x =
        SnapToFramebufferPixel(TextXForAlign(snapped, textSize, align), framebufferScale);
    const float y = SnapToFramebufferPixel(snapped.min.y + (snapped.Height() - textSize.y) * 0.5F,
                                           framebufferScale);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->PushClipRect(ToImVec2(snapped.min), ToImVec2(snapped.max), true);
    drawList->AddText(ImVec2{x, y}, ToImColor(TextColor(ctx.Style(), role)), text);
    drawList->PopClipRect();
    return Result<void>::Ok();
}

auto DrawThemeTextClipped(const DguiContext& ctx, const DguiRect& rect,
                          ui_theme::UiColorRole colorRole, const char* text, DguiTextAlign align,
                          ui_theme::UiFontRole fontRole) -> Result<void> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validRect = ValidateRect(rect, "DrawThemeTextClipped");
    if (validRect.IsErr()) {
        return validRect;
    }
    if (text == nullptr || !IsTextAlignValid(align)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawThemeTextClipped: invalid text or alignment",
                                 duct::ErrorSubsystem::Editor);
    }
    const auto* ui = detail::DguiContextAccess::DrawContext(ctx);
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DrawThemeTextClipped requires an active theme",
                                 duct::ErrorSubsystem::Editor);
    }
    auto color = ui_theme::TryColor(*ui->theme, colorRole);
    if (color.IsErr()) {
        return duct::PropagateError(std::move(color).TakeError(), "DrawThemeTextClipped color");
    }
    auto binding = ResolveFontBinding(ctx, fontRole, "DrawThemeTextClipped");
    if (binding.IsErr()) {
        return Result<void>::Err(std::move(binding).TakeError());
    }
    const float framebufferScale = ui->scale.framebufferScale;
    const DguiRect snapped = SnapRectToFramebufferPixelGrid(rect, framebufferScale);
    const auto resolved = binding.Unwrap();
    const ScopedFontBinding scopedFont{resolved.nativeFont, resolved.binding.sizePx};
    const ImVec2 textSize = ImGui::CalcTextSize(text);
    const float x =
        SnapToFramebufferPixel(TextXForAlign(snapped, textSize, align), framebufferScale);
    const float y = SnapToFramebufferPixel(snapped.min.y + (snapped.Height() - textSize.y) * 0.5F,
                                           framebufferScale);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->PushClipRect(ToImVec2(snapped.min), ToImVec2(snapped.max), true);
    drawList->AddText(ImVec2{x, y}, ToImColor(color.Unwrap()), text);
    drawList->PopClipRect();
    return Result<void>::Ok();
}

auto DrawIcon(const DguiContext& ctx, ui_theme::EditorIconRole role, const DguiRect& rect,
              DguiTextRole tint) -> Result<void> {
    auto validContext = ValidateContext(ctx);
    if (validContext.IsErr()) {
        return validContext;
    }
    auto validRect = ValidateRect(rect, "DrawIcon");
    if (validRect.IsErr()) {
        return validRect;
    }
    const auto* ui = detail::DguiContextAccess::DrawContext(ctx);
    if (ui == nullptr || ui->icons == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawIcon: icon registry is unavailable",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!IsTextRoleValid(tint)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawIcon: tint role out of range",
                                 duct::ErrorSubsystem::Editor);
    }

    const float framebufferScale = ui->scale.framebufferScale;
    auto icon = ui->icons->Icon(role, ui->scale.fontRasterScale);
    if (icon.IsErr()) {
        return duct::PropagateError(std::move(icon).TakeError(), "DrawIcon: icon role unavailable");
    }

    const DguiRect snapped = SnapRectToFramebufferPixelGrid(rect, framebufferScale);
    const ui_runtime::UiIconDesc iconDesc = icon.Unwrap();
    ImGui::GetWindowDrawList()->AddImage(
        static_cast<ImTextureID>(iconDesc.texture.Pack()), ToImVec2(snapped.min),
        ToImVec2(snapped.max), ImVec2{iconDesc.uv.u0, iconDesc.uv.v0},
        ImVec2{iconDesc.uv.u1, iconDesc.uv.v1}, ToImColor(TextColor(ctx.Style(), tint)));
    return Result<void>::Ok();
}

} // namespace duct::dgui
