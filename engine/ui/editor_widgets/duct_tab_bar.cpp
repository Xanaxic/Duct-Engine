#include "engine/ui/editor_widgets/duct_tab_bar.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/vec4.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cstddef>
#include <string>

namespace duct::editor_widgets {

namespace {

using duct::ui_theme::UiColorRole;
using duct::ui_theme::UiThemeRuntimeTokens;

[[nodiscard]] auto ValidateItem(const DuctTabBarItemDesc& item) -> Result<void> {
    if (!IsValid(item.itemId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctTabBar item requires a non-zero item id",
                                 duct::ErrorSubsystem::Editor);
    }
    if (item.label == nullptr || item.label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctTabBar item requires a label",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTheme(const dgui::DguiContext& context)
    -> Result<const ui_theme::UiThemeRuntimeTokens*> {
    if (!context.IsActive() || context.Ui() == nullptr || context.Ui()->theme == nullptr) {
        return Result<const ui_theme::UiThemeRuntimeTokens*>::Err(ErrorCode::InvalidData,
                                                                  "DuctTabBar requires theme store",
                                                                  duct::ErrorSubsystem::Editor);
    }
    const ui_theme::UiThemeRuntimeTokens* tokens = context.Ui()->theme->Current();
    if (tokens == nullptr) {
        return Result<const ui_theme::UiThemeRuntimeTokens*>::Err(ErrorCode::InvalidData,
                                                                  "DuctTabBar theme store is empty",
                                                                  duct::ErrorSubsystem::Editor);
    }
    return Result<const ui_theme::UiThemeRuntimeTokens*>::Ok(tokens);
}

[[nodiscard]] auto ButtonDescFor(const DuctTabBarState& state,
                                 const DuctTabBarItemDesc& item) noexcept -> DuctButtonDesc {
    DuctButtonStateFlags flags = DuctButtonStateFlags::None;
    if (state.activeItemId == item.itemId) {
        flags = flags | DuctButtonStateFlags::Selected;
    }
    if (item.disabled) {
        flags = flags | DuctButtonStateFlags::Disabled;
    }
    return DuctButtonDesc{
        .label = item.label,
        .semantics = {.role = DuctActionRole::Utility},
        .state = flags,
        .width = item.width,
    };
}

void DrawSelectedUnderline(const ui_theme::UiThemeRuntimeTokens& tokens) {
    // Selected state is rendered by DGUI::Button.  The old widget-local
    // draw-list underline was native leakage and is intentionally removed.
    (void)tokens;
}

} // namespace

auto ActivateTabBarItem(DuctTabBarState& state, const DuctTabBarItemDesc& item)
    -> Result<DuctTabBarActivationResult> {
    auto itemResult = ValidateItem(item);
    if (itemResult.IsErr()) {
        return Result<DuctTabBarActivationResult>::Err(std::move(itemResult).TakeError());
    }
    if (item.disabled) {
        return Result<DuctTabBarActivationResult>::Err(
            ErrorCode::InvalidData,
            "DuctTabBar disabled item activation rejected: " + std::string(item.label),
            duct::ErrorSubsystem::Editor);
    }

    state.activeItemId = item.itemId;
    return Result<DuctTabBarActivationResult>::Ok(DuctTabBarActivationResult{
        .activated = true,
        .activeItemId = state.activeItemId,
    });
}

auto DuctTabBarItem(const dgui::DguiContext& context, DuctTabBarState& state,
                    const DuctTabBarItemDesc& item) -> Result<DuctTabBarItemResult> {
    auto itemResult = ValidateItem(item);
    if (itemResult.IsErr()) {
        return Result<DuctTabBarItemResult>::Err(std::move(itemResult).TakeError());
    }

    auto tokens = ValidateTheme(context);
    if (tokens.IsErr()) {
        return Result<DuctTabBarItemResult>::Err(std::move(tokens).TakeError());
    }

    const bool selected = (state.activeItemId == item.itemId);
    std::string buttonId = "duct.tab." + std::to_string(item.itemId.value);
    DuctButtonDesc button = ButtonDescFor(state, item);
    button.id = dgui::DguiId{.value = buttonId};
    auto drawn = DuctTextButton(context, button);
    if (drawn.IsErr()) {
        return duct::PropagateError(std::move(drawn).TakeError(), "DuctTabBar item draw failed");
    }

    const DuctButtonResult buttonResult = drawn.Unwrap();
    DuctTabBarItemResult result{
        .clicked = buttonResult.clicked,
        .activated = false,
        .activeItemId = state.activeItemId,
        .interactionState = buttonResult.interactionState,
    };

    if (selected) {
        DrawSelectedUnderline(*tokens.Unwrap());
    }

    if (!result.clicked) {
        return Result<DuctTabBarItemResult>::Ok(result);
    }

    auto activation = ActivateTabBarItem(state, item);
    if (activation.IsErr()) {
        return Result<DuctTabBarItemResult>::Err(std::move(activation).TakeError());
    }

    result.activated = activation.Unwrap().activated;
    result.activeItemId = activation.Unwrap().activeItemId;
    return Result<DuctTabBarItemResult>::Ok(result);
}

auto DuctTabBar(const dgui::DguiContext& context, DuctTabBarState& state,
                const DuctTabBarDesc& desc) -> Result<DuctTabBarResult> {
    if (desc.items.empty()) {
        return Result<DuctTabBarResult>::Err(ErrorCode::InvalidData,
                                             "DuctTabBar requires at least one item",
                                             duct::ErrorSubsystem::Editor);
    }

    DuctTabBarResult barResult{
        .activated = false,
        .activeItemId = state.activeItemId,
    };

    for (std::size_t i = 0; i < desc.items.size(); ++i) {
        auto itemResult = DuctTabBarItem(context, state, desc.items[i]);
        if (itemResult.IsErr()) {
            return duct::PropagateError(std::move(itemResult).TakeError(),
                                        "DuctTabBar item failed");
        }

        const DuctTabBarItemResult item = itemResult.Unwrap();
        if (item.activated) {
            barResult.activated = true;
            barResult.activeItemId = item.activeItemId;
            barResult.activatedIndex = i;
        }

        if (i + 1U < desc.items.size()) {
            auto sameLine = dgui::NextInlineItem(context);
            if (sameLine.IsErr()) {
                return Result<DuctTabBarResult>::Err(std::move(sameLine).TakeError());
            }
        }
    }

    barResult.activeItemId = state.activeItemId;
    return Result<DuctTabBarResult>::Ok(barResult);
}

} // namespace duct::editor_widgets
