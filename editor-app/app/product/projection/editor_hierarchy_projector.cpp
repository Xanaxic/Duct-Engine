#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_entity_identity.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace duct::editor {

namespace {

auto NameLess(std::string_view left, std::string_view right) -> bool {
    const auto order = std::lexicographical_compare_three_way(
        left.begin(), left.end(), right.begin(), right.end(), [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) <=>
                   std::tolower(static_cast<unsigned char>(b));
        });
    return order == 0 ? left < right : order < 0;
}

struct EntityRecord {
    ecs::EntityHandle handle{};
    core::SceneEntityId id{};
};

} // namespace

auto ValidateHierarchyUiState(const HierarchyUiState& state) -> Result<void> {
    if (state.activeTab > hierarchy::Tab::Sets || !std::isfinite(state.scrollOffset) ||
        state.scrollOffset < 0.0F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Product hierarchy requires a valid tab and a finite non-negative scroll offset",
            ErrorSubsystem::Editor);
    }
    if (std::any_of(state.collapsedEntities.begin(), state.collapsedEntities.end(),
                    [](core::SceneEntityId id) { return id.IsNull(); })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Product hierarchy collapsed state contains a null entity id",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto HierarchyProjection::Project(const HierarchyProjectorInput& input)
    -> Result<HierarchyProjection> {
    if (input.sceneWorld == nullptr || input.uiState == nullptr || input.frame.frameSerial == 0 ||
        input.frame.activeDocumentName.empty()) {
        return Result<HierarchyProjection>::Err(
            ErrorCode::InvalidData,
            "Hierarchy projection requires a live scene, frame, document, and UI state",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateHierarchyUiState(*input.uiState));

    HierarchyProjection projection;
    projection.activeTab_ = input.uiState->activeTab;
    projection.tabEnabled_ = {true, input.capabilities.layers, input.capabilities.selectionSets};
    projection.filter_ = input.uiState->filter;
    projection.scrollOffset_ = input.uiState->scrollOffset;
    projection.sort_ = input.uiState->sort;
    projection.filterMode_ = input.uiState->filterMode;

    std::vector<EntityRecord> entities;
    input.sceneWorld->GetWorld().ForEachEntityWith<const scene::SceneId>(
        [&entities](ecs::EntityHandle handle, const scene::SceneId& sceneId) {
            if (!sceneId.value.IsNull()) {
                entities.push_back({.handle = handle, .id = sceneId.value});
            }
        });
    const auto sortSiblings = [&](std::vector<EntityRecord>& siblings) {
        if (projection.sort_ == hierarchy::Sort::Manual)
            return;
        std::stable_sort(
            siblings.begin(), siblings.end(), [&](const auto& left, const auto& right) {
                const auto& world = *input.sceneWorld;
                if (projection.sort_ == hierarchy::Sort::Type) {
                    const auto a = EntityIdentityKind(world.GetWorld(), left.handle);
                    const auto b = EntityIdentityKind(world.GetWorld(), right.handle);
                    if (a != b)
                        return a < b;
                }
                return NameLess(world.GetName(left.handle), world.GetName(right.handle));
            });
    };

    std::unordered_map<ecs::EntityHandle, core::SceneEntityId, ecs::EntityHandle::Hash> idsByHandle;
    idsByHandle.reserve(entities.size());
    for (const EntityRecord& entity : entities) {
        if (!idsByHandle.emplace(entity.handle, entity.id).second) {
            return Result<HierarchyProjection>::Err(
                ErrorCode::InvalidData, "Hierarchy projection encountered duplicate entities",
                ErrorSubsystem::Editor);
        }
    }

    projection.rowStorage_.push_back({
        .key = UiKey{1},
        .address = {.kind = HierarchyAddressKind::SceneRoot},
        .label = std::string(input.frame.activeDocumentName),
        .kind = hierarchy::RowKind::SceneRoot,
        .expandable = !entities.empty(),
        .expanded = !entities.empty() && input.uiState->sceneRootExpanded,
        .selectable = false,
    });

    std::vector<EntityRecord> roots;
    roots.reserve(entities.size());
    for (const auto handle : input.sceneWorld->GetRootEntities()) {
        if (auto id = idsByHandle.find(handle); id != idsByHandle.end()) {
            roots.push_back({.handle = handle, .id = id->second});
        }
    }
    sortSiblings(roots);

    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> visited;
    std::uint64_t nextKey = 2;
    std::function<Result<void>(const EntityRecord&, std::size_t, bool,
                               std::optional<core::SceneEntityId>)>
        appendEntity;
    appendEntity = [&](const EntityRecord& record, std::size_t depth, bool inheritedHidden,
                       std::optional<core::SceneEntityId> inheritedLock) -> Result<void> {
        if (!visited.insert(record.id).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Hierarchy projection encountered a hierarchy cycle",
                                     ErrorSubsystem::Editor);
        }

        const auto childHandles = input.sceneWorld->GetChildren(record.handle);
        std::vector<EntityRecord> children;
        children.reserve(childHandles.size());
        for (ecs::EntityHandle child : childHandles) {
            const auto found = idsByHandle.find(child);
            if (found == idsByHandle.end()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Hierarchy projection encountered a child without persistent scene identity",
                    ErrorSubsystem::Editor);
            }
            children.push_back({.handle = child, .id = found->second});
        }

        sortSiblings(children);
        const bool locallyHidden = input.hidden && input.hidden->contains(record.id);
        const bool locallyLocked = input.locked && input.locked->contains(record.id);
        const auto lockSource = locallyLocked ? std::optional{record.id} : inheritedLock;
        const auto* layer =
            input.sceneWorld->FindLayer(input.sceneWorld->GetEntityLayer(record.id));
        const bool layerHidden = layer && layer->hidden;
        const bool layerLocked = layer && layer->locked;
        std::string label = input.sceneWorld->GetName(record.handle);
        if (label.empty()) {
            label = FallbackEntityLabel(record.id);
        }
        const auto* edit = !input.readOnly && !lockSource && !layerLocked &&
                                   input.uiState->nameEdit &&
                                   input.uiState->nameEdit->entity == record.id
                               ? &*input.uiState->nameEdit
                               : nullptr;
        projection.rowStorage_.push_back({
            .key = UiKey{nextKey++},
            .address = {.kind = HierarchyAddressKind::Entity, .entity = record.id},
            .label = std::move(label),
            .depth = depth,
            .kind = EntityIdentityKind(input.sceneWorld->GetWorld(), record.handle),
            .expandable = !children.empty(),
            .expanded = !children.empty() && !input.uiState->collapsedEntities.contains(record.id),
            .selected =
                std::find(input.frame.selectedEntities.begin(), input.frame.selectedEntities.end(),
                          record.id) != input.frame.selectedEntities.end(),
            .primary = input.frame.primarySelection == record.id,
            .visible = !locallyHidden && !inheritedHidden && !layerHidden,
            .locked = lockSource.has_value() || layerLocked,
            .selectable = !input.readOnly,
            .visibilityActionEnabled = input.capabilities.visibility && !input.readOnly,
            .lockActionEnabled = input.capabilities.locking && !input.readOnly,
            .editing = edit != nullptr,
            .editingName = edit ? edit->draft : std::string{},
            .editingFocus = edit && edit->focusRequested,
            .locallyHidden = locallyHidden,
            .inheritedHidden = (inheritedHidden || layerHidden) && !locallyHidden,
            .inheritedLocked = (inheritedLock.has_value() || layerLocked) && !locallyLocked,
            .lockSource = lockSource,
            .lockPulseAlpha = input.uiState->pulsingLock == SceneLockSource{record.id}
                                  ? input.uiState->pulseSeconds * 2.0F
                                  : 0.0F,
            .focused = input.uiState->revealEntity == record.id,
        });
        for (const EntityRecord& child : children) {
            DUCT_TRY(appendEntity(child, depth + 1, inheritedHidden || locallyHidden, lockSource));
        }
        return Result<void>::Ok();
    };

    for (const EntityRecord& root : roots) {
        DUCT_TRY(appendEntity(root, 1, false, std::nullopt));
    }
    if (visited.size() != entities.size()) {
        return Result<HierarchyProjection>::Err(
            ErrorCode::InvalidData,
            "Hierarchy projection found entities disconnected by an invalid hierarchy",
            ErrorSubsystem::Editor);
    }

    if (input.uiState->activeTab != hierarchy::Tab::Scene) {
        auto entityRows = std::move(projection.rowStorage_);
        projection.rowStorage_.clear();
        projection.ProjectGroups(input, std::move(entityRows));
    }
    const auto& collapsed = input.uiState->collapsedFilterRows;
    for (auto& row : projection.rowStorage_)
        row.filterCollapsed = row.expandable && collapsed.contains(row.address);
    projection.RebuildViews();
    DUCT_TRY(hierarchy::ValidateModel(projection.model_));
    return Result<HierarchyProjection>::Ok(std::move(projection));
}

