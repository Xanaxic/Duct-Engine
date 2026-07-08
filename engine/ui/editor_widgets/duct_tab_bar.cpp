#include "engine/ui/editor_widgets/duct_tab_bar.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/vec4.h"
#include "engine/ui/imgui_theme/imgui_theme.h"

#include <imgui.h>

#include <cstddef>
#include <string>

namespace duct::editor_widgets {

namespace {

using duct::imgui_theme::EditorColorRole;
using duct::imgui_theme::EditorThemeRuntimeTokens;

[[nodiscard]] auto ToImGuiColor(const duct::math::float4& c) noexcept -> ImU32 {
    return ImGui::ColorConvertFloat4ToU32(ImVec4{c.x, c.y, c.z, c.w});
}

[[nodiscard]] auto ValidateItem(const DuctTabBarItemDesc& item) -> Result<void> {
    if (!IsValid(item.itemId)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctTabBar item requires a non-zero item id");
    }
    if (item.label == nullptr || item.label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctTabBar item requires a label");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTheme(const ui_runtime::UiDrawContext& ui)
    -> Result<const EditorThemeRuntimeTokens*> {
    if (ui.theme == nullptr) {
        return Result<const EditorThemeRuntimeTokens*>::Err(ErrorCode::InvalidData,
                                                            "DuctTabBar requires theme store");
    }
    const EditorThemeRuntimeTokens* tokens = ui.theme->Current();
    if (tokens == nullptr) {
        return Result<const EditorThemeRuntimeTokens*>::Err(ErrorCode::InvalidData,
                                                            "DuctTabBar theme store is empty");
    }
    return Result<const EditorThemeRuntimeTokens*>::Ok(tokens);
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
        .variant = DuctButtonVariant::Secondary,
        .state = flags,
        .width = item.width,
    };
}

void DrawSelectedUnderline(const EditorThemeRuntimeTokens& tokens) {
    if (ImGui::GetCurrentContext() == nullptr || ImGui::GetWindowDrawList() == nullptr) {
        return;
    }

    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const float thickness = tokens.borderSize * 2.0F;
    const float clampedThickness = (thickness > 1.0F) ? thickness : 1.0F;
    const std::size_t accentIndex = static_cast<std::size_t>(EditorColorRole::Accent);
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2{min.x, max.y - clampedThickness}, max,
                                              ToImGuiColor(tokens.colors[accentIndex]));
}

} // namespace

auto ActivateTabBarItem(DuctTabBarState& state, const DuctTabBarItemDesc& item)
    -> Result<DuctTabBarActivationResult> {
    const auto itemResult = ValidateItem(item);
    if (itemResult.IsErr()) {
        return Result<DuctTabBarActivationResult>::Err(itemResult.GetError(),
                                                        std::string(itemResult.GetMessage()));
    }
    if (item.disabled) {
        return Result<DuctTabBarActivationResult>::Err(
            ErrorCode::InvalidData,
            "DuctTabBar disabled item activation rejected: " + std::string(item.label));
    }

    state.activeItemId = item.itemId;
    return Result<DuctTabBarActivationResult>::Ok(DuctTabBarActivationResult{
        .activated = true,
        .activeItemId = state.activeItemId,
    });
}

auto DuctTabBarItem(const ui_runtime::UiDrawContext& ui, DuctTabBarState& state,
                    const DuctTabBarItemDesc& item) -> Result<DuctTabBarItemResult> {
    const auto itemResult = ValidateItem(item);
    if (itemResult.IsErr()) {
        return Result<DuctTabBarItemResult>::Err(itemResult.GetError(),
                                                 std::string(itemResult.GetMessage()));
    }

    const auto tokens = ValidateTheme(ui);
    if (tokens.IsErr()) {
        return Result<DuctTabBarItemResult>::Err(tokens.GetError(),
                                                 std::string(tokens.GetMessage()));
    }

    const bool selected = (state.activeItemId == item.itemId);
    const DuctButtonDesc button = ButtonDescFor(state, item);
    auto drawn = DuctTextButton(ui, button);
    if (drawn.IsErr()) {
        return Result<DuctTabBarItemResult>::Err(
            drawn.GetError(), "DuctTabBar item draw failed: " + std::string(drawn.GetMessage()));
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

    const auto activation = ActivateTabBarItem(state, item);
    if (activation.IsErr()) {
        return Result<DuctTabBarItemResult>::Err(activation.GetError(),
                                                 std::string(activation.GetMessage()));
    }

    result.activated = activation.Unwrap().activated;
    result.activeItemId = activation.Unwrap().activeItemId;
    return Result<DuctTabBarItemResult>::Ok(result);
}

auto DuctTabBar(const ui_runtime::UiDrawContext& ui, DuctTabBarState& state,
                const DuctTabBarDesc& desc) -> Result<DuctTabBarResult> {
    if (desc.items.empty()) {
        return Result<DuctTabBarResult>::Err(ErrorCode::InvalidData,
                                             "DuctTabBar requires at least one item");
    }

    DuctTabBarResult barResult{
        .activated = false,
        .activeItemId = state.activeItemId,
    };

    for (std::size_t i = 0; i < desc.items.size(); ++i) {
        auto itemResult = DuctTabBarItem(ui, state, desc.items[i]);
        if (itemResult.IsErr()) {
            return Result<DuctTabBarResult>::Err(itemResult.GetError(),
                                                 "DuctTabBar item failed: " +
                                                     std::string(itemResult.GetMessage()));
        }

        const DuctTabBarItemResult item = itemResult.Unwrap();
        if (item.activated) {
            barResult.activated = true;
            barResult.activeItemId = item.activeItemId;
            barResult.activatedIndex = i;
        }

        if (i + 1U < desc.items.size()) {
            ImGui::SameLine();
        }
    }

    barResult.activeItemId = state.activeItemId;
    return Result<DuctTabBarResult>::Ok(barResult);
}

} // namespace duct::editor_widgets
