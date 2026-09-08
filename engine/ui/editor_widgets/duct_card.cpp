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

[[nodiscard]] auto ValidateDesc(const CardDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Card requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Card requires finite non-empty geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != CardKind::ProjectManagerTemplate) {
        return Result<void>::Err(ErrorCode::InvalidData, "Card kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Card requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto Card(const dgui::Context& context, dgui::Canvas& canvas, const CardDesc& desc)
    -> Result<CardResult> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY(detail::ValidateContext(context, "Card"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<CardResult>::Err(ErrorCode::InvalidData,
                                           "Card requires a canvas from the active DGUI frame",
                                           ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(
        auto interaction,
        canvas.HitTarget({.id = desc.id, .rect = desc.rect, .disabled = desc.disabled}));
    const auto interactionState =
        dgui::ResolveButtonInteractionState(interaction, desc.disabled, desc.selected);
    DUCT_TRY(detail::DrawProjectManagerSelectableChrome(context, canvas, desc.rect, interaction,
                                                        desc.selected, desc.scale.Value()));
    return Result<CardResult>::Ok({
        .interaction = interaction,
        .interactionState = interactionState,
    });
}

} // namespace duct::editor_widgets