HierarchyProjection::HierarchyProjection(HierarchyProjection&& other) noexcept
    : activeTab_(other.activeTab_), tabEnabled_(other.tabEnabled_),
      filter_(std::move(other.filter_)), scrollOffset_(other.scrollOffset_), sort_(other.sort_),
      filterMode_(other.filterMode_), rowStorage_(std::move(other.rowStorage_)),
      selectionName_(std::move(other.selectionName_)), selection_(other.selection_),
      layerPalette_(other.layerPalette_) {
    RebuildViews();
}

auto HierarchyProjection::operator=(HierarchyProjection&& other) noexcept -> HierarchyProjection& {
    if (this == &other) {
        return *this;
    }
    activeTab_ = other.activeTab_;
    tabEnabled_ = other.tabEnabled_;
    filter_ = std::move(other.filter_);
    scrollOffset_ = other.scrollOffset_;
    sort_ = other.sort_;
    filterMode_ = other.filterMode_;
    rowStorage_ = std::move(other.rowStorage_);
    selectionName_ = std::move(other.selectionName_);
    selection_ = other.selection_;
    layerPalette_ = other.layerPalette_;
    RebuildViews();
    return *this;
}

auto HierarchyAddressHash::operator()(const HierarchyAddress& address) const noexcept
    -> std::size_t {
    if (address.kind == HierarchyAddressKind::Entity)
        return core::SceneEntityIdHash{}(address.entity);
    if (const auto* layer = std::get_if<scene::SceneLayerId>(&address.group))
        return scene::SceneLayerIdHash{}(*layer);
    if (const auto* set = std::get_if<scene::SelectionSetId>(&address.group))
        return scene::SelectionSetIdHash{}(*set);
    return 0;
}

