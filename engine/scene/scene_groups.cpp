#include "engine/scene/scene_world.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"

#include <algorithm>

namespace duct::scene {
namespace {

auto InvalidGroup(std::string_view message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, std::string{message},
                             ErrorSubsystem::Application);
}

auto MissingGroup(std::string_view message) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData, std::string{message},
                             ErrorSubsystem::Application);
}

// index is the destination after removing the source; membership never changes.
template <typename Group, typename Id>
auto MoveGroup(std::vector<Group>& groups, Id id, std::size_t index) -> Result<void> {
    if (index >= groups.size())
        return InvalidGroup("Group insertion index is out of range");
    const auto from = std::ranges::find(groups, id, &Group::id);
    if (from == groups.end())
        return MissingGroup("Group is missing");
    const auto to = groups.begin() + static_cast<std::ptrdiff_t>(index);
    if (from < to)
        std::rotate(from, from + 1, to + 1);
    else if (to < from)
        std::rotate(to, from, from + 1);
    return Result<void>::Ok();
}

auto HasGroupName(std::string_view name) -> bool {
    return name.find_first_not_of(" \t\r\n\f\v") != std::string_view::npos;
}

auto ValidateMembers(const World& world, std::span<const core::SceneEntityId> members)
    -> Result<void> {
    for (auto id : members) {
        if (!world.FindBySceneId(id))
            return Result<void>::Err(ErrorCode::EntityNotFound, "Selection set entity is missing",
                                     ErrorSubsystem::Application);
    }
    return Result<void>::Ok();
}

void AppendUnique(std::vector<core::SceneEntityId>& target,
                  std::span<const core::SceneEntityId> members) {
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> known(target.begin(),
                                                                           target.end());
    for (auto member : members) {
        if (known.insert(member).second)
            target.push_back(member);
    }
}

} // namespace

auto World::GetLayers() const noexcept -> std::span<const SceneLayer> {
    return layers_;
}

auto World::FindLayer(SceneLayerId id) const noexcept -> const SceneLayer* {
    const auto found = std::ranges::find(layers_, id, &SceneLayer::id);
    return found == layers_.end() ? nullptr : &*found;
}

auto World::CreateLayer(std::string name, std::array<std::uint8_t, 3> colorSrgb)
    -> Result<SceneLayerId> {
    const auto id = GenerateSceneLayerIdV4();
    DUCT_TRY(InsertLayerAt({id, std::move(name), colorSrgb}, layers_.size()));
    return Result<SceneLayerId>::Ok(id);
}

auto World::MoveLayer(SceneLayerId id, std::size_t index) -> Result<void> {
    if (id.IsNull() || index == 0)
        return InvalidGroup("Default layer stays first");
    return MoveGroup(layers_, id, index);
}

auto World::InsertLayerAt(SceneLayer layer, std::size_t index) -> Result<void> {
    if (layer.id.IsNull() || FindLayer(layer.id) || !HasGroupName(layer.name) || index == 0 ||
        index > layers_.size())
        return InvalidGroup("Invalid scene layer insertion");
    layers_.insert(layers_.begin() + static_cast<std::ptrdiff_t>(index), std::move(layer));
    return Result<void>::Ok();
}

auto World::RemoveLayer(SceneLayerId id) -> Result<void> {
    if (id.IsNull())
        return InvalidGroup("Cannot remove the Default layer");
    const auto layer = std::ranges::find(layers_, id, &SceneLayer::id);
    if (layer == layers_.end())
        return MissingGroup("Scene layer is missing");
    layers_.erase(layer);
    std::erase_if(entityLayers_, [id](const auto& entry) { return entry.second == id; });
    return Result<void>::Ok();
}

auto World::RenameLayer(SceneLayerId id, std::string name) -> Result<void> {
    if (id.IsNull() || !HasGroupName(name))
        return InvalidGroup("Cannot rename this scene layer");
    const auto layer = std::ranges::find(layers_, id, &SceneLayer::id);
    if (layer == layers_.end())
        return MissingGroup("Scene layer is missing");
    layer->name = std::move(name);
    return Result<void>::Ok();
}

auto World::SetLayerColor(SceneLayerId id, std::array<std::uint8_t, 3> colorSrgb) -> Result<void> {
    const auto layer = std::ranges::find(layers_, id, &SceneLayer::id);
    if (layer == layers_.end())
        return MissingGroup("Scene layer is missing");
    layer->colorSrgb = colorSrgb;
    return Result<void>::Ok();
}

auto World::SetLayerFlags(SceneLayerId id, bool hidden, bool locked) -> Result<void> {
    const auto layer = std::ranges::find(layers_, id, &SceneLayer::id);
    if (layer == layers_.end())
        return MissingGroup("Scene layer is missing");
    layer->hidden = hidden;
    layer->locked = locked;
    return Result<void>::Ok();
}

auto World::GetEntityLayer(core::SceneEntityId entity) const noexcept -> SceneLayerId {
    const auto found = entityLayers_.find(entity);
    return found == entityLayers_.end() ? kDefaultSceneLayerId : found->second;
}

