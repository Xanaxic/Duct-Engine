#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_command_menu.h"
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
    case RowKind::Ocean:
        return ui_theme::EditorIconRole::EditorOcean;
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
    GestureState& gesture;
    bool suppressContext = false;
    bool searchActive = false;
    std::optional<dgui::Vec2> groupMenuAt{};
    std::optional<Rect> paletteAnchor{};
};

constexpr float kHeaderHeight = 27.0F;
constexpr float kTabWidth = 62.0F;
constexpr float kTabAdvance = 64.0F;
constexpr float kSearchTop = 32.0F;
constexpr float kSearchHeight = 22.0F;
constexpr float kRowsTop = 59.0F;
constexpr float kRowHeight = 23.0F;
constexpr float kScrollbarReserve = 8.0F;
constexpr float kSelectionBarHeight = 22.0F;
constexpr float kGroupActionWidth = 19.0F;
using Phase = GestureState::Phase;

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
        return kind != RowKind::SceneRoot && kind != RowKind::SelectionSet;
    case Tab::Sets:
        return kind != RowKind::SceneRoot && kind != RowKind::Layer;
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

    const Rect options{panel.x + panel.width - Scaled(context, 26.0F),
                       panel.y + Scaled(context, 2.5F), Scaled(context, 22.0F),
                       Scaled(context, 22.0F)};
    DUCT_TRY_ASSIGN(auto hover, Hit(context, "editor.scene.hierarchy.options", options));
    if (hover.hovered)
        DUCT_TRY(Fill(context, options, context.desc.style.raisedHover, Scaled(context, 3.0F)));
    const float inset = Scaled(context, 4.5F);
    DUCT_TRY(context.canvas.AddIcon(
        ui_theme::EditorIconRole::EditorMore, {options.x + inset, options.y + inset},
        {Max(options).x - inset, Max(options).y - inset},
        hover.hovered ? context.desc.style.text : context.desc.style.textMuted));
    using Item = editor_widgets::CommandMenuItem;
    const auto sort = context.desc.model.sort;
    const auto rows = context.desc.model.rows;
    const bool hasHidden = std::ranges::any_of(rows, &RowModel::locallyHidden);
    const bool hasLocks = std::ranges::any_of(
        rows, [](const auto& row) { return row.locked && !row.inheritedLocked; });
    const std::array sceneItems{
        Item{.id = "expand", .label = "Expand All"},
        Item{.id = "collapse", .label = "Collapse All"},
        Item{.kind = editor_widgets::CommandMenuItemKind::Separator},
        Item{.id = "show", .label = "Unhide All", .disabled = !hasHidden},
        Item{.id = "unlock", .label = "Unlock All", .disabled = !hasLocks},
        Item{.kind = editor_widgets::CommandMenuItemKind::Separator},
        Item{.id = "manual", .label = "Sort: Manual Order", .checked = sort == Sort::Manual},
        Item{.id = "name", .label = "Sort: Name (A-Z)", .checked = sort == Sort::Name},
        Item{.id = "type", .label = "Sort: Type", .checked = sort == Sort::Type},
    };
    const std::array layerItems{
        sceneItems[0],
        sceneItems[1],
        Item{.kind = editor_widgets::CommandMenuItemKind::Separator},
        Item{.id = "show",
             .label = "Unhide All Layers",
             .disabled = !std::ranges::any_of(
                 rows, [](const auto& row) { return row.group && !row.visible; })},
        Item{.id = "unlock",
             .label = "Unlock All Layers",
             .disabled = !std::ranges::any_of(
                 rows, [](const auto& row) { return row.group && row.locked; })},
        Item{.id = "new", .label = "New Layer"},
    };
    const std::array setItems{sceneItems[0], sceneItems[1], Item{.id = "new", .label = "New Set"}};
    const std::span<const Item> items =
        context.desc.model.activeTab == Tab::Layers ? std::span<const Item>{layerItems}
        : context.desc.model.activeTab == Tab::Sets ? std::span<const Item>{setItems}
                                                    : std::span<const Item>{sceneItems};
    DUCT_TRY_ASSIGN(auto menu, editor_widgets::CommandMenu(
                                   context.dguiContext, context.canvas,
                                   {
                                       .popupId = "editor.scene.hierarchy.options.popup",
                                       .origin = {options.x, Max(options).y},
                                       .items = items,
                                       .openRequested = hover.pressed,
                                       .interactionEnabled = context.desc.interactionEnabled,
                                   }));
    if (auto id = menu.activatedId) {
        if (*id == "new") {
            context.result.intents.emplace_back(NewGroupIntent{});
        } else if (*id == "expand" || *id == "collapse") {
            context.result.intents.emplace_back(ExpandAllIntent{.expanded = *id == "expand"});
        } else if (*id == "show" || *id == "unlock") {
            context.result.intents.emplace_back(ClearFlagsIntent{.visibility = *id == "show"});
        } else {
            context.result.intents.emplace_back(SetSortIntent{.sort = *id == "name" ? Sort::Name
                                                                      : *id == "type"
                                                                          ? Sort::Type
                                                                          : Sort::Manual});
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawSearch(DrawContext& context, const Rect& panel, bool focus) -> Result<void> {
    const Rect search{panel.x + Scaled(context, 7.0F), panel.y + Scaled(context, kSearchTop),
                      panel.width - Scaled(context, 36.0F), Scaled(context, kSearchHeight)};
    std::string filter{context.desc.model.filter};
    const bool hasFilter = !filter.empty();
    const float clearWidth = hasFilter ? Scaled(context, 18.0F) : 0.0F;
    auto field = editor_widgets::SearchField(
        context.dguiContext, context.canvas,
        {.id = {.value = "editor.scene.hierarchy.filter"},
         .rect = ToDguiRect(search),
         .kind = editor_widgets::SearchFieldKind::Hierarchy,
         .placeholder = kSearchHints[TabIndex(context.desc.model.activeTab)],
         .value = &filter,
         .font = ui_theme::FontRole::Body,
         .scale = context.scale,
         .trailingWidth = clearWidth,
         .focus = focus});
    if (field.IsErr()) {
        return Result<void>::Err(std::move(field).TakeError());
    }
    const auto& input = field.Unwrap().input;
    context.searchActive = focus || input.active;
    if (context.desc.interactionEnabled) {
        bool clear = false;
        if (hasFilter) {
            DUCT_TRY_ASSIGN(auto escape,
                            dgui::ConsumeItemKey(context.dguiContext, dgui::Key::Escape, false));
            const Rect button{Max(search).x - clearWidth, search.y, clearWidth, search.height};
            DUCT_TRY_ASSIGN(auto hit, Hit(context, "editor.scene.hierarchy.filter.clear", button));
            const auto& style = context.desc.style;
            if (hit.hovered) {
                const float inset = Scaled(context, 1.0F);
                DUCT_TRY(
                    Fill(context,
                         {button.x, button.y + inset, button.width, button.height - 2.0F * inset},
                         style.raisedHover, Scaled(context, 3.0F)));
            }
            const float half = Scaled(context, 5.0F);
            const dgui::Vec2 center{button.x + button.width * 0.5F,
                                    button.y + button.height * 0.5F};
            DUCT_TRY(context.canvas.AddIcon(
                ui_theme::EditorIconRole::ChromeClose, {center.x - half, center.y - half},
                {center.x + half, center.y + half}, hit.hovered ? style.text : style.textMuted));
            clear = escape.pressed || hit.pressed;
        }
        if (clear || input.edited) {
            context.result.intents.emplace_back(
                SetFilterIntent{.filter = clear ? std::string{} : std::move(filter)});
        }
    }
    const Rect filterRect{panel.x + panel.width - Scaled(context, 29.0F), search.y,
                          Scaled(context, 22.0F), search.height};
    if (context.desc.model.activeTab != Tab::Scene) {
        DUCT_TRY_ASSIGN(auto add, Hit(context, "editor.scene.hierarchy.group.new", filterRect));
        if (add.hovered)
            DUCT_TRY(
                Fill(context, filterRect, context.desc.style.raisedHover, Scaled(context, 3.0F)));
        const float inset = Scaled(context, 4.5F);
        DUCT_TRY(context.canvas.AddIcon(
            ui_theme::EditorIconRole::EditorAssetAdd, {filterRect.x + inset, filterRect.y + inset},
            {Max(filterRect).x - inset, Max(filterRect).y - inset},
            add.hovered ? context.desc.style.text : context.desc.style.textSecondary));
        if (add.pressed)
            context.result.intents.emplace_back(NewGroupIntent{});
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto hit, Hit(context, "editor.scene.hierarchy.filter.mode", filterRect));
    const auto filterMode = context.desc.model.filterMode;
    const bool active = filterMode != FilterMode::All;
    if (hit.hovered || active) {
        DUCT_TRY(Fill(context, filterRect,
                      active ? dgui::WithAlpha(context.desc.style.accent, 51)
                             : context.desc.style.raisedHover,
                      Scaled(context, 3.0F)));
    }
    const float inset = Scaled(context, 4.0F);
    DUCT_TRY(context.canvas.AddIcon(
        ui_theme::EditorIconRole::EditorVisibility, {filterRect.x + inset, filterRect.y + inset},
        {Max(filterRect).x - inset, Max(filterRect).y - inset},
        active ? context.desc.style.accent : context.desc.style.textMuted));
    using Item = editor_widgets::CommandMenuItem;
    const auto rows = context.desc.model.rows;
    const bool hidden = std::ranges::any_of(rows, &RowModel::locallyHidden);
    const bool locked = std::ranges::any_of(rows, &RowModel::locked);
    if (hidden || locked) {
        DUCT_TRY_ASSIGN(auto warning,
                        context.dguiContext.ResolveColor(ui_theme::ColorRole::Warning));
        DUCT_TRY(context.canvas.AddCircleFilled(
            {Max(filterRect).x - Scaled(context, 4), filterRect.y + Scaled(context, 4)},
            Scaled(context, 2), warning));
    }
    const std::array items{
        Item{.id = "all", .label = "All Objects", .checked = filterMode == FilterMode::All},
        Item{.id = "hidden", .label = "Hidden Only", .checked = filterMode == FilterMode::Hidden},
        Item{.id = "locked", .label = "Locked Only", .checked = filterMode == FilterMode::Locked},
        Item{.kind = editor_widgets::CommandMenuItemKind::Separator},
        Item{.id = "show", .label = "Unhide All", .disabled = !hidden},
        Item{.id = "unlock", .label = "Unlock All", .disabled = !locked},
    };
    DUCT_TRY_ASSIGN(auto menu, editor_widgets::CommandMenu(
                                   context.dguiContext, context.canvas,
                                   {
                                       .popupId = "editor.scene.hierarchy.filter.popup",
                                       .origin = {filterRect.x, Max(filterRect).y},
                                       .items = items,
                                       .openRequested = hit.pressed,
                                       .interactionEnabled = context.desc.interactionEnabled,
                                   }));
    if (auto id = menu.activatedId) {
        if (*id == "show" || *id == "unlock") {
            context.result.intents.emplace_back(ClearFlagsIntent{.visibility = *id == "show"});
        } else {
            context.result.intents.emplace_back(
                SetFilterModeIntent{.mode = *id == "hidden"   ? FilterMode::Hidden
                                            : *id == "locked" ? FilterMode::Locked
                                                              : FilterMode::All});
        }
    }
    return Result<void>::Ok();
}

auto Ref(const RowModel& row) -> RowRef {
    return {row.key, row.entity};
}

[[nodiscard]] auto IsFiltering(const Model& model) noexcept -> bool {
    return !model.filter.empty() || model.filterMode != FilterMode::All;
}

[[nodiscard]] auto IsExpanded(const Model& model, const RowModel& row) noexcept -> bool {
    return row.expandable && (IsFiltering(model) ? !row.filterCollapsed : row.expanded);
}

auto FindRow(std::span<const RowModel> rows, RowRef ref) -> std::optional<std::size_t> {
    const auto found = std::ranges::find_if(rows, [&](const auto& row) { return Ref(row) == ref; });
    if (found == rows.end())
        return std::nullopt;
    return static_cast<std::size_t>(found - rows.begin());
}

auto SubtreeEnd(std::span<const RowModel> rows, std::size_t index) -> std::size_t {
    const auto depth = rows[index].depth;
    std::size_t end = index + 1;
    while (end < rows.size() && rows[end].depth > depth)
        ++end;
    return end;
}

auto ParentRow(std::span<const RowModel> rows, std::size_t index) -> std::size_t {
    const auto depth = rows[index].depth;
    while (index > 0 && rows[--index].depth >= depth) {
    }
    return index;
}

auto StartDrag(DrawContext& context) -> bool {
    auto& gesture = context.gesture;
    const auto rows = context.desc.model.rows;
    const auto lead = FindRow(rows, gesture.lead);
    if (!lead)
        return false;
    if (context.desc.model.activeTab != Tab::Scene) {
        gesture.sources.push_back(gesture.lead);
        if (!rows[*lead].group && !gesture.selectedOnPress) {
            std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> included;
            included.insert(gesture.lead.entity);
            for (const auto& row : rows) {
                if (row.selectable && row.selected && included.insert(row.entity).second)
                    gesture.sources.push_back(Ref(row));
            }
        }
        gesture.phase = Phase::Drag;
        return true;
    }
    for (std::size_t index = 0; index < rows.size();) {
        const auto& row = rows[index];
        if (row.selectable && (gesture.selectedOnPress ? index == *lead : row.selected)) {
            gesture.sources.push_back(Ref(row));
            index = SubtreeEnd(rows, index);
        } else {
            ++index;
        }
    }
    if (gesture.sources.empty())
        return false;
    gesture.phase = Phase::Drag;
    return true;
}

struct Drop {
    MoveRowsIntent move;
    Rect rect;
    bool inside = false;
    float lineY = 0.0F;
    std::size_t lineDepth = 0;
    UiKey dwell{};
    UiKey target{};
    std::optional<ReorderGroupIntent> groupOrder{};
};

struct DropTarget {
    std::optional<Drop> placement;
    UiKey blockedKey{};
};

auto BranchInsertionLine(DrawContext& context, std::span<const std::size_t> projected,
                         std::size_t target, float start, bool before) -> float {
    const auto rows = context.desc.model.rows;
    const auto edge = before ? target : SubtreeEnd(rows, target);
    const auto boundary = std::ranges::lower_bound(projected, edge) - projected.begin();
    return start + static_cast<float>(boundary) * Scaled(context, kRowHeight) -
           (before ? 0.0F : Scaled(context, 2.0F));
}

auto ClassifyGroupOrder(DrawContext& context, std::span<const std::size_t> projected,
                        std::size_t hit, float withinRow, float start, std::size_t source)
    -> DropTarget {
    const auto rows = context.desc.model.rows;
    if (IsFiltering(context.desc.model))
        return {};
    // Use the midpoint of a title row for before/after. The lower edge of a member also
    // puts the group after that whole branch, never into the branch.
    const bool before = rows[hit].group && withinRow < .5F;
    const auto target = rows[hit].group ? hit : ParentRow(rows, hit);
    if (target == source || (before && target == 0 && context.desc.model.activeTab == Tab::Layers))
        return {};

    std::size_t sourceSlot = 0, destination = 0;
    for (std::size_t group = 0; group < rows.size(); group = SubtreeEnd(rows, group)) {
        if (group < source)
            ++sourceSlot;
        if (group != source && (group < target || (group == target && !before)))
            ++destination;
    }
    if (sourceSlot == destination)
        return {};

    return {.placement = Drop{
                .lineY = BranchInsertionLine(context, projected, target, start, before),
                .target = rows[target].key,
                .groupOrder = ReorderGroupIntent{.key = rows[source].key, .index = destination}}};
}

auto ClassifyDrop(DrawContext& context, const Rect& viewport, float start,
                  std::span<const std::size_t> projected) -> DropTarget {
    const auto rows = context.desc.model.rows;
    if (context.desc.model.activeTab != Tab::Scene) {
        const auto pointer = context.desc.input.pointerPosition;
        if (!context.desc.input.pointerHoverAllowed || !Contains(viewport, pointer))
            return {};
        const float local = std::max(0.0F, (pointer.y - start) / Scaled(context, kRowHeight));
        const auto index = static_cast<std::size_t>(local);
        const auto lead = FindRow(rows, context.gesture.lead);
        if (!lead || projected.empty())
            return {};
        if (rows[*lead].group) {
            if (index >= projected.size())
                return ClassifyGroupOrder(context, projected, projected.back(), 1.0F, start, *lead);
            return ClassifyGroupOrder(context, projected, projected[index],
                                      local - static_cast<float>(index), start, *lead);
        }
        if (index >= projected.size())
            return {};
        const auto& row = rows[projected[index]];
        const auto target = row.group ? row.key : row.groupKey;
        const auto belongs = [&](const RowRef& source) {
            return std::ranges::any_of(rows, [&](const RowModel& candidate) {
                return candidate.groupKey == target &&
                       (source.entity.IsNull() ? candidate.key == source.key
                                               : candidate.entity == source.entity);
            });
        };
        Drop drop{.inside = true, .target = target};
        for (const auto source : context.gesture.sources) {
            if (!FindRow(rows, source))
                return {};
            if (!belongs(source))
                drop.move.sources.push_back(source.key);
        }
        return drop.move.sources.empty() ? DropTarget{} : DropTarget{.placement = std::move(drop)};
    }
    for (const auto source : context.gesture.sources) {
        const auto index = FindRow(rows, source);
        if (!index)
            return {};
        if (rows[*index].locked)
            return {.blockedKey = source.key};
    }
    const auto pointer = context.desc.input.pointerPosition;
    if (rows.empty() || !context.desc.input.pointerHoverAllowed || !Contains(viewport, pointer)) {
        return {};
    }
    const float rowHeight = Scaled(context, kRowHeight);
    const float local = (pointer.y - start) / rowHeight;
    const auto pos = static_cast<std::size_t>(std::max(local, 0.0F));
    const bool tail = pos >= projected.size();
    const bool reparentOnly = !context.desc.model.filter.empty() ||
                              context.desc.model.filterMode != FilterMode::All ||
                              context.desc.model.sort != Sort::Manual;
    std::size_t parent = 0;
    std::optional<std::size_t> anchor;
    bool afterAnchor = false;
    Drop drop{};
    drop.rect = {viewport.x, start + static_cast<float>(pos) * rowHeight, viewport.width,
                 rowHeight};
    if (tail) {
        if (reparentOnly)
            return {};
        drop.lineY = start + static_cast<float>(projected.size()) * rowHeight;
        drop.lineDepth = 1;
    } else {
        const auto target = projected[pos];
        const auto& row = rows[target];
        drop.target = row.key;
        const float y = (pointer.y - drop.rect.y) / context.scale.Value();
        if (target == 0) {
            if (y < 6.0F || (reparentOnly && y >= 17.0F))
                return {};
            drop.inside = true;
        } else if (y >= 6.0F && y < 17.0F) {
            drop.inside = true;
            parent = target;
            if (row.expandable && !IsExpanded(context.desc.model, row))
                drop.dwell = row.key;
        } else {
            if (reparentOnly)
                return {};
            const bool before = y < 6.0F;
            parent = ParentRow(rows, target);
            anchor = target;
            afterAnchor = !before;
            drop.lineDepth = row.depth;
            drop.lineY = BranchInsertionLine(context, projected, target, start, before);
        }
        for (auto source : context.gesture.sources) {
            const auto sourceIndex = FindRow(rows, source);
            if (!sourceIndex ||
                (target >= *sourceIndex && target < SubtreeEnd(rows, *sourceIndex))) {
                return {};
            }
        }
    }
    if (rows[parent].locked)
        return {.blockedKey = rows[parent].key};

    auto isSource = [&](std::size_t index) {
        return std::ranges::find(context.gesture.sources, Ref(rows[index])) !=
               context.gesture.sources.end();
    };
    std::vector<UiKey> original, remaining;
    std::size_t slot = 0;
    for (std::size_t index = parent + 1;
         index < rows.size() && rows[index].depth > rows[parent].depth;
         index = SubtreeEnd(rows, index)) {
        original.push_back(rows[index].key);
        if (!isSource(index)) {
            remaining.push_back(rows[index].key);
            if (!anchor || index < *anchor || (index == *anchor && afterAnchor))
                ++slot;
        }
    }
    for (auto source : context.gesture.sources)
        drop.move.sources.push_back(source.key);
    remaining.insert(remaining.begin() + static_cast<std::ptrdiff_t>(slot),
                     drop.move.sources.begin(), drop.move.sources.end());
    if (remaining == original)
        return {};
    drop.move.parent = rows[parent].key;
    drop.move.index = slot;
    return {.placement = std::move(drop)};
}

void ResetPointerGesture(GestureState& gesture) {
    gesture.phase = Phase::Idle;
    gesture.lead = {};
    gesture.origin = {};
    gesture.sources.clear();
    gesture.autoExpanded.clear();
    gesture.brushed.clear();
    gesture.brushLast = {};
    gesture.hover = {};
    gesture.hoverSeconds = 0.0F;
    gesture.value = false;
    gesture.cascade = false;
    gesture.selectedOnPress = false;
    gesture.doublePress = false;
}

void CancelGesture(DrawContext& context) {
    for (auto row : context.gesture.autoExpanded) {
        if (FindRow(context.desc.model.rows, row)) {
            context.result.intents.emplace_back(
                SetRowExpandedIntent{.key = row.key, .expanded = false});
        }
    }
    ResetPointerGesture(context.gesture);
}

void BrushRow(DrawContext& context, const RowModel& row) {
    auto& gesture = context.gesture;
    if (!row.selectable || std::ranges::find(gesture.brushed, Ref(row)) != gesture.brushed.end())
        return;
    gesture.brushed.push_back(Ref(row));
    if (gesture.phase == Phase::VisibilityBrush && row.visibilityActionEnabled) {
        context.result.intents.emplace_back(SetRowVisibleIntent{
            .key = row.key, .visible = gesture.value, .recursive = gesture.cascade});
    } else if (gesture.phase == Phase::LockBrush && row.lockActionEnabled) {
        // An ancestor painted earlier this frame is not yet reflected in the model.
        const auto rows = context.desc.model.rows;
        bool inherited = row.inheritedLocked;
        if (gesture.value && !row.locked && !inherited) {
            auto index = FindRow(rows, Ref(row)).value();
            while (rows[index].depth > 1) {
                index = ParentRow(rows, index);
                if (std::ranges::find(gesture.brushed, Ref(rows[index])) != gesture.brushed.end()) {
                    inherited = true;
                    break;
                }
            }
        }
        if (!inherited) {
            context.result.intents.emplace_back(
                SetRowLockedIntent{.key = row.key, .locked = gesture.value});
        }
    }
}

[[nodiscard]] auto DisclosureRect(const DrawContext& context, const Rect& rowRect,
                                  std::size_t depth) -> Rect {
    const float indent = Scaled(context, 8.0F + static_cast<float>(depth) * 14.0F);
    return {rowRect.x + indent, rowRect.y, Scaled(context, 16.0F), rowRect.height};
}

[[nodiscard]] auto HitDisclosure(DrawContext& context, std::string_view id, const Rect& rect,
                                 const RowModel& row) -> Result<dgui::InteractionResult> {
    if (!row.expandable)
        return Result<dgui::InteractionResult>::Ok({});
    const bool interactive =
        !context.suppressContext && !row.editing && context.gesture.phase == Phase::Idle;
    return Hit(context, id, rect, interactive);
}

auto DrawDisclosure(DrawContext& context, const Rect& rect, const RowModel& row, bool highlighted,
                    bool ghost = false) -> Result<void> {
    if (!row.expandable)
        return Result<void>::Ok();
    const float size = Scaled(context, 10.0F);
    const auto glyph = dgui::CenterInRect(ToDguiRect(rect), {size, size});
    const auto& style = context.desc.style;
    const auto color = highlighted ? style.text : style.textMuted;
    return context.canvas.AddIcon(
        IsExpanded(context.desc.model, row) ? ui_theme::EditorIconRole::EditorChevronDown
                                            : ui_theme::EditorIconRole::EditorChevronRight,
        glyph.min, glyph.max, ghost ? dgui::WithAlpha(color, 107) : color);
}

void ToggleExpansion(DrawContext& context, const RowModel& row, bool recursive = false) {
    context.result.intents.emplace_back(SetRowExpandedIntent{
        .key = row.key, .expanded = !IsExpanded(context.desc.model, row), .recursive = recursive});
}

void FinishRowClick(DrawContext& context, const RowModel& row, bool doublePressed) {
    if (!doublePressed)
        return;
    context.result.intents.emplace_back(FrameRowIntent{.key = row.key});
}

auto UpdateGesture(DrawContext& context, const Rect& viewport, float start,
                   std::span<const std::size_t> projected) -> Result<std::optional<Drop>> {
    auto& gesture = context.gesture;
    if (gesture.phase == Phase::Idle)
        return Result<std::optional<Drop>>::Ok({});
    const auto& input = context.desc.input;
    DUCT_TRY_ASSIGN(const auto escape,
                    dgui::KeyPressed(context.dguiContext, dgui::Key::Escape, false));
    if (!context.desc.interactionEnabled || !input.applicationFocused ||
        !input.pointerPositionValid || escape.pressed || input.secondaryPointerPressed ||
        (!input.primaryPointerDown && !input.primaryPointerReleased)) {
        context.suppressContext = input.secondaryPointerPressed;
        CancelGesture(context);
        return Result<std::optional<Drop>>::Ok({});
    }
    const auto rows = context.desc.model.rows;
    if (gesture.phase == Phase::Press) {
        const float x = input.pointerPosition.x - gesture.origin.x;
        const float y = input.pointerPosition.y - gesture.origin.y;
        const float threshold = Scaled(context, 4.0F);
        if (x * x + y * y >= threshold * threshold) {
            if (!StartDrag(context))
                CancelGesture(context);
        } else if (input.primaryPointerReleased) {
            if (auto lead = FindRow(rows, gesture.lead)) {
                const auto& row = rows[*lead];
                if (row.group) {
                    if (gesture.doublePress && row.group->memberCount > 0)
                        context.result.intents.emplace_back(
                            GroupActionIntent{row.key, GroupAction::SelectMembers});
                } else {
                    if (!gesture.selectedOnPress)
                        context.result.intents.emplace_back(SelectRowIntent{.key = row.key});
                    FinishRowClick(context, row, gesture.doublePress);
                }
            }
            ResetPointerGesture(gesture);
        }
    }
    if (gesture.phase == Phase::Drag) {
        auto target = ClassifyDrop(context, viewport, start, projected);
        auto& drop = target.placement;
        if (input.primaryPointerReleased) {
            if (drop && drop->groupOrder) {
                context.result.intents.emplace_back(*drop->groupOrder);
                ResetPointerGesture(gesture);
            } else if (drop && context.desc.model.activeTab != Tab::Scene) {
                context.result.intents.emplace_back(DropGroupMembersIntent{
                    .group = drop->target, .sources = std::move(drop->move.sources)});
                ResetPointerGesture(gesture);
            } else if (drop) {
                if (drop->inside) {
                    context.result.intents.emplace_back(
                        SetRowExpandedIntent{.key = drop->move.parent, .expanded = true});
                }
                context.result.intents.emplace_back(std::move(drop->move));
                ResetPointerGesture(gesture);
            } else {
                CancelGesture(context);
                if (target.blockedKey.IsValid()) {
                    context.result.intents.emplace_back(
                        PulseLockSourceIntent{.key = target.blockedKey});
                }
            }
            return Result<std::optional<Drop>>::Ok({});
        }
        const auto dwell = drop ? drop->dwell : UiKey{};
        if (dwell != gesture.hover) {
            gesture.hover = dwell;
            gesture.hoverSeconds = 0.0F;
        } else if (dwell.IsValid()) {
            gesture.hoverSeconds += input.frameDeltaSeconds;
            if (gesture.hoverSeconds >= 0.40F) {
                const auto row =
                    std::ranges::find_if(rows, [dwell](const auto& a) { return a.key == dwell; });
                gesture.autoExpanded.push_back(Ref(*row));
                context.result.intents.emplace_back(
                    SetRowExpandedIntent{.key = dwell, .expanded = true});
                gesture.hover = {};
            }
        }
        return Result<std::optional<Drop>>::Ok(std::move(drop));
    }
    if (gesture.phase == Phase::VisibilityBrush || gesture.phase == Phase::LockBrush) {
        if (Contains(viewport, input.pointerPosition)) {
            const auto position = static_cast<std::size_t>((input.pointerPosition.y - start) /
                                                           Scaled(context, kRowHeight));
            if (position < projected.size()) {
                const auto& hit = rows[projected[position]];
                const auto from = std::ranges::find_if(
                    projected, [&](auto index) { return Ref(rows[index]) == gesture.brushLast; });
                if (from != projected.end()) {
                    auto index = static_cast<std::size_t>(from - projected.begin());
                    while (index != position) {
                        index = index < position ? index + 1 : index - 1;
                        BrushRow(context, rows[projected[index]]);
                    }
                }
                gesture.brushLast = Ref(hit);
            }
        }
        if (input.primaryPointerReleased)
            ResetPointerGesture(gesture);
    }
    return Result<std::optional<Drop>>::Ok({});
}

auto DrawChip(DrawContext& context, bool valid) -> Result<void> {
    auto& canvas = context.desc.foregroundCanvas ? *context.desc.foregroundCanvas : context.canvas;
    const auto& gesture = context.gesture;
    auto index = FindRow(context.desc.model.rows, gesture.lead);
    if (!index)
        return Result<void>::Ok();
    const auto& row = context.desc.model.rows[*index];
    const auto font = context.desc.fonts.body;
    const auto annotation = context.desc.fonts.annotation;
    const auto& style = context.desc.style;
    DUCT_TRY_ASSIGN(auto name, canvas.ElideText(font, row.label, Scaled(context, 150.0F),
                                                dgui::TextElideMode::End));
    DUCT_TRY_ASSIGN(auto nameSize, canvas.MeasureText(font, name.text));
    const auto extra = gesture.sources.size() > 1 ? "+" + std::to_string(gesture.sources.size() - 1)
                                                  : std::string{};
    DUCT_TRY_ASSIGN(auto extraSize, canvas.MeasureText(annotation, extra));
    DUCT_TRY_ASSIGN(auto error, context.dguiContext.ResolveColor(ui_theme::ColorRole::Error));
    DUCT_TRY_ASSIGN(auto raised,
                    context.dguiContext.ResolveColor(ui_theme::ColorRole::SurfaceRaised));
    const auto origin = canvas.WindowPosition();
    const auto windowSize = canvas.WindowSize();
    const auto pointer = context.desc.input.pointerPosition;
    const float w =
        Scaled(context, 34.0F + (valid ? 0.0F : 16.0F) + (extra.empty() ? 0.0F : 13.0F)) +
        nameSize.x + extraSize.x;
    const float h = Scaled(context, 24.0F);
    const dgui::Vec2 min{std::clamp(pointer.x + Scaled(context, 14.0F), origin.x,
                                    origin.x + std::max(0.0F, windowSize.x - w)),
                         std::clamp(pointer.y + Scaled(context, 10.0F), origin.y,
                                    origin.y + std::max(0.0F, windowSize.y - h))};
    const dgui::Vec2 max{min.x + w, min.y + h};
    const float shadow = Scaled(context, 4.0F);
    const auto shadowColor = dgui::WithAlpha(0xFF000000U, 100);
    DUCT_TRY(canvas.AddRectFilled({min.x - shadow, min.y + shadow},
                                  {max.x + shadow, max.y + shadow * 2.0F}, shadowColor,
                                  Scaled(context, 7.0F)));
    const float round = Scaled(context, 4.0F);
    const auto border = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(74, 74, 74));
    DUCT_TRY(canvas.AddRectFilled(min, max, raised, round));
    DUCT_TRY(canvas.AddRect(min, max, valid ? border : error, round, Scaled(context, 1.0F)));
    float x = min.x + Scaled(context, 8.0F);
    if (!valid) {
        DUCT_TRY(
            dgui::SetPointerCursorShape(context.dguiContext, dgui::PointerCursorShape::NotAllowed));
        const auto c = dgui::Vec2{x + Scaled(context, 5.0F), min.y + h * 0.5F};
        const float radius = Scaled(context, 4.5F);
        DUCT_TRY(canvas.AddCircle(c, radius, error, 0, Scaled(context, 1.0F)));
        DUCT_TRY(canvas.AddLine({c.x - radius * .7F, c.y + radius * .7F},
                                {c.x + radius * .7F, c.y - radius * .7F}, error,
                                Scaled(context, 1.0F)));
        x += Scaled(context, 16.0F);
    }
    const float iconSize = Scaled(context, 13.0F);
    const float iconY = min.y + (h - iconSize) * .5F;
    DUCT_TRY(canvas.AddIcon(IconForRow(row), {x, iconY}, {x + iconSize, iconY + iconSize},
                            style.textSecondary));
    x += Scaled(context, 18.0F);
    DUCT_TRY(canvas.AddText(font, {x, min.y + (h - nameSize.y) * .5F}, style.text, name.text));
    if (!extra.empty()) {
        x += nameSize.x + Scaled(context, 5.0F);
        const float y = min.y + (h - extraSize.y) * .5F;
        DUCT_TRY(canvas.AddRectFilled(
            {x, y - Scaled(context, 1.0F)},
            {x + extraSize.x + Scaled(context, 8.0F), y + extraSize.y + Scaled(context, 1.0F)},
            style.surfaceSelected, Scaled(context, 3.0F)));
        DUCT_TRY(canvas.AddText(annotation, {x + Scaled(context, 4.0F), y}, style.accent, extra));
    }
    return Result<void>::Ok();
}

auto FindCaseInsensitive(std::string_view text, std::string_view filter) -> std::size_t {
    const auto match =
        std::search(text.begin(), text.end(), filter.begin(), filter.end(), [](char lhs, char rhs) {
            return std::tolower(static_cast<unsigned char>(lhs)) ==
                   std::tolower(static_cast<unsigned char>(rhs));
        });
    return match == text.end() ? std::string_view::npos
                               : static_cast<std::size_t>(match - text.begin());
}

auto DrawRowLabel(DrawContext& context, const Rect& rect, std::string_view text,
                  std::string_view filter, dgui::Color color, float inset) -> Result<void> {
    const auto& font = context.desc.fonts.body;
    auto match = filter.empty() ? std::string_view::npos : FindCaseInsensitive(text, filter);
    if (match == std::string_view::npos)
        return TextVerticalCenter(context, font, rect, text, color, inset);

    DUCT_TRY_ASSIGN(auto measured, context.canvas.MeasureText(font, text));
    const dgui::Vec2 origin{rect.x + Scaled(context, inset),
                            rect.y + (rect.height - measured.y) * 0.5F};
    const auto highlight = context.desc.style.text;
    auto drawPart = [&](std::size_t begin, std::size_t end, bool marked) -> Result<void> {
        if (begin == end)
            return Result<void>::Ok();
        float x = origin.x;
        if (begin != 0) {
            DUCT_TRY_ASSIGN(auto prefix, context.canvas.MeasureText(font, text.substr(0, begin)));
            x += prefix.x;
        }
        const auto part = text.substr(begin, end - begin);
        if (marked) {
            DUCT_TRY_ASSIGN(auto size, context.canvas.MeasureText(font, part));
            DUCT_TRY(Fill(context, {x, origin.y, size.x, measured.y},
                          dgui::WithAlpha(highlight, 34), Scaled(context, 2.0F)));
        }
        return context.canvas.AddText(font, {x, origin.y}, marked ? highlight : color, part);
    };
    std::size_t start = 0;
    do {
        DUCT_TRY(drawPart(start, match, false));
        start = match + filter.size();
        DUCT_TRY(drawPart(match, start, true));
        const auto next = FindCaseInsensitive(text.substr(start), filter);
        match = next == std::string_view::npos ? next : start + next;
    } while (match != std::string_view::npos);
    return drawPart(start, text.size(), false);
}

[[nodiscard]] auto DrawRow(DrawContext& context, const Rect& rowRect, const RowModel& row,
                           bool ghost, bool into) -> Result<void> {
    const bool sceneRoot = row.kind == RowKind::SceneRoot;
    const float memberTail = row.removable ? Scaled(context, kGroupActionWidth) : 0.0F;
    const Rect rowContent{rowRect.x, rowRect.y,
                          rowRect.width - (sceneRoot ? 0.0F : Scaled(context, 44.0F) + memberTail),
                          rowRect.height};
    const Rect eyeHit{Max(rowRect).x - Scaled(context, 44.0F) - memberTail, rowRect.y,
                      Scaled(context, 19.0F), rowRect.height};
    const Rect lockHit{Max(rowRect).x - Scaled(context, 25.0F) - memberTail, rowRect.y,
                       Scaled(context, 19.0F), rowRect.height};
    const Rect eyeRect{eyeHit.x + Scaled(context, 3.0F), rowRect.y + Scaled(context, 5.0F),
                       Scaled(context, 13.0F), Scaled(context, 13.0F)};
    const Rect lockRect{lockHit.x + Scaled(context, 3.0F), eyeRect.y, eyeRect.width,
                        eyeRect.height};
    const auto arrow = DisclosureRect(context, rowRect, row.depth);
    const float indent = arrow.x - rowRect.x;
    const float titleX = row.expandable ? Max(arrow).x : rowContent.x;
    const Rect title{titleX, rowContent.y, Max(rowContent).x - titleX, rowContent.height};
    const std::string key = std::to_string(row.key.Value());
    const std::string rowId = "editor.scene.hierarchy.row." + key;
    const std::string eyeId = "editor.scene.hierarchy.visible." + key;
    const std::string lockId = "editor.scene.hierarchy.locked." + key;

    DUCT_TRY_ASSIGN(auto arrowHit, HitDisclosure(context, rowId + ".arrow", arrow, row));
    auto rowDrawn = editor_widgets::Row(
        context.dguiContext, context.canvas,
        {.id = {.value = rowId},
         .rect = ToDguiRect(rowRect),
         .primaryActionRect = ToDguiRect(title.width > 0.0F ? title : rowContent),
         .kind = editor_widgets::RowKind::Tree,
         .selected = row.selected && !ghost,
         .disabled = !row.selectable && !row.expandable,
         .interactionEnabled = context.desc.interactionEnabled && !row.editing,
         .scale = context.scale});
    if (rowDrawn.IsErr()) {
        return Result<void>::Err(std::move(rowDrawn).TakeError());
    }
    DUCT_TRY_ASSIGN(auto eyeInteraction,
                    Hit(context, eyeId, eyeHit, !sceneRoot && row.visibilityActionEnabled));
    DUCT_TRY_ASSIGN(auto lockInteraction,
                    Hit(context, lockId, lockHit, !sceneRoot && row.lockActionEnabled));

    const auto& rowInteraction = rowDrawn.Unwrap().interaction;
    auto& gesture = context.gesture;
    const auto& input = context.desc.input;
    const auto& style = context.desc.style;
    const bool hovered = rowInteraction.hovered || arrowHit.hovered || eyeInteraction.hovered ||
                         lockInteraction.hovered;
    if ((hovered || (context.desc.focused && row.focused && row.groupKey.IsValid())) &&
        !row.selected && gesture.phase != Phase::Drag) {
        DUCT_TRY_ASSIGN(auto hover,
                        context.dguiContext.ResolveColor(ui_theme::ColorRole::SurfaceControlHover));
        DUCT_TRY(Fill(context, rowRect, hover));
    }
    if (row.selected && ghost) {
        DUCT_TRY(Fill(context, rowRect, dgui::WithAlpha(style.surfaceSelected, 107)));
        DUCT_TRY(Fill(context, {rowRect.x, rowRect.y, Scaled(context, 2.0F), rowRect.height},
                      dgui::WithAlpha(style.accent, 107)));
    }
    if (into) {
        DUCT_TRY(Fill(context, rowRect, dgui::WithAlpha(style.accent, 30)));
        DUCT_TRY(context.canvas.AddRect(Min(rowRect), Max(rowRect),
                                        dgui::WithAlpha(style.accent, 217), 0.0F,
                                        Scaled(context, 1.0F)));
    }
    if (!context.suppressContext && gesture.phase == Phase::Idle) {
        if (row.selectable && (rowInteraction.contextPressed || arrowHit.contextPressed ||
                               eyeInteraction.contextPressed || lockInteraction.contextPressed)) {
            if (context.desc.model.activeTab == Tab::Scene) {
                context.result.intents.emplace_back(
                    OpenRowContextMenuIntent{.key = row.key, .position = input.pointerPosition});
            } else {
                gesture.contextRow = Ref(row);
                context.groupMenuAt = input.pointerPosition;
                context.result.intents.emplace_back(FocusRowIntent{.key = row.key});
            }
        }
        const bool eyePressed = input.primaryPointerPressed && eyeInteraction.hovered;
        const bool lockPressed = input.primaryPointerPressed && lockInteraction.hovered;
        if (eyePressed || lockPressed) {
            if (lockPressed && row.inheritedLocked) {
                context.result.intents.emplace_back(PulseLockSourceIntent{.key = row.key});
            } else {
                gesture.phase = eyePressed ? Phase::VisibilityBrush : Phase::LockBrush;
                gesture.brushLast = Ref(row);
                gesture.value = eyePressed
                                    ? (row.locallyHidden || (!row.visible && !row.inheritedHidden))
                                    : !row.locked;
                gesture.cascade = eyePressed && input.shiftDown;
                BrushRow(context, row);
                if (input.primaryPointerReleased)
                    ResetPointerGesture(gesture);
            }
        } else if (arrowHit.pressed) {
            ToggleExpansion(context, row,
                            context.desc.model.activeTab == Tab::Scene && input.altDown);
        } else if (input.primaryPointerPressed && rowInteraction.hovered && row.selectable &&
                   !sceneRoot) {
            if (input.ctrlDown || input.shiftDown) {
                context.result.intents.emplace_back(SelectRowIntent{
                    .key = row.key, .ctrl = input.ctrlDown, .shift = input.shiftDown});
            } else if (input.primaryPointerReleased) {
                context.result.intents.emplace_back(SelectRowIntent{.key = row.key});
                FinishRowClick(context, row, rowInteraction.doublePressed);
            } else {
                gesture.phase = Phase::Press;
                gesture.lead = Ref(row);
                gesture.origin = input.pointerPosition;
                gesture.selectedOnPress = !row.selected;
                gesture.doublePress = rowInteraction.doublePressed;
                if (gesture.selectedOnPress)
                    context.result.intents.emplace_back(SelectRowIntent{.key = row.key});
            }
        } else if (row.selectable && row.kind != RowKind::SceneRoot && rowInteraction.pressed &&
                   !input.primaryPointerDown && !input.primaryPointerReleased) {
            // Native activation by keyboard has no pointer gesture to resolve.
            context.result.intents.emplace_back(
                SelectRowIntent{.key = row.key, .ctrl = input.ctrlDown, .shift = input.shiftDown});
        }
    }

    const auto alpha = [ghost](dgui::Color color, int opacity = 255) {
        return dgui::WithAlpha(color,
                               static_cast<std::uint8_t>(ghost ? (opacity * 42) / 100 : opacity));
    };
    DUCT_TRY(
        DrawDisclosure(context, arrow, row, gesture.hover == row.key || arrowHit.hovered, ghost));
    const Rect iconRect{rowRect.x + indent + Scaled(context, 16.0F),
                        rowRect.y + Scaled(context, 4.0F), Scaled(context, 15.0F),
                        Scaled(context, 15.0F)};
    const dgui::Color rowForeground =
        alpha(row.selected ? style.text : style.textSecondary, row.visible ? 255 : 122);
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
    iconTint = alpha(iconTint, row.visible ? 255 : 122);
    auto icon = context.canvas.AddIcon(identity, Min(iconRect), Max(iconRect), iconTint);
    if (icon.IsErr()) {
        return icon;
    }
    auto label = Result<void>::Ok();
    if (row.editing) {
        const float labelX = rowRect.x + indent + Scaled(context, 36.0F);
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
        const float offset = (indent / context.scale.Value()) + 36.0F;
        const float width = rowContent.width - Scaled(context, offset);
        if (width > 0.0F) {
            DUCT_TRY_ASSIGN(auto text, context.canvas.ElideText(context.desc.fonts.body, row.label,
                                                                width, dgui::TextElideMode::End));
            label = DrawRowLabel(context, rowRect, text.text,
                                 sceneRoot ? std::string_view{} : context.desc.model.filter,
                                 rowForeground, offset);
        }
    }
    if (label.IsErr()) {
        return label;
    }
    if (sceneRoot)
        return Result<void>::Ok();
    if (row.removable) {
        const Rect remove{Max(rowRect).x - Scaled(context, 6.0F) - memberTail, rowRect.y,
                          memberTail, rowRect.height};
        DUCT_TRY_ASSIGN(auto hit, Hit(context, rowId + ".remove", remove));
        if (hit.hovered)
            DUCT_TRY(Fill(context, remove, style.raisedHover, Scaled(context, 2.0F)));
        const float pad = Scaled(context, 4.5F);
        DUCT_TRY(
            context.canvas.AddIcon(ui_theme::EditorIconRole::ChromeClose,
                                   {remove.x + pad, remove.y + Scaled(context, 6.5F)},
                                   {Max(remove).x - pad, Max(remove).y - Scaled(context, 6.5F)},
                                   alpha(hit.hovered ? style.text : style.textSecondary)));
        if (hit.pressed && gesture.phase == Phase::Idle)
            context.result.intents.emplace_back(
                GroupActionIntent{.key = row.key, .action = GroupAction::RemoveMember});
    }
    auto eye = context.canvas.AddIcon(row.visible ? ui_theme::EditorIconRole::EditorVisibility
                                                  : ui_theme::EditorIconRole::EditorVisibilityOff,
                                      Min(eyeRect), Max(eyeRect),
                                      alpha(eyeInteraction.hovered      ? style.text
                                            : (hovered || !row.visible) ? style.textSecondary
                                                                        : style.textMuted,
                                            !row.visibilityActionEnabled ? 48
                                            : row.inheritedHidden        ? 166
                                                                         : 255));
    if (eye.IsErr()) {
        return eye;
    }
    const bool lockHover = lockInteraction.hovered;
    if (row.lockPulseAlpha > 0.0F || lockHover) {
        auto background =
            lockHover ? style.raisedHover
                      : dgui::WithAlpha(style.accent,
                                        static_cast<std::uint8_t>(
                                            51.0F * std::clamp(row.lockPulseAlpha, 0.0F, 1.0F)));
        DUCT_TRY(Fill(context, lockHit, background, Scaled(context, 3.0F)));
    }
    return context.canvas.AddIcon(row.locked ? ui_theme::EditorIconRole::EditorLock
                                             : ui_theme::EditorIconRole::EditorUnlock,
                                  Min(lockRect), Max(lockRect),
                                  alpha(row.lockPulseAlpha > 0.0F ? style.accent
                                        : lockHover               ? style.text
                                        : row.inheritedLocked     ? style.textMuted
                                                                  : style.textSecondary,
                                        !row.lockActionEnabled    ? 48
                                        : row.locked || lockHover ? 255
                                        : hovered                 ? 153
                                                                  : 46));
}

auto GroupIcon(DrawContext& context, const Rect& cell, ui_theme::EditorIconRole role,
               std::string_view id, bool enabled, bool interactive, float pulse = 0.0F)
    -> Result<dgui::InteractionResult> {
    DUCT_TRY_ASSIGN(auto hit, Hit(context, id, cell, interactive && enabled));
    const auto& style = context.desc.style;
    if (pulse > 0.0F || hit.hovered) {
        DUCT_TRY(Fill(context, cell,
                      pulse > 0.0F
                          ? dgui::WithAlpha(style.accent, static_cast<std::uint8_t>(51.0F * pulse))
                          : style.raisedHover,
                      Scaled(context, 2.0F)));
    }
    const float size = Scaled(context, 13.0F);
    const dgui::Vec2 min{cell.x + (cell.width - size) * 0.5F, cell.y + (cell.height - size) * 0.5F};
    DUCT_TRY(context.canvas.AddIcon(role, min, {min.x + size, min.y + size},
                                    pulse > 0.0F ? style.accent
                                                 : dgui::WithAlpha(style.text, hit.hovered ? 255
                                                                               : enabled   ? 166
                                                                                           : 56)));
    return Result<dgui::InteractionResult>::Ok(hit);
}

auto DrawGroupHeader(DrawContext& context, const Rect& rowRect, const RowModel& row, bool into)
    -> Result<void> {
    const auto& group = *row.group;
    const auto& style = context.desc.style;
    const auto& input = context.desc.input;
    const bool layer = row.kind == RowKind::Layer;
    const std::string id = "editor.scene.hierarchy.group." + std::to_string(row.key.Value());
    const float cellWidth = Scaled(context, kGroupActionWidth);
    const float actionsX = Max(rowRect).x - Scaled(context, 6.0F) - 5.0F * cellWidth;
    const auto arrow = DisclosureRect(context, rowRect, row.depth);
    const Rect identity{Max(arrow).x, rowRect.y, Scaled(context, 19), rowRect.height};
    const Rect title{Max(identity).x, rowRect.y, std::max(0.0F, actionsX - Max(identity).x),
                     rowRect.height};
    if (title.width <= 0.0F)
        return Result<void>::Ok();
    const bool idle = context.gesture.phase == Phase::Idle && !context.suppressContext;
    const bool allow = idle && !row.editing;
    const bool editColor = layer && group.editable;
    const Rect titleControl =
        editColor ? title : Rect{identity.x, title.y, title.width + identity.width, title.height};
    DUCT_TRY_ASSIGN(auto chrome, editor_widgets::Row(context.dguiContext, context.canvas,
                                                     {.id = {.value = id},
                                                      .rect = ToDguiRect(rowRect),
                                                      .primaryActionRect = ToDguiRect(titleControl),
                                                      .kind = editor_widgets::RowKind::Tree,
                                                      .selected = row.focused && !into,
                                                      .interactionEnabled =
                                                          allow && context.desc.interactionEnabled,
                                                      .scale = context.scale}));
    const auto& titleHit = chrome.interaction;
    DUCT_TRY_ASSIGN(auto arrowHit, HitDisclosure(context, id + ".arrow", arrow, row));
    if (into) {
        DUCT_TRY(Fill(context, rowRect, dgui::WithAlpha(style.accent, 30)));
        DUCT_TRY(context.canvas.AddRect(Min(rowRect), Max(rowRect),
                                        dgui::WithAlpha(style.accent, 217), 0.0F,
                                        Scaled(context, 1)));
    }
    DUCT_TRY(DrawDisclosure(context, arrow, row, arrowHit.hovered));

    DUCT_TRY_ASSIGN(auto colorHit, Hit(context, id + ".color", identity, allow && editColor));
    if (layer) {
        const dgui::Vec2 center{identity.x + identity.width * 0.5F,
                                identity.y + identity.height * 0.5F};
        if (colorHit.hovered)
            DUCT_TRY(
                context.canvas.AddCircleFilled(center, Scaled(context, 5.5F), style.raisedHover));
        DUCT_TRY(context.canvas.AddCircleFilled(center, Scaled(context, 3.5F), group.color));
    } else {
        const float size = Scaled(context, 15);
        const dgui::Vec2 start{identity.x + (identity.width - size) * 0.5F,
                               identity.y + (identity.height - size) * 0.5F};
        DUCT_TRY(context.canvas.AddIcon(ui_theme::EditorIconRole::EditorSelectionSet, start,
                                        {start.x + size, start.y + size}, style.textSecondary));
    }

    if (row.editing) {
        DUCT_TRY(dgui::SetCursorScreenPosition(context.dguiContext, Min(title)));
        DUCT_TRY_ASSIGN(auto inputStyle,
                        dgui::StyleScope::Begin(
                            context.dguiContext,
                            {.preset = dgui::StylePreset::TransparentInput,
                             .padding = {0, (title.height - context.desc.fonts.body.sizePx) * 0.5F},
                             .secondColor = style.text,
                             .thirdColor = style.textMuted}));
        std::string draft{row.editingName};
        DUCT_TRY_ASSIGN(auto field,
                        dgui::TextInput(context.dguiContext, {.id = {.value = id},
                                                              .value = &draft,
                                                              .font = context.desc.fonts.body,
                                                              .width = title.width,
                                                              .focus = row.editingFocus,
                                                              .selectAll = row.editingFocus}));
        DUCT_TRY(inputStyle.End());
        if (field.edited && draft != row.editingName)
            context.result.intents.emplace_back(SetRenameDraftIntent{.name = std::move(draft)});
        DUCT_TRY_ASSIGN(auto escape,
                        dgui::ConsumeItemKey(context.dguiContext, dgui::Key::Escape, false));
        if (escape.pressed)
            context.result.intents.emplace_back(CancelRenameIntent{});
        else if (field.deactivated)
            context.result.intents.emplace_back(CommitRenameIntent{});
    } else {
        const std::string count = std::to_string(group.memberCount);
        DUCT_TRY_ASSIGN(auto countSize,
                        context.canvas.MeasureText(context.desc.fonts.annotation, count));
        const float badgeWidth = countSize.x + Scaled(context, 8);
        const float badgeHeight = Scaled(context, 14);
        const Rect badge{Max(title).x - badgeWidth - Scaled(context, 5),
                         title.y + (title.height - badgeHeight) * 0.5F, badgeWidth, badgeHeight};
        const float available = badge.x - title.x - Scaled(context, 5);
        if (available > 0.0F) {
            DUCT_TRY_ASSIGN(auto name,
                            context.canvas.ElideText(context.desc.fonts.body, row.label, available,
                                                     dgui::TextElideMode::End));
            DUCT_TRY(DrawRowLabel(
                context, title, name.text, context.desc.model.filter,
                row.focused || titleHit.hovered ? style.text : style.textSecondary, 1.0F));
            DUCT_TRY_ASSIGN(auto raised,
                            context.dguiContext.ResolveColor(ui_theme::ColorRole::SurfaceRaised));
            DUCT_TRY(Fill(context, badge, raised, Scaled(context, 3)));
            DUCT_TRY(TextVerticalCenter(context, context.desc.fonts.annotation, badge, count,
                                        style.textSecondary, 4));
        }
    }

    const auto cell = [&](int index) {
        return Rect{actionsX + static_cast<float>(index) * cellWidth, rowRect.y, cellWidth,
                    rowRect.height};
    };
    using Role = ui_theme::EditorIconRole;
    DUCT_TRY_ASSIGN(auto add, GroupIcon(context, cell(0), Role::EditorAssetAdd, id + ".add",
                                        group.canAdd, allow));
    DUCT_TRY_ASSIGN(auto minus, GroupIcon(context, cell(1), Role::EditorMinus, id + ".minus",
                                          group.canRemove, allow));
    DUCT_TRY_ASSIGN(auto select, GroupIcon(context, cell(2), Role::EditorSelectionSet,
                                           id + ".select", group.memberCount > 0, allow));
    DUCT_TRY_ASSIGN(auto eye,
                    GroupIcon(context, cell(3),
                              row.visible ? Role::EditorVisibility : Role::EditorVisibilityOff,
                              id + ".eye", row.visibilityActionEnabled, allow));
    DUCT_TRY_ASSIGN(auto lock,
                    GroupIcon(context, cell(4), row.locked ? Role::EditorLock : Role::EditorUnlock,
                              id + ".lock", row.lockActionEnabled, allow, row.lockPulseAlpha));
    if (add.pressed)
        context.result.intents.emplace_back(GroupActionIntent{row.key, GroupAction::AddSelected});
    if (minus.pressed)
        context.result.intents.emplace_back(
            GroupActionIntent{row.key, GroupAction::RemoveSelected});
    if (select.pressed)
        context.result.intents.emplace_back(GroupActionIntent{row.key, GroupAction::SelectMembers});
    if (eye.pressed)
        context.result.intents.emplace_back(
            SetRowVisibleIntent{.key = row.key, .visible = !row.visible});
    if (lock.pressed)
        context.result.intents.emplace_back(
            SetRowLockedIntent{.key = row.key, .locked = !row.locked});
    if (colorHit.pressed) {
        context.gesture.paletteRow = Ref(row);
        context.paletteAnchor = identity;
    }
    if (titleHit.contextPressed || arrowHit.contextPressed || colorHit.contextPressed) {
        context.gesture.contextRow = Ref(row);
        context.groupMenuAt = input.pointerPosition;
        context.result.intents.emplace_back(FocusRowIntent{row.key});
    } else if (arrowHit.pressed) {
        context.result.intents.emplace_back(FocusRowIntent{row.key});
        ToggleExpansion(context, row);
    } else if (titleHit.hovered && input.primaryPointerPressed) {
        context.result.intents.emplace_back(FocusRowIntent{row.key});
        if (group.editable && !IsFiltering(context.desc.model) && !input.primaryPointerReleased) {
            context.gesture.phase = Phase::Press;
            context.gesture.lead = Ref(row);
            context.gesture.origin = input.pointerPosition;
            context.gesture.doublePress = titleHit.doublePressed;
        } else if (titleHit.doublePressed && group.memberCount > 0) {
            context.result.intents.emplace_back(
                GroupActionIntent{row.key, GroupAction::SelectMembers});
        }
    }
    return Result<void>::Ok();
}

auto DrawGroupPopups(DrawContext& context) -> Result<void> {
    const auto rows = context.desc.model.rows;
    if (const auto index = FindRow(rows, context.gesture.contextRow)) {
        const auto& row = rows[*index];
        using Item = editor_widgets::CommandMenuItem;
        const bool layer = context.desc.model.activeTab == Tab::Layers;
        const std::array groupItems{
            Item{.id = "select",
                 .label = "Select Members",
                 .disabled = !row.group || row.group->memberCount == 0},
            Item{.id = "add",
                 .label = layer ? "Assign Selected" : "Add Selected",
                 .disabled = !row.group || !row.group->canAdd},
            Item{.id = "remove",
                 .label = "Remove Selected",
                 .disabled = !row.group || !row.group->canRemove},
            Item{.id = "rename",
                 .label = "Rename",
                 .shortcut = "F2",
                 .disabled = !row.group || !row.group->editable},
            Item{.id = "delete",
                 .label = layer ? "Delete Layer" : "Delete Set",
                 .disabled = !row.group || !row.group->editable},
        };
        const std::array memberItems{
            Item{.id = "remove-member",
                 .label = layer ? "Move to Default" : "Remove from Set",
                 .disabled = !row.removable},
            Item{.id = "reveal", .label = "Reveal in Scene"},
        };
        DUCT_TRY_ASSIGN(auto menu, editor_widgets::CommandMenu(
                                       context.dguiContext, context.canvas,
                                       {.popupId = "editor.scene.hierarchy.group.context",
                                        .origin = context.groupMenuAt.value_or(dgui::Vec2{}),
                                        .items = row.group ? std::span<const Item>{groupItems}
                                                           : std::span<const Item>{memberItems},
                                        .openRequested = context.groupMenuAt.has_value(),
                                        .interactionEnabled = context.desc.interactionEnabled}));
        if (auto action = menu.activatedId) {
            if (*action == "rename") {
                context.result.intents.emplace_back(BeginRenameIntent{row.key});
            } else {
                const auto value = *action == "select"          ? GroupAction::SelectMembers
                                   : *action == "add"           ? GroupAction::AddSelected
                                   : *action == "remove"        ? GroupAction::RemoveSelected
                                   : *action == "delete"        ? GroupAction::Delete
                                   : *action == "remove-member" ? GroupAction::RemoveMember
                                                                : GroupAction::Reveal;
                context.result.intents.emplace_back(GroupActionIntent{row.key, value});
            }
        }
    }

    constexpr std::string_view paletteId = "editor.scene.hierarchy.group.palette";
    const auto index = FindRow(rows, context.gesture.paletteRow);
    if (!index || !rows[*index].group || !rows[*index].group->editable)
        return Result<void>::Ok();
    const auto palette = context.desc.model.layerPalette;
    const float cell = Scaled(context, 20.0F);
    const float pad = Scaled(context, 8.0F);
    const dgui::Vec2 size{cell * static_cast<float>(palette.size()) + 2 * pad, cell + 2 * pad};
    if (context.paletteAnchor)
        DUCT_TRY(dgui::OpenPopup(context.dguiContext, paletteId));
    // The swatches are canvas items; they do not contribute to the native popup's size.
    DUCT_TRY(dgui::SetNextWindowSize(context.dguiContext, size));
    DUCT_TRY_ASSIGN(
        auto popupStyle,
        dgui::StyleScope::Begin(context.dguiContext, {.preset = dgui::StylePreset::Popup,
                                                      .padding = {pad, pad},
                                                      .firstColor = context.desc.style.header,
                                                      .secondColor = context.desc.style.border,
                                                      .popupRounding = Scaled(context, 4.0F)}));
    DUCT_TRY_ASSIGN(
        auto popup,
        dgui::PopupScope::Begin(context.dguiContext,
                                {.stableId = paletteId,
                                 .initialSize = size,
                                 .anchor = context.paletteAnchor
                                               ? std::optional{ToDguiRect(*context.paletteAnchor)}
                                               : std::nullopt,
                                 .noResize = true,
                                 .noMove = true,
                                 .noScrollbar = true}));
    if (!popup.IsVisible())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto canvas, context.canvas.CreateForActiveWindow());
    const auto origin = canvas.CursorScreenPosition();
    for (std::size_t i = 0; i < palette.size(); ++i) {
        const float x = origin.x + static_cast<float>(i) * cell;
        const dgui::Rect rect{
            {x + Scaled(context, 2), origin.y + Scaled(context, 2)},
            {x + cell - Scaled(context, 2), origin.y + cell - Scaled(context, 2)}};
        const auto id = std::string(paletteId) + "." + std::to_string(i);
        DUCT_TRY_ASSIGN(auto hit, canvas.HitTarget({.id = {.value = id},
                                                    .rect = rect,
                                                    .disabled = !context.desc.interactionEnabled}));
        DUCT_TRY(canvas.AddRectFilled(rect.min, rect.max, palette[i], Scaled(context, 2)));
        if (rows[*index].group->paletteIndex == i || hit.hovered)
            DUCT_TRY(
                canvas.AddRect(rect.min, rect.max, context.desc.style.text, Scaled(context, 2)));
        if (hit.pressed) {
            context.result.intents.emplace_back(SetLayerColorIntent{rows[*index].key, i});
            DUCT_TRY(dgui::CloseCurrentPopup(context.dguiContext));
            break;
        }
    }
    return popup.End();
}

