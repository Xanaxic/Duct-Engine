#include "engine/ui/editor_surfaces/editor_scene_context_deck_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"
#include "engine/ui/editor_widgets/duct_select.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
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
    const dgui::DguiContext& dguiContext;
    const EditorSceneContextDeckDesc& desc;
    EditorSceneContextDeckResult result;
    Rect deck;
    ui_runtime::UiLayoutScale scale;
    float y = 0.0F;
};

constexpr float kFontPanelTitle = 12.0F;
constexpr float kFontBody = 11.0F;
constexpr float kFontAnnotation = 10.0F;
constexpr float kPanelRounding = 4.0F;
constexpr float kDeckInset = 9.0F;
constexpr float kDeckControlX = 88.0F;
constexpr float kDeckRowHeight = 25.0F;
constexpr float kDeckControlHeight = 22.0F;

constexpr std::array<std::string_view, 4> kSectionIds{
    "editor.scene.deck.section.tool-options",
    "editor.scene.deck.section.precise-input",
    "editor.scene.deck.section.snapping",
    "editor.scene.deck.section.help",
};

constexpr std::array<std::string_view, 8> kChoiceIds{
    "editor.scene.deck.choice.selection-scope",  "editor.scene.deck.choice.constraint",
    "editor.scene.deck.choice.input-mode",       "editor.scene.deck.choice.angle-step",
    "editor.scene.deck.choice.create-placement", "editor.scene.deck.choice.create-origin",
    "editor.scene.deck.choice.create-parent",    "editor.scene.deck.choice.volume-shape",
};

constexpr std::array<std::string_view, 15> kOptionIds{
    "editor.scene.deck.option.marquee-contain",     "editor.scene.deck.option.select-through",
    "editor.scene.deck.option.ignore-locked",       "editor.scene.deck.option.surface-align",
    "editor.scene.deck.option.duplicate-on-drag",   "editor.scene.deck.option.uniform-scale",
    "editor.scene.deck.option.preserve-transform",  "editor.scene.deck.option.link-axes",
    "editor.scene.deck.option.grid-snap",           "editor.scene.deck.option.angle-snap",
    "editor.scene.deck.option.scale-snap",          "editor.scene.deck.option.vertex-snap",
    "editor.scene.deck.option.surface-snap",        "editor.scene.deck.option.preserve-offset",
    "editor.scene.deck.option.auto-select-created",
};

constexpr std::array<std::string_view, 6> kSelectionFilterIds{
    "editor.scene.deck.filter.geometry", "editor.scene.deck.filter.prefab",
    "editor.scene.deck.filter.light",    "editor.scene.deck.filter.camera",
    "editor.scene.deck.filter.volume",   "editor.scene.deck.filter.empty",
};

constexpr std::array<std::string_view, 5> kCreateCategoryIds{
    "editor.scene.deck.create.category.primitive", "editor.scene.deck.create.category.scene",
    "editor.scene.deck.create.category.light",     "editor.scene.deck.create.category.utility",
    "editor.scene.deck.create.category.asset",
};

constexpr std::array<std::string_view, 4> kCreateTypeIds{
    "editor.scene.deck.create.type.0",
    "editor.scene.deck.create.type.1",
    "editor.scene.deck.create.type.2",
    "editor.scene.deck.create.type.3",
};

constexpr std::array<std::string_view, 4> kPivotActionIds{
    "editor.scene.deck.pivot.center-to-bounds",
    "editor.scene.deck.pivot.center-to-selection",
    "editor.scene.deck.pivot.align-to-object",
    "editor.scene.deck.pivot.reset",
};

[[nodiscard]] constexpr auto SectionIndex(EditorSceneContextDeckSection section) noexcept
    -> std::size_t {
    return static_cast<std::size_t>(section);
}

static_assert(SectionIndex(EditorSceneContextDeckSection::Help) + 1 ==
              kEditorSceneContextDeckSectionCount);
static_assert(kSectionIds.size() == kEditorSceneContextDeckSectionCount);

[[nodiscard]] constexpr auto ChoiceIndex(EditorSceneContextDeckChoice choice) noexcept
    -> std::size_t {
    return static_cast<std::size_t>(choice);
}

[[nodiscard]] constexpr auto OptionIndex(EditorSceneContextDeckOption option) noexcept
    -> std::size_t {
    return static_cast<std::size_t>(option);
}

[[nodiscard]] constexpr auto CategoryIndex(EditorSceneCreateCategory category) noexcept
    -> std::size_t {
    return static_cast<std::size_t>(category);
}

[[nodiscard]] constexpr auto CreateTypeCount(EditorSceneCreateCategory category) noexcept
    -> std::size_t {
    switch (category) {
    case EditorSceneCreateCategory::Primitive:
    case EditorSceneCreateCategory::Light:
        return 4;
    case EditorSceneCreateCategory::Scene:
    case EditorSceneCreateCategory::Utility:
    case EditorSceneCreateCategory::Asset:
        return 2;
    }
    return 0;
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

[[nodiscard]] auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.scale.Value();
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
    const float logicalPixelY = std::floor(y / context.scale.Value()) * context.scale.Value();
    return Line(context, {.x = x0, .y = logicalPixelY}, {.x = x1, .y = logicalPixelY}, color,
                thickness);
}

[[nodiscard]] auto Measure(DrawContext& context, const ui_theme::UiFontBinding& font,
                           std::string_view text, float size) -> Result<dgui::DguiVec2> {
    return context.canvas.MeasureText(font, Scaled(context, size), text);
}

