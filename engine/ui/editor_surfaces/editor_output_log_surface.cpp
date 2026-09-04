#include "engine/ui/editor_surfaces/editor_output_log_surface.h"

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
#include <array>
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

auto ResolveEditorOutputLogVisibleRowWindow(std::size_t filteredCount,
                                            std::optional<std::size_t> expandedIndex,
                                            float collapsedHeight, float expandedHeight,
                                            float scroll, float bodyHeight, std::size_t overscan)
    -> EditorOutputLogVisibleRowWindow {
    if (filteredCount == 0U || collapsedHeight <= 0.0F || bodyHeight <= 0.0F) {
        return {};
    }
    const float extra = expandedHeight - collapsedHeight;
    const auto rowHeight = [&](std::size_t index) {
        return expandedIndex == index ? expandedHeight : collapsedHeight;
    };
    const auto prefixBefore = [&](std::size_t index) {
        float y = static_cast<float>(index) * collapsedHeight;
        if (expandedIndex.has_value() && *expandedIndex < index) {
            y += extra;
        }
        return y;
    };
    std::size_t first = static_cast<std::size_t>(std::max(scroll, 0.0F) / collapsedHeight);
    if (expandedIndex.has_value() && *expandedIndex < first) {
        first = static_cast<std::size_t>(std::max(scroll - extra, 0.0F) / collapsedHeight);
    }
    if (first >= filteredCount) {
        first = filteredCount - 1U;
    }
    while (first > 0U && prefixBefore(first) + rowHeight(first) <= scroll) {
        --first;
    }
    while (first + 1U < filteredCount && prefixBefore(first) + rowHeight(first) <= scroll) {
        ++first;
    }
    std::size_t last = first;
    while (last < filteredCount && prefixBefore(last) < scroll + bodyHeight) {
        ++last;
    }
    if (first >= overscan) {
        first -= overscan;
    } else {
        first = 0;
    }
    last = std::min(filteredCount, last + overscan);
    return {.first = first, .last = last};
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
    ui_runtime::UiLayoutScale scale;
    EditorOutputLogResult result;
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
    return value * context.scale.Value();
}
[[nodiscard]] auto Contains(const Rect& rect, dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y &&
           point.y < rect.y + rect.height;
}
[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                        float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}
[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::DguiColor color, float thickness = 1.0F) -> Result<void> {
    const float aligned = std::floor(y / context.scale.Value()) * context.scale.Value();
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
[[nodiscard]] auto DrawColumnHeader(DrawContext& context, const Rect& rect) -> Result<void> {
    DUCT_TRY(Fill(context, rect, context.desc.style.toolbar, Scaled(context, 4.0F)));
    return HorizontalLine(context, rect.x, rect.x + rect.width,
                          rect.y + rect.height - Scaled(context, 1.0F),
                          dgui::WithAlpha(context.desc.style.shadow, 160));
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
    DUCT_TRY_ASSIGN(auto drawn, editor_widgets::DuctButton(
                                    context.dguiContext, context.canvas,
                                    {
                                        .id = {.value = id},
                                        .rect = ToDguiRect(rect),
                                        .kind = editor_widgets::DuctButtonKind::ConsoleToolbar,
                                        .semantics = semantics,
                                        .label = label,
                                        .fontRole = ui_theme::UiFontRole::Body,
                                        .marker = semantic,
                                        .selected = active,
                                        .disabled = !context.desc.interactionEnabled,
                                        .scale = context.scale,
                                    }));
    return Result<bool>::Ok(drawn.clicked);
}
[[nodiscard]] auto DrawSearch(DrawContext& context, const Rect& rect) -> Result<void> {
    std::string search{context.desc.model.search};
    DUCT_TRY_ASSIGN(auto field, editor_widgets::DuctSearchField(
                                    context.dguiContext, context.canvas,
                                    {.id = {.value = "editor.output_log.search"},
                                     .rect = ToDguiRect(rect),
                                     .kind = editor_widgets::DuctSearchFieldKind::WorkTray,
                                     .placeholder = "Search logs...",
                                     .value = &search,
                                     .font = ui_theme::UiFontRole::Body,
                                     .scale = context.scale}));
    if (context.desc.interactionEnabled && field.input.edited &&
        search != context.desc.model.search) {
        context.result.intents.emplace_back(
            EditorSetOutputLogSearchIntent{.search = std::move(search)});
    }
    return Result<void>::Ok();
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
            entry.channelLabel.empty() || entry.message.empty() ||
            !IsValidEditorOutputLogSeverity(entry.severity) || !IsValidAction(entry.action)) {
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
    DUCT_TRY_ASSIGN(auto layoutScale, dguiContext.LayoutScale());
    const float scale = layoutScale.Value();
    DUCT_TRY(ValidateEditorSurfaceAvailability(desc.availability));
    if (desc.availability.state == EditorSurfaceAvailabilityState::Unavailable) {
        DUCT_TRY(DrawEditorUnavailableSurface(canvas, {.rect = desc.rect,
                                                       .availability = desc.availability,
                                                       .titleFont = desc.fonts.body,
                                                       .bodyFont = desc.fonts.annotation,
                                                       .background = desc.style.canvas,
                                                       .titleColor = desc.style.text,
                                                       .reasonColor = desc.style.textMuted,
                                                       .uiScale = layoutScale}));
        return Result<EditorOutputLogResult>::Ok(EditorOutputLogResult{});
    }
    DUCT_TRY(ValidateEditorOutputLogModel(desc.model));
    if (!IsValidFont(desc.fonts.body) || !IsValidFont(desc.fonts.annotation)) {
        return Result<EditorOutputLogResult>::Err(
            ErrorCode::InvalidData, "Output Log requires valid geometry, fonts, and scale",
            ErrorSubsystem::Editor);
    }
    if (desc.rect.Width() <= 0.0F ||
        desc.rect.Height() <= (kToolbarHeight + kColumnsHeight + kStatusHeight) * scale) {
        return Result<EditorOutputLogResult>::Ok(EditorOutputLogResult{});
    }

    DrawContext context{
        .canvas = canvas,
        .dguiContext = dguiContext,
        .desc = desc,
        .scale = layoutScale,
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
    auto toolbarChrome =
        editor_widgets::DuctToolbar(dguiContext, canvas,
                                    {.id = {.value = "editor.output_log.toolbar"},
                                     .rect = ToDguiRect(toolbar),
                                     .kind = editor_widgets::DuctToolbarKind::OutputLog,
                                     .scale = layoutScale});
    if (toolbarChrome.IsErr()) {
        return Result<EditorOutputLogResult>::Err(std::move(toolbarChrome).TakeError());
    }
    DUCT_TRY(DrawColumnHeader(context, columns));
    DUCT_TRY(Fill(context, body, desc.style.canvas));
    DUCT_TRY(Fill(context, status, desc.style.panel));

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

    std::optional<std::size_t> expandedIndex;
    float contentHeight = 0.0F;
    if (!desc.model.cleared) {
        for (std::size_t index = 0; index < desc.model.entries.size(); ++index) {
            if (desc.model.entries[index].stableId == desc.model.expandedEntryId) {
                expandedIndex = index;
            }
        }
        contentHeight = static_cast<float>(desc.model.entries.size()) *
                        Scaled(context, detail::kOutputLogCollapsedRowHeight);
        if (expandedIndex.has_value()) {
            contentHeight += Scaled(context, detail::kOutputLogExpandedRowHeight -
                                                 detail::kOutputLogCollapsedRowHeight);
        }
    }
    DUCT_TRY_ASSIGN(auto scrollMetrics,
                    ComputeEditorWorkTrayScrollMetrics(body.height, contentHeight, layoutScale));
    const bool overflow = scrollMetrics.visible;
    const float gutterWidth = scrollMetrics.gutterWidth;
    const float maxScroll = scrollMetrics.maximumOffset;
    const float requestedScroll = desc.model.autoScroll ? maxScroll : desc.model.scroll * scale;
    const float scroll = std::clamp(requestedScroll, 0.0F, maxScroll);
    if (overflow && desc.interactionEnabled && Contains(body, desc.input.pointerPosition) &&
        desc.input.scrollDelta.y != 0.0F) {
        const float next =
            std::clamp(scroll - desc.input.scrollDelta.y * Scaled(context, 36.0F), 0.0F, maxScroll);
        context.result.intents.emplace_back(EditorSetOutputLogScrollIntent{.offset = next / scale});
        if (desc.model.autoScroll) {
            context.result.intents.emplace_back(
                EditorSetOutputLogAutoScrollIntent{.autoScroll = false});
        }
    }

    DUCT_TRY_ASSIGN(auto clip,
                    canvas.BeginClipScope({.min = Min(body),
                                           .max = {.x = body.x + body.width + Scaled(context, 1.0F),
                                                   .y = body.y + body.height}}));
    const auto window = detail::ResolveEditorOutputLogVisibleRowWindow(
        desc.model.cleared ? 0 : desc.model.entries.size(), expandedIndex,
        Scaled(context, detail::kOutputLogCollapsedRowHeight),
        Scaled(context, detail::kOutputLogExpandedRowHeight), scroll, body.height);
    const float extra =
        Scaled(context, detail::kOutputLogExpandedRowHeight - detail::kOutputLogCollapsedRowHeight);
    float y =
        body.y - scroll +
        static_cast<float>(window.first) * Scaled(context, detail::kOutputLogCollapsedRowHeight);
    if (expandedIndex.has_value() && *expandedIndex < window.first) {
        y += extra;
    }
    for (std::size_t index = window.first; index < window.last; ++index) {
        const auto& entry = desc.model.entries[index];
        const bool expanded = expandedIndex == index;
        const float rowHeight = Scaled(context, expanded ? detail::kOutputLogExpandedRowHeight
                                                         : detail::kOutputLogCollapsedRowHeight);
        const Rect row{body.x, y, body.width - gutterWidth, rowHeight};
        const Rect rowHeader{row.x, row.y, row.width,
                             Scaled(context, detail::kOutputLogCollapsedRowHeight)};
        DUCT_TRY_ASSIGN(auto interaction,
                        editor_widgets::DuctRow(dguiContext, canvas,
                                                {.id = {.value = "editor.output_log.row." +
                                                                 std::string(entry.stableId)},
                                                 .rect = ToDguiRect(row),
                                                 .primaryActionRect = ToDguiRect(rowHeader),
                                                 .kind = editor_widgets::DuctRowKind::Log,
                                                 .interactionEnabled = desc.interactionEnabled,
                                                 .alternate = index % 2 == 1,
                                                 .alternateFillAlpha = 80,
                                                 .hoverFillAlpha = 110,
                                                 .scale = layoutScale}));
        if (interaction.interaction.pressed) {
            if (!entry.detail.empty() && entry.action == EditorOutputLogEntryAction::OpenSource) {
                context.result.intents.emplace_back(
                    EditorToggleOutputLogEntryIntent{.stableId = std::string(entry.stableId)});
            } else if (entry.action != EditorOutputLogEntryAction::None) {
                context.result.intents.emplace_back(EditorRequestOutputLogEntryActionIntent{
                    .stableId = std::string(entry.stableId), .action = entry.action});
            }
        }
        const auto severityColor = SeverityColor(context, entry.severity);
        DUCT_TRY(Fill(context,
                      {row.x + Scaled(context, 1.0F), row.y + Scaled(context, 6.0F),
                       Scaled(context, 2.0F), Scaled(context, 15.0F)},
                      severityColor, Scaled(context, 1.0F)));
        DUCT_TRY(TextVerticalCenter(context, desc.fonts.body,
                                    {row.x, row.y, Scaled(context, 82.0F),
                                     Scaled(context, detail::kOutputLogCollapsedRowHeight)},
                                    entry.time, desc.style.textMuted, kTimeX));
        DUCT_TRY(TextVerticalCenter(context, desc.fonts.body,
                                    {row.x, row.y, Scaled(context, 174.0F),
                                     Scaled(context, detail::kOutputLogCollapsedRowHeight)},
                                    SeverityLabel(entry.severity), severityColor, kSeverityX));
        DUCT_TRY(TextVerticalCenter(context, desc.fonts.body,
                                    {row.x, row.y, Scaled(context, 282.0F),
                                     Scaled(context, detail::kOutputLogCollapsedRowHeight)},
                                    entry.channelLabel, desc.style.textSecondary, kChannelX));
        DUCT_TRY(TextVerticalCenter(
            context, desc.fonts.body,
            {row.x, row.y, row.width, Scaled(context, detail::kOutputLogCollapsedRowHeight)},
            detail::OutputLogCollapsedMessage(entry.message),
            entry.action == EditorOutputLogEntryAction::LocateAsset ? desc.style.text
                                                                    : desc.style.textSecondary,
            kMessageX));
        if (expanded) {
            const Rect source{row.x + Scaled(context, kMessageX),
                              row.y + Scaled(context, detail::kOutputLogCollapsedRowHeight),
                              row.width - Scaled(context, kMessageX + 8.0F),
                              Scaled(context, 24.0F)};
            DUCT_TRY_ASSIGN(
                auto sourceInteraction,
                Hit(context, "editor.output_log.detail." + std::string(entry.stableId), source));
            DUCT_TRY(canvas.AddIcon(
                ui_theme::EditorIconRole::EditorChevronDown,
                {.x = source.x, .y = source.y + Scaled(context, 6.0F)},
                {.x = source.x + Scaled(context, 11.0F), .y = source.y + Scaled(context, 17.0F)},
                desc.style.textMuted));
            const std::string label =
                std::string(entry.detail) +
                (entry.stableId == desc.model.openedEntryId ? "  · opened" : "  · click to open");
            DUCT_TRY(TextVerticalCenter(
                context, desc.fonts.body, source, label,
                sourceInteraction.hovered ? desc.style.text : desc.style.accentHigh, 17.0F));
            if (sourceInteraction.pressed && entry.action != EditorOutputLogEntryAction::None) {
                context.result.intents.emplace_back(EditorRequestOutputLogEntryActionIntent{
                    .stableId = std::string(entry.stableId), .action = entry.action});
            }
        }
        y += rowHeight;
    }
    if (desc.model.cleared || desc.model.entries.empty()) {
        DUCT_TRY(
            Text(context, desc.fonts.body,
                 {.x = body.x + Scaled(context, 14.0F), .y = body.y + Scaled(context, 14.0F)},
                 desc.model.cleared ? "Output Log cleared" : "No logs match the current filters",
                 desc.style.textMuted, 11.0F));
    }
    DUCT_TRY(clip.End());
    if (overflow) {
        DUCT_TRY_ASSIGN(auto scrollbar, editor_widgets::DuctScrollbar(
                                            dguiContext, canvas,
                                            {.id = {.value = "editor.output_log.scrollbar"},
                                             .rect = ToDguiRect({body.x + body.width - gutterWidth,
                                                                 body.y, gutterWidth, body.height}),
                                             .kind = editor_widgets::DuctScrollbarKind::WorkTray,
                                             .contentHeight = contentHeight,
                                             .offset = scroll,
                                             .dragDeltaY = desc.input.pointerDelta.y,
                                             .scale = layoutScale,
                                             .interactionEnabled = desc.interactionEnabled}));
        if (scrollbar.offsetChanged) {
            context.result.intents.emplace_back(
                EditorSetOutputLogScrollIntent{.offset = scrollbar.offset / scale});
        }
    }

    DUCT_TRY(HorizontalLine(context, status.x, status.x + status.width, status.y,
                            dgui::WithAlpha(desc.style.divider, 145)));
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
                                (status.width - autoScrollSize.x) / scale - 12.0F));
    return Result<EditorOutputLogResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
