#include "engine/ui/editor_surfaces/editor_console_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"
#include "engine/ui/editor_widgets/duct_scrollbar.h"
#include "engine/ui/editor_widgets/duct_search_field.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <unordered_set>
#include <utility>

namespace duct::editor {
namespace {

using Scope = ConsolePaneScope;
using Level = ConsolePaneLevel;
using Role = ui_theme::EditorIconRole;
using Rect = dgui::Rect;

struct Drawing {
    dgui::Canvas& canvas;
    const dgui::Context& native;
    const ConsoleDesc& desc;
    ui_runtime::LayoutScale scale;
    ConsoleResult result;

    [[nodiscard]] auto Px(float value) const noexcept -> float { return value * scale.Value(); }

    template <typename Intent> void Emit(Intent intent) {
        result.intents.emplace_back(std::move(intent));
    }

    [[nodiscard]] auto Hit(std::string_view id, Rect rect, bool enabled = true)
        -> Result<dgui::InteractionResult> {
        return canvas.HitTarget(
            {.id = {.value = id}, .rect = rect, .disabled = !enabled || !desc.interactionEnabled});
    }
};

auto Box(float x, float y, float width, float height) -> Rect {
    return {{x, y}, {x + width, y + height}};
}

auto Contains(Rect rect, dgui::Vec2 point) -> bool {
    return point.x >= rect.min.x && point.x < rect.max.x && point.y >= rect.min.y &&
           point.y < rect.max.y;
}

auto Lower(char c) -> char {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

auto Find(std::string_view text, std::string_view query, std::size_t start = 0) -> std::size_t {
    const auto at =
        std::search(text.begin() + static_cast<std::ptrdiff_t>(start), text.end(), query.begin(),
                    query.end(), [](char a, char b) { return Lower(a) == Lower(b); });
    return at == text.end() ? std::string_view::npos : static_cast<std::size_t>(at - text.begin());
}

auto Query(std::string_view text) -> std::string_view {
    constexpr std::string_view whitespace = " \t\r\n\v\f";
    const auto start = text.find_first_not_of(whitespace);
    return start == std::string_view::npos
               ? std::string_view{}
               : text.substr(start, text.find_last_not_of(whitespace) - start + 1);
}

auto CenterText(dgui::Canvas& canvas, const ui_theme::FontBinding& font, Rect rect,
                std::string_view text, dgui::Color color) -> Result<void> {
    DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, text));
    return canvas.AddTextClipped(font, dgui::CenterInRect(rect, size).min, color, text, rect.min,
                                 rect.max);
}

auto InlineText(Drawing& d, dgui::Canvas& canvas, const ui_theme::FontBinding& font, Rect rect,
                std::string_view text, dgui::Color color, std::string_view query = {},
                std::span<const std::size_t> matches = {}, float shift = 0) -> Result<void> {
    const auto y = rect.min.y + (rect.Height() - font.sizePx) * .5F;
    const auto x = rect.min.x - shift;
    DUCT_TRY(canvas.AddTextClipped(font, {x, y}, color, text, rect.min, rect.max));
    const auto highlight = [&](std::size_t start, std::size_t end) -> Result<void> {
        DUCT_TRY_ASSIGN(auto prefix, canvas.MeasureText(font, text.substr(0, start)));
        const auto marked = text.substr(start, end - start);
        DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, marked));
        const float left = x + prefix.x;
        const float lo = std::max(left, rect.min.x), hi = std::min(left + size.x, rect.max.x);
        if (hi <= lo)
            return Result<void>::Ok();
        DUCT_TRY(canvas.AddRectFilled({lo, y}, {hi, y + font.sizePx},
                                      dgui::WithAlpha(d.desc.style.text, 34), d.Px(2)));
        return canvas.AddTextClipped(font, {left, y}, d.desc.style.text, marked, rect.min,
                                     rect.max);
    };
    if (!query.empty()) {
        for (auto start = Find(text, query); start != std::string_view::npos;) {
            const auto end = start + query.size();
            DUCT_TRY(highlight(start, end));
            start = Find(text, query, end);
        }
    }
    for (std::size_t i = 0; i < matches.size() && matches[i] < text.size();) {
        const auto start = matches[i++];
        auto end = start + 1;
        while (i < matches.size() && matches[i] == end) {
            ++i;
            ++end;
        }
        // Byte indices may describe a partial UTF-8 match. Draw whole glyphs only.
        while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xc0U) == 0x80U)
            ++end;
        if ((static_cast<unsigned char>(text[start]) & 0xc0U) != 0x80U)
            DUCT_TRY(highlight(start, end));
    }
    return Result<void>::Ok();
}

auto IconButton(Drawing& d, Rect rect, std::string_view id, Role icon) -> Result<bool> {
    DUCT_TRY_ASSIGN(const auto hit, d.Hit(id, rect));
    if (hit.hovered)
        DUCT_TRY(d.canvas.AddRectFilled(rect.min, rect.max, d.desc.style.raisedHover, d.Px(3)));
    const auto at = dgui::CenterInRect(rect, {d.Px(12), d.Px(12)});
    DUCT_TRY(d.canvas.AddIcon(icon, at.min, at.max,
                              hit.hovered ? d.desc.style.text : d.desc.style.textMuted));
    return Result<bool>::Ok(hit.pressed);
}

auto Tool(Drawing& d, Rect rect, std::string_view id, std::string_view text, bool selected = false,
          bool enabled = true) -> Result<bool> {
    DUCT_TRY_ASSIGN(
        const auto result,
        editor_widgets::Button(d.native, d.canvas,
                               {.id = {.value = id},
                                .rect = rect,
                                .kind = editor_widgets::ButtonKind::ConsoleToolbar,
                                .semantics = {.role = editor_widgets::ActionRole::Utility},
                                .label = text,
                                .fontRole = ui_theme::FontRole::Body,
                                .selected = selected,
                                .disabled = !enabled || !d.desc.interactionEnabled,
                                .scale = d.scale}));
    return Result<bool>::Ok(result.clicked);
}