[[nodiscard]] auto Text(DrawContext& context, const ui_theme::UiFontBinding& font,
                        dgui::DguiVec2 position, std::string_view text, dgui::DguiColor color,
                        float size) -> Result<void> {
    return context.canvas.AddText(font, Scaled(context, size), position, color, text);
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

[[nodiscard]] auto TextCentered(DrawContext& context, const ui_theme::UiFontBinding& font,
                                const Rect& rect, std::string_view text, dgui::DguiColor color,
                                float size) -> Result<void> {
    auto measured = Measure(context, font, text, size);
    if (measured.IsErr()) {
        return Result<void>::Err(std::move(measured).TakeError());
    }
    return Text(context, font,
                {.x = rect.x + (rect.width - measured.Unwrap().x) * 0.5F,
                 .y = rect.y + (rect.height - measured.Unwrap().y) * 0.5F},
                text, color, size);
}

[[nodiscard]] auto Hit(DrawContext& context, std::string_view id, const Rect& rect,
                       bool interactionEnabled) -> Result<Interaction> {
    if (!interactionEnabled) {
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

[[nodiscard]] auto Hit(DrawContext& context, std::string_view id, const Rect& rect)
    -> Result<Interaction> {
    return Hit(context, id, rect, context.desc.interactionEnabled);
}

[[nodiscard]] auto Contains(const Rect& rect, dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y &&
           point.y < rect.y + rect.height;
}

[[nodiscard]] auto DrawFlatSurface(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                                   float rounding = 1.5F) -> Result<void> {
    auto fill = Fill(context, rect, color, Scaled(context, rounding));
    if (fill.IsErr()) {
        return fill;
    }
    return Stroke(context, rect, dgui::WithAlpha(context.desc.style.border, 84),
                  Scaled(context, rounding), Scaled(context, 1.0F));
}

[[nodiscard]] auto DrawButtonBackground(DrawContext& context, const Rect& rect,
                                        const Interaction& interaction, bool active,
                                        bool drawRestingBorder = false) -> Result<void> {
    if (interaction.pressed) {
        auto inset =
            editor_widgets::DrawDuctInsetSurface(context.dguiContext, context.canvas,
                                                 {.rect = {.min = Min(rect), .max = Max(rect)},
                                                  .rounding = Scaled(context, 2.0F),
                                                  .scale = context.scale});
        if (inset.IsErr()) {
            return inset;
        }
        if (active) {
            return HorizontalLine(context, rect.x + Scaled(context, 3.0F),
                                  rect.x + rect.width - Scaled(context, 3.0F),
                                  rect.y + rect.height - Scaled(context, 2.0F),
                                  context.desc.style.accent, Scaled(context, 2.0F));
        }
    } else if (active) {
        auto fill = Fill(context, rect, context.desc.style.surfaceSelected, Scaled(context, 1.5F));
        if (fill.IsErr()) {
            return fill;
        }
        return HorizontalLine(context, rect.x + Scaled(context, 3.0F),
                              rect.x + rect.width - Scaled(context, 3.0F),
                              rect.y + rect.height - Scaled(context, 2.0F),
                              context.desc.style.accent, Scaled(context, 2.0F));
    } else if (interaction.hovered) {
        return Fill(context, rect, context.desc.style.raisedHover, Scaled(context, 1.5F));
    } else if (drawRestingBorder) {
        return DrawFlatSurface(context, rect, context.desc.style.raised);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTextButton(DrawContext& context, std::string_view id, const Rect& rect,
                                  std::string_view label, bool active = false,
                                  bool drawRestingBorder = false, bool interactive = true)
    -> Result<bool> {
    auto interaction = Hit(context, id, rect, interactive);
    if (interaction.IsErr()) {
        return Result<bool>::Err(std::move(interaction).TakeError());
    }
    auto background =
        DrawButtonBackground(context, rect, interaction.Unwrap(), active, drawRestingBorder);
    if (background.IsErr()) {
        return Result<bool>::Err(std::move(background).TakeError());
    }
    const auto color = !interactive ? context.desc.style.textMuted
                                    : (active ? context.desc.style.text : context.desc.style.textSecondary);
    auto text = TextCentered(context, context.desc.fonts.body, rect, label, color, kFontBody);
    if (text.IsErr()) {
        return Result<bool>::Err(std::move(text).TakeError());
    }
    return Result<bool>::Ok(interaction.Unwrap().clicked);
}

[[nodiscard]] auto DrawHeader(DrawContext& context) -> Result<void> {
    auto panel =
        Fill(context, context.deck, context.desc.style.panel, Scaled(context, kPanelRounding));
    if (panel.IsErr()) {
        return panel;
    }

    const Rect header{context.deck.x, context.deck.y, context.deck.width,
                      context.desc.headerHeight};
    auto headerFill =
        Fill(context, header, context.desc.style.header, Scaled(context, kPanelRounding));
    if (headerFill.IsErr()) {
        return headerFill;
    }
    auto shadow = editor_widgets::DrawDuctHeaderDropShadow(
        context.dguiContext, context.canvas,
        {.headerRect = ToDguiRect(header), .scale = context.scale});
    if (shadow.IsErr()) {
        return shadow;
    }

    auto interaction =
        Hit(context, "editor.scene.deck.collapse", header, context.desc.chromeInteractionEnabled);
    if (interaction.IsErr()) {
        return Result<void>::Err(std::move(interaction).TakeError());
    }
    if (interaction.Unwrap().clicked) {
        context.result.intents.emplace_back(EditorCollapseSceneContextDeckIntent{});
    }

    auto title =
        TextVerticalCenter(context, context.desc.fonts.panelTitle, header, context.desc.title,
                           context.desc.style.text, 10.0F, kFontPanelTitle);
    if (title.IsErr()) {
        return title;
    }
    auto shortcutSize =
        Measure(context, context.desc.fonts.annotation, context.desc.shortcut, kFontAnnotation);
    if (shortcutSize.IsErr()) {
        return Result<void>::Err(std::move(shortcutSize).TakeError());
    }
    auto shortcut =
        Text(context, context.desc.fonts.annotation,
             {.x = context.deck.x + context.deck.width - shortcutSize.Unwrap().x -
                   Scaled(context, 28.0F),
              .y = context.deck.y + (context.desc.headerHeight - shortcutSize.Unwrap().y) * 0.5F},
             context.desc.shortcut, context.desc.style.textMuted, kFontAnnotation);
    if (shortcut.IsErr()) {
        return shortcut;
    }

    const dgui::DguiColor collapseColor = interaction.Unwrap().hovered
                                              ? context.desc.style.textSecondary
                                              : context.desc.style.textMuted;
    const float collapseSize = Scaled(context, 11.0F);
    const dgui::DguiVec2 collapseMin{
        .x = context.deck.x + context.deck.width - Scaled(context, 18.0F),
        .y = context.deck.y + (context.desc.headerHeight - collapseSize) * 0.5F,
    };
    return context.canvas.AddIcon(
        ui_theme::EditorIconRole::EditorChevronLeft, collapseMin,
        {.x = collapseMin.x + collapseSize, .y = collapseMin.y + collapseSize}, collapseColor);
}

[[nodiscard]] auto DrawSectionHeader(DrawContext& context, const Rect& header,
                                     std::string_view label, bool expanded) -> Result<void> {
    const float chevronSize = Scaled(context, 11.0F);
    const dgui::DguiVec2 chevronMin{
        .x = header.x + Scaled(context, 6.0F),
        .y = header.y + (header.height - chevronSize) * 0.5F,
    };
    auto chevron = context.canvas.AddIcon(
        expanded ? ui_theme::EditorIconRole::EditorChevronDown
                 : ui_theme::EditorIconRole::EditorChevronRight,
        chevronMin, {.x = chevronMin.x + chevronSize, .y = chevronMin.y + chevronSize},
        context.desc.style.textMuted);
    if (chevron.IsErr()) {
        return chevron;
    }
    return TextVerticalCenter(context, context.desc.fonts.sectionTitle, header, label,
                              context.desc.style.textSecondary, 22.0F, kFontPanelTitle);
}

[[nodiscard]] auto BeginSection(DrawContext& context, EditorSceneContextDeckSection section,
                                std::string_view label) -> Result<bool> {
    context.y += Scaled(context, 3.0F);
    const std::size_t index = SectionIndex(section);
    const Rect header{context.deck.x, context.y, context.deck.width, Scaled(context, 22.0F)};
    auto interaction = Hit(context, kSectionIds[index], header,
                           context.desc.chromeInteractionEnabled);
    if (interaction.IsErr()) {
        return Result<bool>::Err(std::move(interaction).TakeError());
    }
    bool expanded = context.desc.model.sections[index];
    if (interaction.Unwrap().clicked) {
        expanded = !expanded;
        context.result.intents.emplace_back(EditorToggleSceneContextDeckSectionIntent{section});
    }
    auto drawn = DrawSectionHeader(context, header, label, expanded);
    if (drawn.IsErr()) {
        return Result<bool>::Err(std::move(drawn).TakeError());
    }
    context.y += Scaled(context, 22.0F);
    return Result<bool>::Ok(expanded);
}

[[nodiscard]] auto DrawRowLabel(DrawContext& context, std::string_view label) -> Result<void> {
    return TextVerticalCenter(context, context.desc.fonts.body,
                              {context.deck.x + Scaled(context, 10.0F), context.y,
                               Scaled(context, 76.0F), Scaled(context, kDeckRowHeight)},
                              label, context.desc.style.textMuted, 0.0F, kFontBody);
}

[[nodiscard]] auto DrawSwitch(DrawContext& context, const Rect& rect, bool enabled)
    -> Result<void> {
    const Rect box{rect.x + rect.width - Scaled(context, 14.0F),
                   rect.y + (rect.height - Scaled(context, 14.0F)) * 0.5F, Scaled(context, 14.0F),
                   Scaled(context, 14.0F)};
    auto fill = Fill(context, box, context.desc.style.inset, Scaled(context, 1.0F));
    if (fill.IsErr()) {
        return fill;
    }
    auto border = Stroke(context, box, dgui::WithAlpha(context.desc.style.border, 96),
                         Scaled(context, 1.0F), Scaled(context, 1.0F));
    if (border.IsErr()) {
        return border;
    }
    if (!enabled) {
        return Result<void>::Ok();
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

[[nodiscard]] auto DrawToggleRow(DrawContext& context, EditorSceneContextDeckOption option,
                                 std::string_view label, bool enabled,
                                 EditorSurfaceAvailability availability = {}) -> Result<void> {
    auto rowLabel = DrawRowLabel(context, label);
    if (rowLabel.IsErr()) {
        return rowLabel;
    }
    const Rect toggle{context.deck.x + context.deck.width - Scaled(context, 39.0F),
                      context.y + Scaled(context, 5.0F), Scaled(context, 30.0F),
                      Scaled(context, 16.0F)};
    const bool interactive =
        context.desc.interactionEnabled && EditorSurfaceIsReady(availability);
    auto interaction = Hit(context, kOptionIds[OptionIndex(option)], toggle, interactive);
    if (interaction.IsErr()) {
        return Result<void>::Err(std::move(interaction).TakeError());
    }
    if (interaction.Unwrap().clicked) {
        context.result.intents.emplace_back(
            EditorSetSceneContextDeckOptionIntent{option, !enabled});
    }
    auto drawn = DrawSwitch(context, toggle, enabled);
    if (drawn.IsErr()) {
        return drawn;
    }
    context.y += Scaled(context, kDeckRowHeight);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawField(DrawContext& context, const Rect& rect, std::string_view value)
    -> Result<void> {
    auto surface =
        editor_widgets::DrawDuctInsetSurface(context.dguiContext, context.canvas,
                                             {.rect = {.min = Min(rect), .max = Max(rect)},
                                              .rounding = Scaled(context, 2.0F),
                                              .scale = context.scale});
    if (surface.IsErr()) {
        return surface;
    }
    return TextVerticalCenter(context, context.desc.fonts.body, rect, value,
                              context.desc.style.text, 7.0F, kFontBody);
}

[[nodiscard]] auto DrawCycleRow(DrawContext& context, EditorSceneContextDeckChoice choice,
                                std::string_view label,
                                std::span<const editor_widgets::DuctSelectOptionDesc> options,
                                std::size_t selected,
                                EditorSurfaceAvailability availability = {}) -> Result<void> {
    auto rowLabel = DrawRowLabel(context, label);
    if (rowLabel.IsErr()) {
        return rowLabel;
    }
    const Rect field{context.deck.x + Scaled(context, kDeckControlX),
                     context.y + Scaled(context, 2.0F), context.deck.width - Scaled(context, 98.0F),
                     Scaled(context, kDeckControlHeight)};
    const bool interactive =
        context.desc.interactionEnabled && EditorSurfaceIsReady(availability);
    auto selection = editor_widgets::DuctSelect(
        context.dguiContext, context.canvas,
        {.id = {.value = kChoiceIds[ChoiceIndex(choice)]},
         .rect = ToDguiRect(field),
         .options = options,
         .selectedOption = options[std::min(selected, options.size() - 1)].id,
         .fontRole = ui_theme::UiFontRole::Body,
         .disabled = !interactive});
    if (selection.IsErr()) {
        return Result<void>::Err(std::move(selection).TakeError());
    }
    if (interactive && selection.Unwrap().committedOption.has_value()) {
        context.result.intents.emplace_back(EditorSelectSceneContextDeckChoiceIntent{
            .choice = choice,
            .stableOptionId = std::string(selection.Unwrap().committedOption->value),
        });
    }
    context.y += Scaled(context, kDeckRowHeight);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawAxisFields(DrawContext& context, std::array<std::string_view, 3> values)
    -> Result<void> {
    constexpr std::array<std::string_view, 3> kAxes{"X", "Y", "Z"};
    const float gap = Scaled(context, 5.0F);
    const float available = context.deck.width - Scaled(context, kDeckInset * 2.0F);
    const float fieldWidth = (available - gap * 2.0F) / 3.0F;
    float x = context.deck.x + Scaled(context, kDeckInset);
    for (std::size_t index = 0; index < kAxes.size(); ++index) {
        const Rect field{x, context.y + Scaled(context, 2.0F), fieldWidth,
                         Scaled(context, kDeckControlHeight)};
        auto surface =
            editor_widgets::DrawDuctInsetSurface(context.dguiContext, context.canvas,
                                                 {.rect = {.min = Min(field), .max = Max(field)},
                                                  .rounding = Scaled(context, 2.0F),
                                                  .scale = context.scale});
        if (surface.IsErr()) {
            return surface;
        }
        auto axis = TextVerticalCenter(context, context.desc.fonts.annotation, field, kAxes[index],
                                       context.desc.style.axisText[index], 6.0F, kFontAnnotation);
        if (axis.IsErr()) {
            return axis;
        }
        auto value = TextVerticalCenter(context, context.desc.fonts.body, field, values[index],
                                        context.desc.style.text, 17.0F, kFontBody);
        if (value.IsErr()) {
            return value;
        }
        x += fieldWidth + gap;
    }
    context.y += Scaled(context, 27.0F);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawHelp(DrawContext& context, std::initializer_list<std::string_view> lines)
    -> Result<void> {
    float lineY = context.y + Scaled(context, 6.0F);
    for (const std::string_view line : lines) {
        auto text = Text(context, context.desc.fonts.annotation,
                         {.x = context.deck.x + Scaled(context, 12.0F), .y = lineY}, line,
                         context.desc.style.textMuted, kFontAnnotation);
        if (text.IsErr()) {
            return text;
        }
        lineY += Scaled(context, 15.0F);
    }
    context.y += Scaled(context, 7.0F + static_cast<float>(lines.size()) * 15.0F);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawSegmentButton(DrawContext& context, std::string_view id, const Rect& rect,
                                     std::string_view label, bool active) -> Result<bool> {
    auto interaction = Hit(context, id, rect);
    if (interaction.IsErr()) {
        return Result<bool>::Err(std::move(interaction).TakeError());
    }
    if (active && !interaction.Unwrap().pressed) {
        auto fill = Fill(context, rect, context.desc.style.accent, Scaled(context, 1.0F));
        if (fill.IsErr()) {
            return Result<bool>::Err(std::move(fill).TakeError());
        }
    } else if (active && interaction.Unwrap().pressed) {
        auto fill = Fill(context, rect, context.desc.style.accentBorder, Scaled(context, 1.0F));
        if (fill.IsErr()) {
            return Result<bool>::Err(std::move(fill).TakeError());
        }
    } else if (interaction.Unwrap().hovered) {
        auto fill = Fill(context, rect, context.desc.style.controlHover, Scaled(context, 1.0F));
        if (fill.IsErr()) {
            return Result<bool>::Err(std::move(fill).TakeError());
        }
    }
    auto text = TextCentered(
        context, context.desc.fonts.body, rect, label,
        active ? context.desc.style.textOnAccent : context.desc.style.textSecondary, kFontBody);
    if (text.IsErr()) {
        return Result<bool>::Err(std::move(text).TakeError());
    }
    return Result<bool>::Ok(interaction.Unwrap().clicked);
}

[[nodiscard]] auto DrawSelectDeck(DrawContext& context, const EditorSceneSelectDeckModel& model)
    -> Result<void> {
    auto toolOptions =
        BeginSection(context, EditorSceneContextDeckSection::ToolOptions, "TOOL OPTIONS");
    if (toolOptions.IsErr()) {
        return Result<void>::Err(std::move(toolOptions).TakeError());
    }
    if (toolOptions.Unwrap()) {
        constexpr std::array<editor_widgets::DuctSelectOptionDesc, 3> kScopes{{
            {.id = {.value = "object"}, .label = "Object"},
            {.id = {.value = "prefab-root"}, .label = "Prefab Root"},
            {.id = {.value = "parent"}, .label = "Parent"},
        }};
        auto scope = DrawCycleRow(context, EditorSceneContextDeckChoice::SelectionScope,
                                  "Selection Scope", kScopes, model.selectionScope);
        if (scope.IsErr()) {
            return scope;
        }

        auto marqueeLabel = DrawRowLabel(context, "Marquee Mode");
        if (marqueeLabel.IsErr()) {
            return marqueeLabel;
        }
        const Rect marqueeGroup{
            context.deck.x + Scaled(context, 88.0F), context.y + Scaled(context, 2.0F),
            context.deck.width - Scaled(context, 98.0F), Scaled(context, 22.0F)};
        auto marqueeSurface = editor_widgets::DrawDuctInsetSurface(
            context.dguiContext, context.canvas,
            {.rect = {.min = Min(marqueeGroup), .max = Max(marqueeGroup)},
             .rounding = Scaled(context, 2.0F),
             .scale = context.scale});
        if (marqueeSurface.IsErr()) {
            return marqueeSurface;
        }
        auto intersect = DrawSegmentButton(
            context, "editor.scene.deck.marquee.intersect",
            {marqueeGroup.x, marqueeGroup.y, Scaled(context, 66.0F), marqueeGroup.height},
            "Intersect", !model.marqueeContain);
        if (intersect.IsErr()) {
            return Result<void>::Err(std::move(intersect).TakeError());
        }
        if (intersect.Unwrap()) {
            context.result.intents.emplace_back(EditorSetSceneContextDeckOptionIntent{
                EditorSceneContextDeckOption::MarqueeContain, false});
        }
        auto contain =
            DrawSegmentButton(context, "editor.scene.deck.marquee.contain",
                              {marqueeGroup.x + Scaled(context, 67.0F), marqueeGroup.y,
                               marqueeGroup.width - Scaled(context, 67.0F), marqueeGroup.height},
                              "Contain", model.marqueeContain);
        if (contain.IsErr()) {
            return Result<void>::Err(std::move(contain).TakeError());
        }
        if (contain.Unwrap()) {
            context.result.intents.emplace_back(EditorSetSceneContextDeckOptionIntent{
                EditorSceneContextDeckOption::MarqueeContain, true});
        }
        context.y += Scaled(context, kDeckRowHeight);

        auto through = DrawToggleRow(context, EditorSceneContextDeckOption::SelectThrough,
                                     "Select Through", model.selectThrough);
        if (through.IsErr()) {
            return through;
        }
        auto locked = DrawToggleRow(context, EditorSceneContextDeckOption::IgnoreLocked,
                                    "Ignore Locked", model.ignoreLocked);
        if (locked.IsErr()) {
            return locked;
        }

        constexpr std::array<std::string_view, 6> kFilters{"Geometry", "Prefab", "Light",
                                                           "Camera",   "Volume", "Empty"};
        for (std::size_t index = 0; index < kFilters.size(); ++index) {
            auto label = DrawRowLabel(context, kFilters[index]);
            if (label.IsErr()) {
                return label;
            }
            const Rect toggle{context.deck.x + context.deck.width - Scaled(context, 39.0F),
                              context.y + Scaled(context, 5.0F), Scaled(context, 30.0F),
                              Scaled(context, 16.0F)};
            auto interaction = Hit(context, kSelectionFilterIds[index], toggle);
            if (interaction.IsErr()) {
                return Result<void>::Err(std::move(interaction).TakeError());
            }
            if (interaction.Unwrap().clicked) {
                context.result.intents.emplace_back(EditorSetSceneSelectionFilterIntent{
                    static_cast<EditorSceneSelectionFilter>(index),
                    !model.selectionFilters[index]});
            }
            auto drawn = DrawSwitch(context, toggle, model.selectionFilters[index]);
            if (drawn.IsErr()) {
                return drawn;
            }
            context.y += Scaled(context, kDeckRowHeight);
        }
    }

    auto help = BeginSection(context, EditorSceneContextDeckSection::Help, "HELP");
    if (help.IsErr()) {
        return Result<void>::Err(std::move(help).TakeError());
    }
    if (help.Unwrap()) {
        return DrawHelp(context, {"LMB select", "Shift add · Alt remove",
                                  "Drag empty space for marquee selection"});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawStaticFieldRow(DrawContext& context, std::string_view label,
                                      std::string_view value) -> Result<void> {
    auto rowLabel = DrawRowLabel(context, label);
    if (rowLabel.IsErr()) {
        return rowLabel;
    }
    auto field = DrawField(
        context,
        {context.deck.x + Scaled(context, kDeckControlX), context.y + Scaled(context, 2.0F),
         context.deck.width - Scaled(context, 98.0F), Scaled(context, kDeckControlHeight)},
        value);
    if (field.IsErr()) {
        return field;
    }
    context.y += Scaled(context, kDeckRowHeight);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTransformDeck(DrawContext& context,
                                     const EditorSceneTransformDeckModel& model) -> Result<void> {
    constexpr std::array<editor_widgets::DuctSelectOptionDesc, 4> kConstraints{{
        {.id = {.value = "x"}, .label = "X"},
        {.id = {.value = "y"}, .label = "Y"},
        {.id = {.value = "z"}, .label = "Z"},
        {.id = {.value = "free"}, .label = "Free"},
    }};
    constexpr std::array<editor_widgets::DuctSelectOptionDesc, 2> kInputModes{{
        {.id = {.value = "delta"}, .label = "Delta"},
        {.id = {.value = "absolute"}, .label = "Absolute"},
    }};
    constexpr std::array<editor_widgets::DuctSelectOptionDesc, 2> kScaleInputs{{
        {.id = {.value = "factor"}, .label = "Factor"},
        {.id = {.value = "percent"}, .label = "Percent"},
    }};

    auto toolOptions =
        BeginSection(context, EditorSceneContextDeckSection::ToolOptions, "TOOL OPTIONS");
    if (toolOptions.IsErr()) {
        return Result<void>::Err(std::move(toolOptions).TakeError());
    }
    if (toolOptions.Unwrap()) {
        if (model.tool == EditorSceneTool::Move || model.tool == EditorSceneTool::Transform ||
            (model.tool == EditorSceneTool::Scale && !model.uniformScale)) {
            auto constraint = DrawCycleRow(context, EditorSceneContextDeckChoice::Constraint,
                                           "Constraint", kConstraints, model.constraint);
            if (constraint.IsErr()) {
                return constraint;
            }
        } else if (model.tool == EditorSceneTool::Scale) {
            auto label = DrawRowLabel(context, "Constraint");
            if (label.IsErr()) {
                return label;
            }
            const Rect field{
                context.deck.x + Scaled(context, kDeckControlX), context.y + Scaled(context, 2.0F),
                context.deck.width - Scaled(context, 98.0F), Scaled(context, kDeckControlHeight)};
            auto fill = Fill(context, field, context.desc.style.control, Scaled(context, 1.0F));
            if (fill.IsErr()) {
                return fill;
            }
            auto border = HorizontalLine(context, field.x, field.x + field.width,
                                         field.y + field.height - Scaled(context, 1.0F),
                                         context.desc.style.border, Scaled(context, 1.0F));
            if (border.IsErr()) {
                return border;
            }
            auto text = TextVerticalCenter(context, context.desc.fonts.body, field, "Free",
                                           dgui::WithAlpha(context.desc.style.textMuted, 90), 7.0F,
                                           kFontBody);
            if (text.IsErr()) {
                return text;
            }
            context.y += Scaled(context, kDeckRowHeight);
        }

        if (model.tool == EditorSceneTool::Move || model.tool == EditorSceneTool::Transform) {
            auto align = DrawToggleRow(context, EditorSceneContextDeckOption::SurfaceAlign,
                                       "Surface Align", model.surfaceAlign);
            if (align.IsErr()) {
                return align;
            }
            auto duplicate = DrawToggleRow(context, EditorSceneContextDeckOption::DuplicateOnDrag,
                                           "Alt Drag Duplicate", model.duplicateOnDrag);
            if (duplicate.IsErr()) {
                return duplicate;
            }
        } else if (model.tool == EditorSceneTool::Scale) {
            auto uniform = DrawToggleRow(context, EditorSceneContextDeckOption::UniformScale,
                                         "Uniform Scale", model.uniformScale);
            if (uniform.IsErr()) {
                return uniform;
            }
        } else if (model.tool == EditorSceneTool::Pivot) {
            auto preserve = DrawToggleRow(context, EditorSceneContextDeckOption::PreserveTransform,
                                          "Preserve Transform", model.preserveTransform);
            if (preserve.IsErr()) {
                return preserve;
            }
            constexpr std::array<std::string_view, 4> kLabels{
                "Center to Bounds", "Center to Selection", "Align to Object", "Reset Pivot"};
            for (std::size_t index = 0; index < kLabels.size(); ++index) {
                const Rect button{context.deck.x + Scaled(context, 9.0F),
                                  context.y + Scaled(context, static_cast<float>(index) * 25.0F),
                                  context.deck.width - Scaled(context, 18.0F),
                                  Scaled(context, 22.0F)};
                auto clicked =
                    DrawTextButton(context, kPivotActionIds[index], button, kLabels[index]);
                if (clicked.IsErr()) {
                    return Result<void>::Err(std::move(clicked).TakeError());
                }
                if (clicked.Unwrap()) {
                    context.result.intents.emplace_back(EditorExecuteScenePivotActionIntent{
                        static_cast<EditorScenePivotAction>(index)});
                }
            }
            context.y += Scaled(context, 104.0F);
        }
    }

    auto precise =
        BeginSection(context, EditorSceneContextDeckSection::PreciseInput, "PRECISE INPUT");
    if (precise.IsErr()) {
        return Result<void>::Err(std::move(precise).TakeError());
    }
    if (precise.Unwrap()) {
        if (model.tool != EditorSceneTool::Pivot) {
            auto mode = DrawCycleRow(
                context, EditorSceneContextDeckChoice::InputMode, "Input Mode",
                model.tool == EditorSceneTool::Scale
                    ? std::span<const editor_widgets::DuctSelectOptionDesc>(kScaleInputs)
                    : std::span<const editor_widgets::DuctSelectOptionDesc>(kInputModes),
                model.inputMode);
            if (mode.IsErr()) {
                return mode;
            }
        }
        const bool percent = model.tool == EditorSceneTool::Scale && model.inputMode == 1;
        const std::string_view base =
            model.tool == EditorSceneTool::Scale ? (percent ? "100%" : "1.00") : "0.00";
        auto axes = DrawAxisFields(context, {base, base, base});
        if (axes.IsErr()) {
            return axes;
        }
        if (model.tool == EditorSceneTool::Scale) {
            auto link = DrawToggleRow(context, EditorSceneContextDeckOption::LinkAxes, "Link Axes",
                                      model.linkAxes);
            if (link.IsErr()) {
                return link;
            }
        }
        context.y += Scaled(context, 4.0F);
    }

    auto snapping = BeginSection(context, EditorSceneContextDeckSection::Snapping, "SNAPPING");
    if (snapping.IsErr()) {
        return Result<void>::Err(std::move(snapping).TakeError());
    }
    if (snapping.Unwrap()) {
        if (model.tool == EditorSceneTool::Rotate) {
            auto snap = DrawToggleRow(context, EditorSceneContextDeckOption::AngleSnap,
                                      "Angle Snap", model.angleSnap);
            if (snap.IsErr()) {
                return snap;
            }
            constexpr std::array<editor_widgets::DuctSelectOptionDesc, 7> kSteps{{
                {.id = {.value = "1-degree"}, .label = "1°"},
                {.id = {.value = "5-degrees"}, .label = "5°"},
                {.id = {.value = "10-degrees"}, .label = "10°"},
                {.id = {.value = "15-degrees"}, .label = "15°"},
                {.id = {.value = "30-degrees"}, .label = "30°"},
                {.id = {.value = "45-degrees"}, .label = "45°"},
                {.id = {.value = "90-degrees"}, .label = "90°"},
            }};
            auto step = DrawCycleRow(context, EditorSceneContextDeckChoice::AngleStep, "Increment",
                                     kSteps, model.angleStep);
            if (step.IsErr()) {
                return step;
            }
        } else if (model.tool == EditorSceneTool::Scale) {
            auto snap = DrawToggleRow(context, EditorSceneContextDeckOption::ScaleSnap,
                                      "Scale Snap", model.scaleSnap);
            if (snap.IsErr()) {
                return snap;
            }
            auto increment = DrawStaticFieldRow(context, "Increment", "10%");
            if (increment.IsErr()) {
                return increment;
            }
        } else {
            auto grid = DrawToggleRow(context, EditorSceneContextDeckOption::GridSnap, "Grid",
                                      model.gridSnap);
            if (grid.IsErr()) {
                return grid;
            }
            if (model.tool == EditorSceneTool::Pivot || model.tool == EditorSceneTool::Transform) {
                auto angle = DrawToggleRow(context, EditorSceneContextDeckOption::AngleSnap,
                                           "Angle", model.angleSnap);
                if (angle.IsErr()) {
                    return angle;
                }
            }
            auto vertex = DrawToggleRow(context, EditorSceneContextDeckOption::VertexSnap, "Vertex",
                                        model.vertexSnap);
            if (vertex.IsErr()) {
                return vertex;
            }
            auto surface = DrawToggleRow(context, EditorSceneContextDeckOption::SurfaceSnap,
                                         "Surface", model.surfaceSnap);
            if (surface.IsErr()) {
                return surface;
            }
            if (model.tool == EditorSceneTool::Move || model.tool == EditorSceneTool::Transform) {
                auto preserve = DrawToggleRow(context, EditorSceneContextDeckOption::PreserveOffset,
                                              "Preserve Offset", model.preserveOffset);
                if (preserve.IsErr()) {
                    return preserve;
                }
            }
        }
    }

    auto help = BeginSection(context, EditorSceneContextDeckSection::Help, "HELP");
    if (help.IsErr()) {
        return Result<void>::Err(std::move(help).TakeError());
    }
    if (!help.Unwrap()) {
        return Result<void>::Ok();
    }
    switch (model.tool) {
    case EditorSceneTool::Move:
        return DrawHelp(context, {"LMB drag gizmo", "Shift precision", "Alt drag duplicate"});
    case EditorSceneTool::Rotate:
        return DrawHelp(context, {"LMB drag ring", "Shift precision", "Ctrl snap temporarily"});
    case EditorSceneTool::Scale:
        return DrawHelp(context, {"Drag center for uniform scale",
                                  "Drag axis for non-uniform scale", "Shift precision"});
    case EditorSceneTool::Transform:
        return DrawHelp(context, {"Drag arrow to move, ring to rotate", "Drag box handle to scale",
                                  "Shift precision"});
    case EditorSceneTool::Pivot:
        return DrawHelp(context, {"Drag pivot gizmo", "Hold V for vertex snap",
                                  "Reset restores original pivot"});
    case EditorSceneTool::Select:
    case EditorSceneTool::Create:
        break;
    }
    return Result<void>::Err(ErrorCode::InvalidState,
                             "Scene transform deck received a non-transform tool",
                             ErrorSubsystem::Editor);
}

[[nodiscard]] auto DrawCreateDeck(DrawContext& context, const EditorSceneCreateDeckModel& model)
    -> Result<void> {
    auto toolOptions =
        BeginSection(context, EditorSceneContextDeckSection::ToolOptions, "TOOL OPTIONS");
    if (toolOptions.IsErr()) {
        return Result<void>::Err(std::move(toolOptions).TakeError());
    }
    if (toolOptions.Unwrap()) {
        constexpr std::array<std::string_view, 5> kCategories{"Primitive", "Scene", "Light",
                                                              "Utility", "Asset"};
        for (std::size_t index = 0; index < kCategories.size(); ++index) {
            const Rect button{
                context.deck.x + Scaled(context, 9.0F + static_cast<float>(index % 3) * 68.0F),
                context.y + Scaled(context, 2.0F + static_cast<float>(index / 3) * 25.0F),
                Scaled(context, 65.0F), Scaled(context, 22.0F)};
            const auto category = static_cast<EditorSceneCreateCategory>(index);
            const bool interactive =
                context.desc.interactionEnabled &&
                EditorSurfaceIsReady(model.capabilities.categories[index]);
            auto clicked = DrawTextButton(context, kCreateCategoryIds[index], button,
                                          kCategories[index], model.category == category, false,
                                          interactive);
            if (clicked.IsErr()) {
                return Result<void>::Err(std::move(clicked).TakeError());
            }
            if (clicked.Unwrap()) {
                context.result.intents.emplace_back(
                    EditorSelectSceneCreateCategoryIntent{category});
            }
        }
        context.y += Scaled(context, 55.0F);

        constexpr std::array<std::array<std::string_view, 4>, 5> kTypes{{
            {"Box", "Plane", "Sphere", "Cylinder"},
            {"Empty", "Camera", "", ""},
            {"Directional", "Point", "Spot", "Area"},
            {"Volume", "Spline", "", ""},
            {"Mesh", "Prefab", "", ""},
        }};
        constexpr std::array<std::array<ui_theme::EditorIconRole, 4>, 5> kTypeIcons{{
            {ui_theme::EditorIconRole::EditorCreateBox, ui_theme::EditorIconRole::EditorCreatePlane,
             ui_theme::EditorIconRole::EditorCreateSphere,
             ui_theme::EditorIconRole::EditorCreateCylinder},
            {ui_theme::EditorIconRole::EditorEntity, ui_theme::EditorIconRole::EditorCamera,
             ui_theme::EditorIconRole::EditorObject, ui_theme::EditorIconRole::EditorObject},
            {ui_theme::EditorIconRole::EditorLight, ui_theme::EditorIconRole::EditorLight,
             ui_theme::EditorIconRole::EditorLight, ui_theme::EditorIconRole::EditorLight},
            {ui_theme::EditorIconRole::EditorVolume, ui_theme::EditorIconRole::EditorSpline,
             ui_theme::EditorIconRole::EditorObject, ui_theme::EditorIconRole::EditorObject},
            {ui_theme::EditorIconRole::EditorMesh, ui_theme::EditorIconRole::EditorPrefab,
             ui_theme::EditorIconRole::EditorObject, ui_theme::EditorIconRole::EditorObject},
        }};
        const std::size_t category = CategoryIndex(model.category);
        for (std::size_t index = 0; index < kTypes[category].size(); ++index) {
            const std::string_view label = kTypes[category][index];
            if (label.empty()) {
                continue;
            }
            const Rect button{context.deck.x +
                                  Scaled(context, 9.0F + static_cast<float>(index % 2) * 104.0F),
                              context.y + Scaled(context, static_cast<float>(index / 2) * 37.0F),
                              Scaled(context, 100.0F), Scaled(context, 34.0F)};
            auto interaction =
                Hit(context, kCreateTypeIds[index], button,
                    context.desc.interactionEnabled &&
                        EditorSurfaceIsReady(model.capabilities.types[index]));
            if (interaction.IsErr()) {
                return Result<void>::Err(std::move(interaction).TakeError());
            }
            if (interaction.Unwrap().clicked) {
                context.result.intents.emplace_back(EditorSelectSceneCreateTypeIntent{index});
            }
            const bool selected = model.type == index;
            const bool available = EditorSurfaceIsReady(model.capabilities.types[index]);
            auto background =
                DrawButtonBackground(context, button, interaction.Unwrap(), selected, true);
            if (background.IsErr()) {
                return background;
            }
            const auto iconRole = kTypeIcons[category][index];
            const auto tint =
                iconRole == ui_theme::EditorIconRole::EditorEntity
                    ? dgui::DguiColor{0xFFFFFFFFU}
                    : (!available ? context.desc.style.textMuted
                                  : (selected ? context.desc.style.text
                                              : context.desc.style.textSecondary));
            auto icon = context.canvas.AddIcon(
                iconRole,
                {.x = button.x + Scaled(context, 7.0F), .y = button.y + Scaled(context, 7.0F)},
                {.x = button.x + Scaled(context, 27.0F), .y = button.y + Scaled(context, 27.0F)},
                tint);
            if (icon.IsErr()) {
                return icon;
            }
            auto text = TextVerticalCenter(context, context.desc.fonts.body, button, label,
                                           !available ? context.desc.style.textMuted
                                                      : (selected ? context.desc.style.text
                                                                 : context.desc.style.textSecondary),
                                           33.0F, kFontBody);
            if (text.IsErr()) {
                return text;
            }
        }
        context.y += Scaled(context, 78.0F);

        constexpr std::array<editor_widgets::DuctSelectOptionDesc, 2> kPlacement{{
            {.id = {.value = "click"}, .label = "Click"},
            {.id = {.value = "drag"}, .label = "Drag"},
        }};
        auto placement = DrawCycleRow(context, EditorSceneContextDeckChoice::CreatePlacement,
                                      "Placement", kPlacement, model.placement,
                                      model.capabilities.placement);
        if (placement.IsErr()) {
            return placement;
        }
        constexpr std::array<editor_widgets::DuctSelectOptionDesc, 3> kOrigins{{
            {.id = {.value = "center"}, .label = "Center"},
            {.id = {.value = "base"}, .label = "Base"},
            {.id = {.value = "corner"}, .label = "Corner"},
        }};
        auto origin = DrawCycleRow(context, EditorSceneContextDeckChoice::CreateOrigin, "Origin",
                                   kOrigins, model.origin, model.capabilities.origin);
        if (origin.IsErr()) {
            return origin;
        }
        constexpr std::array<editor_widgets::DuctSelectOptionDesc, 3> kParents{{
            {.id = {.value = "scene-root"}, .label = "Scene Root"},
            {.id = {.value = "selected-object"}, .label = "Selected Object"},
            {.id = {.value = "selected-folder"}, .label = "Selected Folder"},
        }};
        auto parent = DrawCycleRow(context, EditorSceneContextDeckChoice::CreateParent, "Parent",
                                   kParents, model.parent, model.capabilities.parent);
        if (parent.IsErr()) {
            return parent;
        }
        auto align = DrawToggleRow(context, EditorSceneContextDeckOption::SurfaceAlign,
                                   "Align to Surface", model.surfaceAlign,
                                   model.capabilities.surfaceAlign);
        if (align.IsErr()) {
            return align;
        }
        auto select = DrawToggleRow(context, EditorSceneContextDeckOption::AutoSelectCreated,
                                    "Auto Select Created", model.autoSelectCreated,
                                    model.capabilities.autoSelectCreated);
        if (select.IsErr()) {
            return select;
        }
    }

    auto precise =
        BeginSection(context, EditorSceneContextDeckSection::PreciseInput, "PRECISE INPUT");
    if (precise.IsErr()) {
        return Result<void>::Err(std::move(precise).TakeError());
    }
    if (precise.Unwrap()) {
        const std::size_t category = CategoryIndex(model.category);
        if (category == 0 && model.type == 0) {
            auto axes = DrawAxisFields(context, {"100", "100", "100"});
            if (axes.IsErr()) {
                return axes;
            }
            auto material = DrawStaticFieldRow(context, "Material", "Default Material  ...");
            if (material.IsErr()) {
                return material;
            }
        } else if (category == 0 && model.type == 1) {
            auto width = DrawStaticFieldRow(context, "Width", "100");
            if (width.IsErr()) {
                return width;
            }
            auto length = DrawStaticFieldRow(context, "Length", "100");
            if (length.IsErr()) {
                return length;
            }
        } else if (category == 0 && model.type == 2) {
            auto radius = DrawStaticFieldRow(context, "Radius", "50");
            if (radius.IsErr()) {
                return radius;
            }
        } else if (category == 0 && model.type == 3) {
            constexpr std::array<std::pair<std::string_view, std::string_view>, 3> kCylinder{
                {{"Radius", "50"}, {"Height", "100"}, {"Sides", "16"}}};
            for (const auto& [label, value] : kCylinder) {
                auto field = DrawStaticFieldRow(context, label, value);
                if (field.IsErr()) {
                    return field;
                }
            }
        } else if (category == 1 || category == 2) {
            const std::string_view name =
                category == 1 ? (model.type == 0 ? "Empty" : "Camera") : "New Light";
            auto field = DrawStaticFieldRow(context, "Name", name);
            if (field.IsErr()) {
                return field;
            }
        } else if (category == 3 && model.type == 0) {
            constexpr std::array<editor_widgets::DuctSelectOptionDesc, 3> kShapes{{
                {.id = {.value = "box"}, .label = "Box"},
                {.id = {.value = "sphere"}, .label = "Sphere"},
                {.id = {.value = "capsule"}, .label = "Capsule"},
            }};
            auto shape = DrawCycleRow(context, EditorSceneContextDeckChoice::VolumeShape, "Shape",
                                      kShapes, model.volumeShape);
            if (shape.IsErr()) {
                return shape;
            }
            auto axes = DrawAxisFields(context, {"100", "100", "100"});
            if (axes.IsErr()) {
                return axes;
            }
        } else if (category == 3) {
            auto spline = DrawStaticFieldRow(context, "Spline Mode", "Open");
            if (spline.IsErr()) {
                return spline;
            }
            auto tangent = DrawStaticFieldRow(context, "Tangent Mode", "Auto");
            if (tangent.IsErr()) {
                return tangent;
            }
        } else {
            auto asset =
                DrawStaticFieldRow(context, model.type == 0 ? "Mesh Asset" : "Prefab Asset",
                                   model.type == 0 ? "Select Mesh  ..." : "Select Prefab  ...");
            if (asset.IsErr()) {
                return asset;
            }
            auto hint = Text(context, context.desc.fonts.annotation,
                             {.x = context.deck.x + Scaled(context, 9.0F),
                              .y = context.y + Scaled(context, 4.0F)},
                             "Click, drag from Assets, clear, or locate",
                             context.desc.style.textMuted, kFontAnnotation);
            if (hint.IsErr()) {
                return hint;
            }
            context.y += Scaled(context, 25.0F);
        }
    }

    auto snapping = BeginSection(context, EditorSceneContextDeckSection::Snapping, "SNAPPING");
    if (snapping.IsErr()) {
        return Result<void>::Err(std::move(snapping).TakeError());
    }
    if (snapping.Unwrap()) {
        auto grid =
            DrawToggleRow(context, EditorSceneContextDeckOption::GridSnap, "Grid", model.gridSnap,
                          model.capabilities.gridSnap);
        if (grid.IsErr()) {
            return grid;
        }
        auto vertex = DrawToggleRow(context, EditorSceneContextDeckOption::VertexSnap, "Vertex",
                                    model.vertexSnap, model.capabilities.vertexSnap);
        if (vertex.IsErr()) {
            return vertex;
        }
        auto surface = DrawToggleRow(context, EditorSceneContextDeckOption::SurfaceSnap, "Surface",
                                     model.surfaceSnap, model.capabilities.surfaceSnap);
        if (surface.IsErr()) {
            return surface;
        }
    }

    auto help = BeginSection(context, EditorSceneContextDeckSection::Help, "HELP");
    if (help.IsErr()) {
        return Result<void>::Err(std::move(help).TakeError());
    }
    return help.Unwrap() ? DrawHelp(context, {"Choose an object type", "LMB place", "Esc cancel"})
                         : Result<void>::Ok();
}

[[nodiscard]] auto ValidFont(const ui_theme::UiFontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto ValidateDesc(const EditorSceneContextDeckDesc& desc) -> Result<void> {
    if (!dgui::IsFiniteRect(desc.rect) || desc.rect.Width() < 0.0F || desc.rect.Height() < 0.0F ||
        !std::isfinite(desc.headerHeight) || desc.headerHeight <= 0.0F ||
        !std::isfinite(desc.uiScale.Value()) || desc.uiScale.Value() <= 0.0F ||
        desc.title.empty() || !ValidFont(desc.fonts.panelTitle) ||
        !ValidFont(desc.fonts.sectionTitle) || !ValidFont(desc.fonts.body) ||
        !ValidFont(desc.fonts.annotation)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Scene context deck requires valid geometry, scale, title, and font bindings",
            ErrorSubsystem::Editor);
    }
    return ValidateEditorSceneContextDeckModel(desc.model);
}

} // namespace

auto MakeDefaultEditorSceneContextDeckModels(EditorSceneCreateCapabilities createCapabilities)
    -> std::array<EditorSceneContextDeckModel, kEditorSceneToolCount> {
    return {
        EditorSceneContextDeckModel{.content = EditorSceneSelectDeckModel{}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Move}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Rotate}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Scale}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Transform}},
        EditorSceneContextDeckModel{
            .content = EditorSceneTransformDeckModel{.tool = EditorSceneTool::Pivot}},
        EditorSceneContextDeckModel{.content = EditorSceneCreateDeckModel{
                                        .capabilities = std::move(createCapabilities)}},
    };
}

auto EditorSceneContextDeckTool(const EditorSceneContextDeckModel& model)
    -> Result<EditorSceneTool> {    if (std::holds_alternative<EditorSceneSelectDeckModel>(model.content)) {
        return Result<EditorSceneTool>::Ok(EditorSceneTool::Select);
    }
    if (const auto* transform = std::get_if<EditorSceneTransformDeckModel>(&model.content)) {
        if (transform->tool >= EditorSceneTool::Move && transform->tool <= EditorSceneTool::Pivot) {
            return Result<EditorSceneTool>::Ok(transform->tool);
        }
        return Result<EditorSceneTool>::Err(
            ErrorCode::InvalidData,
            "Scene transform deck content requires Move, Rotate, Scale, Transform, or Pivot",
            ErrorSubsystem::Editor);
    }
    if (std::holds_alternative<EditorSceneCreateDeckModel>(model.content)) {
        return Result<EditorSceneTool>::Ok(EditorSceneTool::Create);
    }
    return Result<EditorSceneTool>::Err(
        ErrorCode::InvalidData, "Scene context deck content is invalid", ErrorSubsystem::Editor);
}

auto ValidateEditorSceneContextDeckModel(const EditorSceneContextDeckModel& model) -> Result<void> {
    if (!std::isfinite(model.scrollOffset) || model.scrollOffset < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene context deck scroll offset must be finite and non-negative",
                                 ErrorSubsystem::Editor);
    }
    auto tool = EditorSceneContextDeckTool(model);
    if (tool.IsErr()) {
        return Result<void>::Err(std::move(tool).TakeError());
    }
    if (const auto* select = std::get_if<EditorSceneSelectDeckModel>(&model.content)) {
        if (select->selectionScope >= 3) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene selection scope is outside the supported domain",
                                     ErrorSubsystem::Editor);
        }
    } else if (const auto* transform = std::get_if<EditorSceneTransformDeckModel>(&model.content)) {
        if (transform->constraint >= 4 || transform->inputMode >= 2 || transform->angleStep >= 7) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene transform deck choice index is out of range",
                                     ErrorSubsystem::Editor);
        }
    } else if (const auto* create = std::get_if<EditorSceneCreateDeckModel>(&model.content)) {
        if (CategoryIndex(create->category) >= 5 ||
            create->type >= CreateTypeCount(create->category) || create->placement >= 2 ||
            create->origin >= 3 || create->parent >= 3 || create->volumeShape >= 3) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene create deck choice index is out of range",
                                     ErrorSubsystem::Editor);
        }
    }
    return Result<void>::Ok();
}

auto DrawEditorSceneContextDeck(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                                const EditorSceneContextDeckDesc& desc)
    -> Result<EditorSceneContextDeckResult> {
    auto valid = ValidateDesc(desc);
    if (valid.IsErr()) {
        return Result<EditorSceneContextDeckResult>::Err(std::move(valid).TakeError());
    }
    if (desc.rect.Width() <= 0.0F || desc.rect.Height() <= desc.headerHeight) {
        return Result<EditorSceneContextDeckResult>::Ok({});
    }
    DrawContext context{.canvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = desc,
                        .result = {},
                        .deck = ToRect(desc.rect),
                        .scale = desc.uiScale};
    auto header = DrawHeader(context);
    if (header.IsErr()) {
        return Result<EditorSceneContextDeckResult>::Err(std::move(header).TakeError());
    }

    const float contentTop = context.deck.y + desc.headerHeight;
    const Rect viewport{context.deck.x, contentTop, context.deck.width,
                        context.deck.y + context.deck.height - contentTop};
    context.y = contentTop - desc.model.scrollOffset * context.scale.Value();
    auto clip =
        canvas.BeginClipScope({.min = Min(viewport), .max = Max(viewport), .intersect = true});
    if (clip.IsErr()) {
        return Result<EditorSceneContextDeckResult>::Err(std::move(clip).TakeError());
    }

    Result<void> drawn = Result<void>::Ok();
    if (const auto* select = std::get_if<EditorSceneSelectDeckModel>(&desc.model.content)) {
        drawn = DrawSelectDeck(context, *select);
    } else if (const auto* transform =
                   std::get_if<EditorSceneTransformDeckModel>(&desc.model.content)) {
        drawn = DrawTransformDeck(context, *transform);
    } else if (const auto* create = std::get_if<EditorSceneCreateDeckModel>(&desc.model.content)) {
        drawn = DrawCreateDeck(context, *create);
    }
    if (drawn.IsErr()) {
        return Result<EditorSceneContextDeckResult>::Err(std::move(drawn).TakeError());
    }
    auto ended = clip.Unwrap().End();
    if (ended.IsErr()) {
        return Result<EditorSceneContextDeckResult>::Err(std::move(ended).TakeError());
    }

    const float contentHeight =
        std::max(0.0F, (context.y + desc.model.scrollOffset * context.scale.Value() - contentTop) /
                           context.scale.Value());
    const float viewportHeight = viewport.height / context.scale.Value();
    const float maxScroll = std::max(0.0F, contentHeight - viewportHeight);
    float nextScroll = desc.model.scrollOffset;
    if (desc.chromeInteractionEnabled && Contains(viewport, desc.input.pointerPosition)) {
        nextScroll -= desc.input.scrollDelta.y * 28.0F;
    }
    nextScroll = std::clamp(nextScroll, 0.0F, maxScroll);
    if (std::abs(nextScroll - desc.model.scrollOffset) > 0.001F) {
        context.result.intents.emplace_back(EditorSetSceneContextDeckScrollIntent{nextScroll});
    }
    return Result<EditorSceneContextDeckResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
