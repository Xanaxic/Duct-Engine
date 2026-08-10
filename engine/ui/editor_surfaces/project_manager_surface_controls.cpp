#include "engine/ui/editor_surfaces/project_manager_surface_controls.h"

#include "engine/ui/editor_surfaces/project_manager_surface_controls_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_select.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace duct::editor::detail::controls {

[[nodiscard]] auto TextSize(const ui_theme::UiFontBinding& font, std::string_view text) noexcept
    -> dgui::DguiVec2 {
    auto measured = dgui::MeasureText(font, text);
    return measured.IsOk() ? measured.Unwrap() : dgui::DguiVec2{};
}

void DrawText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
              const dgui::DguiVec2& pos, dgui::DguiColor color, std::string_view text) noexcept {
    canvas.AddText(font, pos, color, text).Unwrap();
}

void DrawClippedText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                     const dgui::DguiVec2& pos, dgui::DguiColor color, std::string_view text,
                     const dgui::DguiVec2& clipMin, const dgui::DguiVec2& clipMax) noexcept {
    canvas.AddTextClipped(font, pos, color, text, clipMin, clipMax).Unwrap();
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
    return context.canvas.AddIcon(role, min, max, tint);
}

void DrawControlFrame(const ProjectManagerCanvasContext& context, const dgui::DguiVec2& min,
                      const dgui::DguiVec2& max, bool hovered, bool active) {
    const dgui::DguiColor fill =
        active ? context.colors.surfaceActive
               : (hovered ? context.colors.controlHover : context.colors.control);
    const dgui::DguiColor border =
        active ? context.colors.accent
               : (hovered ? context.colors.borderStrong : context.colors.border);
    context.canvas.AddRectFilled(min, max, fill, Scaled(context, 4.0F)).Unwrap();
    context.canvas
        .AddRect(min, max, border, Scaled(context, 4.0F),
                 active ? Scaled(context, 1.5F) : Scaled(context, 1.0F))
        .Unwrap();
}

} // namespace duct::editor::detail::controls