constexpr std::array kScopes{Scope::All, Scope::Scene, Scope::Render, Scope::Editor};
constexpr std::array<std::string_view, 4> kScopeLabels{"All", "Scene", "Render", "Editor"};

auto ScopeLabel(Scope scope) -> std::string_view {
    const auto found = std::ranges::find(kScopes, scope);
    return found == kScopes.end() ? std::string_view{}
                                  : kScopeLabels[static_cast<std::size_t>(found - kScopes.begin())];
}

auto InScope(const ConsoleModel& model, const ConsoleTranscriptEntryModel& row) -> bool {
    return model.scope == Scope::All || model.scope == row.scope;
}

auto DrawToolbar(Drawing& d, Rect bar) -> Result<void> {
    const auto& model = d.desc.model;
    const auto& style = d.desc.style;
    DUCT_TRY(d.canvas.AddRectFilled(bar.min, bar.max, style.panel));
    DUCT_TRY(d.canvas.AddLine({bar.min.x, bar.max.y}, {bar.max.x, bar.max.y}, style.divider));
    const auto y = bar.min.y + d.Px(4);
    float x = bar.min.x + d.Px(8);
    constexpr std::array widths{29.0F, 38.0F, 43.0F, 39.0F};
    DUCT_TRY(d.canvas.AddRectFilled({x - d.Px(1), y}, {x + d.Px(150), y + d.Px(22)}, style.inset,
                                    d.Px(3)));
    for (std::size_t i = 0; i < kScopes.size(); ++i) {
        const auto rect = Box(x, y, d.Px(widths[i]), d.Px(22));
        DUCT_TRY_ASSIGN(auto clicked,
                        Tool(d, rect,
                             std::string("editor.console.scope.") + std::string(kScopeLabels[i]),
                             kScopeLabels[i], model.scope == kScopes[i]));
        if (clicked)
            d.Emit(SetConsoleScopeIntent{kScopes[i]});
        x = rect.max.x;
    }
    x += d.Px(7);
    const auto count = std::ranges::count_if(model.transcript, [&](const auto& row) {
        return InScope(model, row) && row.level == Level::Error;
    });
    if (count > 0) {
        const auto label = std::format("{} Err", count);
        DUCT_TRY_ASSIGN(auto size, d.canvas.MeasureText(d.desc.fonts.annotation, label));
        const auto rect = Box(x, y, size.x + d.Px(20), d.Px(22));
        DUCT_TRY_ASSIGN(auto hit, d.Hit("editor.console.errors", rect));
        if (hit.hovered || model.errorsOnly)
            DUCT_TRY(d.canvas.AddRectFilled(rect.min, rect.max, style.raisedHover, d.Px(3)));
        DUCT_TRY(d.canvas.AddCircleFilled({x + d.Px(6), y + d.Px(11)}, d.Px(2.5F), style.error));
        DUCT_TRY(InlineText(d, d.canvas, d.desc.fonts.annotation,
                            Box(x + d.Px(13), y, size.x + d.Px(4), d.Px(22)), label, style.error));
        if (hit.pressed)
            d.Emit(ToggleConsoleErrorsIntent{});
        x = rect.max.x + d.Px(2);
    }
    DUCT_TRY_ASSIGN(auto wrap, Tool(d, Box(x, y, d.Px(40), d.Px(22)), "editor.console.wrap", "Wrap",
                                    model.wrap));
    if (wrap)
        d.Emit(SetConsoleWrapIntent{!model.wrap});
    x += d.Px(40);
    DUCT_TRY_ASSIGN(auto clear, Tool(d, Box(x, y, d.Px(40), d.Px(22)), "editor.console.clear",
                                     "Clear", false, !model.transcript.empty()));
    if (clear)
        d.Emit(ClearConsoleIntent{});
    const float searchWidth =
        std::min(d.Px(235), std::min(bar.Width() * .23F, bar.max.x - x - d.Px(49)));
    if (searchWidth < d.Px(45))
        return Result<void>::Ok();
    const auto searchRect = Box(bar.max.x - searchWidth - d.Px(8), y, searchWidth, d.Px(22));
    std::string search(model.search);
    DUCT_TRY_ASSIGN(auto field, editor_widgets::SearchField(
                                    d.native, d.canvas,
                                    {.id = {.value = "editor.console.search"},
                                     .rect = searchRect,
                                     .kind = editor_widgets::SearchFieldKind::WorkTray,
                                     .placeholder = "Search output...",
                                     .value = &search,
                                     .font = ui_theme::FontRole::Body,
                                     .scale = d.scale,
                                     .trailingWidth = search.empty() ? 0.0F : d.Px(18)}));
    if (d.desc.interactionEnabled && field.input.edited)
        d.Emit(SetConsoleSearchIntent{std::move(search)});
    if (!model.search.empty()) {
        DUCT_TRY_ASSIGN(auto cleared,
                        IconButton(d, Box(searchRect.max.x - d.Px(18), y, d.Px(18), d.Px(22)),
                                   "editor.console.search.clear", Role::ChromeClose));
        if (cleared)
            d.Emit(SetConsoleSearchIntent{});
    }
    return Result<void>::Ok();
}

auto Lines(std::string_view text) -> std::vector<std::string_view> {
    std::vector<std::string_view> lines;
    for (;;) {
        const auto end = text.find('\n');
        lines.push_back(text.substr(0, end));
        if (end == std::string_view::npos)
            return lines;
        text.remove_prefix(end + 1);
    }
}

struct RecordLayout {
    const ConsoleTranscriptEntryModel* row;
    std::string text;
    std::size_t lines = 0;
    bool expanded = false;
    float height = 0;
};

