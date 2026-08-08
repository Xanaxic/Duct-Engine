#include "engine/ui/editor_surfaces/editor_animation_workspace_surface.h"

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
    const EditorAnimationWorkspaceDesc& desc;
    EditorAnimationWorkspaceResult result;
    float scale = 1.0F;
};

constexpr float kFontPanelTitle = 12.0F;
constexpr float kFontBody = 11.0F;
constexpr float kFontAnnotation = 10.0F;
constexpr float kPanelRounding = 3.0F;
constexpr float kContextDeckMinimumWidth = 112.0F;

constexpr std::array kAnimationTools{
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "animation-tool-select"},
                                         .iconRole = ui_theme::EditorIconRole::EditorSelect,
                                         .label = "Select"},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "animation-tool-move"},
                                         .iconRole = ui_theme::EditorIconRole::EditorMove,
                                         .label = "Move"},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "animation-tool-rotate"},
                                         .iconRole = ui_theme::EditorIconRole::EditorRotate,
                                         .label = "Rotate"},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "animation-tool-scale"},
                                         .iconRole = ui_theme::EditorIconRole::EditorScale,
                                         .label = "Scale"},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "animation-tool-key"},
                                         .iconRole = ui_theme::EditorIconRole::EditorAnimation,
                                         .label = "Key",
                                         .separatorBefore = true},
    editor_widgets::DuctToolRailItemDesc{.id = {.value = "animation-tool-curve"},
                                         .iconRole = ui_theme::EditorIconRole::EditorSpline,
                                         .label = "Curve"},
};

[[nodiscard]] constexpr auto ToolIndex(EditorAnimationWorkspaceTool tool) noexcept -> std::size_t {
    return static_cast<std::size_t>(tool);
}

[[nodiscard]] auto ToolFromIndex(std::size_t index) -> std::optional<EditorAnimationWorkspaceTool> {
    if (index >= kEditorAnimationWorkspaceToolCount) {
        return std::nullopt;
    }
    return static_cast<EditorAnimationWorkspaceTool>(index);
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

[[nodiscard]] auto ScaleRect(const DrawContext& context, const Rect& rect) noexcept -> Rect {
    return {.x = Scaled(context, rect.x),
            .y = Scaled(context, rect.y),
            .width = Scaled(context, rect.width),
            .height = Scaled(context, rect.height)};
}

[[nodiscard]] auto UnscaleRect(const DrawContext& context, const Rect& rect) noexcept -> Rect {
    return {.x = rect.x / context.scale,
            .y = rect.y / context.scale,
            .width = rect.width / context.scale,
            .height = rect.height / context.scale};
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

[[nodiscard]] auto DrawButtonBackground(DrawContext& context, const Rect& rect,
                                        const Interaction& interaction, bool active = false)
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
        TextVerticalCenter(context, context.desc.fonts.panelTitle, header, "ANIMATION DECK",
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
    const auto& tool = kAnimationTools[ToolIndex(context.desc.model.tool)];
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
                     "Clip and rig editing context", context.desc.style.textMuted, kFontAnnotation);
    y += identity.height;
    return hint;
}

[[nodiscard]] auto DrawToggleRow(DrawContext& context, const Rect& deck, float y,
                                 std::string_view label, std::string_view stableId,
                                 EditorAnimationWorkspaceOption option, bool value)
    -> Result<void> {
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
            EditorSetAnimationWorkspaceOptionIntent{.option = option, .enabled = !value});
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

    auto clipHeader = DrawSectionHeader(context, deck.x, y, deck.width, "ACTIVE CLIP");
    if (clipHeader.IsErr()) {
        return clipHeader;
    }
    y += Scaled(context, 25.0F);
    auto clipLabel = DrawDeckRowLabel(context, deck.x, y, "Clip");
    if (clipLabel.IsErr()) {
        return clipLabel;
    }
    auto clip = DrawDropDownField(context,
                                  {deck.x + Scaled(context, 88.0F), y + Scaled(context, 2.0F),
                                   deck.width - Scaled(context, 98.0F), Scaled(context, 22.0F)},
                                  context.desc.model.clipName);
    if (clip.IsErr()) {
        return clip;
    }
    y += Scaled(context, 25.0F);
    auto rigLabel = DrawDeckRowLabel(context, deck.x, y, "Rig");
    if (rigLabel.IsErr()) {
        return rigLabel;
    }
    auto rig = DrawDropDownField(context,
                                 {deck.x + Scaled(context, 88.0F), y + Scaled(context, 2.0F),
                                  deck.width - Scaled(context, 98.0F), Scaled(context, 22.0F)},
                                 context.desc.model.rigName);
    if (rig.IsErr()) {
        return rig;
    }
    y += Scaled(context, 25.0F);
    auto rangeLabel = DrawDeckRowLabel(context, deck.x, y, "Range");
    if (rangeLabel.IsErr()) {
        return rangeLabel;
    }
    const std::string range = std::to_string(context.desc.model.firstFrame) + " — " +
                              std::to_string(context.desc.model.lastFrame);
    auto rangeField = DrawField(context,
                                {deck.x + Scaled(context, 88.0F), y + Scaled(context, 2.0F),
                                 deck.width - Scaled(context, 98.0F), Scaled(context, 22.0F)},
                                range);
    if (rangeField.IsErr()) {
        return rangeField;
    }
    y += Scaled(context, 25.0F);
    auto currentLabel = DrawDeckRowLabel(context, deck.x, y, "Current");
    if (currentLabel.IsErr()) {
        return currentLabel;
    }
    const std::string current = std::to_string(context.desc.model.currentFrame);
    auto currentField = DrawField(context,
                                  {deck.x + Scaled(context, 88.0F), y + Scaled(context, 2.0F),
                                   deck.width - Scaled(context, 98.0F), Scaled(context, 22.0F)},
                                  current);
    if (currentField.IsErr()) {
        return currentField;
    }
    y += Scaled(context, 32.0F);

    auto keyingHeader = DrawSectionHeader(context, deck.x, y, deck.width, "KEYING");
    if (keyingHeader.IsErr()) {
        return keyingHeader;
    }
    y += Scaled(context, 25.0F);
    auto autoKey =
        DrawToggleRow(context, deck, y, "Auto Key", "animation-auto-key",
                      EditorAnimationWorkspaceOption::AutoKey, context.desc.model.autoKey);
    if (autoKey.IsErr()) {
        return autoKey;
    }
    y += Scaled(context, 25.0F);
    auto frameSnap =
        DrawToggleRow(context, deck, y, "Frame Snap", "animation-frame-snap",
                      EditorAnimationWorkspaceOption::FrameSnap, context.desc.model.frameSnap);
    if (frameSnap.IsErr()) {
        return frameSnap;
    }
    y += Scaled(context, 25.0F);
    auto interpolationLabel = DrawDeckRowLabel(context, deck.x, y, "Interpolation");
    if (interpolationLabel.IsErr()) {
        return interpolationLabel;
    }
    auto interpolation =
        DrawDropDownField(context,
                          {deck.x + Scaled(context, 88.0F), y + Scaled(context, 2.0F),
                           deck.width - Scaled(context, 98.0F), Scaled(context, 22.0F)},
                          context.desc.model.interpolation);
    if (interpolation.IsErr()) {
        return interpolation;
    }
    y += Scaled(context, 34.0F);

    const Rect hint{deck.x + Scaled(context, 9.0F), y, deck.width - Scaled(context, 18.0F),
                    Scaled(context, 47.0F)};
    auto hintSurface = DrawInsetSurface(context, hint);
    if (hintSurface.IsErr()) {
        return hintSurface;
    }
    auto firstHint =
        Text(context, context.desc.fonts.annotation,
             {.x = hint.x + Scaled(context, 8.0F), .y = hint.y + Scaled(context, 8.0F)},
             "Space plays · K inserts a key.", context.desc.style.textMuted, kFontAnnotation);
    if (firstHint.IsErr()) {
        return firstHint;
    }
    const std::string scope =
        "Edits are scoped to " + std::string(context.desc.model.clipName) + ".";
    return Text(context, context.desc.fonts.annotation,
                {.x = hint.x + Scaled(context, 8.0F), .y = hint.y + Scaled(context, 25.0F)}, scope,
                context.desc.style.textMuted, kFontAnnotation);
}

