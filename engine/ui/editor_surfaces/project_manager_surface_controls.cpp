#include "engine/ui/editor_surfaces/project_manager_surface_controls.h"

#include "engine/ui/editor_surfaces/project_manager_surface_controls_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <string>
#include <utility>

namespace duct::editor::detail::controls {

[[nodiscard]] auto TextSize(const ui_theme::UiFontBinding& font, std::string_view text) noexcept
    -> dgui::DguiVec2 {
    auto measured = dgui::MeasureText(font, text);
    return measured.IsOk() ? measured.Unwrap() : dgui::DguiVec2{};
}

[[nodiscard]] auto SnapTextPosition(const dgui::DguiCanvas& canvas,
                                    const dgui::DguiVec2& pos) noexcept -> dgui::DguiVec2 {
    const float value = canvas.FramebufferScale();
    return dgui::DguiVec2{std::round(pos.x * value) / value, std::round(pos.y * value) / value};
}

void DrawText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
              const dgui::DguiVec2& pos, dgui::DguiColor color, std::string_view text) noexcept {
    canvas.AddText(font, SnapTextPosition(canvas, pos), color, text).Unwrap();
}

void DrawClippedText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                     const dgui::DguiVec2& pos, dgui::DguiColor color, std::string_view text,
                     const dgui::DguiVec2& clipMin, const dgui::DguiVec2& clipMax) noexcept {
    canvas.AddTextClipped(font, SnapTextPosition(canvas, pos), color, text, clipMin, clipMax)
        .Unwrap();
}

[[nodiscard]] auto BadgeColors(const ProjectManagerCanvasContext& context,
                               ProjectManagerTagTone tone) noexcept
    -> std::array<dgui::DguiColor, 3> {
    switch (tone) {
    case ProjectManagerTagTone::Info:
        return {context.colors.tagInfoFill, context.colors.tagInfoBorder,
                context.colors.tagInfoText};
    case ProjectManagerTagTone::Success:
        return {context.colors.tagSuccessFill, context.colors.tagSuccessBorder,
                context.colors.tagSuccessText};
    case ProjectManagerTagTone::Warning:
        return {context.colors.tagWarningFill, context.colors.tagWarningBorder,
                context.colors.accent};
    case ProjectManagerTagTone::Error:
        return {context.colors.tagErrorFill, context.colors.tagErrorBorder, context.colors.error};
    case ProjectManagerTagTone::Neutral:
        break;
    }
    return {context.colors.tagNeutralFill, context.colors.border, context.colors.secondary};
}

[[nodiscard]] auto DrawIcon(const ProjectManagerCanvasContext& context,
                            ui_theme::EditorIconRole role, const dgui::DguiVec2& min,
                            const dgui::DguiVec2& max, dgui::DguiColor tint) -> Result<void> {
    auto icon = context.icons.Icon(role);
    if (icon.IsErr()) {
        return duct::PropagateError(std::move(icon).TakeError(), "ProjectManager surface icon");
    }
    const auto desc = icon.Unwrap();
    context.canvas
        .AddImage(desc.texture, min, max,
                  dgui::DguiUvRect{
                      .u0 = desc.uv.u0, .v0 = desc.uv.v0, .u1 = desc.uv.u1, .v1 = desc.uv.v1},
                  tint)
        .Unwrap();
    return Result<void>::Ok();
}

void DrawControlFrame(const ProjectManagerCanvasContext& context, const dgui::DguiVec2& min,
                      const dgui::DguiVec2& max, bool hovered, bool active) {
    const dgui::DguiColor fill =
        active ? context.colors.surfaceActive
               : (hovered ? context.colors.controlHover : context.colors.control);
    const dgui::DguiColor border =
        active ? context.colors.accent
               : (hovered ? context.colors.borderStrong : context.colors.border);
    context.canvas.AddRectFilled(min, max, fill, 4.0F).Unwrap();
    context.canvas.AddRect(min, max, border, 4.0F, active ? 1.5F : 1.0F).Unwrap();
}

} // namespace duct::editor::detail::controls

