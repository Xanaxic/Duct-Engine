#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_row.h"
#include "engine/ui/editor_widgets/duct_scrollbar.h"
#include "engine/ui/editor_widgets/duct_search_field.h"
#include "engine/ui/editor_widgets/duct_tab.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor::hierarchy {

auto IconForKind(RowKind kind) noexcept -> ui_theme::EditorIconRole {
    switch (kind) {
    case RowKind::SceneRoot:
        return ui_theme::EditorIconRole::EditorSceneRoot;
    case RowKind::Collection:
        return ui_theme::EditorIconRole::EditorCollection;
    case RowKind::Object:
        return ui_theme::EditorIconRole::EditorObject;
    case RowKind::Geometry:
        return ui_theme::EditorIconRole::EditorGeometry;
    case RowKind::Prefab:
        return ui_theme::EditorIconRole::EditorPrefab;
    case RowKind::Light:
        return ui_theme::EditorIconRole::EditorLight;
    case RowKind::PointLight:
        return ui_theme::EditorIconRole::EditorPointLight;
    case RowKind::SpotLight:
        return ui_theme::EditorIconRole::EditorSpotLight;
    case RowKind::RectangleLight:
        return ui_theme::EditorIconRole::EditorAreaLight;
    case RowKind::ReflectionProbe:
        return ui_theme::EditorIconRole::EditorReflectionProbe;
    case RowKind::IrradianceVolume:
        return ui_theme::EditorIconRole::EditorIrradianceVolume;
    case RowKind::Camera:
        return ui_theme::EditorIconRole::EditorCamera;
    case RowKind::Environment:
        return ui_theme::EditorIconRole::EditorEnvironment;
    case RowKind::Layer:
        return ui_theme::EditorIconRole::EditorLayer;
    case RowKind::SelectionSet:
        return ui_theme::EditorIconRole::EditorSelectionSet;
    }
    return ui_theme::EditorIconRole::EditorObject;
}

auto IconForRow(const RowModel& row) noexcept -> ui_theme::EditorIconRole {
    return row.identityIcon ? *row.identityIcon : IconForKind(row.kind);
}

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
    const Desc& desc;
    DrawResult result;
    ui_runtime::LayoutScale scale;
};

constexpr float kHeaderHeight = 27.0F;
constexpr float kTabWidth = 62.0F;
constexpr float kTabAdvance = 64.0F;
constexpr float kSearchTop = 32.0F;
constexpr float kSearchHeight = 22.0F;
constexpr float kRowsTop = 59.0F;
constexpr float kRowHeight = 23.0F;
constexpr float kScrollbarReserve = 10.0F;

constexpr std::array<std::string_view, 3> kTabLabels{"Scene", "Layers", "Sets"};
constexpr std::array<std::string_view, 3> kSearchHints{"Filter scene...", "Filter layers...",
                                                       "Filter sets..."};
constexpr std::array<std::string_view, 3> kTabIds{
    "editor.scene.hierarchy.tab.scene",
    "editor.scene.hierarchy.tab.layers",
    "editor.scene.hierarchy.tab.sets",
};

[[nodiscard]] constexpr auto TabIndex(Tab tab) noexcept -> std::size_t {
    return static_cast<std::size_t>(tab);
}

[[nodiscard]] constexpr auto IsValidTab(Tab tab) noexcept -> bool {
    return TabIndex(tab) < kTabLabels.size();
}

[[nodiscard]] constexpr auto IsValidKind(RowKind kind) noexcept -> bool {
    return static_cast<std::size_t>(kind) <= static_cast<std::size_t>(RowKind::SelectionSet);
}

[[nodiscard]] constexpr auto KindAllowedForTab(Tab tab, RowKind kind) noexcept -> bool {
    switch (tab) {
    case Tab::Scene:
        return kind != RowKind::Layer && kind != RowKind::SelectionSet;
    case Tab::Layers:
        return kind == RowKind::Layer;
    case Tab::Sets:
        return kind == RowKind::SelectionSet;
    }
    return false;
}