void SelectHierarchyTab(HierarchyUiState& state, hierarchy::Tab tab) {
    if (state.activeTab == tab)
        return;
    if (state.filter.empty() && state.filterMode == hierarchy::FilterMode::All) {
        for (const auto row : state.gesture.autoExpanded) {
            if (!row.entity.IsNull())
                state.collapsedEntities.insert(row.entity);
        }
    }
    state.activeTab = tab;
    state.filter.clear();
    state.filterMode = hierarchy::FilterMode::All;
    state.scrollOffset = 0.0F;
    state.gesture = {};
    state.nameEdit.reset();
    state.groupFocus.reset();
    state.collapsedFilterRows.clear();
    state.revealEntity.reset();
}

void LocateHierarchyLock(HierarchyUiState& state, const scene::World& world,
                         SceneLockSource source) {
    if (const auto* layer = std::get_if<scene::SceneLayerId>(&source)) {
        if (!world.FindLayer(*layer))
            return;
        SelectHierarchyTab(state, hierarchy::Tab::Layers);
        state.groupFocus = HierarchyAddress{.kind = HierarchyAddressKind::Group, .group = *layer};
    } else {
        const auto id = std::get<core::SceneEntityId>(source);
        const auto handle = world.FindBySceneId(id);
        if (!handle)
            return;
        SelectHierarchyTab(state, hierarchy::Tab::Scene);
        state.sceneRootExpanded = true;
        for (auto parent = world.GetParent(*handle); parent; parent = world.GetParent(*parent)) {
            if (auto ancestor = world.GetSceneId(*parent))
                state.collapsedEntities.erase(*ancestor);
        }
    }
    state.filter.clear();
    state.filterMode = hierarchy::FilterMode::All;
    state.collapsedFilterRows.clear();
    state.pulsingLock = source;
    state.pulseSeconds = 0.5F;
}

