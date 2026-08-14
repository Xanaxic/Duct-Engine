#include "engine/ui/editor_widgets/duct_toolbar.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>
#include <cstdint>

namespace duct::editor_widgets {

namespace {

constexpr float kConsoleToolbarRounding = 4.0F;
constexpr std::uint8_t kConsoleToolbarDividerAlpha = 160;
constexpr float kGlobalCommandRounding = 1.5F;
constexpr float kContextSelectedRounding = 1.5F;
constexpr float kContextPressedRounding = 2.0F;
constexpr float kContextBodySize = 11.0F;
constexpr float kContextSelectedMarkerInset = 3.0F;
constexpr float kContextSelectedMarkerOffset = 2.0F;
constexpr float kContextSelectedMarkerThickness = 2.0F;
constexpr float kContextToggleIconSize = 18.0F;
constexpr float kContextObjectIconSize = 15.0F;
constexpr float kContextObjectIconGap = 6.0F;
constexpr float kContextLeadingIconSize = 14.0F;
constexpr float kContextLeadingIconInsetX = 5.0F;
constexpr float kContextLeadingIconInsetY = 3.0F;
constexpr float kContextLeadingTextInset = 22.0F;
constexpr std::uint8_t kGlobalDisabledIconAlpha = 96;
constexpr std::uint8_t kContextDisabledToggleIconAlpha = 72;
constexpr std::uint8_t kContextMutedIconAlpha = 96;

struct ResolvedToolbarChrome {
    dgui::DguiColor fill = 0;
    dgui::DguiColor divider = 0;
    dgui::DguiColor border = 0;
    float rounding = 0.0F;
    float borderThickness = 0.0F;
    bool drawsBottomDivider = false;
    bool drawsBorder = false;
};

struct ResolvedToolbarItemStyle {
    ui_theme::UiFontBinding body{};
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor selected = 0;
    dgui::DguiColor error = 0;
};

[[nodiscard]] auto KindInRange(DuctToolbarKind kind) noexcept -> bool {
    switch (kind) {
    case DuctToolbarKind::AssetBrowser:
    case DuctToolbarKind::Console:
    case DuctToolbarKind::OutputLog:
    case DuctToolbarKind::Global:
    case DuctToolbarKind::Context:
    case DuctToolbarKind::ContextSegmentedGroup:
        return true;
    }
    return false;
}

[[nodiscard]] auto ItemKindInRange(DuctToolbarItemKind kind) noexcept -> bool {
    switch (kind) {
    case DuctToolbarItemKind::GlobalFileCommand:
    case DuctToolbarItemKind::GlobalHistoryCommand:
    case DuctToolbarItemKind::GlobalDebugSession:
    case DuctToolbarItemKind::ContextObjectMode:
    case DuctToolbarItemKind::ContextText:
    case DuctToolbarItemKind::ContextLeadingIconText:
    case DuctToolbarItemKind::ContextToggleIcon:
        return true;
    }
    return false;
}

[[nodiscard]] auto ItemIconToneInRange(DuctToolbarItemIconTone tone) noexcept -> bool {
    switch (tone) {
    case DuctToolbarItemIconTone::Default:
    case DuctToolbarItemIconTone::Muted:
        return true;
    }
    return false;
}

[[nodiscard]] auto ItemHasIcon(DuctToolbarItemKind kind) noexcept -> bool {
    return kind != DuctToolbarItemKind::ContextText;
}

[[nodiscard]] auto ItemHasLabel(DuctToolbarItemKind kind) noexcept -> bool {
    switch (kind) {
    case DuctToolbarItemKind::ContextObjectMode:
    case DuctToolbarItemKind::ContextText:
    case DuctToolbarItemKind::ContextLeadingIconText:
        return true;
    case DuctToolbarItemKind::GlobalFileCommand:
    case DuctToolbarItemKind::GlobalHistoryCommand:
    case DuctToolbarItemKind::GlobalDebugSession:
    case DuctToolbarItemKind::ContextToggleIcon:
        return false;
    }
    return false;
}

[[nodiscard]] auto ValidateDesc(const DuctToolbarDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolbar requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolbar requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!KindInRange(desc.kind)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctToolbar kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale) || desc.scale <= 0.0F || desc.scale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolbar requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateItemDesc(const DuctToolbarItemDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolbar item requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolbar item requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!ItemKindInRange(desc.kind) || !ItemIconToneInRange(desc.iconTone)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctToolbar item kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale) || desc.scale <= 0.0F || desc.scale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolbar item requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    if (ItemHasLabel(desc.kind) && desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolbar text item requires a stable label",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != DuctToolbarItemKind::ContextToggleIcon &&
        desc.iconTone != DuctToolbarItemIconTone::Default) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctToolbar muted icon tone is limited to Context toggle items",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const ui_theme::UiThemeRuntimeStore& theme,
                                ui_theme::UiColorRole role) -> Result<dgui::DguiColor> {
    DUCT_TRY_ASSIGN(auto color, ui_theme::TryColor(theme, role));
    return Result<dgui::DguiColor>::Ok(dgui::PackColor(color));
}

[[nodiscard]] auto ResolveChrome(const dgui::DguiContext& context, const DuctToolbarDesc& desc)
    -> Result<ResolvedToolbarChrome> {
    DUCT_TRY(detail::ValidateContext(context, "DuctToolbar"));
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<ResolvedToolbarChrome>::Err(ErrorCode::InvalidData,
                                                  "DuctToolbar requires an active theme",
                                                  ErrorSubsystem::Editor);
    }