[[nodiscard]] auto DrawTransport(DrawContext& context, const Rect& toolbar) -> Result<void> {
    const float centerX = toolbar.x + toolbar.width * 0.5F;
    constexpr std::array roles{ui_theme::EditorIconRole::EditorPlay,
                               ui_theme::EditorIconRole::EditorPause,
                               ui_theme::EditorIconRole::EditorStop};
    const std::array tints{context.desc.style.success, context.desc.style.warning,
                           context.desc.style.error};
    constexpr std::array actions{EditorAnimationTransportAction::Play,
                                 EditorAnimationTransportAction::Pause,
                                 EditorAnimationTransportAction::Stop};
    for (std::size_t index = 0; index < roles.size(); ++index) {
        const Rect button{
            centerX - Scaled(context, 39.0F) + static_cast<float>(index) * Scaled(context, 27.0F),
            toolbar.y + Scaled(context, 1.5F), Scaled(context, 25.0F), Scaled(context, 25.0F)};
        const std::string id = "animation-transport-" + std::to_string(index);
        auto interaction = Hit(context, id, button);
        if (interaction.IsErr()) {
            return Result<void>::Err(std::move(interaction).TakeError());
        }
        const bool pauseDisabled =
            actions[index] == EditorAnimationTransportAction::Pause &&
            context.desc.model.transport == EditorAnimationTransportState::Stopped;
        if (interaction.Unwrap().clicked && !pauseDisabled) {
            context.result.intents.emplace_back(
                EditorRequestAnimationTransportIntent{.action = actions[index]});
        }
        const bool active =
            (actions[index] == EditorAnimationTransportAction::Play &&
             context.desc.model.transport == EditorAnimationTransportState::Playing) ||
            (actions[index] == EditorAnimationTransportAction::Pause &&
             context.desc.model.transport == EditorAnimationTransportState::Paused);
        auto background = DrawButtonBackground(context, button, interaction.Unwrap(), active);
        if (background.IsErr()) {
            return background;
        }
        auto icon = Icon(context, roles[index],
                         {button.x + Scaled(context, 5.0F), button.y + Scaled(context, 5.0F),
                          Scaled(context, 15.0F), Scaled(context, 15.0F)},
                         pauseDisabled ? context.desc.style.textMuted : tints[index]);
        if (icon.IsErr()) {
            return icon;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawRigPreview(DrawContext& context, const Rect& designPreview) -> Result<void> {
    // Evaluate the perspective grid in design space, then project its final vertices.  Reordering
    // those operations in output space changes diagonal anti-alias coverage at non-unit UI scales.
    const float designHorizon = designPreview.y + designPreview.height * 0.72F;
    for (float x = designPreview.x; x < designPreview.x + designPreview.width; x += 48.0F) {
        auto line = Line(
            context,
            {.x = Scaled(context, x), .y = Scaled(context, designPreview.y + designPreview.height)},
            {.x = Scaled(context, designPreview.x + designPreview.width * 0.5F +
                                      (x - (designPreview.x + designPreview.width * 0.5F)) * 0.18F),
             .y = Scaled(context, designHorizon)},
            WithAlpha(context.desc.style.borderStrong, 65), Scaled(context, 1.0F));
        if (line.IsErr()) {
            return line;
        }
    }
    for (float y = designHorizon; y < designPreview.y + designPreview.height; y += 28.0F) {
        auto line =
            HorizontalLine(context, Scaled(context, designPreview.x),
                           Scaled(context, designPreview.x + designPreview.width),
                           Scaled(context, y), WithAlpha(context.desc.style.borderStrong, 65));
        if (line.IsErr()) {
            return line;
        }
    }

    const dgui::DguiVec2 designRoot{.x = designPreview.x + designPreview.width * 0.5F,
                                    .y = designPreview.y + designPreview.height * 0.72F};
    const dgui::DguiVec2 designPelvis{.x = designRoot.x, .y = designRoot.y - 58.0F};
    const dgui::DguiVec2 designChest{.x = designRoot.x, .y = designRoot.y - 126.0F};
    const dgui::DguiVec2 designHead{.x = designRoot.x, .y = designRoot.y - 174.0F};
    const std::array designBonePairs{
        std::pair{designRoot, designPelvis},
        std::pair{designPelvis, designChest},
        std::pair{designChest, designHead},
        std::pair{designChest,
                  dgui::DguiVec2{.x = designChest.x - 72.0F, .y = designChest.y + 28.0F}},
        std::pair{designChest,
                  dgui::DguiVec2{.x = designChest.x + 72.0F, .y = designChest.y + 28.0F}},
        std::pair{designPelvis,
                  dgui::DguiVec2{.x = designPelvis.x - 46.0F, .y = designRoot.y + 8.0F}},
        std::pair{designPelvis,
                  dgui::DguiVec2{.x = designPelvis.x + 46.0F, .y = designRoot.y + 8.0F}},
    };
    for (const auto& [designFrom, designTo] : designBonePairs) {
        const dgui::DguiVec2 from{.x = Scaled(context, designFrom.x),
                                  .y = Scaled(context, designFrom.y)};
        const dgui::DguiVec2 to{.x = Scaled(context, designTo.x), .y = Scaled(context, designTo.y)};
        auto outer =
            Line(context, from, to, context.desc.style.rigBoneOuter, Scaled(context, 5.0F));
        if (outer.IsErr()) {
            return outer;
        }
        auto inner =
            Line(context, from, to, context.desc.style.rigBoneInner, Scaled(context, 2.0F));
        if (inner.IsErr()) {
            return inner;
        }
        auto fromJoint = context.canvas.AddCircleFilled(from, Scaled(context, 5.0F),
                                                        context.desc.style.accentHigh);
        if (fromJoint.IsErr()) {
            return fromJoint;
        }
        auto toJoint = context.canvas.AddCircleFilled(to, Scaled(context, 5.0F),
                                                      context.desc.style.accentHigh);
        if (toJoint.IsErr()) {
            return toJoint;
        }
    }
    const Rect preview = ScaleRect(context, designPreview);
    const std::string label = "RIG PREVIEW · " + std::string(context.desc.model.rigName);
    return Text(context, context.desc.fonts.annotation,
                {.x = preview.x + Scaled(context, 10.0F), .y = preview.y + Scaled(context, 10.0F)},
                label, context.desc.style.textMuted, kFontAnnotation);
}

[[nodiscard]] auto DrawTimeline(DrawContext& context, const Rect& timeline) -> Result<void> {
    auto background = Fill(context, timeline, context.desc.style.inset);
    if (background.IsErr()) {
        return background;
    }
    auto top = HorizontalLine(context, timeline.x, timeline.x + timeline.width, timeline.y,
                              context.desc.style.borderStrong);
    if (top.IsErr()) {
        return top;
    }
    const float trackHeaderWidth = Scaled(context, 126.0F);
    const float rulerHeight = Scaled(context, 24.0F);
    auto header = Fill(context, {timeline.x, timeline.y, trackHeaderWidth, timeline.height},
                       context.desc.style.chrome);
    if (header.IsErr()) {
        return header;
    }
    auto headerDivider =
        VerticalLine(context, timeline.x + trackHeaderWidth, timeline.y,
                     timeline.y + timeline.height, context.desc.style.borderStrong);
    if (headerDivider.IsErr()) {
        return headerDivider;
    }
    auto viewLabel = TextVerticalCenter(
        context, context.desc.fonts.body, {timeline.x, timeline.y, trackHeaderWidth, rulerHeight},
        context.desc.model.view == EditorAnimationWorkspaceView::DopeSheet ? "DOPE SHEET"
                                                                           : "CURVE EDITOR",
        context.desc.style.textSecondary, 8.0F, kFontBody);
    if (viewLabel.IsErr()) {
        return viewLabel;
    }

    const float rulerX = timeline.x + trackHeaderWidth;
    const float rulerWidth = timeline.width - trackHeaderWidth;
    const std::uint32_t frameSpan = context.desc.model.lastFrame - context.desc.model.firstFrame;
    const std::uint32_t minorStep = (std::max)(1U, context.desc.model.framesPerSecond / 3U);
    for (std::uint32_t frame = context.desc.model.firstFrame;
         frame <= context.desc.model.lastFrame;) {
        const float normalized = static_cast<float>(frame - context.desc.model.firstFrame) /
                                 static_cast<float>(frameSpan);
        const float x = rulerX + rulerWidth * normalized;
        const bool major =
            (frame - context.desc.model.firstFrame) % context.desc.model.framesPerSecond == 0U;
        auto tick = VerticalLine(context, x, timeline.y, timeline.y + timeline.height,
                                 major ? WithAlpha(context.desc.style.borderStrong, 105)
                                       : WithAlpha(context.desc.style.divider, 62));
        if (tick.IsErr()) {
            return tick;
        }
        if (major) {
            auto label =
                Text(context, context.desc.fonts.annotation,
                     {.x = x + Scaled(context, 3.0F), .y = timeline.y + Scaled(context, 7.0F)},
                     std::to_string(frame), context.desc.style.textMuted, kFontAnnotation);
            if (label.IsErr()) {
                return label;
            }
        }
        if (context.desc.model.lastFrame - frame < minorStep) {
            break;
        }
        frame += minorStep;
    }

    const float rowHeight = Scaled(context, 25.0F);
    for (std::size_t trackIndex = 0; trackIndex < context.desc.model.tracks.size(); ++trackIndex) {
        const auto& track = context.desc.model.tracks[trackIndex];
        const float rowY = timeline.y + rulerHeight + static_cast<float>(trackIndex) * rowHeight;
        const Rect row{timeline.x, rowY, timeline.width, rowHeight};
        if (context.desc.model.selectedTrackId == track.stableId) {
            auto selected = Fill(context, row, WithAlpha(context.desc.style.surfaceSelected, 180));
            if (selected.IsErr()) {
                return selected;
            }
        }
        auto rowDivider = HorizontalLine(context, timeline.x, timeline.x + timeline.width,
                                         rowY + rowHeight - Scaled(context, 1.0F),
                                         WithAlpha(context.desc.style.divider, 85));
        if (rowDivider.IsErr()) {
            return rowDivider;
        }
        auto trackLabel = TextVerticalCenter(
            context, context.desc.fonts.body, {timeline.x, rowY, trackHeaderWidth, rowHeight},
            track.label, context.desc.style.textSecondary, 8.0F, kFontBody);
        if (trackLabel.IsErr()) {
            return trackLabel;
        }

        if (context.desc.model.view == EditorAnimationWorkspaceView::CurveEditor) {
            const float baseY = rowY + rowHeight * 0.5F;
            const dgui::DguiColor color = trackIndex % 3 == 0   ? context.desc.style.curveX
                                          : trackIndex % 3 == 1 ? context.desc.style.curveY
                                                                : context.desc.style.curveZ;
            auto curve = context.canvas.AddBezierCubic(
                {.x = rulerX, .y = baseY + Scaled(context, 5.0F)},
                {.x = rulerX + rulerWidth * 0.28F, .y = baseY - Scaled(context, 11.0F)},
                {.x = rulerX + rulerWidth * 0.72F, .y = baseY + Scaled(context, 11.0F)},
                {.x = rulerX + rulerWidth, .y = baseY - Scaled(context, 5.0F)}, color,
                Scaled(context, 1.5F));
            if (curve.IsErr()) {
                return curve;
            }
            continue;
        }

        for (const std::uint32_t frame : track.keyframes) {
            const float normalized = static_cast<float>(frame - context.desc.model.firstFrame) /
                                     static_cast<float>(frameSpan);
            const float x = rulerX + rulerWidth * normalized;
            const Rect hitRect{x - Scaled(context, 6.0F), rowY + Scaled(context, 6.0F),
                               Scaled(context, 12.0F), Scaled(context, 12.0F)};
            const std::string id =
                "animation-key-" + std::string(track.stableId) + "-" + std::to_string(frame);
            auto interaction = Hit(context, id, hitRect);
            if (interaction.IsErr()) {
                return Result<void>::Err(std::move(interaction).TakeError());
            }
            if (interaction.Unwrap().clicked) {
                context.result.intents.emplace_back(EditorSelectAnimationKeyIntent{
                    .trackId = std::string(track.stableId), .frame = frame});
            }
            const dgui::DguiColor color =
                context.desc.model.currentFrame == frame &&
                        context.desc.model.selectedTrackId == track.stableId
                    ? context.desc.style.accentHigh
                    : (interaction.Unwrap().hovered ? context.desc.style.text
                                                    : context.desc.style.textSecondary);
            const std::array<dgui::DguiVec2, 4> diamond{
                dgui::DguiVec2{.x = x, .y = rowY + Scaled(context, 7.0F)},
                dgui::DguiVec2{.x = x + Scaled(context, 5.0F), .y = rowY + Scaled(context, 12.0F)},
                dgui::DguiVec2{.x = x, .y = rowY + Scaled(context, 17.0F)},
                dgui::DguiVec2{.x = x - Scaled(context, 5.0F), .y = rowY + Scaled(context, 12.0F)},
            };
            auto key = context.canvas.AddConvexPolygonFilled(diamond, color);
            if (key.IsErr()) {
                return key;
            }
        }
    }

    const float playhead =
        rulerX + rulerWidth * (static_cast<float>(context.desc.model.currentFrame -
                                                  context.desc.model.firstFrame) /
                               static_cast<float>(frameSpan));
    return VerticalLine(context, playhead, timeline.y, timeline.y + timeline.height,
                        context.desc.style.accent, 1.5F);
}

[[nodiscard]] auto DrawWorkspaceCanvas(DrawContext& context) -> Result<void> {
    const Rect viewport = ToRect(context.desc.layout.viewport);
    const Rect toolbar = ToRect(context.desc.layout.viewportToolbar);
    auto viewportSurface =
        Fill(context, viewport, context.desc.style.canvas, Scaled(context, kPanelRounding));
    if (viewportSurface.IsErr()) {
        return viewportSurface;
    }
    auto header = DrawPanelHeaderSurface(context, toolbar);
    if (header.IsErr()) {
        return header;
    }
    auto clipName =
        TextVerticalCenter(context, context.desc.fonts.body, toolbar, context.desc.model.clipName,
                           context.desc.style.text, 10.0F, kFontBody);
    if (clipName.IsErr()) {
        return clipName;
    }
    const std::string range = std::to_string(context.desc.model.framesPerSecond) + " fps · " +
                              std::to_string(context.desc.model.firstFrame) + "—" +
                              std::to_string(context.desc.model.lastFrame);
    auto rangeLabel = TextVerticalCenter(
        context, context.desc.fonts.body,
        {toolbar.x + Scaled(context, 142.0F), toolbar.y, Scaled(context, 88.0F), toolbar.height},
        range, context.desc.style.textSecondary, 0.0F, kFontBody);
    if (rangeLabel.IsErr()) {
        return rangeLabel;
    }
    auto transport = DrawTransport(context, toolbar);
    if (transport.IsErr()) {
        return transport;
    }

    const Rect designViewport = UnscaleRect(context, viewport);
    const Rect designToolbar = UnscaleRect(context, toolbar);
    const Rect designContent{designViewport.x, designViewport.y + designToolbar.height,
                             designViewport.width, designViewport.height - designToolbar.height};
    const float designPreviewHeight = (std::max)(250.0F, designContent.height * 0.48F);
    const Rect designPreview{designContent.x, designContent.y, designContent.width,
                             designPreviewHeight};
    const Rect preview = ScaleRect(context, designPreview);
    auto previewSurface = Fill(context, preview, context.desc.style.previewCanvas);
    if (previewSurface.IsErr()) {
        return previewSurface;
    }
    auto rig = DrawRigPreview(context, designPreview);
    if (rig.IsErr()) {
        return rig;
    }
    const Rect designTimeline{designContent.x, designContent.y + designPreviewHeight + 3.0F,
                              designContent.width,
                              designContent.height - designPreviewHeight - 3.0F};
    const Rect timeline = ScaleRect(context, designTimeline);
    return DrawTimeline(context, timeline);
}

[[nodiscard]] auto SelectedTrack(const EditorAnimationWorkspaceModel& model)
    -> const EditorAnimationTrackModel* {
    const auto found = std::ranges::find(model.tracks, model.selectedTrackId,
                                         &EditorAnimationTrackModel::stableId);
    return found == model.tracks.end() ? nullptr : &*found;
}

[[nodiscard]] auto DrawTrackListPaneContent(DrawContext& context) -> Result<void> {
    const Rect tracks = ToRect(context.desc.layout.tracks);
    auto tracksSurface =
        Fill(context, tracks, context.desc.style.panel, Scaled(context, kPanelRounding));
    if (tracksSurface.IsErr()) {
        return tracksSurface;
    }
    const Rect tracksHeader{tracks.x, tracks.y, tracks.width, Scaled(context, 27.0F)};
    auto headerSurface = DrawPanelHeaderSurface(context, tracksHeader);
    if (headerSurface.IsErr()) {
        return headerSurface;
    }
    auto headerText =
        TextVerticalCenter(context, context.desc.fonts.panelTitle, tracksHeader, "RIG TRACKS",
                           context.desc.style.textSecondary, 10.0F, kFontPanelTitle);
    if (headerText.IsErr()) {
        return headerText;
    }
    float y = tracks.y + Scaled(context, 34.0F);
    for (const auto& track : context.desc.model.tracks) {
        const Rect row{tracks.x, y, tracks.width, Scaled(context, 26.0F)};
        const std::string id = "animation-track-" + std::string(track.stableId);
        auto interaction = Hit(context, id, row);
        if (interaction.IsErr()) {
            return Result<void>::Err(std::move(interaction).TakeError());
        }
        if (interaction.Unwrap().clicked) {
            context.result.intents.emplace_back(
                EditorSelectAnimationTrackIntent{.stableId = std::string(track.stableId)});
        }
        const bool active = context.desc.model.selectedTrackId == track.stableId;
        if (active) {
            auto selected = Fill(context, row, context.desc.style.surfaceSelected);
            if (selected.IsErr()) {
                return selected;
            }
            auto marker = Fill(context, {row.x, row.y, Scaled(context, 2.0F), row.height},
                               context.desc.style.accent);
            if (marker.IsErr()) {
                return marker;
            }
        } else if (interaction.Unwrap().hovered) {
            auto hover = Fill(context, row, context.desc.style.raised);
            if (hover.IsErr()) {
                return hover;
            }
        }
        auto icon = Icon(context, ui_theme::EditorIconRole::EditorAnimation,
                         {row.x + Scaled(context, 10.0F), row.y + Scaled(context, 5.0F),
                          Scaled(context, 16.0F), Scaled(context, 16.0F)},
                         active ? context.desc.style.text : 0xFFFFFFFFU);
        if (icon.IsErr()) {
            return icon;
        }
        auto label = TextVerticalCenter(
            context, context.desc.fonts.body, row, track.label,
            active ? context.desc.style.text : context.desc.style.textSecondary, 34.0F, kFontBody);
        if (label.IsErr()) {
            return label;
        }
        y += Scaled(context, 26.0F);
    }

    return Result<void>::Ok();
}

[[nodiscard]] auto DrawKeyInspectorPaneContent(DrawContext& context) -> Result<void> {
    const EditorAnimationTrackModel* selected = SelectedTrack(context.desc.model);
    if (selected == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Animation selected track disappeared during drawing",
                                 ErrorSubsystem::Editor);
    }
    const Rect inspector = ToRect(context.desc.layout.inspector);
    auto inspectorSurface =
        Fill(context, inspector, context.desc.style.panel, Scaled(context, kPanelRounding));
    if (inspectorSurface.IsErr()) {
        return inspectorSurface;
    }
    const Rect inspectorHeader{inspector.x, inspector.y, inspector.width, Scaled(context, 27.0F)};
    auto inspectorHeaderSurface = DrawPanelHeaderSurface(context, inspectorHeader);
    if (inspectorHeaderSurface.IsErr()) {
        return inspectorHeaderSurface;
    }
    auto inspectorHeaderText =
        TextVerticalCenter(context, context.desc.fonts.panelTitle, inspectorHeader, "KEY INSPECTOR",
                           context.desc.style.textSecondary, 10.0F, kFontPanelTitle);
    if (inspectorHeaderText.IsErr()) {
        return inspectorHeaderText;
    }
    float y = inspector.y + Scaled(context, 36.0F);
    auto trackName =
        Text(context, context.desc.fonts.body, {.x = inspector.x + Scaled(context, 10.0F), .y = y},
             selected->label, context.desc.style.text, kFontBody);
    if (trackName.IsErr()) {
        return trackName;
    }
    auto trackType =
        Text(context, context.desc.fonts.annotation,
             {.x = inspector.x + Scaled(context, 10.0F), .y = y + Scaled(context, 18.0F)},
             selected->type, context.desc.style.textMuted, kFontAnnotation);
    if (trackType.IsErr()) {
        return trackType;
    }
    y += Scaled(context, 48.0F);
    auto keyHeader = DrawSectionHeader(context, inspector.x, y, inspector.width, "KEYFRAME");
    if (keyHeader.IsErr()) {
        return keyHeader;
    }
    y += Scaled(context, 28.0F);
    auto frameLabel = DrawDeckRowLabel(context, inspector.x, y, "Frame");
    if (frameLabel.IsErr()) {
        return frameLabel;
    }
    auto frame = DrawField(context,
                           {inspector.x + Scaled(context, 84.0F), y + Scaled(context, 2.0F),
                            inspector.width - Scaled(context, 94.0F), Scaled(context, 23.0F)},
                           std::to_string(context.desc.model.currentFrame));
    if (frame.IsErr()) {
        return frame;
    }
    y += Scaled(context, 29.0F);
    auto timeLabel = DrawDeckRowLabel(context, inspector.x, y, "Time");
    if (timeLabel.IsErr()) {
        return timeLabel;
    }
    const float seconds = static_cast<float>(context.desc.model.currentFrame) /
                          static_cast<float>(context.desc.model.framesPerSecond);
    const std::string time = std::to_string(seconds).substr(0, 4) + " s";
    auto timeField = DrawField(context,
                               {inspector.x + Scaled(context, 84.0F), y + Scaled(context, 2.0F),
                                inspector.width - Scaled(context, 94.0F), Scaled(context, 23.0F)},
                               time);
    if (timeField.IsErr()) {
        return timeField;
    }
    y += Scaled(context, 29.0F);
    auto interpolationLabel = DrawDeckRowLabel(context, inspector.x, y, "Interpolation");
    if (interpolationLabel.IsErr()) {
        return interpolationLabel;
    }
    return DrawDropDownField(context,
                             {inspector.x + Scaled(context, 84.0F), y + Scaled(context, 2.0F),
                              inspector.width - Scaled(context, 94.0F), Scaled(context, 23.0F)},
                             context.desc.model.interpolation);
}

[[nodiscard]] auto DrawRightSide(DrawContext& context) -> Result<void> {
    auto tracks = DrawTrackListPaneContent(context);
    if (tracks.IsErr()) {
        return tracks;
    }
    return DrawKeyInspectorPaneContent(context);
}

[[nodiscard]] auto DrawToolbar(DrawContext& context) -> Result<void> {
    std::string status;
    switch (context.desc.model.transport) {
    case EditorAnimationTransportState::Playing:
        status = "PLAYING · " + std::to_string(context.desc.model.framesPerSecond) + " FPS";
        break;
    case EditorAnimationTransportState::Paused:
        status = "PAUSED · FRAME " + std::to_string(context.desc.model.currentFrame);
        break;
    case EditorAnimationTransportState::Stopped:
        status = "STOPPED · FRAME " + std::to_string(context.desc.model.currentFrame);
        break;
    }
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
         .page = EditorWorkspacePage::Animation,
         .activeMode = static_cast<std::size_t>(context.desc.model.view),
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
        if (selected == nullptr || selected->page != EditorWorkspacePage::Animation ||
            selected->index > static_cast<std::size_t>(EditorAnimationWorkspaceView::CurveEditor)) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Animation context toolbar returned an invalid or scene-only intent",
                ErrorSubsystem::Editor);
        }
        context.result.intents.emplace_back(EditorSetAnimationWorkspaceViewIntent{
            .view = static_cast<EditorAnimationWorkspaceView>(selected->index)});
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
                                     {.id = {.value = "animation-tools"},
                                      .rect = context.desc.layout.toolRail,
                                      .items = kAnimationTools,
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
                                     "Animation tool rail returned an invalid tool index",
                                     ErrorSubsystem::Editor);
        }
        context.result.intents.emplace_back(EditorSetAnimationWorkspaceToolIntent{.tool = *tool});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidatePaneSurfaceDesc(const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<void> {
    DUCT_TRY(ValidateEditorSurfaceAvailability(desc.availability));
    if (!IsFiniteRect(desc.contentRect) || !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        !std::isfinite(desc.metrics.toolRailWidth) || desc.metrics.toolRailWidth <= 0.0F ||
        !std::isfinite(desc.metrics.paneGap) || desc.metrics.paneGap < 0.0F ||
        !std::isfinite(desc.metrics.documentToolbarHeight) ||
        desc.metrics.documentToolbarHeight <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Animation pane surface requires valid geometry and metrics",
                                 ErrorSubsystem::Editor);
    }
    return desc.availability.state == EditorSurfaceAvailabilityState::Ready
               ? ValidateEditorAnimationWorkspaceModel(desc.model)
               : Result<void>::Ok();
}