auto World::SetEntityLayer(core::SceneEntityId entity, SceneLayerId layer) -> Result<void> {
    if (!FindBySceneId(entity))
        return Result<void>::Err(ErrorCode::EntityNotFound, "Layer assignment entity is missing",
                                 ErrorSubsystem::Application);
    if (!FindLayer(layer))
        return MissingGroup("Scene layer is missing");
    if (layer.IsNull())
        entityLayers_.erase(entity);
    else
        entityLayers_.insert_or_assign(entity, layer);
    return Result<void>::Ok();
}

auto World::GetSelectionSets() const noexcept -> std::span<const SelectionSet> {
    return selectionSets_;
}

auto World::FindSelectionSet(SelectionSetId id) const noexcept -> const SelectionSet* {
    const auto found = std::ranges::find(selectionSets_, id, &SelectionSet::id);
    return found == selectionSets_.end() ? nullptr : &*found;
}

auto World::CreateSelectionSet(std::string name, std::span<const core::SceneEntityId> members)
    -> Result<SelectionSetId> {
    const auto id = GenerateSelectionSetIdV4();
    DUCT_TRY(InsertSelectionSetAt({id, std::move(name), {members.begin(), members.end()}},
                                  selectionSets_.size()));
    return Result<SelectionSetId>::Ok(id);
}

auto World::MoveSelectionSet(SelectionSetId id, std::size_t index) -> Result<void> {
    return MoveGroup(selectionSets_, id, index);
}

auto World::InsertSelectionSetAt(SelectionSet set, std::size_t index) -> Result<void> {
    if (set.id.IsNull() || FindSelectionSet(set.id) || !HasGroupName(set.name) ||
        index > selectionSets_.size())
        return InvalidGroup("Invalid selection set insertion");
    DUCT_TRY(ValidateMembers(*this, set.members));
    auto members = std::move(set.members);
    set.members.clear();
    AppendUnique(set.members, members);
    selectionSets_.insert(selectionSets_.begin() + static_cast<std::ptrdiff_t>(index),
                          std::move(set));
    return Result<void>::Ok();
}

auto World::RemoveSelectionSet(SelectionSetId id) -> Result<void> {
    if (std::erase_if(selectionSets_, [id](const auto& set) { return set.id == id; }) == 0)
        return MissingGroup("Selection set is missing");
    return Result<void>::Ok();
}

auto World::RenameSelectionSet(SelectionSetId id, std::string name) -> Result<void> {
    if (!HasGroupName(name))
        return InvalidGroup("Selection set name is blank");
    const auto set = std::ranges::find(selectionSets_, id, &SelectionSet::id);
    if (set == selectionSets_.end())
        return MissingGroup("Selection set is missing");
    set->name = std::move(name);
    return Result<void>::Ok();
}

auto World::AddSelectionSetMembers(SelectionSetId id, std::span<const core::SceneEntityId> members)
    -> Result<void> {
    const auto set = std::ranges::find(selectionSets_, id, &SelectionSet::id);
    if (set == selectionSets_.end())
        return MissingGroup("Selection set is missing");
    DUCT_TRY(ValidateMembers(*this, members));
    AppendUnique(set->members, members);
    return Result<void>::Ok();
}

auto World::RemoveSelectionSetMembers(SelectionSetId id,
                                      std::span<const core::SceneEntityId> members)
    -> Result<void> {
    const auto set = std::ranges::find(selectionSets_, id, &SelectionSet::id);
    if (set == selectionSets_.end())
        return MissingGroup("Selection set is missing");
    DUCT_TRY(ValidateMembers(*this, members));
    const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> removed(members.begin(),
                                                                                   members.end());
    std::erase_if(set->members, [&](auto member) { return removed.contains(member); });
    return Result<void>::Ok();
}

auto World::SetSelectionSetMembers(SelectionSetId id, std::span<const core::SceneEntityId> members)
    -> Result<void> {
    const auto set = std::ranges::find(selectionSets_, id, &SelectionSet::id);
    if (set == selectionSets_.end())
        return MissingGroup("Selection set is missing");
    DUCT_TRY(ValidateMembers(*this, members));
    std::vector<core::SceneEntityId> ordered;
    AppendUnique(ordered, members);
    set->members = std::move(ordered);
    return Result<void>::Ok();
}

void World::SwapAuthoredSceneState(World& other) noexcept {
    using std::swap;
    swap(*world_, *other.world_);
    swap(rootOrder_, other.rootOrder_);
    swap(tagIndex_, other.tagIndex_);
    swap(idToEntity_, other.idToEntity_);
    swap(layers_, other.layers_);
    swap(entityLayers_, other.entityLayers_);
    swap(selectionSets_, other.selectionSets_);
    swap(lightmaps_, other.lightmaps_);
    swap(lightmapBakeSettings_, other.lightmapBakeSettings_);
    swap(bakedLightmapAssetId_, other.bakedLightmapAssetId_);
    ++entityHierarchyRevision_;
    ++other.entityHierarchyRevision_;
}

} // namespace duct::scene