auto DrawSelectionBar(DrawContext& context, const Rect& panel) -> Result<void> {
    const float height = Scaled(context, kSelectionBarHeight);
    const Rect bar{panel.x, Max(panel).y - height, panel.width, height};
    const auto& style = context.desc.style;
    DUCT_TRY(Fill(context, bar, style.header));
    DUCT_TRY(
        context.canvas.AddLine(Min(bar), {Max(bar).x, bar.y}, style.border, Scaled(context, 1)));
    const auto& selection = context.desc.model.selection;
    if (selection.count == 0)
        return TextVerticalCenter(context, context.desc.fonts.annotation, bar, "No selection",
                                  style.textMuted, 8);
    const float size = Scaled(context, 13);
    const dgui::Vec2 start{bar.x + Scaled(context, 8), bar.y + (height - size) * 0.5F};
    DUCT_TRY(context.canvas.AddIcon(selection.icon, start, {start.x + size, start.y + size},
                                    style.textSecondary));
    const Rect clear{Max(bar).x - Scaled(context, 24), bar.y, Scaled(context, 18), height};
    DUCT_TRY_ASSIGN(auto hit, GroupIcon(context, clear, ui_theme::EditorIconRole::ChromeClose,
                                        "editor.scene.hierarchy.selection.clear", true,
                                        context.gesture.phase == Phase::Idle));
    if (hit.pressed)
        context.result.intents.emplace_back(DeselectAllIntent{});
    const std::string count =
        selection.count > 1 ? "  +" + std::to_string(selection.count - 1) : "";
    const auto& font = context.desc.fonts.body;
    DUCT_TRY_ASSIGN(auto countSize, context.canvas.MeasureText(font, count));
    const float width = clear.x - bar.x - Scaled(context, 26) - countSize.x;
    if (width <= 0.0F)
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(
        auto name, context.canvas.ElideText(font, selection.name, width, dgui::TextElideMode::End));
    return TextVerticalCenter(context, font, bar, std::string(name.text) + count,
                              style.textSecondary, 26);
}