namespace duct::editor {

using namespace detail::controls;

auto ProjectManagerBadgeWidth(const ProjectManagerCanvasContext& context,
                              std::string_view label) noexcept -> float {
    return TextSize(context.fonts.small, label).x + Scaled(context, 20.0F);
}

void DrawProjectManagerPanelFrame(const ProjectManagerCanvasContext& context, dgui::DguiVec2 min,
                                  dgui::DguiVec2 max, bool border) noexcept {
    context.canvas.AddRectFilled(min, max, context.colors.panel, Scaled(context, 5.0F)).Unwrap();
    if (border) {
        context.canvas.AddRect(min, max, context.colors.border, Scaled(context, 5.0F)).Unwrap();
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
    const float height = Scaled(context, 28.0F);
    const dgui::DguiVec2 max{min.x + width, min.y + height};
    context.canvas.AddRectFilled(min, max, colors[0], Scaled(context, 4.0F)).Unwrap();
    context.canvas.AddRect(min, max, colors[1], Scaled(context, 4.0F)).Unwrap();
    const dgui::DguiVec2 size = TextSize(context.fonts.small, label);
    DrawText(context.canvas, context.fonts.small,
             dgui::DguiVec2{min.x + (width - size.x) * 0.5F,
                            min.y + (height - size.y) * 0.5F - Scaled(context, 1.0F)},
             colors[2], label);
}

auto DrawProjectManagerActionButton(const ProjectManagerCanvasContext& context,
                                    const ProjectManagerActionButtonDesc& desc) -> Result<bool> {
    if (!editor_widgets::IsValid(desc.semantics)) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "ProjectManager action semantics are invalid",
                                 ErrorSubsystem::Editor);
    }
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = {.value = desc.stableId},
        .rect = {.min = desc.min, .max = desc.max},
        .disabled = !desc.enabled,
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(std::move(hit).TakeError());
    }
    const bool hovered = hit.Unwrap().hovered;
    const bool active = hit.Unwrap().active;

    dgui::DguiColor fill = hovered ? context.colors.controlHover : context.colors.control;
    dgui::DguiColor border = hovered ? context.colors.borderStrong : context.colors.border;
    dgui::DguiColor foreground = desc.enabled ? context.colors.text : context.colors.muted;
    if (desc.enabled &&
        desc.semantics.effect == editor_widgets::DuctActionEffect::DestructiveCommit) {
        fill = hovered ? context.colors.dangerHover : context.colors.danger;
        border = fill;
        foreground = context.colors.textOnAccent;
    } else if (desc.enabled &&
               desc.semantics.effect == editor_widgets::DuctActionEffect::DestructiveEntry) {
        foreground = context.colors.error;
        border = hovered ? context.colors.error : context.colors.border;
    } else if (desc.enabled && desc.semantics.role == editor_widgets::DuctActionRole::Primary) {
        fill = hovered ? context.colors.accentHover : context.colors.accent;
        border = fill;
        foreground = context.colors.textOnAccent;
    }
    if (active && desc.semantics.role != editor_widgets::DuctActionRole::Primary &&
        desc.semantics.effect != editor_widgets::DuctActionEffect::DestructiveCommit) {
        fill = context.colors.popup;
    }
    context.canvas.AddRectFilled(desc.min, desc.max, fill, Scaled(context, 4.0F)).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, border, Scaled(context, 4.0F)).Unwrap();

    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, desc.label);
    float iconX = 0.0F;
    float textX = 0.0F;
    if (!desc.drawIcon) {
        textX = desc.min.x + (desc.max.x - desc.min.x - labelSize.x) * 0.5F;
    } else {
        auto content =
            desc.contentLayout == ProjectManagerButtonContentLayout::ActionColumns
                ? ResolveProjectManagerAdaptiveActionContentLayout(
                      desc.max.x - desc.min.x, Scaled(context, kProjectManagerButtonIconSize),
                      Scaled(context, kProjectManagerButtonIconTextGap), labelSize.x,
                      Scaled(context, kProjectManagerButtonHorizontalInset))
                : ResolveProjectManagerCenteredContentLayout(
                      desc.max.x - desc.min.x, Scaled(context, kProjectManagerButtonIconSize),
                      Scaled(context, kProjectManagerButtonIconTextGap), labelSize.x);
        if (content.IsErr()) {
            return Result<bool>::Err(std::move(content).TakeError());
        }
        iconX = desc.min.x + content.Unwrap().iconX;
        textX = desc.min.x + content.Unwrap().textX;
    }

    auto vertical = ResolveProjectManagerButtonVerticalLayout(
        desc.max.y - desc.min.y, Scaled(context, kProjectManagerButtonIconSize), labelSize.y);
    if (vertical.IsErr()) {
        return Result<bool>::Err(std::move(vertical).TakeError());
    }
    if (desc.drawIcon) {
        const dgui::DguiVec2 iconMin{iconX, desc.min.y + vertical.Unwrap().iconY};
        const dgui::DguiColor iconForeground = desc.iconTone == ProjectManagerButtonIconTone::Accent
                                                   ? context.colors.accent
                                                   : foreground;
        auto icon = DrawIcon(context, desc.iconRole, iconMin,
                             {.x = iconMin.x + Scaled(context, kProjectManagerButtonIconSize),
                              .y = iconMin.y + Scaled(context, kProjectManagerButtonIconSize)},
                             iconForeground);
        if (icon.IsErr()) {
            return Result<bool>::Err(std::move(icon).TakeError());
        }
    }
    DrawClippedText(
        context.canvas, context.fonts.ui, {.x = textX, .y = desc.min.y + vertical.Unwrap().textY},
        foreground, desc.label,
        {.x = desc.min.x + Scaled(context, kProjectManagerButtonHorizontalInset), .y = desc.min.y},
        {.x = desc.max.x - Scaled(context, kProjectManagerButtonHorizontalInset), .y = desc.max.y});
    return Result<bool>::Ok(hit.Unwrap().pressed);
}

