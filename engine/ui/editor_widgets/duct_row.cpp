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

[[nodiscard]] auto Scale(const DuctRowDesc& desc, float value) noexcept -> float {
    return value * desc.scale;
}

[[nodiscard]] auto ValidateDesc(const DuctRowDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctRow requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect) ||
        !dgui::IsFiniteNonEmptyRect(desc.primaryActionRect) ||
        desc.primaryActionRect.min.x < desc.rect.min.x ||
        desc.primaryActionRect.min.y < desc.rect.min.y ||
        desc.primaryActionRect.max.x > desc.rect.max.x ||
        desc.primaryActionRect.max.y > desc.rect.max.y) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctRow requires finite primary action geometry within its row",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != DuctRowKind::Tree && desc.kind != DuctRowKind::Property &&
        desc.kind != DuctRowKind::Log && desc.kind != DuctRowKind::ProjectManagerProject) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctRow kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale) || desc.scale <= 0.0F || desc.scale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctRow requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const ui_theme::UiThemeRuntimeStore& theme,
                                ui_theme::UiColorRole role) -> Result<dgui::DguiColor> {
    DUCT_TRY_ASSIGN(auto color, ui_theme::TryColor(theme, role));
    return Result<dgui::DguiColor>::Ok(dgui::PackColor(color));
}

} // namespace

auto DuctRow(const dgui::DguiContext& context, dgui::DguiCanvas& canvas, const DuctRowDesc& desc)
    -> Result<DuctRowResult> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY(detail::ValidateContext(context, "DuctRow"));
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<DuctRowResult>::Err(
            ErrorCode::InvalidData, "DuctRow requires an active theme", ErrorSubsystem::Editor);
    }
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<DuctRowResult>::Err(ErrorCode::InvalidData,
                                          "DuctRow requires a canvas from the active DGUI frame",
                                          ErrorSubsystem::Editor);
    }

    DUCT_TRY_ASSIGN(auto interaction,
                    canvas.HitTarget({.id = desc.id,
                                      .rect = desc.primaryActionRect,
                                      .disabled = desc.disabled || !desc.interactionEnabled}));
    const auto interactionState =
        dgui::ResolveDguiButtonInteractionState(interaction, desc.disabled, desc.selected);
    if (desc.kind == DuctRowKind::Property) {
        return Result<DuctRowResult>::Ok({
            .interaction = interaction,
            .interactionState = interactionState,
        });
    }
    if (desc.kind == DuctRowKind::Log) {
        DUCT_TRY_ASSIGN(const auto raised,
                        ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::SurfaceRaised));
        DUCT_TRY_ASSIGN(
            const auto raisedHover,
            ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::SurfaceRaisedHover));
        if (interaction.hovered) {
            DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max,
                                          dgui::WithAlpha(raisedHover, desc.hoverFillAlpha)));
        } else if (desc.alternate && desc.alternateFillAlpha != 0) {
            DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max,
                                          dgui::WithAlpha(raised, desc.alternateFillAlpha)));
        }
        return Result<DuctRowResult>::Ok({
            .interaction = interaction,
            .interactionState = interactionState,
        });
    }
    if (desc.kind == DuctRowKind::ProjectManagerProject) {
        DUCT_TRY(detail::DrawProjectManagerSelectableChrome(context, canvas, desc.rect, interaction,
                                                            desc.selected, desc.scale));
        return Result<DuctRowResult>::Ok({
            .interaction = interaction,
            .interactionState = interactionState,
        });
    }

    DUCT_TRY_ASSIGN(const auto selectedFill,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::SurfaceSelected));
    DUCT_TRY_ASSIGN(const auto hoverFill,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::SurfaceRaisedHover));
    DUCT_TRY_ASSIGN(const auto accent,
                    ResolveColor(*context.Ui()->theme, ui_theme::UiColorRole::Accent));
    if (desc.selected || interactionState == dgui::DguiButtonInteractionState::Hovered ||
        interactionState == dgui::DguiButtonInteractionState::Pressed) {
        const auto fill = desc.selected ? selectedFill : hoverFill;
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max,
                                      desc.dimmed ? dgui::WithAlpha(fill, kDimmedBackgroundAlpha)
                                                  : fill));
    }
    if (desc.selected) {
        const float accentWidth = Scale(desc, kSelectedAccentWidth);
        DUCT_TRY(canvas.AddRectFilled(
            desc.rect.min, {.x = desc.rect.min.x + accentWidth, .y = desc.rect.max.y},
            desc.dimmed ? dgui::WithAlpha(accent, kDimmedAccentAlpha) : accent));
    }
    return Result<DuctRowResult>::Ok({
        .interaction = interaction,
        .interactionState = interactionState,
    });
}

} // namespace duct::editor_widgets
