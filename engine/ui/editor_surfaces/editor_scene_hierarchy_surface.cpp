#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <string>
#include <unordered_set>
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

struct Interaction {
    bool hovered = false;
    bool active = false;
    bool clicked = false;
    bool doubleClicked = false;
};

struct DrawContext {
    dgui::DguiCanvas& canvas;
    const dgui::DguiContext& dguiContext;
    const EditorSceneHierarchyDesc& desc;
    EditorSceneHierarchyResult result;
    float scale = 1.0F;
};

constexpr float kPanelRounding = 3.0F;
constexpr float kHeaderHeight = 27.0F;
constexpr float kTabWidth = 62.0F;
constexpr float kTabAdvance = 64.0F;
constexpr float kSearchTop = 32.0F;
constexpr float kSearchHeight = 22.0F;
constexpr float kRowsTop = 59.0F;
constexpr float kRowHeight = 23.0F;
constexpr float kFontBody = 11.0F;
constexpr float kFontAnnotation = 10.0F;
constexpr float kScrollbarReserve = 10.0F;
constexpr float kScrollbarWidth = 6.0F;

constexpr std::array<std::string_view, 3> kTabLabels{"Scene", "Layers", "Sets"};
constexpr std::array<std::string_view, 3> kSearchHints{"Filter scene...", "Filter layers...",
                                                       "Filter sets..."};
constexpr std::array<std::string_view, 3> kTabIds{
    "editor.scene.hierarchy.tab.scene",
    "editor.scene.hierarchy.tab.layers",
    "editor.scene.hierarchy.tab.sets",
};

[[nodiscard]] constexpr auto TabIndex(EditorSceneHierarchyTab tab) noexcept -> std::size_t {
    return static_cast<std::size_t>(tab);
}

[[nodiscard]] constexpr auto IsValidTab(EditorSceneHierarchyTab tab) noexcept -> bool {
    return TabIndex(tab) < kTabLabels.size();
}

[[nodiscard]] constexpr auto IsValidKind(EditorSceneHierarchyRowKind kind) noexcept -> bool {
    return static_cast<std::size_t>(kind) <=
           static_cast<std::size_t>(EditorSceneHierarchyRowKind::SelectionSet);
}

[[nodiscard]] constexpr auto KindAllowedForTab(EditorSceneHierarchyTab tab,
                                               EditorSceneHierarchyRowKind kind) noexcept -> bool {
    switch (tab) {
    case EditorSceneHierarchyTab::Scene:
        return kind != EditorSceneHierarchyRowKind::Layer &&
               kind != EditorSceneHierarchyRowKind::SelectionSet;
    case EditorSceneHierarchyTab::Layers:
        return kind == EditorSceneHierarchyRowKind::Layer;
    case EditorSceneHierarchyTab::Sets:
        return kind == EditorSceneHierarchyRowKind::SelectionSet;
    }
    return false;
}