namespace duct::editor {

using namespace detail::controls;

auto ProjectManagerBadgeWidth(const ProjectManagerCanvasContext& context,
                              std::string_view label) noexcept -> float {
    return TextSize(context.fonts.small, label).x + 20.0F;
}

void DrawProjectManagerPanelFrame(const ProjectManagerCanvasContext& context, dgui::DguiVec2 min,
                                  dgui::DguiVec2 max, bool border) noexcept {
    context.canvas.AddRectFilled(min, max, context.colors.panel, 5.0F).Unwrap();
    if (border) {
        context.canvas.AddRect(min, max, context.colors.border, 5.0F).Unwrap();
    }
}

void DrawProjectManagerCenteredMessage(const ProjectManagerCanvasContext& context,
                                       std::string_view label, dgui::DguiVec2 min,
                                       dgui::DguiVec2 max) noexcept {
    const dgui::DguiVec2 messageSize = TextSize(context.fonts.ui, label);
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{min.x + (max.x - min.x - messageSize.x) * 0.5F, min.y},
             context.colors.secondary, label);
}

void DrawProjectManagerBadge(const ProjectManagerCanvasContext& context, std::string_view label,
                             ProjectManagerTagTone tone, dgui::DguiVec2 min) noexcept {
    const auto colors = BadgeColors(context, tone);
    const float width = ProjectManagerBadgeWidth(context, label);
    const dgui::DguiVec2 max{min.x + width, min.y + 28.0F};
    context.canvas.AddRectFilled(min, max, colors[0], 4.0F).Unwrap();
    context.canvas.AddRect(min, max, colors[1], 4.0F).Unwrap();
    const dgui::DguiVec2 size = TextSize(context.fonts.small, label);
    DrawText(
        context.canvas, context.fonts.small,
        dgui::DguiVec2{min.x + (width - size.x) * 0.5F, min.y + (28.0F - size.y) * 0.5F - 1.0F},
        colors[2], label);
}

auto DrawProjectManagerButton(const ProjectManagerCanvasContext& context,
                              const ProjectManagerButtonDesc& desc) -> Result<bool> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = desc.stableId},
        .rect = dgui::DguiRect{.min = desc.min, .max = desc.max},
        .disabled = !desc.enabled,
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(std::move(hit).TakeError());
    }
    const bool clicked = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;
    const bool active = hit.Unwrap().active;

    dgui::DguiColor fill = hovered ? context.colors.controlHover : context.colors.control;
    dgui::DguiColor border = hovered ? context.colors.borderStrong : context.colors.border;
    dgui::DguiColor foreground = desc.enabled ? context.colors.text : context.colors.muted;
    if (desc.tone == ProjectManagerButtonTone::Primary && desc.enabled) {
        fill = hovered ? context.colors.accentHover : context.colors.accent;
        border = fill;
        foreground = context.colors.textOnAccent;
    } else if (desc.tone == ProjectManagerButtonTone::Danger && desc.enabled) {
        foreground = context.colors.error;
        border = hovered ? context.colors.error : context.colors.border;
    }
    if (active && desc.tone != ProjectManagerButtonTone::Primary) {
        fill = context.colors.popup;
    }
    context.canvas.AddRectFilled(desc.min, desc.max, fill, 4.0F).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, border, 4.0F).Unwrap();

    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, desc.label);
    float iconX = 0.0F;
    float textX = 0.0F;
    if (!desc.drawIcon) {
        textX = desc.min.x + (desc.max.x - desc.min.x - labelSize.x) * 0.5F;
    } else if (desc.contentLayout == ProjectManagerButtonContentLayout::ActionColumns) {
        auto content = ResolveProjectManagerAdaptiveActionContentLayout(
            desc.max.x - desc.min.x, kProjectManagerButtonIconSize,
            kProjectManagerButtonIconTextGap, labelSize.x, kProjectManagerButtonHorizontalInset);
        if (content.IsErr()) {
            return Result<bool>::Err(std::move(content).TakeError());
        }
        iconX = desc.min.x + content.Unwrap().iconX;
        textX = desc.min.x + content.Unwrap().textX;
    } else {
        auto content = ResolveProjectManagerCenteredContentLayout(
            desc.max.x - desc.min.x, kProjectManagerButtonIconSize,
            kProjectManagerButtonIconTextGap, labelSize.x);
        if (content.IsErr()) {
            return Result<bool>::Err(std::move(content).TakeError());
        }
        iconX = desc.min.x + content.Unwrap().iconX;
        textX = desc.min.x + content.Unwrap().textX;
    }

    auto vertical = ResolveProjectManagerButtonVerticalLayout(
        desc.max.y - desc.min.y, kProjectManagerButtonIconSize, labelSize.y);
    if (vertical.IsErr()) {
        return Result<bool>::Err(std::move(vertical).TakeError());
    }
    if (desc.drawIcon) {
        const dgui::DguiVec2 iconMin{iconX, desc.min.y + vertical.Unwrap().iconY};
        const dgui::DguiColor iconForeground = desc.iconTone == ProjectManagerButtonIconTone::Accent
                                                   ? context.colors.accent
                                                   : foreground;
        auto icon = DrawIcon(context, desc.iconRole, iconMin,
                             dgui::DguiVec2{iconMin.x + kProjectManagerButtonIconSize,
                                            iconMin.y + kProjectManagerButtonIconSize},
                             iconForeground);
        if (icon.IsErr()) {
            return Result<bool>::Err(std::move(icon).TakeError());
        }
    }
    DrawClippedText(context.canvas, context.fonts.ui,
                    dgui::DguiVec2{textX, desc.min.y + vertical.Unwrap().textY}, foreground,
                    desc.label,
                    dgui::DguiVec2{desc.min.x + kProjectManagerButtonHorizontalInset, desc.min.y},
                    dgui::DguiVec2{desc.max.x - kProjectManagerButtonHorizontalInset, desc.max.y});
    return Result<bool>::Ok(clicked);
}

