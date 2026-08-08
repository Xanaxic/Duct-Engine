#include "engine/ui/editor_surfaces/editor_material_workspace_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_widgets/duct_tool_rail.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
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
    const EditorMaterialWorkspaceDesc& desc;
    EditorMaterialWorkspaceResult result;
    float scale = 1.0F;
};

constexpr float kFontPanelTitle = 12.0F;
constexpr float kFontBody = 11.0F;
constexpr float kFontAnnotation = 10.0F;
constexpr float kPanelRounding = 3.0F;
constexpr float kContextDeckMinimumWidth = 112.0F;

constexpr std::array kMaterialTools{
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "material-tool-select"},
                                         .iconRole = ui_theme::EditorIconRole::EditorSelect,
                                         .label = "Select"},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "material-tool-connect"},
                                         .iconRole = ui_theme::EditorIconRole::EditorSpline,
                                         .label = "Connect"},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "material-tool-parameter"},
                                         .iconRole = ui_theme::EditorIconRole::EditorMaterialTool,
                                         .label = "Parameter"},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "material-tool-texture"},
                                         .iconRole = ui_theme::EditorIconRole::EditorShading,
                                         .label = "Texture"},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "material-tool-math"},
                                         .iconRole = ui_theme::EditorIconRole::EditorGeometry,
                                         .label = "Math",
                                         .separatorBefore = true},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "material-tool-comment"},
                                         .iconRole = ui_theme::EditorIconRole::EditorObject,
                                         .label = "Comment"},
};

[[nodiscard]] constexpr auto ToolIndex(EditorMaterialWorkspaceTool tool) noexcept -> std::size_t {
    return static_cast<std::size_t>(tool);
}

