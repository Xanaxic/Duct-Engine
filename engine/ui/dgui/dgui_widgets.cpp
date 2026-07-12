#include "engine/ui/dgui/dgui_widgets.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace duct::dgui {

namespace {

struct ButtonRoles {
    DguiSurfaceRole surface = DguiSurfaceRole::Card;
    DguiSurfaceRole hoverSurface = DguiSurfaceRole::CardHover;
    DguiStrokeRole stroke = DguiStrokeRole::Subtle;
    DguiTextRole text = DguiTextRole::Primary;
};

[[nodiscard]] auto IsFinite(float value) noexcept -> bool {
    return std::isfinite(value);
}

[[nodiscard]] auto ValidateContext(const DguiContext& ctx, const char* owner) -> Result<void> {
    if (!ctx.IsActive() || ctx.Ui() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a DguiContext");
    }
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a live ImGui context");
    }
    if (!detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires an active ImGui window");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateLabel(const char* label, const char* owner) -> Result<void> {
    if (label == nullptr || label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a stable label");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateId(DguiId id, const char* owner) -> Result<void> {
    if (!id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a stable DguiId");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateSize(float width, float height, const char* owner) -> Result<void> {
    if (!IsFinite(width) || !IsFinite(height) || width < 0.0F || height < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " size must be finite and non-negative");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateButtonVariant(DguiButtonVariant variant) -> Result<void> {
    switch (variant) {
    case DguiButtonVariant::Primary:
    case DguiButtonVariant::Secondary:
    case DguiButtonVariant::Danger:
    case DguiButtonVariant::Ghost:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DGUI button variant is invalid");
}

[[nodiscard]] auto ValidateButtonIcon(const DguiContext& ctx, const DguiButtonDesc& desc,
                                      bool requireIcon) -> Result<void> {
    if (!requireIcon && !desc.hasIcon) {
        return Result<void>::Ok();
    }
    if (!ctx.IsActive() || ctx.Ui() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI button requires a DguiContext");
    }
    if (ctx.Ui()->icons == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI button icon registry is unavailable");
    }

    auto icon = ctx.Ui()->icons->Icon(desc.iconRole);
    if (icon.IsErr()) {
        return Result<void>::Err(icon.GetError(), "DGUI button icon role unavailable: " +
                                                      std::string(icon.GetMessage()));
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
    return Result<void>::Err(ErrorCode::InvalidData, "DGUI button interaction state is invalid");
}

[[nodiscard]] auto ValidateStatus(DguiStatusKind kind) -> Result<void> {
    switch (kind) {
    case DguiStatusKind::Neutral:
    case DguiStatusKind::Success:
    case DguiStatusKind::Warning:
    case DguiStatusKind::Error:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DGUI status badge status is invalid");
}

[[nodiscard]] auto RolesFor(DguiButtonVariant variant, bool disabled, bool selected) noexcept
    -> ButtonRoles {
    if (disabled) {
        return ButtonRoles{
            .surface = DguiSurfaceRole::PanelAlt,
            .hoverSurface = DguiSurfaceRole::PanelAlt,
            .stroke = selected ? DguiStrokeRole::Accent : DguiStrokeRole::Subtle,
            .text = DguiTextRole::Disabled,
        };
    }
    if (selected) {
        return ButtonRoles{
            .surface = DguiSurfaceRole::CardSelected,
            .hoverSurface = DguiSurfaceRole::CardSelected,
            .stroke = DguiStrokeRole::Accent,
            .text = DguiTextRole::Primary,
        };
    }

    switch (variant) {
    case DguiButtonVariant::Primary:
        return ButtonRoles{
            .surface = DguiSurfaceRole::CardSelected,
            .hoverSurface = DguiSurfaceRole::CardHover,
            .stroke = DguiStrokeRole::Accent,
            .text = DguiTextRole::Accent,
        };
    case DguiButtonVariant::Danger:
        return ButtonRoles{
            .surface = DguiSurfaceRole::Card,
            .hoverSurface = DguiSurfaceRole::CardHover,
            .stroke = DguiStrokeRole::Error,
            .text = DguiTextRole::Error,
        };
    case DguiButtonVariant::Ghost:
        return ButtonRoles{
            .surface = DguiSurfaceRole::Panel,
            .hoverSurface = DguiSurfaceRole::CardHover,
            .stroke = DguiStrokeRole::Subtle,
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

[[nodiscard]] auto CursorRect(float width, float height) noexcept -> DguiRect {
    const ImVec2 min = ImGui::GetCursorScreenPos();
    return DguiRect{
        .min = DguiVec2{.x = min.x, .y = min.y},
        .max = DguiVec2{.x = min.x + width, .y = min.y + height},
    };
}

[[nodiscard]] auto RectInset(DguiRect rect, float x, float y) noexcept -> DguiRect {
    return DguiRect{
        .min = DguiVec2{.x = rect.min.x + x, .y = rect.min.y + y},
        .max = DguiVec2{.x = rect.max.x - x, .y = rect.max.y - y},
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

[[nodiscard]] auto ResolveInteraction(const DguiButtonDesc& desc) -> DguiButtonInteractionState {
    if (desc.disabled) {
        return DguiButtonInteractionState::Disabled;
    }
    if (desc.forcedState != DguiButtonInteractionState::Idle) {
        return desc.forcedState;
    }
    if (ImGui::IsItemActive()) {
        return DguiButtonInteractionState::Pressed;
    }
    if (ImGui::IsItemHovered()) {
        return DguiButtonInteractionState::Hovered;
    }
    if (desc.selected) {
        return DguiButtonInteractionState::Selected;
    }
    return DguiButtonInteractionState::Idle;
}

[[nodiscard]] auto SurfaceForInteraction(const ButtonRoles& roles,
                                         DguiButtonInteractionState state) noexcept
    -> DguiSurfaceRole {
    switch (state) {
    case DguiButtonInteractionState::Hovered:
    case DguiButtonInteractionState::Pressed:
        return roles.hoverSurface;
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
        return Result<DguiButtonResult>::Err(validVariant.GetError(),
                                             std::string(validVariant.GetMessage()));
    }
    auto validState = ValidateForcedState(desc.forcedState);
    if (validState.IsErr()) {
        return Result<DguiButtonResult>::Err(validState.GetError(),
                                             std::string(validState.GetMessage()));
    }
    auto validLabel = ValidateLabel(desc.label, "DGUI button");
    if (validLabel.IsErr()) {
        return Result<DguiButtonResult>::Err(validLabel.GetError(),
                                             std::string(validLabel.GetMessage()));
    }
    auto validId = ValidateId(desc.id, "DGUI button");
    if (validId.IsErr()) {
        return Result<DguiButtonResult>::Err(validId.GetError(), std::string(validId.GetMessage()));
    }
    auto validSize = ValidateSize(desc.width, desc.height, "DGUI button");
    if (validSize.IsErr()) {
        return Result<DguiButtonResult>::Err(validSize.GetError(),
                                             std::string(validSize.GetMessage()));
    }
    auto validIcon = ValidateButtonIcon(ctx, desc, requireIcon);
    if (validIcon.IsErr()) {
        return Result<DguiButtonResult>::Err(validIcon.GetError(),
                                             std::string(validIcon.GetMessage()));
    }
    auto validContext = ValidateContext(ctx, "DGUI button");
    if (validContext.IsErr()) {
        return Result<DguiButtonResult>::Err(validContext.GetError(),
                                             std::string(validContext.GetMessage()));
    }

    const float pad = ctx.Style().metrics.padSm;
    const float defaultHeight = ctx.Style().metrics.controlHeight;
    float textWidth = 0.0F;
    if (includeText) {
        auto textSize = MeasureText(ctx, desc.label);
        if (textSize.IsErr()) {
            return Result<DguiButtonResult>::Err(textSize.GetError(),
                                                 std::string(textSize.GetMessage()));
        }
        textWidth = textSize.Unwrap().x;
    }
    const float iconSize = requireIcon || desc.hasIcon ? defaultHeight - pad * 2.0F : 0.0F;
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
            return Result<DguiButtonResult>::Err(disabled.GetError(),
                                                 std::string(disabled.GetMessage()));
        }
        disabledScope = std::move(disabled).Unwrap();
    }
    auto idScope = DguiIdScope::Begin(ctx, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiButtonResult>::Err(idScope.GetError(), std::string(idScope.GetMessage()));
    }
    auto scope = std::move(idScope).Unwrap();
    const bool clicked = ImGui::InvisibleButton("##dgui.button", size);
    const DguiButtonInteractionState interaction = ResolveInteraction(desc);
    const DguiInteractionResult item{
        .pressed = !desc.disabled && clicked,
        .doublePressed = !desc.disabled && ImGui::IsItemHovered() &&
                         ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left),
        .hovered = !desc.disabled && ImGui::IsItemHovered(),
        .active = !desc.disabled && ImGui::IsItemActive(),
        .focused = !desc.disabled && ImGui::IsItemFocused(),
        .edited = !desc.disabled && ImGui::IsItemEdited(),
    };
    auto closed = scope.End();
    if (closed.IsErr()) {
        return Result<DguiButtonResult>::Err(closed.GetError(), std::string(closed.GetMessage()));
    }
    if (disabledScope.IsActive()) {
        auto enabled = disabledScope.End();
        if (enabled.IsErr()) {
            return Result<DguiButtonResult>::Err(enabled.GetError(),
                                                 std::string(enabled.GetMessage()));
        }
    }

    const DguiRect rect = ToRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    const ButtonRoles roles = RolesFor(desc.variant, desc.disabled, desc.selected);
    auto surface = DrawSurface(ctx, DguiSurfaceDesc{
                                        .rect = rect,
                                        .surface = SurfaceForInteraction(roles, interaction),
                                        .stroke = roles.stroke,
                                        .radius = ctx.Style().metrics.radiusSm,
                                        .selected = desc.selected,
                                    });
    if (surface.IsErr()) {
        return Result<DguiButtonResult>::Err(surface.GetError(), std::string(surface.GetMessage()));
    }

    DguiRect textRect = RectInset(rect, pad, 0.0F);
    if (requireIcon || desc.hasIcon) {
        const float iconEdge = iconSize > 1.0F ? iconSize : 1.0F;
        DguiRect iconRect = RectLeft(RectInset(rect, pad, pad), iconEdge);
        auto icon = DrawIcon(ctx, desc.iconRole, iconRect, roles.text);
        if (icon.IsErr()) {
            return Result<DguiButtonResult>::Err(icon.GetError(), std::string(icon.GetMessage()));
        }
        textRect = RectAfterX(textRect, iconRect.max.x + pad);
    }

    if (includeText) {
        auto text = DrawTextClipped(ctx, textRect, roles.text, desc.label, DguiTextAlign::Center);
        if (text.IsErr()) {
            return Result<DguiButtonResult>::Err(text.GetError(), std::string(text.GetMessage()));
        }
    }

    return Result<DguiButtonResult>::Ok(DguiButtonResult{
        .interaction = item,
        .interactionState = interaction,
    });
}

[[nodiscard]] auto StrokeForStatus(DguiStatusKind kind) noexcept -> DguiStrokeRole {
    switch (kind) {
    case DguiStatusKind::Success:
        return DguiStrokeRole::Success;
    case DguiStatusKind::Warning:
        return DguiStrokeRole::Warning;
    case DguiStatusKind::Error:
        return DguiStrokeRole::Error;
    case DguiStatusKind::Neutral:
        break;
    }
    return DguiStrokeRole::Subtle;
}

[[nodiscard]] auto TextForStatus(DguiStatusKind kind) noexcept -> DguiTextRole {
    switch (kind) {
    case DguiStatusKind::Success:
        return DguiTextRole::Success;
    case DguiStatusKind::Warning:
        return DguiTextRole::Warning;
    case DguiStatusKind::Error:
        return DguiTextRole::Error;
    case DguiStatusKind::Neutral:
        break;
    }
    return DguiTextRole::Secondary;
}

[[nodiscard]] auto DrawShellFrame(const DguiContext& ctx, const char* owner, DguiId id,
                                  const char* label, float width, float height, bool selected,
                                  bool disabled)
    -> Result<DguiShellResult> {
    auto validLabel = ValidateLabel(label, owner);
    if (validLabel.IsErr()) {
        return Result<DguiShellResult>::Err(validLabel.GetError(),
                                            std::string(validLabel.GetMessage()));
    }
    auto validId = ValidateId(id, owner);
    if (validId.IsErr()) {
        return Result<DguiShellResult>::Err(validId.GetError(), std::string(validId.GetMessage()));
    }
    auto validSize = ValidateSize(width, height, owner);
    if (validSize.IsErr()) {
        return Result<DguiShellResult>::Err(validSize.GetError(),
                                            std::string(validSize.GetMessage()));
    }
    auto validContext = ValidateContext(ctx, owner);
    if (validContext.IsErr()) {
        return Result<DguiShellResult>::Err(validContext.GetError(),
                                            std::string(validContext.GetMessage()));
    }

    const ImVec2 size{
        width > 0.0F ? width : ImGui::GetContentRegionAvail().x,
        height > 0.0F ? height : ctx.Style().metrics.rowHeight,
    };
    DguiDisabledScope disabledScope;
    if (disabled) {
        auto disabledScopeResult = DguiDisabledScope::Begin(ctx);
        if (disabledScopeResult.IsErr()) {
            return Result<DguiShellResult>::Err(disabledScopeResult.GetError(),
                                                std::string(disabledScopeResult.GetMessage()));
        }
        disabledScope = std::move(disabledScopeResult).Unwrap();
    }
    auto idScope = DguiIdScope::Begin(ctx, id);
    if (idScope.IsErr()) {
        return Result<DguiShellResult>::Err(idScope.GetError(), std::string(idScope.GetMessage()));
    }
    auto scope = std::move(idScope).Unwrap();
    const bool clicked = ImGui::InvisibleButton("##dgui.shell", size);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    const DguiInteractionResult item{
        .pressed = !disabled && clicked,
        .doublePressed = !disabled && hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left),
        .hovered = !disabled && hovered,
        .active = !disabled && active,
        .focused = !disabled && ImGui::IsItemFocused(),
        .edited = !disabled && ImGui::IsItemEdited(),
    };
    auto closed = scope.End();
    if (closed.IsErr()) {
        return Result<DguiShellResult>::Err(closed.GetError(), std::string(closed.GetMessage()));
    }
    if (disabledScope.IsActive()) {
        auto enabled = disabledScope.End();
        if (enabled.IsErr()) {
            return Result<DguiShellResult>::Err(enabled.GetError(),
                                                std::string(enabled.GetMessage()));
        }
    }

    const DguiRect rect = ToRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    auto surface = DrawSurface(
        ctx, DguiSurfaceDesc{
                 .rect = rect,
                 .surface = hovered ? DguiSurfaceRole::CardHover : DguiSurfaceRole::Card,
                 .stroke = selected ? DguiStrokeRole::Accent : DguiStrokeRole::Subtle,
                 .radius = ctx.Style().metrics.radiusSm,
                 .selected = selected,
             });
    if (surface.IsErr()) {
        return Result<DguiShellResult>::Err(surface.GetError(), std::string(surface.GetMessage()));
    }

    return Result<DguiShellResult>::Ok(DguiShellResult{
        .pressed = item.pressed,
        .doublePressed = item.doublePressed,
        .hovered = item.hovered,
        .active = item.active,
        .focused = item.focused,
        .edited = item.edited,
    });
}

} // namespace

auto Button(const DguiContext& ctx, const DguiButtonDesc& desc) -> Result<DguiButtonResult> {
    return DrawButtonLike(ctx, desc, desc.hasIcon, true);
}

auto IconButton(const DguiContext& ctx, const DguiButtonDesc& desc) -> Result<DguiButtonResult> {
    return DrawButtonLike(ctx, desc, true, false);
}

auto StatusBadge(const DguiContext& ctx, const DguiStatusBadgeDesc& desc) -> Result<void> {
    auto validStatus = ValidateStatus(desc.kind);
    if (validStatus.IsErr()) {
        return validStatus;
    }
    auto validLabel = ValidateLabel(desc.label, "DGUI status badge");
    if (validLabel.IsErr()) {
        return validLabel;
    }
    auto validContext = ValidateContext(ctx, "DGUI status badge");
    if (validContext.IsErr()) {
        return validContext;
    }

    const float pad = ctx.Style().metrics.padSm;
    auto textSize = MeasureText(ctx, desc.label, ui_theme::UiFontRole::Small);
    if (textSize.IsErr()) {
        return Result<void>::Err(textSize.GetError(), std::string(textSize.GetMessage()));
    }
    const DguiRect rect = CursorRect(textSize.Unwrap().x + pad * 2.0F, textSize.Unwrap().y + pad);
    ImGui::Dummy(ImVec2{rect.Width(), rect.Height()});

    auto surface = DrawSurface(ctx, DguiSurfaceDesc{
                                        .rect = rect,
                                        .surface = DguiSurfaceRole::Inset,
                                        .stroke = StrokeForStatus(desc.kind),
                                        .radius = ctx.Style().metrics.radiusXs,
                                    });
    if (surface.IsErr()) {
        return surface;
    }
    return DrawTextClipped(ctx, RectInset(rect, pad, 0.0F), TextForStatus(desc.kind), desc.label,
                           DguiTextAlign::Center, ui_theme::UiFontRole::Small);
}

auto DenseRow(const DguiContext& ctx, const DguiDenseRowDesc& desc) -> Result<DguiShellResult> {
    auto frame = DrawShellFrame(ctx, "DGUI dense row", desc.id, desc.label, desc.width,
                                desc.height, desc.selected, desc.disabled);
    if (frame.IsErr()) {
        return frame;
    }

    const DguiRect rect = ToRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    const float pad = ctx.Style().metrics.padSm;
    DguiRect textRect = RectInset(rect, pad, 0.0F);
    if (desc.status != nullptr && desc.status[0] != '\0') {
        auto statusSize = MeasureText(ctx, desc.status, ui_theme::UiFontRole::Small);
        if (statusSize.IsErr()) {
            return Result<DguiShellResult>::Err(statusSize.GetError(),
                                                std::string(statusSize.GetMessage()));
        }
        const float statusWidth = statusSize.Unwrap().x + pad * 2.0F;
        auto status =
            DrawTextClipped(ctx,
                            DguiRect{
                                .min = DguiVec2{.x = rect.max.x - statusWidth, .y = rect.min.y},
                                .max = DguiVec2{.x = rect.max.x - pad, .y = rect.max.y},
                            },
                            desc.disabled ? DguiTextRole::Disabled : DguiTextRole::Secondary,
                            desc.status, DguiTextAlign::Right, ui_theme::UiFontRole::Small);
        if (status.IsErr()) {
            return Result<DguiShellResult>::Err(status.GetError(),
                                                std::string(status.GetMessage()));
        }
        textRect.max.x = std::max(textRect.min.x + 1.0F, textRect.max.x - statusWidth);
    }
    auto label = DrawTextClipped(ctx, textRect,
                                 desc.disabled ? DguiTextRole::Disabled : DguiTextRole::Primary,
                                 desc.label, DguiTextAlign::Left);
    if (label.IsErr()) {
        return Result<DguiShellResult>::Err(label.GetError(), std::string(label.GetMessage()));
    }
    if (desc.detail != nullptr && desc.detail[0] != '\0') {
        DguiRect detailRect = textRect;
        auto labelSize = MeasureText(ctx, desc.label);
        if (labelSize.IsErr()) {
            return Result<DguiShellResult>::Err(labelSize.GetError(),
                                                std::string(labelSize.GetMessage()));
        }
        detailRect.min.x += labelSize.Unwrap().x + pad;
        if (detailRect.min.x >= detailRect.max.x - 1.0F) {
            return frame;
        }
        auto detail = DrawTextClipped(
            ctx, detailRect, desc.disabled ? DguiTextRole::Disabled : DguiTextRole::Muted,
            desc.detail, DguiTextAlign::Left, ui_theme::UiFontRole::Small);
        if (detail.IsErr()) {
            return Result<DguiShellResult>::Err(detail.GetError(),
                                                std::string(detail.GetMessage()));
        }
    }
    return frame;
}

auto Card(const DguiContext& ctx, const DguiCardDesc& desc) -> Result<DguiShellResult> {
    const float height = desc.height > 0.0F ? desc.height : ctx.Style().metrics.rowHeight * 1.6F;
    auto frame = DrawShellFrame(ctx, "DGUI card", desc.id, desc.label, desc.width, height,
                                desc.selected, false);
    if (frame.IsErr()) {
        return frame;
    }

    const DguiRect rect = ToRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    const float pad = ctx.Style().metrics.padMd;
    auto label = DrawTextClipped(ctx, RectInset(rect, pad, pad), DguiTextRole::Primary, desc.label,
                                 DguiTextAlign::Left, ui_theme::UiFontRole::Heading);
    if (label.IsErr()) {
        return Result<DguiShellResult>::Err(label.GetError(), std::string(label.GetMessage()));
    }
    if (desc.detail != nullptr && desc.detail[0] != '\0') {
        DguiRect detailRect = RectInset(rect, pad, pad);
        detailRect.min.y += ctx.Style().metrics.controlHeight * 0.5F;
        auto detail = DrawTextClipped(ctx, detailRect, DguiTextRole::Secondary, desc.detail,
                                      DguiTextAlign::Left, ui_theme::UiFontRole::Small);
        if (detail.IsErr()) {
            return Result<DguiShellResult>::Err(detail.GetError(),
                                                std::string(detail.GetMessage()));
        }
    }
    return frame;
}

auto SidebarItem(const DguiContext& ctx, const DguiSidebarItemDesc& desc)
    -> Result<DguiShellResult> {
    auto frame = DrawShellFrame(ctx, "DGUI sidebar item", desc.id, desc.label, desc.width,
                                desc.height, desc.selected, desc.disabled);
    if (frame.IsErr()) {
        return frame;
    }

    const DguiRect rect = ToRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
    if (desc.selected) {
        auto accent =
            DrawVerticalAccent(ctx, rect, DguiStrokeRole::Accent, ctx.Style().metrics.border);
        if (accent.IsErr()) {
            return Result<DguiShellResult>::Err(accent.GetError(),
                                                std::string(accent.GetMessage()));
        }
    }
    const DguiRect textRect = RectInset(rect, ctx.Style().metrics.padMd, 0.0F);
    auto label = DrawTextClipped(ctx, textRect,
                                 desc.disabled ? DguiTextRole::Disabled : DguiTextRole::Primary,
                                 desc.label, DguiTextAlign::Left);
    if (label.IsErr()) {
        return Result<DguiShellResult>::Err(label.GetError(), std::string(label.GetMessage()));
    }
    return frame;
}

auto SearchBox(const DguiContext& ctx, const DguiSearchBoxDesc& desc)
    -> Result<DguiSearchBoxResult> {
    auto validLabel = ValidateLabel(desc.label, "DGUI search box");
    if (validLabel.IsErr()) {
        return Result<DguiSearchBoxResult>::Err(validLabel.GetError(),
                                                std::string(validLabel.GetMessage()));
    }
    auto validId = ValidateId(desc.id, "DGUI search box");
    if (validId.IsErr()) {
        return Result<DguiSearchBoxResult>::Err(validId.GetError(),
                                                std::string(validId.GetMessage()));
    }
    if (desc.buffer == nullptr || desc.bufferSize == 0U) {
        return Result<DguiSearchBoxResult>::Err(ErrorCode::InvalidData,
                                                "DGUI search box requires a writable buffer");
    }
    auto validSize = ValidateSize(desc.width, 0.0F, "DGUI search box");
    if (validSize.IsErr()) {
        return Result<DguiSearchBoxResult>::Err(validSize.GetError(),
                                                std::string(validSize.GetMessage()));
    }
    auto validContext = ValidateContext(ctx, "DGUI search box");
    if (validContext.IsErr()) {
        return Result<DguiSearchBoxResult>::Err(validContext.GetError(),
                                                std::string(validContext.GetMessage()));
    }

    if (desc.width > 0.0F) {
        ImGui::SetNextItemWidth(desc.width);
    }
    const char* hint = desc.placeholder != nullptr ? desc.placeholder : "Search";
    auto idScope = DguiIdScope::Begin(ctx, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiSearchBoxResult>::Err(idScope.GetError(),
                                                std::string(idScope.GetMessage()));
    }
    auto scope = std::move(idScope).Unwrap();
    const bool changed =
        ImGui::InputTextWithHint("##dgui.search_box", hint, desc.buffer, desc.bufferSize);
    const DguiInteractionResult interaction{
        .pressed = ImGui::IsItemActivated(),
        .doublePressed = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left),
        .hovered = ImGui::IsItemHovered(),
        .active = ImGui::IsItemActive(),
        .focused = ImGui::IsItemFocused(),
        .edited = changed || ImGui::IsItemEdited(),
    };
    auto closed = scope.End();
    if (closed.IsErr()) {
        return Result<DguiSearchBoxResult>::Err(closed.GetError(),
                                                std::string(closed.GetMessage()));
    }
    return Result<DguiSearchBoxResult>::Ok(DguiSearchBoxResult{
        .interaction = interaction,
    });
}

} // namespace duct::dgui
