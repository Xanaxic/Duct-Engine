#include "engine/ui/editor_surfaces/editor_profiler_workspace_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_widgets/duct_tool_rail.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

struct Rect {
    float x = 0.0F;
    float y = 0.0F;
    float width = 0.0F;
    float height = 0.0F;
};

struct Interaction {
    bool hovered = false;
    bool pressed = false;
    bool clicked = false;
};

struct DrawContext {
    dgui::DguiCanvas& canvas;
    dgui::DguiCanvas& foregroundCanvas;
    const dgui::DguiContext& dguiContext;
    const EditorProfilerWorkspaceDesc& desc;
    EditorProfilerWorkspaceResult result;
    float scale = 1.0F;
};

constexpr float kFontPanelTitle = 12.0F;
constexpr float kFontBody = 11.0F;
constexpr float kFontAnnotation = 10.0F;
constexpr float kPanelRounding = 3.0F;
constexpr float kContextDeckMinimumWidth = 112.0F;

constexpr std::array kProfilerTools{
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "profiler-tool-frame"},
                                         .iconRole = ui_theme::EditorIconRole::EditorView,
                                         .label = "Frame"},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "profiler-tool-cpu"},
                                         .iconRole = ui_theme::EditorIconRole::EditorProfiler,
                                         .label = "CPU"},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "profiler-tool-gpu"},
                                         .iconRole = ui_theme::EditorIconRole::EditorShading,
                                         .label = "GPU"},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "profiler-tool-draw-calls"},
                                         .iconRole = ui_theme::EditorIconRole::EditorMesh,
                                         .label = "Draw Calls"},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "profiler-tool-memory"},
                                         .iconRole = ui_theme::EditorIconRole::EditorMaterialTool,
                                         .label = "Memory",
                                         .separatorBefore = true},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "profiler-tool-events"},
                                         .iconRole = ui_theme::EditorIconRole::EditorConsole,
                                         .label = "Events"},
};

[[nodiscard]] constexpr auto ToolIndex(EditorProfilerWorkspaceTool tool) noexcept -> std::size_t {
    return static_cast<std::size_t>(tool);
}

[[nodiscard]] auto ToolFromIndex(std::size_t index) -> std::optional<EditorProfilerWorkspaceTool> {
    if (index >= kEditorProfilerWorkspaceToolCount) {
        return std::nullopt;
    }
    return static_cast<EditorProfilerWorkspaceTool>(index);
}

[[nodiscard]] auto Min(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto Max(const Rect& rect) noexcept -> dgui::DguiVec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto ToRect(const dgui::DguiRect& rect) noexcept -> Rect {
    return {.x = rect.min.x,
            .y = rect.min.y,
            .width = rect.max.x - rect.min.x,
            .height = rect.max.y - rect.min.y};
}

[[nodiscard]] auto ToDguiRect(const Rect& rect) noexcept -> dgui::DguiRect {
    return {.min = Min(rect), .max = Max(rect)};
}

[[nodiscard]] auto WithAlpha(dgui::DguiColor color, std::uint8_t alpha) noexcept
    -> dgui::DguiColor {
    return (color & 0x00FFFFFFU) | (static_cast<dgui::DguiColor>(alpha) << 24U);
}

[[nodiscard]] auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.scale;
}

[[nodiscard]] auto IsFiniteRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.max.x > rect.min.x && rect.max.y > rect.min.y;
}

[[nodiscard]] auto SnapTextPosition(dgui::DguiVec2 position, float framebufferScale) noexcept
    -> dgui::DguiVec2 {
    if (std::isfinite(framebufferScale) && framebufferScale > 0.0F) {
        position.x = std::round(position.x * framebufferScale) / framebufferScale;
        position.y = std::round(position.y * framebufferScale) / framebufferScale;
    }
    return position;
}

[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                        float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}

[[nodiscard]] auto Stroke(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                          float rounding = 0.0F, float thickness = 1.0F) -> Result<void> {
    return context.canvas.AddRect(Min(rect), Max(rect), color, rounding, thickness);
}

[[nodiscard]] auto Line(DrawContext& context, dgui::DguiVec2 start, dgui::DguiVec2 end,
                        dgui::DguiColor color, float thickness = 1.0F) -> Result<void> {
    return context.canvas.AddLine(start, end, color, thickness);
}

[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::DguiColor color, float thickness = 1.0F) -> Result<void> {
    const float snappedY = std::floor(y / context.scale) * context.scale;
    return Line(context, {.x = x0, .y = snappedY}, {.x = x1, .y = snappedY}, color,
                Scaled(context, thickness));
}

[[nodiscard]] auto VerticalLine(DrawContext& context, float x, float y0, float y1,
                                dgui::DguiColor color, float thickness = 1.0F) -> Result<void> {
    const float snappedX = std::floor(x / context.scale) * context.scale;
    return Line(context, {.x = snappedX, .y = y0}, {.x = snappedX, .y = y1}, color,
                Scaled(context, thickness));
}

[[nodiscard]] auto Measure(DrawContext& context, const ui_theme::UiFontBinding& font,
                           std::string_view text, float size) -> Result<dgui::DguiVec2> {
    return context.canvas.MeasureText(font, Scaled(context, size), text);
}

[[nodiscard]] auto Text(DrawContext& context, const ui_theme::UiFontBinding& font,
                        dgui::DguiVec2 position, std::string_view text, dgui::DguiColor color,
                        float size) -> Result<void> {
    return context.canvas.AddText(font, Scaled(context, size),
                                  SnapTextPosition(position, context.canvas.FramebufferScale()),
                                  color, text);
}

[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const ui_theme::UiFontBinding& font,
                                      const Rect& rect, std::string_view text,
                                      dgui::DguiColor color, float leftInset, float size)
    -> Result<void> {
    auto measured = Measure(context, font, text, size);
    if (measured.IsErr()) {
        return Result<void>::Err(std::move(measured).TakeError());
    }
    return Text(context, font,
                {.x = rect.x + Scaled(context, leftInset),
                 .y = rect.y + (rect.height - measured.Unwrap().y) * 0.5F},
                text, color, size);
}

[[nodiscard]] auto TextCentered(DrawContext& context, const Rect& rect, std::string_view text,
                                dgui::DguiColor color, float size) -> Result<void> {
    auto measured = Measure(context, context.desc.fonts.body, text, size);
    if (measured.IsErr()) {
        return Result<void>::Err(std::move(measured).TakeError());
    }
    return Text(context, context.desc.fonts.body,
                {.x = rect.x + (rect.width - measured.Unwrap().x) * 0.5F,
                 .y = rect.y + (rect.height - measured.Unwrap().y) * 0.5F},
                text, color, size);
}

[[nodiscard]] auto Hit(DrawContext& context, std::string_view id, const Rect& rect)
    -> Result<Interaction> {
    if (!context.desc.interactionEnabled) {
        return Result<Interaction>::Ok({});
    }
    auto hit = context.canvas.HitTarget({.id = {.value = id}, .rect = ToDguiRect(rect)});
    if (hit.IsErr()) {
        return Result<Interaction>::Err(std::move(hit).TakeError());
    }
    return Result<Interaction>::Ok({.hovered = hit.Unwrap().hovered,
                                    .pressed = hit.Unwrap().active,
                                    .clicked = hit.Unwrap().pressed});
}