[[nodiscard]] auto ToolFromIndex(std::size_t index) -> std::optional<EditorMaterialWorkspaceTool> {
    if (index >= kEditorMaterialWorkspaceToolCount) {
        return std::nullopt;
    }
    return static_cast<EditorMaterialWorkspaceTool>(index);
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

[[nodiscard]] auto DrawSwitch(DrawContext& context, const Rect& rect, bool enabled)
    -> Result<void> {
    const Rect box{rect.x + rect.width - Scaled(context, 14.0F),
                   rect.y + (rect.height - Scaled(context, 14.0F)) * 0.5F, Scaled(context, 14.0F),
                   Scaled(context, 14.0F)};
    auto inset = DrawInsetSurface(context, box, 1.0F);
    if (inset.IsErr() || !enabled) {
        return inset;
    }
    auto first =
        Line(context, {.x = box.x + Scaled(context, 3.0F), .y = box.y + Scaled(context, 7.0F)},
             {.x = box.x + Scaled(context, 6.0F), .y = box.y + Scaled(context, 10.0F)},
             context.desc.style.accent, Scaled(context, 1.5F));
    if (first.IsErr()) {
        return first;
    }
    return Line(context, {.x = box.x + Scaled(context, 6.0F), .y = box.y + Scaled(context, 10.0F)},
                {.x = box.x + Scaled(context, 11.0F), .y = box.y + Scaled(context, 4.0F)},
                context.desc.style.accentHigh, Scaled(context, 1.5F));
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
        TextVerticalCenter(context, context.desc.fonts.panelTitle, header, "MATERIAL DECK",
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
    const auto& tool = kMaterialTools[ToolIndex(context.desc.model.tool)];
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
    auto hint = Text(context, context.desc.fonts.annotation,
                     {.x = deck.x + Scaled(context, 58.0F), .y = y + Scaled(context, 31.0F)},
                     "Node graph authoring context", context.desc.style.textMuted, kFontAnnotation);
    y += identity.height;
    return hint;
}

[[nodiscard]] auto DrawToggleRow(DrawContext& context, const Rect& deck, float y,
                                 std::string_view label, std::string_view stableId,
                                 EditorMaterialWorkspaceOption option, bool value) -> Result<void> {
    auto rowLabel = DrawDeckRowLabel(context, deck.x, y, label);
    if (rowLabel.IsErr()) {
        return rowLabel;
    }
    const Rect toggle{deck.x + deck.width - Scaled(context, 39.0F), y + Scaled(context, 5.0F),
                      Scaled(context, 30.0F), Scaled(context, 16.0F)};
    auto interaction = Hit(context, stableId, toggle);
    if (interaction.IsErr()) {
        return Result<void>::Err(std::move(interaction).TakeError());
    }
    if (interaction.Unwrap().clicked) {
        context.result.intents.emplace_back(
            EditorSetMaterialWorkspaceOptionIntent{.option = option, .enabled = !value});
    }
    return DrawSwitch(context, toggle, value);
}

[[nodiscard]] auto DrawDeck(DrawContext& context) -> Result<void> {
    const Rect deck = ToRect(context.desc.layout.contextDeck);
    float y = 0.0F;
    auto identity = DrawDeckIdentity(context, deck, y);
    if (identity.IsErr()) {
        return identity;
    }
    auto paletteHeader = DrawSectionHeader(context, deck.x, y, deck.width, "NODE PALETTE");
    if (paletteHeader.IsErr()) {
        return paletteHeader;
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
    auto searchText =
        TextVerticalCenter(context, context.desc.fonts.body, search, "Search nodes...",
                           context.desc.style.textMuted, 24.0F, kFontBody);
    if (searchText.IsErr()) {
        return searchText;
    }
    y += Scaled(context, 29.0F);
    for (const auto& category : context.desc.model.nodeCategories) {
        const Rect row{deck.x + Scaled(context, 9.0F), y, deck.width - Scaled(context, 18.0F),
                       Scaled(context, 23.0F)};
        auto divider = HorizontalLine(context, row.x, row.x + row.width,
                                      row.y + row.height - Scaled(context, 1.0F),
                                      WithAlpha(context.desc.style.divider, 64));
        if (divider.IsErr()) {
            return divider;
        }
        auto chevron = Icon(context, ui_theme::EditorIconRole::EditorChevronRight,
                            {row.x + Scaled(context, 2.0F), row.y + Scaled(context, 6.0F),
                             Scaled(context, 11.0F), Scaled(context, 11.0F)},
                            context.desc.style.textMuted);
        if (chevron.IsErr()) {
            return chevron;
        }
        auto label = TextVerticalCenter(context, context.desc.fonts.body, row, category.label,
                                        context.desc.style.textSecondary, 19.0F, kFontBody);
        if (label.IsErr()) {
            return label;
        }
        auto count = TextVerticalCenter(context, context.desc.fonts.body, row, category.count,
                                        context.desc.style.textMuted,
                                        row.width / context.scale - 18.0F, kFontBody);
        if (count.IsErr()) {
            return count;
        }
        y += Scaled(context, 23.0F);
    }
    y += Scaled(context, 7.0F);
    auto settingsHeader = DrawSectionHeader(context, deck.x, y, deck.width, "GRAPH SETTINGS");
    if (settingsHeader.IsErr()) {
        return settingsHeader;
    }
    y += Scaled(context, 25.0F);
    auto domainLabel = DrawDeckRowLabel(context, deck.x, y, "Domain");
    if (domainLabel.IsErr()) {
        return domainLabel;
    }
    auto domain = DrawDropDownField(context,
                                    {deck.x + Scaled(context, 88.0F), y + Scaled(context, 2.0F),
                                     deck.width - Scaled(context, 98.0F), Scaled(context, 22.0F)},
                                    context.desc.model.domain);
    if (domain.IsErr()) {
        return domain;
    }
    y += Scaled(context, 25.0F);
    auto blendLabel = DrawDeckRowLabel(context, deck.x, y, "Blend");
    if (blendLabel.IsErr()) {
        return blendLabel;
    }
    auto blend = DrawDropDownField(context,
                                   {deck.x + Scaled(context, 88.0F), y + Scaled(context, 2.0F),
                                    deck.width - Scaled(context, 98.0F), Scaled(context, 22.0F)},
                                   context.desc.model.blendMode);
    if (blend.IsErr()) {
        return blend;
    }
    y += Scaled(context, 25.0F);
    auto live =
        DrawToggleRow(context, deck, y, "Live Preview", "material-live-preview",
                      EditorMaterialWorkspaceOption::LivePreview, context.desc.model.livePreview);
    if (live.IsErr()) {
        return live;
    }
    y += Scaled(context, 25.0F);
    auto sided =
        DrawToggleRow(context, deck, y, "Two Sided", "material-two-sided",
                      EditorMaterialWorkspaceOption::TwoSided, context.desc.model.twoSided);
    if (sided.IsErr()) {
        return sided;
    }
    y += Scaled(context, 34.0F);
    const Rect hint{deck.x + Scaled(context, 9.0F), y, deck.width - Scaled(context, 18.0F),
                    Scaled(context, 47.0F)};
    auto hintSurface = DrawInsetSurface(context, hint);
    if (hintSurface.IsErr()) {
        return hintSurface;
    }
    auto firstHint = Text(
        context, context.desc.fonts.annotation,
        {.x = hint.x + Scaled(context, 8.0F), .y = hint.y + Scaled(context, 8.0F)},
        "Drag from a pin to create a typed link.", context.desc.style.textMuted, kFontAnnotation);
    if (firstHint.IsErr()) {
        return firstHint;
    }
    return Text(context, context.desc.fonts.annotation,
                {.x = hint.x + Scaled(context, 8.0F), .y = hint.y + Scaled(context, 25.0F)},
                "Compile errors stay attached to the node.", context.desc.style.textMuted,
                kFontAnnotation);
}

[[nodiscard]] auto DrawMaterialNode(DrawContext& context, const Rect& rect,
                                    const EditorMaterialNodeModel& node, bool selected)
    -> Result<void> {
    auto surface = DrawFlatSurface(context, rect, context.desc.style.panel, 2.0F);
    if (surface.IsErr()) {
        return surface;
    }
    if (selected) {
        auto selection = Stroke(context, rect, context.desc.style.accent, Scaled(context, 2.0F),
                                Scaled(context, 1.0F));
        if (selection.IsErr()) {
            return selection;
        }
    }
    const Rect header{rect.x, rect.y, rect.width, Scaled(context, 25.0F)};
    auto headerFill = Fill(
        context, header, selected ? context.desc.style.surfaceSelected : context.desc.style.raised,
        Scaled(context, 2.0F));
    if (headerFill.IsErr()) {
        return headerFill;
    }
    auto divider = HorizontalLine(context, rect.x + Scaled(context, 3.0F),
                                  rect.x + rect.width - Scaled(context, 3.0F),
                                  rect.y + Scaled(context, 24.0F), context.desc.style.shadow);
    if (divider.IsErr()) {
        return divider;
    }
    auto title = TextVerticalCenter(
        context, context.desc.fonts.body, header, node.title,
        selected ? context.desc.style.text : context.desc.style.textSecondary, 9.0F, kFontBody);
    if (title.IsErr()) {
        return title;
    }
    auto subtitle =
        Text(context, context.desc.fonts.annotation,
             {.x = rect.x + Scaled(context, 9.0F), .y = rect.y + Scaled(context, 36.0F)},
             node.subtitle, context.desc.style.textMuted, kFontAnnotation);
    if (subtitle.IsErr()) {
        return subtitle;
    }
    float lineY = rect.y + Scaled(context, 38.0F);
    for (std::size_t index = 0; index < node.detailLines.size(); ++index) {
        const bool primaryDetail = index == 0;
        const auto& font = primaryDetail ? context.desc.fonts.body : context.desc.fonts.annotation;
        auto detail =
            Text(context, font, {.x = rect.x + Scaled(context, 12.0F), .y = lineY},
                 node.detailLines[index],
                 primaryDetail ? context.desc.style.textSecondary : context.desc.style.textMuted,
                 primaryDetail ? kFontBody : kFontAnnotation);
        if (detail.IsErr()) {
            return detail;
        }
        lineY += Scaled(context, 20.0F);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawPreviewSphere(DrawContext& context, const Rect& canvas) -> Result<void> {
    const dgui::DguiVec2 center{.x = canvas.x + canvas.width * 0.5F,
                                .y = canvas.y + canvas.height * 0.48F};
    auto shadow =
        context.canvas.AddEllipseFilled({.x = center.x, .y = center.y + Scaled(context, 172.0F)},
                                        {.x = Scaled(context, 154.0F), .y = Scaled(context, 28.0F)},
                                        context.desc.style.previewShadow);
    if (shadow.IsErr()) {
        return shadow;
    }
    auto outer = context.canvas.AddCircleFilled(center, Scaled(context, 146.0F),
                                                context.desc.style.previewSphereOuter);
    if (outer.IsErr()) {
        return outer;
    }
    auto mid = context.canvas.AddCircleFilled(
        {.x = center.x - Scaled(context, 23.0F), .y = center.y - Scaled(context, 26.0F)},
        Scaled(context, 117.0F), context.desc.style.previewSphereMid);
    if (mid.IsErr()) {
        return mid;
    }
    auto inner = context.canvas.AddCircleFilled(
        {.x = center.x - Scaled(context, 47.0F), .y = center.y - Scaled(context, 53.0F)},
        Scaled(context, 72.0F), context.desc.style.previewSphereInner);
    if (inner.IsErr()) {
        return inner;
    }
    auto highlight = context.canvas.AddCircleFilled(
        {.x = center.x - Scaled(context, 66.0F), .y = center.y - Scaled(context, 71.0F)},
        Scaled(context, 27.0F), context.desc.style.previewSphereHighlight);
    if (highlight.IsErr()) {
        return highlight;
    }
    auto outline = context.canvas.AddCircle(
        center, Scaled(context, 146.0F), context.desc.style.accentBorder, 0, Scaled(context, 1.0F));
    if (outline.IsErr()) {
        return outline;
    }
    return Text(context, context.desc.fonts.body,
                {.x = canvas.x + Scaled(context, 12.0F), .y = canvas.y + Scaled(context, 12.0F)},
                context.desc.model.livePreview ? "LIVE MATERIAL PREVIEW" : "PREVIEW PAUSED",
                context.desc.model.livePreview ? context.desc.style.success
                                               : context.desc.style.warning,
                kFontBody);
}

[[nodiscard]] auto DrawGraph(DrawContext& context, const Rect& canvas) -> Result<void> {
    const std::array nodes{
        Rect{canvas.x + Scaled(context, 76.0F), canvas.y + Scaled(context, 104.0F),
             Scaled(context, 156.0F), Scaled(context, 86.0F)},
        Rect{canvas.x + canvas.width * 0.42F, canvas.y + Scaled(context, 167.0F),
             Scaled(context, 122.0F), Scaled(context, 72.0F)},
        Rect{canvas.x + canvas.width - Scaled(context, 252.0F), canvas.y + Scaled(context, 112.0F),
             Scaled(context, 178.0F), Scaled(context, 150.0F)},
    };
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        auto interaction = Hit(context, context.desc.model.nodes[index].stableId, nodes[index]);
        if (interaction.IsErr()) {
            return Result<void>::Err(std::move(interaction).TakeError());
        }
        if (interaction.Unwrap().clicked) {
            context.result.intents.emplace_back(EditorSelectMaterialNodeIntent{
                .stableId = std::string(context.desc.model.nodes[index].stableId)});
        }
    }
    const dgui::DguiVec2 textureOut{.x = nodes[0].x + nodes[0].width,
                                    .y = nodes[0].y + Scaled(context, 55.0F)};
    const dgui::DguiVec2 multiplyIn{.x = nodes[1].x, .y = nodes[1].y + Scaled(context, 42.0F)};
    const dgui::DguiVec2 multiplyOut{.x = nodes[1].x + nodes[1].width,
                                     .y = nodes[1].y + Scaled(context, 42.0F)};
    const dgui::DguiVec2 outputIn{.x = nodes[2].x, .y = nodes[2].y + Scaled(context, 55.0F)};
    auto firstLink = context.canvas.AddBezierCubic(
        textureOut, {.x = textureOut.x + Scaled(context, 70.0F), .y = textureOut.y},
        {.x = multiplyIn.x - Scaled(context, 70.0F), .y = multiplyIn.y}, multiplyIn,
        context.desc.style.graphLink, Scaled(context, 2.0F));
    if (firstLink.IsErr()) {
        return firstLink;
    }
    auto secondLink = context.canvas.AddBezierCubic(
        multiplyOut, {.x = multiplyOut.x + Scaled(context, 66.0F), .y = multiplyOut.y},
        {.x = outputIn.x - Scaled(context, 66.0F), .y = outputIn.y}, outputIn,
        context.desc.style.graphLink, Scaled(context, 2.0F));
    if (secondLink.IsErr()) {
        return secondLink;
    }
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        auto node = DrawMaterialNode(context, nodes[index], context.desc.model.nodes[index],
                                     context.desc.model.nodes[index].stableId ==
                                         context.desc.model.selectedNodeId);
        if (node.IsErr()) {
            return node;
        }
    }
    for (const dgui::DguiVec2 pin : {textureOut, multiplyIn, multiplyOut, outputIn}) {
        auto dot =
            context.canvas.AddCircleFilled(pin, Scaled(context, 4.0F), context.desc.style.graphPin);
        if (dot.IsErr()) {
            return dot;
        }
    }
    return Text(context, context.desc.fonts.annotation,
                {.x = canvas.x + Scaled(context, 10.0F),
                 .y = canvas.y + canvas.height - Scaled(context, 21.0F)},
                context.desc.model.graphStats, context.desc.style.textMuted, kFontAnnotation);
}

[[nodiscard]] auto DrawCanvas(DrawContext& context) -> Result<void> {
    const Rect viewport = ToRect(context.desc.layout.viewport);
    auto surface =
        Fill(context, viewport, context.desc.style.canvas, Scaled(context, kPanelRounding));
    if (surface.IsErr()) {
        return surface;
    }
    const Rect toolbar = ToRect(context.desc.layout.viewportToolbar);
    auto toolbarSurface = DrawPanelHeaderSurface(context, toolbar);
    if (toolbarSurface.IsErr()) {
        return toolbarSurface;
    }
    auto name = TextVerticalCenter(context, context.desc.fonts.body, toolbar,
                                   context.desc.model.materialName, context.desc.style.text, 10.0F,
                                   kFontBody);
    if (name.IsErr()) {
        return name;
    }
    const Rect viewLabel{toolbar.x + Scaled(context, 174.0F), toolbar.y, Scaled(context, 98.0F),
                         toolbar.height};
    auto mode = TextVerticalCenter(context, context.desc.fonts.body, viewLabel,
                                   context.desc.model.view == EditorMaterialWorkspaceView::Graph
                                       ? "Graph  ·  100%"
                                       : "Preview  ·  Lit",
                                   context.desc.style.textSecondary, 0.0F, kFontBody);
    if (mode.IsErr()) {
        return mode;
    }
    auto compileSize =
        Measure(context, context.desc.fonts.body, context.desc.model.compileStatus, kFontBody);
    if (compileSize.IsErr()) {
        return Result<void>::Err(std::move(compileSize).TakeError());
    }
    auto compile =
        Text(context, context.desc.fonts.body,
             {.x = toolbar.x + toolbar.width - compileSize.Unwrap().x - Scaled(context, 10.0F),
              .y = toolbar.y + (toolbar.height - compileSize.Unwrap().y) * 0.5F},
             context.desc.model.compileStatus, context.desc.style.success, kFontBody);
    if (compile.IsErr()) {
        return compile;
    }
    const Rect canvas{viewport.x, viewport.y + toolbar.height, viewport.width,
                      viewport.height - toolbar.height};
    auto canvasFill = Fill(context, canvas, context.desc.style.graphCanvas);
    if (canvasFill.IsErr()) {
        return canvasFill;
    }
    for (float x = canvas.x; x < canvas.x + canvas.width; x += Scaled(context, 32.0F)) {
        const bool major = static_cast<int>((x - canvas.x) / Scaled(context, 32.0F)) % 4 == 0;
        auto grid = VerticalLine(context, x, canvas.y, canvas.y + canvas.height,
                                 major ? WithAlpha(context.desc.style.borderStrong, 82)
                                       : WithAlpha(context.desc.style.divider, 45));
        if (grid.IsErr()) {
            return grid;
        }
    }
    for (float y = canvas.y; y < canvas.y + canvas.height; y += Scaled(context, 32.0F)) {
        const bool major = static_cast<int>((y - canvas.y) / Scaled(context, 32.0F)) % 4 == 0;
        auto grid = HorizontalLine(context, canvas.x, canvas.x + canvas.width, y,
                                   major ? WithAlpha(context.desc.style.borderStrong, 82)
                                         : WithAlpha(context.desc.style.divider, 45));
        if (grid.IsErr()) {
            return grid;
        }
    }
    return context.desc.model.view == EditorMaterialWorkspaceView::Preview
               ? DrawPreviewSphere(context, canvas)
               : DrawGraph(context, canvas);
}

[[nodiscard]] auto SelectedNode(const EditorMaterialWorkspaceModel& model)
    -> const EditorMaterialNodeModel* {
    const auto found =
        std::ranges::find(model.nodes, model.selectedNodeId, &EditorMaterialNodeModel::stableId);
    return found == model.nodes.end() ? nullptr : &*found;
}

[[nodiscard]] auto DrawParametersPaneContent(DrawContext& context) -> Result<void> {
    const Rect parameters = ToRect(context.desc.layout.parameters);
    auto panel =
        Fill(context, parameters, context.desc.style.panel, Scaled(context, kPanelRounding));
    if (panel.IsErr()) {
        return panel;
    }
    const Rect parametersHeader{parameters.x, parameters.y, parameters.width,
                                Scaled(context, 27.0F)};
    auto headerSurface = DrawPanelHeaderSurface(context, parametersHeader);
    if (headerSurface.IsErr()) {
        return headerSurface;
    }
    auto title = TextVerticalCenter(context, context.desc.fonts.panelTitle, parametersHeader,
                                    "MATERIAL PARAMETERS", context.desc.style.textSecondary, 10.0F,
                                    kFontPanelTitle);
    if (title.IsErr()) {
        return title;
    }
    float y = parameters.y + Scaled(context, 34.0F);
    for (const auto& parameter : context.desc.model.parameters) {
        const Rect row{parameters.x + Scaled(context, 8.0F), y,
                       parameters.width - Scaled(context, 16.0F), Scaled(context, 28.0F)};
        auto divider = HorizontalLine(context, row.x, row.x + row.width,
                                      row.y + row.height - Scaled(context, 1.0F),
                                      WithAlpha(context.desc.style.divider, 64));
        if (divider.IsErr()) {
            return divider;
        }
        auto label = TextVerticalCenter(context, context.desc.fonts.body, row, parameter.label,
                                        context.desc.style.textSecondary, 0.0F, kFontBody);
        if (label.IsErr()) {
            return label;
        }
        auto valueSize = Measure(context, context.desc.fonts.body, parameter.value, kFontBody);
        if (valueSize.IsErr()) {
            return Result<void>::Err(std::move(valueSize).TakeError());
        }
        auto value = Text(context, context.desc.fonts.body,
                          {.x = row.x + row.width - valueSize.Unwrap().x,
                           .y = row.y + (row.height - valueSize.Unwrap().y) * 0.5F},
                          parameter.value, context.desc.style.text, kFontBody);
        if (value.IsErr()) {
            return value;
        }
        y += Scaled(context, 28.0F);
    }

    return Result<void>::Ok();
}

[[nodiscard]] auto DrawNodeInspectorPaneContent(DrawContext& context) -> Result<void> {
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
        context, context.desc.fonts.panelTitle, inspectorHeader, "NODE INSPECTOR",
        context.desc.style.textSecondary, 10.0F, kFontPanelTitle);
    if (inspectorTitle.IsErr()) {
        return inspectorTitle;
    }
    const EditorMaterialNodeModel* node = SelectedNode(context.desc.model);
    if (node == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Material workspace selected node disappeared during drawing",
                                 ErrorSubsystem::Editor);
    }
    float y = inspector.y + Scaled(context, 35.0F);
    const Rect identity{inspector.x + Scaled(context, 8.0F), y,
                        inspector.width - Scaled(context, 16.0F), Scaled(context, 48.0F)};
    auto identitySurface = DrawFlatSurface(context, identity, context.desc.style.raised);
    if (identitySurface.IsErr()) {
        return identitySurface;
    }
    auto nodeIcon = Icon(context, ui_theme::EditorIconRole::EditorMaterialTool,
                         {identity.x + Scaled(context, 9.0F), identity.y + Scaled(context, 11.0F),
                          Scaled(context, 26.0F), Scaled(context, 26.0F)});
    if (nodeIcon.IsErr()) {
        return nodeIcon;
    }
    auto nodeTitle =
        Text(context, context.desc.fonts.body,
             {.x = identity.x + Scaled(context, 44.0F), .y = identity.y + Scaled(context, 9.0F)},
             node->title, context.desc.style.text, kFontBody);
    if (nodeTitle.IsErr()) {
        return nodeTitle;
    }
    auto nodeStatus =
        Text(context, context.desc.fonts.body,
             {.x = identity.x + Scaled(context, 44.0F), .y = identity.y + Scaled(context, 27.0F)},
             node->status, context.desc.style.success, kFontBody);
    if (nodeStatus.IsErr()) {
        return nodeStatus;
    }
    y += Scaled(context, 57.0F);
    auto properties = DrawSectionHeader(context, inspector.x, y, inspector.width, "PROPERTIES");
    if (properties.IsErr()) {
        return properties;
    }
    y += Scaled(context, 28.0F);
    auto typeLabel = DrawDeckRowLabel(context, inspector.x, y, "Type");
    if (typeLabel.IsErr()) {
        return typeLabel;
    }
    auto type =
        DrawDropDownField(context,
                          {inspector.x + Scaled(context, 84.0F), y + Scaled(context, 2.0F),
                           inspector.width - Scaled(context, 94.0F), Scaled(context, 23.0F)},
                          node->type);
    if (type.IsErr()) {
        return type;
    }
    y += Scaled(context, 29.0F);
    auto previewLabel = DrawDeckRowLabel(context, inspector.x, y, "Preview");
    if (previewLabel.IsErr()) {
        return previewLabel;
    }
    return DrawField(context,
                     {inspector.x + Scaled(context, 84.0F), y + Scaled(context, 2.0F),
                      inspector.width - Scaled(context, 94.0F), Scaled(context, 23.0F)},
                     node->preview);
}

[[nodiscard]] auto DrawRightSide(DrawContext& context) -> Result<void> {
    auto parameters = DrawParametersPaneContent(context);
    if (parameters.IsErr()) {
        return parameters;
    }
    return DrawNodeInspectorPaneContent(context);
}

[[nodiscard]] auto DrawToolbar(DrawContext& context) -> Result<void> {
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
         .page = EditorWorkspacePage::Materials,
         .activeMode = static_cast<std::size_t>(context.desc.model.view),
         .status = context.desc.model.toolbarStatus,
         .fonts = {.body = context.desc.fonts.body, .annotation = context.desc.fonts.annotation},
         .style = toolbarStyle,
         .uiScale = context.scale,
         .interactionEnabled = context.desc.interactionEnabled});
    if (drawn.IsErr()) {
        return Result<void>::Err(std::move(drawn).TakeError());
    }
    for (const EditorContextToolbarIntent& intent : drawn.Unwrap().intents) {
        const auto* selected = std::get_if<EditorSelectPageModeIntent>(&intent);
        if (selected == nullptr || selected->page != EditorWorkspacePage::Materials ||
            selected->index > static_cast<std::size_t>(EditorMaterialWorkspaceView::Preview)) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Material context toolbar returned an invalid or scene-only intent",
                ErrorSubsystem::Editor);
        }
        context.result.intents.emplace_back(EditorSetMaterialWorkspaceViewIntent{
            .view = static_cast<EditorMaterialWorkspaceView>(selected->index)});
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
                                     {.id = {.value = "material-tools"},
                                      .rect = context.desc.layout.toolRail,
                                      .items = kMaterialTools,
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
                                     "Material tool rail returned an invalid tool index",
                                     ErrorSubsystem::Editor);
        }
        context.result.intents.emplace_back(EditorSetMaterialWorkspaceToolIntent{.tool = *tool});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidatePaneSurfaceDesc(const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<void> {
    DUCT_TRY(ValidateEditorSurfaceAvailability(desc.availability));
    if (!IsFiniteRect(desc.contentRect) || !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        !std::isfinite(desc.metrics.toolRailWidth) || desc.metrics.toolRailWidth <= 0.0F ||
        !std::isfinite(desc.metrics.paneGap) || desc.metrics.paneGap < 0.0F ||
        !std::isfinite(desc.metrics.documentToolbarHeight) ||
        desc.metrics.documentToolbarHeight <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Material pane surface requires valid geometry and metrics",
                                 ErrorSubsystem::Editor);
    }
    return desc.availability.state == EditorSurfaceAvailabilityState::Ready
               ? ValidateEditorMaterialWorkspaceModel(desc.model)
               : Result<void>::Ok();
}

