#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>
#include <string>

namespace duct::editor_widgets::detail {

auto ValidateStableLabel(const char* label, const char* owner) -> Result<void> {
    if (label == nullptr || label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a stable label",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ValidateNonNegativeSize(float width, const char* owner) -> Result<void> {
    if (!std::isfinite(width) || width < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " width must be finite and non-negative",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ValidateContext(const dgui::DguiContext& context, const char* owner) -> Result<void> {
    if (!context.IsActive() || context.Ui() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires an active DGUI context",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ValidateIconRole(const dgui::DguiContext& context, ui_theme::EditorIconRole role,
                      const char* owner) -> Result<void> {
    auto valid = ValidateContext(context, owner);
    if (valid.IsErr())
        return valid;
    if (context.Ui()->icons == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " icon registry is unavailable",
                                 duct::ErrorSubsystem::Editor);
    }
    auto icon = context.Ui()->icons->Icon(role, context.Ui()->scale.fontRasterScale);
    if (icon.IsErr()) {
        return duct::PropagateError(std::move(icon).TakeError(),
                                    std::string(owner) + " icon role unavailable");
    }
    return Result<void>::Ok();
}

auto ValidateAction(const dgui::DguiContext& context, const DuctWidgetActionDesc& action,
                    const char* owner) -> Result<void> {
    if (!IsValid(action.actionId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " action requires a non-zero action id",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!IsValid(action.semantics)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " action semantics are invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    auto label = ValidateStableLabel(action.label, owner);
    if (label.IsErr()) {
        return label;
    }
    if (action.hasIcon || action.iconOnly) {
        return ValidateIconRole(context, action.iconRole, owner);
    }
    return Result<void>::Ok();
}

auto MeasureActionButtonWidth(const dgui::DguiContext& context, const DuctWidgetActionDesc& action)
    -> Result<float> {
    if (action.width > 0.0F) {
        return Result<float>::Ok(action.width);
    }
    const float pad = context.Style().metrics.padSm;
    const float controlHeight = context.Style().metrics.controlHeight;
    if (action.iconOnly) {
        return Result<float>::Ok(controlHeight);
    }

    float textWidth = 0.0F;
    if (action.label != nullptr) {
        auto textSize = dgui::MeasureText(context, action.label);
        if (textSize.IsErr()) {
            return Result<float>::Err(std::move(textSize).TakeError());
        }
        textWidth = textSize.Unwrap().x;
    }
    const float iconWidth = action.hasIcon ? controlHeight - pad * 2.0F : 0.0F;
    const float contentGap = textWidth > 0.0F && iconWidth > 0.0F ? pad : 0.0F;
    return Result<float>::Ok(textWidth + iconWidth + contentGap + pad * 2.0F);
}

auto MeasureStatusBadgeWidth(const dgui::DguiContext& context, const char* label) -> Result<float> {
    float textWidth = 0.0F;
    if (label != nullptr) {
        auto textSize = dgui::MeasureText(context, label, ui_theme::UiFontRole::Small);
        if (textSize.IsErr()) {
            return Result<float>::Err(std::move(textSize).TakeError());
        }
        textWidth = textSize.Unwrap().x;
    }
    return Result<float>::Ok(textWidth + context.Style().metrics.padSm * 2.0F);
}

[[nodiscard]] auto ToDguiVariant(DuctActionSemantics semantics) noexcept
    -> dgui::DguiButtonVariant {
    switch (semantics.effect) {
    case DuctActionEffect::DestructiveEntry:
        return dgui::DguiButtonVariant::Danger;
    case DuctActionEffect::DestructiveCommit:
        return dgui::DguiButtonVariant::DangerSolid;
    case DuctActionEffect::Normal:
        break;
    }
    switch (semantics.role) {
    case DuctActionRole::Primary:
        return dgui::DguiButtonVariant::Primary;
    case DuctActionRole::Utility:
        return dgui::DguiButtonVariant::Ghost;
    case DuctActionRole::Secondary:
        break;
    }
    return dgui::DguiButtonVariant::Secondary;
}

auto DrawActionButton(const dgui::DguiContext& context, const DuctWidgetActionDesc& action,
                      const char* owner) -> Result<bool> {
    auto valid = ValidateAction(context, action, owner);
    if (valid.IsErr()) {
        return Result<bool>::Err(std::move(valid).TakeError());
    }

    const std::string buttonId = "duct.action." + std::to_string(action.actionId.value);
    const dgui::DguiButtonDesc button{
        .id = dgui::DguiId{.value = buttonId},
        .label = action.label,
        .variant = ToDguiVariant(action.semantics),
        .selected = false,
        .disabled = action.disabled,
        .hasIcon = action.hasIcon || action.iconOnly,
        .iconRole = action.iconRole,
        .width = action.width,
        .height = action.height,
    };
    auto result =
        action.iconOnly ? dgui::IconButton(context, button) : dgui::Button(context, button);
    if (result.IsErr()) {
        return duct::PropagateError(std::move(result).TakeError(),
                                    std::string(owner) + " action draw failed");
    }
    return Result<bool>::Ok(!action.disabled && result.Unwrap().interaction.pressed);
}

} // namespace duct::editor_widgets::detail
