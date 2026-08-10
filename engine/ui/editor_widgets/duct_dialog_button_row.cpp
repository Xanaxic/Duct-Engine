#include "engine/ui/editor_widgets/duct_dialog_button_row.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <cstddef>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateDialogVariant(DuctButtonVariant variant) -> Result<void> {
    switch (variant) {
    case DuctButtonVariant::Primary:
    case DuctButtonVariant::Secondary:
    case DuctButtonVariant::Danger:
        return Result<void>::Ok();
    case DuctButtonVariant::Ghost:
        break;
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "DuctDialogButtonRow does not accept Ghost dialog actions",
                             ErrorSubsystem::Editor);
}

} // namespace

auto DuctDialogButtonRow(const dgui::DguiContext& context, const DuctDialogButtonRowDesc& desc)
    -> Result<DuctDialogButtonRowResult> {
    if (!desc.id.IsValid()) {
        return Result<DuctDialogButtonRowResult>::Err(
            ErrorCode::InvalidData, "DuctDialogButtonRow requires a stable DGUI id",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY(detail::ValidateContext(context, "DuctDialogButtonRow"));

    bool hasDefaultFocus = false;
    for (std::size_t index = 0; index < desc.buttons.size(); ++index) {
        const auto& button = desc.buttons[index];
        DUCT_TRY(detail::ValidateAction(context, button.action, "DuctDialogButtonRow"));
        DUCT_TRY(ValidateDialogVariant(button.action.variant));
        for (std::size_t prior = 0; prior < index; ++prior) {
            if (desc.buttons[prior].action.actionId.value == button.action.actionId.value) {
                return Result<DuctDialogButtonRowResult>::Err(
                    ErrorCode::InvalidData, "DuctDialogButtonRow action ids must be unique",
                    ErrorSubsystem::Editor);
            }
        }
        if (button.defaultFocused) {
            if (hasDefaultFocus) {
                return Result<DuctDialogButtonRowResult>::Err(
                    ErrorCode::InvalidData,
                    "DuctDialogButtonRow accepts at most one default-focused action",
                    ErrorSubsystem::Editor);
            }
            if (button.action.disabled) {
                return Result<DuctDialogButtonRowResult>::Err(
                    ErrorCode::InvalidData,
                    "DuctDialogButtonRow default-focused action must be enabled",
                    ErrorSubsystem::Editor);
            }
            hasDefaultFocus = true;
        }
    }

    auto idScope = dgui::DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DuctDialogButtonRowResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();
    DuctDialogButtonRowResult result{};
    bool drewButton = false;
    for (const auto& button : desc.buttons) {
        if (drewButton) {
            DUCT_TRY(dgui::NextInlineItem(context));
        }
        DUCT_TRY_ASSIGN(auto clicked,
                        detail::DrawActionButton(context, button.action, "DuctDialogButtonRow"));
        if (button.defaultFocused) {
            DUCT_TRY(dgui::SetItemDefaultFocus(context));
            result.defaultFocusedActionId = button.action.actionId;
        }
        if (clicked) {
            result.clickedActionId = button.action.actionId;
        }
        drewButton = true;
    }
    DUCT_TRY(scope.End());
    return Result<DuctDialogButtonRowResult>::Ok(result);
}

} // namespace duct::editor_widgets
