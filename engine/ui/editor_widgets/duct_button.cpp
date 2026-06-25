#include "engine/ui/editor_widgets/duct_button.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateLabel(const DuctButtonDesc& desc) -> Result<void> {
    if (desc.label == nullptr || desc.label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctButton requires a stable label");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateVariant(DuctButtonVariant variant) -> Result<void> {
    switch (variant) {
    case DuctButtonVariant::Primary:
    case DuctButtonVariant::Secondary:
    case DuctButtonVariant::Danger:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DuctButton variant is invalid");
}

[[nodiscard]] auto ValidateTheme(const ui_runtime::UiDrawContext& ui)
    -> Result<const imgui_theme::EditorThemeRuntimeStore*> {
    if (ui.theme == nullptr) {
        return Result<const imgui_theme::EditorThemeRuntimeStore*>::Err(
            ErrorCode::InvalidData, "DuctButton requires theme store");
    }
    if (ui.theme->Current() == nullptr) {
        return Result<const imgui_theme::EditorThemeRuntimeStore*>::Err(
            ErrorCode::InvalidData, "DuctButton theme store is empty");
    }
    return Result<const imgui_theme::EditorThemeRuntimeStore*>::Ok(ui.theme);
}

[[nodiscard]] auto ValidateIconRegistry(const ui_runtime::UiDrawContext& ui) -> Result<void> {
    if (ui.icons == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctButton icon registry is unavailable");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateIconRole(const ui_runtime::UiDrawContext& ui,
                                    imgui_theme::EditorIconRole role) -> Result<void> {
    auto registry = ValidateIconRegistry(ui);
    if (registry.IsErr()) {
        return registry;
    }

    auto icon = ui.icons->Icon(role);
    if (icon.IsErr()) {
        return Result<void>::Err(icon.GetError(),
                                 "DuctButton icon role unavailable: " +
                                     std::string(icon.GetMessage()));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ToDguiVariant(DuctButtonVariant variant) noexcept -> dgui::DguiButtonVariant {
    switch (variant) {
    case DuctButtonVariant::Primary:
        return dgui::DguiButtonVariant::Primary;
    case DuctButtonVariant::Danger:
        return dgui::DguiButtonVariant::Danger;
    case DuctButtonVariant::Secondary:
        break;
    }
    return dgui::DguiButtonVariant::Secondary;
}

[[nodiscard]] auto ToDuctInteraction(dgui::DguiButtonInteractionState state) noexcept
    -> DuctButtonInteractionState {
    switch (state) {
    case dgui::DguiButtonInteractionState::Hovered:
        return DuctButtonInteractionState::Hovered;
    case dgui::DguiButtonInteractionState::Pressed:
        return DuctButtonInteractionState::Pressed;
    case dgui::DguiButtonInteractionState::Idle:
    case dgui::DguiButtonInteractionState::Disabled:
    case dgui::DguiButtonInteractionState::Selected:
        break;
    }
    return DuctButtonInteractionState::Idle;
}

[[nodiscard]] auto MakeDguiContext(const ui_runtime::UiDrawContext& ui)
    -> Result<dgui::DguiContext> {
    const auto theme = ValidateTheme(ui);
    if (theme.IsErr()) {
        return Result<dgui::DguiContext>::Err(theme.GetError(), std::string(theme.GetMessage()));
    }

    auto style = dgui::ResolveDguiStyle(*theme.Unwrap());
    if (style.IsErr()) {
        return Result<dgui::DguiContext>::Err(
            style.GetError(), "DuctButton DGUI style: " + std::string(style.GetMessage()));
    }

    return Result<dgui::DguiContext>::Ok(dgui::DguiContext{
        .ui = &ui,
        .style = style.Unwrap(),
    });
}

[[nodiscard]] auto MakeDguiDesc(const DuctButtonDesc& desc, bool hasIcon) -> dgui::DguiButtonDesc {
    return dgui::DguiButtonDesc{
        .label = desc.label,
        .variant = ToDguiVariant(desc.variant),
        .selected = HasFlag(desc.state, DuctButtonStateFlags::Selected),
        .disabled = HasFlag(desc.state, DuctButtonStateFlags::Disabled),
        .hasIcon = hasIcon,
        .iconRole = desc.iconRole,
        .width = desc.width,
        .height = desc.height,
    };
}

[[nodiscard]] auto DrawTextButton(const ui_runtime::UiDrawContext& ui, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult> {
    const auto label = ValidateLabel(desc);
    if (label.IsErr()) {
        return Result<DuctButtonResult>::Err(label.GetError(), std::string(label.GetMessage()));
    }
    const auto variant = ValidateVariant(desc.variant);
    if (variant.IsErr()) {
        return Result<DuctButtonResult>::Err(variant.GetError(), std::string(variant.GetMessage()));
    }
    auto context = MakeDguiContext(ui);
    if (context.IsErr()) {
        return Result<DuctButtonResult>::Err(context.GetError(), std::string(context.GetMessage()));
    }

    auto button = dgui::Button(context.Unwrap(), MakeDguiDesc(desc, false));
    if (button.IsErr()) {
        return Result<DuctButtonResult>::Err(button.GetError(), std::string(button.GetMessage()));
    }

    return Result<DuctButtonResult>::Ok(DuctButtonResult{
        .clicked = button.Unwrap().clicked,
        .interactionState = ToDuctInteraction(button.Unwrap().interactionState),
    });
}

[[nodiscard]] auto DrawIconButton(const ui_runtime::UiDrawContext& ui, const DuctButtonDesc& desc,
                                  bool includeText) -> Result<DuctButtonResult> {
    const auto label = ValidateLabel(desc);
    if (label.IsErr()) {
        return Result<DuctButtonResult>::Err(label.GetError(), std::string(label.GetMessage()));
    }
    const auto variant = ValidateVariant(desc.variant);
    if (variant.IsErr()) {
        return Result<DuctButtonResult>::Err(variant.GetError(), std::string(variant.GetMessage()));
    }
    const auto theme = ValidateTheme(ui);
    if (theme.IsErr()) {
        return Result<DuctButtonResult>::Err(theme.GetError(), std::string(theme.GetMessage()));
    }
    const auto icons = ValidateIconRole(ui, desc.iconRole);
    if (icons.IsErr()) {
        return Result<DuctButtonResult>::Err(icons.GetError(), std::string(icons.GetMessage()));
    }

    auto context = MakeDguiContext(ui);
    if (context.IsErr()) {
        return Result<DuctButtonResult>::Err(context.GetError(), std::string(context.GetMessage()));
    }

    const dgui::DguiButtonDesc dguiDesc = MakeDguiDesc(desc, true);
    auto button = includeText ? dgui::Button(context.Unwrap(), dguiDesc)
                              : dgui::IconButton(context.Unwrap(), dguiDesc);
    if (button.IsErr()) {
        return Result<DuctButtonResult>::Err(button.GetError(), std::string(button.GetMessage()));
    }

    return Result<DuctButtonResult>::Ok(DuctButtonResult{
        .clicked = button.Unwrap().clicked,
        .interactionState = ToDuctInteraction(button.Unwrap().interactionState),
    });
}

} // namespace

auto DuctTextButton(const ui_runtime::UiDrawContext& ui, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult> {
    return DrawTextButton(ui, desc);
}

auto DuctIconButton(const ui_runtime::UiDrawContext& ui, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult> {
    return DrawIconButton(ui, desc, false);
}

auto DuctToolButton(const ui_runtime::UiDrawContext& ui, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult> {
    return DrawIconButton(ui, desc, true);
}

} // namespace duct::editor_widgets