auto DrawProjectManagerTextAction(const ProjectManagerCanvasContext& context,
                                  const ProjectManagerTextActionDesc& desc) -> Result<bool> {
    if (!editor_widgets::IsValid(desc.semantics)) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "ProjectManager text action semantics are invalid",
                                 ErrorSubsystem::Editor);
    }
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = {.value = desc.stableId},
        .rect = {.min = desc.min, .max = desc.max},
        .disabled = !desc.enabled,
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(std::move(hit).TakeError());
    }
    const bool hovered = hit.Unwrap().hovered;
    const bool active = hit.Unwrap().active;
    dgui::DguiColor fill = hovered ? context.colors.controlHover : context.colors.control;
    dgui::DguiColor border = hovered ? context.colors.borderStrong : context.colors.border;
    dgui::DguiColor foreground = desc.enabled ? context.colors.text : context.colors.muted;
    if (desc.enabled &&
        desc.semantics.effect == editor_widgets::DuctActionEffect::DestructiveCommit) {
        fill = hovered ? context.colors.dangerHover : context.colors.danger;
        border = fill;
        foreground = context.colors.textOnAccent;
    } else if (desc.enabled &&
               desc.semantics.effect == editor_widgets::DuctActionEffect::DestructiveEntry) {
        foreground = context.colors.error;
        border = hovered ? context.colors.error : context.colors.border;
    } else if (desc.enabled && desc.semantics.role == editor_widgets::DuctActionRole::Primary) {
        fill = hovered ? context.colors.accentHover : context.colors.accent;
        border = fill;
        foreground = context.colors.textOnAccent;
    }
    if (active && desc.semantics.role == editor_widgets::DuctActionRole::Secondary &&
        desc.semantics.effect == editor_widgets::DuctActionEffect::Normal) {
        fill = context.colors.popup;
    }
    context.canvas.AddRectFilled(desc.min, desc.max, fill, Scaled(context, 4.0F)).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, border, Scaled(context, 4.0F)).Unwrap();
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, desc.label);
    DrawClippedText(
        context.canvas, context.fonts.ui,
        {.x = desc.min.x + (desc.max.x - desc.min.x - labelSize.x) * 0.5F,
         .y = desc.min.y + (desc.max.y - desc.min.y - labelSize.y) * 0.5F - Scaled(context, 1.0F)},
        foreground, desc.label, desc.min, desc.max);
    return Result<bool>::Ok(hit.Unwrap().pressed);
}

auto DrawProjectManagerFilterAction(const ProjectManagerCanvasContext& context,
                                    const ProjectManagerFilterActionDesc& desc) -> Result<bool> {
    if (desc.semantics.role != editor_widgets::DuctActionRole::Utility ||
        desc.semantics.effect != editor_widgets::DuctActionEffect::Normal) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "ProjectManager filter requires Utility + Normal semantics",
                                 ErrorSubsystem::Editor);
    }
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = {.value = desc.stableId},
        .rect = {.min = desc.min, .max = desc.max},
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(std::move(hit).TakeError());
    }
    const dgui::DguiColor fill = desc.selected ? context.colors.surfaceSelected
                                               : (hit.Unwrap().hovered ? context.colors.controlHover
                                                                       : context.colors.control);
    const dgui::DguiColor border = desc.selected ? context.colors.accent : context.colors.border;
    context.canvas.AddRectFilled(desc.min, desc.max, fill, Scaled(context, 4.0F)).Unwrap();
    context.canvas.AddRect(desc.min, desc.max, border, Scaled(context, 4.0F)).Unwrap();
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, desc.label);
    DrawText(
        context.canvas, context.fonts.ui,
        {.x = desc.min.x + (desc.max.x - desc.min.x - labelSize.x) * 0.5F,
         .y = desc.min.y + (desc.max.y - desc.min.y - labelSize.y) * 0.5F - Scaled(context, 1.0F)},
        desc.selected ? context.colors.accent : context.colors.secondary, desc.label);
    return Result<bool>::Ok(hit.Unwrap().pressed);
}