auto TextColor(const WorkTrayStyle& style, Level level) -> dgui::Color {
    switch (level) {
    case Level::Success:
        return style.success;
    case Level::Warning:
        return style.warning;
    case Level::Error:
        return style.error;
    default:
        return style.textSecondary;
    }
}

auto LayoutRecords(Drawing& d, float width, std::string_view query)
    -> Result<std::vector<RecordLayout>> {
    std::vector<RecordLayout> entries;
    const auto& model = d.desc.model;
    for (const auto& row : model.transcript) {
        if (!InScope(model, row) || (model.errorsOnly && row.level != Level::Error))
            continue;
        if (!query.empty() && Find(row.command, query) == std::string_view::npos &&
            Find(row.output, query) == std::string_view::npos &&
            Find(row.suggestion, query) == std::string_view::npos)
            continue;
        const auto lines = Lines(row.output);
        const bool folded = lines.size() > 10;
        const bool expanded =
            row.expanded || (folded && !row.searchCollapsed && !query.empty() &&
                             std::ranges::any_of(std::span{lines}.subspan(8), [&](auto line) {
                                 return Find(line, query) != std::string_view::npos;
                             }));
        auto display = row.output;
        if (folded && !expanded)
            display =
                display.substr(0, static_cast<std::size_t>(lines[8].data() - display.data() - 1));
        std::string text;
        if (model.wrap) {
            DUCT_TRY_ASSIGN(text, d.canvas.WrapText(d.desc.fonts.mono, display,
                                                    std::max(d.Px(1), width - d.Px(34))));
        } else {
            text = display;
        }
        const auto lineCount = Lines(text).size();
        const float height = d.Px(27 + 15 * static_cast<float>(lineCount) + (folded ? 20 : 0) +
                                  (!row.suggestion.empty() ? 20 : 0) + (!model.wrap ? 5 : 0));
        entries.push_back({&row, std::move(text), lines.size(), expanded, height});
    }
    return Result<std::vector<RecordLayout>>::Ok(std::move(entries));
}

struct MenuTarget {
    std::uint64_t id = 0;
    std::optional<dgui::Vec2> origin;
};

