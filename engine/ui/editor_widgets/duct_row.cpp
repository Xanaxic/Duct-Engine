#include "engine/ui/editor_widgets/duct_row.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>
#include <cstddef>

namespace duct::editor_widgets {

namespace {

constexpr float kSelectedAccentWidth = 2.0F;
constexpr std::uint8_t kDimmedBackgroundAlpha = 144;
constexpr std::uint8_t kDimmedAccentAlpha = 128;

[[nodiscard]] auto Scale(const RowDesc& desc, float value) noexcept -> float {
    return value * desc.scale.Value();
}

[[nodiscard]] auto ValidateDesc(const RowDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Row requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect) ||
        !dgui::IsFiniteNonEmptyRect(desc.primaryActionRect) ||
        desc.primaryActionRect.min.x < desc.rect.min.x ||
        desc.primaryActionRect.min.y < desc.rect.min.y ||
        desc.primaryActionRect.max.x > desc.rect.max.x ||
        desc.primaryActionRect.max.y > desc.rect.max.y) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Row requires finite primary action geometry within its row",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != RowKind::Navigation && desc.kind != RowKind::Tree &&
        desc.kind != RowKind::Property && desc.kind != RowKind::Log &&
        desc.kind != RowKind::ProjectManagerProject) {
        return Result<void>::Err(ErrorCode::InvalidData, "Row kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData, "Row requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const dgui::Context& context, ui_theme::ColorRole role)
    -> Result<dgui::Color> {
    return context.ResolveColor(role);
}

} // namespace

auto Row(const dgui::Context& context, dgui::Canvas& canvas, const RowDesc& desc)
    -> Result<RowResult> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY(detail::ValidateContext(context, "Row"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<RowResult>::Err(ErrorCode::InvalidData,
                                      "Row requires a canvas from the active DGUI frame",
                                      ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto interaction,
                    canvas.HitTarget({.id = desc.id,
                                      .rect = desc.primaryActionRect,
                                      .disabled = desc.disabled || !desc.interactionEnabled}));
    const auto interactionState =
        dgui::ResolveButtonInteractionState(interaction, desc.disabled, desc.selected);
    if (desc.kind == RowKind::Property) {
        return Result<RowResult>::Ok({
            .interaction = interaction,
            .interactionState = interactionState,
        });
    }
    if (desc.kind == RowKind::Log) {
        DUCT_TRY_ASSIGN(const auto raised,
                        ResolveColor(context, ui_theme::ColorRole::SurfaceRaised));
        DUCT_TRY_ASSIGN(const auto raisedHover,
                        ResolveColor(context, ui_theme::ColorRole::SurfaceRaisedHover));
        if (desc.selected) {
            DUCT_TRY_ASSIGN(const auto selected,
                            ResolveColor(context, ui_theme::ColorRole::SurfaceSelected));
            DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, selected));
        } else if (interaction.hovered) {
            DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max,
                                          dgui::WithAlpha(raisedHover, desc.hoverFillAlpha)));
        } else if (desc.alternate && desc.alternateFillAlpha != 0) {
            DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max,
                                          dgui::WithAlpha(raised, desc.alternateFillAlpha)));
        }
        return Result<RowResult>::Ok({
            .interaction = interaction,
            .interactionState = interactionState,
        });
    }
    if (desc.kind == RowKind::ProjectManagerProject) {
        DUCT_TRY(detail::DrawProjectManagerSelectableChrome(context, canvas, desc.rect, interaction,
                                                            desc.selected, desc.scale.Value()));
        return Result<RowResult>::Ok({
            .interaction = interaction,
            .interactionState = interactionState,
        });
    }

    DUCT_TRY_ASSIGN(const auto selectedFill,
                    ResolveColor(context, ui_theme::ColorRole::SurfaceSelected));
    DUCT_TRY_ASSIGN(const auto hoverFill,
                    ResolveColor(context, ui_theme::ColorRole::SurfaceRaisedHover));
    DUCT_TRY_ASSIGN(const auto accent, ResolveColor(context, ui_theme::ColorRole::Accent));
    const bool navigation = desc.kind == RowKind::Navigation;
    if (desc.selected || interactionState == dgui::ButtonInteractionState::Hovered ||
        interactionState == dgui::ButtonInteractionState::Pressed) {
        const auto fill = desc.selected ? selectedFill : hoverFill;
        DUCT_TRY(
            canvas.AddRectFilled(desc.rect.min, desc.rect.max,
                                 desc.dimmed ? dgui::WithAlpha(fill, kDimmedBackgroundAlpha) : fill,
                                 navigation ? Scale(desc, 4.0F) : 0.0F));
    }
    if (desc.selected) {
        const float inset = navigation ? Scale(desc, 4.0F) : 0.0F;
        const float accentWidth = Scale(desc, kSelectedAccentWidth);
        DUCT_TRY(
            canvas.AddRectFilled({desc.rect.min.x, desc.rect.min.y + inset},
                                 {.x = desc.rect.min.x + accentWidth, .y = desc.rect.max.y - inset},
                                 desc.dimmed ? dgui::WithAlpha(accent, kDimmedAccentAlpha) : accent,
                                 navigation ? Scale(desc, 1.0F) : 0.0F));
    }
    return Result<RowResult>::Ok({
        .interaction = interaction,
        .interactionState = interactionState,
    });
}

} // namespace duct::editor_widgets
