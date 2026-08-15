#include "engine/ui/editor_surfaces/editor_console_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_row.h"
#include "engine/ui/editor_widgets/duct_search_field.h"
#include "engine/ui/editor_widgets/duct_select.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct DrawContext {
    dgui::DguiCanvas& canvas;
    const dgui::DguiContext& dguiContext;
    const EditorConsoleDesc& desc;
    EditorConsoleResult result;
};

constexpr float kToolbarHeight = 36.0F;
constexpr float kInputBarHeight = 42.0F;
constexpr float kEntryHeight = 46.0F;

[[nodiscard]] auto ToRect(const dgui::DguiRect& rect) noexcept -> Rect {
    return {.x = rect.min.x, .y = rect.min.y, .width = rect.Width(), .height = rect.Height()};
}
[[nodiscard]] auto Min(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x, .y = rect.y};
}
[[nodiscard]] auto Max(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}
[[nodiscard]] auto ToDguiRect(const Rect& rect) noexcept -> dgui::DguiRect {
    return {.min = Min(rect), .max = Max(rect)};
}
[[nodiscard]] auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.desc.uiScale;
}
[[nodiscard]] auto Contains(const Rect& rect, dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y &&
           point.y < rect.y + rect.height;
}
[[nodiscard]] auto ContainsCaseInsensitive(std::string_view value, std::string_view query) -> bool {
    if (query.empty()) {
        return true;
    }
    return std::search(value.begin(), value.end(), query.begin(), query.end(),
                       [](char left, char right) {
                           return std::tolower(static_cast<unsigned char>(left)) ==
                                  std::tolower(static_cast<unsigned char>(right));
                       }) != value.end();
}
[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                        float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}
[[nodiscard]] auto Stroke(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                          float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRect(Min(rect), Max(rect), color, rounding, context.desc.uiScale);
}
[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::DguiColor color, float thickness = 1.0F) -> Result<void> {
    const float aligned = std::floor(y / context.desc.uiScale) * context.desc.uiScale;
    return context.canvas.AddLine({.x = x0, .y = aligned}, {.x = x1, .y = aligned}, color,
                                  Scaled(context, thickness));
}
[[nodiscard]] auto Text(DrawContext& context, const ui_theme::UiFontBinding& font,
                        dgui::DguiVec2 position, std::string_view value, dgui::DguiColor color,
                        float size) -> Result<void> {
    return context.canvas.AddText(font, Scaled(context, size), position, color, value);
}
[[nodiscard]] auto Measure(DrawContext& context, const ui_theme::UiFontBinding& font,
                           std::string_view value, float size) -> Result<dgui::DguiVec2> {
    return context.canvas.MeasureText(font, Scaled(context, size), value);
}
[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const Rect& rect,
                                      std::string_view value, dgui::DguiColor color,
                                      float leftInset, float size = 11.0F) -> Result<void> {
    DUCT_TRY_ASSIGN(auto measured, Measure(context, context.desc.fonts.body, value, size));
    return Text(
        context, context.desc.fonts.body,
        {.x = rect.x + Scaled(context, leftInset), .y = rect.y + (rect.height - measured.y) * 0.5F},
        value, color, size);
}
[[nodiscard]] auto TextCentered(DrawContext& context, const Rect& rect, std::string_view value,
                                dgui::DguiColor color) -> Result<void> {
    DUCT_TRY_ASSIGN(auto measured, Measure(context, context.desc.fonts.body, value, 11.0F));
    return Text(context, context.desc.fonts.body,
                {.x = rect.x + (rect.width - measured.x) * 0.5F,
                 .y = rect.y + (rect.height - measured.y) * 0.5F},
                value, color, 11.0F);
}
[[nodiscard]] auto Hit(DrawContext& context, std::string_view id, const Rect& rect)
    -> Result<dgui::DguiHitTargetResult> {
    if (!context.desc.interactionEnabled) {
        return Result<dgui::DguiHitTargetResult>::Ok({});
    }
    return context.canvas.HitTarget({.id = {.value = id}, .rect = ToDguiRect(rect)});
}
[[nodiscard]] auto DrawInset(DrawContext& context, const Rect& rect) -> Result<void> {
    DUCT_TRY(Fill(context, rect, context.desc.style.inset, Scaled(context, 2.0F)));
    return Stroke(context, rect, dgui::WithAlpha(context.desc.style.border, 96),
                  Scaled(context, 2.0F));
}
[[nodiscard]] auto ValidateConsoleAction(editor_widgets::DuctActionSemantics semantics,
                                         editor_widgets::DuctActionRole role, const char* owner)
    -> Result<void> {
    if (semantics.role != role || semantics.effect != editor_widgets::DuctActionEffect::Normal) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " has invalid action semantics",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}