[[nodiscard]] constexpr auto IconForKind(EditorSceneHierarchyRowKind kind) noexcept
    -> ui_theme::EditorIconRole {
    switch (kind) {
    case EditorSceneHierarchyRowKind::SceneRoot:
        return ui_theme::EditorIconRole::EditorSceneRoot;
    case EditorSceneHierarchyRowKind::Collection:
        return ui_theme::EditorIconRole::EditorCollection;
    case EditorSceneHierarchyRowKind::Object:
        return ui_theme::EditorIconRole::EditorObject;
    case EditorSceneHierarchyRowKind::Geometry:
        return ui_theme::EditorIconRole::EditorGeometry;
    case EditorSceneHierarchyRowKind::Prefab:
        return ui_theme::EditorIconRole::EditorPrefab;
    case EditorSceneHierarchyRowKind::Light:
        return ui_theme::EditorIconRole::EditorLight;
    case EditorSceneHierarchyRowKind::Layer:
        return ui_theme::EditorIconRole::EditorLayer;
    case EditorSceneHierarchyRowKind::SelectionSet:
        return ui_theme::EditorIconRole::EditorSelectionSet;
    }
    return ui_theme::EditorIconRole::EditorObject;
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

[[nodiscard]] auto SnapTextPosition(dgui::DguiVec2 position, float framebufferScale) noexcept
    -> dgui::DguiVec2 {
    if (std::isfinite(framebufferScale) && framebufferScale > 0.0F) {
        position.x = std::round(position.x * framebufferScale) / framebufferScale;
        position.y = std::round(position.y * framebufferScale) / framebufferScale;
    }
    return position;
}

[[nodiscard]] auto Contains(const Rect& rect, dgui::DguiVec2 point) noexcept -> bool {
    return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y &&
           point.y < rect.y + rect.height;
}

[[nodiscard]] auto Fill(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                        float rounding = 0.0F) -> Result<void> {
    return context.canvas.AddRectFilled(Min(rect), Max(rect), color, rounding);
}

[[nodiscard]] auto Stroke(DrawContext& context, const Rect& rect, dgui::DguiColor color,
                          float rounding = 0.0F, float thickness = 1.0F) -> Result<void> {
    return context.canvas.AddRect(Min(rect), Max(rect), color, rounding, thickness);
}

[[nodiscard]] auto HorizontalLine(DrawContext& context, float x0, float x1, float y,
                                  dgui::DguiColor color, float thickness = 1.0F) -> Result<void> {
    const float snappedY = std::floor(y / context.scale) * context.scale;
    return context.canvas.AddLine({.x = x0, .y = snappedY}, {.x = x1, .y = snappedY}, color,
                                  thickness);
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
                       bool enabled = true) -> Result<Interaction> {
    if (!context.desc.interactionEnabled || !enabled) {
        return Result<Interaction>::Ok({});
    }
    auto hit = context.canvas.HitTarget({.id = {.value = id}, .rect = ToDguiRect(rect)});
    if (hit.IsErr()) {
        return Result<Interaction>::Err(std::move(hit).TakeError());
    }
    const auto interaction = hit.Unwrap();
    return Result<Interaction>::Ok({.hovered = interaction.hovered,
                                    .active = interaction.active,
                                    .clicked = interaction.pressed,
                                    .doubleClicked = interaction.doublePressed});
}

[[nodiscard]] auto DrawInsetSurface(DrawContext& context, const Rect& rect) -> Result<void> {
    auto fill = Fill(context, rect, context.desc.style.inset, Scaled(context, 2.0F));
    if (fill.IsErr()) {
        return fill;
    }
    return Stroke(context, rect, WithAlpha(context.desc.style.border, 96), Scaled(context, 2.0F),
                  Scaled(context, 1.0F));
}

[[nodiscard]] auto DrawHeader(DrawContext& context, const Rect& panel) -> Result<void> {
    const Rect header{panel.x, panel.y, panel.width, Scaled(context, kHeaderHeight)};
    auto background =
        Fill(context, header, context.desc.style.header, Scaled(context, kPanelRounding));
    if (background.IsErr()) {
        return background;
    }
    auto divider =
        HorizontalLine(context, header.x, header.x + header.width,
                       header.y + header.height - Scaled(context, 1.0F),
                       WithAlpha(context.desc.style.headerShadow, 160), Scaled(context, 1.0F));
    if (divider.IsErr()) {
        return divider;
    }

    float x = panel.x;
    for (std::size_t index = 0; index < kTabLabels.size(); ++index) {
        const Rect tab{x, panel.y, Scaled(context, kTabWidth), Scaled(context, kHeaderHeight)};
        auto interaction = Hit(context, kTabIds[index], tab, context.desc.model.tabEnabled[index]);
        if (interaction.IsErr()) {
            return Result<void>::Err(std::move(interaction).TakeError());
        }
        if (interaction.Unwrap().clicked && index != TabIndex(context.desc.model.activeTab)) {
            context.result.intents.emplace_back(EditorSelectSceneHierarchyTabIntent{
                .tab = static_cast<EditorSceneHierarchyTab>(index),
            });
        }
        const bool active = index == TabIndex(context.desc.model.activeTab);
        if (active || interaction.Unwrap().hovered) {
            auto surface =
                Fill(context, tab,
                     active ? context.desc.style.tabSelected : context.desc.style.raisedHover,
                     Scaled(context, 2.0F));
            if (surface.IsErr()) {
                return surface;
            }
        }
        auto label = TextCentered(context, context.desc.fonts.annotation, tab, kTabLabels[index],
                                  active ? context.desc.style.text
                                         : (context.desc.model.tabEnabled[index]
                                                ? context.desc.style.textSecondary
                                                : context.desc.style.textMuted),
                                  kFontAnnotation);
        if (label.IsErr()) {
            return label;
        }
        x += Scaled(context, kTabAdvance);
    }

    return context.canvas.AddIcon(
        ui_theme::EditorIconRole::EditorMore,
        {.x = panel.x + panel.width - Scaled(context, 22.0F), .y = panel.y + Scaled(context, 7.0F)},
        {.x = panel.x + panel.width - Scaled(context, 9.0F), .y = panel.y + Scaled(context, 20.0F)},
        context.desc.style.textMuted);
}

[[nodiscard]] auto DrawSearch(DrawContext& context, const Rect& panel) -> Result<void> {
    const Rect search{panel.x + Scaled(context, 7.0F), panel.y + Scaled(context, kSearchTop),
                      panel.width - Scaled(context, 36.0F), Scaled(context, kSearchHeight)};
    auto inset = DrawInsetSurface(context, search);
    if (inset.IsErr()) {
        return inset;
    }

    auto cursor = dgui::SetCursorScreenPosition(context.dguiContext, Min(search));
    if (cursor.IsErr()) {
        return cursor;
    }
    auto inputStyle = dgui::DguiStyleScope::Begin(
        context.dguiContext, {.preset = dgui::DguiStylePreset::TransparentInput,
                              .padding = {.x = Scaled(context, 24.0F),
                                          .y = Scaled(context, (kSearchHeight - kFontBody) * 0.5F)},
                              .firstColor = 0});
    if (inputStyle.IsErr()) {
        return Result<void>::Err(std::move(inputStyle).TakeError());
    }
    auto activeInputStyle = std::move(inputStyle).Unwrap();
    std::string filter{context.desc.model.filter};
    auto input =
        dgui::TextInput(context.dguiContext, dgui::DguiDynamicTextInputDesc{
                                                 .id = {.value = "editor.scene.hierarchy.filter"},
                                                 .value = &filter,
                                                 .font = context.desc.fonts.body,
                                                 .width = search.width,
                                             });
    if (input.IsErr()) {
        return Result<void>::Err(std::move(input).TakeError());
    }
    auto closedStyle = activeInputStyle.End();
    if (closedStyle.IsErr()) {
        return closedStyle;
    }
    if (context.desc.interactionEnabled && input.Unwrap().edited) {
        context.result.intents.emplace_back(
            EditorSetSceneHierarchyFilterIntent{.filter = std::move(filter)});
    }
    if (context.desc.model.filter.empty() && !input.Unwrap().focused) {
        auto hint = TextVerticalCenter(context, context.desc.fonts.body, search,
                                       kSearchHints[TabIndex(context.desc.model.activeTab)],
                                       context.desc.style.textMuted, 24.0F, kFontBody);
        if (hint.IsErr()) {
            return hint;
        }
    }

    auto searchIcon = context.canvas.AddIcon(
        ui_theme::EditorIconRole::EditorSearch,
        {.x = search.x + Scaled(context, 5.0F), .y = search.y + Scaled(context, 4.0F)},
        {.x = search.x + Scaled(context, 19.0F), .y = search.y + Scaled(context, 18.0F)},
        context.desc.style.textMuted);
    if (searchIcon.IsErr()) {
        return searchIcon;
    }
    return context.canvas.AddIcon(
        ui_theme::EditorIconRole::EditorVisibility,
        {.x = panel.x + panel.width - Scaled(context, 24.0F),
         .y = panel.y + Scaled(context, 36.0F)},
        {.x = panel.x + panel.width - Scaled(context, 9.0F), .y = panel.y + Scaled(context, 51.0F)},
        context.desc.style.textMuted);
}

[[nodiscard]] auto DrawRow(DrawContext& context, const Rect& rowRect,
                           const EditorSceneHierarchyRowModel& row) -> Result<void> {
    const Rect rowContent{rowRect.x, rowRect.y, rowRect.width - Scaled(context, 48.0F),
                          rowRect.height};
    const Rect eyeRect{rowRect.x + rowRect.width - Scaled(context, 40.0F),
                       rowRect.y + Scaled(context, 5.0F), Scaled(context, 13.0F),
                       Scaled(context, 13.0F)};
    const Rect lockRect{rowRect.x + rowRect.width - Scaled(context, 21.0F),
                        rowRect.y + Scaled(context, 5.0F), Scaled(context, 13.0F),
                        Scaled(context, 13.0F)};
    const float indent = Scaled(context, 8.0F + static_cast<float>(row.depth) * 14.0F);
    const Rect chevronRect{rowRect.x + indent, rowRect.y + Scaled(context, 6.0F),
                           Scaled(context, 11.0F), Scaled(context, 11.0F)};
    const std::string key = std::to_string(row.key.Value());
    const std::string rowId = "editor.scene.hierarchy.row." + key;
    const std::string eyeId = "editor.scene.hierarchy.visible." + key;
    const std::string lockId = "editor.scene.hierarchy.locked." + key;

    auto rowInteraction = Hit(context, rowId, rowContent, row.selectable || row.expandable);
    if (rowInteraction.IsErr()) {
        return Result<void>::Err(std::move(rowInteraction).TakeError());
    }
    auto eyeInteraction = Hit(context, eyeId, eyeRect, row.visibilityActionEnabled);
    if (eyeInteraction.IsErr()) {
        return Result<void>::Err(std::move(eyeInteraction).TakeError());
    }
    auto lockInteraction = Hit(context, lockId, lockRect, row.lockActionEnabled);
    if (lockInteraction.IsErr()) {
        return Result<void>::Err(std::move(lockInteraction).TakeError());
    }

    const bool chevronClicked = row.expandable && rowInteraction.Unwrap().clicked &&
                                Contains(chevronRect, context.desc.input.pointerPosition);
    if (chevronClicked || (row.expandable && rowInteraction.Unwrap().doubleClicked)) {
        context.result.intents.emplace_back(EditorSetSceneHierarchyRowExpandedIntent{
            .key = row.key,
            .expanded = !row.expanded,
        });
    } else if (row.selectable && rowInteraction.Unwrap().clicked) {
        context.result.intents.emplace_back(EditorSelectSceneHierarchyRowIntent{
            .key = row.key,
        });
    }
    if (eyeInteraction.Unwrap().clicked) {
        context.result.intents.emplace_back(EditorSetSceneHierarchyRowVisibleIntent{
            .key = row.key,
            .visible = !row.visible,
        });
    }
    if (lockInteraction.Unwrap().clicked) {
        context.result.intents.emplace_back(EditorSetSceneHierarchyRowLockedIntent{
            .key = row.key,
            .locked = !row.locked,
        });
    }

    const bool hidden = !row.visible;
    if (row.selected || rowInteraction.Unwrap().hovered) {
        const dgui::DguiColor baseBackground =
            row.selected ? context.desc.style.surfaceSelected : context.desc.style.raisedHover;
        auto background =
            Fill(context, rowRect, hidden ? WithAlpha(baseBackground, 144) : baseBackground);
        if (background.IsErr()) {
            return background;
        }
        if (row.selected) {
            auto accent =
                Fill(context, {rowRect.x, rowRect.y, Scaled(context, 2.0F), rowRect.height},
                     hidden ? WithAlpha(context.desc.style.accent, 128)
                            : context.desc.style.accent);
            if (accent.IsErr()) {
                return accent;
            }
        }
    }

    const dgui::DguiColor hiddenContent = WithAlpha(context.desc.style.textMuted, 160);
    if (row.expandable) {
        auto chevron = context.canvas.AddIcon(
            row.expanded ? ui_theme::EditorIconRole::EditorChevronDown
                         : ui_theme::EditorIconRole::EditorChevronRight,
            Min(chevronRect), Max(chevronRect),
            hidden ? hiddenContent : context.desc.style.textMuted);
        if (chevron.IsErr()) {
            return chevron;
        }
    }
    const Rect iconRect{rowRect.x + indent + Scaled(context, 15.0F),
                        rowRect.y + Scaled(context, 4.0F), Scaled(context, 15.0F),
                        Scaled(context, 15.0F)};
    const dgui::DguiColor rowForeground =
        hidden ? hiddenContent
               : (row.selected ? context.desc.style.text : context.desc.style.textSecondary);
    auto icon = context.canvas.AddIcon(IconForKind(row.kind), Min(iconRect), Max(iconRect),
                                       rowForeground);
    if (icon.IsErr()) {
        return icon;
    }
    auto label = TextVerticalCenter(context, context.desc.fonts.body, rowRect, row.label,
                                    rowForeground, (indent / context.scale) + 35.0F, kFontBody);
    if (label.IsErr()) {
        return label;
    }
    auto eye = context.canvas.AddIcon(
        row.visible ? ui_theme::EditorIconRole::EditorVisibility
                    : ui_theme::EditorIconRole::EditorVisibilityOff,
        Min(eyeRect), Max(eyeRect),
        !row.visibilityActionEnabled ? WithAlpha(context.desc.style.textMuted, 48)
        : row.visible
            ? (eyeInteraction.Unwrap().hovered ? context.desc.style.text
                                               : context.desc.style.textMuted)
            : (eyeInteraction.Unwrap().hovered ? context.desc.style.textSecondary
                                               : hiddenContent));
    if (eye.IsErr()) {
        return eye;
    }
    return context.canvas.AddIcon(
        row.locked ? ui_theme::EditorIconRole::EditorLock : ui_theme::EditorIconRole::EditorUnlock,
        Min(lockRect), Max(lockRect),
        !row.lockActionEnabled ? WithAlpha(context.desc.style.textMuted, 48)
        : row.locked
            ? (lockInteraction.Unwrap().hovered ? context.desc.style.text
                                                : hidden ? hiddenContent
                                                         : context.desc.style.textSecondary)
            : (lockInteraction.Unwrap().hovered ? context.desc.style.textSecondary
                                                : hidden
                                                    ? hiddenContent
                                                    : WithAlpha(context.desc.style.textMuted, 72)));
}

[[nodiscard]] auto DrawRows(DrawContext& context, const Rect& panel,
                            std::span<const std::size_t> projectedRows) -> Result<void> {
    const float rowsTop = panel.y + Scaled(context, kRowsTop);
    const float viewportHeight = std::max(0.0F, panel.y + panel.height - rowsTop);
    const float contentHeight =
        static_cast<float>(projectedRows.size()) * Scaled(context, kRowHeight);
    const float maxScroll = std::max(0.0F, contentHeight - viewportHeight);
    float scrollOffset = std::clamp(context.desc.model.scrollOffset, 0.0F, maxScroll);
    const Rect fullWidthViewport{panel.x, rowsTop, panel.width, viewportHeight};

    if (context.desc.interactionEnabled && maxScroll > 0.0F &&
        Contains(fullWidthViewport, context.desc.input.pointerPosition) &&
        std::fabs(context.desc.input.scrollDelta.y) > 0.0F) {
        scrollOffset = std::clamp(scrollOffset - context.desc.input.scrollDelta.y *
                                                     Scaled(context, kRowHeight) * 3.0F,
                                  0.0F, maxScroll);
    }
    const bool revealScrollbar = context.desc.interactionEnabled &&
                                 Contains(fullWidthViewport, context.desc.input.pointerPosition);
    const bool hasScrollbar = maxScroll > 0.0F && (scrollOffset > 0.01F || revealScrollbar);
    const float reserve = hasScrollbar ? Scaled(context, kScrollbarReserve) : 0.0F;
    const Rect viewport{panel.x, rowsTop, panel.width - reserve, viewportHeight};

    const bool offsetChanged = std::fabs(scrollOffset - context.desc.model.scrollOffset) > 0.01F;
    if (offsetChanged) {
        context.result.intents.emplace_back(
            EditorSetSceneHierarchyScrollIntent{.offset = scrollOffset});
    }

    dgui::DguiVec2 clipMax = Max(viewport);
    if (!hasScrollbar) {
        // Preserve the panel's inclusive right-edge rasterization while still clipping rows.
        clipMax.x += Scaled(context, 1.0F);
    }
    auto clip =
        context.canvas.BeginClipScope({.min = Min(viewport), .max = clipMax, .intersect = true});
    if (clip.IsErr()) {
        return Result<void>::Err(std::move(clip).TakeError());
    }
    auto activeClip = std::move(clip).Unwrap();
    float y = rowsTop - scrollOffset;
    for (const std::size_t rowIndex : projectedRows) {
        const Rect row{panel.x, y, viewport.width, Scaled(context, kRowHeight)};
        if (row.y + row.height > viewport.y && row.y < viewport.y + viewport.height) {
            auto drawn = DrawRow(context, row, context.desc.model.rows[rowIndex]);
            if (drawn.IsErr()) {
                return drawn;
            }
        }
        y += Scaled(context, kRowHeight);
    }
    auto closedClip = activeClip.End();
    if (closedClip.IsErr()) {
        return closedClip;
    }

    if (!hasScrollbar) {
        return Result<void>::Ok();
    }
    const Rect track{panel.x + panel.width - Scaled(context, 8.0F), rowsTop + Scaled(context, 4.0F),
                     Scaled(context, kScrollbarWidth),
                     std::max(0.0F, viewportHeight - Scaled(context, 8.0F))};
    const float thumbHeight =
        std::max(Scaled(context, 28.0F), track.height * viewportHeight / contentHeight);
    const float thumbTravel = std::max(0.0F, track.height - thumbHeight);
    const float thumbOffset = maxScroll > 0.0F ? thumbTravel * scrollOffset / maxScroll : 0.0F;
    const Rect thumb{track.x, track.y + thumbOffset, track.width, thumbHeight};
    auto trackDrawn =
        Fill(context, track, WithAlpha(context.desc.style.inset, 150), Scaled(context, 3.0F));
    if (trackDrawn.IsErr()) {
        return trackDrawn;
    }
    auto thumbInteraction = Hit(context, "editor.scene.hierarchy.scroll.thumb", thumb);
    if (thumbInteraction.IsErr()) {
        return Result<void>::Err(std::move(thumbInteraction).TakeError());
    }
    if (thumbInteraction.Unwrap().active && thumbTravel > 0.0F) {
        const float dragged =
            std::clamp(scrollOffset + context.desc.input.pointerDelta.y * maxScroll / thumbTravel,
                       0.0F, maxScroll);
        if (std::fabs(dragged - scrollOffset) > 0.01F) {
            context.result.intents.emplace_back(
                EditorSetSceneHierarchyScrollIntent{.offset = dragged});
        }
    }
    return Fill(context, thumb,
                thumbInteraction.Unwrap().hovered ? WithAlpha(context.desc.style.textMuted, 220)
                                                  : WithAlpha(context.desc.style.textMuted, 180),
                Scaled(context, 3.0F));
}

[[nodiscard]] auto IsFinitePoint(dgui::DguiVec2 point) noexcept -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

[[nodiscard]] auto IsValidFont(const ui_theme::UiFontBinding& font) noexcept -> bool {
    return font.handle.IsValid() && std::isfinite(font.sizePx) && font.sizePx > 0.0F;
}

[[nodiscard]] auto ContainsCaseInsensitive(std::string_view text, std::string_view filter) -> bool {
    if (filter.empty()) {
        return true;
    }
    return std::search(text.begin(), text.end(), filter.begin(), filter.end(),
                       [](char lhs, char rhs) {
                           return std::tolower(static_cast<unsigned char>(lhs)) ==
                                  std::tolower(static_cast<unsigned char>(rhs));
                       }) != text.end();
}

} // namespace

