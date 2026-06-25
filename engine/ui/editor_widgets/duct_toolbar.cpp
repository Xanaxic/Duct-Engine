#include "engine/ui/editor_widgets/duct_toolbar.h"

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

[[nodiscard]] auto IsKnownTool(DuctToolbarTool tool) noexcept -> bool {
    switch (tool) {
    case DuctToolbarTool::Select:
    case DuctToolbarTool::Translate:
    case DuctToolbarTool::Rotate:
    case DuctToolbarTool::Scale:
        return true;
    }
    return false;
}

[[nodiscard]] auto ValidateItem(const DuctToolbarItemDesc& item) -> Result<void> {
    if (!IsKnownTool(item.tool)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctToolbar item tool is invalid");
    }

    if (item.label == nullptr || item.label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctToolbar item requires a label");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTheme(const ui_runtime::UiDrawContext& ui)
    -> Result<const EditorThemeRuntimeTokens*> {
    if (ui.theme == nullptr) {
        return Result<const EditorThemeRuntimeTokens*>::Err(ErrorCode::InvalidData,
                                                            "DuctToolbar requires theme store");
    }

    const EditorThemeRuntimeTokens* tokens = ui.theme->Current();
    if (tokens == nullptr) {
        return Result<const EditorThemeRuntimeTokens*>::Err(ErrorCode::InvalidData,
                                                            "DuctToolbar theme store is empty");
    }

    return Result<const EditorThemeRuntimeTokens*>::Ok(tokens);
}

[[nodiscard]] auto ButtonStateFor(const DuctToolbarState& state,
                                  const DuctToolbarItemDesc& item) noexcept
    -> DuctButtonStateFlags {
    DuctButtonStateFlags flags = DuctButtonStateFlags::None;
    if (state.activeTool == item.tool) {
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

[[nodiscard]] auto DrawButtonForVisual(const ui_runtime::UiDrawContext& ui,
                                       const DuctToolbarState& state,
                                       const DuctToolbarItemDesc& item)
    -> Result<DuctButtonResult> {
    const DuctButtonDesc button = ButtonDescFor(state, item);
    switch (item.visual) {
    case DuctToolbarItemVisual::Text:
        return DuctTextButton(ui, button);
    case DuctToolbarItemVisual::Icon:
        return DuctIconButton(ui, button);
    case DuctToolbarItemVisual::IconAndText:
        return DuctToolButton(ui, button);
    }
    return Result<DuctButtonResult>::Err(ErrorCode::InvalidData,
                                         "DuctToolbar item visual is invalid");
}

void DrawSelectedStripe(const EditorThemeRuntimeTokens& tokens) {
    if (ImGui::GetCurrentContext() == nullptr || ImGui::GetWindowDrawList() == nullptr) {
        return;
    }

    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    const float stripeWidth =
        imgui_theme::Spacing(tokens, imgui_theme::EditorSpacingRole::ToolbarPadding) * 0.25F;
    const float clampedWidth = (stripeWidth > 1.0F) ? stripeWidth : 1.0F;
    ImGui::GetWindowDrawList()->AddRectFilled(
        min, ImVec2{min.x + clampedWidth, max.y},
        ToImGuiColor(imgui_theme::Color(tokens, EditorColorRole::SelectionOutline)),
        tokens.rounding);
}

} // namespace

auto ToolbarToolName(DuctToolbarTool tool) noexcept -> const char* {
    switch (tool) {
    case DuctToolbarTool::Select:
        return "Select";
    case DuctToolbarTool::Translate:
        return "Translate";
    case DuctToolbarTool::Rotate:
        return "Rotate";
    case DuctToolbarTool::Scale:
        return "Scale";
    }
    return "Unknown";
}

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

    state.activeTool = item.tool;
    return Result<DuctToolbarActivationResult>::Ok(DuctToolbarActivationResult{
        .activated = true,
        .activeTool = state.activeTool,
    });
}

auto DuctToolbarItem(const ui_runtime::UiDrawContext& ui, DuctToolbarState& state,
                     const DuctToolbarItemDesc& item) -> Result<DuctToolbarItemResult> {
    const auto itemResult = ValidateItem(item);
    if (itemResult.IsErr()) {
        return Result<DuctToolbarItemResult>::Err(itemResult.GetError(),
                                                  std::string(itemResult.GetMessage()));
    }

    const auto tokens = ValidateTheme(ui);
    if (tokens.IsErr()) {
        return Result<DuctToolbarItemResult>::Err(tokens.GetError(),
                                                  std::string(tokens.GetMessage()));
    }

    const bool selected = (state.activeTool == item.tool);
    const auto button = DrawButtonForVisual(ui, state, item);
    if (button.IsErr()) {
        return Result<DuctToolbarItemResult>::Err(
            button.GetError(), "DuctToolbar item draw failed: " + std::string(button.GetMessage()));
    }

    const DuctButtonResult buttonResult = button.Unwrap();
    DuctToolbarItemResult result{
        .clicked = buttonResult.clicked,
        .activated = false,
        .activeTool = state.activeTool,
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
    result.activeTool = activation.Unwrap().activeTool;
    return Result<DuctToolbarItemResult>::Ok(result);
}

auto DuctToolbar(const ui_runtime::UiDrawContext& ui, DuctToolbarState& state,
                 const DuctToolbarDesc& desc) -> Result<DuctToolbarResult> {
    if (desc.items.empty()) {
        return Result<DuctToolbarResult>::Err(ErrorCode::InvalidData,
                                              "DuctToolbar requires at least one item");
    }

    DuctToolbarResult toolbarResult{
        .activated = false,
        .activeTool = state.activeTool,
    };

    for (std::size_t i = 0; i < desc.items.size(); ++i) {
        auto itemResult = DuctToolbarItem(ui, state, desc.items[i]);
        if (itemResult.IsErr()) {
            return Result<DuctToolbarResult>::Err(itemResult.GetError(),
                                                  "DuctToolbar item failed: " +
                                                      std::string(itemResult.GetMessage()));
        }

        const DuctToolbarItemResult item = itemResult.Unwrap();
        if (item.activated) {
            toolbarResult.activated = true;
            toolbarResult.activeTool = item.activeTool;
            toolbarResult.activatedIndex = i;
        }

        if (desc.horizontal && i + 1U < desc.items.size()) {
            ImGui::SameLine();
        }
    }

    toolbarResult.activeTool = state.activeTool;
    return Result<DuctToolbarResult>::Ok(toolbarResult);
}

} // namespace duct::editor_widgets