[[nodiscard]] auto DrawUnavailablePane(dgui::DguiCanvas& canvas,
                                       const EditorMaterialPaneSurfaceDesc& desc) -> Result<bool> {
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

[[nodiscard]] auto BuildPaneWorkspaceDesc(const EditorMaterialPaneSurfaceDesc& desc)
    -> EditorMaterialWorkspaceDesc {
    return {
        .layout = {.contextToolbar = desc.contentRect,
                   .toolRail = desc.contentRect,
                   .contextDeck = desc.contentRect,
                   .viewport = desc.contentRect,
                   .viewportToolbar = desc.contentRect,
                   .parameters = desc.contentRect,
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

auto IsValidEditorMaterialWorkspaceView(EditorMaterialWorkspaceView view) noexcept -> bool {
    return view == EditorMaterialWorkspaceView::Graph ||
           view == EditorMaterialWorkspaceView::Preview;
}

auto IsValidEditorMaterialWorkspaceTool(EditorMaterialWorkspaceTool tool) noexcept -> bool {
    return ToolIndex(tool) < kEditorMaterialWorkspaceToolCount;
}

auto ValidateEditorMaterialWorkspaceModel(const EditorMaterialWorkspaceModel& model)
    -> Result<void> {
    if (model.materialName.empty() || model.toolbarStatus.empty() || model.compileStatus.empty() ||
        model.graphStats.empty() || model.domain.empty() || model.blendMode.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Material workspace requires non-empty display metadata",
                                 ErrorSubsystem::Editor);
    }
    if (!IsValidEditorMaterialWorkspaceView(model.view) ||
        !IsValidEditorMaterialWorkspaceTool(model.tool)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Material workspace view or tool is outside its domain",
                                 ErrorSubsystem::Editor);
    }
    if (model.nodeCategories.empty() || model.nodes.size() != 3 || model.parameters.empty() ||
        model.selectedNodeId.empty()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Material workspace requires categories, three approved graph slots, parameters, and "
            "a selected node",
            ErrorSubsystem::Editor);
    }
    bool selectedFound = false;
    for (std::size_t index = 0; index < model.nodes.size(); ++index) {
        const auto& node = model.nodes[index];
        if (node.stableId.empty() || node.title.empty() || node.subtitle.empty() ||
            node.status.empty() || node.type.empty() || node.preview.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Material workspace node metadata is incomplete",
                                     ErrorSubsystem::Editor);
        }
        if (node.stableId == model.selectedNodeId) {
            selectedFound = true;
        }
        for (std::size_t other = index + 1; other < model.nodes.size(); ++other) {
            if (node.stableId == model.nodes[other].stableId) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Material workspace node IDs must be unique",
                                         ErrorSubsystem::Editor);
            }
        }
    }
    if (!selectedFound) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Material workspace selected node is not present in the model",
                                 ErrorSubsystem::Editor);
    }
    for (const auto& category : model.nodeCategories) {
        if (category.label.empty() || category.count.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Material workspace category metadata is incomplete",
                                     ErrorSubsystem::Editor);
        }
    }
    for (const auto& parameter : model.parameters) {
        if (parameter.label.empty() || parameter.value.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Material workspace parameter metadata is incomplete",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto DrawEditorMaterialContextBar(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                                  const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorMaterialWorkspaceResult>::Ok(EditorMaterialWorkspaceResult{});
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    workspace.layout.contextToolbar = desc.contentRect;
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    DUCT_TRY(DrawToolbar(context));
    return Result<EditorMaterialWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorMaterialToolboxPane(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                   const dgui::DguiContext& dguiContext,
                                   const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorMaterialWorkspaceResult>::Ok(EditorMaterialWorkspaceResult{});
    }
    const float railWidth = desc.metrics.toolRailWidth * desc.uiScale;
    const float gap = desc.metrics.paneGap * desc.uiScale;
    if (desc.contentRect.Width() < railWidth) {
        return Result<EditorMaterialWorkspaceResult>::Err(
            ErrorCode::InvalidData, "Material Toolbox pane is too narrow for its tool rail",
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
        return Result<EditorMaterialWorkspaceResult>::Ok(std::move(context.result));
    }
    DUCT_TRY(DrawDeck(context));
    return Result<EditorMaterialWorkspaceResult>::Ok(std::move(context.result));
}

namespace {

[[nodiscard]] auto DrawMaterialDocumentPane(dgui::DguiCanvas& canvas,
                                            const dgui::DguiContext& dguiContext,
                                            const EditorMaterialPaneSurfaceDesc& desc,
                                            EditorMaterialWorkspaceView view)
    -> Result<EditorMaterialWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorMaterialWorkspaceResult>::Ok(EditorMaterialWorkspaceResult{});
    }
    const float toolbarHeight = desc.metrics.documentToolbarHeight * desc.uiScale;
    if (desc.contentRect.Height() <= toolbarHeight) {
        return Result<EditorMaterialWorkspaceResult>::Err(
            ErrorCode::InvalidData, "Material document pane is too short for its toolbar",
            ErrorSubsystem::Editor);
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    workspace.model.view = view;
    workspace.layout.viewport = desc.contentRect;
    workspace.layout.viewportToolbar = {
        .min = desc.contentRect.min,
        .max = {.x = desc.contentRect.max.x, .y = desc.contentRect.min.y + toolbarHeight},
    };
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    DUCT_TRY(DrawCanvas(context));
    return Result<EditorMaterialWorkspaceResult>::Ok(std::move(context.result));
}

} // namespace

auto DrawEditorMaterialGraphPane(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                                 const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult> {
    return DrawMaterialDocumentPane(canvas, dguiContext, desc, EditorMaterialWorkspaceView::Graph);
}

auto DrawEditorMaterialPreviewPane(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                                   const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult> {
    return DrawMaterialDocumentPane(canvas, dguiContext, desc,
                                    EditorMaterialWorkspaceView::Preview);
}

auto DrawEditorMaterialParametersPane(dgui::DguiCanvas& canvas,
                                      const dgui::DguiContext& dguiContext,
                                      const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorMaterialWorkspaceResult>::Ok(EditorMaterialWorkspaceResult{});
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    workspace.layout.parameters = desc.contentRect;
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    DUCT_TRY(DrawParametersPaneContent(context));
    return Result<EditorMaterialWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorMaterialNodeInspectorPane(dgui::DguiCanvas& canvas,
                                         const dgui::DguiContext& dguiContext,
                                         const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorMaterialWorkspaceResult>::Ok(EditorMaterialWorkspaceResult{});
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    workspace.layout.inspector = desc.contentRect;
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    DUCT_TRY(DrawNodeInspectorPaneContent(context));
    return Result<EditorMaterialWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorMaterialWorkspace(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                 const dgui::DguiContext& dguiContext,
                                 const EditorMaterialWorkspaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult> {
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
        return Result<EditorMaterialWorkspaceResult>::Ok(EditorMaterialWorkspaceResult{});
    }
    auto model = ValidateEditorMaterialWorkspaceModel(desc.model);
    if (model.IsErr()) {
        return Result<EditorMaterialWorkspaceResult>::Err(std::move(model).TakeError());
    }
    if (!std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        !IsFiniteRect(desc.layout.contextToolbar) || !IsFiniteRect(desc.layout.toolRail) ||
        !IsFiniteRect(desc.layout.contextDeck) || !IsFiniteRect(desc.layout.viewport) ||
        !IsFiniteRect(desc.layout.viewportToolbar) || !IsFiniteRect(desc.layout.parameters) ||
        !IsFiniteRect(desc.layout.inspector)) {
        return Result<EditorMaterialWorkspaceResult>::Err(
            ErrorCode::InvalidData,
            "Material workspace requires positive scale and finite non-empty layout rectangles",
            ErrorSubsystem::Editor);
    }
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = foregroundCanvas,
                        .dguiContext = dguiContext,
                        .desc = desc,
                        .scale = desc.uiScale};
    auto toolbar = DrawToolbar(context);
    if (toolbar.IsErr()) {
        return Result<EditorMaterialWorkspaceResult>::Err(std::move(toolbar).TakeError());
    }
    auto rail = DrawToolRail(context);
    if (rail.IsErr()) {
        return Result<EditorMaterialWorkspaceResult>::Err(std::move(rail).TakeError());
    }
    auto deck = DrawDeck(context);
    if (deck.IsErr()) {
        return Result<EditorMaterialWorkspaceResult>::Err(std::move(deck).TakeError());
    }
    auto workspaceCanvas = DrawCanvas(context);
    if (workspaceCanvas.IsErr()) {
        return Result<EditorMaterialWorkspaceResult>::Err(std::move(workspaceCanvas).TakeError());
    }
    auto rightSide = DrawRightSide(context);
    if (rightSide.IsErr()) {
        return Result<EditorMaterialWorkspaceResult>::Err(std::move(rightSide).TakeError());
    }
    return Result<EditorMaterialWorkspaceResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
