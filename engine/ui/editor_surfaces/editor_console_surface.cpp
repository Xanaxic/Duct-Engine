#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/dgui/dgui_input.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"
#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_row.h"
#include "engine/ui/editor_widgets/duct_scrollbar.h"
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
    dgui::Canvas& canvas;
    const dgui::Context& dguiContext;
    const ConsoleDesc& desc;
    ui_runtime::LayoutScale scale;
    ConsoleResult result;
};

constexpr float kToolbarHeight = 36.0F;
constexpr float kInputBarHeight = 42.0F;
constexpr float kEntryHeight = 46.0F;

[[nodiscard]] auto ToRect(const dgui::Rect& rect) noexcept -> Rect {
    return {.x = rect.min.x, .y = rect.min.y, .width = rect.Width(), .height = rect.Height()};
}
[[nodiscard]] auto Min(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x, .y = rect.y};
}
[[nodiscard]] auto Max(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}
[[nodiscard]] auto ToDguiRect(const Rect& rect) noexcept -> dgui::Rect {
    return {.min = Min(rect), .max = Max(rect)};
}
[[nodiscard]] auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.scale.Value();
}
[[nodiscard]] auto Contains(const Rect& rect, dgui::Vec2 point) noexcept -> bool {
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
[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::Color color,
                        float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}
[[nodiscard]] auto Stroke(DrawContext& context, const Rect& rect, dgui::Color color,
                          float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRect(Min(rect), Max(rect), color, rounding, context.scale.Value());
}
[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::Color color, float thickness = 1.0F) -> Result<void> {
    const float aligned = std::floor(y / context.scale.Value()) * context.scale.Value();
    return context.canvas.AddLine({.x = x0, .y = aligned}, {.x = x1, .y = aligned}, color,
                                  Scaled(context, thickness));
}
[[nodiscard]] auto Text(DrawContext& context, const ui_theme::FontBinding& font,
                        dgui::Vec2 position, std::string_view value, dgui::Color color, float size)
    -> Result<void> {
    return context.canvas.AddText(font, Scaled(context, size), position, color, value);
}
[[nodiscard]] auto Measure(DrawContext& context, const ui_theme::FontBinding& font,
                           std::string_view value, float size) -> Result<dgui::Vec2> {
    return context.canvas.MeasureText(font, Scaled(context, size), value);
}
[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const Rect& rect,
                                      std::string_view value, dgui::Color color, float leftInset,
                                      float size = 11.0F) -> Result<void> {
    DUCT_TRY_ASSIGN(auto measured, Measure(context, context.desc.fonts.body, value, size));
    return Text(
        context, context.desc.fonts.body,
        {.x = rect.x + Scaled(context, leftInset), .y = rect.y + (rect.height - measured.y) * 0.5F},
        value, color, size);
}
[[nodiscard]] auto DrawInset(DrawContext& context, const Rect& rect) -> Result<void> {
    DUCT_TRY(Fill(context, rect, context.desc.style.inset, Scaled(context, 2.0F)));
    return Stroke(context, rect, dgui::WithAlpha(context.desc.style.border, 96),
                  Scaled(context, 2.0F));
}
[[nodiscard]] auto ValidateConsoleAction(editor_widgets::ActionSemantics semantics,
                                         editor_widgets::ActionRole role, const char* owner)
    -> Result<void> {
    if (semantics.role != role || semantics.effect != editor_widgets::ActionEffect::Normal) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " has invalid action semantics",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}
[[nodiscard]] auto DrawAction(DrawContext& context, std::string_view id, const Rect& rect,
                              std::string_view label, bool active,
                              editor_widgets::ActionSemantics semantics) -> Result<bool> {
    DUCT_TRY(
        ValidateConsoleAction(semantics, editor_widgets::ActionRole::Utility, "Console toolbar"));
    DUCT_TRY_ASSIGN(auto drawn,
                    editor_widgets::Button(context.dguiContext, context.canvas,
                                           {
                                               .id = {.value = id},
                                               .rect = ToDguiRect(rect),
                                               .kind = editor_widgets::ButtonKind::ConsoleToolbar,
                                               .semantics = semantics,
                                               .label = label,
                                               .fontRole = ui_theme::FontRole::Body,
                                               .selected = active,
                                               .disabled = !context.desc.interactionEnabled,
                                               .scale = context.scale,
                                           }));
    return Result<bool>::Ok(drawn.clicked);
}

[[nodiscard]] auto DrawTextInput(DrawContext& context, std::string_view id, const Rect& rect,
                                 std::string_view placeholder, std::string_view value,
                                 float leftPadding)
    -> Result<std::pair<std::string, dgui::TextInputResult>> {
    DUCT_TRY(dgui::SetCursorScreenPosition(context.dguiContext, Min(rect)));
    DUCT_TRY_ASSIGN(
        auto style,
        dgui::StyleScope::Begin(
            context.dguiContext,
            {.preset = dgui::StylePreset::TransparentInput,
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
        return Result<std::pair<std::string, dgui::TextInputResult>>::Err(
            std::move(input).TakeError());
    }
    DUCT_TRY(style.End());
    return Result<std::pair<std::string, dgui::TextInputResult>>::Ok(
        {std::move(edited), input.Unwrap()});
}

[[nodiscard]] auto IsValidFont(const ui_theme::FontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

} // namespace

auto ValidateConsoleModel(const ConsoleModel& model) -> Result<void> {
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

auto DrawConsole(dgui::Canvas& canvas, const dgui::Context& dguiContext, const ConsoleDesc& desc)
    -> Result<ConsoleResult> {
    DUCT_TRY_ASSIGN(auto layoutScale, dguiContext.LayoutScale());
    const float scale = layoutScale.Value();
    DUCT_TRY(ValidateSurfaceAvailability(desc.availability));
    if (desc.availability.state == SurfaceAvailabilityState::Unavailable) {
        DUCT_TRY(DrawUnavailableSurface(canvas, {.rect = desc.rect,
                                                 .availability = desc.availability,
                                                 .titleFont = desc.fonts.body,
                                                 .bodyFont = desc.fonts.annotation,
                                                 .background = desc.style.canvas,
                                                 .titleColor = desc.style.text,
                                                 .reasonColor = desc.style.textMuted,
                                                 .uiScale = layoutScale}));
        return Result<ConsoleResult>::Ok(ConsoleResult{});
    }
    DUCT_TRY(ValidateConsoleModel(desc.model));
    if (!IsValidFont(desc.fonts.body) || !IsValidFont(desc.fonts.annotation)) {
        return Result<ConsoleResult>::Err(
            ErrorCode::InvalidData, "Console surface requires valid geometry, fonts, and scale",
            ErrorSubsystem::Editor);
    }
    if (desc.rect.Width() <= 0.0F ||
        desc.rect.Height() <= (kToolbarHeight + kInputBarHeight) * scale) {
        return Result<ConsoleResult>::Ok(ConsoleResult{});
    }

    DrawContext context{
        .canvas = canvas,
        .dguiContext = dguiContext,
        .desc = desc,
        .scale = layoutScale,
        .result = {},
    };
    constexpr editor_widgets::ActionSemantics kUtilityAction{
        .role = editor_widgets::ActionRole::Utility};
    constexpr editor_widgets::ActionSemantics kExecuteAction{
        .role = editor_widgets::ActionRole::Primary};
    const Rect surface = ToRect(desc.rect);
    const Rect toolbar{surface.x, surface.y, surface.width, Scaled(context, kToolbarHeight)};
    const Rect inputBar{surface.x, surface.y + surface.height - Scaled(context, kInputBarHeight),
                        surface.width, Scaled(context, kInputBarHeight)};
    const Rect transcript{surface.x, toolbar.y + toolbar.height, surface.width,
                          inputBar.y - (toolbar.y + toolbar.height)};
    auto toolbarChrome = editor_widgets::Toolbar(dguiContext, canvas,
                                                 {.id = {.value = "editor.console.toolbar"},
                                                  .rect = ToDguiRect(toolbar),
                                                  .kind = editor_widgets::ToolbarKind::Console,
                                                  .scale = layoutScale});
    if (toolbarChrome.IsErr()) {
        return Result<ConsoleResult>::Err(std::move(toolbarChrome).TakeError());
    }

    float x = toolbar.x + Scaled(context, 7.0F);
    const Rect contextButton{x, toolbar.y + Scaled(context, 5.0F), Scaled(context, 126.0F),
                             Scaled(context, 26.0F)};
    std::vector<editor_widgets::SelectOptionDesc> contextOptions;
    contextOptions.reserve(desc.model.contexts.size());
    for (const auto& option : desc.model.contexts) {
        contextOptions.push_back({.id = {.value = option.stableId}, .label = option.label});
    }
    DUCT_TRY_ASSIGN(auto contextSelection,
                    editor_widgets::Select(dguiContext, canvas,
                                           {.id = {.value = "editor.console.context"},
                                            .rect = ToDguiRect(contextButton),
                                            .options = contextOptions,
                                            .selectedOption = {.value = desc.model.activeContextId},
                                            .fontRole = ui_theme::FontRole::Body,
                                            .disabled = !desc.interactionEnabled}));
    if (contextSelection.committedOption.has_value()) {
        context.result.intents.emplace_back(SetConsoleContextIntent{
            .stableId = std::string(contextSelection.committedOption->value)});
    }
    x += contextButton.width + Scaled(context, 7.0F);

    DUCT_TRY_ASSIGN(bool clear, DrawAction(context, "editor.console.clear",
                                           {x, toolbar.y + Scaled(context, 5.0F),
                                            Scaled(context, 48.0F), Scaled(context, 26.0F)},
                                           "Clear", false, kUtilityAction));
    if (clear) {
        context.result.intents.emplace_back(ClearConsoleIntent{});
    }
    x += Scaled(context, 51.0F);
    DUCT_TRY_ASSIGN(bool pause, DrawAction(context, "editor.console.pause",
                                           {x, toolbar.y + Scaled(context, 5.0F),
                                            Scaled(context, 52.0F), Scaled(context, 26.0F)},
                                           "Pause", desc.model.paused, kUtilityAction));
    if (pause) {
        context.result.intents.emplace_back(SetConsolePausedIntent{.paused = !desc.model.paused});
    }
    x += Scaled(context, 55.0F);
    DUCT_TRY_ASSIGN(bool wrap, DrawAction(context, "editor.console.wrap",
                                          {x, toolbar.y + Scaled(context, 5.0F),
                                           Scaled(context, 48.0F), Scaled(context, 26.0F)},
                                          "Wrap", desc.model.wrap, kUtilityAction));
    if (wrap) {
        context.result.intents.emplace_back(SetConsoleWrapIntent{.wrap = !desc.model.wrap});
    }
    x += Scaled(context, 51.0F);
    DUCT_TRY_ASSIGN(bool history, DrawAction(context, "editor.console.history",
                                             {x, toolbar.y + Scaled(context, 5.0F),
                                              Scaled(context, 62.0F), Scaled(context, 26.0F)},
                                             "History", false, kUtilityAction));
    if (history) {
        context.result.intents.emplace_back(RequestConsoleHistoryIntent{.direction = -1});
    }

    const Rect search{toolbar.x + toolbar.width - Scaled(context, 218.0F),
                      toolbar.y + Scaled(context, 6.0F), Scaled(context, 208.0F),
                      Scaled(context, 24.0F)};
    std::string searchValue{desc.model.search};
    DUCT_TRY_ASSIGN(auto searchField,
                    editor_widgets::SearchField(context.dguiContext, canvas,
                                                {.id = {.value = "editor.console.search"},
                                                 .rect = ToDguiRect(search),
                                                 .kind = editor_widgets::SearchFieldKind::WorkTray,
                                                 .placeholder = "Search console...",
                                                 .value = &searchValue,
                                                 .font = ui_theme::FontRole::Body,
                                                 .scale = layoutScale}));
    if (desc.interactionEnabled && searchField.input.edited && searchValue != desc.model.search) {
        context.result.intents.emplace_back(
            SetConsoleSearchIntent{.search = std::move(searchValue)});
    }

    DUCT_TRY(Fill(context, transcript, desc.style.canvas));
    DUCT_TRY(Fill(context, inputBar, desc.style.panel));
    DUCT_TRY(HorizontalLine(context, inputBar.x, inputBar.x + inputBar.width, inputBar.y,
                            dgui::WithAlpha(desc.style.divider, 150)));

    std::vector<const ConsoleTranscriptEntryModel*> visible;
    for (const auto& entry : desc.model.transcript) {
        if (ContainsCaseInsensitive(entry.command, desc.model.search) ||
            ContainsCaseInsensitive(entry.response, desc.model.search) ||
            ContainsCaseInsensitive(entry.context, desc.model.search)) {
            visible.push_back(&entry);
        }
    }
    const float contentHeight =
        visible.empty() ? 0.0F : Scaled(context, 5.0F + kEntryHeight * visible.size());
    DUCT_TRY_ASSIGN(auto scrollMetrics,
                    ComputeWorkTrayScrollMetrics(transcript.height, contentHeight, layoutScale));
    const bool overflow = scrollMetrics.visible;
    const float gutterWidth = scrollMetrics.gutterWidth;
    const float maxScroll = scrollMetrics.maximumOffset;
    const float scroll = std::clamp(desc.model.scroll * scale, 0.0F, maxScroll);
    if (overflow && desc.interactionEnabled && Contains(transcript, desc.input.pointerPosition) &&
        desc.input.scrollDelta.y != 0.0F) {
        const float next =
            std::clamp(scroll - desc.input.scrollDelta.y * Scaled(context, 36.0F), 0.0F, maxScroll);
        context.result.intents.emplace_back(SetConsoleScrollIntent{.offset = next / scale});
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
                            editor_widgets::Row(dguiContext, canvas,
                                                {.id = {.value = rowId},
                                                 .rect = ToDguiRect(row),
                                                 .primaryActionRect = ToDguiRect(row),
                                                 .kind = editor_widgets::RowKind::Log,
                                                 .disabled = true,
                                                 .alternate = index % 2 == 1,
                                                 .alternateFillAlpha = 90,
                                                 .hoverFillAlpha = 0,
                                                 .scale = layoutScale}));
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
        DUCT_TRY_ASSIGN(auto scrollbar,
                        editor_widgets::Scrollbar(
                            dguiContext, canvas,
                            {.id = {.value = "editor.console.scrollbar"},
                             .rect = ToDguiRect({transcript.x + transcript.width - gutterWidth,
                                                 transcript.y, gutterWidth, transcript.height}),
                             .kind = editor_widgets::ScrollbarKind::WorkTray,
                             .contentHeight = contentHeight,
                             .offset = scroll,
                             .dragDeltaY = desc.input.pointerDelta.y,
                             .scale = layoutScale,
                             .interactionEnabled = desc.interactionEnabled}));
        if (scrollbar.offsetChanged) {
            context.result.intents.emplace_back(
                SetConsoleScrollIntent{.offset = scrollbar.offset / scale});
        }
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
            SetConsoleDraftIntent{.draft = std::move(commandInput.first)});
    }
    const bool commandFocused = commandInput.second.focused || commandInput.second.active;
    if (desc.interactionEnabled && commandFocused) {
        DUCT_TRY_ASSIGN(auto enter, dgui::ConsumeItemKey(dguiContext, dgui::Key::Enter, false));
        DUCT_TRY_ASSIGN(auto tab, dgui::ConsumeItemKey(dguiContext, dgui::Key::Tab, false));
        DUCT_TRY_ASSIGN(auto up, dgui::ConsumeItemKey(dguiContext, dgui::Key::UpArrow, true));
        DUCT_TRY_ASSIGN(auto down, dgui::ConsumeItemKey(dguiContext, dgui::Key::DownArrow, true));
        if (tab.pressed) {
            context.result.intents.emplace_back(RequestConsoleCompletionIntent{});
        }
        if (up.pressed) {
            context.result.intents.emplace_back(RequestConsoleHistoryIntent{.direction = -1});
        }
        if (down.pressed) {
            context.result.intents.emplace_back(RequestConsoleHistoryIntent{.direction = 1});
        }
        if (enter.pressed) {
            context.result.intents.emplace_back(ExecuteConsoleCommandIntent{});
        }
    }
    const Rect execute{inputBar.x + inputBar.width - Scaled(context, 92.0F),
                       inputBar.y + Scaled(context, 8.0F), Scaled(context, 84.0F),
                       Scaled(context, 27.0F)};
    DUCT_TRY(ValidateConsoleAction(kExecuteAction, editor_widgets::ActionRole::Primary,
                                   "Console Execute"));
    DUCT_TRY_ASSIGN(auto executeButton,
                    editor_widgets::Button(dguiContext, canvas,
                                           {
                                               .id = {.value = "editor.console.execute"},
                                               .rect = ToDguiRect(execute),
                                               .kind = editor_widgets::ButtonKind::ConsoleToolbar,
                                               .semantics = kExecuteAction,
                                               .label = "Execute",
                                               .fontRole = ui_theme::FontRole::Body,
                                               .disabled = !desc.interactionEnabled,
                                               .persistentSurface = true,
                                               .scale = layoutScale,
                                           }));
    if (executeButton.clicked) {
        context.result.intents.emplace_back(ExecuteConsoleCommandIntent{});
    }
    return Result<ConsoleResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