    const auto& theme = *context.Ui()->theme;
    switch (desc.kind) {
    case DuctToolbarKind::AssetBrowser: {
        DUCT_TRY_ASSIGN(auto fill, ResolveColor(theme, ui_theme::UiColorRole::SurfaceRaised));
        return Result<ResolvedToolbarChrome>::Ok({.fill = fill});
    }
    case DuctToolbarKind::Console:
    case DuctToolbarKind::OutputLog: {
        DUCT_TRY_ASSIGN(auto fill, ResolveColor(theme, ui_theme::UiColorRole::SurfaceToolbar));
        DUCT_TRY_ASSIGN(auto divider,
                        ResolveColor(theme, ui_theme::UiColorRole::NavigationShadow));
        return Result<ResolvedToolbarChrome>::Ok(
            {.fill = fill,
             .divider = dgui::WithAlpha(divider, kConsoleToolbarDividerAlpha),
             .rounding = kConsoleToolbarRounding * desc.scale,
             .drawsBottomDivider = true});
    }
    case DuctToolbarKind::Global: {
        DUCT_TRY_ASSIGN(auto fill, ResolveColor(theme, ui_theme::UiColorRole::SurfacePanel));
        return Result<ResolvedToolbarChrome>::Ok({.fill = fill});
    }
    case DuctToolbarKind::Context: {
        DUCT_TRY_ASSIGN(auto fill, ResolveColor(theme, ui_theme::UiColorRole::SurfaceMetadata));
        return Result<ResolvedToolbarChrome>::Ok({.fill = fill});
    }
    case DuctToolbarKind::ContextSegmentedGroup: {
        DUCT_TRY_ASSIGN(auto fill, ResolveColor(theme, ui_theme::UiColorRole::SurfaceInset));
        DUCT_TRY_ASSIGN(auto border, ResolveColor(theme, ui_theme::UiColorRole::Border));
        return Result<ResolvedToolbarChrome>::Ok(
            {.fill = fill,
             .border = dgui::WithAlpha(border, 96),
             .rounding = kContextPressedRounding * desc.scale,
             .borderThickness = desc.scale,
             .drawsBorder = true});
    }
    }
    return Result<ResolvedToolbarChrome>::Err(ErrorCode::InvalidData,
                                              "DuctToolbar kind is out of range",
                                              ErrorSubsystem::Editor);
}

