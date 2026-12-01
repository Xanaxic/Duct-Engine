#include "editor_profiler_surface.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_pane_tab_style.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_scrollbar.h"
#include "engine/ui/editor_widgets/duct_search_field.h"
#include "engine/ui/editor_widgets/duct_select.h"
#include "engine/ui/editor_widgets/duct_splitter_feedback.h"
#include "engine/ui/editor_widgets/duct_tab.h"
#include "engine/ui/editor_widgets/duct_toolbar.h"
#include "engine/ui/editor_widgets/duct_tooltip.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <limits>
#include <tuple>

namespace duct::editor::profiler {
namespace {
using C = ui_theme::ColorRole;
using Rect = dgui::Rect;
using Vec = dgui::Vec2;
auto Box(float x, float y, float w, float h) noexcept -> Rect {
    return {{x, y}, {x + w, y + h}};
}
auto ThreadName(std::uint32_t thread) -> std::string {
    return thread == 0 ? "Main" : std::format("Worker {}", thread - 1);
}
auto Number(double value) -> std::string {
    return value > 0 && value < .01 ? "<0.01" : std::format("{:.2f}", value);
}
auto Time(std::optional<double> value) -> std::string {
    return value ? Number(*value) + " ms" : "—";
}
auto Lower(std::string text) -> std::string {
    for (auto& c : text)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

auto EventDisplayName(const Model& model, const Event& event) -> const std::string& {
    return event.id.kind == EventKind::Pass ? model.passDisplayNames.at(event.name) : event.name;
}

auto MatchesSearch(const Model& model, const Event& event, const std::string& needle) -> bool {
    return Lower(event.name).find(needle) != std::string::npos ||
           Lower(EventDisplayName(model, event)).find(needle) != std::string::npos;
}
auto OwnerName(duct::profiler::Owner owner) -> std::string_view {
    return owner == duct::profiler::Owner::Editor ? "Editor" : "Scene";
}
auto BoundName(Bound bound) -> std::string_view {
    switch (bound) {
    case Bound::Cpu:
        return "CPU";
    case Bound::Gpu:
        return "GPU";
    case Bound::Present:
        return "Present";
    default:
        return "—";
    }
}
auto Find(const std::vector<const Frame*>& frames, std::uint64_t serial) -> const Frame* {
    const auto found =
        std::ranges::find_if(frames, [&](const auto* f) { return f->serial == serial; });
    return found == frames.end() ? nullptr : *found;
}
auto Active(const Model& model, const State& state) -> const Frame* {
    if (state.timelineSerial)
        if (const auto* f = Find(model.displayFrames, *state.timelineSerial))
            return f;
    if (state.selection)
        if (const auto* f = Find(model.displayFrames, state.selection->first))
            return f;
    for (auto it = model.displayFrames.rbegin(); it != model.displayFrames.rend(); ++it)
        if ((*it)->gpu)
            return *it;
    return model.displayFrames.empty() ? nullptr : model.displayFrames.back();
}
auto FullSpan(const Frame& frame) -> double {
    return std::max(.05, std::max(frame.intervalMs,
                                  frame.gpu ? frame.gpu->startMs + frame.gpu->durationMs : 0));
}
void FitFrame(State& state, const Frame* frame) {
    state.axisStartMs = frame ? frame->startMs : 0;
    state.axisSpanMs = frame ? FullSpan(*frame) : 20;
}
void ChooseFrames(State& state, const Model& model, std::uint64_t first, std::uint64_t last) {
    state.selection = Range{std::min(first, last), std::max(first, last)};
    state.timelineSerial = state.selection->first;
    state.event.reset();
    state.selectedPass.clear();
    state.selectedScope.reset();
    state.searchIndex.reset();
    FitFrame(state, Find(model.frames, state.selection->first));
}
void ClearSelection(State& state, const Model& model) {
    state.selection.reset();
    state.timelineSerial.reset();
    state.event.reset();
    state.selectedPass.clear();
    state.selectedScope.reset();
    state.searchIndex.reset();
    state.frameEnd = 0;
    FitFrame(state, Active(model, state));
}
struct Painter {
    dgui::Canvas& canvas;
    const dgui::Context& context;
    DrawDesc& desc;
    DrawResult& result;
    std::array<dgui::Color, ui_theme::kColorRoleCount> colors{};
    ui_theme::FontBinding body{}, annotation{}, title{}, value{};
    std::string tipKey{}, tipTitle{}, tipHint{};
    bool tipWrapTitle = false;
    Rect tipAnchor{};
    auto S(float amount) const -> float { return amount * desc.scale.Value(); }
    auto Color(C role) const -> dgui::Color { return colors[static_cast<std::size_t>(role)]; }
    auto Hover(Rect rect) const -> bool {
        return desc.interactionEnabled && desc.input.pointerHoverAllowed &&
               desc.input.pointerPositionValid &&
               dgui::ContainsPoint(rect, desc.input.pointerPosition);
    }
    auto Text(Rect rect, std::string_view text, ui_theme::FontBinding font, C color,
              bool right = false, bool elide = false) -> Result<void> {
        if (rect.Width() <= 0 || rect.Height() <= 0)
            return Result<void>::Ok();
        std::string shortened;
        if (elide) {
            DUCT_TRY_ASSIGN(auto t,
                            canvas.ElideText(font, text, rect.Width(), dgui::TextElideMode::End));
            shortened = std::move(t.text);
            text = shortened;
        }
        DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(font, text));
        const float x = right ? rect.max.x - size.x - S(1) : rect.min.x;
        return canvas.AddTextClipped(font, {x, rect.min.y + (rect.Height() - size.y) * .5F},
                                     Color(color), text, rect.min, rect.max);
    }
    auto Fill(Rect rect, C color, float rounding = 0) -> Result<void> {
        return canvas.AddRectFilled(rect.min, rect.max, Color(color), S(rounding));
    }
    auto Align(Rect rect) const -> Rect {
        return dgui::SnapRectToFramebufferPixelGrid(rect, canvas.FramebufferScale());
    }
    auto StrokeWidth() const -> float {
        return dgui::SnapToFramebufferPixel(S(1), canvas.FramebufferScale());
    }
    auto AxisLine(Vec begin, Vec end, C color) -> Result<void> {
        const auto line = Align({begin, end});
        const float width = StrokeWidth();
        return canvas.AddRectFilled(
            line.min,
            {std::max(line.min.x + width, line.max.x), std::max(line.min.y + width, line.max.y)},
            Color(color));
    }
    auto Stroke(Rect rect, dgui::Color color, float rounding = 0) -> Result<void> {
        rect = Align(rect);
        return canvas.AddRect(rect.min, rect.max, color, S(rounding), StrokeWidth());
    }
    auto Header(Rect rect, std::string_view id, std::string_view titleText) -> Result<void> {
        DUCT_TRY_ASSIGN(auto header, editor_widgets::PanelHeader(
                                         context, canvas,
                                         {.id = {id},
                                          .rect = Align(rect),
                                          .kind = editor_widgets::PanelHeaderKind::Workspace,
                                          .title = titleText,
                                          .scale = desc.scale}));
        (void)header;
        return Result<void>::Ok();
    }
    void Tip(std::string key, std::string titleText, std::string hint, Rect anchor,
             bool wrapTitle = false) {
        tipKey = std::move(key);
        tipTitle = std::move(titleText);
        tipHint = std::move(hint);
        tipAnchor = anchor;
        tipWrapTitle = wrapTitle;
    }
    auto Arrow(std::string_view id, Rect rect, bool next, bool disabled = false) -> Result<bool> {
        DUCT_TRY_ASSIGN(
            auto button,
            editor_widgets::Button(context, canvas,
                                   {.id = {id},
                                    .rect = rect,
                                    .kind = editor_widgets::ButtonKind::ConsoleToolbar,
                                    .semantics = {.role = editor_widgets::ActionRole::Utility},
                                    .presentation = editor_widgets::ButtonPresentation::Icon,
                                    .iconRole = next ? ui_theme::EditorIconRole::EditorChevronRight
                                                     : ui_theme::EditorIconRole::EditorChevronLeft,
                                    .fontRole = ui_theme::FontRole::Body,
                                    .disabled = disabled || !desc.interactionEnabled,
                                    .scale = desc.scale}));
        return Result<bool>::Ok(button.clicked);
    }
    auto WarningTag(float& x, float y, std::string_view text) -> Result<void> {
        DUCT_TRY_ASSIGN(auto size, canvas.MeasureText(body, text));
        const auto rect = Box(x, y, size.x + S(12), S(18));
        DUCT_TRY(Fill(rect, C::TagWarningFill, 3));
        DUCT_TRY(Stroke(rect, Color(C::TagWarningBorder), 3));
        DUCT_TRY(Text(Box(x + S(6), y, size.x, S(18)), text, body, C::TagWarningText));
        x = rect.max.x + S(8);
        return Result<void>::Ok();
    }
};
auto Initialize(Painter& p) -> Result<void> {
    for (std::size_t i = 0; i < p.colors.size(); ++i) {
        DUCT_TRY_ASSIGN(p.colors[i], p.context.ResolveColor(static_cast<C>(i)));
    }
    DUCT_TRY_ASSIGN(p.body, p.context.ResolveFont(ui_theme::FontRole::Body));
    DUCT_TRY_ASSIGN(p.annotation, p.context.ResolveFont(ui_theme::FontRole::Annotation));
    DUCT_TRY_ASSIGN(p.title, p.context.ResolveFont(ui_theme::FontRole::PanelTitleStrong));
    DUCT_TRY_ASSIGN(p.value, p.context.ResolveFont(ui_theme::FontRole::Heading));
    p.value.sizePx = p.S(20);
    return Result<void>::Ok();
}
auto NavigateFrame(State& s, const Model& m, int delta) -> void {
    const auto* active = Active(m, s);
    if (!active)
        return;
    const auto at = std::ranges::find(m.displayFrames, active);
    if ((delta < 0 && at == m.displayFrames.begin()) ||
        (delta > 0 && at + 1 == m.displayFrames.end()))
        return;
    const auto serial = (*(at + delta))->serial;
    ChooseFrames(s, m, serial, serial);
}
auto SelectEvent(State& s, const Model& m, const Event& e, bool zoom = false) -> void {
    s.event = e.id;
    s.selectedPass = e.id.kind == EventKind::Pass ? e.name : std::string{};
    s.selectedScope = e.id.kind == EventKind::Scope ? std::optional{ScopeIdentity{e.name, e.thread}}
                                                    : std::nullopt;
    if (e.id.kind == EventKind::Scope)
        s.cpuTab = true;
    else if (e.id.kind == EventKind::Pass)
        s.cpuTab = false;
    s.timelineSerial = e.id.serial;
    if (zoom || e.startMs < s.axisStartMs ||
        e.startMs + e.durationMs > s.axisStartMs + s.axisSpanMs) {
        s.axisSpanMs = std::max(.05, e.durationMs * 1.1);
        s.axisStartMs = e.startMs - e.durationMs * .05;
    }
    (void)m;
}
auto SelectedEvent(const Model& m, const State& s) -> std::optional<Event> {
    if (!s.event)
        return std::nullopt;
    if (const auto* frame = Find(m.displayFrames, s.event->serial))
        return EventAt(*frame, *s.event);
    return std::nullopt;
}
void SelectPass(State& state, const Model& model, const std::string& name) {
    const auto* active = Active(model, state);
    state.selectedPass = name;
    state.selectedScope.reset();
    state.cpuTab = false;
    state.event.reset();
    state.timelineSerial = active ? std::optional{active->serial} : std::nullopt;
}
auto DrawToolbar(Painter& p) -> Result<void> {
    const auto& m = *p.desc.model;
    const auto r = p.result.geometry.toolbar;
    DUCT_TRY_ASSIGN(auto chrome,
                    editor_widgets::Toolbar(p.context, p.canvas,
                                            {.id = {"profiler.toolbar"},
                                             .rect = r,
                                             .kind = editor_widgets::ToolbarKind::Context,
                                             .scale = p.desc.scale}));
    (void)chrome;
    const float y = r.min.y + p.S(5);
    const auto label = m.paused ? "Resume" : "Pause";
    DUCT_TRY_ASSIGN(auto size, p.canvas.MeasureText(p.body, label));
    const auto buttonRect = Box(r.min.x + p.S(8), y, size.x + p.S(40), p.S(22));
    DUCT_TRY_ASSIGN(auto button,
                    editor_widgets::Button(
                        p.context, p.canvas,
                        {.id = {"profiler.pause"},
                         .rect = buttonRect,
                         .kind = editor_widgets::ButtonKind::ConsoleToolbar,
                         .semantics = {.role = m.paused ? editor_widgets::ActionRole::Primary
                                                        : editor_widgets::ActionRole::Utility},
                         .presentation = editor_widgets::ButtonPresentation::IconAndText,
                         .label = label,
                         .iconRole = m.paused ? ui_theme::EditorIconRole::EditorPlay
                                              : ui_theme::EditorIconRole::EditorPause,
                         .fontRole = ui_theme::FontRole::Body,
                         .selected = m.paused,
                         .disabled = !p.desc.interactionEnabled,
                         .persistentSurface = true,
                         .scale = p.desc.scale}));
    p.result.togglePause |= button.clicked;
    auto count =
        std::format("{} · {} · {}{} {}", m.mode, m.backend, m.paused ? "Paused · " : "",
                    m.displayFrames.size(), m.displayFrames.size() == 1 ? "frame" : "frames");
    if (!m.materialStreaming.empty())
        count += " · " + m.materialStreaming;
    return p.Text(
        Box(buttonRect.max.x + p.S(8), r.min.y, r.max.x - buttonRect.max.x - p.S(16), r.Height()),
        count, p.annotation, C::TextSecondary, true);
}
auto FrameWindow(const Model& m, const State& s) -> std::pair<double, double> {
    const double end = s.frameEnd         ? s.frameEnd
                       : m.frames.empty() ? 0
                                          : static_cast<double>(m.frames.back()->serial);
    return {end - s.visibleFrames + 1, end};
}
auto FrameAt(const Model& m, const State& s, Rect plot, float x) -> const Frame* {
    const auto [begin, end] = FrameWindow(m, s);
    const auto serial = static_cast<std::uint64_t>(
        std::max(0.0, std::floor(begin + (x - plot.min.x) / plot.Width() * (end - begin + 1))));
    return Find(m.frames, serial);
}
auto DrawFrames(Painter& p) -> Result<void> {
    const auto& m = *p.desc.model;
    auto& s = p.result.state;
    const auto r = p.result.geometry.frames;
    DUCT_TRY(p.Fill(r, C::SurfaceCanvas));
    DUCT_TRY(
        p.Header(Box(r.min.x, r.min.y, r.Width(), p.S(24)), "profiler.frames.header", "Frames"));
    const bool split = m.frames.empty() || m.frames.back()->workMs.has_value();
    float legend = r.max.x - p.S(m.gpuStatus == GpuStatus::Ready ? 287.0F : 207.0F);
    for (auto [label, color] : std::array<std::pair<std::string_view, C>, 3>{
             {{split ? "CPU work" : "CPU frame", C::TextSecondary},
              {"GPU frame", C::Info},
              {"16.67 ms", C::Warning}}}) {
        if (label == "GPU frame" && m.gpuStatus != GpuStatus::Ready)
            continue;
        DUCT_TRY(p.Fill(Box(legend, r.min.y + p.S(10), p.S(8), p.S(3)), color));
        DUCT_TRY(p.Text(Box(legend + p.S(13), r.min.y, p.S(78), p.S(24)), label, p.annotation,
                        C::TextSecondary));
        legend += p.S(96);
    }
    const auto area =
        Box(r.min.x + p.S(32), r.min.y + p.S(28), r.Width() - p.S(40), r.Height() - p.S(69));
    const auto [first, last] = FrameWindow(m, s);
    const double top = m.axisCeilingMs;
    const auto y = [&](double v) {
        return area.max.y - static_cast<float>(std::min(v, top) / top) * area.Height();
    };
    std::vector<double> ticks{0.0, 16.67};
    if (top > 16.67)
        ticks.push_back(top);
    for (const double tick : ticks) {
        DUCT_TRY(p.Text(Box(r.min.x + p.S(2), y(tick) - p.S(7), p.S(27), p.S(14)),
                        tick == 0 ? "0" : Number(tick), p.annotation, C::TextDisabled, true));
    }
    for (float x = area.min.x; x < area.max.x; x += p.S(7))
        DUCT_TRY(
            p.AxisLine({x, y(16.67)}, {std::min(x + p.S(4), area.max.x), y(16.67)}, C::Warning));
    const auto frameX = [&](double serial) {
        return area.min.x + static_cast<float>((serial - first) / s.visibleFrames) * area.Width();
    };
    if (s.selection) {
        auto selection =
            Box(std::max(area.min.x, frameX(static_cast<double>(s.selection->first))), area.min.y,
                std::min(area.max.x, frameX(static_cast<double>(s.selection->last + 1))) -
                    std::max(area.min.x, frameX(static_cast<double>(s.selection->first))),
                area.Height());
        if (selection.Width() > 0)
            DUCT_TRY(p.canvas.AddRectFilled(selection.min, selection.max,
                                            dgui::WithAlpha(p.Color(C::SurfaceSelected), 160)));
    }
    const float group = area.Width() / s.visibleFrames;
    const auto bar = [&](float x, float width, double value, C color) -> Result<void> {
        const auto rect = Box(x, y(value), width, area.max.y - y(value));
        DUCT_TRY(p.Fill(rect, color));
        if (value > 16.67)
            DUCT_TRY(
                p.Fill(Box(x, rect.min.y, width, std::min(p.S(2), rect.Height())), C::Warning));
        return Result<void>::Ok();
    };
    if (group >= p.S(3)) {
        const float width = std::max(1.0F, std::floor((group - p.S(1)) * .5F));
        for (const auto* f : m.frames)
            if (f->serial >= first && f->serial <= last) {
                const float x = std::floor(frameX(static_cast<double>(f->serial)));
                DUCT_TRY(bar(x, width, f->workMs.value_or(f->intervalMs), C::TextSecondary));
                if (f->gpu)
                    DUCT_TRY(bar(x + width, width, f->gpu->durationMs, C::Info));
            }
    } else {
        for (float x = area.min.x; x < area.max.x - 1; x += 2) {
            double cpu = 0, gpu = 0;
            bool hasGpu = false;
            const double begin = first + (x - area.min.x) / group,
                         end = first + (x + 2 - area.min.x) / group;
            for (const auto* f : m.frames)
                if (f->serial >= begin && f->serial < end) {
                    cpu = std::max(cpu, f->workMs.value_or(f->intervalMs));
                    if (f->gpu) {
                        gpu = std::max(gpu, f->gpu->durationMs);
                        hasGpu = true;
                    }
                }
            DUCT_TRY(bar(x, 1, cpu, C::TextSecondary));
            if (hasGpu)
                DUCT_TRY(bar(x + 1, 1, gpu, C::Info));
        }
    }
    if (!m.frames.empty()) {
        const float step = s.visibleFrames <= 100   ? 10.0F
                           : s.visibleFrames <= 350 ? 50.0F
                           : s.visibleFrames <= 700 ? 100.0F
                                                    : 500.0F;
        for (double serial = std::ceil(first / step) * step; serial <= last; serial += step)
            if (serial >= 0) {
                const auto text = std::format("{}", static_cast<std::uint64_t>(serial));
                DUCT_TRY_ASSIGN(auto size, p.canvas.MeasureText(p.annotation, text));
                DUCT_TRY(p.Text(Box(std::clamp(frameX(serial), area.min.x, area.max.x - size.x),
                                    area.max.y, size.x, p.S(16)),
                                text, p.annotation, C::TextDisabled));
            }
        if (s.selection && s.selection->first == s.selection->last) {
            const float x = frameX(static_cast<double>(s.selection->first)) + group * .5F;
            if (x >= area.min.x && x <= area.max.x) {
                DUCT_TRY(p.AxisLine({x, area.min.y}, {x, area.max.y}, C::Accent));
                const auto text = std::to_string(s.selection->first);
                DUCT_TRY_ASSIGN(auto size, p.canvas.MeasureText(p.annotation, text));
                DUCT_TRY(p.Text(Box(std::clamp(x - size.x * .5F, area.min.x, area.max.x - size.x),
                                    area.max.y, size.x, p.S(16)),
                                text, p.annotation, C::Accent));
            }
        }
        double visibleFirst = std::numeric_limits<double>::max(), visibleLast = 0;
        for (const auto* f : m.frames)
            if (f->startMs + f->intervalMs > s.axisStartMs &&
                f->startMs < s.axisStartMs + s.axisSpanMs) {
                visibleFirst = std::min(visibleFirst, static_cast<double>(f->serial));
                visibleLast = static_cast<double>(f->serial + 1);
            }
        if (visibleFirst <= last && visibleLast >= first) {
            const auto box = Box(std::max(area.min.x, frameX(visibleFirst)), area.min.y,
                                 std::min(area.max.x, frameX(visibleLast)) -
                                     std::max(area.min.x, frameX(visibleFirst)),
                                 area.Height());
            if (box.Width() > 0)
                DUCT_TRY(p.Stroke(box, p.Color(C::BorderStrong)));
        }
    }
    const auto hitArea = Box(area.min.x, area.min.y, area.Width(), area.Height() + p.S(16));
    if (p.Hover(hitArea)) {
        const auto* frame = FrameAt(m, s, area, p.desc.input.pointerPosition.x);
        if (frame) {
            p.Tip("frame" + std::to_string(frame->serial), std::format("Frame {}", frame->serial),
                  "Interval " + Time(frame->intervalMs) + "\nCPU work " + Time(frame->workMs) +
                      "\nGPU " +
                      Time(frame->gpu ? std::optional{frame->gpu->durationMs} : std::nullopt),
                  area);
            if (p.desc.input.primaryPointerPressed) {
                s.gesture = Gesture::FrameSelection;
                s.gestureFrame = frame->serial;
                s.anchor = p.desc.input.pointerPosition;
                ChooseFrames(s, m, frame->serial, frame->serial);
            }
        } else if (p.desc.input.primaryPointerPressed)
            ClearSelection(s, m);
        if (p.desc.input.middlePointerPressed) {
            s.gesture = Gesture::FramePan;
            s.anchor = p.desc.input.pointerPosition;
            s.gestureValue = last;
        }
        if (p.desc.input.scrollDelta.y != 0) {
            const float old = s.visibleFrames,
                        amount = (p.desc.input.pointerPosition.x - area.min.x) / area.Width();
            s.visibleFrames =
                std::clamp(old * std::pow(.85F, p.desc.input.scrollDelta.y), 60.0F, 1000.0F);
            s.frameEnd = last + (s.visibleFrames - old) * (1 - amount);
        }
    }
    if (s.gesture == Gesture::FrameSelection && p.desc.input.primaryPointerDown) {
        if (const auto* f = FrameAt(
                m, s, area, std::clamp(p.desc.input.pointerPosition.x, area.min.x, area.max.x - 1)))
            ChooseFrames(s, m, s.gestureFrame, f->serial);
    }
    if (s.gesture == Gesture::FramePan && p.desc.input.middlePointerDown) {
        const double end = s.gestureValue - (p.desc.input.pointerPosition.x - s.anchor.x) / group;
        if (!m.frames.empty())
            s.frameEnd = std::clamp(end, static_cast<double>(m.frames.front()->serial),
                                    static_cast<double>(m.frames.back()->serial));
    }
    const auto* active = Active(m, s);
    std::vector<std::pair<std::string, std::string>> readout;
    Bound bound = Bound::None;
    if (s.selection && s.selection->first != s.selection->last) {
        readout = {{"Frames", std::format("{}–{}", s.selection->first, s.selection->last)},
                   {"Avg interval", Time(m.stats.intervalMs)},
                   {"Avg CPU work", Time(m.stats.workMs)},
                   {"Avg GPU", Time(m.stats.gpuMs)},
                   {"P99 GPU", Time(m.stats.gpuMs ? std::optional{m.stats.gpuP99} : std::nullopt)}};
    } else if (active) {
        bound = Classify(*active);
        readout = {
            {"Frame", std::to_string(active->serial)},
            {"Interval", Time(active->intervalMs)},
            {"CPU work", Time(active->workMs)},
            {"GPU", Time(active->gpu ? std::optional{active->gpu->durationMs} : std::nullopt)},
            {"Bound", std::string(BoundName(bound))}};
    }
    const auto read = Box(r.min.x, r.max.y - p.S(24), r.Width(), p.S(24));
    DUCT_TRY(p.Fill(read, C::SurfaceMetadata));
    DUCT_TRY(p.AxisLine(read.min, {read.max.x, read.min.y}, C::Divider));
    float readX = read.min.x + p.S(8);
    for (const auto& [label, text] : readout) {
        if (readX > read.min.x + p.S(8)) {
            DUCT_TRY(p.Text(Box(readX, read.min.y, p.S(18), read.Height()), "|", p.body,
                            C::TextDisabled));
            readX += p.S(18);
        }
        DUCT_TRY_ASSIGN(auto labelSize, p.canvas.MeasureText(p.body, label));
        DUCT_TRY(p.Text(Box(readX, read.min.y, labelSize.x, read.Height()), label, p.body,
                        C::TextSecondary));
        readX += labelSize.x + p.S(5);
        DUCT_TRY_ASSIGN(auto textSize, p.canvas.MeasureText(p.body, text));
        DUCT_TRY(p.Text(Box(readX, read.min.y, textSize.x, read.Height()), text, p.body,
                        label == "Bound" && (bound == Bound::Cpu || bound == Bound::Gpu)
                            ? C::Accent
                            : C::TextPrimary));
        readX += textSize.x + p.S(8);
    }
    return Result<void>::Ok();
}
auto DrawHotspots(Painter& p) -> Result<void> {
    const auto& m = *p.desc.model;
    auto& s = p.result.state;
    const auto r = p.result.geometry.hotspots;
    DUCT_TRY_ASSIGN(const auto tabStyle, editor_widgets::ResolvePaneTabStyle(p.context));
    const float tabHeight = tabStyle.tabHeight;
    DUCT_TRY(p.Fill(r, C::SurfacePreview));
    DUCT_TRY(p.Fill(Box(r.min.x, r.min.y, r.Width(), tabHeight), C::SurfaceCanvas));
    float tabsEnd = r.min.x;
    for (const bool cpu : {false, true}) {
        const auto label = cpu ? "CPU" : "GPU";
        DUCT_TRY_ASSIGN(auto measured, p.canvas.MeasureText(tabStyle.font, label));
        const float width = measured.x + 2 * tabStyle.horizontalPadding;
        DUCT_TRY_ASSIGN(auto tab,
                        editor_widgets::Tab(p.context, p.canvas,
                                            {.id = {cpu ? "profiler.cpu" : "profiler.gpu"},
                                             .rect = Box(tabsEnd, r.min.y, width, tabHeight),
                                             .label = label,
                                             .kind = editor_widgets::TabKind::Pane,
                                             .fontRole = ui_theme::FontRole::Body,
                                             .selected = s.cpuTab == cpu,
                                             .interactionEnabled = p.desc.interactionEnabled,
                                             .scale = p.desc.scale}));
        if (tab.interaction.pressed && s.cpuTab != cpu) {
            s.cpuTab = cpu;
            s.tableScroll = 0;
        }
        tabsEnd += width + p.S(4);
    }
    const bool cpu = s.cpuTab;
    const auto count = m.range.last >= m.range.first && m.range.last
                           ? std::ranges::count_if(m.displayFrames,
                                                   [&](const auto* f) {
                                                       return f->serial >= m.range.first &&
                                                              f->serial <= m.range.last;
                                                   })
                           : 0;
    const auto summary = count == 0 ? std::string{}
                         : count == 1
                             ? std::format("Frame {}", m.range.first)
                             : std::format("Frames {}–{} ({})", m.range.first, m.range.last, count);
    const float tagWidth = cpu && m.cpuTruncated ? p.S(66) : 0;
    const float summaryEnd = r.max.x - p.S(8) - tagWidth;
    DUCT_TRY(p.Text(Box(tabsEnd + p.S(4), r.min.y, summaryEnd - tabsEnd - p.S(4), tabHeight),
                    summary, p.annotation, C::TextSecondary, true));
    if (tagWidth) {
        const auto tag = p.Align(Box(summaryEnd + p.S(8), r.min.y, tagWidth - p.S(8), tabHeight));
        float x = tag.min.x;
        DUCT_TRY(p.WarningTag(x, tag.min.y, "truncated"));
        if (p.Hover(tag))
            p.Tip("cpu.truncated",
                  m.cpuScopeLimit ? std::format("Scope limit reached ({})", m.cpuScopeLimit)
                                  : "Scope limit reached",
                  "", tag);
    }
    if (!cpu && m.gpuStatus != GpuStatus::Ready) {
        const auto text = m.gpuStatus == GpuStatus::Waiting ? "Waiting for GPU results"
                                                            : "GPU timing unavailable";
        DUCT_TRY_ASSIGN(auto size, p.canvas.MeasureText(p.body, text));
        return p.Text(Box(r.min.x + (r.Width() - size.x) * .5F, r.min.y + tabHeight, size.x,
                          r.Height() - tabHeight),
                      text, p.body, C::TextDisabled);
    }
    std::vector<const Row*> rows;
    const auto& sourceRows = cpu ? m.cpuRows : m.rows;
    rows.reserve(sourceRows.size());
    for (const auto& row : sourceRows)
        rows.push_back(&row);
    const auto sort = cpu ? static_cast<std::size_t>(s.cpuSort) : static_cast<std::size_t>(s.sort);
    auto& ascending = cpu ? s.cpuAscending : s.ascending;
    const auto value = [&](const Row& row) {
        if (cpu) {
            switch (s.cpuSort) {
            case CpuSortColumn::Thread:
                return static_cast<double>(row.thread);
            case CpuSortColumn::Excl:
                return row.exclAvg;
            case CpuSortColumn::Max:
                return row.max;
            case CpuSortColumn::Calls:
                return static_cast<double>(row.instances.size());
            default:
                return row.avg;
            }
        }
        switch (s.sort) {
        case SortColumn::P99:
            return row.p99;
        case SortColumn::Max:
            return row.max;
        case SortColumn::Share:
            return row.share;
        default:
            return row.avg;
        }
    };
    std::ranges::sort(rows, [&](const auto* left, const auto* right) {
        const auto& a = *left;
        const auto& b = *right;
        int comparison = 0;
        if (sort == 0)
            comparison = cpu ? a.name.compare(b.name)
                             : m.passDisplayNames.at(a.name).compare(m.passDisplayNames.at(b.name));
        else if (!cpu && s.sort == SortColumn::Owner)
            comparison = OwnerName(a.owner).compare(OwnerName(b.owner));
        else
            comparison = value(a) < value(b) ? -1 : value(a) > value(b) ? 1 : 0;
        return comparison ? (ascending ? comparison < 0 : comparison > 0)
                          : std::tie(a.name, a.thread) < std::tie(b.name, b.thread);
    });
    const auto cellText = [&](const Row& row, std::size_t column) -> std::string {
        if (column == 0)
            return cpu ? row.name : m.passDisplayNames.at(row.name);
        if (cpu) {
            if (column == 1)
                return ThreadName(row.thread);
            if (column == 5)
                return std::to_string(row.instances.size());
            return Number(column == 2 ? row.avg : column == 3 ? row.exclAvg : row.max);
        }
        if (column == 1)
            return std::string(OwnerName(row.owner));
        return Number(column == 2   ? row.avg
                      : column == 3 ? row.p99
                      : column == 4 ? row.max
                                    : row.share) +
               (column == 5 ? "%" : "");
    };
    std::vector<Row> totals;
    if (cpu && (!rows.empty() || m.cpuOwnerFrameCount))
        totals = {{.name = "Scene total", .max = m.cpuOwnerMax[0], .exclAvg = m.cpuOwners[0]},
                  {.name = "Editor total", .max = m.cpuOwnerMax[1], .exclAvg = m.cpuOwners[1]}};
    else if (!cpu)
        totals = {m.stats.unattributed, m.stats.owners[0], m.stats.owners[1]};
    const auto totalText = [&](const Row& row, std::size_t column) {
        if (cpu)
            return column == 3 || column == 4
                       ? (m.cpuOwnerFrameCount ? Number(column == 3 ? row.exclAvg : row.max) : "—")
                       : std::string{};
        if (column > 1 && row.name != "Unattributed" && !m.stats.ownerFrameCount)
            return std::string("—");
        return column == 0 ? row.name : cellText(row, column);
    };
    const float rowH = p.S(22), headerY = r.min.y + tabHeight;
    const float bodyHeight = std::min(
        static_cast<float>(rows.size()) * rowH,
        std::max(0.0F, r.Height() - tabHeight - rowH * static_cast<float>(totals.size() + 1)));
    const bool scroll = static_cast<float>(rows.size()) * rowH > bodyHeight;
    const float usable = r.Width() - p.S(16) - (scroll ? p.S(12) : 0);
    const std::array<std::string_view, 6> labels =
        cpu ? std::array<std::string_view, 6>{"Scope",    "Thread", "Incl avg",
                                              "Excl avg", "Max",    "Calls"}
            : std::array<std::string_view, 6>{"Pass", "Owner", "Avg", "P99", "Max", "Share"};
    std::array<float, 6> widths{};
    for (std::size_t i = 1; i < 6; ++i) {
        DUCT_TRY_ASSIGN(auto text, p.canvas.MeasureText(p.body, labels[i]));
        widths[i] = std::ceil(text.x) + p.S(2) + (i == sort ? p.S(12) : 0);
        if (i == 1 && !cpu) {
            DUCT_TRY_ASSIGN(auto owner, p.canvas.MeasureText(p.body, "Editor"));
            widths[i] = std::max(widths[i], std::ceil(owner.x) + p.S(2));
        }
        for (const auto* row : rows) {
            const auto textValue = cellText(*row, i);
            DUCT_TRY_ASSIGN(auto textSize, p.canvas.MeasureText(p.body, textValue));
            widths[i] = std::max(widths[i], std::ceil(textSize.x) + p.S(2));
        }
        for (const auto& row : totals)
            if (i > 1) {
                DUCT_TRY_ASSIGN(auto textSize, p.canvas.MeasureText(p.body, totalText(row, i)));
                widths[i] = std::max(widths[i], std::ceil(textSize.x) + p.S(2));
            }
    }
    std::array<float, 6> xs{};
    xs[0] = r.min.x + p.S(8);
    xs[5] = xs[0] + usable - widths[5];
    for (std::size_t i = 4; i > 0; --i)
        xs[i] = xs[i + 1] - p.S(12) - widths[i];
    widths[0] = std::max(0.0F, xs[1] - p.S(12) - xs[0]);
    const auto cellRect = [&](std::size_t column, float y) {
        const auto rect = Box(xs[column], y, widths[column], rowH);
        return cpu ? p.Align(rect) : rect;
    };
    DUCT_TRY(p.Fill(Box(r.min.x, headerY, r.Width(), rowH), C::SurfaceToolbar));
    for (std::size_t i = 0; i < 6; ++i) {
        const auto cell = cellRect(i, headerY);
        const bool sorted = i == sort;
        auto textCell = cell;
        if (sorted)
            textCell.max.x -= p.S(12);
        DUCT_TRY(
            p.Text(textCell, labels[i], p.body, sorted ? C::TextPrimary : C::TextDisabled, i >= 2));
        if (sorted) {
            const auto icon = Box(cell.max.x - p.S(8), cell.min.y + p.S(7), p.S(8), p.S(8));
            DUCT_TRY(p.canvas.AddIcon(ascending ? ui_theme::EditorIconRole::EditorChevronUp
                                                : ui_theme::EditorIconRole::EditorChevronDown,
                                      icon.min, icon.max, p.Color(C::TextPrimary)));
        }
        DUCT_TRY_ASSIGN(auto hit, p.canvas.HitTarget({.id = {labels[i]},
                                                      .rect = cell,
                                                      .disabled = !p.desc.interactionEnabled}));
        if (hit.pressed) {
            ascending = sort == i ? !ascending : false;
            if (cpu)
                s.cpuSort = static_cast<CpuSortColumn>(i);
            else
                s.sort = static_cast<SortColumn>(i);
        }
    }
    if (m.frames.empty() || (cpu ? rows.empty() : !m.stats.gpuMs))
        return Result<void>::Ok();
    const auto body = Box(r.min.x, headerY + rowH, r.Width() - (scroll ? p.S(12) : 0), bodyHeight);
    s.tableScroll = std::clamp(
        s.tableScroll, 0.0F,
        std::max(0.0F, static_cast<float>(rows.size()) * 22 - bodyHeight / p.desc.scale.Value()));
    if (p.Hover(body))
        s.tableScroll = std::clamp(s.tableScroll - p.desc.input.scrollDelta.y * 44, 0.0F,
                                   std::max(0.0F, static_cast<float>(rows.size()) * 22 -
                                                      bodyHeight / p.desc.scale.Value()));
    if (bodyHeight > 0) {
        DUCT_TRY_ASSIGN(auto clip, p.canvas.BeginClipScope({body.min, body.max}));
        for (std::size_t index = 0; index < rows.size(); ++index) {
            const auto& row = *rows[index];
            const float y = body.min.y + static_cast<float>(index) * rowH - p.S(s.tableScroll);
            if (y + rowH <= body.min.y || y >= body.max.y)
                continue;
            const auto rect = Box(body.min.x, y, body.Width(), rowH);
            const auto rowId =
                cpu ? std::format("profiler.scope.{}.{}", row.thread, row.name) : row.name;
            DUCT_TRY_ASSIGN(auto hit, p.canvas.HitTarget({.id = {rowId},
                                                          .rect = rect,
                                                          .disabled = !p.desc.interactionEnabled}));
            if (hit.hovered)
                DUCT_TRY(p.Fill(rect, C::SurfaceRaised));
            if (cpu ? s.selectedScope == ScopeIdentity{row.name, row.thread}
                    : s.selectedPass == row.name) {
                DUCT_TRY(p.Fill(rect, C::SurfaceSelected));
                DUCT_TRY(p.Fill(Box(rect.min.x, y, p.S(2), rowH), C::Accent));
            }
            for (std::size_t i = 0; i < 6; ++i)
                DUCT_TRY(p.Text(cellRect(i, y), cellText(row, i), p.body,
                                i == 1 ? C::TextSecondary : C::TextPrimary, i >= 2, i == 0));
            if (!cpu && hit.hovered && p.Hover(cellRect(0, y)))
                p.Tip("profiler.row." + row.name, row.name, "", cellRect(0, y), true);
            if (hit.pressed) {
                if (cpu) {
                    s.selectedScope = ScopeIdentity{row.name, row.thread};
                    s.selectedPass.clear();
                    s.event.reset();
                    const auto* active = Active(m, s);
                    s.timelineSerial = active ? std::optional{active->serial} : std::nullopt;
                } else
                    SelectPass(s, m, row.name);
            }
            if (hit.doublePressed)
                if (const auto* frame = Find(m.displayFrames, row.maximum.serial))
                    if (const auto event = EventAt(*frame, row.maximum))
                        SelectEvent(s, m, *event, true);
        }
        DUCT_TRY(clip.End());
    }
    if (scroll) {
        DUCT_TRY_ASSIGN(
            auto scrollbar,
            editor_widgets::Scrollbar(p.context, p.canvas,
                                      {.id = {"profiler.hotspots.scroll"},
                                       .rect = Box(body.max.x, body.min.y, p.S(12), body.Height()),
                                       .kind = editor_widgets::ScrollbarKind::Inspector,
                                       .contentHeight = static_cast<float>(rows.size()) * rowH,
                                       .offset = p.S(s.tableScroll),
                                       .dragDeltaY = p.desc.input.pointerDelta.y,
                                       .scale = p.desc.scale,
                                       .interactionEnabled = p.desc.interactionEnabled}));
        s.tableScroll = scrollbar.offset / p.desc.scale.Value();
    }
    for (std::size_t index = 0; index < totals.size(); ++index) {
        const auto& row = totals[index];
        const float y = body.max.y + static_cast<float>(index) * rowH;
        if (index == (cpu ? 0 : 1))
            DUCT_TRY(p.AxisLine({r.min.x, y}, {r.max.x, y}, C::Divider));
        const float nameWidth = widths[0] + p.S(12) + widths[1];
        DUCT_TRY(
            p.Text(Box(xs[0], y,
                       nameWidth - (!cpu && index == 0 && m.stats.truncated ? p.S(58) : 0), rowH),
                   row.name, p.body, C::TextSecondary, false, true));
        if (!cpu && index == 0 && m.stats.truncated) {
            float x = xs[0] + nameWidth - p.S(58);
            DUCT_TRY(p.WarningTag(x, y + p.S(2), "truncated"));
            if (p.Hover(Box(x - p.S(66), y, p.S(66), rowH))) {
                const auto limits =
                    m.stats.minPassLimit == m.stats.maxPassLimit
                        ? std::to_string(m.stats.minPassLimit)
                        : std::format("{}–{}", m.stats.minPassLimit, m.stats.maxPassLimit);
                p.Tip("truncated",
                      m.stats.maxPassLimit ? std::format("Pass limit reached ({})", limits)
                                           : "Pass limit reached",
                      "", Box(x - p.S(66), y, p.S(66), rowH));
            }
        }
        for (std::size_t i = 2; i < 6; ++i)
            DUCT_TRY(p.Text(cellRect(i, y), totalText(row, i), p.body, C::TextSecondary, true));
    }
    return Result<void>::Ok();
}

auto SearchMatches(const Model& m, const State& s) -> std::vector<Event> {
    std::vector<Event> result;
    if (s.search.empty())
        return result;
    const auto needle = Lower(s.search);
    if (const auto* frame = Active(m, s))
        for (auto& e : Events(*frame))
            if (MatchesSearch(m, e, needle))
                result.push_back(std::move(e));
    std::ranges::sort(result, {}, &Event::startMs);
    return result;
}
auto JumpMatch(State& s, const Model& m, const std::vector<Event>& matches, int direction) -> void {
    if (matches.empty()) {
        s.searchIndex.reset();
        return;
    }
    const auto count = static_cast<std::ptrdiff_t>(matches.size());
    const auto at = s.searchIndex   ? static_cast<std::ptrdiff_t>(*s.searchIndex) + direction
                    : direction > 0 ? 0
                                    : count - 1;
    s.searchIndex = static_cast<std::size_t>((at + count) % count);
    SelectEvent(s, m, matches[*s.searchIndex]);
}
auto DrawTimeline(Painter& p) -> Result<void> {
    const auto& m = *p.desc.model;
    auto& s = p.result.state;
    const auto r = p.result.geometry.timeline;
    DUCT_TRY(p.Fill(r, C::SurfaceCanvas));
    DUCT_TRY(p.Fill(Box(r.min.x, r.min.y + p.S(28), p.S(s.trackWidth), r.Height() - p.S(28)),
                    C::SurfacePreview));
    DUCT_TRY(p.Header(Box(r.min.x, r.min.y, r.Width(), p.S(28)), "profiler.timeline.header",
                      "Timeline"));
    const auto* active = Active(m, s);
    const auto prev = Box(r.min.x + p.S(76), r.min.y + p.S(3), p.S(22), p.S(22)),
               next = Box(r.min.x + p.S(100), r.min.y + p.S(3), p.S(22), p.S(22));
    DUCT_TRY_ASSIGN(const auto previous, p.Arrow("profiler.previous.frame", prev, false,
                                                 !active || active == m.displayFrames.front()));
    DUCT_TRY_ASSIGN(const auto following, p.Arrow("profiler.next.frame", next, true,
                                                  !active || active == m.displayFrames.back()));
    if (previous)
        NavigateFrame(s, m, -1);
    if (following)
        NavigateFrame(s, m, 1);
    if (p.Hover(prev))
        p.Tip("previous.frame", "Previous frame", "[", prev);
    if (p.Hover(next))
        p.Tip("next.frame", "Next frame", "]", next);
    if (active)
        DUCT_TRY(p.Text(Box(r.min.x + p.S(130), r.min.y, p.S(120), p.S(28)),
                        std::format("Frame {}", active->serial), p.body, C::TextSecondary));
    const auto select = Box(r.max.x - p.S(128), r.min.y + p.S(3), p.S(120), p.S(22));
    const std::array<editor_widgets::SelectOptionDesc, 3> options{
        {{{"all"}, "All tracks"}, {{"cpu"}, "CPU"}, {{"gpu"}, "GPU"}}};
    DUCT_TRY_ASSIGN(auto filter, editor_widgets::Select(
                                     p.context, p.canvas,
                                     {.id = {"profiler.filter"},
                                      .rect = select,
                                      .options = options,
                                      .selectedOption = {s.filter == TrackFilter::All   ? "all"
                                                         : s.filter == TrackFilter::Cpu ? "cpu"
                                                                                        : "gpu"},
                                      .fontRole = ui_theme::FontRole::Body,
                                      .disabled = !p.desc.interactionEnabled}));
    if (filter.committedOption)
        s.filter = filter.committedOption->value == "all"   ? TrackFilter::All
                   : filter.committedOption->value == "cpu" ? TrackFilter::Cpu
                                                            : TrackFilter::Gpu;
    const auto search = Box(select.min.x - p.S(228), select.min.y, p.S(220), p.S(22));
    DUCT_TRY_ASSIGN(auto searchField,
                    editor_widgets::SearchField(p.context, p.canvas,
                                                {.id = {"profiler.search"},
                                                 .rect = search,
                                                 .kind = editor_widgets::SearchFieldKind::WorkTray,
                                                 .placeholder = "Search",
                                                 .value = &s.search,
                                                 .font = ui_theme::FontRole::Body,
                                                 .scale = p.desc.scale,
                                                 .trailingWidth = p.S(78),
                                                 .focus = s.focusSearch}));
    s.focusSearch = false;
    if (searchField.input.edited)
        s.searchIndex.reset();
    const auto matches = SearchMatches(m, s);
    {
        if (matches.empty())
            s.searchIndex.reset();
        else if (!s.searchIndex || *s.searchIndex >= matches.size()) {
            s.searchIndex = 0;
            SelectEvent(s, m, matches.front());
        }
        const auto count =
            std::format("{}/{}", s.searchIndex ? *s.searchIndex + 1 : 0, matches.size());
        DUCT_TRY(p.Text(Box(search.max.x - p.S(80), search.min.y, p.S(37), search.Height()), count,
                        p.annotation, C::TextSecondary, true));
        DUCT_TRY_ASSIGN(const auto back,
                        p.Arrow("profiler.previous.match",
                                Box(search.max.x - p.S(40), search.min.y, p.S(18), search.Height()),
                                false, matches.empty()));
        DUCT_TRY_ASSIGN(const auto forward,
                        p.Arrow("profiler.next.match",
                                Box(search.max.x - p.S(20), search.min.y, p.S(18), search.Height()),
                                true, matches.empty()));
        if (back)
            JumpMatch(s, m, matches, -1);
        if (forward)
            JumpMatch(s, m, matches, 1);
        if (searchField.input.active) {
            DUCT_TRY_ASSIGN(const auto enter, dgui::KeyPressed(p.context, dgui::Key::Enter, false));
            if (enter.pressed)
                JumpMatch(s, m, matches, p.desc.input.shiftDown ? -1 : 1);
        }
    }
    const float left = r.min.x + p.S(s.trackWidth) + p.S(4), rulerTop = r.min.y + p.S(28);
    const auto track =
        Box(left, rulerTop + p.S(20), r.max.x - left - p.S(12), r.max.y - rulerTop - p.S(20));
    const auto axis = Box(left, rulerTop, track.Width(), p.S(20));
    const double origin = active ? active->startMs : 0;
    const auto x = [&](double absolute) {
        return left + static_cast<float>((absolute - s.axisStartMs) / s.axisSpanMs) * track.Width();
    };
    double step = std::max(10.0, std::ceil(s.axisSpanMs * p.S(54) / track.Width() / 10) * 10);
    for (const auto candidate : {.1, .5, 1., 2., 5., 10.})
        if (track.Width() * candidate / s.axisSpanMs >= p.S(54)) {
            step = candidate;
            break;
        }
    for (double tick = std::ceil((s.axisStartMs - origin) / step) * step;
         tick <= s.axisStartMs - origin + s.axisSpanMs; tick += step) {
        const float at = x(origin + tick);
        auto label = std::format("{:.1f}", std::abs(tick) < .00001 ? 0 : tick);
        if (label.ends_with(".0"))
            label.resize(label.size() - 2);
        label += " ms";
        DUCT_TRY_ASSIGN(auto size, p.canvas.MeasureText(p.annotation, label));
        DUCT_TRY(p.Text(
            Box(std::clamp(at, axis.min.x, axis.max.x - size.x), axis.min.y, size.x, axis.Height()),
            label, p.annotation, C::TextDisabled));
    }
    const bool showCpu = !m.displayFrames.empty() && s.filter != TrackFilter::Gpu;
    float cpuHeight = 0;
    std::vector<std::pair<CpuTrack, float>> cpuTracks;
    if (showCpu) {
        const auto main = std::ranges::find(m.cpuTracks, 0U, &CpuTrack::thread);
        const auto lanes = main == m.cpuTracks.end() ? 1U : main->depth + 2;
        cpuTracks.push_back({{0, lanes - 1}, 0});
        cpuHeight = p.S(static_cast<float>(lanes) * 18 + 1);
        for (const auto& cpuTrack : m.cpuTracks)
            if (cpuTrack.thread != 0) {
                cpuTracks.push_back({cpuTrack, cpuHeight});
                cpuHeight += p.S(static_cast<float>(cpuTrack.depth + 1) * 18 + 1);
            }
    }
    const bool showGpu =
        !m.displayFrames.empty() && m.gpuStatus == GpuStatus::Ready && s.filter != TrackFilter::Cpu;
    const float gpuHeight =
        showGpu ? p.S(static_cast<float>(s.gpuCollapsed ? 2 : m.passRows.size() + 1) * 18) : 0;
    const float contentHeight = cpuHeight + gpuHeight;
    const float maxScroll = std::max(0.0F, (contentHeight - track.Height()) / p.desc.scale.Value());
    s.trackScroll = std::clamp(s.trackScroll, 0.0F, maxScroll);
    const auto allTracks = Box(r.min.x, track.min.y, r.Width(), track.Height());
    if (p.Hover(allTracks) && p.desc.input.scrollDelta.y && p.desc.input.pointerPosition.x < left)
        s.trackScroll =
            std::clamp(s.trackScroll - p.desc.input.scrollDelta.y * 36, 0.0F, maxScroll);
    if (p.Hover(track)) {
        if (p.desc.input.scrollDelta.y) {
            const double fraction = (p.desc.input.pointerPosition.x - left) / track.Width();
            const double point = s.axisStartMs + fraction * s.axisSpanMs;
            s.axisSpanMs = std::clamp(s.axisSpanMs * std::pow(.8, p.desc.input.scrollDelta.y), .05,
                                      active ? FullSpan(*active) : 20);
            s.axisStartMs = point - fraction * s.axisSpanMs;
            s.timelineSerial = active ? std::optional{active->serial} : std::nullopt;
        }
        if (p.desc.input.middlePointerPressed || p.desc.input.secondaryPointerPressed) {
            s.gesture = Gesture::TimelinePan;
            s.anchor = p.desc.input.pointerPosition;
            s.gestureValue = s.axisStartMs;
            s.timelineSerial = active ? std::optional{active->serial} : std::nullopt;
        }
    }
    if (s.gesture == Gesture::TimelinePan &&
        (p.desc.input.middlePointerDown || p.desc.input.secondaryPointerDown))
        s.axisStartMs = s.gestureValue - (p.desc.input.pointerPosition.x - s.anchor.x) /
                                             track.Width() * s.axisSpanMs;
    {
        DUCT_TRY_ASSIGN(auto clip,
                        p.canvas.BeginClipScope({allTracks.min, {track.max.x, allTracks.max.y}}));
        const float cpuY = track.min.y - p.S(s.trackScroll), gpuY = cpuY + cpuHeight;
        for (const auto& [thread, offset] : cpuTracks) {
            const float top = cpuY + offset;
            DUCT_TRY(p.Text(Box(r.min.x + p.S(24), top, p.S(s.trackWidth - 28), p.S(18)),
                            "CPU " + ThreadName(thread.thread), p.body, C::TextPrimary));
            const float bottom = top + p.S(static_cast<float>(thread.depth + 1) * 18);
            DUCT_TRY(p.AxisLine({r.min.x, bottom}, {track.max.x, bottom}, C::Divider));
        }
        if (showGpu) {
            const auto head = Box(r.min.x + p.S(8), gpuY, p.S(s.trackWidth - 12), p.S(18));
            DUCT_TRY_ASSIGN(auto hit, p.canvas.HitTarget({.id = {"profiler.gpu.track"},
                                                          .rect = head,
                                                          .disabled = !p.desc.interactionEnabled}));
            if (hit.pressed)
                s.gpuCollapsed = !s.gpuCollapsed;
            const auto arrow = p.Color(hit.hovered ? C::TextPrimary : C::TextSecondary);
            const auto arrowRect = Box(head.min.x + p.S(1), head.min.y + p.S(5), p.S(8), p.S(8));
            DUCT_TRY(p.canvas.AddIcon(s.gpuCollapsed ? ui_theme::EditorIconRole::EditorChevronRight
                                                     : ui_theme::EditorIconRole::EditorChevronDown,
                                      arrowRect.min, arrowRect.max, arrow));
            DUCT_TRY(p.Text(Box(r.min.x + p.S(24), gpuY, p.S(s.trackWidth - 28), p.S(18)),
                            "GPU Graphics", p.body, C::TextPrimary));
            if (hit.hovered && active && active->gpu && !active->gpu->queueSummary.empty())
                p.Tip("profiler.gpu.queues", "GPU queues", active->gpu->queueSummary, head);
            const bool calibrated = !active || !active->gpu || active->gpu->calibrated;
            if (!calibrated) {
                const auto warning = Box(r.min.x + p.S(109), gpuY, p.S(12), p.S(18));
                DUCT_TRY(p.Text(warning, "!", p.body, C::Warning));
                if (p.Hover(warning))
                    p.Tip("clock", "Clock not calibrated", "", warning);
            }
            if (!s.gpuCollapsed)
                for (std::size_t i = 0; i < m.passRows.size(); ++i) {
                    const auto row = Box(r.min.x, gpuY + p.S(static_cast<float>(i + 1) * 18),
                                         p.S(s.trackWidth), p.S(18));
                    const auto id = "profiler.pass." + m.passRows[i];
                    DUCT_TRY_ASSIGN(
                        auto passHit,
                        p.canvas.HitTarget(
                            {.id = {id}, .rect = row, .disabled = !p.desc.interactionEnabled}));
                    if (s.selectedPass == m.passRows[i])
                        DUCT_TRY(p.Fill(row, C::SurfaceSelected));
                    else if (passHit.hovered)
                        DUCT_TRY(p.Fill(row, C::SurfaceRaised));
                    DUCT_TRY(p.Text(
                        Box(row.min.x + p.S(20), row.min.y, row.Width() - p.S(24), row.Height()),
                        m.passDisplayNames.at(m.passRows[i]), p.body,
                        passHit.hovered || s.selectedPass == m.passRows[i] ? C::TextPrimary
                                                                           : C::TextSecondary,
                        false, true));
                    if (passHit.hovered)
                        p.Tip(id, m.passRows[i], "", row, true);
                    if (passHit.pressed) {
                        SelectPass(s, m, m.passRows[i]);
                    }
                }
        }
        for (const auto* frame : m.displayFrames) {
            const bool frameVisible = frame->startMs + FullSpan(*frame) >= s.axisStartMs &&
                                      frame->startMs <= s.axisStartMs + s.axisSpanMs;
            if (!frameVisible && (frame->scopes.empty() || frame->scopeEndMs < s.axisStartMs ||
                                  frame->scopeStartMs > s.axisStartMs + s.axisSpanMs))
                continue;
            const float boundary = x(frame->startMs);
            if (boundary >= track.min.x && boundary <= track.max.x)
                for (float y = track.min.y; y < track.max.y; y += p.S(6))
                    DUCT_TRY(p.AxisLine({boundary, y},
                                        {boundary, std::min(y + p.S(2), track.max.y)}, C::Divider));
            for (const auto& event : Events(*frame)) {
                const bool cpu = event.id.kind == EventKind::CpuFrame ||
                                 event.id.kind == EventKind::Wait ||
                                 event.id.kind == EventKind::Scope;
                if (!frameVisible && event.id.kind != EventKind::Scope)
                    continue;
                if ((cpu && !cpuHeight) || (!cpu && !showGpu))
                    continue;
                float y = cpu ? cpuY : gpuY;
                if (event.id.kind == EventKind::Scope) {
                    const auto thread = std::ranges::find_if(cpuTracks, [&](const auto& item) {
                        return item.first.thread == event.thread;
                    });
                    if (thread == cpuTracks.end())
                        continue;
                    y += thread->second +
                         p.S(static_cast<float>(event.depth + (event.thread == 0 ? 1 : 0)) * 18);
                }
                if (event.id.kind == EventKind::Pass) {
                    const auto row = std::ranges::find(m.passRows, event.name);
                    if (row == m.passRows.end())
                        continue;
                    y +=
                        p.S(s.gpuCollapsed ? 18
                                           : static_cast<float>(row - m.passRows.begin() + 1) * 18);
                }
                const float start = x(event.startMs), end = x(event.startMs + event.durationMs);
                if (end <= track.min.x || start >= track.max.x || y + p.S(18) <= track.min.y ||
                    y >= track.max.y)
                    continue;
                const float visibleStart = std::max(start, track.min.x);
                const float visibleEnd = std::min(end, track.max.x);
                const float center = (visibleStart + visibleEnd) * .5F;
                const float drawWidth =
                    std::min(track.Width(), std::max(p.S(2), visibleEnd - visibleStart));
                const float hitWidth =
                    std::min(track.Width(), std::max(p.S(6), visibleEnd - visibleStart));
                const auto rect = p.Align(
                    Box(std::clamp(center - drawWidth * .5F, track.min.x, track.max.x - drawWidth),
                        y + p.S(1), drawWidth, p.S(16)));
                const auto hitRect =
                    Box(std::clamp(center - hitWidth * .5F, track.min.x, track.max.x - hitWidth),
                        rect.min.y, hitWidth, rect.Height());
                const auto id = std::format("profiler.event.{}.{}.{}", event.id.serial,
                                            static_cast<int>(event.id.kind), event.id.index);
                DUCT_TRY_ASSIGN(
                    auto hit,
                    p.canvas.HitTarget({.id = {id},
                                        .rect = hitRect,
                                        .disabled = !p.desc.interactionEnabled,
                                        .allowOverlap = event.id.kind == EventKind::CpuFrame}));
                const bool match = !s.search.empty() && MatchesSearch(m, event, Lower(s.search));
                const auto tint = [&](dgui::Color color) {
                    return !s.search.empty() && !match
                               ? dgui::WithAlpha(
                                     color, static_cast<std::uint8_t>(((color >> 24) & 255) * .35))
                               : color;
                };
                const bool editor = event.owner == duct::profiler::Owner::Editor;
                const bool wait = event.id.kind == EventKind::Wait;
                const auto fill =
                    wait                                   ? p.Color(C::Divider)
                    : event.id.kind == EventKind::CpuFrame ? p.Color(C::SurfaceRaised)
                    : event.id.kind == EventKind::GpuFrame
                        ? dgui::WithAlpha(p.Color(C::Info), 90)
                        : p.Color(editor ? C::SurfaceRaisedHover : C::SurfaceSelected);
                DUCT_TRY(p.canvas.AddRectFilled(rect.min, rect.max, tint(fill), p.S(2)));
                const bool selected =
                    s.event ? s.event == event.id
                            : (event.id.kind == EventKind::Pass && s.selectedPass == event.name) ||
                                  (event.id.kind == EventKind::Scope &&
                                   s.selectedScope == ScopeIdentity{event.name, event.thread});
                auto border = event.id.kind == EventKind::CpuFrame ? p.Color(C::Border)
                              : editor ? p.Color(C::BorderStrong)
                                       : dgui::WithAlpha(p.Color(C::Info), 180);
                if (selected)
                    border = p.Color(C::Accent);
                else if (match)
                    border = p.Color(C::AccentHovered);
                if (!wait || selected || match)
                    DUCT_TRY(p.Stroke(rect, tint(border), 2));
                if (rect.Width() >= p.S(24)) {
                    const auto duration = Time(event.displayMs);
                    const auto& displayName = EventDisplayName(m, event);
                    DUCT_TRY_ASSIGN(auto nameSize, p.canvas.MeasureText(p.body, displayName));
                    DUCT_TRY_ASSIGN(auto timeSize, p.canvas.MeasureText(p.body, duration));
                    const bool showTime = nameSize.x + timeSize.x + p.S(20) <= rect.Width();
                    DUCT_TRY_ASSIGN(auto name,
                                    p.canvas.ElideText(p.body, displayName,
                                                       rect.Width() - p.S(12) -
                                                           (showTime ? timeSize.x + p.S(8) : 0),
                                                       dgui::TextElideMode::End));
                    const Vec text{rect.min.x + p.S(6),
                                   rect.min.y + (rect.Height() - p.body.sizePx) * .5F};
                    DUCT_TRY(p.canvas.AddText(
                        p.body, text, tint(p.Color(wait ? C::TextDisabled : C::TextPrimary)),
                        name.text));
                    if (showTime)
                        DUCT_TRY(p.canvas.AddText(p.body, {text.x + nameSize.x + p.S(8), text.y},
                                                  tint(p.Color(C::TextSecondary)), duration));
                }
                if (hit.hovered)
                    p.Tip(id, event.name,
                          "Duration " + Time(event.displayMs) + "\nStart " +
                              Time(event.startMs - frame->startMs),
                          rect, event.id.kind == EventKind::Pass);
                if (hit.pressed)
                    SelectEvent(s, m, event);
                if (hit.doublePressed)
                    SelectEvent(s, m, event, true);
            }
        }
        DUCT_TRY(clip.End());
    }
    if (maxScroll > 0) {
        DUCT_TRY_ASSIGN(auto scroll,
                        editor_widgets::Scrollbar(
                            p.context, p.canvas,
                            {.id = {"profiler.tracks.scroll"},
                             .rect = Box(r.max.x - p.S(12), track.min.y, p.S(12), track.Height()),
                             .kind = editor_widgets::ScrollbarKind::Inspector,
                             .contentHeight = contentHeight,
                             .offset = p.S(s.trackScroll),
                             .dragDeltaY = p.desc.input.pointerDelta.y,
                             .scale = p.desc.scale,
                             .interactionEnabled = p.desc.interactionEnabled}));
        s.trackScroll = scroll.offset / p.desc.scale.Value();
    }
    return Result<void>::Ok();
}
auto DrawDetails(Painter& p) -> Result<void> {
    const auto& m = *p.desc.model;
    auto& s = p.result.state;
    const auto r = p.result.geometry.details;
    DUCT_TRY(p.Fill(r, C::SurfacePanel));
    const auto event = SelectedEvent(m, s);
    const auto& rows = s.selectedScope ? m.cpuRows : m.rows;
    const auto row = std::ranges::find_if(rows, [&](const auto& row) {
        return s.selectedScope
                   ? row.name == s.selectedScope->name && row.thread == s.selectedScope->thread
                   : row.name == s.selectedPass;
    });
    if (!event && row == rows.end())
        return p.Text(Box(r.min.x + p.S(12), r.min.y + p.S(8), r.Width() - p.S(24), p.S(20)),
                      "No selection", p.title, C::TextDisabled);
    std::span<const EventId> instances;
    const auto name = event ? event->name : row->name;
    const auto kind = event ? event->id.kind : s.selectedScope ? EventKind::Scope : EventKind::Pass;
    const auto& displayName = kind == EventKind::Pass ? m.passDisplayNames.at(name) : name;
    const auto thread = event ? event->thread : row->thread;
    if ((kind == EventKind::Scope || kind == EventKind::Pass) && row != rows.end())
        instances = row->instances;
    else if (kind == EventKind::CpuFrame)
        instances = m.frameInstances[0];
    else if (kind == EventKind::Wait)
        instances = m.frameInstances[1];
    else if (kind == EventKind::GpuFrame)
        instances = m.frameInstances[2];
    const auto selectInstance = [&](EventId id, bool zoom = false) {
        if (const auto* frame = Find(m.displayFrames, id.serial))
            if (const auto value = EventAt(*frame, id))
                SelectEvent(s, m, *value, zoom);
    };
    const float pad = p.S(12), navWidth = instances.size() > 1 ? p.S(98) : 0;
    float y = r.min.y + p.S(8);
    const auto titleRect = Box(r.min.x + pad, y, r.Width() - 2 * pad - navWidth, p.S(18));
    DUCT_TRY(p.Text(titleRect, displayName, p.title, C::TextPrimary, false, true));
    if (kind == EventKind::Pass && p.Hover(titleRect))
        p.Tip("profiler.details." + name, name, "", titleRect, true);
    if (instances.size() > 1) {
        const auto at = event ? std::ranges::find(instances, event->id) : instances.end();
        const auto count =
            at == instances.end()
                ? std::to_string(instances.size())
                : std::format("{} / {}", at - instances.begin() + 1, instances.size());
        DUCT_TRY(p.Text(Box(r.max.x - navWidth - pad, y, p.S(50), p.S(18)), count, p.annotation,
                        C::TextSecondary, true));
        DUCT_TRY_ASSIGN(const auto previous,
                        p.Arrow("profiler.instance.previous",
                                Box(r.max.x - pad - p.S(42), y, p.S(20), p.S(18)), false,
                                at == instances.begin()));
        DUCT_TRY_ASSIGN(const auto next,
                        p.Arrow("profiler.instance.next",
                                Box(r.max.x - pad - p.S(20), y, p.S(20), p.S(18)), true,
                                at != instances.end() && at + 1 == instances.end()));
        if (previous)
            selectInstance(at == instances.end() ? instances.back() : *(at - 1));
        if (next)
            selectInstance(at == instances.end() ? instances.front() : *(at + 1));
    }
    const bool cpu =
        kind == EventKind::CpuFrame || kind == EventKind::Wait || kind == EventKind::Scope;
    const auto owner = event ? event->owner : std::optional{row->owner};
    const std::string subtitle =
        cpu ? "CPU · " + ThreadName(thread)
            : std::string("GPU · Graphics") + (owner ? " · " + std::string(OwnerName(*owner)) : "");
    y += p.S(18);
    DUCT_TRY(p.Text(Box(r.min.x + pad, y, r.Width() - 2 * pad, p.S(14)), subtitle, p.annotation,
                    C::TextSecondary));
    y += p.S(17);
    const auto number = Number(event ? event->displayMs : row->avg);
    DUCT_TRY_ASSIGN(auto size, p.canvas.MeasureText(p.value, number));
    DUCT_TRY(p.Text(Box(r.min.x + pad, y, size.x, p.S(26)), number, p.value, C::TextPrimary));
    DUCT_TRY(p.Text(Box(r.min.x + pad + size.x + p.S(5), y + p.S(7), p.S(22), p.S(18)), "ms",
                    p.body, C::TextSecondary));
    y += p.S(29);
    std::vector<std::pair<std::string, std::string>> values;
    if (event) {
        const auto* frame = Find(m.displayFrames, event->id.serial);
        values = {{"Frame", std::to_string(event->id.serial)},
                  {"Start", Time(event->startMs - (frame ? frame->startMs : 0))}};
        if (cpu)
            values.emplace_back("Self",
                                Time(kind == EventKind::Scope ? event->selfMs : event->displayMs));
        else
            values.emplace_back("Share",
                                frame && frame->gpu && frame->gpu->durationMs
                                    ? Number(event->durationMs / frame->gpu->durationMs * 100) + "%"
                                    : "—");
    } else {
        values = {{"Frames", std::format("{} / {}", row->frameCount, m.rangeFrameCount)},
                  {"P50", Time(row->p50)},
                  {"P99", Time(row->p99)},
                  {"Max", Time(row->max)},
                  {"Max at frame", std::to_string(row->maximum.serial)}};
    }
    const auto body = Box(r.min.x, y, r.Width(), std::max(0.0F, r.max.y - y));
    const float content = p.S(static_cast<float>(values.size()) * 20),
                maxScroll = std::max(0.0F, (content - body.Height()) / p.desc.scale.Value());
    s.detailsScroll = std::clamp(s.detailsScroll, 0.0F, maxScroll);
    if (p.Hover(body))
        s.detailsScroll =
            std::clamp(s.detailsScroll - p.desc.input.scrollDelta.y * 40, 0.0F, maxScroll);
    DUCT_TRY_ASSIGN(auto clip, p.canvas.BeginClipScope({body.min, body.max}));
    for (const auto& [key, text] : values) {
        const auto line =
            Box(r.min.x + pad, y - p.S(s.detailsScroll), r.Width() - 2 * pad, p.S(20));
        DUCT_TRY(p.Text(Box(line.min.x, line.min.y, p.S(96), line.Height()), key, p.body,
                        C::TextSecondary));
        const auto value =
            Box(line.min.x + p.S(96), line.min.y, line.Width() - p.S(96), line.Height());
        DUCT_TRY(p.Text(value, text, p.body, C::TextPrimary));
        if (key == "Max at frame") {
            DUCT_TRY_ASSIGN(auto hit, p.canvas.HitTarget({.id = {"profiler.maximum"},
                                                          .rect = value,
                                                          .disabled = !p.desc.interactionEnabled}));
            if (hit.pressed)
                selectInstance(row->maximum, true);
        }
        y += p.S(20);
    }
    DUCT_TRY(clip.End());
    if (maxScroll > 0) {
        DUCT_TRY_ASSIGN(auto scroll,
                        editor_widgets::Scrollbar(
                            p.context, p.canvas,
                            {.id = {"profiler.details.scroll"},
                             .rect = Box(r.max.x - p.S(12), body.min.y, p.S(12), body.Height()),
                             .kind = editor_widgets::ScrollbarKind::Inspector,
                             .contentHeight = content,
                             .offset = p.S(s.detailsScroll),
                             .dragDeltaY = p.desc.input.pointerDelta.y,
                             .scale = p.desc.scale,
                             .interactionEnabled = p.desc.interactionEnabled}));
        s.detailsScroll = scroll.offset / p.desc.scale.Value();
    }
    return Result<void>::Ok();
}
auto DrawSplitters(Painter& p) -> Result<void> {
    auto& s = p.result.state;
    const std::array<Gesture, 5> gestures{Gesture::Upper, Gesture::Sidebar, Gesture::Details,
                                          Gesture::FramesHeight, Gesture::TrackWidth};
    for (std::size_t i = 0; i < 5; ++i) {
        const auto rect = p.result.geometry.splitters[i];
        const bool vertical = i == 1 || i == 4;
        const auto id = std::format("profiler.splitter.{}", i);
        DUCT_TRY_ASSIGN(
            auto hit,
            p.canvas.HitTarget({.id = {id}, .rect = rect, .disabled = !p.desc.interactionEnabled}));
        if (p.desc.interactionEnabled && (hit.hovered || s.gesture == gestures[i]))
            DUCT_TRY(editor_widgets::DrawSplitterFeedback(p.context, p.canvas,
                                                          {.rect = rect,
                                                           .vertical = vertical,
                                                           .active = s.gesture == gestures[i],
                                                           .scale = p.desc.scale}));
        if (hit.hovered)
            DUCT_TRY(dgui::SetPointerCursorShape(
                p.context, vertical ? dgui::PointerCursorShape::ResizeEastWest
                                    : dgui::PointerCursorShape::ResizeNorthSouth));
        if (hit.active && p.desc.input.primaryPointerPressed) {
            s.gesture = gestures[i];
            s.anchor = p.desc.input.pointerPosition;
            s.gestureValue = i == 0   ? s.upperRatio
                             : i == 1 ? s.sidebarWidth
                             : i == 2 ? s.detailsRatio
                             : i == 3 ? s.framesHeight
                                      : s.trackWidth;
        }
    }
    if (p.desc.input.primaryPointerDown) {
        const float dx = (p.desc.input.pointerPosition.x - s.anchor.x) / p.desc.scale.Value(),
                    dy = (p.desc.input.pointerPosition.y - s.anchor.y) / p.desc.scale.Value();
        const float height = (p.desc.rect.Height() - p.S(32)) / p.desc.scale.Value();
        const float upper = p.result.geometry.viewport.Height() / p.desc.scale.Value();
        if (s.gesture == Gesture::Upper)
            s.upperRatio =
                std::clamp(static_cast<float>(s.gestureValue) + dy / height, 240 / height,
                           std::max(240.0F, height - s.framesHeight - 168) / height);
        if (s.gesture == Gesture::Sidebar)
            s.sidebarWidth =
                std::clamp(static_cast<float>(s.gestureValue) - dx, 320.0F,
                           std::max(320.0F, p.desc.rect.Width() / p.desc.scale.Value() - 324));
        if (s.gesture == Gesture::Details)
            s.detailsRatio = std::clamp(static_cast<float>(s.gestureValue) + dy / (upper - 4),
                                        120 / (upper - 4), 1 - 96 / (upper - 4));
        if (s.gesture == Gesture::FramesHeight)
            s.framesHeight = std::clamp(static_cast<float>(s.gestureValue) + dy, 96.0F,
                                        std::max(96.0F, height - upper - 168));
        if (s.gesture == Gesture::TrackWidth)
            s.trackWidth = std::clamp(static_cast<float>(s.gestureValue) + dx, 140.0F, 320.0F);
    }
    return Result<void>::Ok();
}
} // namespace

auto Classify(const Frame& frame) noexcept -> Bound {
    if (!frame.workMs || !frame.gpu)
        return Bound::None;
    if (std::max(*frame.workMs, frame.gpu->durationMs) < frame.intervalMs * .8)
        return Bound::Present;
    return *frame.workMs > frame.gpu->durationMs ? Bound::Cpu : Bound::Gpu;
}
auto EventAt(const Frame& frame, EventId id) -> std::optional<Event> {
    if (id.serial != frame.serial)
        return std::nullopt;
    switch (id.kind) {
    case EventKind::CpuFrame:
        if (id.index == 0)
            return Event{id,
                         "Frame",
                         frame.startMs,
                         frame.intervalMs,
                         frame.workMs.value_or(frame.intervalMs),
                         std::nullopt};
        break;
    case EventKind::Wait:
        if (frame.workMs && id.index < frame.waits.size()) {
            const auto& wait = frame.waits[id.index];
            return Event{
                id,          "Wait", frame.startMs + wait.startMs, wait.durationMs, wait.durationMs,
                std::nullopt};
        }
        break;
    case EventKind::Scope:
        if (id.index < frame.scopes.size()) {
            const auto& scope = frame.scopes[id.index];
            return Event{
                id,          scope.name,   scope.startMs, scope.durationMs, scope.durationMs,
                scope.owner, scope.thread, scope.depth,   scope.selfMs};
        }
        break;
    case EventKind::GpuFrame:
        if (frame.gpu && id.index == 0)
            return Event{id,
                         "GPU frame",
                         frame.startMs + frame.gpu->startMs,
                         frame.gpu->durationMs,
                         frame.gpu->durationMs,
                         std::nullopt};
        break;
    case EventKind::Pass:
        if (frame.gpu && id.index < frame.gpu->passes.size()) {
            const auto& pass = frame.gpu->passes[id.index];
            return Event{id,
                         pass.name,
                         frame.startMs + frame.gpu->startMs + pass.startMs,
                         pass.durationMs,
                         pass.durationMs,
                         pass.owner};
        }
        break;
    }
    return std::nullopt;
}
auto Events(const Frame& frame) -> std::vector<Event> {
    const std::array<std::pair<EventKind, std::size_t>, 5> groups{
        {{EventKind::CpuFrame, 1},
         {EventKind::Wait, frame.workMs ? 2 : 0},
         {EventKind::Scope, frame.scopes.size()},
         {EventKind::GpuFrame, frame.gpu ? 1 : 0},
         {EventKind::Pass, frame.gpu ? frame.gpu->passes.size() : 0}}};
    std::vector<Event> events;
    std::size_t count = 0;
    for (const auto& [kind, size] : groups)
        count += size;
    events.reserve(count);
    for (const auto& [kind, size] : groups)
        for (std::size_t i = 0; i < size; ++i) {
            auto event = EventAt(frame, {frame.serial, kind, i});
            events.push_back(std::move(*event));
        }
    return events;
}
auto SolveGeometry(Rect rect, const State& state, ui_runtime::LayoutScale scale) noexcept
    -> Geometry {
    const float s = scale.Value(), gap = 4 * s;
    Geometry g;
    g.toolbar = Box(rect.min.x, rect.min.y, rect.Width(), 32 * s);
    const float available = rect.Height() - 32 * s;
    const float upper =
        std::clamp(available * state.upperRatio, 240 * s,
                   std::max(240 * s, available - state.framesHeight * s - 160 * s - gap * 2));
    const float sidebar = std::clamp(state.sidebarWidth * s, 320 * s,
                                     std::max(320 * s, rect.Width() - 320 * s - gap));
    const float left = rect.max.x - sidebar, top = g.toolbar.max.y;
    g.viewport = Box(rect.min.x, top, left - gap - rect.min.x, upper);
    const float hotspots = std::clamp((upper - gap) * state.detailsRatio, 120 * s,
                                      std::max(120 * s, upper - gap - 96 * s));
    g.hotspots = Box(left, top, sidebar, hotspots);
    g.details = Box(left, top + hotspots + gap, sidebar, upper - hotspots - gap);
    const float frames = std::clamp(state.framesHeight * s, 96 * s,
                                    std::max(96 * s, available - upper - 160 * s - gap * 2));
    g.frames = Box(rect.min.x, top + upper + gap, rect.Width(), frames);
    g.timeline =
        Box(rect.min.x, g.frames.max.y + gap, rect.Width(), rect.max.y - g.frames.max.y - gap);
    g.splitters = {Box(rect.min.x, top + upper, rect.Width(), gap),
                   Box(left - gap, top, gap, upper), Box(left, top + hotspots, sidebar, gap),
                   Box(rect.min.x, g.frames.max.y, rect.Width(), gap),
                   Box(rect.min.x + state.trackWidth * s, g.timeline.min.y + 28 * s, gap,
                       g.timeline.Height() - 28 * s)};
    return g;
}
auto Draw(dgui::Canvas& canvas, const dgui::Context& context, DrawDesc desc) -> Result<DrawResult> {
    DUCT_ASSERT(desc.model, "Profiler drawing requires a model");
    DrawResult result{.state = std::move(desc.state)};
    auto& state = result.state;
    const auto& model = *desc.model;
    if (!model.paused && model.displayFrames.empty())
        ClearSelection(state, model);
    if (state.selection &&
        (!Find(model.frames, state.selection->first) || !Find(model.frames, state.selection->last)))
        ClearSelection(state, model);
    if (state.event && !Find(model.frames, state.event->serial)) {
        state.event.reset();
        state.selectedPass.clear();
        state.selectedScope.reset();
    }
    if (state.timelineSerial && !Find(model.frames, *state.timelineSerial))
        ClearSelection(state, model);
    if (state.axisSpanMs <= 0)
        FitFrame(state, Active(model, state));
    if (!state.HasSelection() && !model.paused) {
        state.axisSpanMs = model.axisCeilingMs;
        const auto* active = Active(model, state);
        state.axisStartMs = active ? active->startMs : 0;
    }
    result.geometry = SolveGeometry(desc.rect, state, desc.scale);
    Painter p{canvas, context, desc, result};
    DUCT_TRY(Initialize(p));
    DUCT_TRY(p.Fill(desc.rect, C::SurfaceCanvas));
    state.focused = desc.keyboardFocused;
    for (const auto rect : {result.geometry.frames, result.geometry.timeline,
                            result.geometry.hotspots, result.geometry.details}) {
        DUCT_TRY(dgui::ObserveInputScope(
            context,
            {.id = {"editor.profiler"}, .rect = rect, .enabled = desc.interactionEnabled}));
        if (desc.input.primaryPointerPressed && p.Hover(rect))
            state.focused = true;
    }
    if (desc.input.primaryPointerPressed &&
        !dgui::ContainsPoint(result.geometry.timeline, desc.input.pointerPosition) &&
        !dgui::ContainsPoint(result.geometry.frames, desc.input.pointerPosition) &&
        !dgui::ContainsPoint(result.geometry.hotspots, desc.input.pointerPosition) &&
        !dgui::ContainsPoint(result.geometry.details, desc.input.pointerPosition))
        state.focused = false;
    if (state.focused && desc.input.applicationFocused && desc.interactionEnabled) {
        DUCT_TRY_ASSIGN(const auto f, dgui::KeyPressed(context, dgui::Key::F, false));
        if (f.pressed && desc.input.ctrlDown)
            state.focusSearch = true;
        if (!desc.input.textInputActive) {
            DUCT_TRY_ASSIGN(const auto space, dgui::KeyPressed(context, dgui::Key::Space, false));
            if (space.pressed)
                result.togglePause = true;
            DUCT_TRY_ASSIGN(const auto escape, dgui::KeyPressed(context, dgui::Key::Escape, false));
            if (escape.pressed)
                ClearSelection(state, model);
            DUCT_TRY_ASSIGN(const auto previous,
                            dgui::KeyPressed(context, dgui::Key::LeftBracket, false));
            if (previous.pressed)
                NavigateFrame(state, model, -1);
            DUCT_TRY_ASSIGN(const auto next,
                            dgui::KeyPressed(context, dgui::Key::RightBracket, false));
            if (next.pressed)
                NavigateFrame(state, model, 1);
            if (f.pressed && !desc.input.ctrlDown) {
                if (auto selected = SelectedEvent(model, state))
                    SelectEvent(state, model, *selected, true);
                else {
                    FitFrame(state, Active(model, state));
                    const auto* active = Active(model, state);
                    state.timelineSerial = active ? std::optional{active->serial} : std::nullopt;
                }
            }
        }
    }
    DUCT_TRY(DrawToolbar(p));
    DUCT_TRY(DrawFrames(p));
    DUCT_TRY(DrawTimeline(p));
    DUCT_TRY(DrawHotspots(p));
    DUCT_TRY(DrawDetails(p));
    DUCT_TRY(DrawSplitters(p));
    if (!desc.input.applicationFocused || !desc.input.pointerPositionValid ||
        (!desc.input.primaryPointerDown && !desc.input.middlePointerDown &&
         !desc.input.secondaryPointerDown))
        state.gesture = Gesture::None;
    bool tooltipReady = false;
    if (!p.tipKey.empty() && state.gesture == Gesture::None) {
        DUCT_TRY_ASSIGN(tooltipReady, editor_widgets::TooltipReady(context, {p.tipKey}, true));
    }
    if (tooltipReady) {
        editor_widgets::TooltipStyle style{.bodyFont = p.body,
                                           .annotationFont = p.annotation,
                                           .surface = p.Color(C::SurfacePopup),
                                           .border = p.Color(C::Border),
                                           .title = p.Color(C::TextPrimary),
                                           .shortcut = p.Color(C::TextSecondary),
                                           .hint = p.Color(C::TextSecondary)};
        editor_widgets::TooltipMetrics metrics;
        metrics.height = static_cast<float>(std::ranges::count(p.tipHint, '\n') + 1) * 16 + 28;
        if (p.tipHint.empty())
            metrics.height = 28;
        editor_widgets::TooltipDesc tooltip{
            .title = p.tipTitle, .hint = p.tipHint, .elideText = true, .wrapTitle = p.tipWrapTitle};
        if (p.tipKey == "previous.frame" || p.tipKey == "next.frame") {
            metrics.minimumWidth = 0;
            tooltip.shortcut = p.tipHint;
            tooltip.hint = {};
            metrics.height = 28;
        }
        auto& tipCanvas = desc.tooltipCanvas ? *desc.tooltipCanvas : canvas;
        DUCT_TRY_ASSIGN(tooltip.rect,
                        editor_widgets::PositionTooltip(tipCanvas, tooltip, p.tipAnchor, desc.rect,
                                                        style, metrics, desc.scale));
        DUCT_TRY(editor_widgets::Tooltip(tipCanvas, tooltip, style, metrics, desc.scale));
    }
    return Result<DrawResult>::Ok(std::move(result));
}
auto DrawStatsOverlay(dgui::Canvas& canvas, const dgui::Context& context, Rect viewport,
                      const Overlay& model, ui_runtime::LayoutScale scale) -> Result<void> {
    DrawDesc desc{.rect = viewport, .scale = scale};
    DrawResult result;
    Painter p{canvas, context, desc, result};
    DUCT_TRY(Initialize(p));
    const auto rect = Box(viewport.max.x - p.S(176), viewport.min.y + p.S(8), p.S(168), p.S(76));
    DUCT_TRY(canvas.AddRectFilled(rect.min, rect.max,
                                  dgui::WithAlpha(p.Color(C::SurfaceChrome), 217), p.S(4)));
    DUCT_TRY(p.Stroke(rect, p.Color(C::Border), 4));
    const auto& stats = model.stats;
    const std::array<std::pair<std::string_view, std::string>, 4> values{
        {{"FPS", stats.intervalMs > 0 ? std::format("{:.0f}", 1000 / stats.intervalMs) : "—"},
         {"Frame", stats.intervalMs > 0 ? Time(stats.intervalMs) : "—"},
         {"CPU", Time(stats.workMs)},
         {"GPU", Time(stats.gpuMs)}}};
    for (std::size_t i = 0; i < 4; ++i) {
        const auto line = Box(rect.min.x + p.S(8), rect.min.y + p.S(6 + static_cast<float>(i) * 16),
                              rect.Width() - p.S(16), p.S(16));
        DUCT_TRY(p.Text(line, values[i].first, p.body, C::TextSecondary));
        DUCT_TRY(
            p.Text(line, values[i].second, p.body,
                   ((i == 2 && model.bound == Bound::Cpu) || (i == 3 && model.bound == Bound::Gpu))
                       ? C::Accent
                       : C::TextPrimary,
                   true));
    }
    return Result<void>::Ok();
}
} // namespace duct::editor::profiler