auto DrawProjectManagerTextButton(const ProjectManagerCanvasContext& context,
                                  const ProjectManagerTextButtonDesc& desc) -> Result<bool> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = desc.stableId},
        .rect = dgui::DguiRect{.min = desc.min, .max = desc.max},
        .disabled = !desc.enabled,
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(std::move(hit).TakeError());
    }
    const bool pressed = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;
    const bool active = hit.Unwrap().active;

    dgui::DguiColor fill = hovered ? context.colors.controlHover : context.colors.control;
    dgui::DguiColor border = hovered ? context.colors.borderStrong : context.colors.border;
    dgui::DguiColor foreground = desc.enabled ? context.colors.text : context.colors.muted;
    if (desc.tone == ProjectManagerButtonTone::Primary && desc.enabled) {
        fill = hovered ? context.colors.accentHover : context.colors.accent;
        border = fill;
        foreground = context.colors.textOnAccent;
    } else if (desc.tone == ProjectManagerButtonTone::Danger && desc.enabled) {
        fill = hovered ? context.colors.dangerHover : context.colors.danger;
        border = fill;
        foreground = context.colors.textOnAccent;
    }
    if (active && desc.tone == ProjectManagerButtonTone::Secondary) {
        fill = context.colors.popup;
    }
    context.canvas.AddRectFilled(desc.min, desc.max, fill, 4.0F).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, border, 4.0F).Unwrap();
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, desc.label);
    DrawClippedText(
        context.canvas, context.fonts.ui,
        dgui::DguiVec2{desc.min.x + (desc.max.x - desc.min.x - labelSize.x) * 0.5F,
                       desc.min.y + (desc.max.y - desc.min.y - labelSize.y) * 0.5F - 1.0F},
        foreground, desc.label, desc.min, desc.max);
    return Result<bool>::Ok(pressed);
}

auto DrawProjectManagerFilterButton(const ProjectManagerCanvasContext& context,
                                    const ProjectManagerFilterButtonDesc& desc) -> Result<bool> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = desc.stableId},
        .rect = dgui::DguiRect{.min = desc.min, .max = desc.max},
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(std::move(hit).TakeError());
    }
    const bool clicked = hit.Unwrap().pressed;
    const bool hovered = hit.Unwrap().hovered;

    const dgui::DguiColor fill =
        desc.selected ? context.colors.surfaceSelected
                      : (hovered ? context.colors.controlHover : context.colors.control);
    const dgui::DguiColor border = desc.selected ? context.colors.accent : context.colors.border;
    context.canvas.AddRectFilled(desc.min, desc.max, fill, 4.0F).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, border, 4.0F).Unwrap();
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, desc.label);
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{desc.min.x + (desc.max.x - desc.min.x - labelSize.x) * 0.5F,
                            desc.min.y + (desc.max.y - desc.min.y - labelSize.y) * 0.5F - 1.0F},
             desc.selected ? context.colors.accent : context.colors.secondary, desc.label);
    return Result<bool>::Ok(clicked);
}

