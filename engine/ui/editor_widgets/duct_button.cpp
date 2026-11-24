#include "engine/ui/editor_widgets/duct_button.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace duct::editor_widgets {

namespace {

constexpr float kProjectManagerRounding = 4.0F;
constexpr float kProjectManagerIconSize = 24.0F;
constexpr float kProjectManagerIconTextGap = 10.0F;
constexpr float kProjectManagerInset = 8.0F;
constexpr float kProjectManagerMinActionWidth = 160.0F;
constexpr float kProjectManagerIconColumnRatio = 0.28F;
constexpr float kProjectManagerTextColumnOffset = 30.0F;
constexpr float kDialogRounding = 4.0F;
constexpr float kAssetCommandRounding = 2.0F;
constexpr float kAssetQuietRounding = 1.5F;
constexpr float kAssetAddIcon = 17.0F;
constexpr float kAssetCommandIcon = 15.0F;
constexpr float kAssetNavIcon = 14.0F;
constexpr float kAssetToggleInset = 6.0F;
constexpr float kAssetLabelInset = 27.0F;
constexpr float kConsoleRounding = 2.0F;
constexpr float kConsoleMarkerInset = 5.0F;
constexpr float kWorkspaceEmptyRounding = 2.0F;
constexpr float kModalCloseRounding = 4.0F;
constexpr float kModalCloseIconInset = 8.0F;
constexpr std::uint8_t kMutedIconAlpha = 96;
constexpr std::uint8_t kDisabledLightFaceAlpha = 68;
constexpr std::uint8_t kConsoleExecuteBorderAlpha = 84;

struct ResolvedButtonStyle {
    ui_theme::FontBinding font{};
    dgui::Color raised = 0;
    dgui::Color raisedHover = 0;
    dgui::Color control = 0;
    dgui::Color controlHover = 0;
    dgui::Color controlActive = 0;
    dgui::Color selected = 0;
    dgui::Color popup = 0;
    dgui::Color chrome = 0;
    dgui::Color border = 0;
    dgui::Color borderStrong = 0;
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color muted = 0;
    dgui::Color textOnAccent = 0;
    dgui::Color accent = 0;
    dgui::Color accentHover = 0;
    dgui::Color accentHigh = 0;
    dgui::Color error = 0;
    dgui::Color danger = 0;
    dgui::Color dangerHover = 0;
};

struct ChromeColors {
    dgui::Color fill = 0;
    dgui::Color border = 0;
    dgui::Color foreground = 0;
    dgui::Color icon = 0;
    bool drawFill = true;
    bool drawBorder = false;
    bool drawMarker = false;
    dgui::Color marker = 0;
    float rounding = 0.0F;
    float markerInset = 0.0F;
    float markerThickness = 2.0F;
};

[[nodiscard]] auto Scale(const ButtonDesc& desc, float value) noexcept -> float {
    return value * desc.scale.Value();
}

[[nodiscard]] auto KindInRange(ButtonKind kind) noexcept -> bool {
    switch (kind) {
    case ButtonKind::ProjectManagerMain:
    case ButtonKind::ProjectManagerModalFooter:
    case ButtonKind::Dialog:
    case ButtonKind::AssetToolbar:
    case ButtonKind::ConsoleToolbar:
    case ButtonKind::WorkspaceEmpty:
    case ButtonKind::ModalClose:
        return true;
    }
    return false;
}

[[nodiscard]] auto PresentationInRange(ButtonPresentation presentation) noexcept -> bool {
    switch (presentation) {
    case ButtonPresentation::Text:
    case ButtonPresentation::Icon:
    case ButtonPresentation::IconAndText:
        return true;
    }
    return false;
}

[[nodiscard]] auto AssetTreatmentInRange(ButtonAssetTreatment treatment) noexcept -> bool {
    switch (treatment) {
    case ButtonAssetTreatment::Command:
    case ButtonAssetTreatment::Navigation:
    case ButtonAssetTreatment::Toggle:
        return true;
    }
    return false;
}

[[nodiscard]] auto HasIcon(const ButtonDesc& desc) noexcept -> bool {
    return desc.presentation == ButtonPresentation::Icon ||
           desc.presentation == ButtonPresentation::IconAndText;
}

[[nodiscard]] auto HasLabel(const ButtonDesc& desc) noexcept -> bool {
    return desc.presentation != ButtonPresentation::Icon && !desc.label.empty();
}

[[nodiscard]] auto ValidateKindContract(const ButtonDesc& desc) -> Result<void> {
    switch (desc.kind) {
    case ButtonKind::ModalClose:
        if (desc.semantics.role != ActionRole::Utility ||
            desc.semantics.effect != ActionEffect::Normal ||
            desc.presentation != ButtonPresentation::Icon) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Button ModalClose requires Utility + Normal icon",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    case ButtonKind::WorkspaceEmpty:
        if (desc.semantics.effect != ActionEffect::Normal ||
            desc.semantics.role == ActionRole::Utility ||
            desc.presentation != ButtonPresentation::Text) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Button WorkspaceEmpty requires Primary/Secondary text",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    case ButtonKind::AssetToolbar:
        if (desc.semantics.role != ActionRole::Utility ||
            desc.semantics.effect != ActionEffect::Normal) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Button AssetToolbar requires Utility + Normal",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    case ButtonKind::ConsoleToolbar:
        if (desc.semantics.effect != ActionEffect::Normal ||
            (desc.semantics.role != ActionRole::Utility &&
             desc.semantics.role != ActionRole::Primary)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Button ConsoleToolbar requires Utility or Primary",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    case ButtonKind::Dialog:
        if (desc.semantics.role == ActionRole::Utility) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Button Dialog does not accept Utility actions",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    case ButtonKind::ProjectManagerMain:
    case ButtonKind::ProjectManagerModalFooter:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "Button kind is out of range",
                             ErrorSubsystem::Editor);
}

[[nodiscard]] auto ValidateDesc(const ButtonDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Button requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != ButtonKind::WorkspaceEmpty && !dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Button requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind == ButtonKind::WorkspaceEmpty && !dgui::IsFiniteRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Button WorkspaceEmpty requires finite geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!KindInRange(desc.kind) || !PresentationInRange(desc.presentation)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Button kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!AssetTreatmentInRange(desc.assetTreatment)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Button asset treatment is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != ButtonKind::AssetToolbar &&
        desc.assetTreatment != ButtonAssetTreatment::Command) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Button asset treatment requires AssetToolbar kind",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind == ButtonKind::AssetToolbar &&
        desc.assetTreatment != ButtonAssetTreatment::Command &&
        desc.presentation != ButtonPresentation::Icon) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Button AssetToolbar navigation and toggle require an icon",
                                 ErrorSubsystem::Editor);
    }
    if (!IsValid(desc.semantics)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Button semantics are invalid",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData, "Button requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    if (desc.presentation != ButtonPresentation::Icon && desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Button requires a stable label",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateKindContract(desc));
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const dgui::Context& context, ui_theme::ColorRole role)
    -> Result<dgui::Color> {
    return context.ResolveColor(role);
}

[[nodiscard]] auto ResolveStyle(const dgui::Context& context, const ButtonDesc& desc)
    -> Result<ResolvedButtonStyle> {
    DUCT_TRY(detail::ValidateContext(context, "Button"));
    if (HasIcon(desc)) {
        DUCT_TRY(detail::ValidateIconRole(context, desc.iconRole, "Button"));
    }
    DUCT_TRY_ASSIGN(auto font, context.ResolveFont(desc.fontRole));
    DUCT_TRY_ASSIGN(auto raised, ResolveColor(context, ui_theme::ColorRole::SurfaceRaised));
    DUCT_TRY_ASSIGN(auto raisedHover,
                    ResolveColor(context, ui_theme::ColorRole::SurfaceRaisedHover));
    DUCT_TRY_ASSIGN(auto control, ResolveColor(context, ui_theme::ColorRole::SurfaceControl));
    DUCT_TRY_ASSIGN(auto controlHover,
                    ResolveColor(context, ui_theme::ColorRole::SurfaceControlHover));
    DUCT_TRY_ASSIGN(auto controlActive, ResolveColor(context, ui_theme::ColorRole::SurfaceActive));
    DUCT_TRY_ASSIGN(auto selected, ResolveColor(context, ui_theme::ColorRole::SurfaceSelected));
    DUCT_TRY_ASSIGN(auto popup, ResolveColor(context, ui_theme::ColorRole::SurfacePopup));
    DUCT_TRY_ASSIGN(auto chrome, ResolveColor(context, ui_theme::ColorRole::SurfaceChrome));
    DUCT_TRY_ASSIGN(auto border, ResolveColor(context, ui_theme::ColorRole::Border));
    DUCT_TRY_ASSIGN(auto borderStrong, ResolveColor(context, ui_theme::ColorRole::BorderStrong));
    DUCT_TRY_ASSIGN(auto text, ResolveColor(context, ui_theme::ColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto textSecondary, ResolveColor(context, ui_theme::ColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto muted, ResolveColor(context, ui_theme::ColorRole::TextDisabled));
    DUCT_TRY_ASSIGN(auto textOnAccent, ResolveColor(context, ui_theme::ColorRole::TextOnAccent));
    DUCT_TRY_ASSIGN(auto accent, ResolveColor(context, ui_theme::ColorRole::Accent));
    DUCT_TRY_ASSIGN(auto accentHover, ResolveColor(context, ui_theme::ColorRole::AccentHovered));
    DUCT_TRY_ASSIGN(auto error, ResolveColor(context, ui_theme::ColorRole::Error));
    DUCT_TRY_ASSIGN(auto danger, ResolveColor(context, ui_theme::ColorRole::Danger));
    DUCT_TRY_ASSIGN(auto dangerHover, ResolveColor(context, ui_theme::ColorRole::DangerHovered));
    return Result<ResolvedButtonStyle>::Ok({
        .font = font,
        .raised = raised,
        .raisedHover = raisedHover,
        .control = control,
        .controlHover = controlHover,
        .controlActive = controlActive,
        .selected = selected,
        .popup = popup,
        .chrome = chrome,
        .border = border,
        .borderStrong = borderStrong,
        .text = text,
        .textSecondary = textSecondary,
        .muted = muted,
        .textOnAccent = textOnAccent,
        .accent = accent,
        .accentHover = accentHover,
        .accentHigh = accentHover,
        .error = error,
        .danger = danger,
        .dangerHover = dangerHover,
    });
}

[[nodiscard]] auto ManagerChrome(const ButtonDesc& desc, const dgui::InteractionResult& hit,
                                 const ResolvedButtonStyle& style) noexcept -> ChromeColors {
    const bool utility = desc.semantics.role == ActionRole::Utility;
    ChromeColors chrome{
        .fill = hit.hovered ? style.controlHover : style.raised,
        .border = utility ? style.border : (hit.hovered ? style.borderStrong : style.border),
        .foreground = desc.disabled ? style.muted : (utility ? style.textSecondary : style.text),
        .drawFill = true,
        .drawBorder = true,
        .rounding = kProjectManagerRounding,
    };
    if (!desc.disabled && desc.semantics.effect == ActionEffect::DestructiveCommit) {
        chrome.fill = hit.hovered ? style.dangerHover : style.danger;
        chrome.border = chrome.fill;
        chrome.foreground = style.textOnAccent;
    } else if (!desc.disabled && desc.semantics.effect == ActionEffect::DestructiveEntry) {
        chrome.foreground = style.error;
        chrome.border = hit.hovered ? style.error : style.border;
    } else if (!desc.disabled && desc.semantics.role == ActionRole::Primary) {
        chrome.fill = hit.hovered ? style.accentHover : style.accent;
        chrome.border = chrome.fill;
        chrome.foreground = style.textOnAccent;
    } else if (utility && desc.selected) {
        chrome.fill = style.selected;
        chrome.border = style.accent;
        chrome.foreground = style.accent;
    }
    const bool pressFillsPopup =
        hit.active && ((desc.kind == ButtonKind::ProjectManagerMain &&
                        desc.semantics.role != ActionRole::Primary &&
                        desc.semantics.effect != ActionEffect::DestructiveCommit) ||
                       (desc.kind == ButtonKind::ProjectManagerModalFooter &&
                        desc.semantics.role == ActionRole::Secondary &&
                        desc.semantics.effect == ActionEffect::Normal));
    if (pressFillsPopup) {
        chrome.fill = style.popup;
    }
    chrome.icon = desc.iconTone == ButtonIconTone::Accent ? style.accent : chrome.foreground;
    return chrome;
}

[[nodiscard]] auto DialogChrome(const ButtonDesc& desc, const dgui::InteractionResult& hit,
                                const ResolvedButtonStyle& style) noexcept -> ChromeColors {
    ChromeColors chrome{
        .fill =
            hit.active ? style.controlActive : (hit.hovered ? style.controlHover : style.control),
        .border = style.border,
        .foreground = desc.disabled ? style.muted : style.text,
        .drawFill = true,
        .drawBorder = true,
        .rounding = kDialogRounding,
    };
    if (desc.disabled) {
        chrome.icon = chrome.foreground;
        return chrome;
    }
    if (desc.selected) {
        chrome.fill = style.selected;
        chrome.border = style.accent;
        return chrome;
    }
    if (desc.semantics.effect == ActionEffect::DestructiveCommit) {
        chrome.fill = hit.hovered ? style.dangerHover : style.danger;
        chrome.border = chrome.fill;
        chrome.foreground = style.textOnAccent;
        return chrome;
    }
    if (desc.semantics.effect == ActionEffect::DestructiveEntry) {
        chrome.foreground = style.danger;
        chrome.border = style.danger;
        return chrome;
    }
    if (desc.semantics.role == ActionRole::Primary) {
        chrome.fill = hit.active ? style.accent : (hit.hovered ? style.accentHover : style.accent);
        chrome.border = chrome.fill;
        chrome.foreground = style.textOnAccent;
    } else if (desc.semantics.role == ActionRole::Secondary) {
        chrome.fill = hit.active    ? style.controlActive
                      : hit.hovered ? style.raisedHover
                                    : style.raised;
        chrome.border = hit.active || hit.hovered ? style.borderStrong : style.border;
    }
    chrome.icon = chrome.foreground;
    return chrome;
}

[[nodiscard]] auto AssetChrome(const ButtonDesc& desc, const dgui::InteractionResult& hit,
                               const ResolvedButtonStyle& style) noexcept -> ChromeColors {
    const bool lit = desc.selected || hit.hovered || hit.active;
    const bool toggle = desc.assetTreatment == ButtonAssetTreatment::Toggle;
    const bool navigation = desc.assetTreatment == ButtonAssetTreatment::Navigation;
    dgui::Color fill = 0;
    if (toggle) {
        fill = desc.selected ? style.selected : (hit.hovered ? style.raisedHover : style.control);
    } else if (desc.persistentSurface) {
        fill = hit.active ? style.selected : (hit.hovered ? style.raisedHover : style.raised);
    } else if (hit.hovered || hit.active) {
        fill = hit.active ? style.selected : style.raisedHover;
    }
    const dgui::Color foreground =
        desc.disabled ? (navigation ? style.muted : dgui::WithAlpha(style.muted, kMutedIconAlpha))
                      : ((desc.selected || hit.hovered) ? style.text : style.textSecondary);
    ChromeColors chrome{
        .fill = fill,
        .foreground = foreground,
        .drawFill = desc.persistentSurface || lit,
        .drawMarker = desc.selected,
        .marker = style.accent,
        .rounding = toggle || desc.persistentSurface || desc.selected ? kAssetCommandRounding
                                                                      : kAssetQuietRounding,
        .markerInset = 3.0F,
    };
    chrome.icon = desc.disabled ? chrome.foreground
                                : (desc.iconTone == ButtonIconTone::Accent ? style.accentHigh
                                                                           : chrome.foreground);
    return chrome;
}

[[nodiscard]] auto ConsoleChrome(const ButtonDesc& desc, const dgui::InteractionResult& hit,
                                 const ResolvedButtonStyle& style) noexcept -> ChromeColors {
    ChromeColors chrome{
        .fill = desc.selected ? style.raised
                              : (hit.hovered ? style.raisedHover
                                             : (desc.persistentSurface ? style.raised : 0)),
        .border = dgui::WithAlpha(style.border, kConsoleExecuteBorderAlpha),
        .foreground = (desc.selected || hit.hovered) ? style.text : style.textSecondary,
        .drawFill = desc.selected || desc.persistentSurface || hit.hovered,
        .drawBorder = desc.persistentSurface,
        .drawMarker = desc.selected,
        .marker = desc.marker != 0 ? desc.marker : style.accent,
        .rounding = kConsoleRounding,
        .markerInset = kConsoleMarkerInset,
    };
    if (desc.marker != 0) {
        chrome.foreground = desc.marker;
    }
    if (desc.selected && desc.semantics.role == ActionRole::Primary && !desc.disabled) {
        chrome.fill = hit.hovered ? style.accentHover : style.accent;
        chrome.foreground = style.chrome;
        chrome.drawFill = true;
        chrome.drawBorder = false;
        chrome.drawMarker = false;
    }
    chrome.icon = chrome.foreground;
    return chrome;
}

[[nodiscard]] auto WorkspaceEmptyChrome(const ButtonDesc& desc, const dgui::InteractionResult& hit,
                                        const ResolvedButtonStyle& style) noexcept -> ChromeColors {
    const dgui::Color foreground = desc.disabled ? style.muted : style.text;
    return {
        .fill = hit.hovered ? style.controlHover : style.control,
        .foreground = foreground,
        .icon = foreground,
        .drawFill = true,
        .rounding = kWorkspaceEmptyRounding / desc.scale.Value(),
    };
}

[[nodiscard]] auto ModalCloseChrome(const ButtonDesc& desc, const dgui::InteractionResult& hit,
                                    const ResolvedButtonStyle& style) noexcept -> ChromeColors {
    const bool hot = hit.hovered || hit.active;
    const auto foreground = hot ? style.textOnAccent : style.error;
    return {
        .fill = hit.active ? style.danger : style.dangerHover,
        .foreground = foreground,
        .icon = foreground,
        .drawFill = hot,
        .rounding = kModalCloseRounding / desc.scale.Value(),
    };
}

[[nodiscard]] auto ResolveChrome(const ButtonDesc& desc, const dgui::InteractionResult& hit,
                                 const ResolvedButtonStyle& style) noexcept -> ChromeColors {
    switch (desc.kind) {
    case ButtonKind::ProjectManagerMain:
    case ButtonKind::ProjectManagerModalFooter:
        return ManagerChrome(desc, hit, style);
    case ButtonKind::Dialog:
        return DialogChrome(desc, hit, style);
    case ButtonKind::AssetToolbar:
        return AssetChrome(desc, hit, style);
    case ButtonKind::ConsoleToolbar:
        return ConsoleChrome(desc, hit, style);
    case ButtonKind::WorkspaceEmpty:
        return WorkspaceEmptyChrome(desc, hit, style);
    case ButtonKind::ModalClose:
        return ModalCloseChrome(desc, hit, style);
    }
    return {};
}

[[nodiscard]] auto MeasureLabel(dgui::Canvas& canvas, const ButtonDesc& desc,
                                const ResolvedButtonStyle& style) -> Result<dgui::Vec2> {
    if (!HasLabel(desc)) {
        return Result<dgui::Vec2>::Ok({});
    }
    return canvas.MeasureText(style.font, desc.label);
}

[[nodiscard]] auto DrawLabel(dgui::Canvas& canvas, const ButtonDesc& desc,
                             const ResolvedButtonStyle& style, const dgui::Vec2& position,
                             dgui::Color color, const dgui::Vec2& clipMin,
                             const dgui::Vec2& clipMax) -> Result<void> {
    if (desc.kind == ButtonKind::ProjectManagerMain ||
        desc.kind == ButtonKind::ProjectManagerModalFooter) {
        return canvas.AddTextClipped(style.font, position, color, desc.label, clipMin, clipMax);
    }
    return canvas.AddText(style.font, position, color, desc.label);
}

struct ContentPlacement {
    dgui::Rect icon{};
    dgui::Vec2 text{};
};

[[nodiscard]] auto PlaceProjectManagerContent(const ButtonDesc& desc, const dgui::Vec2& labelSize)
    -> ContentPlacement {
    ContentPlacement placed{};
    const float width = desc.rect.Width();
    const float height = desc.rect.Height();
    const float iconSize = Scale(desc, kProjectManagerIconSize);
    const float gap = HasLabel(desc) ? Scale(desc, kProjectManagerIconTextGap) : 0;
    const float inset = Scale(desc, kProjectManagerInset);
    float iconX = 0.0F;
    float textX = desc.rect.min.x + (width - labelSize.x) * 0.5F;
    if (HasIcon(desc)) {
        const float contentWidth = iconSize + gap + labelSize.x;
        const bool useColumns = desc.contentLayout == ButtonContentLayout::ActionColumns &&
                                width >= Scale(desc, kProjectManagerMinActionWidth);
        if (useColumns) {
            const float columnIconX = width * kProjectManagerIconColumnRatio;
            const float columnTextX = columnIconX + Scale(desc, kProjectManagerTextColumnOffset);
            if (columnIconX >= inset && columnTextX + labelSize.x <= width - inset) {
                iconX = desc.rect.min.x + columnIconX;
                textX = desc.rect.min.x + columnTextX;
            } else {
                iconX = desc.rect.min.x + inset + (width - inset * 2.0F - contentWidth) * 0.5F;
                textX = iconX + iconSize + gap;
            }
        } else {
            iconX = desc.rect.min.x + (width - contentWidth) * 0.5F;
            textX = iconX + iconSize + gap;
        }
        const float iconY = desc.rect.min.y + (height - iconSize) * 0.5F;
        placed.icon = {.min = {.x = iconX, .y = iconY},
                       .max = {.x = iconX + iconSize, .y = iconY + iconSize}};
    }
    const bool shiftText = !HasIcon(desc) && (desc.kind == ButtonKind::ProjectManagerModalFooter ||
                                              desc.semantics.role == ActionRole::Utility);
    placed.text = {.x = textX,
                   .y = desc.rect.min.y + (height - labelSize.y) * 0.5F -
                        (shiftText ? Scale(desc, 1.0F) : 0.0F)};
    return placed;
}

[[nodiscard]] auto PlaceContent(const ButtonDesc& desc, const dgui::Vec2& labelSize,
                                float fontSizePx) -> ContentPlacement {
    if (desc.kind == ButtonKind::ProjectManagerMain ||
        desc.kind == ButtonKind::ProjectManagerModalFooter) {
        return PlaceProjectManagerContent(desc, labelSize);
    }
    ContentPlacement placed{};
    if (desc.kind == ButtonKind::ModalClose) {
        placed.icon = {.min = {.x = desc.rect.min.x + Scale(desc, kModalCloseIconInset),
                               .y = desc.rect.min.y + Scale(desc, kModalCloseIconInset)},
                       .max = {.x = desc.rect.max.x - Scale(desc, kModalCloseIconInset),
                               .y = desc.rect.max.y - Scale(desc, kModalCloseIconInset)}};
        return placed;
    }
    if (desc.kind == ButtonKind::AssetToolbar) {
        if (desc.presentation == ButtonPresentation::Text) {
            placed.text = {.x = desc.rect.min.x + (desc.rect.Width() - labelSize.x) * 0.5F,
                           .y = desc.rect.min.y + (desc.rect.Height() - labelSize.y) * 0.5F};
            return placed;
        }
        if (desc.presentation == ButtonPresentation::Icon) {
            const bool toggleIcon = desc.assetTreatment == ButtonAssetTreatment::Toggle;
            const float iconSize = toggleIcon
                                       ? desc.rect.Width() - Scale(desc, kAssetToggleInset * 2.0F)
                                       : Scale(desc, kAssetNavIcon);
            const float iconX = toggleIcon
                                    ? desc.rect.min.x + Scale(desc, kAssetToggleInset)
                                    : desc.rect.min.x + (desc.rect.Width() - iconSize) * 0.5F;
            const float iconY = desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F;
            placed.icon = {.min = {.x = iconX, .y = iconY},
                           .max = {.x = iconX + iconSize, .y = iconY + iconSize}};
        } else {
            const float iconSize =
                Scale(desc, desc.iconRole == ui_theme::EditorIconRole::EditorAssetAdd
                                ? kAssetAddIcon
                                : kAssetCommandIcon);
            placed.icon = {
                .min = {.x = desc.rect.min.x + Scale(desc, 7.0F),
                        .y = desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F},
                .max = {.x = desc.rect.min.x + Scale(desc, 7.0F) + iconSize,
                        .y = desc.rect.min.y + (desc.rect.Height() + iconSize) * 0.5F},
            };
            placed.text = {.x = desc.rect.min.x + Scale(desc, kAssetLabelInset),
                           .y = desc.rect.min.y + (desc.rect.Height() - labelSize.y) * 0.5F};
        }
        return placed;
    }
    const float textHeight = desc.kind == ButtonKind::WorkspaceEmpty ? fontSizePx : labelSize.y;
    placed.text = {.x = desc.rect.min.x + (desc.rect.Width() - labelSize.x) * 0.5F,
                   .y = desc.rect.min.y + (desc.rect.Height() - textHeight) * 0.5F};
    if (HasIcon(desc)) {
        const float size = std::min({Scale(desc, 14), desc.rect.Width(), desc.rect.Height()});
        const float gap = HasLabel(desc) ? Scale(desc, 6) : 0;
        const float contentWidth = size + gap + labelSize.x;
        const float x = desc.rect.min.x + (desc.rect.Width() - contentWidth) * .5F;
        const float y = desc.rect.min.y + (desc.rect.Height() - size) * .5F;
        placed.icon = {{x, y}, {x + size, y + size}};
        placed.text.x = x + size + gap;
    }
    return placed;
}

[[nodiscard]] auto DrawChrome(dgui::Canvas& canvas, const ButtonDesc& desc,
                              const ChromeColors& chrome) -> Result<void> {
    if (chrome.drawFill) {
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, chrome.fill,
                                      Scale(desc, chrome.rounding)));
    }
    if (chrome.drawBorder) {
        DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, chrome.border,
                                Scale(desc, chrome.rounding), desc.scale.Value()));
    }
    if (chrome.drawMarker) {
        const float y =
            desc.rect.max.y - Scale(desc, desc.kind == ButtonKind::AssetToolbar ? 2.0F : 1.0F);
        const float snappedY = std::floor(y / desc.scale.Value()) * desc.scale.Value();
        const float inset = Scale(desc, chrome.markerInset);
        const dgui::Color marker = desc.marker != 0 ? desc.marker : chrome.foreground;
        DUCT_TRY(canvas.AddLine({.x = desc.rect.min.x + inset, .y = snappedY},
                                {.x = desc.rect.max.x - inset, .y = snappedY}, marker,
                                Scale(desc, chrome.markerThickness)));
    }
    return Result<void>::Ok();
}

} // namespace

