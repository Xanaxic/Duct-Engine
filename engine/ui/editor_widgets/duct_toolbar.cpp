#include "engine/ui/editor_widgets/duct_toolbar.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace duct::editor_widgets {

namespace {

constexpr float kConsoleToolbarRounding = 4.0F;
constexpr std::uint8_t kConsoleToolbarDividerAlpha = 160;
constexpr float kGlobalCommandRounding = 1.5F;
constexpr float kContextSelectedRounding = 1.5F;
constexpr float kContextPressedRounding = 2.0F;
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
    dgui::Color fill = 0;
    dgui::Color divider = 0;
    float rounding = 0.0F;
    bool drawsBottomDivider = false;
};

struct ResolvedToolbarItemStyle {
    ui_theme::FontBinding body{};
    dgui::Color raisedHover = 0;
    dgui::Color inset = 0;
    dgui::Color border = 0;
    dgui::Color borderStrong = 0;
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textMuted = 0;
    dgui::Color accent = 0;
    dgui::Color selected = 0;
    dgui::Color tone = 0;
    dgui::Color toneHovered = 0;
    dgui::Color toneActive = 0;
};

[[nodiscard]] auto KindInRange(ToolbarKind kind) noexcept -> bool {
    switch (kind) {
    case ToolbarKind::AssetBrowser:
    case ToolbarKind::Console:
    case ToolbarKind::OutputLog:
    case ToolbarKind::Global:
    case ToolbarKind::Context:
        return true;
    }
    return false;
}

[[nodiscard]] auto ItemKindInRange(ToolbarItemKind kind) noexcept -> bool {
    switch (kind) {
    case ToolbarItemKind::GlobalFileCommand:
    case ToolbarItemKind::GlobalHistoryCommand:
    case ToolbarItemKind::GlobalSessionCommand:
    case ToolbarItemKind::ContextObjectMode:
    case ToolbarItemKind::ContextText:
    case ToolbarItemKind::ContextLeadingIconText:
    case ToolbarItemKind::ContextToggleIcon:
    case ToolbarItemKind::ContextIconDropdown:
        return true;
    }
    return false;
}

[[nodiscard]] auto ItemIconToneInRange(ToolbarItemIconTone tone) noexcept -> bool {
    switch (tone) {
    case ToolbarItemIconTone::Default:
    case ToolbarItemIconTone::Muted:
        return true;
    }
    return false;
}

[[nodiscard]] auto ItemHasIcon(ToolbarItemKind kind) noexcept -> bool {
    return kind != ToolbarItemKind::ContextText;
}

[[nodiscard]] auto ItemHasLabel(ToolbarItemKind kind) noexcept -> bool {
    switch (kind) {
    case ToolbarItemKind::ContextObjectMode:
    case ToolbarItemKind::ContextText:
    case ToolbarItemKind::ContextLeadingIconText:
        return true;
    case ToolbarItemKind::GlobalFileCommand:
    case ToolbarItemKind::GlobalHistoryCommand:
    case ToolbarItemKind::GlobalSessionCommand:
    case ToolbarItemKind::ContextToggleIcon:
    case ToolbarItemKind::ContextIconDropdown:
        return false;
    }
    return false;
}