[[nodiscard]] auto Icon(DrawContext& context, ui_theme::EditorIconRole role, const Rect& rect,
                        dgui::DguiColor tint = 0xFFFFFFFFU) -> Result<void> {
    return context.canvas.AddIcon(role, Min(rect), Max(rect), tint);
}

[[nodiscard]] auto DrawFlatSurface(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                                   float rounding = 1.5F, bool border = true) -> Result<void> {
    auto fill = Fill(context, rect, color, Scaled(context, rounding));
    if (fill.IsErr() || !border) {
        return fill;
    }
    return Stroke(context, rect, WithAlpha(context.desc.style.border, 84),
                  Scaled(context, rounding), Scaled(context, 1.0F));
}

[[nodiscard]] auto DrawInsetSurface(DrawContext& context, const Rect& rect, float rounding = 2.0F)
    -> Result<void> {
    auto fill = Fill(context, rect, context.desc.style.inset, Scaled(context, rounding));
    if (fill.IsErr()) {
        return fill;
    }
    return Stroke(context, rect, WithAlpha(context.desc.style.border, 96),
                  Scaled(context, rounding), Scaled(context, 1.0F));
}

[[nodiscard]] auto DrawPanelHeaderSurface(DrawContext& context, const Rect& rect) -> Result<void> {
    auto fill = Fill(context, rect, context.desc.style.toolbar, Scaled(context, kPanelRounding));
    if (fill.IsErr()) {
        return fill;
    }
    return HorizontalLine(context, rect.x, rect.x + rect.width,
                          rect.y + rect.height - Scaled(context, 1.0F),
                          WithAlpha(context.desc.style.shadow, 160));
}

[[nodiscard]] auto DrawSectionHeader(DrawContext& context, float x, float y, float width,
                                     std::string_view label) -> Result<void> {
    const Rect header{x, y, width, Scaled(context, 25.0F)};
    auto fill = Fill(context, header, context.desc.style.raised);
    if (fill.IsErr()) {
        return fill;
    }
    auto marker = Fill(context,
                       {x + Scaled(context, 7.0F), y + Scaled(context, 6.0F), Scaled(context, 2.0F),
                        Scaled(context, 13.0F)},
                       WithAlpha(context.desc.style.borderStrong, 190), Scaled(context, 1.0F));
    if (marker.IsErr()) {
        return marker;
    }
    auto first = Line(context, {.x = x + Scaled(context, 14.0F), .y = y + Scaled(context, 10.0F)},
                      {.x = x + Scaled(context, 17.0F), .y = y + Scaled(context, 13.0F)},
                      context.desc.style.textMuted, Scaled(context, 1.0F));
    if (first.IsErr()) {
        return first;
    }
    auto second = Line(context, {.x = x + Scaled(context, 17.0F), .y = y + Scaled(context, 13.0F)},
                       {.x = x + Scaled(context, 20.0F), .y = y + Scaled(context, 10.0F)},
                       context.desc.style.textMuted, Scaled(context, 1.0F));
    if (second.IsErr()) {
        return second;
    }
    return TextVerticalCenter(context, context.desc.fonts.panelTitle, header, label,
                              context.desc.style.textSecondary, 29.0F, kFontPanelTitle);
}

[[nodiscard]] auto DrawField(DrawContext& context, const Rect& rect, std::string_view value)
    -> Result<void> {
    auto inset = DrawInsetSurface(context, rect);
    if (inset.IsErr()) {
        return inset;
    }
    return TextVerticalCenter(context, context.desc.fonts.body, rect, value,
                              context.desc.style.text, 7.0F, kFontBody);
}

[[nodiscard]] auto DrawDropDownField(DrawContext& context, const Rect& rect, std::string_view value)
    -> Result<void> {
    auto field = DrawField(context, rect, value);
    if (field.IsErr()) {
        return field;
    }
    return Icon(context, ui_theme::EditorIconRole::EditorChevronDown,
                {rect.x + rect.width - Scaled(context, 18.0F),
                 rect.y + (rect.height - Scaled(context, 12.0F)) * 0.5F, Scaled(context, 12.0F),
                 Scaled(context, 12.0F)},
                context.desc.style.textSecondary);
}

[[nodiscard]] auto DrawDeckRowLabel(DrawContext& context, float x, float y, std::string_view label)
    -> Result<void> {
    return TextVerticalCenter(context, context.desc.fonts.body,
                              {x, y, Scaled(context, 74.0F), Scaled(context, 25.0F)}, label,
                              context.desc.style.textMuted, 8.0F, kFontBody);
}

