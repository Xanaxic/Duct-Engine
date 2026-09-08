#include "engine/ui/editor_surfaces/project_manager_surface_controls.h"

#include "engine/ui/editor_surfaces/project_manager_surface_controls_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_checkbox.h"
#include "engine/ui/editor_widgets/duct_search_field.h"
#include "engine/ui/editor_widgets/duct_select.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor::detail::controls {

[[nodiscard]] auto TextSize(const ui_theme::UiFontBinding& font, std::string_view text) noexcept
    -> dgui::Vec2 {
    auto measured = dgui::MeasureText(font, text);
    return measured.IsOk() ? measured.Unwrap() : dgui::Vec2{};
}

void DrawText(dgui::Canvas& canvas, const ui_theme::UiFontBinding& font,
              const dgui::Vec2& pos, dgui::Color color, std::string_view text) noexcept {
    canvas.AddText(font, pos, color, text).Unwrap();
}

void DrawClippedText(dgui::Canvas& canvas, const ui_theme::UiFontBinding& font,
                     const dgui::Vec2& pos, dgui::Color color, std::string_view text,
                     const dgui::Vec2& clipMin, const dgui::Vec2& clipMax) noexcept {
    canvas.AddTextClipped(font, pos, color, text, clipMin, clipMax).Unwrap();
}

[[nodiscard]] auto BadgeColors(const ProjectManagerCanvasContext& context,
                               ProjectManagerTagTone tone) noexcept
    -> std::array<dgui::Color, 3> {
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
                            ui_theme::EditorIconRole role, const dgui::Vec2& min,
                            const dgui::Vec2& max, dgui::Color tint) -> Result<void> {
    return context.canvas.AddIcon(role, min, max, tint);
}

void DrawControlFrame(const ProjectManagerCanvasContext& context, const dgui::Vec2& min,
                      const dgui::Vec2& max, bool hovered, bool active) {
    const dgui::Color fill =
        active ? context.colors.surfaceActive
               : (hovered ? context.colors.controlHover : context.colors.control);
    const dgui::Color border =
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

void DrawProjectManagerPanelFrame(const ProjectManagerCanvasContext& context, dgui::Vec2 min,
                                  dgui::Vec2 max, bool border) noexcept {
    context.canvas.AddRectFilled(min, max, context.colors.panel, Scaled(context, 5.0F)).Unwrap();
    if (border) {
        context.canvas.AddRect(min, max, context.colors.border, Scaled(context, 5.0F)).Unwrap();
    }
}

void DrawProjectManagerCenteredMessage(const ProjectManagerCanvasContext& context,
                                       std::string_view label, dgui::Vec2 min,
                                       dgui::Vec2 max) noexcept {
    const dgui::Vec2 messageSize = TextSize(context.fonts.ui, label);
    DrawText(context.canvas, context.fonts.ui,
             dgui::Vec2{min.x + (max.x - min.x - messageSize.x) * 0.5F, min.y},
             context.colors.secondary, label);
}

void DrawProjectManagerBadge(const ProjectManagerCanvasContext& context, std::string_view label,
                             ProjectManagerTagTone tone, dgui::Vec2 min) noexcept {
    const auto colors = BadgeColors(context, tone);
    const float width = ProjectManagerBadgeWidth(context, label);
    const float height = Scaled(context, 28.0F);
    const dgui::Vec2 max{min.x + width, min.y + height};
    context.canvas.AddRectFilled(min, max, colors[0], Scaled(context, 4.0F)).Unwrap();
    context.canvas.AddRect(min, max, colors[1], Scaled(context, 4.0F)).Unwrap();
    const dgui::Vec2 size = TextSize(context.fonts.small, label);
    DrawText(context.canvas, context.fonts.small,
             dgui::Vec2{min.x + (width - size.x) * 0.5F,
                            min.y + (height - size.y) * 0.5F - Scaled(context, 1.0F)},
             colors[2], label);
}

auto DrawProjectManagerActionButton(const ProjectManagerCanvasContext& context,
                                    const ProjectManagerActionButtonDesc& desc) -> Result<bool> {
    if (context.dgui == nullptr) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "ProjectManager action requires an active DGUI context",
                                 ErrorSubsystem::Editor);
    }
    auto drawn = editor_widgets::Button(
        *context.dgui, context.canvas,
        {
            .id = {.value = desc.stableId == nullptr ? std::string_view{}
                                                     : std::string_view{desc.stableId}},
            .rect = {.min = desc.min, .max = desc.max},
            .kind = editor_widgets::ButtonKind::ProjectManagerMain,
            .semantics = desc.semantics,
            .presentation = desc.drawIcon ? editor_widgets::ButtonPresentation::IconAndText
                                          : editor_widgets::ButtonPresentation::Text,
            .contentLayout = desc.contentLayout == ProjectManagerButtonContentLayout::ActionColumns
                                 ? editor_widgets::ButtonContentLayout::ActionColumns
                                 : editor_widgets::ButtonContentLayout::Centered,
            .iconTone = desc.iconTone == ProjectManagerButtonIconTone::Accent
                            ? editor_widgets::ButtonIconTone::Accent
                            : editor_widgets::ButtonIconTone::Inherit,
            .label = desc.label,
            .iconRole = desc.iconRole,
            .disabled = !desc.enabled,
            .scale = context.uiScale,
        });
    if (drawn.IsErr()) {
        return Result<bool>::Err(std::move(drawn).TakeError());
    }
    return Result<bool>::Ok(drawn.Unwrap().clicked);
}

