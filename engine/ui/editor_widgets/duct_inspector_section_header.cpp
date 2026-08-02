#include "engine/ui/editor_widgets/duct_inspector_section_header.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace duct::editor_widgets {

namespace {

struct GradientRect {
    dgui::DguiRect rect{};
    dgui::DguiColor upperLeft = 0;
    dgui::DguiColor upperRight = 0;
    dgui::DguiColor lowerRight = 0;
    dgui::DguiColor lowerLeft = 0;
};

[[nodiscard]] auto IsFiniteRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.Width() > 0.0F && rect.Height() > 0.0F;
}

[[nodiscard]] auto WithAlpha(dgui::DguiColor color, std::uint8_t alpha) noexcept
    -> dgui::DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<dgui::DguiColor>(alpha) << 24U);
}

[[nodiscard]] auto ValidateDesc(const DuctInspectorSectionHeaderDesc& desc) -> Result<void> {
    if (!desc.id.IsValid() || desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctInspectorSectionHeader requires a stable id and label",
                                 ErrorSubsystem::Editor);
    }
    if (!IsFiniteRect(desc.rect) || !IsFiniteRect(desc.interactionClip) ||
        !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        desc.rect.Width() <= 6.0F * desc.uiScale || desc.rect.Height() < 24.0F * desc.uiScale) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DuctInspectorSectionHeader requires finite non-empty scaled geometry",
            ErrorSubsystem::Editor);
    }
    if (!desc.font.handle.IsValid() || !std::isfinite(desc.font.sizePx) ||
        desc.font.sizePx <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctInspectorSectionHeader requires a valid font binding",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawGradients(dgui::DguiCanvas& canvas,
                                 const std::array<GradientRect, 8>& gradients) -> Result<void> {
    for (const GradientRect& gradient : gradients) {
        auto drawn = canvas.AddRectFilledMultiColor(gradient.rect.min, gradient.rect.max,
                                                    gradient.upperLeft, gradient.upperRight,
                                                    gradient.lowerRight, gradient.lowerLeft);
        if (drawn.IsErr()) {
            return drawn;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SnapTextPosition(dgui::DguiVec2 position, float framebufferScale) noexcept
    -> dgui::DguiVec2 {
    if (std::isfinite(framebufferScale) && framebufferScale > 0.0F) {
        position.x = std::round(position.x * framebufferScale) / framebufferScale;
        position.y = std::round(position.y * framebufferScale) / framebufferScale;
    }
    return position;
}

} // namespace

auto DrawDuctInspectorSectionHeader(dgui::DguiCanvas& canvas,
                                    const DuctInspectorSectionHeaderDesc& desc)
    -> Result<DuctInspectorSectionHeaderResult> {
    auto valid = ValidateDesc(desc);
    if (valid.IsErr()) {
        return Result<DuctInspectorSectionHeaderResult>::Err(std::move(valid).TakeError());
    }

    const float scale = desc.uiScale;
    const auto scaled = [scale](float value) { return value * scale; };
    dgui::DguiInteractionResult interaction{};
    const dgui::DguiRect hitRect{
        .min = {.x = std::max(desc.rect.min.x, desc.interactionClip.min.x),
                .y = std::max(desc.rect.min.y, desc.interactionClip.min.y)},
        .max = {.x = std::min(desc.rect.max.x, desc.interactionClip.max.x),
                .y = std::min(desc.rect.max.y, desc.interactionClip.max.y)},
    };
    if (desc.interactionEnabled && IsFiniteRect(hitRect)) {
        auto hit = canvas.HitTarget({.id = desc.id, .rect = hitRect});
        if (hit.IsErr()) {
            return Result<DuctInspectorSectionHeaderResult>::Err(std::move(hit).TakeError());
        }
        interaction = hit.Unwrap();
    }

    const float headerX = desc.rect.min.x;
    const float headerY = desc.rect.min.y;
    const float headerRight = desc.rect.max.x;
    const float surfaceX = headerX + scaled(3.0F);
    const float surfaceY = headerY + scaled(1.5F);
    const float surfaceRight = headerRight - scaled(3.0F);
    const float surfaceBottom = surfaceY + scaled(24.0F);
    const dgui::DguiColor transparent = WithAlpha(desc.style.shadow, 0);
    const dgui::DguiColor shadow = desc.style.shadow;

    const std::array outerShadow{
        GradientRect{{.min = {surfaceX, surfaceY - scaled(3.0F)}, .max = {surfaceRight, surfaceY}},
                     transparent,
                     transparent,
                     shadow,
                     shadow},
        GradientRect{
            {.min = {surfaceX, surfaceBottom}, .max = {surfaceRight, surfaceBottom + scaled(3.0F)}},
            shadow,
            shadow,
            transparent,
            transparent},
        GradientRect{{.min = {headerX, surfaceY}, .max = {surfaceX, surfaceBottom}},
                     transparent,
                     shadow,
                     shadow,
                     transparent},
        GradientRect{{.min = {surfaceRight, surfaceY}, .max = {headerRight, surfaceBottom}},
                     shadow,
                     transparent,
                     transparent,
                     shadow},
        GradientRect{{.min = {headerX, surfaceY - scaled(3.0F)}, .max = {surfaceX, surfaceY}},
                     transparent,
                     transparent,
                     shadow,
                     transparent},
        GradientRect{
            {.min = {surfaceRight, surfaceY - scaled(3.0F)}, .max = {headerRight, surfaceY}},
            transparent,
            transparent,
            transparent,
            shadow},
        GradientRect{
            {.min = {headerX, surfaceBottom}, .max = {surfaceX, surfaceBottom + scaled(3.0F)}},
            transparent,
            shadow,
            transparent,
            transparent},
        GradientRect{{.min = {surfaceRight, surfaceBottom},
                      .max = {headerRight, surfaceBottom + scaled(3.0F)}},
                     shadow,
                     transparent,
                     transparent,
                     transparent},
    };
    auto outer = DrawGradients(canvas, outerShadow);
    if (outer.IsErr()) {
        return Result<DuctInspectorSectionHeaderResult>::Err(std::move(outer).TakeError());
    }

    const dgui::DguiColor surfaceTone =
        interaction.active ? desc.style.surfacePressed
                           : (interaction.hovered ? desc.style.surfaceHovered : desc.style.surface);
    auto surface =
        canvas.AddRectFilled({surfaceX, surfaceY}, {surfaceRight, surfaceBottom}, surfaceTone);
    if (surface.IsErr()) {
        return Result<DuctInspectorSectionHeaderResult>::Err(std::move(surface).TakeError());
    }

    const dgui::DguiColor transparentBorder = WithAlpha(desc.style.border, 0);
    const dgui::DguiColor innerGlow = WithAlpha(desc.style.border, 96);
    const float one = scaled(1.0F);
    const std::array innerEdges{
        GradientRect{
            {.min = {surfaceX + one, surfaceY}, .max = {surfaceRight - one, surfaceY + one}},
            innerGlow,
            innerGlow,
            transparentBorder,
            transparentBorder},
        GradientRect{{.min = {surfaceX + one, surfaceBottom - one},
                      .max = {surfaceRight - one, surfaceBottom}},
                     transparentBorder,
                     transparentBorder,
                     innerGlow,
                     innerGlow},
        GradientRect{
            {.min = {surfaceX, surfaceY + one}, .max = {surfaceX + one, surfaceBottom - one}},
            innerGlow,
            transparentBorder,
            transparentBorder,
            innerGlow},
        GradientRect{{.min = {surfaceRight - one, surfaceY + one},
                      .max = {surfaceRight, surfaceBottom - one}},
                     transparentBorder,
                     innerGlow,
                     innerGlow,
                     transparentBorder},
        GradientRect{{.min = {surfaceX, surfaceY}, .max = {surfaceX + one, surfaceY + one}},
                     innerGlow,
                     innerGlow,
                     transparentBorder,
                     innerGlow},
        GradientRect{{.min = {surfaceRight - one, surfaceY}, .max = {surfaceRight, surfaceY + one}},
                     innerGlow,
                     innerGlow,
                     innerGlow,
                     transparentBorder},
        GradientRect{
            {.min = {surfaceX, surfaceBottom - one}, .max = {surfaceX + one, surfaceBottom}},
            innerGlow,
            transparentBorder,
            innerGlow,
            innerGlow},
        GradientRect{{.min = {surfaceRight - one, surfaceBottom - one},
                      .max = {surfaceRight, surfaceBottom}},
                     transparentBorder,
                     innerGlow,
                     innerGlow,
                     innerGlow},
    };
    auto inner = DrawGradients(canvas, innerEdges);
    if (inner.IsErr()) {
        return Result<DuctInspectorSectionHeaderResult>::Err(std::move(inner).TakeError());
    }

    if (desc.expanded) {
        auto accent =
            canvas.AddRectFilled({.x = headerX + scaled(8.0F),
                                  .y = headerY + (desc.rect.Height() - scaled(10.0F)) * 0.5F},
                                 {.x = headerX + scaled(9.0F),
                                  .y = headerY + (desc.rect.Height() + scaled(10.0F)) * 0.5F},
                                 WithAlpha(desc.style.accent, 210));
        if (accent.IsErr()) {
            return Result<DuctInspectorSectionHeaderResult>::Err(std::move(accent).TakeError());
        }
    }

    const float chevronY = headerY + desc.rect.Height() * 0.5F;
    Result<void> firstChevron = Result<void>::Ok();
    Result<void> secondChevron = Result<void>::Ok();
    if (desc.expanded) {
        firstChevron = canvas.AddLine({headerX + scaled(14.0F), chevronY - scaled(2.0F)},
                                      {headerX + scaled(17.0F), chevronY + scaled(1.0F)},
                                      desc.style.textMuted, scaled(1.0F));
        secondChevron = canvas.AddLine({headerX + scaled(17.0F), chevronY + scaled(1.0F)},
                                       {headerX + scaled(20.0F), chevronY - scaled(2.0F)},
                                       desc.style.textMuted, scaled(1.0F));
    } else {
        firstChevron =
            canvas.AddLine({headerX + scaled(15.0F), chevronY - scaled(3.0F)},
                           {headerX + scaled(18.0F), chevronY}, desc.style.textMuted, scaled(1.0F));
        secondChevron = canvas.AddLine({headerX + scaled(18.0F), chevronY},
                                       {headerX + scaled(15.0F), chevronY + scaled(3.0F)},
                                       desc.style.textMuted, scaled(1.0F));
    }
    if (firstChevron.IsErr()) {
        return Result<DuctInspectorSectionHeaderResult>::Err(std::move(firstChevron).TakeError());
    }
    if (secondChevron.IsErr()) {
        return Result<DuctInspectorSectionHeaderResult>::Err(std::move(secondChevron).TakeError());
    }

    constexpr float kLabelSize = 12.0F;
    auto measured = canvas.MeasureText(desc.font, scaled(kLabelSize), desc.label);
    if (measured.IsErr()) {
        return Result<DuctInspectorSectionHeaderResult>::Err(std::move(measured).TakeError());
    }
    const dgui::DguiVec2 textPosition =
        SnapTextPosition({.x = headerX + scaled(29.0F),
                          .y = headerY + (desc.rect.Height() - measured.Unwrap().y) * 0.5F},
                         canvas.FramebufferScale());
    auto text =
        canvas.AddText(desc.font, scaled(kLabelSize), textPosition, desc.style.text, desc.label);
    if (text.IsErr()) {
        return Result<DuctInspectorSectionHeaderResult>::Err(std::move(text).TakeError());
    }

    return Result<DuctInspectorSectionHeaderResult>::Ok({
        .toggleRequested = interaction.pressed,
        .hovered = interaction.hovered,
        .active = interaction.active,
    });
}

} // namespace duct::editor_widgets