[[nodiscard]] auto DrawButtonBackground(DrawContext& context, const Rect& rect,
                                        const Interaction& interaction, bool active)
    -> Result<void> {
    if (interaction.pressed) {
        auto inset = DrawInsetSurface(context, rect);
        if (inset.IsErr() || !active) {
            return inset;
        }
        return HorizontalLine(
            context, rect.x + Scaled(context, 3.0F), rect.x + rect.width - Scaled(context, 3.0F),
            rect.y + rect.height - Scaled(context, 2.0F), context.desc.style.accent, 2.0F);
    }
    if (active) {
        auto fill = Fill(context, rect, context.desc.style.surfaceSelected, Scaled(context, 1.5F));
        if (fill.IsErr()) {
            return fill;
        }
        return HorizontalLine(
            context, rect.x + Scaled(context, 3.0F), rect.x + rect.width - Scaled(context, 3.0F),
            rect.y + rect.height - Scaled(context, 2.0F), context.desc.style.accent, 2.0F);
    }
    if (interaction.hovered) {
        return Fill(context, rect, context.desc.style.raisedHover, Scaled(context, 1.5F));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTextButton(DrawContext& context, std::string_view id, const Rect& rect,
                                  std::string_view label, bool active) -> Result<void> {
    auto interaction = Hit(context, id, rect);
    if (interaction.IsErr()) {
        return Result<void>::Err(std::move(interaction).TakeError());
    }
    auto background = DrawButtonBackground(context, rect, interaction.Unwrap(), active);
    if (background.IsErr()) {
        return background;
    }
    auto text = TextCentered(context, rect, label,
                             active ? context.desc.style.text : context.desc.style.textSecondary,
                             kFontBody);
    if (text.IsErr()) {
        return text;
    }
    if (interaction.Unwrap().clicked) {
        context.result.intents.emplace_back(EditorRequestProfilerCaptureIntent{
            .action =
                active ? EditorProfilerCaptureAction::Stop : EditorProfilerCaptureAction::Start});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawDeckIdentity(DrawContext& context, const Rect& deck, float& y)
    -> Result<void> {
    auto panel = Fill(context, deck, context.desc.style.panel, Scaled(context, kPanelRounding));
    if (panel.IsErr()) {
        return panel;
    }
    const Rect header{deck.x, deck.y, deck.width, Scaled(context, 27.0F)};
    auto headerSurface = DrawPanelHeaderSurface(context, header);
    if (headerSurface.IsErr()) {
        return headerSurface;
    }
    auto headerText =
        TextVerticalCenter(context, context.desc.fonts.panelTitle, header, "CAPTURE DECK",
                           context.desc.style.textSecondary, 10.0F, kFontPanelTitle);
    if (headerText.IsErr()) {
        return headerText;
    }
    auto collapse =
        Icon(context, ui_theme::EditorIconRole::EditorChevronRight,
             {deck.x + deck.width - Scaled(context, 20.0F), deck.y + Scaled(context, 7.0F),
              Scaled(context, 13.0F), Scaled(context, 13.0F)},
             context.desc.style.textMuted);
    if (collapse.IsErr()) {
        return collapse;
    }

    y = deck.y + header.height;
    const Rect identity{deck.x, y, deck.width, Scaled(context, 56.0F)};
    auto identitySurface =
        DrawFlatSurface(context, identity, context.desc.style.raised, 0.0F, false);
    if (identitySurface.IsErr()) {
        return identitySurface;
    }
    const Rect identityIcon{deck.x + Scaled(context, 10.0F), y + Scaled(context, 9.0F),
                            Scaled(context, 38.0F), Scaled(context, 38.0F)};
    auto iconSurface = DrawInsetSurface(context, identityIcon);
    if (iconSurface.IsErr()) {
        return iconSurface;
    }
    const auto& tool = kProfilerTools[ToolIndex(context.desc.model.tool)];
    auto icon =
        Icon(context, tool.iconRole,
             {identityIcon.x + Scaled(context, 5.0F), identityIcon.y + Scaled(context, 5.0F),
              Scaled(context, 28.0F), Scaled(context, 28.0F)});
    if (icon.IsErr()) {
        return icon;
    }
    auto label = Text(context, context.desc.fonts.panelTitle,
                      {.x = deck.x + Scaled(context, 58.0F), .y = y + Scaled(context, 11.0F)},
                      tool.label, context.desc.style.text, kFontPanelTitle);
    if (label.IsErr()) {
        return label;
    }
    const std::string_view hint =
        context.desc.model.captureState == EditorProfilerCaptureState::Capturing
            ? "Recording live frame data"
            : "Inspecting captured frame data";
    auto hintText = Text(context, context.desc.fonts.annotation,
                         {.x = deck.x + Scaled(context, 58.0F), .y = y + Scaled(context, 31.0F)},
                         hint, context.desc.style.textMuted, kFontAnnotation);
    y += identity.height;
    return hintText;
}

[[nodiscard]] auto DrawDeck(DrawContext& context) -> Result<void> {
    const Rect deck = ToRect(context.desc.layout.contextDeck);
    float y = 0.0F;
    auto identity = DrawDeckIdentity(context, deck, y);
    if (identity.IsErr()) {
        return identity;
    }
    auto session = DrawSectionHeader(context, deck.x, y, deck.width, "SESSION");
    if (session.IsErr()) {
        return session;
    }
    y += Scaled(context, 30.0F);
    const bool capturing = context.desc.model.captureState == EditorProfilerCaptureState::Capturing;
    auto capture = DrawTextButton(context, "profiler-capture",
                                  {deck.x + Scaled(context, 9.0F), y,
                                   deck.width - Scaled(context, 18.0F), Scaled(context, 28.0F)},
                                  capturing ? "STOP CAPTURE" : "START CAPTURE", capturing);
    if (capture.IsErr()) {
        return capture;
    }
    y += Scaled(context, 35.0F);
    auto targetLabel = DrawDeckRowLabel(context, deck.x, y, "Target");
    if (targetLabel.IsErr()) {
        return targetLabel;
    }
    auto target = DrawDropDownField(context,
                                    {deck.x + Scaled(context, 88.0F), y + Scaled(context, 2.0F),
                                     deck.width - Scaled(context, 98.0F), Scaled(context, 22.0F)},
                                    context.desc.model.target);
    if (target.IsErr()) {
        return target;
    }
    y += Scaled(context, 25.0F);
    auto windowLabel = DrawDeckRowLabel(context, deck.x, y, "Window");
    if (windowLabel.IsErr()) {
        return windowLabel;
    }
    auto window = DrawDropDownField(context,
                                    {deck.x + Scaled(context, 88.0F), y + Scaled(context, 2.0F),
                                     deck.width - Scaled(context, 98.0F), Scaled(context, 22.0F)},
                                    context.desc.model.captureWindow);
    if (window.IsErr()) {
        return window;
    }
    y += Scaled(context, 25.0F);
    auto frameLabel = DrawDeckRowLabel(context, deck.x, y, "Frame");
    if (frameLabel.IsErr()) {
        return frameLabel;
    }
    const std::string frame = std::to_string(context.desc.model.selectedFrameId);
    auto frameField = DrawField(context,
                                {deck.x + Scaled(context, 88.0F), y + Scaled(context, 2.0F),
                                 deck.width - Scaled(context, 98.0F), Scaled(context, 22.0F)},
                                frame);
    if (frameField.IsErr()) {
        return frameField;
    }
    y += Scaled(context, 32.0F);

    auto filters = DrawSectionHeader(context, deck.x, y, deck.width, "FILTERS");
    if (filters.IsErr()) {
        return filters;
    }
    y += Scaled(context, 28.0F);
    const Rect search{deck.x + Scaled(context, 9.0F), y, deck.width - Scaled(context, 18.0F),
                      Scaled(context, 23.0F)};
    auto searchSurface = DrawInsetSurface(context, search);
    if (searchSurface.IsErr()) {
        return searchSurface;
    }
    auto searchIcon = Icon(context, ui_theme::EditorIconRole::EditorSearch,
                           {search.x + Scaled(context, 5.0F), search.y + Scaled(context, 4.0F),
                            Scaled(context, 14.0F), Scaled(context, 14.0F)},
                           context.desc.style.textMuted);
    if (searchIcon.IsErr()) {
        return searchIcon;
    }
    auto filterHint =
        TextVerticalCenter(context, context.desc.fonts.body, search, context.desc.model.filterHint,
                           context.desc.style.textMuted, 24.0F, kFontBody);
    if (filterHint.IsErr()) {
        return filterHint;
    }
    y += Scaled(context, 31.0F);
    for (const std::string_view budget : context.desc.model.sessionBudgets) {
        auto budgetLabel = DrawDeckRowLabel(context, deck.x, y, budget);
        if (budgetLabel.IsErr()) {
            return budgetLabel;
        }
        y += Scaled(context, 25.0F);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto FrameBarColor(const DrawContext& context) noexcept -> dgui::DguiColor {
    switch (context.desc.model.domain) {
    case EditorProfilerDomain::Cpu:
        return context.desc.style.cpuBar;
    case EditorProfilerDomain::Gpu:
        return context.desc.style.gpuBar;
    case EditorProfilerDomain::Memory:
        return context.desc.style.memoryBar;
    }
    return context.desc.style.cpuBar;
}

[[nodiscard]] auto DrawFrameGraphContent(DrawContext& context, const Rect& graph) -> Result<void> {
    auto graphSurface = DrawInsetSurface(context, graph);
    if (graphSurface.IsErr()) {
        return graphSurface;
    }
    auto graphTitle =
        Text(context, context.desc.fonts.body,
             {.x = graph.x + Scaled(context, 10.0F), .y = graph.y + Scaled(context, 8.0F)},
             context.desc.model.graphTitle, context.desc.style.textSecondary, kFontBody);
    if (graphTitle.IsErr()) {
        return graphTitle;
    }

    const float plotTop = graph.y + Scaled(context, 34.0F);
    const float plotBottom = graph.y + graph.height - Scaled(context, 28.0F);
    const float plotHeight = plotBottom - plotTop;
    const float frameWidth = (graph.width - Scaled(context, 20.0F)) /
                             static_cast<float>(context.desc.model.frames.size());
    for (int line = 0; line <= 4; ++line) {
        const float y = plotBottom - plotHeight * (static_cast<float>(line) / 4.0F);
        auto grid = HorizontalLine(context, graph.x + Scaled(context, 10.0F),
                                   graph.x + graph.width - Scaled(context, 10.0F), y,
                                   WithAlpha(context.desc.style.borderStrong, line == 2 ? 92 : 52));
        if (grid.IsErr()) {
            return grid;
        }
    }
    const float budgetY = plotBottom - plotHeight * 0.72F;
    auto budgetLine = HorizontalLine(context, graph.x + Scaled(context, 10.0F),
                                     graph.x + graph.width - Scaled(context, 10.0F), budgetY,
                                     WithAlpha(context.desc.style.warning, 130));
    if (budgetLine.IsErr()) {
        return budgetLine;
    }
    auto graphBudget = Text(context, context.desc.fonts.body,
                            {.x = graph.x + graph.width - Scaled(context, 75.0F),
                             .y = budgetY - Scaled(context, 12.0F)},
                            context.desc.model.graphBudget, context.desc.style.warning, kFontBody);
    if (graphBudget.IsErr()) {
        return graphBudget;
    }

    const dgui::DguiColor barColor = FrameBarColor(context);
    for (std::size_t index = 0; index < context.desc.model.frames.size(); ++index) {
        const auto& sample = context.desc.model.frames[index];
        const float x = graph.x + Scaled(context, 10.0F) + static_cast<float>(index) * frameWidth;
        const Rect hitRect{
            x, plotTop, (std::max)(Scaled(context, 3.0F), frameWidth - context.scale), plotHeight};
        const std::string stableId = "profiler-frame-" + std::to_string(sample.frameId);
        auto interaction = Hit(context, stableId, hitRect);
        if (interaction.IsErr()) {
            return Result<void>::Err(std::move(interaction).TakeError());
        }
        if (interaction.Unwrap().clicked) {
            context.result.intents.emplace_back(
                EditorSelectProfilerFrameIntent{.frameId = sample.frameId});
        }
        const bool selected = context.desc.model.selectedFrameId == sample.frameId;
        auto bar = Fill(context,
                        {x, plotBottom - plotHeight * sample.normalizedValue,
                         (std::max)(Scaled(context, 2.0F), frameWidth - Scaled(context, 1.5F)),
                         plotHeight * sample.normalizedValue},
                        interaction.Unwrap().hovered
                            ? context.desc.style.textSecondary
                            : (selected ? context.desc.style.accentHigh : barColor),
                        Scaled(context, 1.0F));
        if (bar.IsErr()) {
            return bar;
        }
        if (selected) {
            auto selectedLine = VerticalLine(context, x + frameWidth * 0.5F, plotTop, plotBottom,
                                             WithAlpha(context.desc.style.accent, 160));
            if (selectedLine.IsErr()) {
                return selectedLine;
            }
        }
    }
    const std::string firstFrame = std::to_string(context.desc.model.frames.front().frameId);
    const std::string lastFrame = std::to_string(context.desc.model.frames.back().frameId);
    auto firstLabel = Text(context, context.desc.fonts.annotation,
                           {.x = graph.x + Scaled(context, 10.0F),
                            .y = graph.y + graph.height - Scaled(context, 18.0F)},
                           firstFrame, context.desc.style.textMuted, kFontAnnotation);
    if (firstLabel.IsErr()) {
        return firstLabel;
    }
    auto lastLabel = Text(context, context.desc.fonts.annotation,
                          {.x = graph.x + graph.width - Scaled(context, 31.0F),
                           .y = graph.y + graph.height - Scaled(context, 18.0F)},
                          lastFrame, context.desc.style.textMuted, kFontAnnotation);
    if (lastLabel.IsErr()) {
        return lastLabel;
    }

    return Result<void>::Ok();
}

[[nodiscard]] auto DrawThreadTimelineContent(DrawContext& context, const Rect& lanes)
    -> Result<void> {
    auto lanesSurface = DrawInsetSurface(context, lanes);
    if (lanesSurface.IsErr()) {
        return lanesSurface;
    }
    constexpr float kLaneLabelWidth = 116.0F;
    const float laneHeight =
        (std::min)(Scaled(context, 31.0F), (lanes.height - Scaled(context, 28.0F)) /
                                               static_cast<float>(context.desc.model.lanes.size()));
    auto lanesTitle =
        Text(context, context.desc.fonts.body,
             {.x = lanes.x + Scaled(context, 8.0F), .y = lanes.y + Scaled(context, 8.0F)},
             "FRAME LANES", context.desc.style.textSecondary, kFontBody);
    if (lanesTitle.IsErr()) {
        return lanesTitle;
    }
    for (std::size_t laneIndex = 0; laneIndex < context.desc.model.lanes.size(); ++laneIndex) {
        const auto& lane = context.desc.model.lanes[laneIndex];
        const float y =
            lanes.y + Scaled(context, 26.0F) + static_cast<float>(laneIndex) * laneHeight;
        auto laneLabel =
            TextVerticalCenter(context, context.desc.fonts.body,
                               {lanes.x, y, Scaled(context, kLaneLabelWidth), laneHeight},
                               lane.label, context.desc.style.textMuted, 8.0F, kFontBody);
        if (laneLabel.IsErr()) {
            return laneLabel;
        }
        auto laneDivider = HorizontalLine(context, lanes.x, lanes.x + lanes.width,
                                          y + laneHeight - Scaled(context, 1.0F),
                                          WithAlpha(context.desc.style.divider, 78));
        if (laneDivider.IsErr()) {
            return laneDivider;
        }
        const float laneX = lanes.x + Scaled(context, kLaneLabelWidth);
        const float available = lanes.width - Scaled(context, kLaneLabelWidth + 10.0F);
        for (const auto& block : lane.blocks) {
            auto blockSurface = Fill(
                context,
                {laneX + available * block.normalizedStart, y + Scaled(context, 5.0F),
                 available * block.normalizedWidth, laneHeight - Scaled(context, 10.0F)},
                WithAlpha(
                    context.desc.style.laneColors[laneIndex % context.desc.style.laneColors.size()],
                    190),
                Scaled(context, 2.0F));
            if (blockSurface.IsErr()) {
                return blockSurface;
            }
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawWorkspaceCanvas(DrawContext& context) -> Result<void> {
    const Rect viewport = ToRect(context.desc.layout.viewport);
    const Rect viewportToolbar = ToRect(context.desc.layout.viewportToolbar);
    DUCT_TRY(Fill(context, viewport, context.desc.style.canvas, Scaled(context, kPanelRounding)));
    DUCT_TRY(DrawPanelHeaderSurface(context, viewportToolbar));
    const std::string captureTitle = "FRAME CAPTURE · " + std::string(context.desc.model.target);
    DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.body, viewportToolbar, captureTitle,
                                context.desc.style.text, 10.0F, kFontBody));
    const bool capturing = context.desc.model.captureState == EditorProfilerCaptureState::Capturing;
    DUCT_TRY(TextVerticalCenter(
        context, context.desc.fonts.body,
        {viewportToolbar.x + Scaled(context, 174.0F), viewportToolbar.y, Scaled(context, 112.0F),
         viewportToolbar.height},
        capturing ? context.desc.model.liveStatus : context.desc.model.capturedStatus,
        capturing ? context.desc.style.success : context.desc.style.textSecondary, 0.0F,
        kFontBody));
    auto budgetSize =
        Measure(context, context.desc.fonts.body, context.desc.model.toolbarBudget, kFontBody);
    if (budgetSize.IsErr()) {
        return Result<void>::Err(std::move(budgetSize).TakeError());
    }
    DUCT_TRY(
        Text(context, context.desc.fonts.annotation,
             {.x = viewportToolbar.x + viewportToolbar.width - budgetSize.Unwrap().x -
                   Scaled(context, 10.0F),
              .y = viewportToolbar.y + (viewportToolbar.height - budgetSize.Unwrap().y) * 0.5F},
             context.desc.model.toolbarBudget, context.desc.style.textMuted, kFontAnnotation));

    const Rect content{viewport.x, viewport.y + viewportToolbar.height, viewport.width,
                       viewport.height - viewportToolbar.height};
    DUCT_TRY(Fill(context, content, context.desc.style.graphCanvas));
    const Rect graph{content.x + Scaled(context, 10.0F), content.y + Scaled(context, 14.0F),
                     content.width - Scaled(context, 20.0F), Scaled(context, 238.0F)};
    DUCT_TRY(DrawFrameGraphContent(context, graph));
    const Rect lanes{
        content.x + Scaled(context, 10.0F), graph.y + graph.height + Scaled(context, 10.0F),
        content.width - Scaled(context, 20.0F),
        content.y + content.height - (graph.y + graph.height) - Scaled(context, 20.0F)};
    return DrawThreadTimelineContent(context, lanes);
}

[[nodiscard]] auto DrawHotspotsPaneContent(DrawContext& context) -> Result<void> {
    const Rect hotspots = ToRect(context.desc.layout.hotspots);
    auto hotspotPanel =
        Fill(context, hotspots, context.desc.style.panel, Scaled(context, kPanelRounding));
    if (hotspotPanel.IsErr()) {
        return hotspotPanel;
    }
    const Rect hotspotHeader{hotspots.x, hotspots.y, hotspots.width, Scaled(context, 27.0F)};
    auto hotspotHeaderSurface = DrawPanelHeaderSurface(context, hotspotHeader);
    if (hotspotHeaderSurface.IsErr()) {
        return hotspotHeaderSurface;
    }
    auto hotspotTitle =
        TextVerticalCenter(context, context.desc.fonts.panelTitle, hotspotHeader, "HOTSPOTS",
                           context.desc.style.textSecondary, 10.0F, kFontPanelTitle);
    if (hotspotTitle.IsErr()) {
        return hotspotTitle;
    }
    float y = hotspots.y + Scaled(context, 34.0F);
    for (std::size_t index = 0; index < context.desc.model.hotspots.size(); ++index) {
        const auto& metric = context.desc.model.hotspots[index];
        const Rect row{hotspots.x + Scaled(context, 8.0F), y,
                       hotspots.width - Scaled(context, 16.0F), Scaled(context, 28.0F)};
        auto divider = HorizontalLine(context, row.x, row.x + row.width,
                                      row.y + row.height - Scaled(context, 1.0F),
                                      WithAlpha(context.desc.style.divider, 64));
        if (divider.IsErr()) {
            return divider;
        }
        auto label = TextVerticalCenter(context, context.desc.fonts.body, row, metric.label,
                                        index == 0 ? context.desc.style.text
                                                   : context.desc.style.textSecondary,
                                        0.0F, kFontBody);
        if (label.IsErr()) {
            return label;
        }
        auto measured = Measure(context, context.desc.fonts.body, metric.value, kFontBody);
        if (measured.IsErr()) {
            return Result<void>::Err(std::move(measured).TakeError());
        }
        auto value = Text(context, context.desc.fonts.annotation,
                          {.x = row.x + row.width - measured.Unwrap().x,
                           .y = row.y + (row.height - measured.Unwrap().y) * 0.5F},
                          metric.value,
                          index == 0 ? context.desc.style.accentHigh : context.desc.style.textMuted,
                          kFontAnnotation);
        if (value.IsErr()) {
            return value;
        }
        y += Scaled(context, 28.0F);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawFrameInspectorPaneContent(DrawContext& context) -> Result<void> {
    const Rect inspector = ToRect(context.desc.layout.inspector);
    auto inspectorPanel =
        Fill(context, inspector, context.desc.style.panel, Scaled(context, kPanelRounding));
    if (inspectorPanel.IsErr()) {
        return inspectorPanel;
    }
    const Rect inspectorHeader{inspector.x, inspector.y, inspector.width, Scaled(context, 27.0F)};
    auto inspectorHeaderSurface = DrawPanelHeaderSurface(context, inspectorHeader);
    if (inspectorHeaderSurface.IsErr()) {
        return inspectorHeaderSurface;
    }
    auto inspectorTitle = TextVerticalCenter(
        context, context.desc.fonts.panelTitle, inspectorHeader, "FRAME INSPECTOR",
        context.desc.style.textSecondary, 10.0F, kFontPanelTitle);
    if (inspectorTitle.IsErr()) {
        return inspectorTitle;
    }
    float y = inspector.y + Scaled(context, 36.0F);
    const std::string frame = "Frame " + std::to_string(context.desc.model.selectedFrameId);
    auto frameTitle = Text(context, context.desc.fonts.panelTitle,
                           {.x = inspector.x + Scaled(context, 10.0F), .y = y}, frame,
                           context.desc.style.text, kFontPanelTitle);
    if (frameTitle.IsErr()) {
        return frameTitle;
    }
    const std::string captured = "Captured · " + std::string(context.desc.model.target);
    auto capturedText =
        Text(context, context.desc.fonts.annotation,
             {.x = inspector.x + Scaled(context, 10.0F), .y = y + Scaled(context, 20.0F)}, captured,
             context.desc.style.textMuted, kFontAnnotation);
    if (capturedText.IsErr()) {
        return capturedText;
    }
    y += Scaled(context, 52.0F);
    auto totalsHeader = DrawSectionHeader(context, inspector.x, y, inspector.width, "FRAME TOTALS");
    if (totalsHeader.IsErr()) {
        return totalsHeader;
    }
    y += Scaled(context, 28.0F);
    for (const auto& total : context.desc.model.frameTotals) {
        auto totalLabel = DrawDeckRowLabel(context, inspector.x, y, total.label);
        if (totalLabel.IsErr()) {
            return totalLabel;
        }
        auto totalField =
            DrawField(context,
                      {inspector.x + Scaled(context, 84.0F), y + Scaled(context, 2.0F),
                       inspector.width - Scaled(context, 94.0F), Scaled(context, 23.0F)},
                      total.value);
        if (totalField.IsErr()) {
            return totalField;
        }
        y += Scaled(context, 29.0F);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawRightSide(DrawContext& context) -> Result<void> {
    DUCT_TRY(DrawHotspotsPaneContent(context));
    return DrawFrameInspectorPaneContent(context);
}

[[nodiscard]] auto DrawToolbar(DrawContext& context) -> Result<void> {
    const std::string_view status =
        context.desc.model.captureState == EditorProfilerCaptureState::Capturing
            ? "CAPTURING · LIVE"
            : "CAPTURE PAUSED";
    const EditorContextToolbarStyle toolbarStyle{
        .background = context.desc.style.contextToolbar,
        .dividerBase = context.desc.style.toolbar,
        .raised = context.desc.style.raised,
        .raisedHover = context.desc.style.raisedHover,
        .inset = context.desc.style.inset,
        .border = context.desc.style.border,
        .text = context.desc.style.text,
        .textSecondary = context.desc.style.textSecondary,
        .textMuted = context.desc.style.textMuted,
        .accent = context.desc.style.accent,
        .surfaceSelected = context.desc.style.surfaceSelected,
    };
    auto drawn = DrawEditorPageContextToolbar(
        context.canvas,
        {.rect = context.desc.layout.contextToolbar,
         .page = EditorWorkspacePage::Profiler,
         .activeMode = static_cast<std::size_t>(context.desc.model.domain),
         .status = status,
         .fonts = {.body = context.desc.fonts.body, .annotation = context.desc.fonts.annotation},
         .style = toolbarStyle,
         .uiScale = context.scale,
         .interactionEnabled = context.desc.interactionEnabled});
    if (drawn.IsErr()) {
        return Result<void>::Err(std::move(drawn).TakeError());
    }
    for (const EditorContextToolbarIntent& intent : drawn.Unwrap().intents) {
        const auto* selected = std::get_if<EditorSelectPageModeIntent>(&intent);
        if (selected == nullptr || selected->page != EditorWorkspacePage::Profiler ||
            selected->index > static_cast<std::size_t>(EditorProfilerDomain::Memory)) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Profiler context toolbar returned an invalid or scene-only intent",
                ErrorSubsystem::Editor);
        }
        context.result.intents.emplace_back(EditorSetProfilerDomainIntent{
            .domain = static_cast<EditorProfilerDomain>(selected->index)});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawToolRail(DrawContext& context) -> Result<void> {
    const editor_widgets::DuctToolRailStyle style{
        .bodyFont = context.desc.fonts.body,
        .annotationFont = context.desc.fonts.annotation,
        .surface = context.desc.style.toolbar,
        .selectedSurface = context.desc.style.surfaceSelected,
        .hoverSurface = context.desc.style.raisedHover,
        .pressedSurface = context.desc.style.inset,
        .pressedBorder = WithAlpha(context.desc.style.border, 96),
        .accent = context.desc.style.accent,
        .primaryText = context.desc.style.text,
        .secondaryText = context.desc.style.textSecondary,
        .mutedText = context.desc.style.textMuted,
        .tooltipSurface = WithAlpha(context.desc.style.popup, 248),
        .tooltipBorder = WithAlpha(context.desc.style.borderStrong, 210),
        .tooltipShortcut = context.desc.style.accentHigh,
    };
    auto drawn =
        editor_widgets::DuctToolRail(context.dguiContext, context.canvas, context.foregroundCanvas,
                                     {.id = {.value = "profiler-tools"},
                                      .rect = context.desc.layout.toolRail,
                                      .items = kProfilerTools,
                                      .selectedIndex = ToolIndex(context.desc.model.tool),
                                      .interactionEnabled = context.desc.interactionEnabled,
                                      .scale = context.scale,
                                      .style = style});
    if (drawn.IsErr()) {
        return Result<void>::Err(std::move(drawn).TakeError());
    }
    if (drawn.Unwrap().activatedIndex.has_value()) {
        const auto tool = ToolFromIndex(*drawn.Unwrap().activatedIndex);
        if (!tool.has_value()) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Profiler tool rail returned an invalid tool index",
                                     ErrorSubsystem::Editor);
        }
        context.result.intents.emplace_back(EditorSetProfilerWorkspaceToolIntent{.tool = *tool});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateMetricRows(std::span<const EditorProfilerMetricRowModel> rows,
                                      std::string_view collectionName) -> Result<void> {
    if (rows.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(collectionName) + " must not be empty",
                                 ErrorSubsystem::Editor);
    }
    for (std::size_t index = 0; index < rows.size(); ++index) {
        const auto& row = rows[index];
        if (row.stableId.empty() || row.label.empty() || row.value.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string(collectionName) + " metadata is incomplete",
                                     ErrorSubsystem::Editor);
        }
        for (std::size_t other = index + 1; other < rows.size(); ++other) {
            if (row.stableId == rows[other].stableId) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         std::string(collectionName) + " IDs must be unique",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidatePaneSurfaceDesc(const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<void> {
    DUCT_TRY(ValidateEditorSurfaceAvailability(desc.availability));
    if (!IsFiniteRect(desc.contentRect) || !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        !std::isfinite(desc.metrics.toolRailWidth) || desc.metrics.toolRailWidth <= 0.0F ||
        !std::isfinite(desc.metrics.paneGap) || desc.metrics.paneGap < 0.0F ||
        !std::isfinite(desc.metrics.documentToolbarHeight) ||
        desc.metrics.documentToolbarHeight <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Profiler pane surface requires valid geometry and metrics",
                                 ErrorSubsystem::Editor);
    }
    return desc.availability.state == EditorSurfaceAvailabilityState::Ready
               ? ValidateEditorProfilerWorkspaceModel(desc.model)
               : Result<void>::Ok();
}

[[nodiscard]] auto DrawUnavailablePane(dgui::DguiCanvas& canvas,
                                       const EditorProfilerPaneSurfaceDesc& desc) -> Result<bool> {
    if (desc.availability.state == EditorSurfaceAvailabilityState::Ready) {
        return Result<bool>::Ok(false);
    }
    DUCT_TRY(DrawEditorUnavailableSurface(canvas, {.rect = desc.contentRect,
                                                   .availability = desc.availability,
                                                   .titleFont = desc.fonts.panelTitle,
                                                   .bodyFont = desc.fonts.body,
                                                   .background = desc.style.canvas,
                                                   .titleColor = desc.style.text,
                                                   .reasonColor = desc.style.textMuted,
                                                   .uiScale = desc.uiScale}));
    return Result<bool>::Ok(true);
}

[[nodiscard]] auto BuildPaneWorkspaceDesc(const EditorProfilerPaneSurfaceDesc& desc)
    -> EditorProfilerWorkspaceDesc {
    return {
        .layout = {.contextToolbar = desc.contentRect,
                   .toolRail = desc.contentRect,
                   .contextDeck = desc.contentRect,
                   .viewport = desc.contentRect,
                   .viewportToolbar = desc.contentRect,
                   .hotspots = desc.contentRect,
                   .inspector = desc.contentRect},
        .model = desc.model,
        .fonts = desc.fonts,
        .style = desc.style,
        .availability = desc.availability,
        .uiScale = desc.uiScale,
        .interactionEnabled = desc.interactionEnabled,
    };
}

} // namespace

auto IsValidEditorProfilerDomain(EditorProfilerDomain domain) noexcept -> bool {
    return domain == EditorProfilerDomain::Cpu || domain == EditorProfilerDomain::Gpu ||
           domain == EditorProfilerDomain::Memory;
}

auto IsValidEditorProfilerWorkspaceTool(EditorProfilerWorkspaceTool tool) noexcept -> bool {
    return ToolIndex(tool) < kEditorProfilerWorkspaceToolCount;
}

auto IsValidEditorProfilerCaptureState(EditorProfilerCaptureState state) noexcept -> bool {
    return state == EditorProfilerCaptureState::Captured ||
           state == EditorProfilerCaptureState::Capturing;
}

auto ValidateEditorProfilerWorkspaceModel(const EditorProfilerWorkspaceModel& model)
    -> Result<void> {
    if (!IsValidEditorProfilerDomain(model.domain) ||
        !IsValidEditorProfilerWorkspaceTool(model.tool) ||
        !IsValidEditorProfilerCaptureState(model.captureState)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Profiler workspace domain, tool, or capture state is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (model.target.empty() || model.captureWindow.empty() || model.filterHint.empty() ||
        model.liveStatus.empty() || model.capturedStatus.empty() || model.toolbarBudget.empty() ||
        model.graphTitle.empty() || model.graphBudget.empty() || model.sessionBudgets.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Profiler workspace requires complete session metadata",
                                 ErrorSubsystem::Editor);
    }
    if (std::ranges::any_of(model.sessionBudgets, &std::string_view::empty)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Profiler workspace session budget labels must not be empty",
                                 ErrorSubsystem::Editor);
    }
    if (model.frames.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Profiler workspace requires frame samples",
                                 ErrorSubsystem::Editor);
    }
    bool selectedFrameFound = false;
    std::optional<std::uint64_t> previousFrame;
    for (const auto& frame : model.frames) {
        if (!std::isfinite(frame.normalizedValue) || frame.normalizedValue < 0.0F ||
            frame.normalizedValue > 1.0F ||
            (previousFrame.has_value() && frame.frameId <= *previousFrame)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Profiler frame samples must be ordered, unique, finite, and normalized",
                ErrorSubsystem::Editor);
        }
        selectedFrameFound = selectedFrameFound || frame.frameId == model.selectedFrameId;
        previousFrame = frame.frameId;
    }
    if (!selectedFrameFound) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Profiler selected frame is not present in the sample catalog",
                                 ErrorSubsystem::Editor);
    }
    if (model.lanes.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "Profiler workspace requires frame lanes",
                                 ErrorSubsystem::Editor);
    }
    for (std::size_t index = 0; index < model.lanes.size(); ++index) {
        const auto& lane = model.lanes[index];
        if (lane.stableId.empty() || lane.label.empty() || lane.blocks.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData, "Profiler lane metadata is incomplete",
                                     ErrorSubsystem::Editor);
        }
        for (std::size_t other = index + 1; other < model.lanes.size(); ++other) {
            if (lane.stableId == model.lanes[other].stableId) {
                return Result<void>::Err(ErrorCode::InvalidData, "Profiler lane IDs must be unique",
                                         ErrorSubsystem::Editor);
            }
        }
        for (const auto& block : lane.blocks) {
            if (!std::isfinite(block.normalizedStart) || !std::isfinite(block.normalizedWidth) ||
                block.normalizedStart < 0.0F || block.normalizedWidth <= 0.0F ||
                block.normalizedStart + block.normalizedWidth > 1.0F) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Profiler lane blocks must be finite and contained in the lane domain",
                    ErrorSubsystem::Editor);
            }
        }
    }
    auto hotspots = ValidateMetricRows(model.hotspots, "Profiler hotspots");
    if (hotspots.IsErr()) {
        return hotspots;
    }
    return ValidateMetricRows(model.frameTotals, "Profiler frame totals");
}

auto DrawEditorProfilerContextBar(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                                  const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorProfilerWorkspaceResult>::Ok(EditorProfilerWorkspaceResult{});
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    DUCT_TRY(DrawToolbar(context));
    return Result<EditorProfilerWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorProfilerToolboxPane(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                   const dgui::DguiContext& dguiContext,
                                   const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorProfilerWorkspaceResult>::Ok(EditorProfilerWorkspaceResult{});
    }
    const float railWidth = desc.metrics.toolRailWidth * desc.uiScale;
    const float gap = desc.metrics.paneGap * desc.uiScale;
    if (desc.contentRect.Width() < railWidth) {
        return Result<EditorProfilerWorkspaceResult>::Err(
            ErrorCode::InvalidData, "Profiler Toolbox pane is too narrow for its tool rail",
            ErrorSubsystem::Editor);
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    workspace.layout.toolRail = {
        .min = desc.contentRect.min,
        .max = {.x = desc.contentRect.min.x + railWidth, .y = desc.contentRect.max.y},
    };
    workspace.layout.contextDeck = {
        .min = {.x = workspace.layout.toolRail.max.x + gap, .y = desc.contentRect.min.y},
        .max = desc.contentRect.max,
    };
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = foregroundCanvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    DUCT_TRY(DrawToolRail(context));
    const float deckWidth = desc.contentRect.Width() - railWidth - gap;
    if (deckWidth < kContextDeckMinimumWidth * desc.uiScale) {
        return Result<EditorProfilerWorkspaceResult>::Ok(std::move(context.result));
    }
    DUCT_TRY(DrawDeck(context));
    return Result<EditorProfilerWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorProfilerFrameGraphPane(dgui::DguiCanvas& canvas,
                                      const dgui::DguiContext& dguiContext,
                                      const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorProfilerWorkspaceResult>::Ok(EditorProfilerWorkspaceResult{});
    }
    const float horizontalInset = 10.0F * desc.uiScale;
    const float topInset = 14.0F * desc.uiScale;
    const float bottomInset = 10.0F * desc.uiScale;
    if (desc.contentRect.Width() <= horizontalInset * 2.0F ||
        desc.contentRect.Height() <= topInset + bottomInset + 48.0F * desc.uiScale) {
        return Result<EditorProfilerWorkspaceResult>::Err(
            ErrorCode::InvalidData, "Profiler Frame Graph pane is too small for its content",
            ErrorSubsystem::Editor);
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    const Rect content = ToRect(desc.contentRect);
    DUCT_TRY(Fill(context, content, workspace.style.graphCanvas));
    DUCT_TRY(DrawFrameGraphContent(context, {content.x + horizontalInset, content.y + topInset,
                                             content.width - horizontalInset * 2.0F,
                                             content.height - topInset - bottomInset}));
    return Result<EditorProfilerWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorProfilerThreadTimelinePane(dgui::DguiCanvas& canvas,
                                          const dgui::DguiContext& dguiContext,
                                          const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorProfilerWorkspaceResult>::Ok(EditorProfilerWorkspaceResult{});
    }
    const float inset = 10.0F * desc.uiScale;
    if (desc.contentRect.Width() <= inset * 2.0F ||
        desc.contentRect.Height() <= inset * 2.0F + 28.0F * desc.uiScale) {
        return Result<EditorProfilerWorkspaceResult>::Err(
            ErrorCode::InvalidData, "Profiler Thread Timeline pane is too small for its content",
            ErrorSubsystem::Editor);
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    const Rect content = ToRect(desc.contentRect);
    DUCT_TRY(Fill(context, content, workspace.style.graphCanvas));
    DUCT_TRY(DrawThreadTimelineContent(context, {content.x + inset, content.y + inset,
                                                 content.width - inset * 2.0F,
                                                 content.height - inset * 2.0F}));
    return Result<EditorProfilerWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorProfilerHotspotsPane(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                                    const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorProfilerWorkspaceResult>::Ok(EditorProfilerWorkspaceResult{});
    }
    const float requiredHeight =
        desc.uiScale * (34.0F + 28.0F * static_cast<float>(desc.model.hotspots.size()));
    if (desc.contentRect.Height() < requiredHeight) {
        return Result<EditorProfilerWorkspaceResult>::Err(
            ErrorCode::InvalidData, "Profiler Hotspots pane is too short for its metrics",
            ErrorSubsystem::Editor);
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    workspace.layout.hotspots = desc.contentRect;
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    DUCT_TRY(DrawHotspotsPaneContent(context));
    return Result<EditorProfilerWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorProfilerFrameInspectorPane(dgui::DguiCanvas& canvas,
                                          const dgui::DguiContext& dguiContext,
                                          const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorProfilerWorkspaceResult>::Ok(EditorProfilerWorkspaceResult{});
    }
    const float requiredHeight =
        desc.uiScale * (116.0F + 29.0F * static_cast<float>(desc.model.frameTotals.size()));
    if (desc.contentRect.Height() < requiredHeight) {
        return Result<EditorProfilerWorkspaceResult>::Err(
            ErrorCode::InvalidData, "Profiler Frame Inspector pane is too short for its metrics",
            ErrorSubsystem::Editor);
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    workspace.layout.inspector = desc.contentRect;
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    DUCT_TRY(DrawFrameInspectorPaneContent(context));
    return Result<EditorProfilerWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorProfilerWorkspace(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                 const dgui::DguiContext& dguiContext,
                                 const EditorProfilerWorkspaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult> {
    DUCT_TRY(ValidateEditorSurfaceAvailability(desc.availability));
    if (desc.availability.state == EditorSurfaceAvailabilityState::Unavailable) {
        DUCT_TRY(DrawEditorUnavailableSurface(canvas, {.rect = desc.layout.viewport,
                                                       .availability = desc.availability,
                                                       .titleFont = desc.fonts.panelTitle,
                                                       .bodyFont = desc.fonts.body,
                                                       .background = desc.style.canvas,
                                                       .titleColor = desc.style.text,
                                                       .reasonColor = desc.style.textMuted,
                                                       .uiScale = desc.uiScale}));
        return Result<EditorProfilerWorkspaceResult>::Ok(EditorProfilerWorkspaceResult{});
    }
    auto model = ValidateEditorProfilerWorkspaceModel(desc.model);
    if (model.IsErr()) {
        return Result<EditorProfilerWorkspaceResult>::Err(std::move(model).TakeError());
    }
    if (!std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        !IsFiniteRect(desc.layout.contextToolbar) || !IsFiniteRect(desc.layout.toolRail) ||
        !IsFiniteRect(desc.layout.contextDeck) || !IsFiniteRect(desc.layout.viewport) ||
        !IsFiniteRect(desc.layout.viewportToolbar) || !IsFiniteRect(desc.layout.hotspots) ||
        !IsFiniteRect(desc.layout.inspector)) {
        return Result<EditorProfilerWorkspaceResult>::Err(
            ErrorCode::InvalidData,
            "Profiler workspace requires positive scale and finite non-empty layout rectangles",
            ErrorSubsystem::Editor);
    }
    if (desc.layout.viewportToolbar.min.x != desc.layout.viewport.min.x ||
        desc.layout.viewportToolbar.max.x != desc.layout.viewport.max.x ||
        desc.layout.viewportToolbar.min.y != desc.layout.viewport.min.y ||
        desc.layout.viewportToolbar.max.y >= desc.layout.viewport.max.y) {
        return Result<EditorProfilerWorkspaceResult>::Err(
            ErrorCode::InvalidData,
            "Profiler viewport toolbar must be the full-width top band of the viewport",
            ErrorSubsystem::Editor);
    }
    const float lanesHeight = desc.layout.viewport.Height() - desc.layout.viewportToolbar.Height() -
                              desc.uiScale * 282.0F;
    if (lanesHeight <= desc.uiScale * 28.0F ||
        desc.layout.hotspots.Height() <
            desc.uiScale * (34.0F + 28.0F * static_cast<float>(desc.model.hotspots.size())) ||
        desc.layout.inspector.Height() <
            desc.uiScale * (116.0F + 29.0F * static_cast<float>(desc.model.frameTotals.size()))) {
        return Result<EditorProfilerWorkspaceResult>::Err(
            ErrorCode::InvalidData, "Profiler workspace content does not fit its supplied layout",
            ErrorSubsystem::Editor);
    }

    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = foregroundCanvas,
                        .dguiContext = dguiContext,
                        .desc = desc,
                        .scale = desc.uiScale};
    auto toolbar = DrawToolbar(context);
    if (toolbar.IsErr()) {
        return Result<EditorProfilerWorkspaceResult>::Err(std::move(toolbar).TakeError());
    }
    auto rail = DrawToolRail(context);
    if (rail.IsErr()) {
        return Result<EditorProfilerWorkspaceResult>::Err(std::move(rail).TakeError());
    }
    auto deck = DrawDeck(context);
    if (deck.IsErr()) {
        return Result<EditorProfilerWorkspaceResult>::Err(std::move(deck).TakeError());
    }
    auto workspace = DrawWorkspaceCanvas(context);
    if (workspace.IsErr()) {
        return Result<EditorProfilerWorkspaceResult>::Err(std::move(workspace).TakeError());
    }
    auto rightSide = DrawRightSide(context);
    if (rightSide.IsErr()) {
        return Result<EditorProfilerWorkspaceResult>::Err(std::move(rightSide).TakeError());
    }
    return Result<EditorProfilerWorkspaceResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