auto DrawRecord(Drawing& d, const RecordLayout& layout, Rect rect, std::string_view query,
                MenuTarget& menu) -> Result<void> {
    const auto& row = *layout.row;
    const auto& model = d.desc.model;
    const auto& style = d.desc.style;
    const auto& input = d.desc.input;
    const auto& mono = d.desc.fonts.mono;
    const auto id = "editor.console.entry." + std::to_string(row.id);
    const bool hovered = d.desc.interactionEnabled && !input.popupOpen &&
                         input.pointerPositionValid && input.pointerHoverAllowed &&
                         Contains(rect, input.pointerPosition) &&
                         Contains(d.desc.rect, input.pointerPosition);
    if (hovered && input.secondaryPointerPressed) {
        menu = {.id = row.id, .origin = input.pointerPosition};
        d.Emit(SelectConsoleEntryIntent{row.id});
    }
    const bool selected = model.selectedId == row.id;
    if (selected || hovered)
        DUCT_TRY(d.canvas.AddRectFilled(rect.min, rect.max,
                                        selected ? style.surfaceSelected : style.raised));
    if (row.level == Level::Warning || row.level == Level::Error)
        DUCT_TRY(d.canvas.AddRectFilled(rect.min, {rect.min.x + d.Px(2), rect.max.y},
                                        TextColor(style, row.level)));
    DUCT_TRY(d.canvas.AddLine({rect.min.x, rect.max.y}, {rect.max.x, rect.max.y}, style.divider));
    const auto y = rect.min.y;
    float x = rect.max.x - d.Px(7);
    bool acted = false;
    constexpr std::array actions{ConsoleRowAction::CopyAll, ConsoleRowAction::Fill,
                                 ConsoleRowAction::Run};
    constexpr std::array icons{Role::EditorAssetList, Role::EditorSelect, Role::EditorRedo};
    constexpr std::array<std::string_view, 3> actionNames{"copy", "fill", "rerun"};
    for (std::size_t i = 0; i < actions.size(); ++i) {
        x -= d.Px(20);
        if (hovered) {
            DUCT_TRY_ASSIGN(auto clicked,
                            IconButton(d, Box(x, y, d.Px(19), d.Px(21)),
                                       id + "." + std::string(actionNames[i]), icons[i]));
            if (clicked) {
                acted = true;
                d.Emit(ConsoleEntryActionIntent{row.id, actions[i]});
            }
        }
    }
    const auto scope = ScopeLabel(row.scope);
    const auto tag = Box(x - d.Px(47), y + d.Px(3), d.Px(42), d.Px(15));
    DUCT_TRY(d.canvas.AddRect(tag.min, tag.max, style.border, d.Px(2)));
    DUCT_TRY(CenterText(d.canvas, d.desc.fonts.annotation, tag, scope, style.textMuted));
    const auto stamp = std::format("{}   {:.2f} ms", row.time, row.durationMs);
    DUCT_TRY_ASSIGN(auto stampSize, d.canvas.MeasureText(d.desc.fonts.annotation, stamp));
    x = tag.min.x - d.Px(7) - stampSize.x;
    DUCT_TRY(InlineText(d, d.canvas, d.desc.fonts.annotation,
                        Box(x, y, stampSize.x + d.Px(1), d.Px(21)), stamp, style.textMuted));
    DUCT_TRY(CenterText(d.canvas, mono, Box(rect.min.x + d.Px(6), y, d.Px(12), d.Px(21)), ">",
                        style.accent));
    const float textX = rect.min.x + d.Px(23);
    const float textWidth = std::max(0.0F, rect.max.x - textX - d.Px(11));
    if (x > textX + d.Px(5)) {
        const auto commandRect = Box(textX, y, x - textX - d.Px(6), d.Px(21));
        DUCT_TRY_ASSIGN(auto clipped, d.canvas.ElideText(mono, row.command, commandRect.Width(),
                                                         dgui::TextElideMode::End));
        DUCT_TRY(InlineText(d, d.canvas, mono, commandRect, clipped.text, style.text, query));
    }
    float lineTop = y + d.Px(22), widest = 0;
    const auto lines = Lines(layout.text);
    if (!model.wrap) {
        for (const auto line : lines) {
            DUCT_TRY_ASSIGN(auto size, d.canvas.MeasureText(mono, line));
            widest = std::max(widest, size.x);
        }
    }
    const float overflow = std::max(0.0F, widest - textWidth);
    float offset = model.horizontalRow == row.id
                       ? std::min(overflow, model.horizontalScroll * d.scale.Value())
                       : 0;
    if (overflow > 0 && hovered) {
        const auto delta = input.scrollDelta.x + (input.shiftDown ? input.scrollDelta.y : 0);
        if (delta != 0) {
            offset = std::clamp(offset - delta * d.Px(35), 0.0F, overflow);
            d.Emit(SetConsoleHorizontalIntent{row.id, offset / d.scale.Value()});
        }
    }
    for (const auto line : lines) {
        if (textWidth > 0)
            DUCT_TRY(InlineText(d, d.canvas, mono, Box(textX, lineTop, textWidth, d.Px(15)), line,
                                TextColor(style, row.level), query, {}, offset));
        lineTop += d.Px(15);
    }
    if (!model.wrap) {
        if (overflow > 0 && textWidth > 0) {
            const auto rail = Box(textX, lineTop, textWidth, d.Px(4));
            const auto thumb = textWidth * textWidth / widest;
            const auto left = textX + (textWidth - thumb) * offset / overflow;
            DUCT_TRY(d.canvas.AddRectFilled(rail.min, rail.max, style.inset, d.Px(2)));
            DUCT_TRY(d.canvas.AddRectFilled({left, rail.min.y}, {left + thumb, rail.max.y},
                                            style.borderStrong, d.Px(2)));
            DUCT_TRY_ASSIGN(auto seek, d.Hit(id + ".horizontal", rail));
            if (seek.active || seek.pressed) {
                const auto ratio = std::clamp((input.pointerPosition.x - textX - thumb * .5F) /
                                                  (textWidth - thumb),
                                              0.0F, 1.0F);
                d.Emit(SetConsoleHorizontalIntent{row.id, ratio * overflow / d.scale.Value()});
                acted = true;
            }
        }
        lineTop += d.Px(5);
    }
    const auto link = [&](std::string_view suffix, std::string_view label, ConsoleRowAction action,
                          std::optional<Role> icon = {}) -> Result<void> {
        DUCT_TRY_ASSIGN(auto size, d.canvas.MeasureText(d.desc.fonts.annotation, label));
        const auto area =
            Box(textX, lineTop, std::min(textWidth, size.x + d.Px(icon ? 20.0F : 8.0F)), d.Px(19));
        if (area.Width() <= 0)
            return Result<void>::Ok();
        DUCT_TRY_ASSIGN(auto linkHit, d.Hit(id + "." + std::string(suffix), area));
        if (linkHit.hovered)
            DUCT_TRY(d.canvas.AddRectFilled(area.min, area.max, style.raisedHover, d.Px(3)));
        const auto color = linkHit.hovered ? style.text : style.textSecondary;
        auto textArea = area;
        if (icon) {
            const auto glyph = Box(area.min.x + d.Px(1), area.min.y + d.Px(5), d.Px(9), d.Px(9));
            DUCT_TRY(d.canvas.AddIcon(*icon, glyph.min, glyph.max, color));
            textArea.min.x += d.Px(12);
        }
        if (textArea.Width() > 0)
            DUCT_TRY(InlineText(d, d.canvas, d.desc.fonts.annotation, textArea, label, color));
        if (linkHit.pressed) {
            acted = true;
            d.Emit(ConsoleEntryActionIntent{row.id, action, !layout.expanded});
        }
        lineTop += d.Px(20);
        return Result<void>::Ok();
    };
    if (layout.lines > 10)
        DUCT_TRY(link("fold",
                      layout.expanded ? "Show fewer lines"
                                      : std::format("Show all {} lines", layout.lines),
                      ConsoleRowAction::Fold,
                      layout.expanded ? Role::EditorChevronDown : Role::EditorChevronRight));
    if (!row.suggestion.empty())
        DUCT_TRY(link("suggest", std::string("Did you mean: ") + std::string(row.suggestion),
                      ConsoleRowAction::Suggest));
    if (!acted) {
        DUCT_TRY_ASSIGN(auto hit, d.Hit(id, rect, hovered));
        if (hit.pressed)
            d.Emit(SelectConsoleEntryIntent{row.id});
    }
    return Result<void>::Ok();
}

auto DrawEntryMenu(Drawing& d, const MenuTarget& menu) -> Result<void> {
    using Item = editor_widgets::CommandMenuItem;
    constexpr std::array items{
        Item{.id = "rerun", .label = "Re-run"}, Item{.id = "fill", .label = "Fill Input"},
        Item{.id = "command", .label = "Copy Command"},
        Item{.id = "output", .label = "Copy Output"}, Item{.id = "all", .label = "Copy All"}};
    constexpr std::array actions{ConsoleRowAction::Run, ConsoleRowAction::Fill,
                                 ConsoleRowAction::CopyCommand, ConsoleRowAction::CopyOutput,
                                 ConsoleRowAction::CopyAll};
    DUCT_TRY_ASSIGN(auto drawn,
                    editor_widgets::CommandMenu(d.native, d.canvas,
                                                {.popupId = "editor.console.entry.menu",
                                                 .origin = menu.origin.value_or(dgui::Vec2{}),
                                                 .items = items,
                                                 .openRequested = menu.origin.has_value(),
                                                 .interactionEnabled = d.desc.interactionEnabled}));
    if (drawn.activatedId && menu.id != 0) {
        const auto selected = std::ranges::find(items, *drawn.activatedId, &Item::id);
        if (selected != items.end())
            d.Emit(ConsoleEntryActionIntent{
                menu.id, actions[static_cast<std::size_t>(selected - items.begin())]});
    }
    return Result<void>::Ok();
}