auto DrawProjectManagerSearchField(const ProjectManagerCanvasContext& context, const char* stableId,
                                   const char* hint, char* buffer, std::size_t bufferSize,
                                   dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.search, Scaled(context, 4.0F)).Unwrap();
    context.canvas.AddRect(min, max, context.colors.border, Scaled(context, 4.0F)).Unwrap();
    const float height = max.y - min.y;
    const float iconSize = Scaled(context, 24.0F);
    const dgui::DguiVec2 searchIconMin{min.x + Scaled(context, 12.0F),
                                       min.y + (height - iconSize) * 0.5F};
    auto searchIcon =
        DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerSearch, searchIconMin,
                 dgui::DguiVec2{searchIconMin.x + iconSize, searchIconMin.y + iconSize},
                 context.colors.muted);
    if (searchIcon.IsErr()) {
        return searchIcon;
    }

    auto cursor = dgui::SetCursorScreenPosition(
        *context.dgui, dgui::DguiVec2{min.x + Scaled(context, 42.0F), min.y});
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = dgui::SetNextItemWidth(*context.dgui, max.x - min.x - Scaled(context, 50.0F));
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
                                                    .width = max.x - min.x - Scaled(context, 50.0F),
                                                });
    if (input.IsErr()) {
        return Result<void>::Err(std::move(input).TakeError());
    }
    return Result<void>::Ok();
}

auto DrawProjectManagerSelect(const ProjectManagerCanvasContext& context, const char* stableId,
                              std::span<const char* const> items, int& selectedIndex,
                              dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void> {
    if (stableId == nullptr || *stableId == '\0' || items.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface select requires an id and options",
                                 duct::ErrorSubsystem::Editor);
    }
    if (selectedIndex < 0 || selectedIndex >= static_cast<int>(items.size())) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface select value is outside its option set",
                                 duct::ErrorSubsystem::Editor);
    }

    std::vector<std::string> optionIds;
    optionIds.reserve(items.size());
    for (std::size_t index = 0; index < items.size(); ++index) {
        optionIds.push_back(std::string(stableId) + ".option." + std::to_string(index));
    }
    std::vector<editor_widgets::DuctSelectOptionDesc> options;
    options.reserve(items.size());
    for (std::size_t index = 0; index < items.size(); ++index) {
        options.push_back({.id = {.value = optionIds[index]}, .label = items[index]});
    }
    auto selection = editor_widgets::DuctSelect(
        *context.dgui, context.canvas,
        {.id = {.value = stableId},
         .rect = {.min = min, .max = max},
         .options = options,
         .selectedOption = options[static_cast<std::size_t>(selectedIndex)].id,
         .fontRole = ui_theme::UiFontRole::Ui});
    if (selection.IsErr()) {
        return Result<void>::Err(std::move(selection).TakeError());
    }
    if (selection.Unwrap().committedOption.has_value()) {
        const auto selected = std::ranges::find(options, selection.Unwrap().committedOption->value,
                                                [](const auto& option) { return option.id.value; });
        if (selected == options.end()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "ProjectManager surface select committed an unknown option identity",
                duct::ErrorSubsystem::Editor);
        }
        selectedIndex = static_cast<int>(std::distance(options.begin(), selected));
    }
    return Result<void>::Ok();
}