[[nodiscard]] auto ValidateDesc(const ToolbarDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Toolbar requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Toolbar requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!KindInRange(desc.kind)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Toolbar kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData, "Toolbar requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateItemDesc(const ToolbarItemDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Toolbar item requires a stable control id",
                                 ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Toolbar item requires finite ordered geometry",
                                 ErrorSubsystem::Editor);
    }
    if (!ItemKindInRange(desc.kind) || !ItemIconToneInRange(desc.iconTone)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Toolbar item kind is out of range",
                                 ErrorSubsystem::Editor);
    }
    if ((desc.tone != ToolbarItemTone::Neutral && desc.tone != ToolbarItemTone::Success &&
         desc.tone != ToolbarItemTone::Info && desc.tone != ToolbarItemTone::Danger) ||
        (desc.tone != ToolbarItemTone::Neutral &&
         desc.kind != ToolbarItemKind::GlobalSessionCommand)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Toolbar item tone is invalid for its kind",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.scale.Value()) || desc.scale.Value() <= 0.0F ||
        desc.scale.Value() > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Toolbar item requires a positive finite scale",
                                 ErrorSubsystem::Editor);
    }
    if (ItemHasLabel(desc.kind) && desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Toolbar text item requires a stable label",
                                 ErrorSubsystem::Editor);
    }
    if (desc.kind != ToolbarItemKind::ContextToggleIcon &&
        desc.iconTone != ToolbarItemIconTone::Default) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Toolbar muted icon tone is limited to Context toggle items",
                                 ErrorSubsystem::Editor);
    }
    if (desc.iconDetail && desc.kind != ToolbarItemKind::ContextToggleIcon) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Toolbar icon detail is limited to Context toggle items",
                                 ErrorSubsystem::Editor);
    }
    if ((desc.dropdownRegion != ContextDropdownRegion::ContextBar &&
         desc.dropdownRegion != ContextDropdownRegion::Viewport) ||
        (desc.dropdownRegion == ContextDropdownRegion::Viewport &&
         desc.kind != ToolbarItemKind::ContextIconDropdown)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Toolbar dropdown region is invalid for this item",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveColor(const dgui::Context& context, ui_theme::ColorRole role)
    -> Result<dgui::Color> {
    return context.ResolveColor(role);
}

[[nodiscard]] auto ResolveChrome(const dgui::Context& context, const ToolbarDesc& desc)
    -> Result<ResolvedToolbarChrome> {
    DUCT_TRY(detail::ValidateContext(context, "Toolbar"));
    switch (desc.kind) {
    case ToolbarKind::AssetBrowser: {
        DUCT_TRY_ASSIGN(auto fill, ResolveColor(context, ui_theme::ColorRole::SurfaceRaised));
        return Result<ResolvedToolbarChrome>::Ok({.fill = fill});
    }
    case ToolbarKind::Console:
    case ToolbarKind::OutputLog: {
        DUCT_TRY_ASSIGN(auto fill, ResolveColor(context, ui_theme::ColorRole::SurfaceToolbar));
        DUCT_TRY_ASSIGN(auto divider, ResolveColor(context, ui_theme::ColorRole::NavigationShadow));
        return Result<ResolvedToolbarChrome>::Ok(
            {.fill = fill,
             .divider = dgui::WithAlpha(divider, kConsoleToolbarDividerAlpha),
             .rounding = kConsoleToolbarRounding * desc.scale.Value(),
             .drawsBottomDivider = true});
    }
    case ToolbarKind::Global: {
        DUCT_TRY_ASSIGN(auto fill, ResolveColor(context, ui_theme::ColorRole::SurfacePanel));
        return Result<ResolvedToolbarChrome>::Ok({.fill = fill});
    }
    case ToolbarKind::Context: {
        DUCT_TRY_ASSIGN(auto fill, ResolveColor(context, ui_theme::ColorRole::SurfaceMetadata));
        return Result<ResolvedToolbarChrome>::Ok({.fill = fill});
    }
    }
    return Result<ResolvedToolbarChrome>::Err(
        ErrorCode::InvalidData, "Toolbar kind is out of range", ErrorSubsystem::Editor);
}

[[nodiscard]] auto ResolveItemStyle(const dgui::Context& context, ToolbarItemTone itemTone)
    -> Result<ResolvedToolbarItemStyle> {
    DUCT_TRY(detail::ValidateContext(context, "Toolbar item"));
    DUCT_TRY_ASSIGN(auto body, context.ResolveFont(ui_theme::FontRole::Body));
    DUCT_TRY_ASSIGN(auto raisedHover,
                    ResolveColor(context, ui_theme::ColorRole::SurfaceRaisedHover));
    DUCT_TRY_ASSIGN(auto inset, ResolveColor(context, ui_theme::ColorRole::SurfaceInset));
    DUCT_TRY_ASSIGN(auto border, ResolveColor(context, ui_theme::ColorRole::Border));
    DUCT_TRY_ASSIGN(auto borderStrong, ResolveColor(context, ui_theme::ColorRole::BorderStrong));
    DUCT_TRY_ASSIGN(auto text, ResolveColor(context, ui_theme::ColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto textSecondary, ResolveColor(context, ui_theme::ColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto textMuted, ResolveColor(context, ui_theme::ColorRole::TextDisabled));
    DUCT_TRY_ASSIGN(auto accent, ResolveColor(context, ui_theme::ColorRole::Accent));
    DUCT_TRY_ASSIGN(auto selected, ResolveColor(context, ui_theme::ColorRole::SurfaceSelected));
    auto tone = text;
    auto toneHovered = text;
    auto toneActive = text;
    if (itemTone != ToolbarItemTone::Neutral) {
        using Role = ui_theme::ColorRole;
        auto roles = std::array{Role::Danger, Role::DangerHovered, Role::DangerActive};
        if (itemTone == ToolbarItemTone::Success)
            roles = {Role::Success, Role::SuccessHovered, Role::SuccessActive};
        else if (itemTone == ToolbarItemTone::Info)
            roles = {Role::Info, Role::InfoHovered, Role::InfoActive};
        DUCT_TRY_ASSIGN(tone, ResolveColor(context, roles[0]));
        DUCT_TRY_ASSIGN(toneHovered, ResolveColor(context, roles[1]));
        DUCT_TRY_ASSIGN(toneActive, ResolveColor(context, roles[2]));
    }
    return Result<ResolvedToolbarItemStyle>::Ok({.body = body,
                                                 .raisedHover = raisedHover,
                                                 .inset = inset,
                                                 .border = border,
                                                 .borderStrong = borderStrong,
                                                 .text = text,
                                                 .textSecondary = textSecondary,
                                                 .textMuted = textMuted,
                                                 .accent = accent,
                                                 .selected = selected,
                                                 .tone = tone,
                                                 .toneHovered = toneHovered,
                                                 .toneActive = toneActive});
}

[[nodiscard]] auto Scale(const ToolbarItemDesc& desc, float value) noexcept -> float {
    return value * desc.scale.Value();
}

[[nodiscard]] auto PackSrgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                            std::uint8_t alpha = 255) noexcept -> dgui::Color {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

[[nodiscard]] auto
DrawGlobalCommandBackground(dgui::Canvas& canvas, const dgui::InteractionResult& hit,
                            const ToolbarItemDesc& desc, const ResolvedToolbarItemStyle& style)
    -> Result<void> {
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

[[nodiscard]] auto DrawContextMarker(dgui::Canvas& canvas, const ToolbarItemDesc& desc,
                                     const ResolvedToolbarItemStyle& style) -> Result<void> {
    const float y = std::floor((desc.rect.max.y - Scale(desc, kContextSelectedMarkerOffset)) /
                               desc.scale.Value()) *
                    desc.scale.Value();
    return canvas.AddLine({.x = desc.rect.min.x + Scale(desc, kContextSelectedMarkerInset), .y = y},
                          {.x = desc.rect.max.x - Scale(desc, kContextSelectedMarkerInset), .y = y},
                          style.accent, Scale(desc, kContextSelectedMarkerThickness));
}

[[nodiscard]] auto
DrawContextSegmentBackground(dgui::Canvas& canvas, const dgui::InteractionResult& hit,
                             const ToolbarItemDesc& desc, const ResolvedToolbarItemStyle& style)
    -> Result<void> {
    if (hit.active) {
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.inset,
                                      Scale(desc, kContextPressedRounding)));
        DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, dgui::WithAlpha(style.border, 96),
                                Scale(desc, kContextPressedRounding), desc.scale.Value()));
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

[[nodiscard]] auto DrawContextText(dgui::Canvas& canvas, const ToolbarItemDesc& desc,
                                   const dgui::InteractionResult& hit,
                                   const ResolvedToolbarItemStyle& style) -> Result<void> {
    DUCT_TRY(DrawContextSegmentBackground(canvas, hit, desc, style));
    DUCT_TRY_ASSIGN(auto labelSize, canvas.MeasureText(style.body, desc.label));
    const dgui::Color labelColor =
        desc.selected ? style.text : (desc.disabled ? style.textMuted : style.textSecondary);
    return canvas.AddText(style.body,
                          {.x = desc.rect.min.x + (desc.rect.Width() - labelSize.x) * 0.5F,
                           .y = desc.rect.min.y + (desc.rect.Height() - labelSize.y) * 0.5F},
                          labelColor, desc.label);
}

[[nodiscard]] auto DrawContextObjectMode(dgui::Canvas& canvas, const ToolbarItemDesc& desc,
                                         const dgui::InteractionResult& hit,
                                         const ResolvedToolbarItemStyle& style) -> Result<void> {
    if (desc.selected) {
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.selected,
                                      Scale(desc, kContextSelectedRounding)));
    } else if (hit.hovered) {
        DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.raisedHover,
                                      Scale(desc, kContextSelectedRounding)));
    }
    DUCT_TRY_ASSIGN(auto labelSize, canvas.MeasureText(style.body, desc.label));
    const float iconSize = Scale(desc, kContextObjectIconSize);
    const float contentWidth = iconSize + Scale(desc, kContextObjectIconGap) + labelSize.x;
    const float contentX = desc.rect.min.x + (desc.rect.Width() - contentWidth) * 0.5F;
    const dgui::Color iconColor =
        desc.selected ? style.text
                      : (desc.disabled ? dgui::WithAlpha(style.textMuted, kContextMutedIconAlpha)
                                       : 0xFFFFFFFFU);
    const dgui::Color labelColor =
        desc.selected ? style.text : (desc.disabled ? style.textMuted : style.textSecondary);
    DUCT_TRY(canvas.AddIcon(
        desc.iconRole,
        {.x = contentX, .y = desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F},
        {.x = contentX + iconSize, .y = desc.rect.min.y + (desc.rect.Height() + iconSize) * 0.5F},
        iconColor));
    return canvas.AddText(style.body,
                          {.x = contentX + iconSize + Scale(desc, kContextObjectIconGap),
                           .y = desc.rect.min.y + (desc.rect.Height() - labelSize.y) * 0.5F},
                          labelColor, desc.label);
}

