#include "engine/ui/editor_widgets/duct_tab.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_pane_tab_style.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

namespace duct::editor_widgets {

namespace {

constexpr float kBasicLabelRounding = 2.0F;
constexpr float kBasicIconRounding = 1.5F;
constexpr float kBasicIconSize = 14.0F;
constexpr float kBasicIconOriginX = 8.0F;
constexpr float kBasicIconOriginY = 6.0F;
constexpr float kBasicIconLabelInset = 28.0F;
constexpr float kWorkspaceTextInset = 12.0F;
constexpr float kWorkspaceTopAccent = 1.0F;
constexpr float kWorkspaceBottomAccent = 2.0F;

struct TabRecipe {
    bool fillIdle = false;
    bool selectedAccents = false;
    bool underline = false;
    bool clipLabel = false;
    bool leadingIcon = false;
    bool hoverPromotesText = false;
    bool metricsAreResolved = false;
    float rounding = 0.0F;
    dgui::RectRoundedCorners roundedCorners = dgui::RectRoundedCorners::All;
    float iconSize = 0.0F;
    float iconOriginX = 0.0F;
    float iconOriginY = 0.0F;
    float iconLabelInset = 0.0F;
    ui_theme::ColorRole selectedFill = ui_theme::ColorRole::SurfaceActive;
    ui_theme::ColorRole hoverFill = ui_theme::ColorRole::SurfaceRaisedHover;
    ui_theme::ColorRole idleFill = ui_theme::ColorRole::TabInactive;
};

[[nodiscard]] auto Scale(const TabDesc& desc, float value) noexcept -> float {
    return value * desc.scale.Value();
}

[[nodiscard]] auto RecipeFor(const TabDesc& desc,
                             const std::optional<PaneTabStyle>& paneStyle) noexcept -> TabRecipe {
    if (desc.kind == TabKind::Workspace) {
        return {
            .fillIdle = true,
            .selectedAccents = true,
            .clipLabel = true,
            .selectedFill = ui_theme::ColorRole::SurfaceActive,
        };
    }
    if (desc.kind == TabKind::Pane && paneStyle.has_value()) {
        return {
            .fillIdle = true,
            .leadingIcon = true,
            .hoverPromotesText = true,
            .metricsAreResolved = true,
            .rounding = paneStyle->rounding,
            .roundedCorners = dgui::RectRoundedCorners::Top,
            .iconSize = paneStyle->iconSize,
            .iconOriginX = paneStyle->horizontalPadding,
            .iconLabelInset =
                paneStyle->horizontalPadding + paneStyle->iconSize + paneStyle->iconLabelGap,
            .selectedFill = ui_theme::ColorRole::SurfaceSelected,
        };
    }
    if (desc.icon.has_value()) {
        return {
            .leadingIcon = true,
            .hoverPromotesText = true,
            .rounding = kBasicIconRounding,
            .iconSize = kBasicIconSize,
            .iconOriginX = kBasicIconOriginX,
            .iconOriginY = kBasicIconOriginY,
            .iconLabelInset = kBasicIconLabelInset,
            .selectedFill = ui_theme::ColorRole::SurfaceSelected,
        };
    }
    return {
        .underline = true,
        .hoverPromotesText = true,
        .rounding = kBasicLabelRounding,
        .hoverFill = ui_theme::ColorRole::SurfaceControlHover,
    };
}

[[nodiscard]] auto ValidateDesc(const TabDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Tab requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Tab requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Tab requires a label",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != TabKind::Basic && desc.kind != TabKind::Pane &&
        desc.kind != TabKind::Workspace) {
        return Result<void>::Err(ErrorCode::InvalidData, "Tab kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (static_cast<std::size_t>(desc.fontRole) >= ui_theme::kFontRoleCount) {
        return Result<void>::Err(ErrorCode::InvalidData, "Tab font role is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData, "Tab requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveRecipeMetric(const TabDesc& desc, const TabRecipe& recipe,
                                       float value) noexcept -> float {
    return recipe.metricsAreResolved ? value : Scale(desc, value);
}

[[nodiscard]] auto DrawTabFill(dgui::Canvas& canvas, const TabDesc& desc, const TabRecipe& recipe,
                               dgui::Color color) -> Result<void> {
    const float rounding = ResolveRecipeMetric(desc, recipe, recipe.rounding);
    return canvas.AddRectFilled(desc.rect.min, desc.rect.max, color, rounding,
                                recipe.roundedCorners);
}

[[nodiscard]] auto ResolveColor(const dgui::Context& context, ui_theme::ColorRole role)
    -> Result<dgui::Color> {
    return context.ResolveColor(role);
}

[[nodiscard]] auto FillFor(const TabRecipe& recipe, const TabDesc& desc,
                           dgui::ButtonInteractionState state, dgui::Color selected,
                           dgui::Color hover, dgui::Color idle) -> std::optional<dgui::Color> {
    if (desc.selected && !recipe.underline) {
        return selected;
    }
    if (!desc.disabled && (state == dgui::ButtonInteractionState::Hovered ||
                           state == dgui::ButtonInteractionState::Pressed)) {
        return hover;
    }
    if (recipe.fillIdle) {
        return idle;
    }
    return std::nullopt;
}

[[nodiscard]] auto TextRole(const TabRecipe& recipe, const TabDesc& desc,
                            const dgui::InteractionResult& interaction) -> ui_theme::ColorRole {
    if (desc.disabled || desc.ghost) {
        return ui_theme::ColorRole::TextDisabled;
    }
    if (desc.selected ||
        (recipe.hoverPromotesText && (interaction.hovered || interaction.pressed))) {
        return ui_theme::ColorRole::TextPrimary;
    }
    return ui_theme::ColorRole::TextSecondary;
}

} // namespace

auto Tab(const dgui::Context& context, dgui::Canvas& canvas, const TabDesc& desc)
    -> Result<TabResult> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY(detail::ValidateContext(context, "Tab"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<TabResult>::Err(ErrorCode::InvalidData,
                                      "Tab requires a canvas from the active DGUI frame",
                                      ErrorSubsystem::Editor);
    }
    if (desc.icon.has_value()) {
        DUCT_TRY(detail::ValidateIconRole(context, *desc.icon, "Tab"));
    }

    std::optional<PaneTabStyle> paneStyle;
    if (desc.kind == TabKind::Pane) {
        DUCT_TRY_ASSIGN(auto resolved, ResolvePaneTabStyle(context));
        paneStyle = resolved;
    }
    const TabRecipe recipe = RecipeFor(desc, paneStyle);
    DUCT_TRY_ASSIGN(auto font, context.ResolveFont(desc.fontRole));
    DUCT_TRY_ASSIGN(auto selectedFill, ResolveColor(context, recipe.selectedFill));
    DUCT_TRY_ASSIGN(auto hoverFill, ResolveColor(context, recipe.hoverFill));
    DUCT_TRY_ASSIGN(auto idleFill, ResolveColor(context, recipe.idleFill));
    DUCT_TRY_ASSIGN(auto accent, ResolveColor(context, ui_theme::ColorRole::Accent));
    dgui::InteractionResult interaction{};
    if (!desc.ghost) {
        DUCT_TRY_ASSIGN(interaction,
                        canvas.HitTarget({.id = desc.id,
                                          .rect = desc.rect,
                                          .disabled = desc.disabled || !desc.interactionEnabled}));
    } else {
        constexpr std::uint8_t kGhostAlpha = 112U;
        selectedFill = dgui::WithAlpha(selectedFill, kGhostAlpha);
        hoverFill = dgui::WithAlpha(hoverFill, kGhostAlpha);
        idleFill = dgui::WithAlpha(idleFill, kGhostAlpha);
        accent = dgui::WithAlpha(accent, kGhostAlpha);
    }
    const auto state =
        dgui::ResolveButtonInteractionState(interaction, desc.disabled, desc.selected);
    if (const auto fill = FillFor(recipe, desc, state, selectedFill, hoverFill, idleFill)) {
        DUCT_TRY(DrawTabFill(canvas, desc, recipe, *fill));
    }
    if (recipe.selectedAccents && desc.selected) {
        const float top = Scale(desc, kWorkspaceTopAccent);
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min,
                                      {.x = desc.rect.max.x, .y = desc.rect.min.y + top}, accent));
    }
    if ((recipe.selectedAccents || recipe.underline) && desc.selected) {
        const float bottom = Scale(desc, kWorkspaceBottomAccent);
        DUCT_TRY(canvas.AddRectFilled({.x = desc.rect.min.x, .y = desc.rect.max.y - bottom},
                                      desc.rect.max, accent));
    }

    DUCT_TRY_ASSIGN(auto textColor, ResolveColor(context, TextRole(recipe, desc, interaction)));
    if (desc.ghost) {
        textColor = dgui::WithAlpha(textColor, 144U);
    }
    if (recipe.leadingIcon && desc.icon.has_value()) {
        const float iconSize = ResolveRecipeMetric(desc, recipe, recipe.iconSize);
        const dgui::Vec2 iconMin{
            .x = desc.rect.min.x + ResolveRecipeMetric(desc, recipe, recipe.iconOriginX),
            .y = recipe.metricsAreResolved
                     ? desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F
                     : desc.rect.min.y + ResolveRecipeMetric(desc, recipe, recipe.iconOriginY)};
        DUCT_TRY(canvas.AddIcon(*desc.icon, iconMin,
                                {.x = iconMin.x + iconSize, .y = iconMin.y + iconSize}, textColor));
        DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(font, desc.label));
        DUCT_TRY(canvas.AddText(
            font,
            {.x = desc.rect.min.x + ResolveRecipeMetric(desc, recipe, recipe.iconLabelInset),
             .y = desc.rect.min.y + (desc.rect.Height() - measured.y) * 0.5F},
            textColor, desc.label));
    } else if (recipe.clipLabel) {
        DUCT_TRY(canvas.AddTextClipped(
            font,
            {.x = desc.rect.min.x + Scale(desc, kWorkspaceTextInset),
             .y = desc.rect.min.y + (desc.rect.Height() - font.sizePx) * 0.5F},
            textColor, desc.label, desc.rect.min, desc.rect.max));
    } else {
        DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(font, desc.label));
        const dgui::Rect textRect = dgui::CenterInRect(desc.rect, measured);
        DUCT_TRY(canvas.AddText(font, textRect.min, textColor, desc.label));
    }

    return Result<TabResult>::Ok({
        .interaction = interaction,
        .interactionState = state,
    });
}

} // namespace duct::editor_widgets
