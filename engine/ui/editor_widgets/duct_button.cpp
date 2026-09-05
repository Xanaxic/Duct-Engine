#include "engine/ui/editor_widgets/duct_button.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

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
constexpr float kAssetBodySize = 11.0F;
constexpr float kConsoleRounding = 2.0F;
constexpr float kConsoleMarkerInset = 5.0F;
constexpr float kConsoleBodySize = 11.0F;
constexpr float kWorkspaceEmptyRounding = 2.0F;
constexpr float kModalCloseRounding = 4.0F;
constexpr float kModalCloseIconInset = 8.0F;
constexpr std::uint8_t kMutedIconAlpha = 96;
constexpr std::uint8_t kConsoleExecuteBorderAlpha = 84;

struct ResolvedButtonStyle {
    ui_theme::UiFontBinding font{};
    dgui::DguiColor raised = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor control = 0;
    dgui::DguiColor controlHover = 0;
    dgui::DguiColor controlActive = 0;
    dgui::DguiColor selected = 0;
    dgui::DguiColor popup = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor muted = 0;
    dgui::DguiColor textOnAccent = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHover = 0;
    dgui::DguiColor accentHigh = 0;
    dgui::DguiColor error = 0;
    dgui::DguiColor danger = 0;
    dgui::DguiColor dangerHover = 0;
};

struct ChromeColors {
    dgui::DguiColor fill = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor foreground = 0;
    dgui::DguiColor icon = 0;
    bool drawFill = true;
    bool drawBorder = false;
    bool drawMarker = false;
    dgui::DguiColor marker = 0;
    float rounding = 0.0F;
    float markerInset = 0.0F;
    float markerThickness = 2.0F;
};

[[nodiscard]] auto Scale(const DuctButtonDesc& desc, float value) noexcept -> float {
    return value * desc.scale.Value();
}

[[nodiscard]] auto KindInRange(DuctButtonKind kind) noexcept -> bool {
    switch (kind) {
    case DuctButtonKind::ProjectManagerMain:
    case DuctButtonKind::ProjectManagerModalFooter:
    case DuctButtonKind::Dialog:
    case DuctButtonKind::AssetToolbar:
    case DuctButtonKind::ConsoleToolbar:
    case DuctButtonKind::WorkspaceEmpty:
    case DuctButtonKind::ModalClose:
        return true;
    }
    return false;
}

[[nodiscard]] auto PresentationInRange(DuctButtonPresentation presentation) noexcept -> bool {
    switch (presentation) {
    case DuctButtonPresentation::Text:
    case DuctButtonPresentation::Icon:
    case DuctButtonPresentation::IconAndText:
        return true;
    }
    return false;
}

[[nodiscard]] auto AssetTreatmentInRange(DuctButtonAssetTreatment treatment) noexcept -> bool {
    switch (treatment) {
    case DuctButtonAssetTreatment::Command:
    case DuctButtonAssetTreatment::Navigation:
    case DuctButtonAssetTreatment::Toggle:
        return true;
    }
    return false;
}

[[nodiscard]] auto HasIcon(const DuctButtonDesc& desc) noexcept -> bool {
    return desc.presentation == DuctButtonPresentation::Icon ||
           desc.presentation == DuctButtonPresentation::IconAndText;
}

[[nodiscard]] auto HasLabel(const DuctButtonDesc& desc) noexcept -> bool {
    return desc.presentation != DuctButtonPresentation::Icon && !desc.label.empty();
}