[[nodiscard]] auto Min(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x, .y = rect.y};
}

[[nodiscard]] auto Max(const Rect& rect) noexcept -> dgui::Vec2 {
    return {.x = rect.x + rect.width, .y = rect.y + rect.height};
}

[[nodiscard]] auto ToRect(const dgui::Rect& rect) noexcept -> Rect {
    return {.x = rect.min.x,
            .y = rect.min.y,
            .width = rect.max.x - rect.min.x,
            .height = rect.max.y - rect.min.y};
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

[[nodiscard]] auto PanelRounding(const DrawContext& context) noexcept -> float {
    return context.dguiContext.Style().metrics.radiusSm;
}

[[nodiscard]] auto TextVerticalCenter(DrawContext& context, const ui_theme::FontBinding& font,
                                      const Rect& rect, std::string_view text, dgui::Color color,
                                      float leftInset) -> Result<void> {
    DUCT_TRY_ASSIGN(auto measured, context.canvas.MeasureText(font, text));
    return context.canvas.AddText(
        font,
        {.x = rect.x + Scaled(context, leftInset), .y = rect.y + (rect.height - measured.y) * 0.5F},
        color, text);
}

[[nodiscard]] auto Hit(DrawContext& context, std::string_view id, const Rect& rect,
                       bool enabled = true) -> Result<dgui::InteractionResult> {
    if (!context.desc.interactionEnabled || !enabled) {
        return Result<dgui::InteractionResult>::Ok({});
    }
    auto hit = context.canvas.HitTarget({.id = {.value = id}, .rect = ToDguiRect(rect)});
    if (hit.IsErr()) {
        return Result<dgui::InteractionResult>::Err(std::move(hit).TakeError());
    }
    return Result<dgui::InteractionResult>::Ok(hit.Unwrap());
}

[[nodiscard]] auto DrawHeader(DrawContext& context, const Rect& panel) -> Result<void> {
    const Rect header{panel.x, panel.y, panel.width, Scaled(context, kHeaderHeight)};
    auto background = Fill(context, header, context.desc.style.header, PanelRounding(context));
    if (background.IsErr()) {
        return background;
    }
    auto divider = editor_widgets::DrawHeaderDropShadow(
        context.dguiContext, context.canvas,
        {.headerRect = ToDguiRect(header), .scale = context.scale});
    if (divider.IsErr()) {
        return divider;
    }

    float x = panel.x;
    for (std::size_t index = 0; index < kTabLabels.size(); ++index) {
        const Rect tab{x, panel.y, Scaled(context, kTabWidth), Scaled(context, kHeaderHeight)};
        const bool active = index == TabIndex(context.desc.model.activeTab);
        DUCT_TRY_ASSIGN(auto drawn, editor_widgets::Tab(
                                        context.dguiContext, context.canvas,
                                        editor_widgets::TabDesc{
                                            .id = {.value = kTabIds[index]},
                                            .rect = ToDguiRect(tab),
                                            .label = kTabLabels[index],
                                            .kind = editor_widgets::TabKind::Basic,
                                            .fontRole = ui_theme::FontRole::Annotation,
                                            .selected = active,
                                            .disabled = !context.desc.model.tabEnabled[index],
                                            .interactionEnabled = context.desc.interactionEnabled,
                                            .scale = context.scale,
                                        }));
        if (drawn.interaction.pressed && index != TabIndex(context.desc.model.activeTab)) {
            context.result.intents.emplace_back(SelectTabIntent{
                .tab = static_cast<Tab>(index),
            });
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
    std::string filter{context.desc.model.filter};
    auto field = editor_widgets::SearchField(
        context.dguiContext, context.canvas,
        {.id = {.value = "editor.scene.hierarchy.filter"},
         .rect = ToDguiRect(search),
         .kind = editor_widgets::SearchFieldKind::Hierarchy,
         .placeholder = kSearchHints[TabIndex(context.desc.model.activeTab)],
         .value = &filter,
         .font = ui_theme::FontRole::Body,
         .scale = context.scale});
    if (field.IsErr()) {
        return Result<void>::Err(std::move(field).TakeError());
    }
    if (context.desc.interactionEnabled && field.Unwrap().input.edited) {
        context.result.intents.emplace_back(SetFilterIntent{.filter = std::move(filter)});
    }
    return context.canvas.AddIcon(
        ui_theme::EditorIconRole::EditorVisibility,
        {.x = panel.x + panel.width - Scaled(context, 24.0F),
         .y = panel.y + Scaled(context, 36.0F)},
        {.x = panel.x + panel.width - Scaled(context, 9.0F), .y = panel.y + Scaled(context, 51.0F)},
        context.desc.style.textMuted);
}

[[nodiscard]] auto DrawRow(DrawContext& context, const Rect& rowRect, const RowModel& row)
    -> Result<void> {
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

    auto rowDrawn =
        editor_widgets::Row(context.dguiContext, context.canvas,
                            {.id = {.value = rowId},
                             .rect = ToDguiRect(rowRect),
                             .primaryActionRect = ToDguiRect(rowContent),
                             .kind = editor_widgets::RowKind::Tree,
                             .selected = row.selected,
                             .disabled = !row.selectable && !row.expandable,
                             .interactionEnabled = context.desc.interactionEnabled && !row.editing,
                             .scale = context.scale});
    if (rowDrawn.IsErr()) {
        return Result<void>::Err(std::move(rowDrawn).TakeError());
    }
    auto eyeInteraction = Hit(context, eyeId, eyeRect, row.visibilityActionEnabled);
    if (eyeInteraction.IsErr()) {
        return Result<void>::Err(std::move(eyeInteraction).TakeError());
    }
    auto lockInteraction = Hit(context, lockId, lockRect, row.lockActionEnabled);
    if (lockInteraction.IsErr()) {
        return Result<void>::Err(std::move(lockInteraction).TakeError());
    }

    const auto& rowInteraction = rowDrawn.Unwrap().interaction;
    if (row.selectable && rowInteraction.contextPressed) {
        context.result.intents.emplace_back(OpenRowContextMenuIntent{
            .key = row.key, .position = context.desc.input.pointerPosition});
    }
    const bool chevronClicked = row.expandable && rowInteraction.pressed &&
                                Contains(chevronRect, context.desc.input.pointerPosition);
    if (chevronClicked || (row.expandable && rowInteraction.doublePressed)) {
        context.result.intents.emplace_back(SetRowExpandedIntent{
            .key = row.key,
            .expanded = !row.expanded,
        });
    } else if (row.selectable && rowInteraction.pressed) {
        context.result.intents.emplace_back(SelectRowIntent{
            .key = row.key,
            .ctrl = context.desc.input.ctrlDown,
            .shift = context.desc.input.shiftDown,
        });
    }
    if (eyeInteraction.Unwrap().pressed) {
        context.result.intents.emplace_back(SetRowVisibleIntent{
            .key = row.key,
            .visible = !row.visible,
        });
    }
    if (lockInteraction.Unwrap().pressed) {
        context.result.intents.emplace_back(SetRowLockedIntent{
            .key = row.key,
            .locked = !row.locked,
        });
    }

    const bool hidden = !row.visible;

    const dgui::Color hiddenContent = dgui::WithAlpha(context.desc.style.textMuted, 160);
    if (row.expandable) {
        auto chevron = context.canvas.AddIcon(
            row.expanded ? ui_theme::EditorIconRole::EditorChevronDown
                         : ui_theme::EditorIconRole::EditorChevronRight,
            Min(chevronRect), Max(chevronRect), context.desc.style.textMuted);
        if (chevron.IsErr()) {
            return chevron;
        }
    }
    const Rect iconRect{rowRect.x + indent + Scaled(context, 15.0F),
                        rowRect.y + Scaled(context, 4.0F), Scaled(context, 15.0F),
                        Scaled(context, 15.0F)};
    const dgui::Color rowForeground =
        row.selected ? context.desc.style.text : context.desc.style.textSecondary;
    using Role = ui_theme::EditorIconRole;
    const auto identity = IconForRow(row);
    dgui::Color iconTint = rowForeground;
    // Type colors belong to data identities, not pane tabs or action buttons.
    switch (identity) {
    case Role::EditorSceneRoot:
        iconTint = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(168, 201, 232));
        break;
    case Role::EditorCollection:
        iconTint = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(163, 206, 196));
        break;
    case Role::EditorPrefab:
        iconTint = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(189, 179, 228));
        break;
    case Role::EditorLight:
    case Role::EditorPointLight:
    case Role::EditorSpotLight:
    case Role::EditorAreaLight:
        iconTint = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(0xD8, 0xBB, 0x7D));
        break;
    case Role::EditorEnvironment:
    case Role::EditorAmbience:
        iconTint = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(0x80, 0xB9, 0xB6));
        break;
    case Role::EditorReflectionProbe:
    case Role::EditorIrradianceVolume:
        iconTint = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(0x9F, 0xAA, 0xD4));
        break;
    case Role::EditorCamera:
    case Role::EditorHudAnchor:
        iconTint = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(0xC7, 0xA4, 0xBE));
        break;
    case Role::EditorPlayerStart:
        iconTint = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(0xD9, 0x86, 0x83));
        break;
    default:
        break;
    }
    if (hidden) {
        iconTint = dgui::WithAlpha(iconTint, 160);
    }
    auto icon = context.canvas.AddIcon(identity, Min(iconRect), Max(iconRect), iconTint);
    if (icon.IsErr()) {
        return icon;
    }
    auto label = Result<void>::Ok();
    if (row.editing) {
        const float labelX = rowRect.x + indent + Scaled(context, 35.0F);
        const dgui::Rect inputRect{{labelX, rowRect.y},
                                   {rowContent.x + rowContent.width, rowRect.y + rowRect.height}};
        const auto textRect =
            dgui::AlignInRect(inputRect, {inputRect.Width(), context.desc.fonts.body.sizePx},
                              dgui::Align::Start, dgui::Align::Center);
        DUCT_TRY(dgui::SetCursorScreenPosition(context.dguiContext, inputRect.min));
        DUCT_TRY_ASSIGN(auto inputStyle,
                        dgui::StyleScope::Begin(
                            context.dguiContext,
                            {.preset = dgui::StylePreset::TransparentInput,
                             .padding = {0.0F, std::max(0.0F, textRect.min.y - inputRect.min.y)},
                             .secondColor = rowForeground,
                             .thirdColor = context.desc.style.textMuted}));
        std::string draft{row.editingName};
        const std::string fieldId = "editor.scene.hierarchy.rename." + key;
        DUCT_TRY_ASSIGN(auto field, dgui::TextInput(context.dguiContext,
                                                    dgui::DynamicTextInputDesc{
                                                        .id = {.value = fieldId},
                                                        .value = &draft,
                                                        .font = context.desc.fonts.body,
                                                        .width = std::max(0.0F, inputRect.Width()),
                                                        .focus = row.editingFocus,
                                                        .selectAll = row.editingFocus}));
        DUCT_TRY(inputStyle.End());
        if (field.edited && draft != row.editingName) {
            context.result.intents.emplace_back(SetRenameDraftIntent{.name = draft});
        }
        DUCT_TRY_ASSIGN(auto escape,
                        dgui::ConsumeItemKey(context.dguiContext, dgui::Key::Escape, false));
        if (escape.pressed) {
            context.result.intents.emplace_back(CancelRenameIntent{});
        } else if (field.deactivated) {
            context.result.intents.emplace_back(CommitRenameIntent{});
        }
    } else {
        label = TextVerticalCenter(context, context.desc.fonts.body, rowRect, row.label,
                                   rowForeground, (indent / context.scale.Value()) + 35.0F);
    }
    if (label.IsErr()) {
        return label;
    }
    auto eye = context.canvas.AddIcon(
        row.visible ? ui_theme::EditorIconRole::EditorVisibility
                    : ui_theme::EditorIconRole::EditorVisibilityOff,
        Min(eyeRect), Max(eyeRect),
        !row.visibilityActionEnabled ? dgui::WithAlpha(context.desc.style.textMuted, 48)
        : row.visible
            ? (eyeInteraction.Unwrap().hovered ? context.desc.style.text
                                               : context.desc.style.textMuted)
            : (eyeInteraction.Unwrap().hovered ? context.desc.style.textSecondary : hiddenContent));
    if (eye.IsErr()) {
        return eye;
    }
    return context.canvas.AddIcon(
        row.locked ? ui_theme::EditorIconRole::EditorLock : ui_theme::EditorIconRole::EditorUnlock,
        Min(lockRect), Max(lockRect),
        !row.lockActionEnabled ? dgui::WithAlpha(context.desc.style.textMuted, 48)
        : row.locked ? (lockInteraction.Unwrap().hovered ? context.desc.style.text
                                                         : context.desc.style.textSecondary)
                     : (lockInteraction.Unwrap().hovered
                            ? context.desc.style.textSecondary
                            : dgui::WithAlpha(context.desc.style.textMuted, 72)));
}