auto DrawProjectManagerPathField(const ProjectManagerCanvasContext& context, const char* stableId,
                                 std::string& value, dgui::DguiVec2 min, dgui::DguiVec2 max)
    -> Result<ProjectManagerPathFieldResult> {
    const float browseWidth = Scaled(context, 44.0F);
    const float controlGap = Scaled(context, 8.0F);
    const dgui::DguiVec2 fieldMax{max.x - browseWidth - controlGap, max.y};

    context.canvas.AddRectFilled(min, fieldMax, context.colors.control, Scaled(context, 4.0F))
        .Unwrap();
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
                    Scaled(context, 12.0F),
                    std::max(0.0F, (fieldMax.y - min.y - context.fonts.ui.sizePx) * 0.5F)},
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
                 Scaled(context, 4.0F), fieldActive ? Scaled(context, 1.5F) : Scaled(context, 1.0F))
        .Unwrap();

    const dgui::DguiVec2 browseMin{max.x - browseWidth, min.y};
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
    const float iconSize = Scaled(context, 20.0F);
    const dgui::DguiVec2 iconMin{browseMin.x + (browseWidth - iconSize) * 0.5F,
                                 browseMin.y + (max.y - min.y - iconSize) * 0.5F};
    auto icon = DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerOpenFolder, iconMin,
                         dgui::DguiVec2{iconMin.x + iconSize, iconMin.y + iconSize},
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
    context.canvas.AddRectFilled(min, max, context.colors.control, Scaled(context, 4.0F)).Unwrap();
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
                dgui::DguiVec2{Scaled(context, 12.0F),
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
                 Scaled(context, 4.0F), active ? Scaled(context, 1.5F) : Scaled(context, 1.0F))
        .Unwrap();
    return Result<void>::Ok();
}

auto DrawProjectManagerMultilineField(const ProjectManagerCanvasContext& context,
                                      const char* stableId, char* buffer, std::size_t bufferSize,
                                      dgui::DguiVec2 min, dgui::DguiVec2 max) -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.control, Scaled(context, 4.0F)).Unwrap();
    auto cursor = dgui::SetCursorScreenPosition(*context.dgui, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto inputStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui,
        dgui::DguiStyleScopeDesc{
            .preset = dgui::DguiStylePreset::TransparentInput,
            .padding = dgui::DguiVec2{Scaled(context, 12.0F), Scaled(context, 10.0F)},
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
                 Scaled(context, 4.0F), active ? Scaled(context, 1.5F) : Scaled(context, 1.0F))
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
        context.canvas.AddRectFilled(min, max, context.colors.popup, Scaled(context, 3.0F))
            .Unwrap();
    }
    context.canvas
        .AddLine(dgui::DguiVec2{min.x, max.y - Scaled(context, 1.0F)},
                 dgui::DguiVec2{max.x, max.y - Scaled(context, 1.0F)}, context.colors.divider,
                 Scaled(context, 1.0F))
        .Unwrap();

    const float boxSize = Scaled(context, 18.0F);
    const dgui::DguiVec2 boxMin{min.x, min.y + (max.y - min.y - boxSize) * 0.5F};
    const dgui::DguiVec2 boxMax{boxMin.x + boxSize, boxMin.y + boxSize};
    context.canvas
        .AddRectFilled(boxMin, boxMax,
                       value ? context.colors.checkboxOnFill : context.colors.control,
                       Scaled(context, 3.0F))
        .Unwrap();
    context.canvas
        .AddRect(boxMin, boxMax, value ? context.colors.accent : context.colors.borderStrong,
                 Scaled(context, 3.0F))
        .Unwrap();
    if (value) {
        context.canvas
            .AddLine(
                dgui::DguiVec2{boxMin.x + Scaled(context, 4.0F), boxMin.y + Scaled(context, 9.0F)},
                dgui::DguiVec2{boxMin.x + Scaled(context, 7.5F), boxMin.y + Scaled(context, 12.5F)},
                context.colors.textOnAccent, Scaled(context, 2.0F))
            .Unwrap();
        context.canvas
            .AddLine(
                dgui::DguiVec2{boxMin.x + Scaled(context, 7.5F), boxMin.y + Scaled(context, 12.5F)},
                dgui::DguiVec2{boxMin.x + Scaled(context, 14.0F), boxMin.y + Scaled(context, 5.5F)},
                context.colors.textOnAccent, Scaled(context, 2.0F))
            .Unwrap();
    }
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.small, label);
    DrawText(context.canvas, context.fonts.small,
             dgui::DguiVec2{boxMax.x + Scaled(context, 10.0F),
                            min.y + (max.y - min.y - labelSize.y) * 0.5F - Scaled(context, 1.0F)},
             required ? context.colors.secondary : context.colors.text, label);
    if (required) {
        constexpr std::string_view kRequired = "Required";
        const dgui::DguiVec2 requiredSize = TextSize(context.fonts.small, kRequired);
        DrawText(
            context.canvas, context.fonts.small,
            dgui::DguiVec2{max.x - requiredSize.x,
                           min.y + (max.y - min.y - requiredSize.y) * 0.5F - Scaled(context, 1.0F)},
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
             dgui::DguiVec2{min.x + Scaled(context, 14.0F),
                            min.y + (max.y - min.y - stateSize.y) * 0.5F - Scaled(context, 1.0F)},
             value ? context.colors.text : context.colors.secondary, stateLabel);

    const float trackWidth = Scaled(context, 46.0F);
    const float trackHeight = Scaled(context, 24.0F);
    const dgui::DguiVec2 trackMin{max.x - Scaled(context, 14.0F) - trackWidth,
                                  min.y + (max.y - min.y - trackHeight) * 0.5F};
    const dgui::DguiVec2 trackMax{trackMin.x + trackWidth, trackMin.y + trackHeight};
    context.canvas
        .AddRectFilled(trackMin, trackMax,
                       value ? context.colors.toggleOnFill : context.colors.toggleOffFill,
                       trackHeight * 0.5F)
        .Unwrap();
    context.canvas
        .AddRect(trackMin, trackMax, value ? context.colors.accent : context.colors.borderStrong,
                 trackHeight * 0.5F)
        .Unwrap();
    const float knobRadius = Scaled(context, 8.0F);
    const float knobX =
        value ? trackMax.x - Scaled(context, 12.0F) : trackMin.x + Scaled(context, 12.0F);
    context.canvas
        .AddCircleFilled(dgui::DguiVec2{knobX, (trackMin.y + trackMax.y) * 0.5F}, knobRadius,
                         value ? context.colors.accent : context.colors.secondary)
        .Unwrap();
    return Result<void>::Ok();
}