[[nodiscard]] auto DrawUnavailablePane(dgui::DguiCanvas& canvas,
                                       const EditorAnimationPaneSurfaceDesc& desc) -> Result<bool> {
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

[[nodiscard]] auto BuildPaneWorkspaceDesc(const EditorAnimationPaneSurfaceDesc& desc)
    -> EditorAnimationWorkspaceDesc {
    return {
        .layout = {.contextToolbar = desc.contentRect,
                   .toolRail = desc.contentRect,
                   .contextDeck = desc.contentRect,
                   .viewport = desc.contentRect,
                   .viewportToolbar = desc.contentRect,
                   .tracks = desc.contentRect,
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

auto IsValidEditorAnimationWorkspaceView(EditorAnimationWorkspaceView view) noexcept -> bool {
    return view == EditorAnimationWorkspaceView::DopeSheet ||
           view == EditorAnimationWorkspaceView::CurveEditor;
}

auto IsValidEditorAnimationWorkspaceTool(EditorAnimationWorkspaceTool tool) noexcept -> bool {
    return ToolIndex(tool) < kEditorAnimationWorkspaceToolCount;
}

auto IsValidEditorAnimationTransportState(EditorAnimationTransportState state) noexcept -> bool {
    return state == EditorAnimationTransportState::Stopped ||
           state == EditorAnimationTransportState::Playing ||
           state == EditorAnimationTransportState::Paused;
}

auto ValidateEditorAnimationWorkspaceModel(const EditorAnimationWorkspaceModel& model)
    -> Result<void> {
    if (model.clipName.empty() || model.rigName.empty() || model.interpolation.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Animation workspace requires complete clip metadata",
                                 ErrorSubsystem::Editor);
    }
    if (!IsValidEditorAnimationWorkspaceView(model.view) ||
        !IsValidEditorAnimationWorkspaceTool(model.tool) ||
        !IsValidEditorAnimationTransportState(model.transport)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Animation workspace view, tool, or transport is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (model.framesPerSecond == 0 || model.lastFrame <= model.firstFrame ||
        model.currentFrame < model.firstFrame || model.currentFrame > model.lastFrame) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Animation workspace frame domain is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (model.tracks.empty() || model.selectedTrackId.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Animation workspace requires tracks and a selected track",
                                 ErrorSubsystem::Editor);
    }

    bool selectedFound = false;
    for (std::size_t index = 0; index < model.tracks.size(); ++index) {
        const auto& track = model.tracks[index];
        if (track.stableId.empty() || track.label.empty() || track.type.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Animation workspace track metadata is incomplete",
                                     ErrorSubsystem::Editor);
        }
        if (track.stableId == model.selectedTrackId) {
            selectedFound = true;
        }
        for (std::size_t other = index + 1; other < model.tracks.size(); ++other) {
            if (track.stableId == model.tracks[other].stableId) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Animation workspace track IDs must be unique",
                                         ErrorSubsystem::Editor);
            }
        }
        std::optional<std::uint32_t> previous;
        for (const std::uint32_t frame : track.keyframes) {
            if (frame < model.firstFrame || frame > model.lastFrame ||
                (previous.has_value() && frame <= *previous)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Animation workspace keyframes must be unique, ordered, and in range",
                    ErrorSubsystem::Editor);
            }
            previous = frame;
        }
    }
    if (!selectedFound) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Animation workspace selected track is not present",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto DrawEditorAnimationContextBar(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                                   const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorAnimationWorkspaceResult>::Ok(EditorAnimationWorkspaceResult{});
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    DUCT_TRY(DrawToolbar(context));
    return Result<EditorAnimationWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorAnimationToolboxPane(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                    const dgui::DguiContext& dguiContext,
                                    const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorAnimationWorkspaceResult>::Ok(EditorAnimationWorkspaceResult{});
    }
    const float railWidth = desc.metrics.toolRailWidth * desc.uiScale;
    const float gap = desc.metrics.paneGap * desc.uiScale;
    if (desc.contentRect.Width() < railWidth) {
        return Result<EditorAnimationWorkspaceResult>::Err(
            ErrorCode::InvalidData, "Animation Toolbox pane is too narrow for its tool rail",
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
        return Result<EditorAnimationWorkspaceResult>::Ok(std::move(context.result));
    }
    DUCT_TRY(DrawDeck(context));
    return Result<EditorAnimationWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorAnimationRigPreviewPane(dgui::DguiCanvas& canvas,
                                       const dgui::DguiContext& dguiContext,
                                       const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorAnimationWorkspaceResult>::Ok(EditorAnimationWorkspaceResult{});
    }
    const float toolbarHeight = desc.metrics.documentToolbarHeight * desc.uiScale;
    if (desc.contentRect.Height() <= toolbarHeight) {
        return Result<EditorAnimationWorkspaceResult>::Err(
            ErrorCode::InvalidData, "Animation Rig Preview pane is too short for its toolbar",
            ErrorSubsystem::Editor);
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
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
    const Rect viewport = ToRect(workspace.layout.viewport);
    const Rect toolbar = ToRect(workspace.layout.viewportToolbar);
    DUCT_TRY(Fill(context, viewport, workspace.style.canvas, Scaled(context, kPanelRounding)));
    DUCT_TRY(DrawPanelHeaderSurface(context, toolbar));
    DUCT_TRY(TextVerticalCenter(context, workspace.fonts.body, toolbar, workspace.model.clipName,
                                workspace.style.text, 10.0F, kFontBody));
    const std::string range = std::to_string(workspace.model.framesPerSecond) + " fps · " +
                              std::to_string(workspace.model.firstFrame) + "—" +
                              std::to_string(workspace.model.lastFrame);
    DUCT_TRY(TextVerticalCenter(
        context, workspace.fonts.body,
        {toolbar.x + Scaled(context, 142.0F), toolbar.y, Scaled(context, 88.0F), toolbar.height},
        range, workspace.style.textSecondary, 0.0F, kFontBody));
    DUCT_TRY(DrawTransport(context, toolbar));
    const Rect designViewport = UnscaleRect(context, viewport);
    const Rect designToolbar = UnscaleRect(context, toolbar);
    const Rect designPreview{designViewport.x, designViewport.y + designToolbar.height,
                             designViewport.width, designViewport.height - designToolbar.height};
    const Rect preview = ScaleRect(context, designPreview);
    DUCT_TRY(Fill(context, preview, workspace.style.previewCanvas));
    DUCT_TRY(DrawRigPreview(context, designPreview));
    return Result<EditorAnimationWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorAnimationTrackListPane(dgui::DguiCanvas& canvas,
                                      const dgui::DguiContext& dguiContext,
                                      const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorAnimationWorkspaceResult>::Ok(EditorAnimationWorkspaceResult{});
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    workspace.layout.tracks = desc.contentRect;
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    DUCT_TRY(DrawTrackListPaneContent(context));
    return Result<EditorAnimationWorkspaceResult>::Ok(std::move(context.result));
}

namespace {

[[nodiscard]] auto DrawAnimationTimelinePane(dgui::DguiCanvas& canvas,
                                             const dgui::DguiContext& dguiContext,
                                             const EditorAnimationPaneSurfaceDesc& desc,
                                             EditorAnimationWorkspaceView view)
    -> Result<EditorAnimationWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorAnimationWorkspaceResult>::Ok(EditorAnimationWorkspaceResult{});
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    workspace.model.view = view;
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    DUCT_TRY(DrawTimeline(context, ToRect(desc.contentRect)));
    return Result<EditorAnimationWorkspaceResult>::Ok(std::move(context.result));
}

} // namespace

auto DrawEditorAnimationTimelinePane(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                                     const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult> {
    return DrawAnimationTimelinePane(canvas, dguiContext, desc,
                                     EditorAnimationWorkspaceView::DopeSheet);
}

auto DrawEditorAnimationCurveEditorPane(dgui::DguiCanvas& canvas,
                                        const dgui::DguiContext& dguiContext,
                                        const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult> {
    return DrawAnimationTimelinePane(canvas, dguiContext, desc,
                                     EditorAnimationWorkspaceView::CurveEditor);
}

auto DrawEditorAnimationKeyInspectorPane(dgui::DguiCanvas& canvas,
                                         const dgui::DguiContext& dguiContext,
                                         const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult> {
    DUCT_TRY(ValidatePaneSurfaceDesc(desc));
    DUCT_TRY_ASSIGN(const bool unavailable, DrawUnavailablePane(canvas, desc));
    if (unavailable) {
        return Result<EditorAnimationWorkspaceResult>::Ok(EditorAnimationWorkspaceResult{});
    }
    auto workspace = BuildPaneWorkspaceDesc(desc);
    workspace.layout.inspector = desc.contentRect;
    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = canvas,
                        .dguiContext = dguiContext,
                        .desc = workspace,
                        .scale = desc.uiScale};
    DUCT_TRY(DrawKeyInspectorPaneContent(context));
    return Result<EditorAnimationWorkspaceResult>::Ok(std::move(context.result));
}

auto DrawEditorAnimationWorkspace(dgui::DguiCanvas& canvas, dgui::DguiCanvas& foregroundCanvas,
                                  const dgui::DguiContext& dguiContext,
                                  const EditorAnimationWorkspaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult> {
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
        return Result<EditorAnimationWorkspaceResult>::Ok(EditorAnimationWorkspaceResult{});
    }
    auto model = ValidateEditorAnimationWorkspaceModel(desc.model);
    if (model.IsErr()) {
        return Result<EditorAnimationWorkspaceResult>::Err(std::move(model).TakeError());
    }
    if (!std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        !IsFiniteRect(desc.layout.contextToolbar) || !IsFiniteRect(desc.layout.toolRail) ||
        !IsFiniteRect(desc.layout.contextDeck) || !IsFiniteRect(desc.layout.viewport) ||
        !IsFiniteRect(desc.layout.viewportToolbar) || !IsFiniteRect(desc.layout.tracks) ||
        !IsFiniteRect(desc.layout.inspector)) {
        return Result<EditorAnimationWorkspaceResult>::Err(
            ErrorCode::InvalidData,
            "Animation workspace requires positive scale and finite non-empty layout rectangles",
            ErrorSubsystem::Editor);
    }

    const float tracksRequired =
        desc.uiScale * (34.0F + 26.0F * static_cast<float>(desc.model.tracks.size()));
    if (desc.layout.tracks.Height() < tracksRequired) {
        return Result<EditorAnimationWorkspaceResult>::Err(
            ErrorCode::InvalidData,
            "Animation workspace track list does not fit its supplied layout",
            ErrorSubsystem::Editor);
    }
    const float contentHeight =
        desc.layout.viewport.Height() - desc.layout.viewportToolbar.Height();
    const float previewHeight = (std::max)(desc.uiScale * 250.0F, contentHeight * 0.48F);
    const float timelineHeight = contentHeight - previewHeight - desc.uiScale * 3.0F;
    const float timelineRequired =
        desc.uiScale * (24.0F + 25.0F * static_cast<float>(desc.model.tracks.size()));
    if (timelineHeight < timelineRequired) {
        return Result<EditorAnimationWorkspaceResult>::Err(
            ErrorCode::InvalidData, "Animation workspace timeline does not fit its supplied layout",
            ErrorSubsystem::Editor);
    }

    DrawContext context{.canvas = canvas,
                        .foregroundCanvas = foregroundCanvas,
                        .dguiContext = dguiContext,
                        .desc = desc,
                        .scale = desc.uiScale};
    auto toolbar = DrawToolbar(context);
    if (toolbar.IsErr()) {
        return Result<EditorAnimationWorkspaceResult>::Err(std::move(toolbar).TakeError());
    }
    auto rail = DrawToolRail(context);
    if (rail.IsErr()) {
        return Result<EditorAnimationWorkspaceResult>::Err(std::move(rail).TakeError());
    }
    auto deck = DrawDeck(context);
    if (deck.IsErr()) {
        return Result<EditorAnimationWorkspaceResult>::Err(std::move(deck).TakeError());
    }
    auto workspace = DrawWorkspaceCanvas(context);
    if (workspace.IsErr()) {
        return Result<EditorAnimationWorkspaceResult>::Err(std::move(workspace).TakeError());
    }
    auto rightSide = DrawRightSide(context);
    if (rightSide.IsErr()) {
        return Result<EditorAnimationWorkspaceResult>::Err(std::move(rightSide).TakeError());
    }
    return Result<EditorAnimationWorkspaceResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