[[nodiscard]] auto DrawRows(DrawContext& context, const Rect& panel,
                            std::span<const std::size_t> projectedRows) -> Result<void> {
    const float rowsTop = panel.y + Scaled(context, kRowsTop);
    const float viewportHeight = std::max(0.0F, panel.y + panel.height - rowsTop);
    const float contentHeight =
        static_cast<float>(projectedRows.size()) * Scaled(context, kRowHeight);
    const float maxScroll = std::max(0.0F, contentHeight - viewportHeight);
    float scrollOffset = std::clamp(context.desc.model.scrollOffset, 0.0F, maxScroll);
    for (std::size_t position = 0; position < projectedRows.size(); ++position) {
        if (!context.desc.model.rows[projectedRows[position]].editingFocus) {
            continue;
        }
        const float rowTop = static_cast<float>(position) * Scaled(context, kRowHeight);
        const float rowBottom = rowTop + Scaled(context, kRowHeight);
        if (rowTop < scrollOffset) {
            scrollOffset = rowTop;
        } else if (rowBottom > scrollOffset + viewportHeight) {
            scrollOffset = rowBottom - viewportHeight;
        }
        break;
    }
    const Rect fullWidthViewport{panel.x, rowsTop, panel.width, viewportHeight};

    if (context.desc.interactionEnabled && maxScroll > 0.0F &&
        Contains(fullWidthViewport, context.desc.input.pointerPosition) &&
        std::fabs(context.desc.input.scrollDelta.y) > 0.0F) {
        scrollOffset = std::clamp(scrollOffset - context.desc.input.scrollDelta.y *
                                                     Scaled(context, kRowHeight) * 3.0F,
                                  0.0F, maxScroll);
    }
    const bool revealScrollbar = context.desc.interactionEnabled &&
                                 context.desc.input.pointerHoverAllowed &&
                                 Contains(fullWidthViewport, context.desc.input.pointerPosition);
    const bool hasScrollbar = maxScroll > 0.0F && (scrollOffset > 0.01F || revealScrollbar);
    const float reserve = hasScrollbar ? Scaled(context, kScrollbarReserve) : 0.0F;
    const Rect viewport{panel.x, rowsTop, panel.width - reserve, viewportHeight};
    if (viewport.width <= 0.0F || viewport.height <= 0.0F) {
        return Result<void>::Ok();
    }

    const bool offsetChanged = std::fabs(scrollOffset - context.desc.model.scrollOffset) > 0.01F;
    if (offsetChanged) {
        context.result.intents.emplace_back(SetScrollIntent{.offset = scrollOffset});
    }

    dgui::Vec2 clipMax = Max(viewport);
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
    if (y < viewport.y + viewport.height) {
        DUCT_TRY_ASSIGN(
            auto empty,
            context.canvas.HitTarget(
                {.id = {.value = "editor.scene.hierarchy.empty"},
                 .rect = ToDguiRect({viewport.x, std::max(y, viewport.y), viewport.width,
                                     viewport.y + viewport.height - std::max(y, viewport.y)}),
                 .disabled = !context.desc.interactionEnabled}));
        if (empty.contextPressed)
            context.result.intents.emplace_back(
                OpenEmptyContextMenuIntent{.position = context.desc.input.pointerPosition});
    }
    auto closedClip = activeClip.End();
    if (closedClip.IsErr()) {
        return closedClip;
    }

    if (!hasScrollbar) {
        return Result<void>::Ok();
    }
    const Rect scrollbarGutter{panel.x + panel.width - reserve, rowsTop, reserve, viewportHeight};
    if (scrollbarGutter.width <= 0.0F || scrollbarGutter.height <= 0.0F) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto scrollbar, editor_widgets::Scrollbar(
                                        context.dguiContext, context.canvas,
                                        {.id = {.value = "editor.scene.hierarchy.scrollbar"},
                                         .rect = ToDguiRect(scrollbarGutter),
                                         .kind = editor_widgets::ScrollbarKind::Hierarchy,
                                         .contentHeight = contentHeight,
                                         .offset = scrollOffset,
                                         .dragDeltaY = context.desc.input.pointerDelta.y,
                                         .scale = context.scale,
                                         .interactionEnabled = context.desc.interactionEnabled}));
    if (scrollbar.offsetChanged) {
        context.result.intents.emplace_back(SetScrollIntent{.offset = scrollbar.offset});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto IsFinitePoint(dgui::Vec2 point) noexcept -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y);
}