[[nodiscard]] auto DrawContextLeadingIconText(dgui::Canvas& canvas, const ToolbarItemDesc& desc,
                                              const dgui::InteractionResult& hit,
                                              const ResolvedToolbarItemStyle& style)
    -> Result<void> {
    DUCT_TRY(DrawContextSegmentBackground(canvas, hit, desc, style));
    const dgui::Color color =
        desc.selected ? style.text : (desc.disabled ? style.textMuted : style.textSecondary);
    const float iconSize = Scale(desc, kContextLeadingIconSize);
    DUCT_TRY(
        canvas.AddIcon(desc.iconRole,
                       {.x = desc.rect.min.x + Scale(desc, kContextLeadingIconInsetX),
                        .y = desc.rect.min.y + Scale(desc, kContextLeadingIconInsetY)},
                       {.x = desc.rect.min.x + Scale(desc, kContextLeadingIconInsetX) + iconSize,
                        .y = desc.rect.min.y + Scale(desc, kContextLeadingIconInsetY) + iconSize},
                       color));
    DUCT_TRY_ASSIGN(auto labelSize, canvas.MeasureText(style.body, desc.label));
    return canvas.AddText(style.body,
                          {.x = desc.rect.min.x + Scale(desc, kContextLeadingTextInset),
                           .y = desc.rect.min.y + (desc.rect.Height() - labelSize.y) * 0.5F},
                          color, desc.label);
}