auto Button(const dgui::Context& context, dgui::Canvas& canvas, const ButtonDesc& desc)
    -> Result<ButtonResult> {
    DUCT_TRY(ValidateDesc(desc));
    if (desc.kind == ButtonKind::WorkspaceEmpty &&
        (desc.rect.Width() <= 0.0F || desc.rect.Height() <= 0.0F)) {
        return Result<ButtonResult>::Ok({});
    }
    DUCT_TRY_ASSIGN(const auto style, ResolveStyle(context, desc));
    DUCT_TRY_ASSIGN(
        auto hit, canvas.HitTarget({.id = desc.id, .rect = desc.rect, .disabled = desc.disabled}));
    const auto interactionState =
        dgui::ResolveButtonInteractionState(hit, desc.disabled, desc.selected);
    ChromeColors chrome = ResolveChrome(desc, hit, style);
    auto face = style.raised;
    if (desc.surface == ButtonSurface::RaisedLight) {
        DUCT_TRY_ASSIGN(face, context.ResolveColor(ui_theme::ColorRole::SurfaceRaisedLight));
        DUCT_TRY_ASSIGN(const auto ink, context.ResolveColor(ui_theme::ColorRole::TextOnLight));
        chrome.foreground = desc.disabled ? style.textSecondary : ink;
        chrome.icon = chrome.foreground;
        if (desc.disabled) {
            chrome.fill = dgui::WithAlpha(face, kDisabledLightFaceAlpha);
            chrome.drawBorder = false;
            chrome.rounding = 1.5F;
        }
    }
    const bool raised = desc.surface != ButtonSurface::Flat && !desc.disabled;
    if (raised) {
        const float px = desc.scale.Value();
        const auto state = hit.active    ? RaisedSurfaceState::Pressed
                           : hit.hovered ? RaisedSurfaceState::Hovered
                                         : RaisedSurfaceState::Rest;
        DUCT_TRY(DrawRaisedSurface(
            canvas, {.rect = desc.rect, .baseColor = face, .rounding = 1.5F * px, .state = state}));
    } else {
        DUCT_TRY(DrawChrome(canvas, desc, chrome));
    }
    DUCT_TRY_ASSIGN(const auto labelSize, MeasureLabel(canvas, desc, style));
    auto placed = PlaceContent(desc, labelSize, style.font.sizePx);
    if (raised && hit.active) {
        placed.text.y += desc.scale.Value();
        placed.icon.min.y += desc.scale.Value();
        placed.icon.max.y += desc.scale.Value();
    }
    if (HasIcon(desc)) {
        DUCT_TRY(canvas.AddIcon(desc.iconRole, placed.icon.min, placed.icon.max, chrome.icon));
    }
    if (HasLabel(desc)) {
        const float inset = Scale(desc, kProjectManagerInset);
        DUCT_TRY(DrawLabel(canvas, desc, style, placed.text, chrome.foreground,
                           {.x = desc.rect.min.x + inset, .y = desc.rect.min.y},
                           {.x = desc.rect.max.x - inset, .y = desc.rect.max.y}));
    }
    return Result<ButtonResult>::Ok({
        .interaction = hit,
        .interactionState = interactionState,
        .clicked = !desc.disabled && hit.pressed,
    });
}

} // namespace duct::editor_widgets