[[nodiscard]] auto IsValidFont(const ui_theme::FontBinding& font) noexcept -> bool {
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

auto ValidateModel(const Model& model) -> Result<void> {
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
    std::unordered_set<UiKey> keys;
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
        if (model.activeTab != Tab::Scene) {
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

auto ProjectRows(const Model& model) -> Result<std::vector<std::size_t>> {
    DUCT_TRY(ValidateModel(model));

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

auto Draw(dgui::Canvas& canvas, const dgui::Context& dguiContext, const Desc& desc)
    -> Result<DrawResult> {
    DUCT_TRY_ASSIGN(auto layoutScale, dguiContext.LayoutScale());
    DUCT_TRY(ValidateModel(desc.model));
    const Rect panel = ToRect(desc.rect);
    if (!dgui::IsFiniteRect(desc.rect) || desc.rect.Width() < 0.0F || desc.rect.Height() < 0.0F ||
        !IsValidFont(desc.fonts.body) || !IsValidFont(desc.fonts.annotation) ||
        !IsFinitePoint(desc.input.pointerPosition) || !IsFinitePoint(desc.input.pointerDelta) ||
        !IsFinitePoint(desc.input.scrollDelta)) {
        return Result<DrawResult>::Err(ErrorCode::InvalidData,
                                       "Scene hierarchy surface description is invalid",
                                       ErrorSubsystem::Editor);
    }
    if (panel.width <= 48.0F || panel.height <= 59.0F) {
        return Result<DrawResult>::Ok({});
    }

    auto projected = ProjectRows(desc.model);
    if (projected.IsErr()) {
        return Result<DrawResult>::Err(std::move(projected).TakeError());
    }
    DrawContext context{
        .canvas = canvas,
        .dguiContext = dguiContext,
        .desc = desc,
        .result = {},
        .scale = layoutScale,
    };
    DUCT_TRY(Fill(context, panel, desc.style.panel, PanelRounding(context)));
    DUCT_TRY(DrawHeader(context, panel));
    DUCT_TRY(DrawSearch(context, panel));
    DUCT_TRY(DrawRows(context, panel, projected.Unwrap()));
    return Result<DrawResult>::Ok(std::move(context.result));
}

} // namespace duct::editor::hierarchy