auto DrawEmpty(Drawing& d, Rect viewport) -> Result<void> {
    constexpr std::array<std::string_view, 4> chips{"help", "scene.stats", "render.info",
                                                    "cvar.list"};
    std::array<float, 4> widths{};
    float total = d.Px(15);
    for (std::size_t i = 0; i < chips.size(); ++i) {
        DUCT_TRY_ASSIGN(auto size, d.canvas.MeasureText(d.desc.fonts.mono, chips[i]));
        widths[i] = size.x + d.Px(14);
        total += widths[i];
    }
    if (total > viewport.Width())
        return Result<void>::Ok();
    auto x = viewport.min.x + (viewport.Width() - total) * .5F;
    const float y = (viewport.min.y + viewport.max.y - d.Px(22)) * .5F;
    for (std::size_t i = 0; i < chips.size(); ++i) {
        const auto rect = Box(x, y, widths[i], d.Px(22));
        DUCT_TRY_ASSIGN(auto hit,
                        d.Hit(std::string("editor.console.empty.") + std::string(chips[i]), rect));
        DUCT_TRY(d.canvas.AddRectFilled(
            rect.min, rect.max, hit.hovered ? d.desc.style.raisedHover : d.desc.style.raised,
            d.Px(3)));
        DUCT_TRY(d.canvas.AddRect(rect.min, rect.max, d.desc.style.border, d.Px(3)));
        DUCT_TRY(
            CenterText(d.canvas, d.desc.fonts.mono, rect, chips[i], d.desc.style.textSecondary));
        if (hit.pressed)
            d.Emit(ExecuteConsoleCommandIntent{std::string(chips[i])});
        x = rect.max.x + d.Px(5);
    }
    return Result<void>::Ok();
}

auto DrawTranscript(Drawing& d, Rect viewport) -> Result<void> {
    const auto& model = d.desc.model;
    const auto& input = d.desc.input;
    const auto query = Query(model.search);
    // Keep the Work Tray gutter stationary when filtering or when a line wraps.
    DUCT_TRY_ASSIGN(auto gutter, ComputeWorkTrayScrollMetrics(viewport.Height(),
                                                              viewport.Height() + 1.0F, d.scale));
    auto body = viewport;
    body.max.x -= gutter.gutterWidth;
    if (body.Width() <= 0)
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto entries, LayoutRecords(d, body.Width(), query));
    float height = 0;
    for (const auto& entry : entries)
        height += entry.height;
    const float maximum = std::max(0.0F, height - viewport.Height());
    float scroll =
        model.following ? maximum : std::clamp(model.scroll * d.scale.Value(), 0.0F, maximum);
    if (d.desc.interactionEnabled && input.pointerPositionValid && input.pointerHoverAllowed &&
        Contains(viewport, input.pointerPosition) && !input.shiftDown && input.scrollDelta.y != 0 &&
        model.popup == ConsolePopupMode::Closed) {
        scroll = std::clamp(scroll - input.scrollDelta.y * d.Px(36), 0.0F, maximum);
        d.Emit(SetConsoleScrollIntent{scroll / d.scale.Value(), maximum - scroll <= d.Px(2)});
    }
    DUCT_TRY_ASSIGN(auto scrollbar,
                    editor_widgets::Scrollbar(d.native, d.canvas,
                                              {.id = {.value = "editor.console.scroll"},
                                               .rect = {{body.max.x, viewport.min.y}, viewport.max},
                                               .kind = editor_widgets::ScrollbarKind::WorkTray,
                                               .contentHeight = height,
                                               .offset = scroll,
                                               .dragDeltaY = input.pointerDelta.y,
                                               .scale = d.scale,
                                               .interactionEnabled = d.desc.interactionEnabled}));
    if (scrollbar.offsetChanged) {
        scroll = scrollbar.offset;
        d.Emit(SetConsoleScrollIntent{scroll / d.scale.Value(), maximum - scroll <= d.Px(2)});
    }
    MenuTarget menu{.id = model.selectedId};
    DUCT_TRY_ASSIGN(auto clip, d.canvas.BeginClipScope({.min = body.min, .max = body.max}));
    if (entries.empty() && model.transcript.empty() && query.empty())
        DUCT_TRY(DrawEmpty(d, body));
    float y = body.min.y + std::max(0.0F, body.Height() - height) - scroll;
    for (const auto& entry : entries) {
        if (y >= body.max.y)
            break;
        if (y + entry.height > body.min.y)
            DUCT_TRY(
                DrawRecord(d, entry, Box(body.min.x, y, body.Width(), entry.height), query, menu));
        y += entry.height;
    }
    DUCT_TRY(clip.End());
    if (maximum - scroll > d.Px(2)) {
        const auto latest = Box(body.max.x - d.Px(64), body.max.y - d.Px(25), d.Px(59), d.Px(21));
        DUCT_TRY(d.canvas.AddRectFilled(latest.min, latest.max, d.desc.style.raised, d.Px(3)));
        DUCT_TRY_ASSIGN(auto hit, d.Hit("editor.console.latest", latest));
        const auto color = hit.hovered ? d.desc.style.text : d.desc.style.textSecondary;
        const auto glyph = Box(latest.min.x + d.Px(5), latest.min.y + d.Px(5), d.Px(11), d.Px(11));
        DUCT_TRY(d.canvas.AddIcon(Role::EditorChevronDown, glyph.min, glyph.max, color));
        DUCT_TRY(CenterText(d.canvas, d.desc.fonts.annotation,
                            {{glyph.max.x, latest.min.y}, latest.max}, "Latest", color));
        if (hit.pressed)
            d.Emit(SetConsoleScrollIntent{maximum / d.scale.Value(), true});
    }
    return DrawEntryMenu(d, menu);
}

