#include "engine/ui/editor_widgets/duct_toolbar.h"

#include "engine/core/error/assert.h"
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

[[nodiscard]] auto ThemeColor(const ui_theme::UiThemeRuntimeTokens& tokens, UiColorRole role)
    -> duct::math::float4 {
    const std::size_t index = static_cast<std::size_t>(role);
    DUCT_ASSERT(index < tokens.colors.size(), "DuctToolbar theme color role out of range");
    return tokens.colors[index];
}

[[nodiscard]] auto ThemeSpacing(const ui_theme::UiThemeRuntimeTokens& tokens,
                                ui_theme::UiMetricRole role) -> float {
    const std::size_t index = static_cast<std::size_t>(role);
    DUCT_ASSERT(index < tokens.metrics.size(), "DuctToolbar theme metric role out of range");
    return tokens.metrics[index];
}

[[nodiscard]] auto ValidateItem(const DuctToolbarItemDesc& item) -> Result<void> {
    if (!IsValid(item.itemId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolbar item requires a non-zero item id");
    }

    if (item.label == nullptr || item.label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctToolbar item requires a label");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTheme(const dgui::DguiContext& context)
    -> Result<const ui_theme::UiThemeRuntimeTokens*> {
    if (!context.IsActive() || context.Ui() == nullptr || context.Ui()->theme == nullptr) {
        return Result<const ui_theme::UiThemeRuntimeTokens*>::Err(ErrorCode::InvalidData,
                                                            "DuctToolbar requires theme store");
    }

    const ui_theme::UiThemeRuntimeTokens* tokens = context.Ui()->theme->Current();
    if (tokens == nullptr) {
        return Result<const ui_theme::UiThemeRuntimeTokens*>::Err(ErrorCode::InvalidData,
                                                            "DuctToolbar theme store is empty");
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
        .variant = DuctButtonVariant::Secondary,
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
    const DuctButtonDesc button = ButtonDescFor(state, item);
    switch (item.visual) {
    case DuctToolbarItemVisual::Text:
        return DuctTextButton(context, button);
    case DuctToolbarItemVisual::Icon:
        return DuctIconButton(context, button);
    case DuctToolbarItemVisual::IconAndText:
        return DuctToolButton(context, button);
    }
    return Result<DuctButtonResult>::Err(ErrorCode::InvalidData,
                                         "DuctToolbar item visual is invalid");
}

void DrawSelectedStripe(const ui_theme::UiThemeRuntimeTokens& tokens) {
    // DGUI::Button owns selected-state decoration.  Do not draw a second
    // native stripe from the widget layer.
    (void)tokens;
}

} // namespace

auto ActivateToolbarItem(DuctToolbarState& state, const DuctToolbarItemDesc& item)
    -> Result<DuctToolbarActivationResult> {
    const auto itemResult = ValidateItem(item);
    if (itemResult.IsErr()) {
        return Result<DuctToolbarActivationResult>::Err(itemResult.GetError(),
                                                        std::string(itemResult.GetMessage()));
    }

    if (HasFlag(item.flags, DuctToolbarItemFlags::Disabled)) {
        return Result<DuctToolbarActivationResult>::Err(
            ErrorCode::InvalidData,
            "DuctToolbar disabled item activation rejected: " + std::string(item.label));
    }

    state.activeItemId = item.itemId;
    return Result<DuctToolbarActivationResult>::Ok(DuctToolbarActivationResult{
        .activated = true,
        .activeItemId = state.activeItemId,
    });
}

auto DuctToolbarItem(const dgui::DguiContext& context, DuctToolbarState& state,
                     const DuctToolbarItemDesc& item) -> Result<DuctToolbarItemResult> {
    const auto itemResult = ValidateItem(item);
    if (itemResult.IsErr()) {
        return Result<DuctToolbarItemResult>::Err(itemResult.GetError(),
                                                  std::string(itemResult.GetMessage()));
    }

    const auto tokens = ValidateTheme(context);
    if (tokens.IsErr()) {
        return Result<DuctToolbarItemResult>::Err(tokens.GetError(),
                                                  std::string(tokens.GetMessage()));
    }

    const bool selected = (state.activeItemId == item.itemId);
    const auto button = DrawButtonForVisual(context, state, item);
    if (button.IsErr()) {
        return Result<DuctToolbarItemResult>::Err(
            button.GetError(), "DuctToolbar item draw failed: " + std::string(button.GetMessage()));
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

    const auto activation = ActivateToolbarItem(state, item);
    if (activation.IsErr()) {
        return Result<DuctToolbarItemResult>::Err(activation.GetError(),
                                                  std::string(activation.GetMessage()));
    }

    result.activated = activation.Unwrap().activated;
    result.activeItemId = activation.Unwrap().activeItemId;
    return Result<DuctToolbarItemResult>::Ok(result);
}

auto DuctToolbar(const dgui::DguiContext& context, DuctToolbarState& state,
                 const DuctToolbarDesc& desc) -> Result<DuctToolbarResult> {
    if (desc.items.empty()) {
        return Result<DuctToolbarResult>::Err(ErrorCode::InvalidData,
                                              "DuctToolbar requires at least one item");
    }

    DuctToolbarResult toolbarResult{
        .activated = false,
        .activeItemId = state.activeItemId,
    };

    for (std::size_t i = 0; i < desc.items.size(); ++i) {
        auto itemResult = DuctToolbarItem(context, state, desc.items[i]);
        if (itemResult.IsErr()) {
            return Result<DuctToolbarResult>::Err(itemResult.GetError(),
                                                  "DuctToolbar item failed: " +
                                                      std::string(itemResult.GetMessage()));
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
                return Result<DuctToolbarResult>::Err(sameLine.GetError(),
                                                      std::string(sameLine.GetMessage()));
            }
        }
    }

    toolbarResult.activeItemId = state.activeItemId;
    return Result<DuctToolbarResult>::Ok(toolbarResult);
}

} // namespace duct::editor_widgets
