#include "engine/ui/editor_widgets/duct_button.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateDesc(const dgui::DguiContext& context, const DuctButtonDesc& desc,
                                bool requireIcon) -> Result<void> {
    auto active = detail::ValidateContext(context, "DuctButton");
    if (active.IsErr())
        return active;
    if (desc.label == nullptr || desc.label[0] == '\0') {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctButton requires a stable label",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctButton requires a stable DGUI id",
                                 duct::ErrorSubsystem::Editor);
    }
    switch (desc.variant) {
    case DuctButtonVariant::Primary:
    case DuctButtonVariant::Secondary:
    case DuctButtonVariant::Danger:
    case DuctButtonVariant::Ghost:
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData, "DuctButton variant is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    if (requireIcon) {
        return detail::ValidateIconRole(context, desc.iconRole, "DuctButton");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ToDguiVariant(DuctButtonVariant variant,
                                 DuctButtonDangerEmphasis dangerEmphasis) noexcept
    -> dgui::DguiButtonVariant {
    switch (variant) {
    case DuctButtonVariant::Primary:
        return dgui::DguiButtonVariant::Primary;
    case DuctButtonVariant::Danger:
        return dangerEmphasis == DuctButtonDangerEmphasis::Solid
                   ? dgui::DguiButtonVariant::DangerSolid
                   : dgui::DguiButtonVariant::Danger;
    case DuctButtonVariant::Ghost:
        return dgui::DguiButtonVariant::Ghost;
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

[[nodiscard]] auto MakeDguiDesc(const DuctButtonDesc& desc, bool hasIcon) -> dgui::DguiButtonDesc {
    return dgui::DguiButtonDesc{
        .id = desc.id,
        .label = desc.label,
        .variant = ToDguiVariant(desc.variant, desc.dangerEmphasis),
        .selected = HasFlag(desc.state, DuctButtonStateFlags::Selected),
        .disabled = HasFlag(desc.state, DuctButtonStateFlags::Disabled),
        .hasIcon = hasIcon,
        .iconRole = desc.iconRole,
        .fontRole = desc.fontRole,
        .width = desc.width,
        .height = desc.height,
        .iconSize = desc.iconSize,
        .iconOffsetX = desc.iconOffsetX,
        .labelOffsetX = desc.labelOffsetX,
    };
}

[[nodiscard]] auto DrawButton(const dgui::DguiContext& context, const DuctButtonDesc& desc,
                              bool hasIcon, bool iconOnly) -> Result<DuctButtonResult> {
    auto valid = ValidateDesc(context, desc, hasIcon);
    if (valid.IsErr()) {
        return Result<DuctButtonResult>::Err(std::move(valid).TakeError());
    }
    auto drawn = iconOnly ? dgui::IconButton(context, MakeDguiDesc(desc, true))
                          : dgui::Button(context, MakeDguiDesc(desc, hasIcon));
    if (drawn.IsErr()) {
        return Result<DuctButtonResult>::Err(std::move(drawn).TakeError());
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