[[nodiscard]] auto ResolveItemStyle(const dgui::DguiContext& context)
    -> Result<ResolvedToolbarItemStyle> {
    DUCT_TRY(detail::ValidateContext(context, "DuctToolbar item"));
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<ResolvedToolbarItemStyle>::Err(
            ErrorCode::InvalidData, "DuctToolbar item requires an active theme",
            ErrorSubsystem::Editor);
    }

    const auto& theme = *context.Ui()->theme;
    DUCT_TRY_ASSIGN(auto body, ui_theme::TryFont(theme, ui_theme::UiFontRole::Body));
    DUCT_TRY_ASSIGN(auto raisedHover,
                    ResolveColor(theme, ui_theme::UiColorRole::SurfaceRaisedHover));
    DUCT_TRY_ASSIGN(auto inset, ResolveColor(theme, ui_theme::UiColorRole::SurfaceInset));
    DUCT_TRY_ASSIGN(auto border, ResolveColor(theme, ui_theme::UiColorRole::Border));
    DUCT_TRY_ASSIGN(auto text, ResolveColor(theme, ui_theme::UiColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto textSecondary, ResolveColor(theme, ui_theme::UiColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto textMuted, ResolveColor(theme, ui_theme::UiColorRole::TextDisabled));
    DUCT_TRY_ASSIGN(auto accent, ResolveColor(theme, ui_theme::UiColorRole::Accent));
    DUCT_TRY_ASSIGN(auto selected, ResolveColor(theme, ui_theme::UiColorRole::SurfaceSelected));
    DUCT_TRY_ASSIGN(auto error, ResolveColor(theme, ui_theme::UiColorRole::Error));
    return Result<ResolvedToolbarItemStyle>::Ok({.body = body,
                                                 .raisedHover = raisedHover,
                                                 .inset = inset,
                                                 .border = border,
                                                 .text = text,
                                                 .textSecondary = textSecondary,
                                                 .textMuted = textMuted,
                                                 .accent = accent,
                                                 .selected = selected,
                                                 .error = error});
}

[[nodiscard]] auto Scale(const DuctToolbarItemDesc& desc, float value) noexcept -> float {
    return value * desc.scale;
}

[[nodiscard]] auto PackSrgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                            std::uint8_t alpha = 255) noexcept -> dgui::DguiColor {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

[[nodiscard]] auto DrawGlobalCommandBackground(dgui::DguiCanvas& canvas,
                                                const dgui::DguiInteractionResult& hit,
                                                const DuctToolbarItemDesc& desc,
                                                const ResolvedToolbarItemStyle& style) -> Result<void> {
    if (hit.active) {
        return canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.inset,
                                    kGlobalCommandRounding);
    }
    if (hit.hovered) {
        return canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.raisedHover,
                                    kGlobalCommandRounding);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawContextMarker(dgui::DguiCanvas& canvas, const DuctToolbarItemDesc& desc,
                                     const ResolvedToolbarItemStyle& style) -> Result<void> {
    const float y = std::floor((desc.rect.max.y - Scale(desc, kContextSelectedMarkerOffset)) /
                               desc.scale) *
                    desc.scale;
    return canvas.AddLine({.x = desc.rect.min.x + Scale(desc, kContextSelectedMarkerInset), .y = y},
                          {.x = desc.rect.max.x - Scale(desc, kContextSelectedMarkerInset), .y = y},
                          style.accent, Scale(desc, kContextSelectedMarkerThickness));
}

[[nodiscard]] auto DrawContextSegmentBackground(
    dgui::DguiCanvas& canvas, const dgui::DguiInteractionResult& hit,
    const DuctToolbarItemDesc& desc, const ResolvedToolbarItemStyle& style) -> Result<void> {
    if (hit.active) {
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.inset,
                                      Scale(desc, kContextPressedRounding)));
        DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, dgui::WithAlpha(style.border, 96),
                                Scale(desc, kContextPressedRounding), desc.scale));
        if (desc.selected) {
            DUCT_TRY(DrawContextMarker(canvas, desc, style));
        }
        return Result<void>::Ok();
    }
    if (desc.selected) {
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.selected,
                                      Scale(desc, kContextSelectedRounding)));
        return DrawContextMarker(canvas, desc, style);
    }
    if (hit.hovered) {
        return canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.raisedHover,
                                    Scale(desc, kContextSelectedRounding));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawContextText(dgui::DguiCanvas& canvas, const DuctToolbarItemDesc& desc,
                                   const dgui::DguiInteractionResult& hit,
                                   const ResolvedToolbarItemStyle& style) -> Result<void> {
    DUCT_TRY(DrawContextSegmentBackground(canvas, hit, desc, style));
    DUCT_TRY_ASSIGN(auto labelSize,
                    canvas.MeasureText(style.body, Scale(desc, kContextBodySize), desc.label));
    const dgui::DguiColor labelColor =
        desc.selected ? style.text : (desc.disabled ? style.textMuted : style.textSecondary);
    return canvas.AddText(style.body, Scale(desc, kContextBodySize),
                          {.x = desc.rect.min.x + (desc.rect.Width() - labelSize.x) * 0.5F,
                           .y = desc.rect.min.y + (desc.rect.Height() - labelSize.y) * 0.5F},
                          labelColor, desc.label);
}