[[nodiscard]] auto ValidateKindContract(const DuctButtonDesc& desc) -> Result<void> {
    switch (desc.kind) {
    case DuctButtonKind::ModalClose:
        if (desc.semantics.role != DuctActionRole::Utility ||
            desc.semantics.effect != DuctActionEffect::Normal ||
            desc.presentation != DuctButtonPresentation::Icon) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctButton ModalClose requires Utility + Normal icon",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    case DuctButtonKind::WorkspaceEmpty:
        if (desc.semantics.effect != DuctActionEffect::Normal ||
            desc.semantics.role == DuctActionRole::Utility ||
            desc.presentation != DuctButtonPresentation::Text) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctButton WorkspaceEmpty requires Primary/Secondary text",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    case DuctButtonKind::AssetToolbar:
        if (desc.semantics.role != DuctActionRole::Utility ||
            desc.semantics.effect != DuctActionEffect::Normal) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctButton AssetToolbar requires Utility + Normal",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    case DuctButtonKind::ConsoleToolbar:
        if (desc.semantics.effect != DuctActionEffect::Normal ||
            (desc.semantics.role != DuctActionRole::Utility &&
             desc.semantics.role != DuctActionRole::Primary)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctButton ConsoleToolbar requires Utility or Primary",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    case DuctButtonKind::Dialog:
        if (desc.semantics.role == DuctActionRole::Utility) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctButton Dialog does not accept Utility actions",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    case DuctButtonKind::ProjectManagerMain:
    case DuctButtonKind::ProjectManagerModalFooter:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DuctButton kind is out of range",
                             ErrorSubsystem::Editor);
}

[[nodiscard]] auto ValidateDesc(const DuctButtonDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctButton requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != DuctButtonKind::WorkspaceEmpty && !dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctButton requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind == DuctButtonKind::WorkspaceEmpty && !dgui::IsFiniteRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctButton WorkspaceEmpty requires finite geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!KindInRange(desc.kind) || !PresentationInRange(desc.presentation)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctButton kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!AssetTreatmentInRange(desc.assetTreatment)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctButton asset treatment is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != DuctButtonKind::AssetToolbar &&
        desc.assetTreatment != DuctButtonAssetTreatment::Command) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctButton asset treatment requires AssetToolbar kind",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind == DuctButtonKind::AssetToolbar &&
        desc.assetTreatment != DuctButtonAssetTreatment::Command &&
        desc.presentation != DuctButtonPresentation::Icon) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctButton AssetToolbar navigation and toggle require an icon",
                                 ErrorSubsystem::Editor);
    }
    if (!IsValid(desc.semantics)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctButton semantics are invalid",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctButton requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    if (desc.presentation != DuctButtonPresentation::Icon && desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctButton requires a stable label",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateKindContract(desc));
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const dgui::DguiContext& context, ui_theme::UiColorRole role)
    -> Result<dgui::DguiColor> {
    return context.ResolveColor(role);
}

