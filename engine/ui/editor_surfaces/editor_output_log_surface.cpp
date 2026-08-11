#include "engine/ui/editor_surfaces/editor_output_log_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/editor_widgets/duct_select.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace duct::editor {

namespace detail {

auto OutputLogSeverityControlLabel(EditorOutputLogSeverity severity,
                                   const EditorOutputLogCounts& counts) -> std::string {
    switch (severity) {
    case EditorOutputLogSeverity::Error:
        return "Error " + std::to_string(counts.errors);
    case EditorOutputLogSeverity::Warning:
        return "Warning " + std::to_string(counts.warnings);
    case EditorOutputLogSeverity::Info:
        return "Info";
    case EditorOutputLogSeverity::Debug:
        return "Debug";
    }
    return {};
}

auto OutputLogCollapsedMessage(std::string_view message) noexcept -> std::string_view {
    return message.substr(0, message.find_first_of("\r\n"));
}

} // namespace detail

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
    const EditorOutputLogDesc& desc;
    EditorOutputLogResult result;
};

struct VisibleEntry {
    const EditorOutputLogEntryModel* entry = nullptr;
    std::string_view channelLabel;
};
struct SeverityControl {
    EditorOutputLogSeverity severity = EditorOutputLogSeverity::Info;
    float width = 0.0F;
};

