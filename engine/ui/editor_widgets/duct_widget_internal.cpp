#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>

#include <cmath>
#include <string>

namespace duct::editor_widgets::detail {

auto ValidateStableLabel(const char* label, const char* owner) -> Result<void> {
    if (label == nullptr || label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a stable label");
    }
    return Result<void>::Ok();
}

auto ValidateNonNegativeSize(float width, const char* owner) -> Result<void> {
    if (!std::isfinite(width) || width < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " width must be finite and non-negative");
    }
    return Result<void>::Ok();
}

auto MakeDguiContext(const ui_runtime::UiDrawContext& ui, const char* owner)
    -> Result<dgui::DguiContext> {
    if (ui.theme == nullptr) {
        return Result<dgui::DguiContext>::Err(ErrorCode::InvalidData,
                                              std::string(owner) + " requires theme store");
    }
    if (ui.theme->Current() == nullptr) {
        return Result<dgui::DguiContext>::Err(ErrorCode::InvalidData,
                                              std::string(owner) + " theme store is empty");
    }

    auto style = dgui::ResolveDguiStyle(*ui.theme);
    if (style.IsErr()) {
        return Result<dgui::DguiContext>::Err(
            style.GetError(),
            std::string(owner) + " DGUI style: " + std::string(style.GetMessage()));
    }

    return Result<dgui::DguiContext>::Ok(dgui::DguiContext{
        .ui = &ui,
        .style = style.Unwrap(),
    });
}

auto ValidateIconRole(const ui_runtime::UiDrawContext& ui, imgui_theme::EditorIconRole role,
                      const char* owner) -> Result<void> {
    if (ui.icons == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " icon registry is unavailable");
    }
    auto icon = ui.icons->Icon(role);
    if (icon.IsErr()) {
        return Result<void>::Err(icon.GetError(), std::string(owner) + " icon role unavailable: " +
                                                      std::string(icon.GetMessage()));
    }
    return Result<void>::Ok();
}

auto ValidateAction(const ui_runtime::UiDrawContext& ui, const DuctWidgetActionDesc& action,
                    const char* owner) -> Result<void> {
    if (!IsValid(action.actionId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " action requires a non-zero action id");
    }
    auto label = ValidateStableLabel(action.label, owner);
    if (label.IsErr()) {
        return label;
    }
    if (action.hasIcon || action.iconOnly) {
        return ValidateIconRole(ui, action.iconRole, owner);
    }
    return Result<void>::Ok();
}

auto MeasureActionButtonWidth(const dgui::DguiContext& context, const DuctWidgetActionDesc& action)
    -> Result<float> {
    const float pad = context.style.metrics.padSm;
    const float controlHeight = context.style.metrics.controlHeight;
    if (action.iconOnly) {
        return Result<float>::Ok(controlHeight);
    }

    float textWidth = 0.0F;
    if (action.label != nullptr) {
        auto textSize = dgui::MeasureText(context, action.label);
        if (textSize.IsErr()) {
            return Result<float>::Err(textSize.GetError(), std::string(textSize.GetMessage()));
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
        auto textSize = dgui::MeasureText(context, label, imgui_theme::EditorFontRole::Small);
        if (textSize.IsErr()) {
            return Result<float>::Err(textSize.GetError(), std::string(textSize.GetMessage()));
        }
        textWidth = textSize.Unwrap().x;
    }
    return Result<float>::Ok(textWidth + context.style.metrics.padSm * 2.0F);
}

auto DrawActionButton(const ui_runtime::UiDrawContext& ui, const DuctWidgetActionDesc& action,
                      const char* owner) -> Result<bool> {
    auto valid = ValidateAction(ui, action, owner);
    if (valid.IsErr()) {
        return Result<bool>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }

    DuctButtonStateFlags state = DuctButtonStateFlags::None;
    if (action.disabled) {
        state = state | DuctButtonStateFlags::Disabled;
    }

    const DuctButtonDesc button{
        .label = action.label,
        .variant = action.variant,
        .state = state,
        .iconRole = action.iconRole,
    };
    auto result = action.iconOnly  ? DuctIconButton(ui, button)
                  : action.hasIcon ? DuctToolButton(ui, button)
                                   : DuctTextButton(ui, button);
    if (result.IsErr()) {
        return Result<bool>::Err(result.GetError(), std::string(owner) + " action draw failed: " +
                                                        std::string(result.GetMessage()));
    }
    return Result<bool>::Ok(!action.disabled && result.Unwrap().clicked);
}

auto ToStatusKind(DuctButtonVariant variant) noexcept -> dgui::DguiStatusKind {
    switch (variant) {
    case DuctButtonVariant::Primary:
        return dgui::DguiStatusKind::Success;
    case DuctButtonVariant::Danger:
        return dgui::DguiStatusKind::Error;
    case DuctButtonVariant::Secondary:
        break;
    }
    return dgui::DguiStatusKind::Neutral;
}

} // namespace duct::editor_widgets::detail