[[nodiscard]] auto DrawAction(DrawContext& context, std::string_view id, const Rect& rect,
                              std::string_view label, bool active,
                              editor_widgets::DuctActionSemantics semantics) -> Result<bool> {
    DUCT_TRY(ValidateConsoleAction(semantics, editor_widgets::DuctActionRole::Utility,
                                   "Console toolbar"));
    DUCT_TRY_ASSIGN(auto drawn, editor_widgets::DuctButton(
                                    context.dguiContext, context.canvas,
                                    {
                                        .id = {.value = id},
                                        .rect = ToDguiRect(rect),
                                        .kind = editor_widgets::DuctButtonKind::ConsoleToolbar,
                                        .semantics = semantics,
                                        .label = label,
                                        .fontRole = ui_theme::UiFontRole::Body,
                                        .selected = active,
                                        .disabled = !context.desc.interactionEnabled,
                                        .scale = context.desc.uiScale,
                                    }));
    return Result<bool>::Ok(drawn.clicked);
}

[[nodiscard]] auto DrawTextInput(DrawContext& context, std::string_view id, const Rect& rect,
                                 std::string_view placeholder, std::string_view value,
                                 float leftPadding)
    -> Result<std::pair<std::string, dgui::DguiTextInputResult>> {
    DUCT_TRY(dgui::SetCursorScreenPosition(context.dguiContext, Min(rect)));
    DUCT_TRY_ASSIGN(
        auto style,
        dgui::DguiStyleScope::Begin(
            context.dguiContext,
            {.preset = dgui::DguiStylePreset::TransparentInput,
             .padding = {.x = Scaled(context, leftPadding),
                         .y = std::max(0.0F,
                                       std::floor((rect.height - Scaled(context, 11.0F)) * 0.5F))},
             .firstColor = 0,
             .secondColor = context.desc.style.text,
             .thirdColor = context.desc.style.textMuted}));
    std::string edited{value};
    auto input = dgui::TextInput(context.dguiContext, {.id = {.value = id},
                                                       .placeholder = placeholder,
                                                       .value = &edited,
                                                       .font = context.desc.fonts.body,
                                                       .width = rect.width});
    if (input.IsErr()) {
        return Result<std::pair<std::string, dgui::DguiTextInputResult>>::Err(
            std::move(input).TakeError());
    }
    DUCT_TRY(style.End());
    return Result<std::pair<std::string, dgui::DguiTextInputResult>>::Ok(
        {std::move(edited), input.Unwrap()});
}

[[nodiscard]] auto DrawScrollbar(DrawContext& context, const Rect& gutter, float viewportHeight,
                                 float contentHeight, float offset) -> Result<void> {
    DUCT_TRY(Fill(context, gutter, context.desc.style.inset));
    DUCT_TRY(context.canvas.AddLine(
        {.x = gutter.x, .y = gutter.y}, {.x = gutter.x, .y = gutter.y + gutter.height},
        dgui::WithAlpha(context.desc.style.divider, 150), context.desc.uiScale));
    const float maxScroll = std::max(0.0F, contentHeight - viewportHeight);
    if (maxScroll <= 0.0F) {
        return Result<void>::Ok();
    }
    const float clamped = std::clamp(offset, 0.0F, maxScroll);
    const float thumbHeight =
        std::max(Scaled(context, 24.0F), gutter.height * viewportHeight / contentHeight);
    const float travel = std::max(0.0F, gutter.height - thumbHeight);
    const Rect thumb{gutter.x + Scaled(context, 2.0F), gutter.y + travel * clamped / maxScroll,
                     gutter.width - Scaled(context, 4.0F), thumbHeight};
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, "editor.console.scrollbar", thumb));
    if (interaction.active && travel > 0.0F) {
        const float next = std::clamp(
            clamped + context.desc.input.pointerDelta.y * maxScroll / travel, 0.0F, maxScroll);
        context.result.intents.emplace_back(
            EditorSetConsoleScrollIntent{.offset = next / context.desc.uiScale});
    }
    return Fill(context, thumb,
                interaction.hovered ? context.desc.style.borderStrong : context.desc.style.border,
                Scaled(context, 3.0F));
}