auto DrawProjectManagerModalHeader(const ProjectManagerCanvasContext& context,
                                   const ProjectManagerModalHeaderDesc& desc)
    -> Result<ProjectManagerModalHeaderResult> {
    if (desc.fillBody) {
        context.canvas.AddRectFilled(desc.min, desc.max, context.colors.modal, 6.0F).Unwrap();
    }
    context.canvas.AddRectFilled(desc.min, desc.headerMax, context.colors.modalHeader, 6.0F)
        .Unwrap();
    const float headerLineY = desc.headerLineY > 0.0F ? desc.headerLineY : desc.headerMax.y;
    context.canvas
        .AddLine(dgui::DguiVec2{desc.min.x, headerLineY}, dgui::DguiVec2{desc.max.x, headerLineY},
                 context.colors.border)
        .Unwrap();
    DrawText(context.canvas, context.fonts.heading, desc.titlePos, context.colors.text, desc.title);

    const dgui::DguiVec2 closeMin{desc.max.x - 48.0F, desc.min.y + 11.0F};
    const dgui::DguiVec2 closeMax{desc.max.x - 12.0F, closeMin.y + 36.0F};
    auto closeHit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = desc.closeStableId},
        .rect = dgui::DguiRect{.min = closeMin, .max = closeMax},
    });
    if (closeHit.IsErr()) {
        return Result<ProjectManagerModalHeaderResult>::Err(std::move(closeHit).TakeError());
    }
    const bool closeHovered = closeHit.Unwrap().hovered;
    if (closeHovered) {
        context.canvas.AddRectFilled(closeMin, closeMax, context.colors.controlHover, 4.0F)
            .Unwrap();
    }
    constexpr float kCloseIconSize = 20.0F;
    const dgui::DguiVec2 closeIconMin{closeMin.x + 8.0F, closeMin.y + 8.0F};
    auto closeIcon =
        DrawIcon(context, ui_theme::EditorIconRole::ChromeClose, closeIconMin,
                 dgui::DguiVec2{closeIconMin.x + kCloseIconSize, closeIconMin.y + kCloseIconSize},
                 closeHovered ? context.colors.text : context.colors.secondary);
    if (closeIcon.IsErr()) {
        return Result<ProjectManagerModalHeaderResult>::Err(std::move(closeIcon).TakeError());
    }

    return Result<ProjectManagerModalHeaderResult>::Ok(
        ProjectManagerModalHeaderResult{.closeClicked = closeHit.Unwrap().pressed});
}

void DrawProjectManagerModalFooter(const ProjectManagerCanvasContext& context,
                                   dgui::DguiVec2 footerMin, dgui::DguiVec2 max) noexcept {
    context.canvas.AddRectFilled(footerMin, max, context.colors.modalFooter, 6.0F).Unwrap();
    context.canvas.AddLine(footerMin, dgui::DguiVec2{max.x, footerMin.y}, context.colors.border)
        .Unwrap();
}

auto DrawProjectManagerSearchField(const ProjectManagerCanvasContext& context, const char* stableId,
                                   const char* hint, char* buffer, std::size_t bufferSize,
                                   dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.search, 4.0F).Unwrap();
    context.canvas.AddRect(min, max, context.colors.border, 4.0F).Unwrap();
    const float height = max.y - min.y;
    constexpr float kIconSize = 24.0F;
    const dgui::DguiVec2 searchIconMin{min.x + 12.0F, min.y + (height - kIconSize) * 0.5F};
    auto searchIcon =
        DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerSearch, searchIconMin,
                 dgui::DguiVec2{searchIconMin.x + kIconSize, searchIconMin.y + kIconSize},
                 context.colors.muted);
    if (searchIcon.IsErr()) {
        return searchIcon;
    }

    auto cursor =
        dgui::SetCursorScreenPosition(*context.dgui, dgui::DguiVec2{min.x + 42.0F, min.y});
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = dgui::SetNextItemWidth(*context.dgui, max.x - min.x - 50.0F);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    const dgui::DguiVec2 inputPadding{0.0F,
                                      std::max(0.0F, (height - context.fonts.ui.sizePx) * 0.5F)};
    auto inputStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui, dgui::DguiStyleScopeDesc{
                           .preset = dgui::DguiStylePreset::TransparentInput,
                           .padding = inputPadding,
                           .firstColor = context.colors.transparentOverlay,
                       });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(std::move(inputStyleResult).TakeError());
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = dgui::TextInput(*context.dgui, dgui::DguiTextInputDesc{
                                                    .id = dgui::DguiId{.value = stableId},
                                                    .placeholder = hint,
                                                    .buffer = buffer,
                                                    .bufferSize = bufferSize,
                                                    .width = max.x - min.x - 50.0F,
                                                });
    if (input.IsErr()) {
        return Result<void>::Err(std::move(input).TakeError());
    }
    return Result<void>::Ok();
}