auto DrawPopup(Drawing& d, Rect bar) -> Result<void> {
    const auto& model = d.desc.model;
    const auto& style = d.desc.style;
    if (model.popup == ConsolePopupMode::Closed || !d.desc.foregroundCanvas)
        return Result<void>::Ok();
    auto& overlay = *d.desc.foregroundCanvas;
    const auto top = overlay.WindowPosition().y;
    const float rowHeight = d.Px(24);
    constexpr std::size_t kRows = 8;
    const auto count = std::min(kRows, model.candidates.size());
    const float width = std::min(d.Px(620), bar.Width() - d.Px(35));
    const float height = d.Px(31) + rowHeight * static_cast<float>(std::max<std::size_t>(1, count));
    if (width <= d.Px(110))
        return Result<void>::Ok();
    const auto rect =
        Box(bar.min.x + d.Px(22), std::max(top, bar.min.y - height - d.Px(3)), width, height);
    const auto& input = d.desc.input;
    const bool inside = input.pointerPositionValid && input.pointerHoverAllowed &&
                        Contains(rect, input.pointerPosition);
    if (!inside && input.primaryPointerPressed && !Contains(bar, input.pointerPosition))
        d.Emit(DismissConsolePopupIntent{});
    // ComposeFrame clips both canvases to the pane; the completion popup belongs
    // to the host foreground and intentionally replaces that clip.
    DUCT_TRY_ASSIGN(auto clip,
                    overlay.BeginClipScope({.min = rect.min, .max = rect.max, .intersect = false}));
    DUCT_TRY(overlay.AddRectFilled(rect.min, rect.max, style.raised, d.Px(3)));
    DUCT_TRY(overlay.AddRect(rect.min, rect.max, style.borderStrong, d.Px(3)));
    const bool reverse = model.popup == ConsolePopupMode::Reverse;
    const auto title = std::format("{} ({})", reverse ? "REVERSE HISTORY" : "COMPLETIONS",
                                   model.candidates.size());
    DUCT_TRY(InlineText(d, overlay, d.desc.fonts.annotation,
                        Box(rect.min.x + d.Px(8), rect.min.y, width - d.Px(16), d.Px(23)), title,
                        style.textMuted));
    const float topRows = rect.min.y + d.Px(24);
    DUCT_TRY(overlay.AddLine({rect.min.x, topRows}, {rect.max.x, topRows}, style.divider));
    if (count == 0) {
        DUCT_TRY(InlineText(d, overlay, d.desc.fonts.mono,
                            Box(rect.min.x + d.Px(8), topRows, width - d.Px(16), rowHeight),
                            "No matches", style.textMuted));
    }
    const std::size_t lastFirst = model.candidates.size() - count;
    auto first = std::min(model.popupFirst, lastFirst);
    if (inside && d.desc.interactionEnabled && input.scrollDelta.y != 0.0F) {
        const auto current = static_cast<float>(first);
        first = static_cast<std::size_t>(std::clamp(std::round(current - input.scrollDelta.y * 2),
                                                    0.0F, static_cast<float>(lastFirst)));
        d.Emit(ScrollConsoleCandidatesIntent{first});
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto index = first + i;
        const auto& candidate = model.candidates[index];
        const auto row = Box(rect.min.x + d.Px(4), topRows + rowHeight * static_cast<float>(i),
                             width - d.Px(8), rowHeight);
        const bool hovered =
            d.desc.interactionEnabled && inside && Contains(row, input.pointerPosition);
        if (index == model.popupActive || hovered) {
            DUCT_TRY(overlay.AddRectFilled(row.min, row.max, style.surfaceSelected, d.Px(2)));
            if (index == model.popupActive)
                DUCT_TRY(
                    overlay.AddRectFilled(row.min, {row.min.x + d.Px(2), row.max.y}, style.accent));
        }
        const auto badge = Box(row.min.x + d.Px(6), row.min.y + d.Px(4), d.Px(33), d.Px(16));
        DUCT_TRY(overlay.AddRect(badge.min, badge.max, style.borderStrong, d.Px(2)));
        DUCT_TRY(CenterText(overlay, d.desc.fonts.annotation, badge, candidate.badge,
                            style.textSecondary));
        const float x = badge.max.x + d.Px(8);
        const float space = row.max.x - x - d.Px(6);
        const bool description = !reverse && width >= d.Px(460);
        const float nameWidth = reverse ? space : space * (description ? .43F : .60F);
        const float valueWidth = description ? space * .30F : space - nameWidth;
        DUCT_TRY(InlineText(d, overlay, d.desc.fonts.mono,
                            Box(x, row.min.y, nameWidth - d.Px(4), rowHeight), candidate.name,
                            style.text, {}, candidate.matchIndices));
        if (!reverse) {
            DUCT_TRY(InlineText(d, overlay, d.desc.fonts.mono,
                                Box(x + nameWidth, row.min.y, valueWidth - d.Px(4), rowHeight),
                                candidate.signature, style.textMuted));
            if (description)
                DUCT_TRY(InlineText(d, overlay, d.desc.fonts.annotation,
                                    Box(x + nameWidth + valueWidth, row.min.y,
                                        space - nameWidth - valueWidth, rowHeight),
                                    candidate.description, style.textMuted));
        }
        if (hovered && input.primaryPointerPressed)
            d.Emit(SelectConsoleCandidateIntent{index});
    }
    if (lastFirst > 0) {
        const float x = rect.max.x - d.Px(3), available = rowHeight * static_cast<float>(count);
        const float thumb =
            available * static_cast<float>(count) / static_cast<float>(model.candidates.size());
        const float y = topRows + (available - thumb) * static_cast<float>(first) /
                                      static_cast<float>(lastFirst);
        DUCT_TRY(
            overlay.AddRectFilled({x, y}, {x + d.Px(2), y + thumb}, style.borderStrong, d.Px(1)));
    }
    return clip.End();
}