auto OwnsKeyboard(const Desc& desc) -> bool {
    return desc.focused && desc.interactionEnabled && desc.input.applicationFocused;
}

auto NavigateRows(DrawContext& context, std::span<const std::size_t> projected)
    -> Result<std::optional<std::size_t>> {
    const auto& desc = context.desc;
    const auto rows = desc.model.rows;
    if (!OwnsKeyboard(desc) || desc.input.textInputActive || context.searchActive ||
        context.gesture.phase != Phase::Idle || std::ranges::any_of(rows, &RowModel::editing)) {
        return Result<std::optional<std::size_t>>::Ok({});
    }

    using Key = dgui::Key;
    DUCT_TRY_ASSIGN(const auto up, dgui::KeyPressed(context.dguiContext, Key::UpArrow, true));
    DUCT_TRY_ASSIGN(const auto down, dgui::KeyPressed(context.dguiContext, Key::DownArrow, true));
    DUCT_TRY_ASSIGN(const auto left, dgui::KeyPressed(context.dguiContext, Key::LeftArrow, false));
    DUCT_TRY_ASSIGN(const auto right,
                    dgui::KeyPressed(context.dguiContext, Key::RightArrow, false));
    const bool groups = desc.model.activeTab != Tab::Scene;
    const auto selectable = [&](std::size_t index) {
        return (rows[index].selectable || (groups && rows[index].group)) &&
               rows[index].kind != RowKind::SceneRoot;
    };
    const auto current = std::ranges::find_if(projected, [&](std::size_t index) {
        return selectable(index) && (groups ? rows[index].focused : rows[index].primary);
    });
    const auto select = [&](auto it) {
        if (groups)
            context.result.intents.emplace_back(FocusRowIntent{.key = rows[*it].key});
        else
            context.result.intents.emplace_back(SelectRowIntent{.key = rows[*it].key});
        return Result<std::optional<std::size_t>>::Ok(
            static_cast<std::size_t>(it - projected.begin()));
    };
    if (down.pressed) {
        auto start = current == projected.end() ? projected.begin() : current + 1;
        const auto next = std::find_if(start, projected.end(), selectable);
        if (next != projected.end())
            return select(next);
    } else if (up.pressed) {
        auto previous = current;
        while (previous != projected.begin()) {
            if (selectable(*--previous))
                return select(previous);
        }
    } else if (current != projected.end() && (left.pressed || right.pressed)) {
        const auto& row = rows[*current];
        const bool expanded = IsExpanded(desc.model, row);
        if (row.expandable && expanded == left.pressed) {
            ToggleExpansion(context, row, !groups && desc.input.altDown);
        } else if (left.pressed && row.depth > (groups ? 0U : 1U)) {
            const auto parent = ParentRow(rows, *current);
            const auto visible = std::find(projected.begin(), current, parent);
            if (visible != current && selectable(parent))
                return select(visible);
        } else if (right.pressed && expanded && current + 1 != projected.end() &&
                   rows[*(current + 1)].depth == row.depth + 1 && selectable(*(current + 1))) {
            return select(current + 1);
        }
    }
    return Result<std::optional<std::size_t>>::Ok({});
}