auto ValidateEditorSceneHierarchyModel(const EditorSceneHierarchyModel& model) -> Result<void> {
    if (!IsValidTab(model.activeTab)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene hierarchy active tab is outside the supported domain",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(model.scrollOffset) || model.scrollOffset < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene hierarchy scroll offset must be finite and non-negative",
                                 ErrorSubsystem::Editor);
    }

    if (!model.tabEnabled[TabIndex(model.activeTab)]) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene hierarchy active tab must be enabled",
                                 ErrorSubsystem::Editor);
    }
    std::unordered_set<EditorUiKey> keys;
    keys.reserve(model.rows.size());
    std::vector<std::size_t> ancestors;
    ancestors.reserve(model.rows.size());
    for (std::size_t index = 0; index < model.rows.size(); ++index) {
        const auto& row = model.rows[index];
        if (!row.key.IsValid() || row.label.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene hierarchy rows require UI keys and labels",
                                     ErrorSubsystem::Editor);
        }
        if (!IsValidKind(row.kind) || !KindAllowedForTab(model.activeTab, row.kind)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene hierarchy row kind does not belong to the active tab",
                                     ErrorSubsystem::Editor);
        }
        if (!keys.emplace(row.key).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene hierarchy row keys must be unique",
                                     ErrorSubsystem::Editor);
        }
        if (row.selected && !row.selectable) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene hierarchy cannot select a non-selectable row",
                                     ErrorSubsystem::Editor);
        }

        if (model.activeTab != EditorSceneHierarchyTab::Scene) {
            if (row.depth != 0 || row.expandable || row.expanded) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Layer and set rows must be flat and cannot carry expansion state",
                    ErrorSubsystem::Editor);
            }
            continue;
        }

        while (ancestors.size() > row.depth) {
            ancestors.pop_back();
        }
        if (ancestors.size() != row.depth) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene hierarchy row depth skips a parent level",
                                     ErrorSubsystem::Editor);
        }
        if (!row.expandable && row.expanded) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene hierarchy leaf rows cannot be expanded",
                                     ErrorSubsystem::Editor);
        }
        if (row.expandable) {
            ancestors.push_back(index);
        }
    }
    return Result<void>::Ok();
}

