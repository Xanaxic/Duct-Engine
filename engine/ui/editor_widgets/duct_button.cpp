#include "engine/ui/editor_widgets/duct_button.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateDesc(const dgui::DguiContext& context,
                                const DuctButtonDesc& desc, bool requireIcon) -> Result<void> {
    auto active = detail::ValidateContext(context, "DuctButton");
    if (active.IsErr()) return active;
    if (desc.label == nullptr || desc.label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctButton requires a stable label");
    }
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctButton requires a stable DGUI id");
    }
    switch (desc.variant) {
    case DuctButtonVariant::Primary:
    case DuctButtonVariant::Secondary:
    case DuctButtonVariant::Danger: break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctButton variant is invalid");
    }
    if (requireIcon) {
        return detail::ValidateIconRole(context, desc.iconRole, "DuctButton");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ToDguiVariant(DuctButtonVariant variant) noexcept
    -> dgui::DguiButtonVariant {
    switch (variant) {
    case DuctButtonVariant::Primary: return dgui::DguiButtonVariant::Primary;
    case DuctButtonVariant::Danger: return dgui::DguiButtonVariant::Danger;
    case DuctButtonVariant::Secondary: break;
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
    case dgui::DguiButtonInteractionState::Selected: break;
    }
    return DuctButtonInteractionState::Idle;
}

[[nodiscard]] auto MakeDguiDesc(const DuctButtonDesc& desc, bool hasIcon)
    -> dgui::DguiButtonDesc {
    return dgui::DguiButtonDesc{
        .id = desc.id,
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

[[nodiscard]] auto DrawButton(const dgui::DguiContext& context, const DuctButtonDesc& desc,
                              bool hasIcon, bool iconOnly) -> Result<DuctButtonResult> {
    auto valid = ValidateDesc(context, desc, hasIcon);
    if (valid.IsErr()) {
        return Result<DuctButtonResult>::Err(valid.GetError(),
                                              std::string(valid.GetMessage()));
    }
    auto drawn = iconOnly ? dgui::IconButton(context, MakeDguiDesc(desc, true))
                          : dgui::Button(context, MakeDguiDesc(desc, hasIcon));
    if (drawn.IsErr()) {
        return Result<DuctButtonResult>::Err(drawn.GetError(),
                                              std::string(drawn.GetMessage()));
    }
    return Result<DuctButtonResult>::Ok(DuctButtonResult{
        .clicked = drawn.Unwrap().interaction.pressed,
        .interactionState = ToDuctInteraction(drawn.Unwrap().interactionState),
    });
}

} // namespace

auto DuctTextButton(const dgui::DguiContext& context, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult> {
    return DrawButton(context, desc, false, false);
}

auto DuctIconButton(const dgui::DguiContext& context, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult> {
    return DrawButton(context, desc, true, true);
}

auto DuctToolButton(const dgui::DguiContext& context, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult> {
    return DrawButton(context, desc, true, false);
}

} // namespace duct::editor_widgets