auto DrawProjectManagerSelect(const ProjectManagerCanvasContext& context, const char* stableId,
                              std::span<const char* const> items, int& selectedIndex,
                              dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void> {
    if (items.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface select requires options",
                                 duct::ErrorSubsystem::Editor);
    }
    selectedIndex = std::clamp(selectedIndex, 0, static_cast<int>(items.size()) - 1);

    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = stableId},
        .rect = dgui::DguiRect{.min = min, .max = max},
    });
    if (hit.IsErr()) {
        return Result<void>::Err(std::move(hit).TakeError());
    }
    const std::string popupId = std::string(stableId) + ".popup";
    const bool hovered = hit.Unwrap().hovered;
    auto popupOpen = dgui::IsPopupOpen(*context.dgui, popupId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(std::move(popupOpen).TakeError());
    }
    const bool active = hit.Unwrap().active || popupOpen.Unwrap();
    if (hit.Unwrap().pressed) {
        auto opened = dgui::OpenPopup(*context.dgui, popupId);
        if (opened.IsErr()) {
            return opened;
        }
    }

    DrawControlFrame(context, min, max, hovered, active);
    const char* selected = items[static_cast<std::size_t>(selectedIndex)];
    const dgui::DguiVec2 selectedSize = TextSize(context.fonts.ui, selected);
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{min.x + 14.0F, min.y + (max.y - min.y - selectedSize.y) * 0.5F - 1.0F},
             context.colors.text, selected);
    constexpr float kChevronSize = 20.0F;
    const dgui::DguiVec2 chevronMin{max.x - 30.0F, min.y + (max.y - min.y - kChevronSize) * 0.5F};
    auto chevron =
        DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerSortChevron, chevronMin,
                 dgui::DguiVec2{chevronMin.x + kChevronSize, chevronMin.y + kChevronSize},
                 context.colors.secondary);

    auto popupPlacement =
        dgui::SetNextWindowPosition(*context.dgui, dgui::DguiVec2{min.x, max.y + 4.0F});
    if (popupPlacement.IsErr()) {
        return popupPlacement;
    }
    auto popupSize = dgui::SetNextWindowSize(*context.dgui, dgui::DguiVec2{max.x - min.x, 0.0F});
    if (popupSize.IsErr()) {
        return popupSize;
    }
    auto popupStyleResult =
        dgui::DguiStyleScope::Begin(*context.dgui, dgui::DguiStyleScopeDesc{
                                                       .preset = dgui::DguiStylePreset::Popup,
                                                       .padding = dgui::DguiVec2{6.0F, 6.0F},
                                                       .firstColor = context.colors.popup,
                                                       .secondColor = context.colors.popupBorder,
                                                   });
    if (popupStyleResult.IsErr()) {
        return Result<void>::Err(std::move(popupStyleResult).TakeError());
    }
    auto popupStyle = std::move(popupStyleResult).Unwrap();
    auto popupScopeResult =
        dgui::DguiPopupScope::Begin(*context.dgui, dgui::DguiPopupDesc{.stableId = popupId});
    if (popupScopeResult.IsErr()) {
        return Result<void>::Err(std::move(popupScopeResult).TakeError());
    }
    auto popupScope = std::move(popupScopeResult).Unwrap();
    if (popupScope.IsVisible()) {
        for (int index = 0; index < static_cast<int>(items.size()); ++index) {
            auto option = dgui::SelectOption(
                *context.dgui,
                dgui::DguiSelectOptionDesc{
                    .id = dgui::DguiId{.value = popupId + "." + std::to_string(index)},
                    .label = items[static_cast<std::size_t>(index)],
                    .selected = selectedIndex == index,
                });
            if (option.IsErr()) {
                return Result<void>::Err(std::move(option).TakeError());
            }
            if (option.Unwrap().interaction.pressed) {
                selectedIndex = index;
            }
        }
    }

    if (chevron.IsErr()) {
        return chevron;
    }
    return Result<void>::Ok();
}