auto DrawInput(Drawing& d, Rect bar) -> Result<void> {
    const auto& model = d.desc.model;
    const auto& style = d.desc.style;
    const auto& input = d.desc.input;
    const auto& font = d.desc.fonts.mono;
    DUCT_TRY(d.canvas.AddRectFilled(bar.min, bar.max, style.inset));
    DUCT_TRY(d.canvas.AddLine(bar.min, {bar.max.x, bar.min.y}, style.divider));
    DUCT_TRY(CenterText(d.canvas, font, Box(bar.min.x + d.Px(8), bar.min.y, d.Px(10), bar.Height()),
                        ">", style.accent));
    const auto execute = Box(bar.max.x - d.Px(64), bar.min.y + d.Px(4), d.Px(60), d.Px(22));
    DUCT_TRY_ASSIGN(auto run, d.Hit("editor.console.run", execute));
    const auto hintColor = run.hovered ? style.text : style.textMuted;
    const auto hint = Box(execute.max.x - d.Px(46), execute.min.y, d.Px(30), execute.Height());
    DUCT_TRY(CenterText(d.canvas, d.desc.fonts.annotation, hint, "Tab /", hintColor));
    const auto arrowX = hint.max.x + d.Px(1), y = (execute.min.y + execute.max.y) * .5F;
    const dgui::Vec2 elbow{arrowX + d.Px(7), y + d.Px(2)};
    const dgui::Vec2 tip{arrowX, elbow.y};
    DUCT_TRY(d.canvas.AddLine({elbow.x, y - d.Px(4)}, elbow, hintColor));
    DUCT_TRY(d.canvas.AddLine(elbow, tip, hintColor));
    DUCT_TRY(d.canvas.AddLine(tip, {arrowX + d.Px(3), y - d.Px(1)}, hintColor));
    DUCT_TRY(d.canvas.AddLine(tip, {arrowX + d.Px(3), y + d.Px(5)}, hintColor));
    const auto edit = Box(bar.min.x + d.Px(23), bar.min.y + d.Px(2),
                          execute.min.x - bar.min.x - d.Px(26), d.Px(26));
    if (edit.Width() <= 0)
        return Result<void>::Ok();
    DUCT_TRY(dgui::SetCursorScreenPosition(d.native, edit.min));
    const float padding = (edit.Height() - font.sizePx) * .5F;
    DUCT_TRY_ASSIGN(auto inputStyle, dgui::StyleScope::Begin(
                                         d.native, {.preset = dgui::StylePreset::TransparentInput,
                                                    .padding = {0, padding},
                                                    .firstColor = 0,
                                                    .secondColor = style.text,
                                                    .thirdColor = style.textMuted}));
    std::string draft(model.draft);
    dgui::TextInputEditState caret;
    const bool focus = model.focusInputRequested && d.desc.interactionEnabled;
    DUCT_TRY_ASSIGN(
        auto field,
        dgui::TextInput(
            d.native,
            {.id = {.value = "editor.console.command"},
             .placeholder = model.popup == ConsolePopupMode::Reverse ? "Reverse search..." : "",
             .value = &draft,
             .font = font,
             .width = edit.Width(),
             .focus = focus,
             .reloadAtEnd = focus,
             .editState = &caret}));
    DUCT_TRY(inputStyle.End());
    if (focus)
        d.Emit(AcknowledgeConsoleFocusIntent{});
    if (d.desc.interactionEnabled && field.edited)
        d.Emit(SetConsoleDraftIntent{draft});
    const bool commandActive = field.active || field.focused;
    const bool atEnd = caret.cursor >= draft.size() && !caret.hasSelection;
    if (commandActive && atEnd && !field.edited && !model.ghost.empty()) {
        DUCT_TRY_ASSIGN(auto prefix, d.canvas.MeasureText(font, draft));
        const auto x = edit.min.x + prefix.x - caret.horizontalScroll;
        if (x < edit.max.x)
            DUCT_TRY(d.canvas.AddTextClipped(font, {x, edit.min.y + padding}, style.textMuted,
                                             model.ghost, edit.min, edit.max));
    }
    if (!d.desc.interactionEnabled || !input.applicationFocused || input.popupOpen)
        return DrawPopup(d, bar);
    if (run.pressed)
        d.Emit(ConsoleKeyIntent{ConsoleKey::Enter});
    const bool ctrl = input.ctrlDown && !input.altDown && !input.shiftDown;
    if (commandActive || field.deactivated) {
        const auto key = [&](dgui::Key native, ConsoleKey semantic,
                             bool repeat = false) -> Result<void> {
            DUCT_TRY_ASSIGN(const auto pressed, dgui::ConsumeItemKey(d.native, native, repeat));
            if (pressed.pressed)
                d.Emit(ConsoleKeyIntent{semantic});
            return Result<void>::Ok();
        };
        if (ctrl) {
            DUCT_TRY(key(dgui::Key::R, ConsoleKey::Reverse));
            DUCT_TRY_ASSIGN(auto clear, dgui::ConsumeItemKey(d.native, dgui::Key::L));
            if (clear.pressed)
                d.Emit(ClearConsoleIntent{});
        } else if (!input.ctrlDown && !input.altDown && !input.shiftDown) {
            DUCT_TRY(key(dgui::Key::UpArrow, ConsoleKey::Up, true));
            DUCT_TRY(key(dgui::Key::DownArrow, ConsoleKey::Down, true));
            DUCT_TRY(key(dgui::Key::Tab, ConsoleKey::Tab));
            if (atEnd && caret.wasAtEnd &&
                (!model.ghost.empty() || model.popup == ConsolePopupMode::Completion))
                DUCT_TRY(key(dgui::Key::RightArrow, ConsoleKey::Right));
            DUCT_TRY(key(dgui::Key::Escape, ConsoleKey::Escape));
            DUCT_TRY(key(dgui::Key::Enter, ConsoleKey::Enter));
        }
    } else if (d.desc.focused && ctrl) {
        DUCT_TRY_ASSIGN(auto clear, dgui::KeyPressed(d.native, dgui::Key::L, false));
        if (clear.pressed)
            d.Emit(ClearConsoleIntent{});
        if (!input.textInputActive) {
            DUCT_TRY_ASSIGN(auto copy, dgui::KeyPressed(d.native, dgui::Key::C, false));
            if (copy.pressed && model.selectedId)
                d.Emit(ConsoleEntryActionIntent{model.selectedId, ConsoleRowAction::CopyAll});
            DUCT_TRY_ASSIGN(auto reverse, dgui::KeyPressed(d.native, dgui::Key::R, false));
            if (reverse.pressed)
                d.Emit(ConsoleKeyIntent{ConsoleKey::Reverse});
        }
    }
    return DrawPopup(d, bar);
}

} // namespace