void HierarchyProjection::ProjectGroups(const HierarchyProjectorInput& input,
                                        std::vector<RowStorage> entities) {
    const auto& world = *input.sceneWorld;
    const auto& state = *input.uiState;
    const auto pack = [](const auto& rgb) {
        return dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(rgb[0], rgb[1], rgb[2]));
    };
    std::ranges::transform(scene::kDefaultLayerPaletteSrgb, layerPalette_.begin(), pack);
    std::unordered_map<core::SceneEntityId, const RowStorage*, core::SceneEntityIdHash> byId;
    std::unordered_map<scene::SceneLayerId, std::vector<core::SceneEntityId>,
                       scene::SceneLayerIdHash>
        layerMembers;
    for (const auto& row : entities) {
        if (row.address.kind != HierarchyAddressKind::Entity)
            continue;
        byId.emplace(row.address.entity, &row);
        layerMembers[world.GetEntityLayer(row.address.entity)].push_back(row.address.entity);
        if (row.primary) {
            selectionName_ = row.label;
            selection_.icon = hierarchy::IconForKind(row.kind);
        }
    }
    selection_.count = input.frame.selectedEntities.size();

    std::uint64_t nextKey = 1;
    const auto append = [&](HierarchyGroupId group, std::string_view name,
                            std::span<const core::SceneEntityId> members, bool collapsed,
                            const scene::SceneLayer* layer) {
        const HierarchyAddress address{.kind = HierarchyAddressKind::Group, .group = group};
        const auto groupKey = UiKey{nextKey++};
        const bool editable = !input.readOnly && (!layer || !layer->id.IsNull());
        const bool editing = editable && state.nameEdit && state.nameEdit->group == group &&
                             state.nameEdit->entity.IsNull();
        const auto belongs = [&](auto id) {
            return layer ? world.GetEntityLayer(id) == layer->id
                         : std::ranges::find(members, id) != members.end();
        };
        const auto memberRow = [&](auto id) -> const RowStorage& { return *byId.at(id); };
        const bool hidden =
            layer ? layer->hidden : !members.empty() && std::ranges::all_of(members, [&](auto id) {
                return !memberRow(id).visible;
            });
        const bool locked =
            layer ? layer->locked : !members.empty() && std::ranges::all_of(members, [&](auto id) {
                return memberRow(id).locked;
            });
        const auto selected = input.frame.selectedEntities;
        std::optional<std::size_t> paletteIndex;
        if (layer && editable) {
            const auto it = std::ranges::find(scene::kDefaultLayerPaletteSrgb, layer->colorSrgb);
            if (it != scene::kDefaultLayerPaletteSrgb.end())
                paletteIndex =
                    static_cast<std::size_t>(it - scene::kDefaultLayerPaletteSrgb.begin());
        }
        rowStorage_.push_back({
            .key = groupKey,
            .address = address,
            .label = std::string(name),
            .kind = layer ? hierarchy::RowKind::Layer : hierarchy::RowKind::SelectionSet,
            .expandable = !members.empty(),
            .expanded = !members.empty() && !collapsed,
            .visible = !hidden,
            .locked = locked,
            .selectable = false,
            .visibilityActionEnabled =
                !input.readOnly &&
                (layer || std::ranges::any_of(members,
                                              [&](auto id) {
                                                  const auto& row = memberRow(id);
                                                  return hidden ? row.locallyHidden : row.visible;
                                              })),
            .lockActionEnabled =
                !input.readOnly &&
                (layer || std::ranges::any_of(members,
                                              [&](auto id) {
                                                  const auto& row = memberRow(id);
                                                  return locked ? row.locked && !row.inheritedLocked
                                                                : !row.locked;
                                              })),
            .editing = editing,
            .editingName = editing ? state.nameEdit->draft : std::string{},
            .editingFocus = editing && state.nameEdit->focusRequested,
            .lockPulseAlpha = layer && state.pulsingLock == SceneLockSource{layer->id}
                                  ? state.pulseSeconds * 2.0F
                                  : 0.0F,
            .group =
                hierarchy::GroupRow{
                    .memberCount = members.size(),
                    .color = layer ? pack(layer->id.IsNull()
                                              ? std::array<std::uint8_t, 3>{0x80, 0x80, 0x80}
                                              : layer->colorSrgb)
                                   : 0,
                    .paletteIndex = paletteIndex,
                    .editable = editable,
                    .canAdd = !input.readOnly &&
                              std::ranges::any_of(selected, [&](auto id) { return !belongs(id); }),
                    .canRemove = editable && std::ranges::any_of(selected, belongs)},
            .focused = state.groupFocus == address,
        });
        for (auto id : members) {
            auto row = memberRow(id);
            row.key = UiKey{nextKey++};
            row.depth = 1;
            row.expandable = false;
            row.expanded = false;
            row.address.group = group;
            row.groupKey = groupKey;
            row.focused = state.groupFocus == row.address;
            row.removable = editable;
            row.editing = !input.readOnly && !row.locked && state.nameEdit &&
                          state.nameEdit->entity == id && state.nameEdit->group == group;
            row.editingName = row.editing ? state.nameEdit->draft : std::string{};
            row.editingFocus = row.editing && state.nameEdit->focusRequested;
            rowStorage_.push_back(std::move(row));
        }
    };
    if (activeTab_ == hierarchy::Tab::Layers) {
        for (const auto& layer : world.GetLayers()) {
            append(layer.id, layer.name, layerMembers[layer.id],
                   state.collapsedLayers.contains(layer.id), &layer);
        }
    } else {
        for (const auto& set : world.GetSelectionSets())
            append(set.id, set.name, set.members, state.collapsedSets.contains(set.id), nullptr);
    }
}