[[nodiscard]] auto DrawContextObjectMode(dgui::DguiCanvas& canvas, const DuctToolbarItemDesc& desc,
                                         const dgui::DguiInteractionResult& hit,
                                         const ResolvedToolbarItemStyle& style) -> Result<void> {
    if (desc.selected) {
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.selected,
                                      Scale(desc, kContextSelectedRounding)));
    } else if (hit.hovered) {
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.raisedHover,
                                      Scale(desc, kContextSelectedRounding)));
    }
    DUCT_TRY_ASSIGN(auto labelSize,
                    canvas.MeasureText(style.body, Scale(desc, kContextBodySize), desc.label));
    const float iconSize = Scale(desc, kContextObjectIconSize);
    const float contentWidth = iconSize + Scale(desc, kContextObjectIconGap) + labelSize.x;
    const float contentX = desc.rect.min.x + (desc.rect.Width() - contentWidth) * 0.5F;
    const dgui::DguiColor iconColor =
        desc.selected ? style.text
                      : (desc.disabled ? dgui::WithAlpha(style.textMuted, kContextMutedIconAlpha)
                                       : 0xFFFFFFFFU);
    const dgui::DguiColor labelColor =
        desc.selected ? style.text : (desc.disabled ? style.textMuted : style.textSecondary);
    DUCT_TRY(canvas.AddIcon(desc.iconRole,
                            {.x = contentX,
                             .y = desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F},
                            {.x = contentX + iconSize,
                             .y = desc.rect.min.y + (desc.rect.Height() + iconSize) * 0.5F},
                            iconColor));
    return canvas.AddText(style.body, Scale(desc, kContextBodySize),
                          {.x = contentX + iconSize + Scale(desc, kContextObjectIconGap),
                           .y = desc.rect.min.y + (desc.rect.Height() - labelSize.y) * 0.5F},
                          labelColor, desc.label);
}

[[nodiscard]] auto DrawContextLeadingIconText(
    dgui::DguiCanvas& canvas, const DuctToolbarItemDesc& desc,
    const dgui::DguiInteractionResult& hit, const ResolvedToolbarItemStyle& style) -> Result<void> {
    DUCT_TRY(DrawContextSegmentBackground(canvas, hit, desc, style));
    const dgui::DguiColor color =
        desc.selected ? style.text : (desc.disabled ? style.textMuted : style.textSecondary);
    const float iconSize = Scale(desc, kContextLeadingIconSize);
    DUCT_TRY(canvas.AddIcon(desc.iconRole,
                            {.x = desc.rect.min.x + Scale(desc, kContextLeadingIconInsetX),
                             .y = desc.rect.min.y + Scale(desc, kContextLeadingIconInsetY)},
                            {.x = desc.rect.min.x + Scale(desc, kContextLeadingIconInsetX) + iconSize,
                             .y = desc.rect.min.y + Scale(desc, kContextLeadingIconInsetY) + iconSize},
                            color));
    DUCT_TRY_ASSIGN(auto labelSize,
                    canvas.MeasureText(style.body, Scale(desc, kContextBodySize), desc.label));
    return canvas.AddText(style.body, Scale(desc, kContextBodySize),
                          {.x = desc.rect.min.x + Scale(desc, kContextLeadingTextInset),
                           .y = desc.rect.min.y + (desc.rect.Height() - labelSize.y) * 0.5F},
                          color, desc.label);
}

[[nodiscard]] auto DrawContextToggleIcon(dgui::DguiCanvas& canvas,
                                         const DuctToolbarItemDesc& desc,
                                         const dgui::DguiInteractionResult& hit,
                                         const ResolvedToolbarItemStyle& style) -> Result<void> {
    DUCT_TRY(DrawContextSegmentBackground(canvas, hit, desc, style));
    const dgui::DguiColor restingColor =
        desc.iconTone == DuctToolbarItemIconTone::Muted
            ? dgui::WithAlpha(style.textMuted, kContextMutedIconAlpha)
            : style.textSecondary;
    const dgui::DguiColor iconColor =
        desc.selected ? style.text
                      : (desc.disabled ? dgui::WithAlpha(style.textMuted,
                                                         kContextDisabledToggleIconAlpha)
                                       : restingColor);
    const float iconSize = Scale(desc, kContextToggleIconSize);
    const float iconX = desc.rect.min.x + (desc.rect.Width() - iconSize) * 0.5F;
    const float iconY = desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F;
    return canvas.AddIcon(desc.iconRole, {.x = iconX, .y = iconY},
                          {.x = iconX + iconSize, .y = iconY + iconSize}, iconColor);
}

} // namespace