[[nodiscard]] auto ResolveStyle(const dgui::DguiContext& context, const DuctButtonDesc& desc)
    -> Result<ResolvedButtonStyle> {
    DUCT_TRY(detail::ValidateContext(context, "DuctButton"));
    if (HasIcon(desc)) {
        DUCT_TRY(detail::ValidateIconRole(context, desc.iconRole, "DuctButton"));
    }
    DUCT_TRY_ASSIGN(auto font, context.ResolveFont(desc.fontRole));
    DUCT_TRY_ASSIGN(auto raised, ResolveColor(context, ui_theme::UiColorRole::SurfaceRaised));
    DUCT_TRY_ASSIGN(auto raisedHover,
                    ResolveColor(context, ui_theme::UiColorRole::SurfaceRaisedHover));
    DUCT_TRY_ASSIGN(auto control, ResolveColor(context, ui_theme::UiColorRole::SurfaceControl));
    DUCT_TRY_ASSIGN(auto controlHover,
                    ResolveColor(context, ui_theme::UiColorRole::SurfaceControlHover));
    DUCT_TRY_ASSIGN(auto controlActive,
                    ResolveColor(context, ui_theme::UiColorRole::SurfaceActive));
    DUCT_TRY_ASSIGN(auto selected, ResolveColor(context, ui_theme::UiColorRole::SurfaceSelected));
    DUCT_TRY_ASSIGN(auto popup, ResolveColor(context, ui_theme::UiColorRole::SurfacePopup));
    DUCT_TRY_ASSIGN(auto border, ResolveColor(context, ui_theme::UiColorRole::Border));
    DUCT_TRY_ASSIGN(auto borderStrong, ResolveColor(context, ui_theme::UiColorRole::BorderStrong));
    DUCT_TRY_ASSIGN(auto text, ResolveColor(context, ui_theme::UiColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto textSecondary,
                    ResolveColor(context, ui_theme::UiColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto muted, ResolveColor(context, ui_theme::UiColorRole::TextDisabled));
    DUCT_TRY_ASSIGN(auto textOnAccent, ResolveColor(context, ui_theme::UiColorRole::TextOnAccent));
    DUCT_TRY_ASSIGN(auto accent, ResolveColor(context, ui_theme::UiColorRole::Accent));
    DUCT_TRY_ASSIGN(auto accentHover, ResolveColor(context, ui_theme::UiColorRole::AccentHovered));
    DUCT_TRY_ASSIGN(auto error, ResolveColor(context, ui_theme::UiColorRole::Error));
    DUCT_TRY_ASSIGN(auto danger, ResolveColor(context, ui_theme::UiColorRole::Danger));
    DUCT_TRY_ASSIGN(auto dangerHover, ResolveColor(context, ui_theme::UiColorRole::DangerHovered));
    return Result<ResolvedButtonStyle>::Ok({
        .font = font,
        .raised = raised,
        .raisedHover = raisedHover,
        .control = control,
        .controlHover = controlHover,
        .controlActive = controlActive,
        .selected = selected,
        .popup = popup,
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

[[nodiscard]] auto ManagerChrome(const DuctButtonDesc& desc, const dgui::DguiInteractionResult& hit,
                                 const ResolvedButtonStyle& style) noexcept -> ChromeColors {
    const bool utility = desc.semantics.role == DuctActionRole::Utility;
    ChromeColors chrome{
        .fill = hit.hovered ? style.controlHover : style.raised,
        .border = utility ? style.border : (hit.hovered ? style.borderStrong : style.border),
        .foreground = desc.disabled ? style.muted : (utility ? style.textSecondary : style.text),
        .drawFill = true,
        .drawBorder = true,
        .rounding = kProjectManagerRounding,
    };
    if (!desc.disabled && desc.semantics.effect == DuctActionEffect::DestructiveCommit) {
        chrome.fill = hit.hovered ? style.dangerHover : style.danger;
        chrome.border = chrome.fill;
        chrome.foreground = style.textOnAccent;
    } else if (!desc.disabled && desc.semantics.effect == DuctActionEffect::DestructiveEntry) {
        chrome.foreground = style.error;
        chrome.border = hit.hovered ? style.error : style.border;
    } else if (!desc.disabled && desc.semantics.role == DuctActionRole::Primary) {
        chrome.fill = hit.hovered ? style.accentHover : style.accent;
        chrome.border = chrome.fill;
        chrome.foreground = style.textOnAccent;
    } else if (utility && desc.selected) {
        chrome.fill = style.selected;
        chrome.border = style.accent;
        chrome.foreground = style.accent;
    }
    const bool pressFillsPopup =
        hit.active && ((desc.kind == DuctButtonKind::ProjectManagerMain &&
                        desc.semantics.role != DuctActionRole::Primary &&
                        desc.semantics.effect != DuctActionEffect::DestructiveCommit) ||
                       (desc.kind == DuctButtonKind::ProjectManagerModalFooter &&
                        desc.semantics.role == DuctActionRole::Secondary &&
                        desc.semantics.effect == DuctActionEffect::Normal));
    if (pressFillsPopup) {
        chrome.fill = style.popup;
    }
    chrome.icon = desc.iconTone == DuctButtonIconTone::Accent ? style.accent : chrome.foreground;
    return chrome;
}

[[nodiscard]] auto DialogChrome(const DuctButtonDesc& desc, const dgui::DguiInteractionResult& hit,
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
        return chrome;
    }
    if (desc.selected) {
        chrome.fill = style.selected;
        chrome.border = style.accent;
        return chrome;
    }
    if (desc.semantics.effect == DuctActionEffect::DestructiveCommit) {
        chrome.fill = hit.hovered ? style.dangerHover : style.danger;
        chrome.border = chrome.fill;
        chrome.foreground = style.textOnAccent;
        return chrome;
    }
    if (desc.semantics.effect == DuctActionEffect::DestructiveEntry) {
        chrome.foreground = style.danger;
        chrome.border = style.danger;
        return chrome;
    }
    if (desc.semantics.role == DuctActionRole::Primary) {
        chrome.fill = hit.active ? style.accent : (hit.hovered ? style.accentHover : style.accent);
        chrome.border = chrome.fill;
        chrome.foreground = style.textOnAccent;
    }
    chrome.icon = chrome.foreground;
    return chrome;
}

[[nodiscard]] auto AssetChrome(const DuctButtonDesc& desc, const dgui::DguiInteractionResult& hit,
                               const ResolvedButtonStyle& style) noexcept -> ChromeColors {
    const bool lit = desc.selected || hit.hovered || hit.active;
    const bool toggle = desc.assetTreatment == DuctButtonAssetTreatment::Toggle;
    const bool navigation = desc.assetTreatment == DuctButtonAssetTreatment::Navigation;
    dgui::DguiColor fill = 0;
    if (toggle) {
        fill = desc.selected ? style.selected : (hit.hovered ? style.raisedHover : style.control);
    } else if (desc.persistentSurface) {
        fill = hit.active ? style.selected : (hit.hovered ? style.raisedHover : style.raised);
    } else if (hit.hovered || hit.active) {
        fill = hit.active ? style.selected : style.raisedHover;
    }
    const dgui::DguiColor foreground =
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
                                : (desc.iconTone == DuctButtonIconTone::Accent ? style.accentHigh
                                                                               : chrome.foreground);
    return chrome;
}

[[nodiscard]] auto ConsoleChrome(const DuctButtonDesc& desc, const dgui::DguiInteractionResult& hit,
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
    chrome.icon = chrome.foreground;
    return chrome;
}

[[nodiscard]] auto WorkspaceEmptyChrome(const DuctButtonDesc& desc,
                                        const dgui::DguiInteractionResult& hit,
                                        const ResolvedButtonStyle& style) noexcept -> ChromeColors {
    const dgui::DguiColor foreground = desc.disabled ? style.muted : style.text;
    return {
        .fill = hit.hovered ? style.controlHover : style.control,
        .foreground = foreground,
        .icon = foreground,
        .drawFill = true,
        .rounding = kWorkspaceEmptyRounding / desc.scale.Value(),
    };
}

[[nodiscard]] auto ModalCloseChrome(const DuctButtonDesc& desc,
                                    const dgui::DguiInteractionResult& hit,
                                    const ResolvedButtonStyle& style) noexcept -> ChromeColors {
    const dgui::DguiColor foreground = hit.hovered ? style.text : style.textSecondary;
    return {
        .fill = style.controlHover,
        .foreground = foreground,
        .icon = foreground,
        .drawFill = hit.hovered,
        .rounding = kModalCloseRounding / desc.scale.Value(),
    };
}

[[nodiscard]] auto ResolveChrome(const DuctButtonDesc& desc, const dgui::DguiInteractionResult& hit,
                                 const ResolvedButtonStyle& style) noexcept -> ChromeColors {
    switch (desc.kind) {
    case DuctButtonKind::ProjectManagerMain:
    case DuctButtonKind::ProjectManagerModalFooter:
        return ManagerChrome(desc, hit, style);
    case DuctButtonKind::Dialog:
        return DialogChrome(desc, hit, style);
    case DuctButtonKind::AssetToolbar:
        return AssetChrome(desc, hit, style);
    case DuctButtonKind::ConsoleToolbar:
        return ConsoleChrome(desc, hit, style);
    case DuctButtonKind::WorkspaceEmpty:
        return WorkspaceEmptyChrome(desc, hit, style);
    case DuctButtonKind::ModalClose:
        return ModalCloseChrome(desc, hit, style);
    }
    return {};
}

[[nodiscard]] auto MeasureLabel(dgui::DguiCanvas& canvas, const DuctButtonDesc& desc,
                                const ResolvedButtonStyle& style) -> Result<dgui::DguiVec2> {
    if (!HasLabel(desc)) {
        return Result<dgui::DguiVec2>::Ok({});
    }
    if (desc.kind == DuctButtonKind::AssetToolbar) {
        return canvas.MeasureText(style.font, Scale(desc, kAssetBodySize), desc.label);
    }
    if (desc.kind == DuctButtonKind::ConsoleToolbar) {
        return canvas.MeasureText(style.font, Scale(desc, kConsoleBodySize), desc.label);
    }
    return canvas.MeasureText(style.font, desc.label);
}

[[nodiscard]] auto DrawLabel(dgui::DguiCanvas& canvas, const DuctButtonDesc& desc,
                             const ResolvedButtonStyle& style, const dgui::DguiVec2& position,
                             dgui::DguiColor color, const dgui::DguiVec2& clipMin,
                             const dgui::DguiVec2& clipMax) -> Result<void> {
    if (desc.kind == DuctButtonKind::AssetToolbar) {
        return canvas.AddText(style.font, Scale(desc, kAssetBodySize), position, color, desc.label);
    }
    if (desc.kind == DuctButtonKind::ConsoleToolbar) {
        return canvas.AddText(style.font, Scale(desc, kConsoleBodySize), position, color,
                              desc.label);
    }
    if (desc.kind == DuctButtonKind::ProjectManagerMain ||
        desc.kind == DuctButtonKind::ProjectManagerModalFooter) {
        return canvas.AddTextClipped(style.font, position, color, desc.label, clipMin, clipMax);
    }
    return canvas.AddText(style.font, position, color, desc.label);
}

struct ContentPlacement {
    dgui::DguiRect icon{};
    dgui::DguiVec2 text{};
};

[[nodiscard]] auto PlaceProjectManagerContent(const DuctButtonDesc& desc,
                                              const dgui::DguiVec2& labelSize)
    -> Result<ContentPlacement> {
    ContentPlacement placed{};
    const float width = desc.rect.Width();
    const float height = desc.rect.Height();
    const float iconSize = Scale(desc, kProjectManagerIconSize);
    const float gap = Scale(desc, kProjectManagerIconTextGap);
    const float inset = Scale(desc, kProjectManagerInset);
    float iconX = 0.0F;
    float textX = desc.rect.min.x + (width - labelSize.x) * 0.5F;
    if (HasIcon(desc)) {
        const float contentWidth = iconSize + gap + labelSize.x;
        const bool useColumns = desc.contentLayout == DuctButtonContentLayout::ActionColumns &&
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
    const bool shiftText =
        !HasIcon(desc) && (desc.kind == DuctButtonKind::ProjectManagerModalFooter ||
                           desc.semantics.role == DuctActionRole::Utility);
    placed.text = {.x = textX,
                   .y = desc.rect.min.y + (height - labelSize.y) * 0.5F -
                        (shiftText ? Scale(desc, 1.0F) : 0.0F)};
    return Result<ContentPlacement>::Ok(placed);
}

[[nodiscard]] auto PlaceContent(const DuctButtonDesc& desc, const dgui::DguiVec2& labelSize,
                                float fontSizePx) -> Result<ContentPlacement> {
    if (desc.kind == DuctButtonKind::ProjectManagerMain ||
        desc.kind == DuctButtonKind::ProjectManagerModalFooter) {
        return PlaceProjectManagerContent(desc, labelSize);
    }
    ContentPlacement placed{};
    if (desc.kind == DuctButtonKind::ModalClose) {
        placed.icon = {.min = {.x = desc.rect.min.x + Scale(desc, kModalCloseIconInset),
                               .y = desc.rect.min.y + Scale(desc, kModalCloseIconInset)},
                       .max = {.x = desc.rect.max.x - Scale(desc, kModalCloseIconInset),
                               .y = desc.rect.max.y - Scale(desc, kModalCloseIconInset)}};
        return Result<ContentPlacement>::Ok(placed);
    }
    if (desc.kind == DuctButtonKind::AssetToolbar) {
        if (desc.presentation == DuctButtonPresentation::Text) {
            placed.text = {.x = desc.rect.min.x + (desc.rect.Width() - labelSize.x) * 0.5F,
                           .y = desc.rect.min.y + (desc.rect.Height() - labelSize.y) * 0.5F};
            return Result<ContentPlacement>::Ok(placed);
        }
        if (desc.presentation == DuctButtonPresentation::Icon) {
            const bool toggleIcon = desc.assetTreatment == DuctButtonAssetTreatment::Toggle;
            const float iconSize = toggleIcon
                                       ? desc.rect.Width() - Scale(desc, kAssetToggleInset * 2.0F)
                                       : Scale(desc, kAssetNavIcon);
            const float iconX = toggleIcon
                                    ? desc.rect.min.x + Scale(desc, kAssetToggleInset)
                                    : desc.rect.min.x + (desc.rect.Width() - iconSize) * 0.5F;
            const float iconY = toggleIcon
                                    ? desc.rect.min.y + Scale(desc, kAssetToggleInset)
                                    : desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F;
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
        return Result<ContentPlacement>::Ok(placed);
    }
    const float textHeight = desc.kind == DuctButtonKind::WorkspaceEmpty ? fontSizePx : labelSize.y;
    placed.text = {.x = desc.rect.min.x + (desc.rect.Width() - labelSize.x) * 0.5F,
                   .y = desc.rect.min.y + (desc.rect.Height() - textHeight) * 0.5F};
    return Result<ContentPlacement>::Ok(placed);
}

[[nodiscard]] auto DrawChrome(dgui::DguiCanvas& canvas, const DuctButtonDesc& desc,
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
            desc.rect.max.y - Scale(desc, desc.kind == DuctButtonKind::AssetToolbar ? 2.0F : 1.0F);
        const float snappedY = std::floor(y / desc.scale.Value()) * desc.scale.Value();
        const float inset = Scale(desc, chrome.markerInset);
        const dgui::DguiColor marker = desc.marker != 0 ? desc.marker : chrome.foreground;
        DUCT_TRY(canvas.AddLine({.x = desc.rect.min.x + inset, .y = snappedY},
                                {.x = desc.rect.max.x - inset, .y = snappedY}, marker,
                                Scale(desc, chrome.markerThickness)));
    }
    return Result<void>::Ok();
}

} // namespace

auto DuctButton(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                const DuctButtonDesc& desc) -> Result<DuctButtonResult> {
    DUCT_TRY(ValidateDesc(desc));
    if (desc.kind == DuctButtonKind::WorkspaceEmpty &&
        (desc.rect.Width() <= 0.0F || desc.rect.Height() <= 0.0F)) {
        return Result<DuctButtonResult>::Ok({});
    }
    DUCT_TRY_ASSIGN(const auto style, ResolveStyle(context, desc));
    DUCT_TRY_ASSIGN(
        auto hit, canvas.HitTarget({.id = desc.id, .rect = desc.rect, .disabled = desc.disabled}));
    const auto interactionState =
        dgui::ResolveDguiButtonInteractionState(hit, desc.disabled, desc.selected);
    const ChromeColors chrome = ResolveChrome(desc, hit, style);
    DUCT_TRY(DrawChrome(canvas, desc, chrome));
    DUCT_TRY_ASSIGN(const auto labelSize, MeasureLabel(canvas, desc, style));
    DUCT_TRY_ASSIGN(const auto placed, PlaceContent(desc, labelSize, style.font.sizePx));
    if (HasIcon(desc)) {
        DUCT_TRY(canvas.AddIcon(desc.iconRole, placed.icon.min, placed.icon.max, chrome.icon));
    }
    if (HasLabel(desc)) {
        const float inset = Scale(desc, kProjectManagerInset);
        DUCT_TRY(DrawLabel(canvas, desc, style, placed.text, chrome.foreground,
                           {.x = desc.rect.min.x + inset, .y = desc.rect.min.y},
                           {.x = desc.rect.max.x - inset, .y = desc.rect.max.y}));
    }
    return Result<DuctButtonResult>::Ok({
        .interaction = hit,
        .interactionState = interactionState,
        .clicked = !desc.disabled && hit.pressed,
    });
}

} // namespace duct::editor_widgets