auto DrawProjectManagerTextAction(const ProjectManagerCanvasContext& context,
                                  const ProjectManagerTextActionDesc& desc) -> Result<bool> {
    if (context.dgui == nullptr) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "ProjectManager text action requires an active DGUI context",
                                 ErrorSubsystem::Editor);
    }
    auto drawn = editor_widgets::Button(
        *context.dgui, context.canvas,
        {
            .id = {.value = desc.stableId == nullptr ? std::string_view{}
                                                     : std::string_view{desc.stableId}},
            .rect = {.min = desc.min, .max = desc.max},
            .kind = editor_widgets::ButtonKind::ProjectManagerModalFooter,
            .semantics = desc.semantics,
            .label = desc.label,
            .disabled = !desc.enabled,
            .scale = context.uiScale,
        });
    if (drawn.IsErr()) {
        return Result<bool>::Err(std::move(drawn).TakeError());
    }
    return Result<bool>::Ok(drawn.Unwrap().clicked);
}

auto DrawProjectManagerFilterAction(const ProjectManagerCanvasContext& context,
                                    const ProjectManagerFilterActionDesc& desc) -> Result<bool> {
    if (context.dgui == nullptr) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "ProjectManager filter requires an active DGUI context",
                                 ErrorSubsystem::Editor);
    }
    auto drawn = editor_widgets::Button(
        *context.dgui, context.canvas,
        {
            .id = {.value = desc.stableId == nullptr ? std::string_view{}
                                                     : std::string_view{desc.stableId}},
            .rect = {.min = desc.min, .max = desc.max},
            .kind = editor_widgets::ButtonKind::ProjectManagerMain,
            .semantics = desc.semantics,
            .label = desc.label,
            .selected = desc.selected,
            .scale = context.uiScale,
        });
    if (drawn.IsErr()) {
        return Result<bool>::Err(std::move(drawn).TakeError());
    }
    return Result<bool>::Ok(drawn.Unwrap().clicked);
}

