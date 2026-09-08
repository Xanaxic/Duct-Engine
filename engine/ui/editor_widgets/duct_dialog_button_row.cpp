#include "engine/ui/editor_widgets/duct_dialog_button_row.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <cstddef>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateDialogRole(ActionRole role) -> Result<void> {
    switch (role) {
    case ActionRole::Primary:
    case ActionRole::Secondary:
        return Result<void>::Ok();
    case ActionRole::Utility:
        break;
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "DialogButtonRow does not accept Utility dialog actions",
                             ErrorSubsystem::Editor);
}

} // namespace

auto DialogButtonRow(const dgui::Context& context, const DialogButtonRowDesc& desc)
    -> Result<DialogButtonRowResult> {
    if (!desc.id.IsValid()) {
        return Result<DialogButtonRowResult>::Err(
            ErrorCode::InvalidData, "DialogButtonRow requires a stable DGUI id",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY(detail::ValidateContext(context, "DialogButtonRow"));

    bool hasDefaultFocus = false;
    for (std::size_t index = 0; index < desc.buttons.size(); ++index) {
        const auto& button = desc.buttons[index];
        DUCT_TRY(detail::ValidateAction(context, button.action, "DialogButtonRow"));
        DUCT_TRY(ValidateDialogRole(button.action.semantics.role));
        for (std::size_t prior = 0; prior < index; ++prior) {
            if (desc.buttons[prior].action.actionId.value == button.action.actionId.value) {
                return Result<DialogButtonRowResult>::Err(
                    ErrorCode::InvalidData, "DialogButtonRow action ids must be unique",
                    ErrorSubsystem::Editor);
            }
        }
        if (button.defaultFocused) {
            if (hasDefaultFocus) {
                return Result<DialogButtonRowResult>::Err(
                    ErrorCode::InvalidData,
                    "DialogButtonRow accepts at most one default-focused action",
                    ErrorSubsystem::Editor);
            }
            if (button.action.disabled) {
                return Result<DialogButtonRowResult>::Err(
                    ErrorCode::InvalidData,
                    "DialogButtonRow default-focused action must be enabled",
                    ErrorSubsystem::Editor);
            }
            hasDefaultFocus = true;
        }
    }

    auto idScope = dgui::IdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DialogButtonRowResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();
    DialogButtonRowResult result{};
    bool drewButton = false;
    for (const auto& button : desc.buttons) {
        if (drewButton) {
            DUCT_TRY(dgui::NextInlineItem(context));
        }
        DUCT_TRY_ASSIGN(auto clicked,
                        detail::DrawActionButton(context, button.action, "DialogButtonRow"));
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
    return Result<DialogButtonRowResult>::Ok(result);
}

} // namespace duct::editor_widgets