void HierarchyProjection::RebuildViews() {
    rows_.clear();
    rows_.reserve(rowStorage_.size());
    for (const RowStorage& row : rowStorage_) {
        rows_.push_back({
            .key = row.key,
            .label = row.label,
            .depth = row.depth,
            .kind = row.kind,
            .expandable = row.expandable,
            .expanded = row.expanded,
            .selected = row.selected,
            .primary = row.primary,
            .visible = row.visible,
            .locked = row.locked,
            .selectable = row.selectable,
            .visibilityActionEnabled = row.visibilityActionEnabled,
            .lockActionEnabled = row.lockActionEnabled,
            .editing = row.editing,
            .editingName = row.editingName,
            .editingFocus = row.editingFocus,
            .entity = row.address.entity,
            .locallyHidden = row.locallyHidden,
            .inheritedHidden = row.inheritedHidden,
            .inheritedLocked = row.inheritedLocked,
            .lockSource = row.lockSource,
            .lockPulseAlpha = row.lockPulseAlpha,
            .group = row.group,
            .groupKey = row.groupKey,
            .focused = row.focused,
            .removable = row.removable,
            .filterCollapsed = row.filterCollapsed,
        });
    }
    selection_.name = selectionName_;
    model_ = {.activeTab = activeTab_,
              .tabEnabled = tabEnabled_,
              .rows = rows_,
              .filter = filter_,
              .scrollOffset = scrollOffset_,
              .sort = sort_,
              .filterMode = filterMode_,
              .selection = selection_,
              .layerPalette = layerPalette_};
}

auto HierarchyProjection::Model() const noexcept -> const hierarchy::Model& {
    return model_;
}

auto HierarchyProjection::Resolve(UiKey key) const -> Result<HierarchyAddress> {
    const auto found = std::find_if(rowStorage_.begin(), rowStorage_.end(),
                                    [key](const RowStorage& row) { return row.key == key; });
    if (found == rowStorage_.end()) {
        return Result<HierarchyAddress>::Err(ErrorCode::InvalidData,
                                             "Hierarchy intent references an unknown UI key",
                                             ErrorSubsystem::Editor);
    }
    return Result<HierarchyAddress>::Ok(found->address);
}

} // namespace duct::editor