[[nodiscard]] auto DrawContextToggleIcon(dgui::Canvas& canvas, const ToolbarItemDesc& desc,
                                         const dgui::InteractionResult& hit,
                                         const ResolvedToolbarItemStyle& style) -> Result<void> {
    const bool viewport = desc.dropdownRegion == ContextDropdownRegion::Viewport;
    if (viewport) {
        if (!desc.disabled && (hit.hovered || hit.active || desc.selected)) {
            DUCT_TRY(canvas.AddRectFilled(
                desc.rect.min, desc.rect.max,
                dgui::WithAlpha(style.text, hit.active || desc.selected ? 51 : 31),
                Scale(desc, 2.0F)));
        }
        if (hit.focused && !desc.disabled) {
            DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max,
                                    dgui::WithAlpha(style.borderStrong, 128), Scale(desc, 2.0F),
                                    desc.scale.Value()));
        }
    } else {
        DUCT_TRY(DrawContextSegmentBackground(canvas, hit, desc, style));
    }
    const dgui::Color restingColor = desc.iconTone == ToolbarItemIconTone::Muted
                                         ? dgui::WithAlpha(style.textMuted, kContextMutedIconAlpha)
                                         : style.textSecondary;
    const dgui::Color iconColor =
        viewport && desc.disabled ? style.textMuted
        : desc.selected || (viewport && (hit.hovered || hit.active) && !desc.disabled)
            ? style.text
            : (desc.disabled ? dgui::WithAlpha(style.textMuted, kContextDisabledToggleIconAlpha)
                             : restingColor);
    const float iconSize = Scale(desc, kContextToggleIconSize);
    const bool dropdown = desc.kind == ToolbarItemKind::ContextIconDropdown;
    const float chevronSize = Scale(desc, 7.0F);
    const bool textContent = dropdown && !desc.label.empty();
    const float chevronGap = Scale(desc, viewport ? (textContent ? 4.0F : 5.0F) : 6.0F);
    float contentSize = iconSize;
    if (textContent) {
        DUCT_TRY_ASSIGN(auto measured, canvas.MeasureText(style.body, desc.label));
        contentSize = measured.x;
    }
    const float contentWidth = contentSize + (dropdown ? chevronGap + chevronSize : 0.0F);
    const float iconX = desc.rect.min.x + (viewport ? Scale(desc, textContent ? 4.0F : 5.0F)
                                                    : (desc.rect.Width() - contentWidth) * 0.5F);
    const float iconY = desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F;
    const dgui::Vec2 iconMin{.x = iconX, .y = iconY};
    const dgui::Vec2 iconMax{.x = iconX + iconSize, .y = iconY + iconSize};
    const dgui::Color mainTint = desc.iconDetail && desc.disabled
                                     ? dgui::WithAlpha(iconColor, kContextDisabledToggleIconAlpha)
                                     : iconColor;
    if (textContent) {
        DUCT_TRY(canvas.AddTextClipped(
            style.body,
            {.x = iconX, .y = desc.rect.min.y + (desc.rect.Height() - style.body.sizePx) * 0.5F},
            iconColor, desc.label, desc.rect.min,
            {.x = iconX + contentSize, .y = desc.rect.max.y}));
    } else {
        DUCT_TRY(canvas.AddIcon(desc.iconRole, iconMin, iconMax, mainTint));
    }
    if (desc.iconDetail) {
        const dgui::Color detailTint =
            desc.disabled ? dgui::WithAlpha(desc.iconDetail->tint, kContextDisabledToggleIconAlpha)
                          : desc.iconDetail->tint;
        DUCT_TRY(canvas.AddIcon(desc.iconDetail->role, iconMin, iconMax, detailTint));
    }
    if (dropdown) {
        const float chevronX = iconX + contentSize + chevronGap;
        const float chevronY = desc.rect.min.y + (desc.rect.Height() - chevronSize) * 0.5F;
        DUCT_TRY(canvas.AddIcon(ui_theme::EditorIconRole::EditorChevronDown, {chevronX, chevronY},
                                {chevronX + chevronSize, chevronY + chevronSize}, iconColor));
    }
    return Result<void>::Ok();
}

} // namespace