auto DrawProjectManagerPathField(const ProjectManagerCanvasContext& context, const char* stableId,
                                 std::string& value, dgui::DguiVec2 min, dgui::DguiVec2 max)
    -> Result<ProjectManagerPathFieldResult> {
    constexpr float kBrowseWidth = 44.0F;
    constexpr float kControlGap = 8.0F;
    const dgui::DguiVec2 fieldMax{max.x - kBrowseWidth - kControlGap, max.y};

    context.canvas.AddRectFilled(min, fieldMax, context.colors.control, 4.0F).Unwrap();
    auto cursor = dgui::SetCursorScreenPosition(*context.dgui, min);
    if (cursor.IsErr()) {
        return Result<ProjectManagerPathFieldResult>::Err(std::move(cursor).TakeError());
    }
    auto itemWidth = dgui::SetNextItemWidth(*context.dgui, fieldMax.x - min.x);
    if (itemWidth.IsErr()) {
        return Result<ProjectManagerPathFieldResult>::Err(std::move(itemWidth).TakeError());
    }
    auto inputStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui,
        dgui::DguiStyleScopeDesc{
            .preset = dgui::DguiStylePreset::TransparentInput,
            .padding =
                dgui::DguiVec2{
                    12.0F, std::max(0.0F, (fieldMax.y - min.y - context.fonts.ui.sizePx) * 0.5F)},
            .firstColor = context.colors.transparentOverlay,
        });
    if (inputStyleResult.IsErr()) {
        return Result<ProjectManagerPathFieldResult>::Err(std::move(inputStyleResult).TakeError());
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    const std::string fieldId = std::string(stableId) + ".location";
    auto input = dgui::TextInput(*context.dgui, dgui::DguiDynamicTextInputDesc{
                                                    .id = dgui::DguiId{.value = fieldId},
                                                    .value = &value,
                                                    .width = fieldMax.x - min.x,
                                                });
    if (input.IsErr()) {
        return Result<ProjectManagerPathFieldResult>::Err(std::move(input).TakeError());
    }
    const bool fieldHovered = input.Unwrap().hovered;
    const bool fieldActive = input.Unwrap().active;
    auto inputStyleEnd = inputStyle.End();
    if (inputStyleEnd.IsErr()) {
        return Result<ProjectManagerPathFieldResult>::Err(std::move(inputStyleEnd).TakeError());
    }
    context.canvas
        .AddRect(min, fieldMax,
                 fieldActive ? context.colors.accent
                             : (fieldHovered ? context.colors.borderStrong : context.colors.border),
                 4.0F, fieldActive ? 1.5F : 1.0F)
        .Unwrap();

    const dgui::DguiVec2 browseMin{max.x - kBrowseWidth, min.y};
    const std::string browseId = std::string(stableId) + ".browse";
    auto browse = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = browseId},
        .rect = dgui::DguiRect{.min = browseMin, .max = max},
    });
    if (browse.IsErr()) {
        return Result<ProjectManagerPathFieldResult>::Err(std::move(browse).TakeError());
    }
    const bool browseHovered = browse.Unwrap().hovered;
    const bool browseActive = browse.Unwrap().active;
    DrawControlFrame(context, browseMin, max, browseHovered, browseActive);
    constexpr float kIconSize = 20.0F;
    const dgui::DguiVec2 iconMin{browseMin.x + (kBrowseWidth - kIconSize) * 0.5F,
                                 browseMin.y + (max.y - min.y - kIconSize) * 0.5F};
    auto icon = DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerOpenFolder, iconMin,
                         dgui::DguiVec2{iconMin.x + kIconSize, iconMin.y + kIconSize},
                         browseHovered ? context.colors.text : context.colors.secondary);
    if (icon.IsErr()) {
        return Result<ProjectManagerPathFieldResult>::Err(std::move(icon).TakeError());
    }
    return Result<ProjectManagerPathFieldResult>::Ok(
        ProjectManagerPathFieldResult{.browseClicked = browse.Unwrap().pressed});
}

auto DrawProjectManagerTextField(const ProjectManagerCanvasContext& context, const char* stableId,
                                 char* buffer, std::size_t bufferSize, dgui::DguiVec2 min,
                                 dgui::DguiVec2 max) -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.control, 4.0F).Unwrap();
    auto cursor = dgui::SetCursorScreenPosition(*context.dgui, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = dgui::SetNextItemWidth(*context.dgui, max.x - min.x);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    auto inputStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui,
        dgui::DguiStyleScopeDesc{
            .preset = dgui::DguiStylePreset::TransparentInput,
            .padding =
                dgui::DguiVec2{12.0F,
                               std::max(0.0F, (max.y - min.y - context.fonts.ui.sizePx) * 0.5F)},
            .firstColor = context.colors.transparentOverlay,
        });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(std::move(inputStyleResult).TakeError());
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = dgui::TextInput(*context.dgui, dgui::DguiTextInputDesc{
                                                    .id = dgui::DguiId{.value = stableId},
                                                    .buffer = buffer,
                                                    .bufferSize = bufferSize,
                                                    .width = max.x - min.x,
                                                });
    if (input.IsErr()) {
        return Result<void>::Err(std::move(input).TakeError());
    }
    const bool hovered = input.Unwrap().hovered;
    const bool active = input.Unwrap().active;
    auto inputStyleEnd = inputStyle.End();
    if (inputStyleEnd.IsErr()) {
        return Result<void>::Err(std::move(inputStyleEnd).TakeError());
    }
    context.canvas
        .AddRect(min, max,
                 active ? context.colors.accent
                        : (hovered ? context.colors.borderStrong : context.colors.border),
                 4.0F, active ? 1.5F : 1.0F)
        .Unwrap();
    return Result<void>::Ok();
}