constexpr float kToolbarHeight = 38.0F;
constexpr float kColumnsHeight = 24.0F;
constexpr float kStatusHeight = 29.0F;
constexpr std::array kSeverityControls{
    SeverityControl{EditorOutputLogSeverity::Error, 67.0F},
    SeverityControl{EditorOutputLogSeverity::Warning, 82.0F},
    SeverityControl{EditorOutputLogSeverity::Info, 48.0F},
    SeverityControl{EditorOutputLogSeverity::Debug, 54.0F},
};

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
[[nodiscard]] auto WithAlpha(dgui::DguiColor color, std::uint8_t alpha) noexcept
    -> dgui::DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<dgui::DguiColor>(alpha) << 24U);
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
[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const ui_theme::UiFontBinding& font,
                                      const Rect& rect, std::string_view value,
                                      dgui::DguiColor color, float leftInset, float size = 11.0F)
    -> Result<void> {
    DUCT_TRY_ASSIGN(auto measured, Measure(context, font, value, size));
    return Text(
        context, font,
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
[[nodiscard]] auto DrawHeader(DrawContext& context, const Rect& rect) -> Result<void> {
    DUCT_TRY(Fill(context, rect, context.desc.style.toolbar, Scaled(context, 3.0F)));
    return HorizontalLine(context, rect.x, rect.x + rect.width,
                          rect.y + rect.height - Scaled(context, 1.0F),
                          WithAlpha(context.desc.style.shadow, 160));
}
[[nodiscard]] auto DrawInset(DrawContext& context, const Rect& rect) -> Result<void> {
    DUCT_TRY(Fill(context, rect, context.desc.style.inset, Scaled(context, 2.0F)));
    return Stroke(context, rect, WithAlpha(context.desc.style.border, 96), Scaled(context, 2.0F));
}
[[nodiscard]] auto SeverityLabel(EditorOutputLogSeverity severity) -> std::string_view {
    switch (severity) {
    case EditorOutputLogSeverity::Error:
        return "ERROR";
    case EditorOutputLogSeverity::Warning:
        return "WARN";
    case EditorOutputLogSeverity::Info:
        return "INFO";
    case EditorOutputLogSeverity::Debug:
        return "DEBUG";
    }
    return {};
}
[[nodiscard]] auto SeverityColor(const DrawContext& context, EditorOutputLogSeverity severity)
    -> dgui::DguiColor {
    switch (severity) {
    case EditorOutputLogSeverity::Error:
        return context.desc.style.error;
    case EditorOutputLogSeverity::Warning:
        return context.desc.style.warning;
    case EditorOutputLogSeverity::Info:
        return context.desc.style.success;
    case EditorOutputLogSeverity::Debug:
        return context.desc.style.textMuted;
    }
    return context.desc.style.textSecondary;
}
[[nodiscard]] auto DrawAction(DrawContext& context, std::string_view id, const Rect& rect,
                              std::string_view label, bool active,
                              editor_widgets::DuctActionSemantics semantics,
                              dgui::DguiColor semantic = 0) -> Result<bool> {
    if (semantics.role != editor_widgets::DuctActionRole::Utility ||
        semantics.effect != editor_widgets::DuctActionEffect::Normal) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "Output toolbar requires Utility + Normal semantics",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, id, rect));
    const auto marker = semantic == 0 ? context.desc.style.accent : semantic;
    if (active) {
        DUCT_TRY(Fill(context, rect, context.desc.style.raised, Scaled(context, 2.0F)));
        DUCT_TRY(HorizontalLine(context, rect.x + Scaled(context, 5.0F),
                                rect.x + rect.width - Scaled(context, 5.0F),
                                rect.y + rect.height - Scaled(context, 1.0F), marker, 2.0F));
    } else if (interaction.hovered) {
        DUCT_TRY(Fill(context, rect, context.desc.style.raisedHover, Scaled(context, 2.0F)));
    }
    const auto color = semantic != 0
                           ? semantic
                           : (active || interaction.hovered ? context.desc.style.text
                                                            : context.desc.style.textSecondary);
    DUCT_TRY(TextCentered(context, rect, label, color));
    return Result<bool>::Ok(interaction.pressed);
}
[[nodiscard]] auto DrawSearch(DrawContext& context, const Rect& rect) -> Result<void> {
    DUCT_TRY(DrawInset(context, rect));
    const Rect inputRect{rect.x + Scaled(context, 22.0F), rect.y + Scaled(context, 1.0F),
                         rect.width - Scaled(context, 25.0F), rect.height - Scaled(context, 2.0F)};
    DUCT_TRY(dgui::SetCursorScreenPosition(context.dguiContext, Min(inputRect)));
    DUCT_TRY_ASSIGN(
        auto style,
        dgui::DguiStyleScope::Begin(
            context.dguiContext,
            {.preset = dgui::DguiStylePreset::TransparentInput,
             .padding = {.x = Scaled(context, 4.0F),
                         .y = std::max(
                             0.0F, std::floor((inputRect.height - Scaled(context, 11.0F)) * 0.5F))},
             .firstColor = 0,
             .secondColor = context.desc.style.text,
             .thirdColor = context.desc.style.textMuted}));
    std::string search{context.desc.model.search};
    auto input = dgui::TextInput(context.dguiContext, {.id = {.value = "editor.output_log.search"},
                                                       .placeholder = "Search logs...",
                                                       .value = &search,
                                                       .font = context.desc.fonts.body,
                                                       .width = inputRect.width});
    if (input.IsErr()) {
        return Result<void>::Err(std::move(input).TakeError());
    }
    DUCT_TRY(style.End());
    if (context.desc.interactionEnabled && input.Unwrap().edited &&
        search != context.desc.model.search) {
        context.result.intents.emplace_back(
            EditorSetOutputLogSearchIntent{.search = std::move(search)});
    }
    return context.canvas.AddIcon(
        ui_theme::EditorIconRole::EditorSearch,
        {.x = rect.x + Scaled(context, 6.0F), .y = rect.y + Scaled(context, 6.0F)},
        {.x = rect.x + Scaled(context, 18.0F), .y = rect.y + Scaled(context, 18.0F)},
        context.desc.style.textMuted);
}
[[nodiscard]] auto DrawScrollbar(DrawContext& context, const Rect& gutter, float viewportHeight,
                                 float contentHeight, float offset) -> Result<void> {
    DUCT_TRY(Fill(context, gutter, context.desc.style.inset));
    DUCT_TRY(context.canvas.AddLine(
        {.x = gutter.x, .y = gutter.y}, {.x = gutter.x, .y = gutter.y + gutter.height},
        WithAlpha(context.desc.style.divider, 150), context.desc.uiScale));
    const float maxScroll = contentHeight - viewportHeight;
    const float clamped = std::clamp(offset, 0.0F, maxScroll);
    const float thumbHeight =
        std::max(Scaled(context, 24.0F), gutter.height * viewportHeight / contentHeight);
    const float travel = std::max(0.0F, gutter.height - thumbHeight);
    const Rect thumb{gutter.x + Scaled(context, 2.0F), gutter.y + travel * clamped / maxScroll,
                     gutter.width - Scaled(context, 4.0F), thumbHeight};
    DUCT_TRY_ASSIGN(auto interaction, Hit(context, "editor.output_log.scrollbar", thumb));
    if (interaction.active && travel > 0.0F) {
        const float next = std::clamp(
            clamped + context.desc.input.pointerDelta.y * maxScroll / travel, 0.0F, maxScroll);
        context.result.intents.emplace_back(
            EditorSetOutputLogScrollIntent{.offset = next / context.desc.uiScale});
    }
    return Fill(context, thumb,
                interaction.hovered ? context.desc.style.borderStrong : context.desc.style.border,
                Scaled(context, 3.0F));
}
[[nodiscard]] auto IsValidAction(EditorOutputLogEntryAction action) noexcept -> bool {
    return action == EditorOutputLogEntryAction::None ||
           action == EditorOutputLogEntryAction::OpenSource ||
           action == EditorOutputLogEntryAction::LocateAsset;
}
[[nodiscard]] auto IsValidFont(const ui_theme::UiFontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

} // namespace