auto ProjectEditorSceneHierarchyRows(const EditorSceneHierarchyModel& model)
    -> Result<std::vector<std::size_t>> {
    auto valid = ValidateEditorSceneHierarchyModel(model);
    if (valid.IsErr()) {
        return Result<std::vector<std::size_t>>::Err(std::move(valid).TakeError());
    }

    std::vector<std::size_t> projected;
    projected.reserve(model.rows.size());
    if (model.filter.empty()) {
        std::size_t collapsedDepth = 0;
        bool insideCollapsedBranch = false;
        for (std::size_t index = 0; index < model.rows.size(); ++index) {
            const auto& row = model.rows[index];
            if (insideCollapsedBranch && row.depth > collapsedDepth) {
                continue;
            }
            insideCollapsedBranch = false;
            projected.push_back(index);
            if (row.expandable && !row.expanded) {
                insideCollapsedBranch = true;
                collapsedDepth = row.depth;
            }
        }
        return Result<std::vector<std::size_t>>::Ok(std::move(projected));
    }

    std::vector<bool> included(model.rows.size(), false);
    std::vector<std::size_t> ancestors;
    ancestors.reserve(model.rows.size());
    for (std::size_t index = 0; index < model.rows.size(); ++index) {
        const auto& row = model.rows[index];
        while (ancestors.size() > row.depth) {
            ancestors.pop_back();
        }
        if (ContainsCaseInsensitive(row.label, model.filter)) {
            included[index] = true;
            for (const std::size_t ancestor : ancestors) {
                included[ancestor] = true;
            }
        }
        if (row.expandable) {
            ancestors.push_back(index);
        }
    }
    for (std::size_t index = 0; index < included.size(); ++index) {
        if (included[index]) {
            projected.push_back(index);
        }
    }
    return Result<std::vector<std::size_t>>::Ok(std::move(projected));
}

