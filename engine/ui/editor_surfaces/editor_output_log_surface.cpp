#include "engine/ui/editor_surfaces/editor_output_log_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"
#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"
#include "engine/ui/editor_widgets/duct_row.h"
#include "engine/ui/editor_widgets/duct_scrollbar.h"
#include "engine/ui/editor_widgets/duct_search_field.h"
#include "engine/ui/editor_widgets/duct_select.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "engine/ui/editor_widgets/duct_tooltip.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor {

namespace detail {

auto OutputLogSeverityControlLabel(OutputLogSeverity severity, const OutputLogCounts& counts)
    -> std::string {
    switch (severity) {
    case OutputLogSeverity::Error:
        return "Error " + std::to_string(counts.errors);
    case OutputLogSeverity::Warning:
        return "Warning " + std::to_string(counts.warnings);
    case OutputLogSeverity::Info:
        return "Info " + std::to_string(counts.infos);
    case OutputLogSeverity::Debug:
        return "Debug " + std::to_string(counts.debug);
    }
    return {};
}

auto OutputLogCollapsedMessage(std::string_view message) noexcept -> std::string_view {
    return message.substr(0, message.find_first_of("\r\n"));
}

auto ResolveOutputLogVisibleRowWindow(std::size_t filteredCount, float rowHeight, float scroll,
                                      float bodyHeight, std::size_t overscan)
    -> OutputLogVisibleRowWindow {
    if (filteredCount == 0U || rowHeight <= 0.0F || bodyHeight <= 0.0F)
        return {};
    const float offset = std::max(0.0F, scroll);
    const auto first = static_cast<std::size_t>(offset / rowHeight);
    const auto last = static_cast<std::size_t>(std::ceil((offset + bodyHeight) / rowHeight));
    return {.first = std::min(filteredCount, first - std::min(first, overscan)),
            .last = std::min(filteredCount, last + overscan)};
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
    dgui::Canvas& canvas;
    const dgui::Context& dguiContext;
    const OutputLogDesc& desc;
    ui_runtime::LayoutScale scale;
    dgui::Color info;
    OutputLogResult result;
};

struct SeverityControl {
    OutputLogSeverity severity = OutputLogSeverity::Info;
    float width = 0.0F;
};

constexpr float kControlHeight = 27.0F;
constexpr float kControlGap = 4.0F;
constexpr float kColumnsHeight = 24.0F;
constexpr float kStatusHeight = 29.0F;
constexpr std::array kSeverityControls{
    SeverityControl{OutputLogSeverity::Error, 80.0F},
    SeverityControl{OutputLogSeverity::Warning, 100.0F},
    SeverityControl{OutputLogSeverity::Info, 72.0F},
    SeverityControl{OutputLogSeverity::Debug, 80.0F},
};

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
[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::Color color,
                        float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}
[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::Color color, float thickness = 1.0F) -> Result<void> {
    const float aligned = std::floor(y / context.scale.Value()) * context.scale.Value();
    return context.canvas.AddLine({.x = x0, .y = aligned}, {.x = x1, .y = aligned}, color,
                                  Scaled(context, thickness));
}
[[nodiscard]] auto Text(DrawContext& context, const ui_theme::FontBinding& font,
                        dgui::Vec2 position, std::string_view value, dgui::Color color)
    -> Result<void> {
    return context.canvas.AddText(font, position, color, value);
}
[[nodiscard]] auto Measure(DrawContext& context, const ui_theme::FontBinding& font,
                           std::string_view value) -> Result<dgui::Vec2> {
    return context.canvas.MeasureText(font, value);
}
[[nodiscard]] auto DrawCell(DrawContext& context, const ui_theme::FontBinding& font,
                            const Rect& rect, std::string_view value, dgui::Color color,
                            float inset = 8.0F, bool* truncated = nullptr) -> Result<void> {
    const float pad = Scaled(context, inset);
    if (rect.width <= 2.0F * pad || rect.height <= 0.0F) {
        if (truncated)
            *truncated = !value.empty();
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto elided, context.canvas.ElideText(font, value, rect.width - 2.0F * pad,
                                                          dgui::TextElideMode::End));
    DUCT_TRY_ASSIGN(auto measured, Measure(context, font, elided.text));
    if (truncated)
        *truncated = elided.elided;
    return context.canvas.AddTextClipped(font,
                                         {rect.x + pad, rect.y + (rect.height - measured.y) * 0.5F},
                                         color, elided.text, Min(rect), Max(rect));
}

[[nodiscard]] auto Columns(DrawContext& context, Rect row) -> std::array<Rect, 4> {
    const float time = std::min(row.width, Scaled(context, 105.0F));
    const float severity = std::min(row.width - time, Scaled(context, 78.0F));
    const float remaining = row.width - time - severity;
    const float channel = std::clamp(remaining * .58F, 0.0F, Scaled(context, 156.0F));
    return {{{row.x, row.y, time, row.height},
             {row.x + time, row.y, severity, row.height},
             {row.x + time + severity, row.y, channel, row.height},
             {row.x + time + severity + channel, row.y, remaining - channel, row.height}}};
}
[[nodiscard]] auto DrawColumnHeader(DrawContext& context, const Rect& rect) -> Result<void> {
    DUCT_TRY(Fill(context, rect, context.desc.style.toolbar, Scaled(context, 4.0F)));
    return HorizontalLine(context, rect.x, rect.x + rect.width,
                          rect.y + rect.height - Scaled(context, 1.0F),
                          dgui::WithAlpha(context.desc.style.shadow, 160));
}
[[nodiscard]] auto SeverityColor(const DrawContext& context, OutputLogSeverity severity)
    -> dgui::Color {
    switch (severity) {
    case OutputLogSeverity::Error:
        return context.desc.style.error;
    case OutputLogSeverity::Warning:
        return context.desc.style.warning;
    case OutputLogSeverity::Info:
        return context.info;
    case OutputLogSeverity::Debug:
        return context.desc.style.textMuted;
    }
    return context.desc.style.textSecondary;
}
[[nodiscard]] auto DrawAction(DrawContext& context, std::string_view id, const Rect& rect,
                              std::string_view label, bool active = false, dgui::Color semantic = 0)
    -> Result<bool> {
    DUCT_TRY_ASSIGN(auto drawn, editor_widgets::Button(
                                    context.dguiContext, context.canvas,
                                    {
                                        .id = {.value = id},
                                        .rect = ToDguiRect(rect),
                                        .kind = editor_widgets::ButtonKind::ConsoleToolbar,
                                        .semantics = {.role = editor_widgets::ActionRole::Utility},
                                        .label = label,
                                        .fontRole = ui_theme::FontRole::Body,
                                        .marker = semantic,
                                        .selected = active,
                                        .disabled = !context.desc.interactionEnabled,
                                        .scale = context.scale,
                                    }));
    return Result<bool>::Ok(drawn.clicked);
}
[[nodiscard]] auto DrawSearch(DrawContext& context, const Rect& rect) -> Result<void> {
    std::string search{context.desc.model.search};
    DUCT_TRY_ASSIGN(auto field,
                    editor_widgets::SearchField(context.dguiContext, context.canvas,
                                                {.id = {.value = "editor.output_log.search"},
                                                 .rect = ToDguiRect(rect),
                                                 .kind = editor_widgets::SearchFieldKind::WorkTray,
                                                 .placeholder = "Search logs...",
                                                 .value = &search,
                                                 .font = ui_theme::FontRole::Body,
                                                 .scale = context.scale}));
    if (context.desc.interactionEnabled && field.input.edited &&
        search != context.desc.model.search) {
        context.result.intents.emplace_back(SetOutputLogSearchIntent{.search = std::move(search)});
    }
    return Result<void>::Ok();
}
struct ToolLayout {
    Rect chrome{};
    std::array<Rect, 10> items{};
};

[[nodiscard]] auto LayoutTools(DrawContext& context, Rect surface) -> ToolLayout {
    const float pad = Scaled(context, 7.0F);
    const float gap = Scaled(context, kControlGap);
    const float height = Scaled(context, kControlHeight);
    float x = surface.x + pad;
    float y = surface.y + pad;
    const float right = std::max(x, surface.x + surface.width - pad);
    const std::array widths{134.0F,
                            kSeverityControls[0].width,
                            kSeverityControls[1].width,
                            kSeverityControls[2].width,
                            kSeverityControls[3].width,
                            71.0F,
                            49.0F,
                            83.0F,
                            50.0F,
                            136.0F};
    ToolLayout layout;
    for (std::size_t i = 0; i < widths.size(); ++i) {
        const float width = std::min(Scaled(context, widths[i]), right - surface.x - pad);
        if (x > surface.x + pad && x + width > right) {
            x = surface.x + pad;
            y += height + gap;
        }
        layout.items[i] = {x, y, i + 1 == widths.size() ? right - x : width, height};
        x += width + gap;
    }
    layout.chrome = {surface.x, surface.y, surface.width, y + height + pad - surface.y};
    return layout;
}

[[nodiscard]] auto DrawTools(DrawContext& context, const ToolLayout& layout) -> Result<void> {
    const auto& model = context.desc.model;
    DUCT_TRY(editor_widgets::Toolbar(context.dguiContext, context.canvas,
                                     {.id = {.value = "editor.output_log.toolbar"},
                                      .rect = ToDguiRect(layout.chrome),
                                      .kind = editor_widgets::ToolbarKind::OutputLog,
                                      .scale = context.scale})
                 .Map([](auto) {}));
    std::vector<editor_widgets::SelectOptionDesc> channels;
    channels.reserve(model.channels.size());
    for (const auto& channel : model.channels)
        channels.push_back({.id = {.value = channel.stableId}, .label = channel.label});
    DUCT_TRY_ASSIGN(auto channel,
                    editor_widgets::Select(context.dguiContext, context.canvas,
                                           {.id = {.value = "editor.output_log.channel"},
                                            .rect = ToDguiRect(layout.items[0]),
                                            .options = channels,
                                            .selectedOption = {.value = model.activeChannelId},
                                            .fontRole = ui_theme::FontRole::Body,
                                            .disabled = !context.desc.interactionEnabled}));
    if (channel.committedOption)
        context.result.intents.emplace_back(
            SetOutputLogChannelIntent{.stableId = std::string(channel.committedOption->value)});

    auto& intents = context.result.intents;
    for (std::size_t i = 0; i < kSeverityControls.size(); ++i) {
        const auto severity = kSeverityControls[i].severity;
        DUCT_TRY_ASSIGN(const bool clicked,
                        DrawAction(context, "editor.output_log.severity." + std::to_string(i),
                                   layout.items[i + 1],
                                   detail::OutputLogSeverityControlLabel(severity, model.counts),
                                   model.severities[i], SeverityColor(context, severity)));
        if (clicked)
            intents.emplace_back(SetOutputLogSeverityIntent{severity, !model.severities[i]});
    }
    DUCT_TRY_ASSIGN(const bool collapse, DrawAction(context, "editor.output_log.collapse",
                                                    layout.items[5], "Collapse", model.collapse));
    if (collapse)
        intents.emplace_back(SetOutputLogCollapseIntent{!model.collapse});
    DUCT_TRY_ASSIGN(const bool pause, DrawAction(context, "editor.output_log.pause",
                                                 layout.items[6], "Pause", model.paused));
    if (pause)
        intents.emplace_back(SetOutputLogPausedIntent{.paused = !model.paused});
    DUCT_TRY_ASSIGN(const bool follow,
                    DrawAction(context, "editor.output_log.auto_scroll", layout.items[7],
                               "Auto-scroll", model.autoScroll));
    if (follow)
        intents.emplace_back(SetOutputLogAutoScrollIntent{.autoScroll = !model.autoScroll});
    DUCT_TRY_ASSIGN(const bool clear,
                    DrawAction(context, "editor.output_log.clear", layout.items[8], "Clear"));
    if (clear)
        intents.emplace_back(ClearOutputLogIntent{});
    return DrawSearch(context, layout.items[9]);
}

[[nodiscard]] auto DrawEntry(DrawContext& context, const OutputLogEntryModel& entry, Rect row,
                             Rect body, std::size_t index) -> Result<dgui::InteractionResult> {
    const std::string id = "editor.output_log.row." + std::string(entry.stableId);
    const bool selected = entry.stableId == context.desc.model.selectedEntryId;
    const Rect hit{row.x, std::max(row.y, body.y), row.width,
                   std::min(Max(row).y, Max(body).y) - std::max(row.y, body.y)};
    DUCT_TRY_ASSIGN(auto result,
                    editor_widgets::Row(context.dguiContext, context.canvas,
                                        {.id = {.value = id},
                                         .rect = ToDguiRect(row),
                                         .primaryActionRect = ToDguiRect(hit),
                                         .kind = editor_widgets::RowKind::Log,
                                         .selected = selected,
                                         .interactionEnabled = context.desc.interactionEnabled,
                                         .alternate = index % 2 == 1,
                                         .alternateFillAlpha = 80,
                                         .hoverFillAlpha = 110,
                                         .scale = context.scale}));
    const auto severity = SeverityColor(context, entry.severity);
    DUCT_TRY(Fill(context,
                  {row.x + Scaled(context, 1.0F), row.y + Scaled(context, 6.0F),
                   Scaled(context, 2.0F), Scaled(context, 15.0F)},
                  severity, Scaled(context, 1.0F)));
    auto cells = Columns(context, row);
    const auto& fonts = context.desc.fonts;
    const auto& style = context.desc.style;
    DUCT_TRY(DrawCell(context, fonts.body, cells[0], entry.time, style.textMuted));
    DUCT_TRY(
        DrawCell(context, fonts.body, cells[1], OutputLogSeverityLabel(entry.severity), severity));
    bool shortChannel = false;
    DUCT_TRY(DrawCell(context, fonts.body, cells[2], entry.channelLabel, style.textSecondary, 8.0F,
                      &shortChannel));

    if (entry.repeatCount > 1) {
        const auto count = "\xc3\x97" + std::to_string(entry.repeatCount);
        DUCT_TRY_ASSIGN(auto size, Measure(context, fonts.annotation, count));
        const float width = size.x + Scaled(context, 14.0F);
        const float height = Scaled(context, 19.0F);
        if (cells[3].width >= width + Scaled(context, 8.0F)) {
            const Rect badge{Max(cells[3]).x - width - Scaled(context, 5.0F),
                             row.y + (row.height - height) * 0.5F, width, height};
            DUCT_TRY(Fill(context, badge, style.raised, Scaled(context, 3.0F)));
            DUCT_TRY(DrawCell(context, fonts.annotation, badge, count, style.text, 6.0F));
            cells[3].width -= width + Scaled(context, 6.0F);
        }
    }
    DUCT_TRY(DrawCell(context, fonts.body, cells[3],
                      detail::OutputLogCollapsedMessage(entry.message),
                      selected ? style.text : style.textSecondary));
    if (shortChannel && result.interaction.hovered &&
        Contains(cells[2], context.desc.input.pointerPosition)) {
        DUCT_TRY_ASSIGN(const bool ready,
                        editor_widgets::TooltipReady(context.dguiContext, {.value = id}, true));
        if (ready) {
            const auto host = context.canvas.WindowPosition();
            const auto size = context.canvas.WindowSize();
            DUCT_TRY(editor_widgets::DrawStandardTooltip(
                context.dguiContext, context.canvas,
                {.title = entry.channelLabel, .wrapTitle = true}, ToDguiRect(cells[2]),
                {host, {host.x + size.x, host.y + size.y}}, context.scale));
        }
    }
    return Result<dgui::InteractionResult>::Ok(result.interaction);
}

[[nodiscard]] auto DetailHeight(float available, float rowHeight, float scale) -> float {
    const float listHeight = std::clamp(available - 84.0F * scale, rowHeight, 2.0F * rowHeight);
    const float detailHeight = std::min(available - listHeight, 120.0F * scale);
    return detailHeight >= 53.0F * scale ? detailHeight : 0.0F;
}

void KeepSelectedRowVisible(DrawContext& context, std::size_t index, float rowHeight,
                            float nextListHeight, float scroll) {
    if (nextListHeight < rowHeight)
        return;
    const auto& model = context.desc.model;
    const float maximum =
        std::max(0.0F, static_cast<float>(model.entries.size()) * rowHeight - nextListHeight);
    const float next = model.autoScroll ? maximum : std::min(scroll, maximum);
    const float top = static_cast<float>(index) * rowHeight;
    const float bottom = top + rowHeight;
    if (top >= next && bottom <= next + nextListHeight)
        return;
    const float offset = std::clamp(top < next ? top : bottom - nextListHeight, 0.0F, maximum);
    context.result.intents.emplace_back(
        SetOutputLogScrollIntent{.offset = offset / context.scale.Value()});
    if (model.autoScroll)
        context.result.intents.emplace_back(SetOutputLogAutoScrollIntent{false});
}

[[nodiscard]] auto DrawScrollBar(DrawContext& context, Rect region, float gutter, float content,
                                 float scroll, bool detail) -> Result<void> {
    DUCT_TRY_ASSIGN(
        auto bar,
        editor_widgets::Scrollbar(
            context.dguiContext, context.canvas,
            {.id = {.value = detail ? "editor.output_log.detail.scrollbar"
                                    : "editor.output_log.scrollbar"},
             .rect = ToDguiRect({Max(region).x - gutter, region.y, gutter, region.height}),
             .kind = editor_widgets::ScrollbarKind::WorkTray,
             .contentHeight = content,
             .offset = scroll,
             .dragDeltaY = context.desc.input.pointerDelta.y,
             .scale = context.scale,
             .interactionEnabled = context.desc.interactionEnabled}));
    if (bar.offsetChanged) {
        context.result.intents.emplace_back(SetOutputLogScrollIntent{
            .offset = bar.offset / context.scale.Value(), .detail = detail});
        if (!detail && context.desc.model.autoScroll)
            context.result.intents.emplace_back(SetOutputLogAutoScrollIntent{false});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawDetails(DrawContext& context, const OutputLogEntryModel& entry, Rect region)
    -> Result<void> {
    const auto& style = context.desc.style;
    const auto& fonts = context.desc.fonts;
    const float scale = context.scale.Value();
    auto& intents = context.result.intents;
    DUCT_TRY(Fill(context, region, style.panel));
    DUCT_TRY(HorizontalLine(context, region.x, Max(region).x, region.y, style.divider));

    const float header = 31.0F * scale;
    const Rect copy{Max(region).x - 53.0F * scale, region.y + 2.0F * scale, 47.0F * scale,
                    header - 4.0F * scale};
    const Rect close{copy.x - 50.0F * scale, copy.y, 50.0F * scale, copy.height};
    DUCT_TRY_ASSIGN(const bool copied,
                    DrawAction(context, "editor.output_log.detail.copy", copy, "Copy"));
    if (copied)
        intents.emplace_back(
            CopyOutputLogIntent{OutputLogCopy::FullEntry, std::string(entry.stableId)});
    DUCT_TRY_ASSIGN(const bool closed,
                    DrawAction(context, "editor.output_log.detail.close", close, "Close"));
    if (closed)
        intents.emplace_back(SelectOutputLogEntryIntent{});
    float actionLeft = close.x;
    if (entry.action != OutputLogEntryAction::None && close.x >= region.x + 98.0F * scale) {
        const Rect action{close.x - 98.0F * scale, copy.y, 98.0F * scale, copy.height};
        DUCT_TRY_ASSIGN(const bool invoked,
                        DrawAction(context, "editor.output_log.detail.action", action,
                                   entry.action == OutputLogEntryAction::OpenSource
                                       ? "Open Source"
                                       : "Locate Asset"));
        if (invoked)
            intents.emplace_back(
                RequestOutputLogEntryActionIntent{std::string(entry.stableId), entry.action});
        actionLeft = action.x;
    }

    const auto meta =
        std::string(entry.time) + "   " + std::string(OutputLogSeverityLabel(entry.severity)) +
        "   " + std::string(entry.channelLabel) +
        (entry.repeatCount > 1 ? "   ·   " + std::to_string(entry.repeatCount) + " occurrences"
                               : "");
    bool metaElided = false;
    DUCT_TRY(DrawCell(context, fonts.annotation,
                      {region.x, region.y, actionLeft - region.x, header}, meta,
                      SeverityColor(context, entry.severity), 8.0F, &metaElided));

    const Rect viewport{region.x, region.y + header, region.width, region.height - header};
    const float pad = 8.0F * scale;
    std::string complete(entry.message);
    if (metaElided)
        complete += "\n\n" + meta;
    if (!entry.detail.empty())
        complete.append("\n\n").append(entry.detail);
    DUCT_TRY_ASSIGN(auto wrapping,
                    context.canvas.WrapText(fonts.body, complete,
                                            std::max(1.0F, region.width - 32.0F * scale)));
    DUCT_TRY_ASSIGN(auto size, Measure(context, fonts.body, wrapping));
    const float content = size.y + 2.0F * pad;
    DUCT_TRY_ASSIGN(auto metrics,
                    ComputeWorkTrayScrollMetrics(viewport.height, content, context.scale));
    const float scroll = std::min(context.desc.model.detailScroll * scale, metrics.maximumOffset);
    if (metrics.visible && context.desc.interactionEnabled &&
        Contains(viewport, context.desc.input.pointerPosition) &&
        context.desc.input.scrollDelta.y != 0.0F) {
        const auto offset = std::clamp(scroll - context.desc.input.scrollDelta.y * 36.0F * scale,
                                       0.0F, metrics.maximumOffset);
        intents.emplace_back(SetOutputLogScrollIntent{.offset = offset / scale, .detail = true});
    }
    DUCT_TRY(context.canvas.AddTextClipped(
        fonts.body, {viewport.x + pad, viewport.y + pad - scroll}, style.text, wrapping,
        Min(viewport), {Max(viewport).x - metrics.gutterWidth, Max(viewport).y}));
    if (metrics.visible)
        DUCT_TRY(DrawScrollBar(context, viewport, metrics.gutterWidth, content, scroll, true));
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawEntryMenu(DrawContext& context, const OutputLogEntryModel* entry, bool open)
    -> Result<void> {
    constexpr std::string_view popup = "editor.output_log.entry_menu";
    if (!entry)
        return dgui::ClosePopup(context.dguiContext, popup);
    if (!open) {
        DUCT_TRY_ASSIGN(const bool menuOpen, dgui::IsPopupOpen(context.dguiContext, popup));
        if (!menuOpen)
            return Result<void>::Ok();
    }
    constexpr std::array items{
        editor_widgets::CommandMenuItem{.id = "copy_message", .label = "Copy Message"},
        editor_widgets::CommandMenuItem{.id = "copy_entry", .label = "Copy Full Entry"},
        editor_widgets::CommandMenuItem{.id = "copy_visible", .label = "Copy All Visible"},
        editor_widgets::CommandMenuItem{.kind = editor_widgets::CommandMenuItemKind::Separator},
        editor_widgets::CommandMenuItem{.id = "filter_channel", .label = "Filter to Channel"},
        editor_widgets::CommandMenuItem{.id = "clear", .label = "Clear Log"}};
    DUCT_TRY_ASSIGN(auto menu, editor_widgets::CommandMenu(
                                   context.dguiContext, context.canvas,
                                   {.popupId = popup,
                                    .origin = context.desc.input.pointerPosition,
                                    .items = items,
                                    .openRequested = open,
                                    .interactionEnabled = context.desc.interactionEnabled}));
    if (!menu.activatedId)
        return Result<void>::Ok();
    auto& intents = context.result.intents;
    const auto id = *menu.activatedId;
    if (id == "copy_message")
        intents.emplace_back(
            CopyOutputLogIntent{OutputLogCopy::Message, std::string(entry->stableId)});
    else if (id == "copy_entry")
        intents.emplace_back(
            CopyOutputLogIntent{OutputLogCopy::FullEntry, std::string(entry->stableId)});
    else if (id == "copy_visible")
        intents.emplace_back(CopyOutputLogIntent{OutputLogCopy::AllVisible});
    else if (id == "filter_channel")
        intents.emplace_back(SetOutputLogChannelIntent{std::string(entry->channelId)});
    else if (id == "clear")
        intents.emplace_back(ClearOutputLogIntent{});
    return Result<void>::Ok();
}

[[nodiscard]] auto IsValidAction(OutputLogEntryAction action) noexcept -> bool {
    return action == OutputLogEntryAction::None || action == OutputLogEntryAction::OpenSource ||
           action == OutputLogEntryAction::LocateAsset;
}
[[nodiscard]] auto IsValidFont(const ui_theme::FontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

} // namespace

auto IsValidOutputLogSeverity(OutputLogSeverity severity) noexcept -> bool {
    return severity == OutputLogSeverity::Error || severity == OutputLogSeverity::Warning ||
           severity == OutputLogSeverity::Info || severity == OutputLogSeverity::Debug;
}

auto OutputLogSeverityLabel(OutputLogSeverity severity) noexcept -> std::string_view {
    switch (severity) {
    case OutputLogSeverity::Error:
        return "ERROR";
    case OutputLogSeverity::Warning:
        return "WARN";
    case OutputLogSeverity::Info:
        return "INFO";
    case OutputLogSeverity::Debug:
        return "DEBUG";
    }
    return {};
}

auto ValidateOutputLogModel(const OutputLogModel& model) -> Result<void> {
    if (model.channels.empty() || !std::isfinite(model.scroll) || model.scroll < 0.0F ||
        !std::isfinite(model.detailScroll) || model.detailScroll < 0.0F)
        return Result<void>::Err(ErrorCode::InvalidData, "Output Log model is incomplete",
                                 ErrorSubsystem::Editor);
    std::unordered_map<std::string_view, bool> channels;
    channels.reserve(model.channels.size());
    std::size_t aggregateCount = 0;
    for (const auto& channel : model.channels) {
        if (channel.stableId.empty() || channel.label.empty() ||
            !channels.try_emplace(channel.stableId, channel.allChannels).second)
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Output Log channels require unique IDs and labels",
                                     ErrorSubsystem::Editor);
        aggregateCount += channel.allChannels ? 1U : 0U;
    }
    if (!channels.contains(model.activeChannelId) || aggregateCount > 1)
        return Result<void>::Err(ErrorCode::InvalidData, "Output Log channel selection is invalid",
                                 ErrorSubsystem::Editor);

    std::unordered_set<std::string_view> ids;
    ids.reserve(model.entries.size());
    bool selected = model.selectedEntryId.empty();
    bool opened = model.openedEntryId.empty();
    for (const auto& entry : model.entries) {
        const auto channel = channels.find(entry.channelId);
        if (entry.stableId.empty() || entry.time.empty() || entry.channelLabel.empty() ||
            entry.message.empty() || channel == channels.end() || channel->second ||
            !IsValidOutputLogSeverity(entry.severity) || !IsValidAction(entry.action) ||
            entry.repeatCount == 0 ||
            (entry.action == OutputLogEntryAction::OpenSource && entry.detail.empty()))
            return Result<void>::Err(ErrorCode::InvalidData, "Output Log entry is invalid",
                                     ErrorSubsystem::Editor);
        if (!ids.insert(entry.stableId).second)
            return Result<void>::Err(ErrorCode::InvalidData, "Output Log entry IDs must be unique",
                                     ErrorSubsystem::Editor);
        selected |= entry.stableId == model.selectedEntryId;
        opened |=
            entry.stableId == model.openedEntryId && entry.action != OutputLogEntryAction::None;
    }
    if (!selected || !opened)
        return Result<void>::Err(ErrorCode::InvalidData, "Output Log entry selection is invalid",
                                 ErrorSubsystem::Editor);
    return Result<void>::Ok();
}

auto DrawOutputLog(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                   const OutputLogDesc& desc) -> Result<OutputLogResult> {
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
        return Result<OutputLogResult>::Ok(OutputLogResult{});
    }
    DUCT_TRY(ValidateOutputLogModel(desc.model));
    if (!IsValidFont(desc.fonts.body) || !IsValidFont(desc.fonts.annotation)) {
        return Result<OutputLogResult>::Err(ErrorCode::InvalidData,
                                            "Output Log requires valid geometry, fonts, and scale",
                                            ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(const auto info, dguiContext.ResolveColor(ui_theme::ColorRole::Info));
    DrawContext context{.canvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = desc,
                        .scale = layoutScale,
                        .info = info,
                        .result = {}};
    const Rect surface = ToRect(desc.rect);
    const auto layout = LayoutTools(context, surface);
    const Rect status{surface.x, Max(surface).y - kStatusHeight * scale, surface.width,
                      kStatusHeight * scale};
    const Rect columns{surface.x, Max(layout.chrome).y, surface.width, kColumnsHeight * scale};
    if (surface.width < 110.0F * scale || status.y <= Max(columns).y)
        return Result<OutputLogResult>::Ok({});

    const auto selected = std::ranges::find(desc.model.entries, desc.model.selectedEntryId,
                                            &OutputLogEntryModel::stableId);
    const float available = status.y - Max(columns).y;
    const float rowHeight = detail::kOutputLogRowHeight * scale;
    const float detailHeight = DetailHeight(available, rowHeight, scale);
    const float split = selected == desc.model.entries.end() ? 0.0F : detailHeight;
    const Rect body{surface.x, Max(columns).y, surface.width, available - split};
    const Rect details{surface.x, Max(body).y, surface.width, split};
    const float contentHeight = static_cast<float>(desc.model.entries.size()) * rowHeight;
    DUCT_TRY_ASSIGN(auto metrics,
                    ComputeWorkTrayScrollMetrics(body.height, contentHeight, layoutScale));
    const float scroll = desc.model.autoScroll
                             ? metrics.maximumOffset
                             : std::min(desc.model.scroll * scale, metrics.maximumOffset);
    // Reserve the same lane even when the scrollbar is hidden, so columns do not jump.
    DUCT_TRY_ASSIGN(auto gutterMetrics,
                    ComputeWorkTrayScrollMetrics(body.height, body.height + 1.0F, layoutScale));
    const float gutter = gutterMetrics.gutterWidth;
    DUCT_TRY(DrawTools(context, layout));
    DUCT_TRY(DrawColumnHeader(context, columns));
    const auto headers =
        Columns(context, {columns.x, columns.y, columns.width - gutter, columns.height});
    constexpr std::array headerNames{"TIME", "SEVERITY", "CHANNEL", "MESSAGE"};
    for (std::size_t i = 0; i < headers.size(); ++i)
        DUCT_TRY(DrawCell(context, desc.fonts.annotation, headers[i], headerNames[i],
                          desc.style.textMuted));
    DUCT_TRY(Fill(context, body, desc.style.canvas));
    DUCT_TRY(Fill(context, status, desc.style.panel));

    if (metrics.visible && desc.interactionEnabled && Contains(body, desc.input.pointerPosition) &&
        desc.input.scrollDelta.y != 0.0F) {
        const float offset = std::clamp(scroll - desc.input.scrollDelta.y * 36.0F * scale, 0.0F,
                                        metrics.maximumOffset);
        context.result.intents.emplace_back(SetOutputLogScrollIntent{.offset = offset / scale});
        if (desc.model.autoScroll)
            context.result.intents.emplace_back(SetOutputLogAutoScrollIntent{false});
    }

    const OutputLogEntryModel* rightClicked = nullptr;
    DUCT_TRY_ASSIGN(auto clip, canvas.BeginClipScope({.min = Min(body), .max = Max(body)}));
    const auto visible = detail::ResolveOutputLogVisibleRowWindow(desc.model.entries.size(),
                                                                  rowHeight, scroll, body.height);
    for (std::size_t i = visible.first; i < visible.last; ++i) {
        const Rect row{body.x, body.y + static_cast<float>(i) * rowHeight - scroll,
                       body.width - gutter, rowHeight};
        if (Max(row).y <= body.y || row.y >= Max(body).y)
            continue;
        const auto& entry = desc.model.entries[i];
        DUCT_TRY_ASSIGN(const auto hit, DrawEntry(context, entry, row, body, i));
        if (hit.contextPressed)
            rightClicked = &entry;
        if (hit.pressed || hit.contextPressed) {
            const bool openDetails =
                hit.contextPressed || entry.stableId != desc.model.selectedEntryId;
            context.result.intents.emplace_back(SelectOutputLogEntryIntent{
                .stableId = openDetails ? std::string(entry.stableId) : std::string{}});
            if (openDetails)
                KeepSelectedRowVisible(context, i, rowHeight, available - detailHeight, scroll);
        }
    }
    if (desc.model.entries.empty()) {
        DUCT_TRY(DrawCell(
            context, desc.fonts.body, {body.x, body.y, body.width - gutter, rowHeight},
            desc.model.cleared ? "Output Log cleared" : "No logs match the current filters",
            desc.style.textMuted));
    }
    DUCT_TRY(clip.End());

    if (metrics.visible)
        DUCT_TRY(DrawScrollBar(context, body, gutter, contentHeight, scroll, false));
    if (split > 0.0F)
        DUCT_TRY(DrawDetails(context, *selected, details));

    DUCT_TRY(HorizontalLine(context, status.x, Max(status).x, status.y,
                            dgui::WithAlpha(desc.style.divider, 145)));
    const auto& counts = desc.model.counts;
    const std::string summary = "Showing " + std::to_string(desc.model.entries.size()) + " (" +
                                std::to_string(counts.messages) + " total)   ·   " +
                                std::to_string(counts.errors) + " errors   ·   " +
                                std::to_string(counts.warnings) + " warnings";
    DUCT_TRY(DrawCell(context, desc.fonts.annotation, status, summary, desc.style.textSecondary));
    const auto* entry = rightClicked                           ? rightClicked
                        : selected != desc.model.entries.end() ? &*selected
                                                               : nullptr;
    DUCT_TRY(DrawEntryMenu(context, entry, rightClicked != nullptr));
    return Result<OutputLogResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
