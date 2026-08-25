#include "engine/ui/dgui/dgui_widgets.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/dgui/internal/dgui_context_internal.h"
#include "engine/ui/dgui/internal/dgui_native_interaction.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>

#include <cmath>
#include <string>

namespace duct::dgui {

namespace detail {

auto RecordWidgetSemanticTarget(const DguiContext& context, std::string_view id,
                                DguiRect logicalRect) -> Result<void> {
    return context.RecordSemanticTarget(id, DguiSemanticTargetKind::HitTarget, logicalRect);
}

} // namespace detail

auto ResolveDguiButtonInteractionState(const DguiInteractionResult& interaction, bool disabled,
                                       bool selected,
                                       DguiButtonInteractionState forcedState) noexcept
    -> DguiButtonInteractionState {
    if (disabled) {
        return DguiButtonInteractionState::Disabled;
    }
    if (forcedState != DguiButtonInteractionState::Idle) {
        return forcedState;
    }
    if (interaction.active) {
        return DguiButtonInteractionState::Pressed;
    }
    if (interaction.hovered) {
        return DguiButtonInteractionState::Hovered;
    }
    if (selected) {
        return DguiButtonInteractionState::Selected;
    }
    return DguiButtonInteractionState::Idle;
}

namespace {

struct ButtonRoles {
    DguiSurfaceRole surface = DguiSurfaceRole::Control;
    DguiSurfaceRole hoverSurface = DguiSurfaceRole::ControlHover;
    DguiSurfaceRole pressedSurface = DguiSurfaceRole::ControlActive;
    DguiStrokeRole stroke = DguiStrokeRole::Subtle;
    DguiTextRole text = DguiTextRole::Primary;
};

[[nodiscard]] auto IsFinite(float value) noexcept -> bool {
    return std::isfinite(value);
}

[[nodiscard]] auto ValidateContext(const DguiContext& ctx, const char* owner) -> Result<void> {
    if (!ctx.IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a DguiContext",
                                 duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a live ImGui context",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires an active ImGui window",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateLabel(const char* label, const char* owner) -> Result<void> {
    if (label == nullptr || label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a stable label",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateId(DguiId id, const char* owner) -> Result<void> {
    if (!id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a stable DguiId",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateSize(float width, float height, const char* owner) -> Result<void> {
    if (!IsFinite(width) || !IsFinite(height) || width < 0.0F || height < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " size must be finite and non-negative",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateButtonVariant(DguiButtonVariant variant) -> Result<void> {
    switch (variant) {
    case DguiButtonVariant::Primary:
    case DguiButtonVariant::Secondary:
    case DguiButtonVariant::Danger:
    case DguiButtonVariant::DangerSolid:
    case DguiButtonVariant::Ghost:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DGUI button variant is invalid",
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto ValidateButtonIcon(const DguiContext& ctx, const DguiButtonDesc& desc,
                                      bool requireIcon) -> Result<void> {
    if (!requireIcon && !desc.hasIcon) {
        return Result<void>::Ok();
    }
    if (!ctx.IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI button requires a DguiContext",
                                 duct::ErrorSubsystem::Editor);
    }
    const auto* ui = detail::DguiContextAccess::DrawContext(ctx);
    if (ui == nullptr || ui->icons == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI button icon registry is unavailable",
                                 duct::ErrorSubsystem::Editor);
    }

    auto icon = ui->icons->Icon(desc.iconRole, ui->scale.fontRasterScale);
    if (icon.IsErr()) {
        return duct::PropagateError(std::move(icon).TakeError(),
                                    "DGUI button icon role unavailable");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateForcedState(DguiButtonInteractionState state) -> Result<void> {
    switch (state) {
    case DguiButtonInteractionState::Idle:
    case DguiButtonInteractionState::Hovered:
    case DguiButtonInteractionState::Pressed:
    case DguiButtonInteractionState::Disabled:
    case DguiButtonInteractionState::Selected:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DGUI button interaction state is invalid",
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto RolesFor(DguiButtonVariant variant, bool disabled, bool selected) noexcept
    -> ButtonRoles {
    if (disabled) {
        return ButtonRoles{
            .surface = DguiSurfaceRole::PanelAlt,
            .hoverSurface = DguiSurfaceRole::PanelAlt,
            .pressedSurface = DguiSurfaceRole::PanelAlt,
            .stroke = selected ? DguiStrokeRole::Accent : DguiStrokeRole::Subtle,
            .text = DguiTextRole::Disabled,
        };
    }
    if (selected) {
        return ButtonRoles{
            .surface = DguiSurfaceRole::CardSelected,
            .hoverSurface = DguiSurfaceRole::CardSelected,
            .pressedSurface = DguiSurfaceRole::CardSelected,
            .stroke = DguiStrokeRole::Accent,
            .text = DguiTextRole::Primary,
        };
    }

    switch (variant) {
    case DguiButtonVariant::Primary:
        return ButtonRoles{
            .surface = DguiSurfaceRole::Accent,
            .hoverSurface = DguiSurfaceRole::AccentHover,
            .pressedSurface = DguiSurfaceRole::AccentActive,
            .stroke = DguiStrokeRole::Accent,
            .text = DguiTextRole::OnAccent,
        };
    case DguiButtonVariant::Danger:
        return ButtonRoles{
            .surface = DguiSurfaceRole::Control,
            .hoverSurface = DguiSurfaceRole::ControlHover,
            .pressedSurface = DguiSurfaceRole::ControlActive,
            .stroke = DguiStrokeRole::Danger,
            .text = DguiTextRole::Danger,
        };
    case DguiButtonVariant::DangerSolid:
        return ButtonRoles{
            .surface = DguiSurfaceRole::Danger,
            .hoverSurface = DguiSurfaceRole::DangerHover,
            .pressedSurface = DguiSurfaceRole::DangerActive,
            .stroke = DguiStrokeRole::Danger,
            .text = DguiTextRole::OnAccent,
        };
    case DguiButtonVariant::Ghost:
        return ButtonRoles{
            .surface = DguiSurfaceRole::Transparent,
            .hoverSurface = DguiSurfaceRole::ControlHover,
            .pressedSurface = DguiSurfaceRole::ControlActive,
            .stroke = DguiStrokeRole::Transparent,
            .text = DguiTextRole::Secondary,
        };
    case DguiButtonVariant::Secondary:
        break;
    }
    return ButtonRoles{};
}

[[nodiscard]] auto ToRect(const ImVec2& min, const ImVec2& max) noexcept -> DguiRect {
    return DguiRect{
        .min = DguiVec2{.x = min.x, .y = min.y},
        .max = DguiVec2{.x = max.x, .y = max.y},
    };
}

[[nodiscard]] auto RectLeft(DguiRect rect, float width) noexcept -> DguiRect {
    return DguiRect{
        .min = rect.min,
        .max = DguiVec2{.x = rect.min.x + width, .y = rect.max.y},
    };
}

[[nodiscard]] auto RectAfterX(DguiRect rect, float minX) noexcept -> DguiRect {
    return DguiRect{
        .min = DguiVec2{.x = minX, .y = rect.min.y},
        .max = rect.max,
    };
}

[[nodiscard]] auto SurfaceForInteraction(const ButtonRoles& roles,
                                         DguiButtonInteractionState state) noexcept
    -> DguiSurfaceRole {
    switch (state) {
    case DguiButtonInteractionState::Hovered:
        return roles.hoverSurface;
    case DguiButtonInteractionState::Pressed:
        return roles.pressedSurface;
    case DguiButtonInteractionState::Selected:
        return DguiSurfaceRole::CardSelected;
    case DguiButtonInteractionState::Disabled:
    case DguiButtonInteractionState::Idle:
        break;
    }
    return roles.surface;
}

[[nodiscard]] auto DrawButtonLike(const DguiContext& ctx, const DguiButtonDesc& desc,
                                  bool requireIcon, bool includeText) -> Result<DguiButtonResult> {
    auto validVariant = ValidateButtonVariant(desc.variant);
    if (validVariant.IsErr()) {
        return Result<DguiButtonResult>::Err(std::move(validVariant).TakeError());
    }
    auto validState = ValidateForcedState(desc.forcedState);
    if (validState.IsErr()) {
        return Result<DguiButtonResult>::Err(std::move(validState).TakeError());
    }
    auto validLabel = ValidateLabel(desc.label, "DGUI button");
    if (validLabel.IsErr()) {
        return Result<DguiButtonResult>::Err(std::move(validLabel).TakeError());
    }
    auto validId = ValidateId(desc.id, "DGUI button");
    if (validId.IsErr()) {
        return Result<DguiButtonResult>::Err(std::move(validId).TakeError());
    }
    auto validSize = ValidateSize(desc.width, desc.height, "DGUI button");
    if (validSize.IsErr()) {
        return Result<DguiButtonResult>::Err(std::move(validSize).TakeError());
    }
    if (!IsFinite(desc.iconSize) || desc.iconSize < 0.0F || !IsFinite(desc.iconOffsetX) ||
        !IsFinite(desc.labelOffsetX) ||
        ((desc.iconOffsetX >= 0.0F) != (desc.labelOffsetX >= 0.0F)) ||
        ((desc.iconOffsetX >= 0.0F || desc.labelOffsetX >= 0.0F) &&
         (!includeText || (!requireIcon && !desc.hasIcon)))) {
        return Result<DguiButtonResult>::Err(
            ErrorCode::InvalidData,
            "DGUI button custom content offsets require icon and text positions",
            duct::ErrorSubsystem::Editor);
    }
    auto validIcon = ValidateButtonIcon(ctx, desc, requireIcon);
    if (validIcon.IsErr()) {
        return Result<DguiButtonResult>::Err(std::move(validIcon).TakeError());
    }
    auto validContext = ValidateContext(ctx, "DGUI button");
    if (validContext.IsErr()) {
        return Result<DguiButtonResult>::Err(std::move(validContext).TakeError());
    }

    const float pad = ctx.Style().metrics.padSm;
    const float defaultHeight = ctx.Style().metrics.controlHeight;
    float textWidth = 0.0F;
    if (includeText) {
        auto textSize = MeasureText(ctx, desc.label, desc.fontRole);
        if (textSize.IsErr()) {
            return Result<DguiButtonResult>::Err(std::move(textSize).TakeError());
        }
        textWidth = textSize.Unwrap().x;
    }
    const float iconSize = requireIcon || desc.hasIcon
                               ? (desc.iconSize > 0.0F ? desc.iconSize : defaultHeight - pad * 2.0F)
                               : 0.0F;
    const float contentWidth =
        textWidth + iconSize + ((textWidth > 0.0F && iconSize > 0.0F) ? pad : 0.0F);
    const ImVec2 size{
        desc.width > 0.0F ? desc.width : contentWidth + pad * 2.0F,
        desc.height > 0.0F ? desc.height : defaultHeight,
    };

    DguiDisabledScope disabledScope;
    if (desc.disabled) {
        auto disabled = DguiDisabledScope::Begin(ctx);
        if (disabled.IsErr()) {
            return Result<DguiButtonResult>::Err(std::move(disabled).TakeError());
        }
        disabledScope = std::move(disabled).Unwrap();
    }
    auto idScope = DguiIdScope::Begin(ctx, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiButtonResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();
    const DguiInteractionResult item =
        detail::SubmitNativeInvisibleButton("##dgui.button", size.x, size.y, desc.disabled);
    const DguiButtonInteractionState interaction =
        ResolveDguiButtonInteractionState(item, desc.disabled, desc.selected, desc.forcedState);
    auto closed = scope.End();
    if (closed.IsErr()) {
        return Result<DguiButtonResult>::Err(std::move(closed).TakeError());
    }
    if (disabledScope.IsActive()) {
        auto enabled = disabledScope.End();
        if (enabled.IsErr()) {
            return Result<DguiButtonResult>::Err(std::move(enabled).TakeError());
        }
    }

    const DguiRect rect = ToRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    auto semanticTarget = detail::RecordWidgetSemanticTarget(ctx, desc.id.value, rect);
    if (semanticTarget.IsErr()) {
        return Result<DguiButtonResult>::Err(std::move(semanticTarget).TakeError());
    }
    const ButtonRoles roles = RolesFor(desc.variant, desc.disabled, desc.selected);
    auto surface = DrawSurface(ctx, DguiSurfaceDesc{
                                        .rect = rect,
                                        .surface = SurfaceForInteraction(roles, interaction),
                                        .stroke = roles.stroke,
                                        .radius = ctx.Style().metrics.radiusSm,
                                        .selected = desc.selected,
                                    });
    if (surface.IsErr()) {
        return Result<DguiButtonResult>::Err(std::move(surface).TakeError());
    }

    const bool hasCustomContentOffsets = desc.iconOffsetX >= 0.0F;
    DguiRect textRect = InsetRect(rect, pad, 0.0F);
    if (requireIcon || desc.hasIcon) {
        const float iconEdge = iconSize > 1.0F ? iconSize : 1.0F;
        DguiRect iconRect{};
        if (hasCustomContentOffsets) {
            const float iconY = rect.min.y + (rect.Height() - iconEdge) * 0.5F;
            iconRect = {
                .min = {.x = rect.min.x + desc.iconOffsetX, .y = iconY},
                .max = {.x = rect.min.x + desc.iconOffsetX + iconEdge, .y = iconY + iconEdge},
            };
        } else if (requireIcon && !includeText) {
            const float iconX = rect.min.x + (rect.Width() - iconEdge) * 0.5F;
            const float iconY = rect.min.y + (rect.Height() - iconEdge) * 0.5F;
            iconRect = {
                .min = {.x = iconX, .y = iconY},
                .max = {.x = iconX + iconEdge, .y = iconY + iconEdge},
            };
        } else {
            iconRect = RectLeft(InsetRect(rect, pad, pad), iconEdge);
        }
        auto icon = DrawIcon(ctx, desc.iconRole, iconRect, roles.text);
        if (icon.IsErr()) {
            return Result<DguiButtonResult>::Err(std::move(icon).TakeError());
        }
        textRect = hasCustomContentOffsets
                       ? DguiRect{.min = {.x = rect.min.x + desc.labelOffsetX, .y = rect.min.y},
                                  .max = {.x = rect.max.x - pad, .y = rect.max.y}}
                       : RectAfterX(textRect, iconRect.max.x + pad);
    }

    if (includeText) {
        auto text = DrawTextClipped(
            ctx, textRect, roles.text, desc.label,
            hasCustomContentOffsets ? DguiTextAlign::Left : DguiTextAlign::Center, desc.fontRole);
        if (text.IsErr()) {
            return Result<DguiButtonResult>::Err(std::move(text).TakeError());
        }
    }

    return Result<DguiButtonResult>::Ok(DguiButtonResult{
        .interaction = item,
        .interactionState = interaction,
    });
}

} // namespace

auto Button(const DguiContext& ctx, const DguiButtonDesc& desc) -> Result<DguiButtonResult> {
    return DrawButtonLike(ctx, desc, desc.hasIcon, true);
}

auto IconButton(const DguiContext& ctx, const DguiButtonDesc& desc) -> Result<DguiButtonResult> {
    return DrawButtonLike(ctx, desc, true, false);
}

} // namespace duct::dgui
