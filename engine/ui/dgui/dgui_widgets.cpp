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

auto RecordWidgetSemanticTarget(const Context& context, std::string_view id,
                                Rect logicalRect) -> Result<void> {
    return context.RecordSemanticTarget(id, SemanticTargetKind::HitTarget, logicalRect);
}

} // namespace detail

auto ResolveButtonInteractionState(const InteractionResult& interaction, bool disabled,
                                       bool selected,
                                       ButtonInteractionState forcedState) noexcept
    -> ButtonInteractionState {
    if (disabled) {
        return ButtonInteractionState::Disabled;
    }
    if (forcedState != ButtonInteractionState::Idle) {
        return forcedState;
    }
    if (interaction.active) {
        return ButtonInteractionState::Pressed;
    }
    if (interaction.hovered) {
        return ButtonInteractionState::Hovered;
    }
    if (selected) {
        return ButtonInteractionState::Selected;
    }
    return ButtonInteractionState::Idle;
}

namespace {

struct ButtonRoles {
    SurfaceRole surface = SurfaceRole::Control;
    SurfaceRole hoverSurface = SurfaceRole::ControlHover;
    SurfaceRole pressedSurface = SurfaceRole::ControlActive;
    StrokeRole stroke = StrokeRole::Subtle;
    TextRole text = TextRole::Primary;
};

[[nodiscard]] auto IsFinite(float value) noexcept -> bool {
    return std::isfinite(value);
}

[[nodiscard]] auto ValidateContext(const Context& ctx, const char* owner) -> Result<void> {
    if (!ctx.IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a Context",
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

[[nodiscard]] auto ValidateId(Id id, const char* owner) -> Result<void> {
    if (!id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a stable Id",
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

[[nodiscard]] auto ValidateButtonVariant(ButtonVariant variant) -> Result<void> {
    switch (variant) {
    case ButtonVariant::Primary:
    case ButtonVariant::Secondary:
    case ButtonVariant::Danger:
    case ButtonVariant::DangerSolid:
    case ButtonVariant::Ghost:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DGUI button variant is invalid",
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto ValidateButtonIcon(const Context& ctx, const ButtonDesc& desc,
                                      bool requireIcon) -> Result<void> {
    if (!requireIcon && !desc.hasIcon) {
        return Result<void>::Ok();
    }
    if (!ctx.IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI button requires a Context",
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

[[nodiscard]] auto ValidateForcedState(ButtonInteractionState state) -> Result<void> {
    switch (state) {
    case ButtonInteractionState::Idle:
    case ButtonInteractionState::Hovered:
    case ButtonInteractionState::Pressed:
    case ButtonInteractionState::Disabled:
    case ButtonInteractionState::Selected:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DGUI button interaction state is invalid",
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto RolesFor(ButtonVariant variant, bool disabled, bool selected) noexcept
    -> ButtonRoles {
    if (disabled) {
        return ButtonRoles{
            .surface = SurfaceRole::PanelAlt,
            .hoverSurface = SurfaceRole::PanelAlt,
            .pressedSurface = SurfaceRole::PanelAlt,
            .stroke = selected ? StrokeRole::Accent : StrokeRole::Subtle,
            .text = TextRole::Disabled,
        };
    }
    if (selected) {
        return ButtonRoles{
            .surface = SurfaceRole::CardSelected,
            .hoverSurface = SurfaceRole::CardSelected,
            .pressedSurface = SurfaceRole::CardSelected,
            .stroke = StrokeRole::Accent,
            .text = TextRole::Primary,
        };
    }

    switch (variant) {
    case ButtonVariant::Primary:
        return ButtonRoles{
            .surface = SurfaceRole::Accent,
            .hoverSurface = SurfaceRole::AccentHover,
            .pressedSurface = SurfaceRole::AccentActive,
            .stroke = StrokeRole::Accent,
            .text = TextRole::OnAccent,
        };
    case ButtonVariant::Danger:
        return ButtonRoles{
            .surface = SurfaceRole::Control,
            .hoverSurface = SurfaceRole::ControlHover,
            .pressedSurface = SurfaceRole::ControlActive,
            .stroke = StrokeRole::Danger,
            .text = TextRole::Danger,
        };
    case ButtonVariant::DangerSolid:
        return ButtonRoles{
            .surface = SurfaceRole::Danger,
            .hoverSurface = SurfaceRole::DangerHover,
            .pressedSurface = SurfaceRole::DangerActive,
            .stroke = StrokeRole::Danger,
            .text = TextRole::OnAccent,
        };
    case ButtonVariant::Ghost:
        return ButtonRoles{
            .surface = SurfaceRole::Transparent,
            .hoverSurface = SurfaceRole::ControlHover,
            .pressedSurface = SurfaceRole::ControlActive,
            .stroke = StrokeRole::Transparent,
            .text = TextRole::Secondary,
        };
    case ButtonVariant::Secondary:
        break;
    }
    return ButtonRoles{};
}

[[nodiscard]] auto ToRect(const ImVec2& min, const ImVec2& max) noexcept -> Rect {
    return Rect{
        .min = Vec2{.x = min.x, .y = min.y},
        .max = Vec2{.x = max.x, .y = max.y},
    };
}

[[nodiscard]] auto RectLeft(Rect rect, float width) noexcept -> Rect {
    return Rect{
        .min = rect.min,
        .max = Vec2{.x = rect.min.x + width, .y = rect.max.y},
    };
}

[[nodiscard]] auto RectAfterX(Rect rect, float minX) noexcept -> Rect {
    return Rect{
        .min = Vec2{.x = minX, .y = rect.min.y},
        .max = rect.max,
    };
}

[[nodiscard]] auto SurfaceForInteraction(const ButtonRoles& roles,
                                         ButtonInteractionState state) noexcept
    -> SurfaceRole {
    switch (state) {
    case ButtonInteractionState::Hovered:
        return roles.hoverSurface;
    case ButtonInteractionState::Pressed:
        return roles.pressedSurface;
    case ButtonInteractionState::Selected:
        return SurfaceRole::CardSelected;
    case ButtonInteractionState::Disabled:
    case ButtonInteractionState::Idle:
        break;
    }
    return roles.surface;
}

[[nodiscard]] auto DrawButtonLike(const Context& ctx, const ButtonDesc& desc,
                                  bool requireIcon, bool includeText) -> Result<ButtonResult> {
    auto validVariant = ValidateButtonVariant(desc.variant);
    if (validVariant.IsErr()) {
        return Result<ButtonResult>::Err(std::move(validVariant).TakeError());
    }
    auto validState = ValidateForcedState(desc.forcedState);
    if (validState.IsErr()) {
        return Result<ButtonResult>::Err(std::move(validState).TakeError());
    }
    auto validLabel = ValidateLabel(desc.label, "DGUI button");
    if (validLabel.IsErr()) {
        return Result<ButtonResult>::Err(std::move(validLabel).TakeError());
    }
    auto validId = ValidateId(desc.id, "DGUI button");
    if (validId.IsErr()) {
        return Result<ButtonResult>::Err(std::move(validId).TakeError());
    }
    auto validSize = ValidateSize(desc.width, desc.height, "DGUI button");
    if (validSize.IsErr()) {
        return Result<ButtonResult>::Err(std::move(validSize).TakeError());
    }
    if (!IsFinite(desc.iconSize) || desc.iconSize < 0.0F || !IsFinite(desc.iconOffsetX) ||
        !IsFinite(desc.labelOffsetX) ||
        ((desc.iconOffsetX >= 0.0F) != (desc.labelOffsetX >= 0.0F)) ||
        ((desc.iconOffsetX >= 0.0F || desc.labelOffsetX >= 0.0F) &&
         (!includeText || (!requireIcon && !desc.hasIcon)))) {
        return Result<ButtonResult>::Err(
            ErrorCode::InvalidData,
            "DGUI button custom content offsets require icon and text positions",
            duct::ErrorSubsystem::Editor);
    }
    auto validIcon = ValidateButtonIcon(ctx, desc, requireIcon);
    if (validIcon.IsErr()) {
        return Result<ButtonResult>::Err(std::move(validIcon).TakeError());
    }
    auto validContext = ValidateContext(ctx, "DGUI button");
    if (validContext.IsErr()) {
        return Result<ButtonResult>::Err(std::move(validContext).TakeError());
    }

    const float pad = ctx.Style().metrics.padSm;
    const float defaultHeight = ctx.Style().metrics.controlHeight;
    float textWidth = 0.0F;
    if (includeText) {
        auto textSize = MeasureText(ctx, desc.label, desc.fontRole);
        if (textSize.IsErr()) {
            return Result<ButtonResult>::Err(std::move(textSize).TakeError());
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

    DisabledScope disabledScope;
    if (desc.disabled) {
        auto disabled = DisabledScope::Begin(ctx);
        if (disabled.IsErr()) {
            return Result<ButtonResult>::Err(std::move(disabled).TakeError());
        }
        disabledScope = std::move(disabled).Unwrap();
    }
    auto idScope = IdScope::Begin(ctx, desc.id);
    if (idScope.IsErr()) {
        return Result<ButtonResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();
    const InteractionResult item =
        detail::SubmitNativeInvisibleButton("##dgui.button", size.x, size.y, desc.disabled);
    const ButtonInteractionState interaction =
        ResolveButtonInteractionState(item, desc.disabled, desc.selected, desc.forcedState);
    auto closed = scope.End();
    if (closed.IsErr()) {
        return Result<ButtonResult>::Err(std::move(closed).TakeError());
    }
    if (disabledScope.IsActive()) {
        auto enabled = disabledScope.End();
        if (enabled.IsErr()) {
            return Result<ButtonResult>::Err(std::move(enabled).TakeError());
        }
    }

    const Rect rect = ToRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    auto semanticTarget = detail::RecordWidgetSemanticTarget(ctx, desc.id.value, rect);
    if (semanticTarget.IsErr()) {
        return Result<ButtonResult>::Err(std::move(semanticTarget).TakeError());
    }
    const ButtonRoles roles = RolesFor(desc.variant, desc.disabled, desc.selected);
    auto surface = DrawSurface(ctx, SurfaceDesc{
                                        .rect = rect,
                                        .surface = SurfaceForInteraction(roles, interaction),
                                        .stroke = roles.stroke,
                                        .radius = ctx.Style().metrics.radiusSm,
                                        .selected = desc.selected,
                                    });
    if (surface.IsErr()) {
        return Result<ButtonResult>::Err(std::move(surface).TakeError());
    }

    const bool hasCustomContentOffsets = desc.iconOffsetX >= 0.0F;
    Rect textRect = InsetRect(rect, pad, 0.0F);
    if (requireIcon || desc.hasIcon) {
        const float iconEdge = iconSize > 1.0F ? iconSize : 1.0F;
        Rect iconRect{};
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
            return Result<ButtonResult>::Err(std::move(icon).TakeError());
        }
        textRect = hasCustomContentOffsets
                       ? Rect{.min = {.x = rect.min.x + desc.labelOffsetX, .y = rect.min.y},
                                  .max = {.x = rect.max.x - pad, .y = rect.max.y}}
                       : RectAfterX(textRect, iconRect.max.x + pad);
    }

    if (includeText) {
        auto text = DrawTextClipped(
            ctx, textRect, roles.text, desc.label,
            hasCustomContentOffsets ? TextAlign::Left : TextAlign::Center, desc.fontRole);
        if (text.IsErr()) {
            return Result<ButtonResult>::Err(std::move(text).TakeError());
        }
    }

    return Result<ButtonResult>::Ok(ButtonResult{
        .interaction = item,
        .interactionState = interaction,
    });
}

} // namespace

auto Button(const Context& ctx, const ButtonDesc& desc) -> Result<ButtonResult> {
    return DrawButtonLike(ctx, desc, desc.hasIcon, true);
}

auto IconButton(const Context& ctx, const ButtonDesc& desc) -> Result<ButtonResult> {
    return DrawButtonLike(ctx, desc, true, false);
}

} // namespace duct::dgui
