#include "engine/ui/editor_widgets/duct_toolbar.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cstddef>
#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateItem(const DuctToolbarItemDesc& item) -> Result<void> {
    if (!IsValid(item.itemId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolbar item requires a non-zero item id",
                                 duct::ErrorSubsystem::Editor);
    }

    if (item.label == nullptr || item.label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctToolbar item requires a label",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTheme(const dgui::DguiContext& context)
    -> Result<const ui_theme::UiThemeRuntimeTokens*> {
    if (!context.IsActive() || context.Ui() == nullptr || context.Ui()->theme == nullptr) {
        return Result<const ui_theme::UiThemeRuntimeTokens*>::Err(
            ErrorCode::InvalidData, "DuctToolbar requires theme store",
            duct::ErrorSubsystem::Editor);
    }

    const ui_theme::UiThemeRuntimeTokens* tokens = context.Ui()->theme->Current();
    if (tokens == nullptr) {
        return Result<const ui_theme::UiThemeRuntimeTokens*>::Err(
            ErrorCode::InvalidData, "DuctToolbar theme store is empty",
            duct::ErrorSubsystem::Editor);
    }

    return Result<const ui_theme::UiThemeRuntimeTokens*>::Ok(tokens);
}

[[nodiscard]] auto ButtonStateFor(const DuctToolbarState& state,
                                  const DuctToolbarItemDesc& item) noexcept
    -> DuctButtonStateFlags {
    DuctButtonStateFlags flags = DuctButtonStateFlags::None;
    if (state.activeItemId == item.itemId) {
        flags = flags | DuctButtonStateFlags::Selected;
    }
    if (HasFlag(item.flags, DuctToolbarItemFlags::Disabled)) {
        flags = flags | DuctButtonStateFlags::Disabled;
    }
    return flags;
}

[[nodiscard]] auto ButtonDescFor(const DuctToolbarState& state,
                                 const DuctToolbarItemDesc& item) noexcept -> DuctButtonDesc {
    return DuctButtonDesc{
        .label = item.label,
        .semantics = {.role = DuctActionRole::Utility},
        .state = ButtonStateFor(state, item),
        .iconRole = item.iconRole,
        .width = item.width,
        .height = item.height,
    };
}

[[nodiscard]] auto DrawButtonForVisual(const dgui::DguiContext& context,
                                       const DuctToolbarState& state,
                                       const DuctToolbarItemDesc& item)
    -> Result<DuctButtonResult> {
    std::string buttonId = "duct.toolbar." + std::to_string(item.itemId.value);
    DuctButtonDesc button = ButtonDescFor(state, item);
    button.id = dgui::DguiId{.value = buttonId};
    switch (item.visual) {
    case DuctToolbarItemVisual::Text:
        return DuctTextButton(context, button);
    case DuctToolbarItemVisual::Icon:
        return DuctIconButton(context, button);
    case DuctToolbarItemVisual::IconAndText:
        return DuctToolButton(context, button);
    }
    return Result<DuctButtonResult>::Err(
        ErrorCode::InvalidData, "DuctToolbar item visual is invalid", duct::ErrorSubsystem::Editor);
}

void DrawSelectedStripe(const ui_theme::UiThemeRuntimeTokens& tokens) {
    // DGUI::Button owns selected-state decoration.  Do not draw a second
    // native stripe from the widget layer.
    (void)tokens;
}

} // namespace

auto ActivateToolbarItem(DuctToolbarState& state, const DuctToolbarItemDesc& item)
    -> Result<DuctToolbarActivationResult> {
    auto itemResult = ValidateItem(item);
    if (itemResult.IsErr()) {
        return Result<DuctToolbarActivationResult>::Err(std::move(itemResult).TakeError());
    }

    if (HasFlag(item.flags, DuctToolbarItemFlags::Disabled)) {
        return Result<DuctToolbarActivationResult>::Err(
            ErrorCode::InvalidData,
            "DuctToolbar disabled item activation rejected: " + std::string(item.label),
            duct::ErrorSubsystem::Editor);
    }

    state.activeItemId = item.itemId;
    return Result<DuctToolbarActivationResult>::Ok(DuctToolbarActivationResult{
        .activated = true,
        .activeItemId = state.activeItemId,
    });
}

auto DuctToolbarItem(const dgui::DguiContext& context, DuctToolbarState& state,
                     const DuctToolbarItemDesc& item) -> Result<DuctToolbarItemResult> {
    auto itemResult = ValidateItem(item);
    if (itemResult.IsErr()) {
        return Result<DuctToolbarItemResult>::Err(std::move(itemResult).TakeError());
    }

    auto tokens = ValidateTheme(context);
    if (tokens.IsErr()) {
        return Result<DuctToolbarItemResult>::Err(std::move(tokens).TakeError());
    }

    const bool selected = (state.activeItemId == item.itemId);
    auto button = DrawButtonForVisual(context, state, item);
    if (button.IsErr()) {
        return duct::PropagateError(std::move(button).TakeError(), "DuctToolbar item draw failed");
    }

    const DuctButtonResult buttonResult = button.Unwrap();
    DuctToolbarItemResult result{
        .clicked = buttonResult.clicked,
        .activated = false,
        .activeItemId = state.activeItemId,
        .interactionState = buttonResult.interactionState,
    };

    if (selected) {
        DrawSelectedStripe(*tokens.Unwrap());
    }

    if (!result.clicked) {
        return Result<DuctToolbarItemResult>::Ok(result);
    }

    auto activation = ActivateToolbarItem(state, item);
    if (activation.IsErr()) {
        return Result<DuctToolbarItemResult>::Err(std::move(activation).TakeError());
    }

    result.activated = activation.Unwrap().activated;
    result.activeItemId = activation.Unwrap().activeItemId;
    return Result<DuctToolbarItemResult>::Ok(result);
}

auto DuctToolbar(const dgui::DguiContext& context, DuctToolbarState& state,
                 const DuctToolbarDesc& desc) -> Result<DuctToolbarResult> {
    if (desc.items.empty()) {
        return Result<DuctToolbarResult>::Err(ErrorCode::InvalidData,
                                              "DuctToolbar requires at least one item",
                                              duct::ErrorSubsystem::Editor);
    }

    DuctToolbarResult toolbarResult{
        .activated = false,
        .activeItemId = state.activeItemId,
    };

    for (std::size_t i = 0; i < desc.items.size(); ++i) {
        auto itemResult = DuctToolbarItem(context, state, desc.items[i]);
        if (itemResult.IsErr()) {
            return duct::PropagateError(std::move(itemResult).TakeError(),
                                        "DuctToolbar item failed");
        }

        const DuctToolbarItemResult item = itemResult.Unwrap();
        if (item.activated) {
            toolbarResult.activated = true;
            toolbarResult.activeItemId = item.activeItemId;
            toolbarResult.activatedIndex = i;
        }

        if (desc.horizontal && i + 1U < desc.items.size()) {
            auto sameLine = dgui::NextInlineItem(context);
            if (sameLine.IsErr()) {
                return Result<DuctToolbarResult>::Err(std::move(sameLine).TakeError());
            }
        }
    }

    toolbarResult.activeItemId = state.activeItemId;
    return Result<DuctToolbarResult>::Ok(toolbarResult);
}

} // namespace duct::editor_widgets