auto ValidateConsoleModel(const ConsoleModel& model) -> Result<void> {
    if (!std::isfinite(model.scroll) || model.scroll < 0 ||
        !std::isfinite(model.horizontalScroll) || model.horizontalScroll < 0 ||
        ScopeLabel(model.scope).empty() ||
        (!model.candidates.empty() && model.popupActive >= model.candidates.size())) {
        return Result<void>::Err(ErrorCode::InvalidData, "Invalid Console layout state",
                                 ErrorSubsystem::Editor);
    }
    std::unordered_set<std::uint64_t> ids;
    for (const auto& row : model.transcript) {
        if (row.id == 0 || !ids.insert(row.id).second || row.command.empty() ||
            row.scope == Scope::All || ScopeLabel(row.scope).empty() ||
            !std::isfinite(row.durationMs) || row.durationMs < 0.0) {
            return Result<void>::Err(ErrorCode::InvalidData, "Invalid Console transcript entry",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto DrawConsole(dgui::Canvas& canvas, const dgui::Context& native, const ConsoleDesc& desc)
    -> Result<ConsoleResult> {
    DUCT_TRY_ASSIGN(auto scale, native.LayoutScale());
    DUCT_TRY(ValidateSurfaceAvailability(desc.availability));
    if (desc.availability.state == SurfaceAvailabilityState::Unavailable) {
        DUCT_TRY(DrawUnavailableSurface(canvas, {.rect = desc.rect,
                                                 .availability = desc.availability,
                                                 .titleFont = desc.fonts.body,
                                                 .bodyFont = desc.fonts.annotation,
                                                 .background = desc.style.canvas,
                                                 .titleColor = desc.style.text,
                                                 .reasonColor = desc.style.textMuted,
                                                 .uiScale = scale}));
        return Result<ConsoleResult>::Ok({});
    }
    DUCT_TRY(ValidateConsoleModel(desc.model));
    const auto validFont = [](const ui_theme::FontBinding& font) {
        return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0;
    };
    if (!validFont(desc.fonts.body) || !validFont(desc.fonts.annotation) ||
        !validFont(desc.fonts.mono) || !dgui::IsFiniteRect(desc.rect))
        return Result<ConsoleResult>::Err(ErrorCode::InvalidData,
                                          "Console fonts or rectangle are invalid",
                                          ErrorSubsystem::Editor);
    Drawing drawing{canvas, native, desc, scale, {}};
    const auto band = drawing.Px(30);
    if (desc.rect.Width() <= drawing.Px(65) || desc.rect.Height() <= band * 2)
        return Result<ConsoleResult>::Ok({});
    DUCT_TRY(canvas.AddRectFilled(desc.rect.min, desc.rect.max, desc.style.panel));
    DUCT_TRY(DrawToolbar(drawing, Box(desc.rect.min.x, desc.rect.min.y, desc.rect.Width(), band)));
    DUCT_TRY(DrawTranscript(drawing, Box(desc.rect.min.x, desc.rect.min.y + band, desc.rect.Width(),
                                         desc.rect.Height() - 2 * band)));
    const auto bar = Box(desc.rect.min.x, desc.rect.max.y - band, desc.rect.Width(), band);
    DUCT_TRY(DrawInput(drawing, bar));
    if (desc.model.toastSeconds > 0 && !desc.model.toast.empty()) {
        const auto& font = desc.fonts.annotation;
        DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, desc.model.toast));
        const float width = size.x + drawing.Px(16), height = drawing.Px(20);
        const auto toast = Box((bar.min.x + bar.max.x - width) * .5F,
                               bar.min.y - height - drawing.Px(5), width, height);
        const auto alpha =
            static_cast<std::uint8_t>(255 * std::min(1.0F, desc.model.toastSeconds / .2F));
        DUCT_TRY(canvas.AddRectFilled(toast.min, toast.max,
                                      dgui::WithAlpha(desc.style.raised, alpha), drawing.Px(3)));
        DUCT_TRY(CenterText(canvas, font, toast, desc.model.toast,
                            dgui::WithAlpha(desc.style.textSecondary, alpha)));
    }
    return Result<ConsoleResult>::Ok(std::move(drawing.result));
}

} // namespace duct::editor