auto DuctToolbar(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                 const DuctToolbarDesc& desc) -> Result<DuctToolbarResult> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY_ASSIGN(auto chrome, ResolveChrome(context, desc));
    DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, chrome.fill, chrome.rounding));
    if (chrome.drawsBorder) {
        DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, chrome.border, chrome.rounding,
                                chrome.borderThickness));
    }
    if (chrome.drawsBottomDivider) {
        const float y = std::floor((desc.rect.max.y - desc.scale) / desc.scale) * desc.scale;
        DUCT_TRY(canvas.AddLine({.x = desc.rect.min.x, .y = y}, {.x = desc.rect.max.x, .y = y},
                                chrome.divider, desc.scale));
    }
    return Result<DuctToolbarResult>::Ok({});
}

auto DuctToolbarItem(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                     const DuctToolbarItemDesc& desc) -> Result<DuctToolbarItemResult> {
    DUCT_TRY(ValidateItemDesc(desc));
    DUCT_TRY_ASSIGN(auto style, ResolveItemStyle(context));
    if (ItemHasIcon(desc.kind)) {
        DUCT_TRY(detail::ValidateIconRole(context, desc.iconRole, "DuctToolbar item"));
    }
    DUCT_TRY_ASSIGN(auto hit,
                    canvas.HitTarget({.id = desc.id, .rect = desc.rect, .disabled = desc.disabled}));

    switch (desc.kind) {
    case DuctToolbarItemKind::GlobalFileCommand:
    case DuctToolbarItemKind::GlobalHistoryCommand: {
        DUCT_TRY(DrawGlobalCommandBackground(canvas, hit, desc, style));
        const float iconSize = Scale(desc, desc.kind == DuctToolbarItemKind::GlobalFileCommand
                                               ? 15.0F
                                               : 16.0F);
        const dgui::DguiColor rest = PackSrgb(154, 158, 157);
        const dgui::DguiColor hovered = PackSrgb(218, 220, 216);
        const dgui::DguiColor iconColor =
            desc.disabled ? dgui::WithAlpha(rest, kGlobalDisabledIconAlpha)
                          : (hit.hovered ? hovered : rest);
        const float iconX = desc.rect.min.x + (desc.rect.Width() - iconSize) * 0.5F;
        const float iconY = desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F;
        DUCT_TRY(canvas.AddIcon(desc.iconRole, {.x = iconX, .y = iconY},
                                {.x = iconX + iconSize, .y = iconY + iconSize}, iconColor));
        break;
    }
    case DuctToolbarItemKind::GlobalDebugSession: {
        if (desc.selected) {
            DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, PackSrgb(42, 24, 25),
                                          kGlobalCommandRounding));
            DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, PackSrgb(108, 48, 52),
                                    kGlobalCommandRounding));
        }
        DUCT_TRY(DrawGlobalCommandBackground(canvas, hit, desc, style));
        const float iconSize = Scale(desc, 20.0F);
        const float pressOffset = hit.active ? 1.0F : 0.0F;
        const float iconX = desc.rect.min.x + Scale(desc, 4.0F);
        const float iconY = desc.rect.min.y + Scale(desc, 4.0F) + pressOffset;
        DUCT_TRY(canvas.AddIcon(desc.iconRole, {.x = iconX, .y = iconY},
                                {.x = iconX + iconSize, .y = iconY + iconSize},
                                desc.selected ? style.error : 0xFFFFFFFFU));
        break;
    }
    case DuctToolbarItemKind::ContextObjectMode:
        DUCT_TRY(DrawContextObjectMode(canvas, desc, hit, style));
        break;
    case DuctToolbarItemKind::ContextText:
        DUCT_TRY(DrawContextText(canvas, desc, hit, style));
        break;
    case DuctToolbarItemKind::ContextLeadingIconText:
        DUCT_TRY(DrawContextLeadingIconText(canvas, desc, hit, style));
        break;
    case DuctToolbarItemKind::ContextToggleIcon:
        DUCT_TRY(DrawContextToggleIcon(canvas, desc, hit, style));
        break;
    }

    return Result<DuctToolbarItemResult>::Ok(
        {.interaction = hit,
         .interactionState = dgui::ResolveDguiButtonInteractionState(hit, desc.disabled, desc.selected),
         .clicked = !desc.disabled && hit.pressed});
}

} // namespace duct::editor_widgets
