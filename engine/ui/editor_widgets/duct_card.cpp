#include "engine/ui/editor_widgets/duct_card.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateDesc(const DuctCardDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctCard requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctCard requires finite non-empty geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != DuctCardKind::ProjectManagerTemplate) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctCard kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale) || desc.scale <= 0.0F || desc.scale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctCard requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto DuctCard(const dgui::DguiContext& context, dgui::DguiCanvas& canvas, const DuctCardDesc& desc)
    -> Result<DuctCardResult> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY(detail::ValidateContext(context, "DuctCard"));
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<DuctCardResult>::Err(
            ErrorCode::InvalidData, "DuctCard requires an active theme", ErrorSubsystem::Editor);
    }
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctCardResult>::Err(ErrorCode::InvalidData,
                                           "DuctCard requires a canvas from the active DGUI frame",
                                           ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(
        auto interaction,
        canvas.HitTarget({.id = desc.id, .rect = desc.rect, .disabled = desc.disabled}));
    const auto interactionState =
        dgui::ResolveDguiButtonInteractionState(interaction, desc.disabled, desc.selected);
    DUCT_TRY(detail::DrawProjectManagerSelectableChrome(context, canvas, desc.rect, interaction,
                                                        desc.selected, desc.scale));
    return Result<DuctCardResult>::Ok({
        .interaction = interaction,
        .interactionState = interactionState,
    });
}

} // namespace duct::editor_widgets