[[nodiscard]] auto IsValidFont(const ui_theme::UiFontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

} // namespace

auto ValidateEditorConsoleModel(const EditorConsoleModel& model) -> Result<void> {
    if (model.contexts.empty() || !std::isfinite(model.scroll) || model.scroll < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData, "Console model is incomplete",
                                 ErrorSubsystem::Editor);
    }
    bool activeFound = false;
    for (std::size_t index = 0; index < model.contexts.size(); ++index) {
        const auto& context = model.contexts[index];
        if (context.stableId.empty() || context.label.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData, "Console context is incomplete",
                                     ErrorSubsystem::Editor);
        }
        activeFound = activeFound || context.stableId == model.activeContextId;
        for (std::size_t other = index + 1; other < model.contexts.size(); ++other) {
            if (context.stableId == model.contexts[other].stableId) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Console context IDs must be unique",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    if (!activeFound) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Console active context is missing from the catalog",
                                 ErrorSubsystem::Editor);
    }
    for (std::size_t index = 0; index < model.transcript.size(); ++index) {
        const auto& entry = model.transcript[index];
        if (entry.stableId.empty() || entry.context.empty() || entry.command.empty() ||
            entry.response.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Console transcript entry is incomplete",
                                     ErrorSubsystem::Editor);
        }
        for (std::size_t other = index + 1; other < model.transcript.size(); ++other) {
            if (entry.stableId == model.transcript[other].stableId) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Console transcript IDs must be unique",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    return Result<void>::Ok();
}