void DrawProjectManagerSectionHeader(const ProjectManagerCanvasContext& context,
                                     std::string_view label, dgui::DguiVec2 min,
                                     float width) noexcept {
    const float accentWidth = Scaled(context, 3.0F);
    const float accentHeight = Scaled(context, 18.0F);
    context.canvas
        .AddRectFilled(
            dgui::DguiVec2{min.x, min.y + Scaled(context, 6.0F)},
            dgui::DguiVec2{min.x + accentWidth, min.y + Scaled(context, 6.0F) + accentHeight},
            context.colors.accent, Scaled(context, 1.0F))
        .Unwrap();
    DrawText(context.canvas, context.fonts.ui,
             dgui::DguiVec2{min.x + Scaled(context, 12.0F), min.y + Scaled(context, 5.0F)},
             context.colors.text, label);
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, label);
    context.canvas
        .AddLine(dgui::DguiVec2{min.x + Scaled(context, 24.0F) + labelSize.x,
                                min.y + Scaled(context, 15.0F)},
                 dgui::DguiVec2{min.x + width, min.y + Scaled(context, 15.0F)},
                 context.colors.border, Scaled(context, 1.0F))
        .Unwrap();
}

void DrawProjectManagerRowLabel(const ProjectManagerCanvasContext& context, std::string_view label,
                                dgui::DguiVec2 min, dgui::DguiVec2 max,
                                float controlLeft) noexcept {
    const dgui::DguiVec2 labelSize = TextSize(context.fonts.ui, label);
    DrawText(
        context.canvas, context.fonts.ui,
        dgui::DguiVec2{min.x, min.y + (max.y - min.y - labelSize.y) * 0.5F - Scaled(context, 1.0F)},
        context.colors.secondary, label);
    context.canvas
        .AddLine(
            dgui::DguiVec2{min.x, max.y - Scaled(context, 1.0F)},
            dgui::DguiVec2{controlLeft - Scaled(context, 16.0F), max.y - Scaled(context, 1.0F)},
            context.colors.divider, Scaled(context, 1.0F))
        .Unwrap();
}

} // namespace duct::editor