auto DrawProjectManagerMultilineField(const ProjectManagerCanvasContext& context,
                                      const char* stableId, char* buffer, std::size_t bufferSize,
                                      dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.control, 4.0F).Unwrap();
    auto cursor = dgui::SetCursorScreenPosition(*context.dgui, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto inputStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui, dgui::DguiStyleScopeDesc{
                           .preset = dgui::DguiStylePreset::TransparentInput,
                           .padding = dgui::DguiVec2{12.0F, 10.0F},
                           .firstColor = context.colors.transparentOverlay,
                       });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(std::move(inputStyleResult).TakeError());
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = dgui::TextInput(*context.dgui,
                                 dgui::DguiTextInputDesc{
                                     .id = dgui::DguiId{.value = stableId},
                                     .buffer = buffer,
                                     .bufferSize = bufferSize,
                                     .multilineSize = dgui::DguiVec2{max.x - min.x, max.y - min.y},
                                     .multiline = true,
                                 });
    if (input.IsErr()) {
        return Result<void>::Err(std::move(input).TakeError());
    }
    const bool hovered = input.Unwrap().hovered;
    const bool active = input.Unwrap().active;
    auto inputStyleEnd = inputStyle.End();
    if (inputStyleEnd.IsErr()) {
        return Result<void>::Err(std::move(inputStyleEnd).TakeError());
    }
    context.canvas
        .AddRect(min, max,
                 active ? context.colors.accent
                        : (hovered ? context.colors.borderStrong : context.colors.border),
                 4.0F, active ? 1.5F : 1.0F)
        .Unwrap();
    return Result<void>::Ok();
}

auto DrawProjectManagerCheckboxRow(const ProjectManagerCanvasContext& context, const char* stableId,
                                   std::string_view label, bool& value, bool required,
                                   dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = stableId},
        .rect = dgui::DguiRect{.min = min, .max = max},
        .disabled = required,
    });
    if (hit.IsErr()) {
        return Result<void>::Err(std::move(hit).TakeError());
    }
    if (hit.Unwrap().pressed) {
        value = !value;
    }
    const bool hovered = hit.Unwrap().hovered;
    if (hovered) {
        context.canvas.AddRectFilled(min, max, context.colors.popup, 3.0F).Unwrap();
    }
    context.canvas
        .AddLine(dgui::DguiVec2{min.x, max.y - 1.0F}, dgui::DguiVec2{max.x, max.y - 1.0F},
                 context.colors.divider)
        .Unwrap();

    constexpr float kBoxSize = 18.0F;
    const dgui::DguiVec2 boxMin{min.x, min.y + (max.y - min.y - kBoxSize) * 0.5F};
    const dgui::DguiVec2 boxMax{boxMin.x + kBoxSize, boxMin.y + kBoxSize};
    context.canvas
        .AddRectFilled(boxMin, boxMax,
                       value ? context.colors.checkboxOnFill : context.colors.control, 3.0F)
        .Unwrap();
    context.canvas
        .AddRect(boxMin, boxMax, value ? context.colors.accent : context.colors.borderStrong, 3.0F)
        .Unwrap();
    if (value) {
        context.canvas
            .AddLine(dgui::DguiVec2{boxMin.x + 4.0F, boxMin.y + 9.0F},
                     dgui::DguiVec2{boxMin.x + 7.5F, boxMin.y + 12.5F}, context.colors.textOnAccent,
                     2.0F)
            .Unwrap();
        context.canvas
            .AddLine(dgui::DguiVec2{boxMin.x + 7.5F, boxMin.y + 12.5F},
                     dgui::DguiVec2{boxMin.x + 14.0F, boxMin.y + 5.5F}, context.colors.textOnAccent,
                     2.0F)
            .Unwrap();
    }
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.small, label);
    DrawText(context.canvas, context.fonts.small,
             dgui::DguiVec2{boxMax.x + 10.0F, min.y + (max.y - min.y - labelSize.y) * 0.5F - 1.0F},
             required ? context.colors.secondary : context.colors.text, label);
    if (required) {
        constexpr std::string_view kRequired = "Required";
        const dgui::DguiVec2 requiredSize = TextSize(context.fonts.small, kRequired);
        DrawText(context.canvas, context.fonts.small,
                 dgui::DguiVec2{max.x - requiredSize.x,
                                min.y + (max.y - min.y - requiredSize.y) * 0.5F - 1.0F},
                 context.colors.muted, kRequired);
    }
    return Result<void>::Ok();
}