auto IsValidEditorOutputLogSeverity(EditorOutputLogSeverity severity) noexcept -> bool {
    return severity == EditorOutputLogSeverity::Error ||
           severity == EditorOutputLogSeverity::Warning ||
           severity == EditorOutputLogSeverity::Info || severity == EditorOutputLogSeverity::Debug;
}

auto ValidateEditorOutputLogModel(const EditorOutputLogModel& model) -> Result<void> {
    if (model.channels.empty() || !std::isfinite(model.scroll) || model.scroll < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData, "Output Log model is incomplete",
                                 ErrorSubsystem::Editor);
    }
    if (model.severity.has_value() && !IsValidEditorOutputLogSeverity(*model.severity)) {
        return Result<void>::Err(ErrorCode::InvalidData, "Output Log severity filter is invalid",
                                 ErrorSubsystem::Editor);
    }
    bool activeFound = false;
    std::size_t aggregateCount = 0;
    for (std::size_t index = 0; index < model.channels.size(); ++index) {
        const auto& channel = model.channels[index];
        if (channel.stableId.empty() || channel.label.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData, "Output Log channel is incomplete",
                                     ErrorSubsystem::Editor);
        }
        activeFound = activeFound || channel.stableId == model.activeChannelId;
        aggregateCount += channel.allChannels ? 1U : 0U;
        for (std::size_t other = index + 1; other < model.channels.size(); ++other) {
            if (channel.stableId == model.channels[other].stableId) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Output Log channel IDs must be unique",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    if (!activeFound) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Output Log active channel is missing from the catalog",
                                 ErrorSubsystem::Editor);
    }
    if (aggregateCount > 1) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Output Log supports at most one aggregate channel",
                                 ErrorSubsystem::Editor);
    }
    bool expandedFound = model.expandedEntryId.empty();
    bool openedFound = model.openedEntryId.empty();
    for (std::size_t index = 0; index < model.entries.size(); ++index) {
        const auto& entry = model.entries[index];
        if (entry.stableId.empty() || entry.time.empty() || entry.channelId.empty() ||
            entry.message.empty() || !IsValidEditorOutputLogSeverity(entry.severity) ||
            !IsValidAction(entry.action)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Output Log entry is incomplete or invalid",
                                     ErrorSubsystem::Editor);
        }
        const auto channel =
            std::find_if(model.channels.begin(), model.channels.end(), [&](const auto& candidate) {
                return candidate.stableId == entry.channelId;
            });
        if (channel == model.channels.end() || channel->allChannels) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Output Log entry references an invalid concrete channel",
                                     ErrorSubsystem::Editor);
        }
        if (entry.action == EditorOutputLogEntryAction::OpenSource && entry.detail.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Output Log source action requires source detail",
                                     ErrorSubsystem::Editor);
        }
        const bool sourceTarget =
            entry.action == EditorOutputLogEntryAction::OpenSource && !entry.detail.empty();
        expandedFound = expandedFound || (entry.stableId == model.expandedEntryId && sourceTarget);
        openedFound = openedFound || (entry.stableId == model.openedEntryId && sourceTarget);
        for (std::size_t other = index + 1; other < model.entries.size(); ++other) {
            if (entry.stableId == model.entries[other].stableId) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Output Log entry IDs must be unique",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    if (!expandedFound || !openedFound) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Output Log expanded or opened entry is missing",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto DrawEditorOutputLog(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                         const EditorOutputLogDesc& desc) -> Result<EditorOutputLogResult> {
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
        return Result<EditorOutputLogResult>::Ok(EditorOutputLogResult{});
    }
    DUCT_TRY(ValidateEditorOutputLogModel(desc.model));
    if (!std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F || !IsValidFont(desc.fonts.body) ||
        !IsValidFont(desc.fonts.annotation)) {
        return Result<EditorOutputLogResult>::Err(
            ErrorCode::InvalidData, "Output Log requires valid geometry, fonts, and scale",
            ErrorSubsystem::Editor);
    }
    if (desc.rect.Width() <= 0.0F ||
        desc.rect.Height() <= (kToolbarHeight + kColumnsHeight + kStatusHeight) * desc.uiScale) {
        return Result<EditorOutputLogResult>::Ok(EditorOutputLogResult{});
    }

    DrawContext context{
        .canvas = canvas,
        .dguiContext = dguiContext,
        .desc = desc,
        .result = {},
    };
    constexpr editor_widgets::DuctActionSemantics kUtilityAction{
        .role = editor_widgets::DuctActionRole::Utility};
    const Rect surface = ToRect(desc.rect);
    const Rect toolbar{surface.x, surface.y, surface.width, Scaled(context, kToolbarHeight)};
    const Rect columns{surface.x, toolbar.y + toolbar.height, surface.width,
                       Scaled(context, kColumnsHeight)};
    const Rect status{surface.x, surface.y + surface.height - Scaled(context, kStatusHeight),
                      surface.width, Scaled(context, kStatusHeight)};
    const Rect body{surface.x, columns.y + columns.height, surface.width,
                    status.y - (columns.y + columns.height)};
    DUCT_TRY(DrawHeader(context, toolbar));
    DUCT_TRY(DrawHeader(context, columns));
    DUCT_TRY(Fill(context, body, desc.style.canvas));
    DUCT_TRY(Fill(context, status, desc.style.panel));

    const auto active = std::find_if(
        desc.model.channels.begin(), desc.model.channels.end(),
        [&](const auto& candidate) { return candidate.stableId == desc.model.activeChannelId; });
    float x = toolbar.x + Scaled(context, 7.0F);
    const Rect channel{x, toolbar.y + Scaled(context, 6.0F), Scaled(context, 118.0F),
                       Scaled(context, 26.0F)};
    std::vector<editor_widgets::DuctSelectOptionDesc> channelOptions;
    channelOptions.reserve(desc.model.channels.size());
    for (const auto& option : desc.model.channels) {
        channelOptions.push_back({.id = {.value = option.stableId}, .label = option.label});
    }
    DUCT_TRY_ASSIGN(
        auto channelSelection,
        editor_widgets::DuctSelect(dguiContext, canvas,
                                   {.id = {.value = "editor.output_log.channel"},
                                    .rect = ToDguiRect(channel),
                                    .options = channelOptions,
                                    .selectedOption = {.value = desc.model.activeChannelId},
                                    .fontRole = ui_theme::UiFontRole::Body,
                                    .disabled = !desc.interactionEnabled}));
    if (channelSelection.committedOption.has_value()) {
        context.result.intents.emplace_back(EditorSetOutputLogChannelIntent{
            .stableId = std::string(channelSelection.committedOption->value)});
    }
    x += channel.width + Scaled(context, 7.0F);

    for (std::size_t index = 0; index < kSeverityControls.size(); ++index) {
        const auto& control = kSeverityControls[index];
        const Rect button{x, toolbar.y + Scaled(context, 6.0F), Scaled(context, control.width),
                          Scaled(context, 26.0F)};
        const bool selected = desc.model.severity == control.severity;
        const std::string label =
            detail::OutputLogSeverityControlLabel(control.severity, desc.model.counts);
        DUCT_TRY_ASSIGN(bool pressed,
                        DrawAction(context, "editor.output_log.severity." + std::to_string(index),
                                   button, label, selected, kUtilityAction,
                                   SeverityColor(context, control.severity)));
        if (pressed) {
            context.result.intents.emplace_back(EditorSetOutputLogSeverityIntent{
                .severity = selected ? std::nullopt
                                     : std::optional<EditorOutputLogSeverity>{control.severity}});
        }
        x += button.width + Scaled(context, 2.0F);
    }
    DUCT_TRY_ASSIGN(bool pause, DrawAction(context, "editor.output_log.pause",
                                           {x, toolbar.y + Scaled(context, 6.0F),
                                            Scaled(context, 51.0F), Scaled(context, 26.0F)},
                                           "Pause", desc.model.paused, kUtilityAction));
    if (pause) {
        context.result.intents.emplace_back(
            EditorSetOutputLogPausedIntent{.paused = !desc.model.paused});
    }
    x += Scaled(context, 54.0F);
    DUCT_TRY_ASSIGN(bool autoScroll,
                    DrawAction(context, "editor.output_log.auto_scroll",
                               {x, toolbar.y + Scaled(context, 6.0F), Scaled(context, 83.0F),
                                Scaled(context, 26.0F)},
                               "Auto-scroll", desc.model.autoScroll, kUtilityAction));
    if (autoScroll) {
        context.result.intents.emplace_back(
            EditorSetOutputLogAutoScrollIntent{.autoScroll = !desc.model.autoScroll});
    }
    x += Scaled(context, 86.0F);
    DUCT_TRY_ASSIGN(bool clear, DrawAction(context, "editor.output_log.clear",
                                           {x, toolbar.y + Scaled(context, 6.0F),
                                            Scaled(context, 47.0F), Scaled(context, 26.0F)},
                                           "Clear", false, kUtilityAction));
    if (clear) {
        context.result.intents.emplace_back(EditorClearOutputLogIntent{});
    }
    const Rect search{toolbar.x + toolbar.width - Scaled(context, 218.0F),
                      toolbar.y + Scaled(context, 7.0F), Scaled(context, 208.0F),
                      Scaled(context, 24.0F)};
    DUCT_TRY(DrawSearch(context, search));

    constexpr float kTimeX = 10.0F;
    constexpr float kSeverityX = 92.0F;
    constexpr float kChannelX = 184.0F;
    constexpr float kMessageX = 292.0F;
    DUCT_TRY(TextVerticalCenter(context, desc.fonts.annotation, columns, "TIME",
                                desc.style.textMuted, kTimeX, 10.0F));
    DUCT_TRY(TextVerticalCenter(context, desc.fonts.annotation, columns, "SEVERITY",
                                desc.style.textMuted, kSeverityX, 10.0F));
    DUCT_TRY(TextVerticalCenter(context, desc.fonts.annotation, columns, "CHANNEL",
                                desc.style.textMuted, kChannelX, 10.0F));
    DUCT_TRY(TextVerticalCenter(context, desc.fonts.annotation, columns, "MESSAGE",
                                desc.style.textMuted, kMessageX, 10.0F));

    std::vector<VisibleEntry> visible;
    if (!desc.model.cleared) {
        for (const auto& entry : desc.model.entries) {
            const auto entryChannel = std::find_if(
                desc.model.channels.begin(), desc.model.channels.end(),
                [&](const auto& candidate) { return candidate.stableId == entry.channelId; });
            if ((!desc.model.severity.has_value() || entry.severity == *desc.model.severity) &&
                (active->allChannels || entry.channelId == active->stableId) &&
                (ContainsCaseInsensitive(entry.message, desc.model.search) ||
                 ContainsCaseInsensitive(entryChannel->label, desc.model.search) ||
                 ContainsCaseInsensitive(SeverityLabel(entry.severity), desc.model.search) ||
                 ContainsCaseInsensitive(entry.detail, desc.model.search))) {
                visible.push_back({.entry = &entry, .channelLabel = entryChannel->label});
            }
        }
    }
    float contentHeight = 0.0F;
    for (const auto& item : visible) {
        contentHeight +=
            Scaled(context, item.entry->stableId == desc.model.expandedEntryId ? 51.0F : 27.0F);
    }
    DUCT_TRY_ASSIGN(auto scrollMetrics,
                    ComputeEditorWorkTrayScrollMetrics(body.height, contentHeight, desc.uiScale));
    const bool overflow = scrollMetrics.visible;
    const float gutterWidth = scrollMetrics.gutterWidth;
    const float maxScroll = scrollMetrics.maximumOffset;
    const float requestedScroll =
        desc.model.autoScroll ? maxScroll : desc.model.scroll * desc.uiScale;
    const float scroll = std::clamp(requestedScroll, 0.0F, maxScroll);
    if (overflow && desc.interactionEnabled && Contains(body, desc.input.pointerPosition) &&
        desc.input.scrollDelta.y != 0.0F) {
        const float next =
            std::clamp(scroll - desc.input.scrollDelta.y * Scaled(context, 36.0F), 0.0F, maxScroll);
        context.result.intents.emplace_back(
            EditorSetOutputLogScrollIntent{.offset = next / desc.uiScale});
        if (desc.model.autoScroll) {
            context.result.intents.emplace_back(
                EditorSetOutputLogAutoScrollIntent{.autoScroll = false});
        }
    }

    DUCT_TRY_ASSIGN(auto clip,
                    canvas.BeginClipScope({.min = Min(body),
                                           .max = {.x = body.x + body.width + Scaled(context, 1.0F),
                                                   .y = body.y + body.height}}));
    float y = body.y - scroll;
    for (std::size_t index = 0; index < visible.size(); ++index) {
        const auto& item = visible[index];
        const auto& entry = *item.entry;
        const bool expanded = entry.stableId == desc.model.expandedEntryId;
        const float rowHeight = Scaled(context, expanded ? 51.0F : 27.0F);
        const Rect row{body.x, y, body.width - gutterWidth, rowHeight};
        const Rect rowHeader{row.x, row.y, row.width, Scaled(context, 27.0F)};
        if (row.y + row.height >= body.y && row.y <= body.y + body.height) {
            DUCT_TRY_ASSIGN(
                auto interaction,
                Hit(context, "editor.output_log.row." + std::string(entry.stableId), rowHeader));
            if (interaction.pressed) {
                if (!entry.detail.empty() &&
                    entry.action == EditorOutputLogEntryAction::OpenSource) {
                    context.result.intents.emplace_back(
                        EditorToggleOutputLogEntryIntent{.stableId = std::string(entry.stableId)});
                } else if (entry.action != EditorOutputLogEntryAction::None) {
                    context.result.intents.emplace_back(EditorRequestOutputLogEntryActionIntent{
                        .stableId = std::string(entry.stableId), .action = entry.action});
                }
            }
            if (interaction.hovered) {
                DUCT_TRY(Fill(context, row, WithAlpha(desc.style.raisedHover, 110)));
            } else if (index % 2 == 1) {
                DUCT_TRY(Fill(context, row, WithAlpha(desc.style.raised, 80)));
            }
            const auto severityColor = SeverityColor(context, entry.severity);
            DUCT_TRY(Fill(context,
                          {row.x + Scaled(context, 1.0F), row.y + Scaled(context, 6.0F),
                           Scaled(context, 2.0F), Scaled(context, 15.0F)},
                          severityColor, Scaled(context, 1.0F)));
            DUCT_TRY(
                TextVerticalCenter(context, desc.fonts.body,
                                   {row.x, row.y, Scaled(context, 82.0F), Scaled(context, 27.0F)},
                                   entry.time, desc.style.textMuted, kTimeX));
            DUCT_TRY(
                TextVerticalCenter(context, desc.fonts.body,
                                   {row.x, row.y, Scaled(context, 174.0F), Scaled(context, 27.0F)},
                                   SeverityLabel(entry.severity), severityColor, kSeverityX));
            DUCT_TRY(
                TextVerticalCenter(context, desc.fonts.body,
                                   {row.x, row.y, Scaled(context, 282.0F), Scaled(context, 27.0F)},
                                   item.channelLabel, desc.style.textSecondary, kChannelX));
            DUCT_TRY(TextVerticalCenter(
                context, desc.fonts.body, {row.x, row.y, row.width, Scaled(context, 27.0F)},
                detail::OutputLogCollapsedMessage(entry.message),
                entry.action == EditorOutputLogEntryAction::LocateAsset ? desc.style.text
                                                                        : desc.style.textSecondary,
                kMessageX));
            if (expanded) {
                const Rect source{
                    row.x + Scaled(context, kMessageX), row.y + Scaled(context, 27.0F),
                    row.width - Scaled(context, kMessageX + 8.0F), Scaled(context, 24.0F)};
                DUCT_TRY_ASSIGN(auto sourceInteraction,
                                Hit(context,
                                    "editor.output_log.detail." + std::string(entry.stableId),
                                    source));
                DUCT_TRY(canvas.AddIcon(ui_theme::EditorIconRole::EditorChevronDown,
                                        {.x = source.x, .y = source.y + Scaled(context, 6.0F)},
                                        {.x = source.x + Scaled(context, 11.0F),
                                         .y = source.y + Scaled(context, 17.0F)},
                                        desc.style.textMuted));
                const std::string label =
                    std::string(entry.detail) + (entry.stableId == desc.model.openedEntryId
                                                     ? "  · opened"
                                                     : "  · click to open");
                DUCT_TRY(TextVerticalCenter(
                    context, desc.fonts.body, source, label,
                    sourceInteraction.hovered ? desc.style.text : desc.style.accentHigh, 17.0F));
                if (sourceInteraction.pressed && entry.action != EditorOutputLogEntryAction::None) {
                    context.result.intents.emplace_back(EditorRequestOutputLogEntryActionIntent{
                        .stableId = std::string(entry.stableId), .action = entry.action});
                }
            }
        }
        y += rowHeight;
    }
    if (visible.empty()) {
        DUCT_TRY(
            Text(context, desc.fonts.body,
                 {.x = body.x + Scaled(context, 14.0F), .y = body.y + Scaled(context, 14.0F)},
                 desc.model.cleared ? "Output Log cleared" : "No logs match the current filters",
                 desc.style.textMuted, 11.0F));
    }
    DUCT_TRY(clip.End());
    if (overflow) {
        DUCT_TRY(DrawScrollbar(
            context, {body.x + body.width - gutterWidth, body.y, gutterWidth, body.height},
            body.height, contentHeight, scroll));
    }

    DUCT_TRY(HorizontalLine(context, status.x, status.x + status.width, status.y,
                            WithAlpha(desc.style.divider, 145)));
    const std::string summary =
        desc.model.cleared ? "0 errors · 0 warnings · 0 messages"
                           : std::to_string(desc.model.counts.errors) + " errors · " +
                                 std::to_string(desc.model.counts.warnings) + " warnings · " +
                                 std::to_string(desc.model.counts.messages) + " messages";
    DUCT_TRY(TextVerticalCenter(context, desc.fonts.body, status, summary, desc.style.textSecondary,
                                10.0F));
    const std::string autoScrollLabel =
        std::string("Auto-scroll: ") + (desc.model.autoScroll ? "On" : "Off");
    DUCT_TRY_ASSIGN(auto autoScrollSize, Measure(context, desc.fonts.body, autoScrollLabel, 11.0F));
    DUCT_TRY(TextVerticalCenter(context, desc.fonts.body, status, autoScrollLabel,
                                desc.style.textSecondary,
                                (status.width - autoScrollSize.x) / desc.uiScale - 12.0F));
    return Result<EditorOutputLogResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