[[nodiscard]] auto DrawRows(DrawContext& context, const Rect& panel,
                            std::span<const std::size_t> projectedRows) -> Result<void> {
    const float rowsTop = panel.y + Scaled(context, kRowsTop);
    const bool groups = context.desc.model.activeTab != Tab::Scene;
    const float viewportHeight = std::max(
        0.0F, Max(panel).y - rowsTop - (groups ? Scaled(context, kSelectionBarHeight) : 0.0F));
    const float contentHeight =
        static_cast<float>(projectedRows.size()) * Scaled(context, kRowHeight) +
        (groups ? 0.0F : Scaled(context, 36.0F));
    const float maxScroll = std::max(0.0F, contentHeight - viewportHeight);
    float scrollOffset = std::clamp(context.desc.model.scrollOffset, 0.0F, maxScroll);
    const auto revealRow = [&](std::size_t position) {
        const float rowTop = static_cast<float>(position) * Scaled(context, kRowHeight);
        const float rowBottom = rowTop + Scaled(context, kRowHeight);
        if (rowTop < scrollOffset) {
            scrollOffset = rowTop;
        } else if (rowBottom > scrollOffset + viewportHeight) {
            scrollOffset = std::min(maxScroll, rowBottom - viewportHeight);
        }
    };
    for (std::size_t position = 0; position < projectedRows.size(); ++position) {
        if (const auto& row = context.desc.model.rows[projectedRows[position]];
            row.editingFocus || row.lockPulseAlpha >= 1.0F || (!groups && row.focused)) {
            revealRow(position);
            break;
        }
    }
    const Rect fullWidthViewport{panel.x, rowsTop, panel.width, viewportHeight};

    if (context.desc.interactionEnabled && maxScroll > 0.0F &&
        Contains(fullWidthViewport, context.desc.input.pointerPosition) &&
        std::fabs(context.desc.input.scrollDelta.y) > 0.0F) {
        scrollOffset = std::clamp(scrollOffset - context.desc.input.scrollDelta.y *
                                                     Scaled(context, kRowHeight) * 3.0F,
                                  0.0F, maxScroll);
    }
    if (context.gesture.phase == Phase::Drag &&
        Contains(fullWidthViewport, context.desc.input.pointerPosition)) {
        const float fromTop = context.desc.input.pointerPosition.y - rowsTop;
        const float fromBottom = viewportHeight - fromTop;
        const float band = Scaled(context, 28.0F);
        const float edge = std::min(fromTop, fromBottom);
        if (edge < band) {
            const float rate = Scaled(context, 120.0F + 300.0F * (1.0F - edge / band));
            const float direction = fromTop < fromBottom ? -1.0F : 1.0F;
            scrollOffset =
                std::clamp(scrollOffset + direction * rate * context.desc.input.frameDeltaSeconds,
                           0.0F, maxScroll);
        }
    }
    DUCT_TRY_ASSIGN(auto keyboardRow, NavigateRows(context, projectedRows));
    if (keyboardRow)
        revealRow(*keyboardRow);

    const bool revealScrollbar = context.desc.interactionEnabled &&
                                 context.desc.input.pointerHoverAllowed &&
                                 Contains(fullWidthViewport, context.desc.input.pointerPosition);
    const bool hasScrollbar = maxScroll > 0.0F && (scrollOffset > 0.01F || revealScrollbar);
    const float reserve = hasScrollbar ? Scaled(context, kScrollbarReserve) : 0.0F;
    const Rect viewport{panel.x, rowsTop, panel.width - reserve, viewportHeight};
    if (viewport.width <= 0.0F || viewport.height <= 0.0F) {
        return Result<void>::Ok();
    }

    const float start = rowsTop - scrollOffset;
    DUCT_TRY_ASSIGN(auto drop, UpdateGesture(context, viewport, start, projectedRows));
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
    float y = start;
    const auto rows = context.desc.model.rows;
    std::vector<std::pair<std::size_t, std::size_t>> ghosts;
    if (context.gesture.phase == Phase::Drag) {
        for (auto root : context.gesture.sources) {
            if (const auto index = FindRow(rows, root))
                ghosts.emplace_back(*index, SubtreeEnd(rows, *index));
        }
    }
    for (const std::size_t rowIndex : projectedRows) {
        const Rect row{panel.x, y, viewport.width, Scaled(context, kRowHeight)};
        if (row.y + row.height > viewport.y && row.y < viewport.y + viewport.height) {
            const bool ghost = std::ranges::any_of(ghosts, [rowIndex](auto range) {
                return range.first <= rowIndex && rowIndex < range.second;
            });
            const bool into = drop && drop->inside && drop->target == rows[rowIndex].key;
            const auto& model = rows[rowIndex];
            auto drawn = model.group ? DrawGroupHeader(context, row, model, into)
                                     : DrawRow(context, row, model, ghost, into);
            if (drawn.IsErr()) {
                return drawn;
            }
            if (ghost && model.group)
                DUCT_TRY(Fill(context, row, dgui::WithAlpha(context.desc.style.panel, 148)));
        }
        y += Scaled(context, kRowHeight);
    }
    if (!groups && y < viewport.y + viewport.height && context.gesture.phase == Phase::Idle &&
        !context.suppressContext) {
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
        if (empty.pressed)
            context.result.intents.emplace_back(DeselectAllIntent{});
    }
    if (drop && !drop->inside) {
        const auto accent = context.desc.style.accent;
        const float x =
            viewport.x + Scaled(context, 8.0F + static_cast<float>(drop->lineDepth) * 14.0F);
        const float top = std::min(drop->lineY, Max(viewport).y - Scaled(context, 2.0F));
        const float end = Max(viewport).x - Scaled(context, 6.0F);
        if (x + Scaled(context, 6.0F) < end) {
            DUCT_TRY(
                context.canvas.AddRectFilled({x, top}, {end, top + Scaled(context, 2.0F)}, accent));
            const dgui::Vec2 center{x + Scaled(context, 3.0F), top + Scaled(context, 1.0F)};
            DUCT_TRY(context.canvas.AddCircleFilled(center, Scaled(context, 3.0F), accent));
            DUCT_TRY(context.canvas.AddCircleFilled(center, Scaled(context, 1.0F),
                                                    context.desc.style.panel));
        }
    }
    auto closedClip = activeClip.End();
    if (closedClip.IsErr()) {
        return closedClip;
    }

    if (context.gesture.phase == Phase::Drag)
        DUCT_TRY(DrawChip(context, drop.has_value()));
    if (!hasScrollbar) {
        return Result<void>::Ok();
    }
    const Rect scrollbarGutter{panel.x + panel.width - reserve, rowsTop, reserve, viewportHeight};
    if (scrollbarGutter.width <= 0.0F || scrollbarGutter.height <= 0.0F) {
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(
        auto scrollbar,
        editor_widgets::Scrollbar(context.dguiContext, context.canvas,
                                  {.id = {.value = "editor.scene.hierarchy.scrollbar"},
                                   .rect = ToDguiRect(scrollbarGutter),
                                   .kind = editor_widgets::ScrollbarKind::Hierarchy,
                                   .contentHeight = contentHeight,
                                   .offset = scrollOffset,
                                   .dragDeltaY = context.desc.input.pointerDelta.y,
                                   .scale = context.scale,
                                   .interactionEnabled = context.desc.interactionEnabled &&
                                                         context.gesture.phase == Phase::Idle}));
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
            const auto expected =
                model.activeTab == Tab::Layers ? RowKind::Layer : RowKind::SelectionSet;
            if (row.depth > 1 || (row.depth == 0 && (row.kind != expected || !row.group)) ||
                (row.depth == 1 &&
                 (row.kind == expected || row.group || row.expandable || !row.groupKey.IsValid() ||
                  ancestors.empty() || model.rows[ancestors.back()].depth != 0 ||
                  model.rows[ancestors.back()].key != row.groupKey))) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy group members require their group header",
                                         ErrorSubsystem::Editor);
            }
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
    if (!IsFiltering(model)) {
        std::size_t collapsedDepth = 0;
        bool insideCollapsedBranch = false;
        for (std::size_t index = 0; index < model.rows.size(); ++index) {
            const auto& row = model.rows[index];
            if (insideCollapsedBranch && row.depth > collapsedDepth) {
                continue;
            }
            insideCollapsedBranch = false;
            projected.push_back(index);
            if (row.expandable && !IsExpanded(model, row)) {
                insideCollapsedBranch = true;
                collapsedDepth = row.depth;
            }
        }
        return Result<std::vector<std::size_t>>::Ok(std::move(projected));
    }

    if (model.activeTab != Tab::Scene) {
        for (std::size_t group = 0; group < model.rows.size();) {
            const auto end = SubtreeEnd(model.rows, group);
            const bool groupMatch = FindCaseInsensitive(model.rows[group].label, model.filter) !=
                                    std::string_view::npos;
            const auto start = projected.size();
            projected.push_back(group);
            for (auto member = group + 1; member < end; ++member) {
                if (groupMatch || FindCaseInsensitive(model.rows[member].label, model.filter) !=
                                      std::string_view::npos)
                    projected.push_back(member);
            }
            if (!groupMatch && projected.size() == start + 1)
                projected.pop_back();
            else if (!IsExpanded(model, model.rows[group]))
                projected.resize(start + 1);
            group = end;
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
        if ((model.filter.empty() ||
             FindCaseInsensitive(row.label, model.filter) != std::string_view::npos) &&
            (model.filterMode == FilterMode::All ||
             (row.kind != RowKind::SceneRoot &&
              (model.filterMode == FilterMode::Hidden ? !row.visible : row.locked)))) {
            included[index] = true;
            for (const std::size_t ancestor : ancestors) {
                included[ancestor] = true;
            }
        }
        if (row.expandable) {
            ancestors.push_back(index);
        }
    }
    for (std::size_t index = 0; index < included.size();) {
        const auto& row = model.rows[index];
        if (!included[index]) {
            ++index;
            continue;
        }
        projected.push_back(index);
        index =
            row.expandable && !IsExpanded(model, row) ? SubtreeEnd(model.rows, index) : index + 1;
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
        !IsFinitePoint(desc.input.scrollDelta) || !std::isfinite(desc.input.frameDeltaSeconds) ||
        desc.input.frameDeltaSeconds < 0.0F) {
        return Result<DrawResult>::Err(ErrorCode::InvalidData,
                                       "Scene hierarchy surface description is invalid",
                                       ErrorSubsystem::Editor);
    }
    if (panel.width <= 48.0F * layoutScale.Value() ||
        panel.height <= kRowsTop * layoutScale.Value()) {
        return Result<DrawResult>::Ok({});
    }

    auto projected = ProjectRows(desc.model);
    if (projected.IsErr()) {
        return Result<DrawResult>::Err(std::move(projected).TakeError());
    }
    GestureState oneFrame;
    DrawContext context{
        .canvas = canvas,
        .dguiContext = dguiContext,
        .desc = desc,
        .result = {},
        .scale = layoutScale,
        .gesture = desc.gesture ? *desc.gesture : oneFrame,
    };
    DUCT_TRY(Fill(context, panel, desc.style.panel, PanelRounding(context)));
    DUCT_TRY(DrawHeader(context, panel));
    bool focusSearch = false;
    if (OwnsKeyboard(desc) && desc.input.ctrlDown && !desc.input.altDown && !desc.input.shiftDown &&
        !desc.input.textInputActive && context.gesture.phase == Phase::Idle &&
        !std::ranges::any_of(desc.model.rows, &RowModel::editing)) {
        DUCT_TRY_ASSIGN(auto find, dgui::KeyPressed(dguiContext, dgui::Key::F, false));
        focusSearch = find.pressed;
    }
    DUCT_TRY(DrawSearch(context, panel, focusSearch));
    DUCT_TRY(DrawRows(context, panel, projected.Unwrap()));
    if (desc.model.activeTab != Tab::Scene) {
        DUCT_TRY(DrawGroupPopups(context));
        DUCT_TRY(DrawSelectionBar(context, panel));
    }
    return Result<DrawResult>::Ok(std::move(context.result));
}

} // namespace duct::editor::hierarchy