auto DrawProjectManagerToggle(const ProjectManagerCanvasContext& context, const char* stableId,
                              bool& value, dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void> {
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = stableId},
        .rect = dgui::DguiRect{.min = min, .max = max},
    });
    if (hit.IsErr()) {
        return Result<void>::Err(std::move(hit).TakeError());
    }
    if (hit.Unwrap().pressed) {
        value = !value;
    }
    const bool hovered = hit.Unwrap().hovered;
    const bool active = hit.Unwrap().active;
    DrawControlFrame(context, min, max, hovered, active);

    const char* stateLabel = value ? "On" : "Off";
    const dgui::DguiVec2 stateSize = TextSize(context.fonts.ui, stateLabel);
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{min.x + 14.0F, min.y + (max.y - min.y - stateSize.y) * 0.5F - 1.0F},
             value ? context.colors.text : context.colors.secondary, stateLabel);

    constexpr float kTrackWidth = 46.0F;
    constexpr float kTrackHeight = 24.0F;
    const dgui::DguiVec2 trackMin{max.x - 14.0F - kTrackWidth,
                                  min.y + (max.y - min.y - kTrackHeight) * 0.5F};
    const dgui::DguiVec2 trackMax{trackMin.x + kTrackWidth, trackMin.y + kTrackHeight};
    context.canvas
        .AddRectFilled(trackMin, trackMax,
                       value ? context.colors.toggleOnFill : context.colors.toggleOffFill,
                       kTrackHeight * 0.5F)
        .Unwrap();
    context.canvas
        .AddRect(trackMin, trackMax, value ? context.colors.accent : context.colors.borderStrong,
                 kTrackHeight * 0.5F)
        .Unwrap();
    constexpr float kKnobRadius = 8.0F;
    const float knobX = value ? trackMax.x - 12.0F : trackMin.x + 12.0F;
    context.canvas
        .AddCircleFilled(dgui::DguiVec2{knobX, (trackMin.y + trackMax.y) * 0.5F}, kKnobRadius,
                         value ? context.colors.accent : context.colors.secondary)
        .Unwrap();
    return Result<void>::Ok();
}

void DrawProjectManagerSectionHeader(const ProjectManagerCanvasContext& context,
                                     std::string_view label, dgui::DguiVec2 min,
                                     float width) noexcept {
    constexpr float kAccentWidth = 3.0F;
    constexpr float kAccentHeight = 18.0F;
    context.canvas
        .AddRectFilled(dgui::DguiVec2{min.x, min.y + 6.0F},
                       dgui::DguiVec2{min.x + kAccentWidth, min.y + 6.0F + kAccentHeight},
                       context.colors.accent, 1.0F)
        .Unwrap();
    DrawText(context.canvas, context.fonts.ui, dgui::DguiVec2{min.x + 12.0F, min.y + 5.0F},
             context.colors.text, label);
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, label);
    context.canvas
        .AddLine(dgui::DguiVec2{min.x + 24.0F + labelSize.x, min.y + 15.0F},
                 dgui::DguiVec2{min.x + width, min.y + 15.0F}, context.colors.border)
        .Unwrap();
}

void DrawProjectManagerRowLabel(const ProjectManagerCanvasContext& context, std::string_view label,
                                dgui::DguiVec2 min, dgui::DguiVec2 max,
                                float controlLeft) noexcept {
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, label);
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{min.x, min.y + (max.y - min.y - labelSize.y) * 0.5F - 1.0F},
             context.colors.secondary, label);
    context.canvas
        .AddLine(dgui::DguiVec2{min.x, max.y - 1.0F},
                 dgui::DguiVec2{controlLeft - 16.0F, max.y - 1.0F}, context.colors.divider)
        .Unwrap();
}

} // namespace duct::editor