auto Toolbar(const dgui::Context& context, dgui::Canvas& canvas, const ToolbarDesc& desc)
    -> Result<ToolbarResult> {
    DUCT_TRY(ValidateDesc(desc));
    DUCT_TRY_ASSIGN(auto chrome, ResolveChrome(context, desc));
    DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, chrome.fill, chrome.rounding));
    if (chrome.drawsBottomDivider) {
        const float y = std::floor((desc.rect.max.y - desc.scale.Value()) / desc.scale.Value()) *
                        desc.scale.Value();
        DUCT_TRY(canvas.AddLine({.x = desc.rect.min.x, .y = y}, {.x = desc.rect.max.x, .y = y},
                                chrome.divider, desc.scale.Value()));
    }
    return Result<ToolbarResult>::Ok({});
}

auto ToolbarItem(const dgui::Context& context, dgui::Canvas& canvas, const ToolbarItemDesc& desc)
    -> Result<ToolbarItemResult> {
    DUCT_TRY(ValidateItemDesc(desc));
    DUCT_TRY_ASSIGN(auto style, ResolveItemStyle(context, desc.tone));
    const bool textContent =
        desc.kind == ToolbarItemKind::ContextIconDropdown && !desc.label.empty();
    if (ItemHasIcon(desc.kind) && !textContent) {
        DUCT_TRY(detail::ValidateIconRole(context, desc.iconRole, "Toolbar item"));
    }
    if (desc.iconDetail) {
        DUCT_TRY(detail::ValidateIconRole(context, desc.iconDetail->role, "Toolbar icon detail"));
    }
    if (desc.kind == ToolbarItemKind::ContextIconDropdown) {
        DUCT_TRY(detail::ValidateIconRole(context, ui_theme::EditorIconRole::EditorChevronDown,
                                          "Toolbar dropdown"));
    }
    DUCT_TRY_ASSIGN(
        auto hit, canvas.HitTarget({.id = desc.id, .rect = desc.rect, .disabled = desc.disabled}));

    switch (desc.kind) {
    case ToolbarItemKind::GlobalFileCommand:
    case ToolbarItemKind::GlobalHistoryCommand: {
        DUCT_TRY(DrawGlobalCommandBackground(canvas, hit, desc, style));
        const float iconSize =
            Scale(desc, desc.kind == ToolbarItemKind::GlobalFileCommand ? 15.0F : 16.0F);
        const dgui::Color rest = PackSrgb(154, 158, 157);
        const dgui::Color hovered = PackSrgb(218, 220, 216);
        const dgui::Color iconColor = desc.disabled
                                          ? dgui::WithAlpha(rest, kGlobalDisabledIconAlpha)
                                          : (hit.hovered ? hovered : rest);
        const float iconX = desc.rect.min.x + (desc.rect.Width() - iconSize) * 0.5F;
        const float iconY = desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F;
        DUCT_TRY(canvas.AddIcon(desc.iconRole, {.x = iconX, .y = iconY},
                                {.x = iconX + iconSize, .y = iconY + iconSize}, iconColor));
        break;
    }
    case ToolbarItemKind::GlobalSessionCommand: {
        DUCT_TRY(DrawGlobalCommandBackground(canvas, hit, desc, style));
        if (desc.selected) {
            DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, style.selected,
                                          kGlobalCommandRounding));
            DUCT_TRY(
                canvas.AddRect(desc.rect.min, desc.rect.max, style.accent, kGlobalCommandRounding));
        }
        const auto color = desc.disabled ? style.textMuted
                           : hit.active  ? style.toneActive
                           : hit.hovered ? style.toneHovered
                                         : style.tone;
        const float pressOffset = hit.active ? Scale(desc, 1.0F) : 0.0F;
        const float iconSize = Scale(desc, 20.0F);
        const float iconX = desc.rect.min.x + (desc.rect.Width() - iconSize) * 0.5F;
        const float iconY = desc.rect.min.y + (desc.rect.Height() - iconSize) * 0.5F + pressOffset;
        DUCT_TRY(canvas.AddIcon(desc.iconRole, {iconX, iconY}, {iconX + iconSize, iconY + iconSize},
                                color));
        break;
    }
    case ToolbarItemKind::ContextObjectMode:
        DUCT_TRY(DrawContextObjectMode(canvas, desc, hit, style));
        break;
    case ToolbarItemKind::ContextText:
        DUCT_TRY(DrawContextText(canvas, desc, hit, style));
        break;
    case ToolbarItemKind::ContextLeadingIconText:
        DUCT_TRY(DrawContextLeadingIconText(canvas, desc, hit, style));
        break;
    case ToolbarItemKind::ContextToggleIcon:
    case ToolbarItemKind::ContextIconDropdown:
        DUCT_TRY(DrawContextToggleIcon(canvas, desc, hit, style));
        break;
    }

    return Result<ToolbarItemResult>::Ok(
        {.interaction = hit,
         .interactionState = dgui::ResolveButtonInteractionState(hit, desc.disabled, desc.selected),
         .clicked = !desc.disabled && hit.pressed});
}

} // namespace duct::editor_widgets