auto DrawEditorConsole(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                       const EditorConsoleDesc& desc) -> Result<EditorConsoleResult> {
    DUCT_TRY(ValidateEditorSurfaceAvailability(desc.availability));
    if (desc.availability.state == EditorSurfaceAvailabilityState::Unavailable) {
        DUCT_TRY(DrawEditorUnavailableSurface(canvas, {.rect = desc.rect,
                                                       .availability = desc.availability,
                                                       .titleFont = desc.fonts.body,
                                                       .bodyFont = desc.fonts.annotation,
                                                       .background = desc.style.canvas,
                                                       .titleColor = desc.style.text,
                                                       .reasonColor = desc.style.textMuted,
                                                       .uiScale = desc.uiScale}));
        return Result<EditorConsoleResult>::Ok(EditorConsoleResult{});
    }
    DUCT_TRY(ValidateEditorConsoleModel(desc.model));
    if (!std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F || !IsValidFont(desc.fonts.body) ||
        !IsValidFont(desc.fonts.annotation)) {
        return Result<EditorConsoleResult>::Err(
            ErrorCode::InvalidData, "Console surface requires valid geometry, fonts, and scale",
            ErrorSubsystem::Editor);
    }
    if (desc.rect.Width() <= 0.0F ||
        desc.rect.Height() <= (kToolbarHeight + kInputBarHeight) * desc.uiScale) {
        return Result<EditorConsoleResult>::Ok(EditorConsoleResult{});
    }

    DrawContext context{
        .canvas = canvas,
        .dguiContext = dguiContext,
        .desc = desc,
        .result = {},
    };
    constexpr editor_widgets::DuctActionSemantics kUtilityAction{
        .role = editor_widgets::DuctActionRole::Utility};
    constexpr editor_widgets::DuctActionSemantics kExecuteAction{
        .role = editor_widgets::DuctActionRole::Primary};
    const Rect surface = ToRect(desc.rect);
    const Rect toolbar{surface.x, surface.y, surface.width, Scaled(context, kToolbarHeight)};
    const Rect inputBar{surface.x, surface.y + surface.height - Scaled(context, kInputBarHeight),
                        surface.width, Scaled(context, kInputBarHeight)};
    const Rect transcript{surface.x, toolbar.y + toolbar.height, surface.width,
                          inputBar.y - (toolbar.y + toolbar.height)};
    auto toolbarChrome = editor_widgets::DuctToolbar(
        dguiContext, canvas,
        {.id = {.value = "editor.console.toolbar"},
         .rect = ToDguiRect(toolbar),
         .kind = editor_widgets::DuctToolbarKind::Console,
         .scale = desc.uiScale});
    if (toolbarChrome.IsErr()) {
        return Result<EditorConsoleResult>::Err(std::move(toolbarChrome).TakeError());
    }

    float x = toolbar.x + Scaled(context, 7.0F);
    const Rect contextButton{x, toolbar.y + Scaled(context, 5.0F), Scaled(context, 126.0F),
                             Scaled(context, 26.0F)};
    std::vector<editor_widgets::DuctSelectOptionDesc> contextOptions;
    contextOptions.reserve(desc.model.contexts.size());
    for (const auto& option : desc.model.contexts) {
        contextOptions.push_back({.id = {.value = option.stableId}, .label = option.label});
    }
    DUCT_TRY_ASSIGN(
        auto contextSelection,
        editor_widgets::DuctSelect(dguiContext, canvas,
                                   {.id = {.value = "editor.console.context"},
                                    .rect = ToDguiRect(contextButton),
                                    .options = contextOptions,
                                    .selectedOption = {.value = desc.model.activeContextId},
                                    .fontRole = ui_theme::UiFontRole::Body,
                                    .disabled = !desc.interactionEnabled}));
    if (contextSelection.committedOption.has_value()) {
        context.result.intents.emplace_back(EditorSetConsoleContextIntent{
            .stableId = std::string(contextSelection.committedOption->value)});
    }
    x += contextButton.width + Scaled(context, 7.0F);

    DUCT_TRY_ASSIGN(bool clear, DrawAction(context, "editor.console.clear",
                                           {x, toolbar.y + Scaled(context, 5.0F),
                                            Scaled(context, 48.0F), Scaled(context, 26.0F)},
                                           "Clear", false, kUtilityAction));
    if (clear) {
        context.result.intents.emplace_back(EditorClearConsoleIntent{});
    }
    x += Scaled(context, 51.0F);
    DUCT_TRY_ASSIGN(bool pause, DrawAction(context, "editor.console.pause",
                                           {x, toolbar.y + Scaled(context, 5.0F),
                                            Scaled(context, 52.0F), Scaled(context, 26.0F)},
                                           "Pause", desc.model.paused, kUtilityAction));
    if (pause) {
        context.result.intents.emplace_back(
            EditorSetConsolePausedIntent{.paused = !desc.model.paused});
    }
    x += Scaled(context, 55.0F);
    DUCT_TRY_ASSIGN(bool wrap, DrawAction(context, "editor.console.wrap",
                                          {x, toolbar.y + Scaled(context, 5.0F),
                                           Scaled(context, 48.0F), Scaled(context, 26.0F)},
                                          "Wrap", desc.model.wrap, kUtilityAction));
    if (wrap) {
        context.result.intents.emplace_back(EditorSetConsoleWrapIntent{.wrap = !desc.model.wrap});
    }
    x += Scaled(context, 51.0F);
    DUCT_TRY_ASSIGN(bool history, DrawAction(context, "editor.console.history",
                                             {x, toolbar.y + Scaled(context, 5.0F),
                                              Scaled(context, 62.0F), Scaled(context, 26.0F)},
                                             "History", false, kUtilityAction));
    if (history) {
        context.result.intents.emplace_back(EditorRequestConsoleHistoryIntent{.direction = -1});
    }

    const Rect search{toolbar.x + toolbar.width - Scaled(context, 218.0F),
                      toolbar.y + Scaled(context, 6.0F), Scaled(context, 208.0F),
                      Scaled(context, 24.0F)};
    std::string searchValue{desc.model.search};
    DUCT_TRY_ASSIGN(auto searchField, editor_widgets::DuctSearchField(
                                          context.dguiContext, canvas,
                                          {.id = {.value = "editor.console.search"},
                                           .rect = ToDguiRect(search),
                                           .kind = editor_widgets::DuctSearchFieldKind::WorkTray,
                                           .placeholder = "Search console...",
                                           .value = &searchValue,
                                           .font = ui_theme::UiFontRole::Body,
                                           .scale = desc.uiScale}));
    if (desc.interactionEnabled && searchField.input.edited && searchValue != desc.model.search) {
        context.result.intents.emplace_back(
            EditorSetConsoleSearchIntent{.search = std::move(searchValue)});
    }

    DUCT_TRY(Fill(context, transcript, desc.style.canvas));
    DUCT_TRY(Fill(context, inputBar, desc.style.panel));
    DUCT_TRY(HorizontalLine(context, inputBar.x, inputBar.x + inputBar.width, inputBar.y,
                            dgui::WithAlpha(desc.style.divider, 150)));

    std::vector<const EditorConsoleTranscriptEntryModel*> visible;
    for (const auto& entry : desc.model.transcript) {
        if (ContainsCaseInsensitive(entry.command, desc.model.search) ||
            ContainsCaseInsensitive(entry.response, desc.model.search) ||
            ContainsCaseInsensitive(entry.context, desc.model.search)) {
            visible.push_back(&entry);
        }
    }
    const float contentHeight =
        visible.empty() ? 0.0F : Scaled(context, 5.0F + kEntryHeight * visible.size());
    DUCT_TRY_ASSIGN(auto scrollMetrics, ComputeEditorWorkTrayScrollMetrics(
                                            transcript.height, contentHeight, desc.uiScale));
    const bool overflow = scrollMetrics.visible;
    const float gutterWidth = scrollMetrics.gutterWidth;
    const float maxScroll = scrollMetrics.maximumOffset;
    const float scroll = std::clamp(desc.model.scroll * desc.uiScale, 0.0F, maxScroll);
    if (overflow && desc.interactionEnabled && Contains(transcript, desc.input.pointerPosition) &&
        desc.input.scrollDelta.y != 0.0F) {
        const float next =
            std::clamp(scroll - desc.input.scrollDelta.y * Scaled(context, 36.0F), 0.0F, maxScroll);
        context.result.intents.emplace_back(
            EditorSetConsoleScrollIntent{.offset = next / desc.uiScale});
    }
    DUCT_TRY_ASSIGN(auto clip,
                    canvas.BeginClipScope({.min = Min(transcript), .max = Max(transcript)}));
    float y = transcript.y + Scaled(context, 5.0F) - scroll;
    for (std::size_t index = 0; index < visible.size(); ++index) {
        const auto& entry = *visible[index];
        const Rect row{transcript.x + Scaled(context, 4.0F), y,
                       transcript.width - Scaled(context, 8.0F) - gutterWidth,
                       Scaled(context, kEntryHeight - 2.0F)};
        if (row.y + row.height >= transcript.y && row.y <= transcript.y + transcript.height) {
            const std::string rowId = "editor.console.transcript." + std::string(entry.stableId);
            DUCT_TRY_ASSIGN(auto rowChrome,
                            editor_widgets::DuctRow(
                                dguiContext, canvas,
                                {.id = {.value = rowId},
                                 .rect = ToDguiRect(row),
                                 .primaryActionRect = ToDguiRect(row),
                                 .kind = editor_widgets::DuctRowKind::Log,
                                 .disabled = true,
                                 .alternate = index % 2 == 1,
                                 .alternateFillAlpha = 90,
                                 .hoverFillAlpha = 0,
                                 .scale = desc.uiScale}));
            static_cast<void>(rowChrome);
            DUCT_TRY(Text(context, desc.fonts.body,
                          {.x = row.x + Scaled(context, 8.0F), .y = row.y + Scaled(context, 5.0F)},
                          ">", desc.style.accent, 11.0F));
            DUCT_TRY(Text(context, desc.fonts.body,
                          {.x = row.x + Scaled(context, 23.0F), .y = row.y + Scaled(context, 5.0F)},
                          entry.command, desc.style.text, 11.0F));
            DUCT_TRY_ASSIGN(auto contextSize,
                            Measure(context, desc.fonts.annotation, entry.context, 10.0F));
            DUCT_TRY(Text(context, desc.fonts.annotation,
                          {.x = row.x + row.width - contextSize.x - Scaled(context, 9.0F),
                           .y = row.y + Scaled(context, 6.0F)},
                          entry.context, desc.style.textMuted, 10.0F));
            DUCT_TRY(
                Text(context, desc.fonts.body,
                     {.x = row.x + Scaled(context, 23.0F), .y = row.y + Scaled(context, 25.0F)},
                     entry.response, desc.style.textSecondary, 11.0F));
        }
        y += Scaled(context, kEntryHeight);
    }
    if (visible.empty()) {
        DUCT_TRY(Text(context, desc.fonts.body,
                      {.x = transcript.x + Scaled(context, 14.0F),
                       .y = transcript.y + Scaled(context, 14.0F)},
                      desc.model.paused ? "Console output paused"
                                        : "No matching commands · type help to list commands",
                      desc.style.textMuted, 11.0F));
    }
    DUCT_TRY(clip.End());
    if (overflow) {
        DUCT_TRY(DrawScrollbar(context,
                               {transcript.x + transcript.width - gutterWidth, transcript.y,
                                gutterWidth, transcript.height},
                               transcript.height, contentHeight, scroll));
    }

    const Rect command{inputBar.x + Scaled(context, 8.0F), inputBar.y + Scaled(context, 8.0F),
                       inputBar.width - Scaled(context, 108.0F), Scaled(context, 27.0F)};
    DUCT_TRY(DrawInset(context, command));
    DUCT_TRY(TextVerticalCenter(context, command, ">", desc.style.accent, 8.0F));
    DUCT_TRY_ASSIGN(auto commandInput, DrawTextInput(context, "editor.console.command",
                                                     {command.x + Scaled(context, 20.0F),
                                                      command.y + Scaled(context, 1.0F),
                                                      command.width - Scaled(context, 23.0F),
                                                      command.height - Scaled(context, 2.0F)},
                                                     "enter command...", desc.model.draft, 4.0F));
    if (desc.interactionEnabled && commandInput.second.edited &&
        commandInput.first != desc.model.draft) {
        context.result.intents.emplace_back(
            EditorSetConsoleDraftIntent{.draft = std::move(commandInput.first)});
    }
    const bool commandFocused = commandInput.second.focused || commandInput.second.active;
    if (desc.interactionEnabled && commandFocused) {
        DUCT_TRY_ASSIGN(auto enter, dgui::KeyPressed(dguiContext, dgui::DguiKey::Enter, false));
        DUCT_TRY_ASSIGN(auto tab, dgui::KeyPressed(dguiContext, dgui::DguiKey::Tab, false));
        DUCT_TRY_ASSIGN(auto up, dgui::KeyPressed(dguiContext, dgui::DguiKey::UpArrow));
        DUCT_TRY_ASSIGN(auto down, dgui::KeyPressed(dguiContext, dgui::DguiKey::DownArrow));
        if (tab.pressed) {
            context.result.intents.emplace_back(EditorRequestConsoleCompletionIntent{});
        }
        if (up.pressed) {
            context.result.intents.emplace_back(EditorRequestConsoleHistoryIntent{.direction = -1});
        }
        if (down.pressed) {
            context.result.intents.emplace_back(EditorRequestConsoleHistoryIntent{.direction = 1});
        }
        if (enter.pressed) {
            context.result.intents.emplace_back(EditorExecuteConsoleCommandIntent{});
        }
    }
    const Rect execute{inputBar.x + inputBar.width - Scaled(context, 92.0F),
                       inputBar.y + Scaled(context, 8.0F), Scaled(context, 84.0F),
                       Scaled(context, 27.0F)};
    DUCT_TRY(ValidateConsoleAction(kExecuteAction, editor_widgets::DuctActionRole::Primary,
                                   "Console Execute"));
    DUCT_TRY_ASSIGN(
        auto executeButton,
        editor_widgets::DuctButton(dguiContext, canvas,
                                   {
                                       .id = {.value = "editor.console.execute"},
                                       .rect = ToDguiRect(execute),
                                       .kind = editor_widgets::DuctButtonKind::ConsoleToolbar,
                                       .semantics = kExecuteAction,
                                       .label = "Execute",
                                       .fontRole = ui_theme::UiFontRole::Body,
                                       .disabled = !desc.interactionEnabled,
                                       .persistentSurface = true,
                                       .scale = desc.uiScale,
                                   }));
    if (executeButton.clicked) {
        context.result.intents.emplace_back(EditorExecuteConsoleCommandIntent{});
    }
    return Result<EditorConsoleResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