auto DrawProjectManagerSearchField(const ProjectManagerCanvasContext& context, const char* stableId,
                                   const char* hint, char* buffer, std::size_t bufferSize,
                                   dgui::Vec2 min, dgui::Vec2 max) -> Result<void> {
    auto field = editor_widgets::SearchField(
        *context.dgui, context.canvas,
        {.id = {.value = stableId == nullptr ? std::string_view{} : std::string_view{stableId}},
         .rect = {.min = min, .max = max},
         .kind = editor_widgets::SearchFieldKind::ProjectManager,
         .placeholder = hint == nullptr ? std::string_view{} : std::string_view{hint},
         .buffer = buffer,
         .bufferSize = bufferSize,
         .font = ui_theme::UiFontRole::Ui,
         .scale = context.uiScale});
    if (field.IsErr()) {
        return Result<void>::Err(std::move(field).TakeError());
    }
    return Result<void>::Ok();
}

auto DrawProjectManagerSelect(const ProjectManagerCanvasContext& context, const char* stableId,
                              std::span<const char* const> items, int& selectedIndex,
                              dgui::Vec2 min, dgui::Vec2 max) -> Result<void> {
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
    std::vector<editor_widgets::SelectOptionDesc> options;
    options.reserve(items.size());
    for (std::size_t index = 0; index < items.size(); ++index) {
        options.push_back({.id = {.value = optionIds[index]}, .label = items[index]});
    }
    auto selection = editor_widgets::Select(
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
                                 std::string& value, dgui::Vec2 min, dgui::Vec2 max)
    -> Result<ProjectManagerPathFieldResult> {
    const float browseWidth = Scaled(context, 44.0F);
    const float controlGap = Scaled(context, 8.0F);
    const dgui::Vec2 fieldMax{max.x - browseWidth - controlGap, max.y};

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
    auto inputStyleResult = dgui::StyleScope::Begin(
        *context.dgui,
        dgui::StyleScopeDesc{
            .preset = dgui::StylePreset::TransparentInput,
            .padding =
                dgui::Vec2{
                    Scaled(context, 12.0F),
                    std::max(0.0F, (fieldMax.y - min.y - context.fonts.ui.sizePx) * 0.5F)},
            .firstColor = context.colors.transparentOverlay,
        });
    if (inputStyleResult.IsErr()) {
        return Result<ProjectManagerPathFieldResult>::Err(std::move(inputStyleResult).TakeError());
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    const std::string fieldId = std::string(stableId) + ".location";
    auto input = dgui::TextInput(*context.dgui, dgui::DynamicTextInputDesc{
                                                    .id = dgui::Id{.value = fieldId},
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

    const dgui::Vec2 browseMin{max.x - browseWidth, min.y};
    const std::string browseId = std::string(stableId) + ".browse";
    auto browse = context.canvas.HitTarget(dgui::HitTargetDesc{
        .id = dgui::Id{.value = browseId},
        .rect = dgui::Rect{.min = browseMin, .max = max},
    });
    if (browse.IsErr()) {
        return Result<ProjectManagerPathFieldResult>::Err(std::move(browse).TakeError());
    }
    const bool browseHovered = browse.Unwrap().hovered;
    const bool browseActive = browse.Unwrap().active;
    DrawControlFrame(context, browseMin, max, browseHovered, browseActive);
    const float iconSize = Scaled(context, 20.0F);
    const dgui::Vec2 iconMin{browseMin.x + (browseWidth - iconSize) * 0.5F,
                                 browseMin.y + (max.y - min.y - iconSize) * 0.5F};
    auto icon = DrawIcon(context, ui_theme::EditorIconRole::ProjectManagerOpenFolder, iconMin,
                         dgui::Vec2{iconMin.x + iconSize, iconMin.y + iconSize},
                         browseHovered ? context.colors.text : context.colors.secondary);
    if (icon.IsErr()) {
        return Result<ProjectManagerPathFieldResult>::Err(std::move(icon).TakeError());
    }
    return Result<ProjectManagerPathFieldResult>::Ok(
        ProjectManagerPathFieldResult{.browseClicked = browse.Unwrap().pressed});
}

auto DrawProjectManagerTextField(const ProjectManagerCanvasContext& context, const char* stableId,
                                 char* buffer, std::size_t bufferSize, dgui::Vec2 min,
                                 dgui::Vec2 max) -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.control, Scaled(context, 4.0F)).Unwrap();
    auto cursor = dgui::SetCursorScreenPosition(*context.dgui, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto itemWidth = dgui::SetNextItemWidth(*context.dgui, max.x - min.x);
    if (itemWidth.IsErr()) {
        return itemWidth;
    }
    auto inputStyleResult = dgui::StyleScope::Begin(
        *context.dgui,
        dgui::StyleScopeDesc{
            .preset = dgui::StylePreset::TransparentInput,
            .padding =
                dgui::Vec2{Scaled(context, 12.0F),
                               std::max(0.0F, (max.y - min.y - context.fonts.ui.sizePx) * 0.5F)},
            .firstColor = context.colors.transparentOverlay,
        });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(std::move(inputStyleResult).TakeError());
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = dgui::TextInput(*context.dgui, dgui::TextInputDesc{
                                                    .id = dgui::Id{.value = stableId},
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
                                      dgui::Vec2 min, dgui::Vec2 max) -> Result<void> {
    context.canvas.AddRectFilled(min, max, context.colors.control, Scaled(context, 4.0F)).Unwrap();
    auto cursor = dgui::SetCursorScreenPosition(*context.dgui, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto inputStyleResult = dgui::StyleScope::Begin(
        *context.dgui,
        dgui::StyleScopeDesc{
            .preset = dgui::StylePreset::TransparentInput,
            .padding = dgui::Vec2{Scaled(context, 12.0F), Scaled(context, 10.0F)},
            .firstColor = context.colors.transparentOverlay,
        });
    if (inputStyleResult.IsErr()) {
        return Result<void>::Err(std::move(inputStyleResult).TakeError());
    }
    auto inputStyle = std::move(inputStyleResult).Unwrap();
    auto input = dgui::TextInput(*context.dgui,
                                 dgui::TextInputDesc{
                                     .id = dgui::Id{.value = stableId},
                                     .buffer = buffer,
                                     .bufferSize = bufferSize,
                                     .multilineSize = dgui::Vec2{max.x - min.x, max.y - min.y},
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
                                   dgui::Vec2 min, dgui::Vec2 max) -> Result<void> {
    auto hit = context.canvas.HitTarget(dgui::HitTargetDesc{
        .id = dgui::Id{.value = stableId},
        .rect = dgui::Rect{.min = min, .max = max},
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
        .AddLine(dgui::Vec2{min.x, max.y - Scaled(context, 1.0F)},
                 dgui::Vec2{max.x, max.y - Scaled(context, 1.0F)}, context.colors.divider,
                 Scaled(context, 1.0F))
        .Unwrap();

    const float boxSize = Scaled(context, 18.0F);
    const dgui::Vec2 boxMin{min.x, min.y + (max.y - min.y - boxSize) * 0.5F};
    const dgui::Vec2 boxMax{boxMin.x + boxSize, boxMin.y + boxSize};
    if (context.dgui == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager Checkbox requires an active DGUI context",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(editor_widgets::DrawCheckbox(
        *context.dgui, context.canvas,
        {.rect = {.min = boxMin, .max = boxMax},
         .state = value ? editor_widgets::CheckboxState::Checked
                        : editor_widgets::CheckboxState::Unchecked,
         .scale = context.uiScale}));
    const dgui::Vec2 labelSize = TextSize(context.fonts.small, label);
    DrawText(context.canvas, context.fonts.small,
             dgui::Vec2{boxMax.x + Scaled(context, 10.0F),
                            min.y + (max.y - min.y - labelSize.y) * 0.5F - Scaled(context, 1.0F)},
             required ? context.colors.secondary : context.colors.text, label);
    if (required) {
        constexpr std::string_view kRequired = "Required";
        const dgui::Vec2 requiredSize = TextSize(context.fonts.small, kRequired);
        DrawText(
            context.canvas, context.fonts.small,
            dgui::Vec2{max.x - requiredSize.x,
                           min.y + (max.y - min.y - requiredSize.y) * 0.5F - Scaled(context, 1.0F)},
            context.colors.muted, kRequired);
    }
    return Result<void>::Ok();
}

auto DrawProjectManagerToggle(const ProjectManagerCanvasContext& context, const char* stableId,
                              bool& value, dgui::Vec2 min, dgui::Vec2 max) -> Result<void> {
    auto hit = context.canvas.HitTarget(dgui::HitTargetDesc{
        .id = dgui::Id{.value = stableId},
        .rect = dgui::Rect{.min = min, .max = max},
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
    const dgui::Vec2 stateSize = TextSize(context.fonts.ui, stateLabel);
    DrawText(context.canvas, context.fonts.ui,
             dgui::Vec2{min.x + Scaled(context, 14.0F),
                            min.y + (max.y - min.y - stateSize.y) * 0.5F - Scaled(context, 1.0F)},
             value ? context.colors.text : context.colors.secondary, stateLabel);

    const float trackWidth = Scaled(context, 46.0F);
    const float trackHeight = Scaled(context, 24.0F);
    const dgui::Vec2 trackMin{max.x - Scaled(context, 14.0F) - trackWidth,
                                  min.y + (max.y - min.y - trackHeight) * 0.5F};
    const dgui::Vec2 trackMax{trackMin.x + trackWidth, trackMin.y + trackHeight};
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
        .AddCircleFilled(dgui::Vec2{knobX, (trackMin.y + trackMax.y) * 0.5F}, knobRadius,
                         value ? context.colors.accent : context.colors.secondary)
        .Unwrap();
    return Result<void>::Ok();
}

void DrawProjectManagerSectionHeader(const ProjectManagerCanvasContext& context,
                                     std::string_view label, dgui::Vec2 min,
                                     float width) noexcept {
    const float accentWidth = Scaled(context, 3.0F);
    const float accentHeight = Scaled(context, 18.0F);
    context.canvas
        .AddRectFilled(
            dgui::Vec2{min.x, min.y + Scaled(context, 6.0F)},
            dgui::Vec2{min.x + accentWidth, min.y + Scaled(context, 6.0F) + accentHeight},
            context.colors.accent, Scaled(context, 1.0F))
        .Unwrap();
    DrawText(context.canvas, context.fonts.ui,
             dgui::Vec2{min.x + Scaled(context, 12.0F), min.y + Scaled(context, 5.0F)},
             context.colors.text, label);
    const dgui::Vec2 labelSize = TextSize(context.fonts.ui, label);
    context.canvas
        .AddLine(dgui::Vec2{min.x + Scaled(context, 24.0F) + labelSize.x,
                                min.y + Scaled(context, 15.0F)},
                 dgui::Vec2{min.x + width, min.y + Scaled(context, 15.0F)},
                 context.colors.border, Scaled(context, 1.0F))
        .Unwrap();
}

void DrawProjectManagerRowLabel(const ProjectManagerCanvasContext& context, std::string_view label,
                                dgui::Vec2 min, dgui::Vec2 max,
                                float controlLeft) noexcept {
    const dgui::Vec2 labelSize = TextSize(context.fonts.ui, label);
    DrawText(
        context.canvas, context.fonts.ui,
        dgui::Vec2{min.x, min.y + (max.y - min.y - labelSize.y) * 0.5F - Scaled(context, 1.0F)},
        context.colors.secondary, label);
    context.canvas
        .AddLine(
            dgui::Vec2{min.x, max.y - Scaled(context, 1.0F)},
            dgui::Vec2{controlLeft - Scaled(context, 16.0F), max.y - Scaled(context, 1.0F)},
            context.colors.divider, Scaled(context, 1.0F))
        .Unwrap();
}

} // namespace duct::editor