auto DrawEditorSceneHierarchy(dgui::DguiCanvas& canvas, const dgui::DguiContext& dguiContext,
                              const EditorSceneHierarchyDesc& desc)
    -> Result<EditorSceneHierarchyResult> {
    auto validModel = ValidateEditorSceneHierarchyModel(desc.model);
    if (validModel.IsErr()) {
        return Result<EditorSceneHierarchyResult>::Err(std::move(validModel).TakeError());
    }
    const Rect panel = ToRect(desc.rect);
    if (!std::isfinite(panel.x) || !std::isfinite(panel.y) || !std::isfinite(panel.width) ||
        !std::isfinite(panel.height) || panel.width <= 48.0F || panel.height <= 59.0F ||
        !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F || !IsValidFont(desc.fonts.body) ||
        !IsValidFont(desc.fonts.annotation) || !IsFinitePoint(desc.input.pointerPosition) ||
        !IsFinitePoint(desc.input.pointerDelta) || !IsFinitePoint(desc.input.scrollDelta)) {
        return Result<EditorSceneHierarchyResult>::Err(
            ErrorCode::InvalidData, "Scene hierarchy surface description is invalid",
            ErrorSubsystem::Editor);
    }

    auto projected = ProjectEditorSceneHierarchyRows(desc.model);
    if (projected.IsErr()) {
        return Result<EditorSceneHierarchyResult>::Err(std::move(projected).TakeError());
    }
    DrawContext context{
        .canvas = canvas,
        .dguiContext = dguiContext,
        .desc = desc,
        .scale = desc.uiScale,
    };
    auto panelFill = Fill(context, panel, desc.style.panel, Scaled(context, kPanelRounding));
    if (panelFill.IsErr()) {
        return Result<EditorSceneHierarchyResult>::Err(std::move(panelFill).TakeError());
    }
    auto header = DrawHeader(context, panel);
    if (header.IsErr()) {
        return Result<EditorSceneHierarchyResult>::Err(std::move(header).TakeError());
    }
    auto search = DrawSearch(context, panel);
    if (search.IsErr()) {
        return Result<EditorSceneHierarchyResult>::Err(std::move(search).TakeError());
    }
    auto rows = DrawRows(context, panel, projected.Unwrap());
    if (rows.IsErr()) {
        return Result<EditorSceneHierarchyResult>::Err(std::move(rows).TakeError());
    }
    return Result<EditorSceneHierarchyResult>::Ok(std::move(context.result));
}

} // namespace duct::editor
