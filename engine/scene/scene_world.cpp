#include "scene_world.h"

#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/transform_dirty.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace duct::scene {

namespace {

auto EnsureTransformDirtyQueue(duct::ecs::World& world) -> TransformDirtyQueue& {
    auto queueResult = world.GetSingleton<TransformDirtyQueue>();
    if (queueResult.IsOk()) {
        return queueResult.Unwrap().get();
    }
    return world.SetSingleton<TransformDirtyQueue>();
}

auto EnsureUnknownComponentStore(duct::ecs::World& world) -> UnknownComponentStore& {
    auto storeResult = world.GetSingleton<UnknownComponentStore>();
    if (storeResult.IsOk()) {
        return storeResult.Unwrap().get();
    }
    return world.SetSingleton<UnknownComponentStore>();
}

void RemoveChildReference(Children& children, duct::ecs::EntityHandle child) {
    children.entities.erase(std::remove(children.entities.begin(), children.entities.end(), child),
                            children.entities.end());
}

auto IsAncestor(duct::ecs::World& world, duct::ecs::EntityHandle entity,
                duct::ecs::EntityHandle target) -> bool {
    auto current = entity;
    // A valid parent chain visits at most every entity once. A damaged cyclic chain
    // still terminates without allocating a visited set.
    for (std::size_t steps = 0; steps < world.GetEntityCount(); ++steps) {
        if (current == target)
            return true;

        auto* parent = world.TryGetComponent<Parent>(current);
        if (parent == nullptr || parent->entity.IsNull())
            break;
        if (!world.IsEntityValid(parent->entity))
            break;
        current = parent->entity;
    }
    return false;
}

} // namespace

World::World(duct::ecs::World& world) : world_(&world) {
    (void)EnsureTransformDirtyQueue(world);
    (void)EnsureUnknownComponentStore(world);
}

auto World::GetWorld() noexcept -> duct::ecs::World& {
    return *world_;
}

auto World::GetWorld() const noexcept -> const duct::ecs::World& {
    return *world_;
}

auto World::SetLightmaps(std::shared_ptr<const LightmapSet> lightmaps) -> duct::Result<void> {
    if (lightmaps) {
        if (lightmaps->atlas.IsNull()) {
            return Result<void>::Err(ErrorCode::InvalidData, "Lightmap set has no atlas",
                                     ErrorSubsystem::ECS);
        }
        for (const auto& [id, surface] : lightmaps->surfaces) {
            if (id.IsNull() || surface.mesh.IsNull() || surface.artifact.IsNull() ||
                !resource::IsValidLightmapUvScaleBias(surface.uvScaleBias)) {
                return Result<void>::Err(ErrorCode::InvalidData, "Invalid lightmap surface",
                                         ErrorSubsystem::ECS);
            }
        }
    }
    lightmaps_ = std::move(lightmaps);
    return Result<void>::Ok();
}

auto World::GetBakedLightmapAssetId() const noexcept -> core::AssetId {
    return bakedLightmapAssetId_;
}

void World::SetBakedLightmapAssetId(core::AssetId id) noexcept {
    bakedLightmapAssetId_ = id;
}

auto ValidateLightmapBakeSettings(LightmapBakeSettings settings) -> Result<void> {
    if (settings.quality != LightmapQuality::Preview && settings.quality != LightmapQuality::Final)
        return Result<void>::Err(ErrorCode::InvalidData, "Unknown Lightmap quality",
                                 ErrorSubsystem::Serialization);
    if (!std::isfinite(settings.texelsPerMeter) || settings.texelsPerMeter <= 0.0F ||
        settings.preferredPageEdge <= 2)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Lightmap density must be positive and finite, and page edge "
                                 "must leave room for the two guard texels",
                                 ErrorSubsystem::Serialization);
    return Result<void>::Ok();
}

auto World::SetLightmapBakeSettings(LightmapBakeSettings settings) -> Result<void> {
    DUCT_TRY(ValidateLightmapBakeSettings(settings));
    lightmapBakeSettings_ = settings;
    return Result<void>::Ok();
}

auto World::CreateEntity() -> duct::Result<duct::ecs::EntityHandle> {
    auto entity = world_->CreateEntity();

    // These adds cannot collide on today's fresh-entity path, but construction
    // still crosses fallible ECS boundaries. Treat any failure as real: roll the
    // half-built entity back so callers never observe a partially constructed one.
    auto transformResult = world_->AddComponent<Transform>(entity);
    if (transformResult.IsErr()) {
        (void)world_->DestroyEntity(entity);
        return duct::Result<duct::ecs::EntityHandle>::Err(std::move(transformResult).TakeError());
    }
    auto localToWorldResult = world_->AddComponent<LocalToWorld>(entity);
    if (localToWorldResult.IsErr()) {
        (void)world_->DestroyEntity(entity);
        return duct::Result<duct::ecs::EntityHandle>::Err(
            std::move(localToWorldResult).TakeError());
    }
    auto dirtyResult = world_->AddComponent<TransformDirty>(entity);
    if (dirtyResult.IsErr()) {
        (void)world_->DestroyEntity(entity);
        return duct::Result<duct::ecs::EntityHandle>::Err(std::move(dirtyResult).TakeError());
    }

    // Mint a fresh persistent identity. A random v4 GUID is correct here: it is
    // persisted on save and reused on load, never derived from path or order.
    auto id = duct::core::GenerateSceneEntityIdV4();
    auto sceneIdResult = world_->AddComponent<SceneId>(entity, SceneId{id});
    if (sceneIdResult.IsErr()) {
        (void)world_->DestroyEntity(entity);
        return duct::Result<duct::ecs::EntityHandle>::Err(std::move(sceneIdResult).TakeError());
    }

    auto markResult = MarkTransformDirty(entity);
    if (markResult.IsErr()) {
        (void)world_->DestroyEntity(entity);
        return duct::Result<duct::ecs::EntityHandle>::Err(std::move(markResult).TakeError());
    }

    // Commit the identity index only once the entity is fully constructed.
    idToEntity_[id] = entity;
    rootOrder_.push_back(entity);
    ++entityHierarchyRevision_;

    return duct::Result<duct::ecs::EntityHandle>::Ok(entity);
}

auto World::CreateEntityWithId(duct::core::SceneEntityId id)
    -> duct::Result<duct::ecs::EntityHandle> {
    if (id.IsNull()) {
        return duct::Result<duct::ecs::EntityHandle>::Err(duct::ErrorCode::InvalidData,
                                                          "SceneEntityId must not be null",
                                                          duct::ErrorSubsystem::Application);
    }
    if (FindBySceneId(id).has_value()) {
        return duct::Result<duct::ecs::EntityHandle>::Err(duct::ErrorCode::AlreadyExists,
                                                          "SceneEntityId already present in scene",
                                                          duct::ErrorSubsystem::Application);
    }

    auto entity = world_->CreateEntity();

    // Same contract as CreateEntity(): any add failure rolls the half-built
    // entity back so a load path never leaves a partially constructed entity.
    auto transformResult = world_->AddComponent<Transform>(entity);
    if (transformResult.IsErr()) {
        (void)world_->DestroyEntity(entity);
        return duct::Result<duct::ecs::EntityHandle>::Err(std::move(transformResult).TakeError());
    }
    auto localToWorldResult = world_->AddComponent<LocalToWorld>(entity);
    if (localToWorldResult.IsErr()) {
        (void)world_->DestroyEntity(entity);
        return duct::Result<duct::ecs::EntityHandle>::Err(
            std::move(localToWorldResult).TakeError());
    }
    auto dirtyResult = world_->AddComponent<TransformDirty>(entity);
    if (dirtyResult.IsErr()) {
        (void)world_->DestroyEntity(entity);
        return duct::Result<duct::ecs::EntityHandle>::Err(std::move(dirtyResult).TakeError());
    }
    auto sceneIdResult = world_->AddComponent<SceneId>(entity, SceneId{id});
    if (sceneIdResult.IsErr()) {
        (void)world_->DestroyEntity(entity);
        return duct::Result<duct::ecs::EntityHandle>::Err(std::move(sceneIdResult).TakeError());
    }

    auto markResult = MarkTransformDirty(entity);
    if (markResult.IsErr()) {
        (void)world_->DestroyEntity(entity);
        return duct::Result<duct::ecs::EntityHandle>::Err(std::move(markResult).TakeError());
    }

    idToEntity_[id] = entity;
    rootOrder_.push_back(entity);
    ++entityHierarchyRevision_;

    return duct::Result<duct::ecs::EntityHandle>::Ok(entity);
}

auto World::MarkTransformDirty(duct::ecs::EntityHandle entity) -> duct::Result<void> {
    return duct::scene::MarkTransformDirty(*world_, entity);
}

auto World::SetTransform(duct::ecs::EntityHandle entity, Transform value) -> duct::Result<void> {
    if (!world_->IsEntityValid(entity)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound,
                                       "Entity not found or invalid",
                                       duct::ErrorSubsystem::Application);
    }

    auto* transform = world_->TryGetComponent<Transform>(entity);
    if (transform == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "Transform component required",
                                       duct::ErrorSubsystem::Application);
    }

    // Validate the full dirty protocol (component + queue singleton) before
    // writing, so a failed mark never leaves a new Transform value behind.
    auto dirtyResult = ValidateTransformDirtyTarget(*world_, entity);
    if (dirtyResult.IsErr()) {
        return dirtyResult;
    }

    *transform = value;
    return MarkTransformDirty(entity);
}

auto World::GetSceneId(duct::ecs::EntityHandle entity) const
    -> std::optional<duct::core::SceneEntityId> {
    auto* sceneId = world_->TryGetComponent<SceneId>(entity);
    if (sceneId == nullptr || sceneId->value.IsNull()) {
        return std::nullopt;
    }
    return sceneId->value;
}

auto World::FindBySceneId(duct::core::SceneEntityId id) const
    -> std::optional<duct::ecs::EntityHandle> {
    if (id.IsNull()) {
        return std::nullopt;
    }
    auto it = idToEntity_.find(id);
    if (it == idToEntity_.end()) {
        return std::nullopt;
    }
    if (!world_->IsEntityValid(it->second)) {
        return std::nullopt;
    }
    auto* sceneId = world_->TryGetComponent<SceneId>(it->second);
    if (sceneId == nullptr || sceneId->value != id) {
        return std::nullopt;
    }
    return it->second;
}

auto World::SetParent(duct::ecs::EntityHandle child, duct::ecs::EntityHandle parent)
    -> duct::Result<void> {
    return SetParentInternal(child, parent, std::nullopt);
}

auto World::SetParentAt(duct::ecs::EntityHandle child, duct::ecs::EntityHandle parent,
                        std::size_t siblingIndex) -> duct::Result<void> {
    if (parent.IsNull()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "SetParentAt requires a non-null parent",
                                       duct::ErrorSubsystem::Application);
    }
    return SetParentInternal(child, parent, siblingIndex);
}

auto World::SetParentInternal(duct::ecs::EntityHandle child, duct::ecs::EntityHandle parent,
                              std::optional<std::size_t> siblingIndex) -> duct::Result<void> {
    if (!world_->IsEntityValid(child)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound, "Child entity not found",
                                       duct::ErrorSubsystem::Application);
    }

    if (parent.IsNull()) {
        return siblingIndex ? ClearParentAt(child, *siblingIndex) : ClearParent(child);
    }

    if (!world_->IsEntityValid(parent)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound, "Parent entity not found",
                                       duct::ErrorSubsystem::Application);
    }

    if (child == parent) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Cannot set entity as its own parent",
                                       duct::ErrorSubsystem::Application);
    }

    // Reject cycles: check if child is an ancestor of parent
    if (IsAncestor(*world_, parent, child)) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Cannot create hierarchy cycle",
                                       duct::ErrorSubsystem::Application);
    }

    auto dirtyResult = ValidateTransformDirtyTarget(*world_, child);
    if (dirtyResult.IsErr()) {
        return dirtyResult;
    }

    auto* oldParentComp = world_->TryGetComponent<Parent>(child);
    const auto oldParent =
        oldParentComp != nullptr ? oldParentComp->entity : duct::ecs::EntityHandle::Null();
    Children* oldChildren = nullptr;
    if (!oldParent.IsNull()) {
        if (!world_->IsEntityValid(oldParent)) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Child references an invalid parent",
                                           duct::ErrorSubsystem::Application);
        }
        oldChildren = world_->TryGetComponent<Children>(oldParent);
        if (oldChildren == nullptr ||
            std::count(oldChildren->entities.begin(), oldChildren->entities.end(), child) != 1) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Parent/Children hierarchy is inconsistent for child",
                                           duct::ErrorSubsystem::Application);
        }
    }

    auto* destinationChildren = world_->TryGetComponent<Children>(parent);
    const auto destinationChildCount = destinationChildren != nullptr
                                           ? std::count(destinationChildren->entities.begin(),
                                                        destinationChildren->entities.end(), child)
                                           : 0;
    if (destinationChildCount > 1) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "Destination Children list contains duplicate child references",
            duct::ErrorSubsystem::Application);
    }
    const bool childAlreadyInDestination = destinationChildCount == 1;
    if (childAlreadyInDestination != (oldParent == parent)) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "Destination Children list disagrees with the child's Parent component",
            duct::ErrorSubsystem::Application);
    }

    const std::size_t destinationSizeAfterRemoval =
        destinationChildren != nullptr
            ? destinationChildren->entities.size() - (childAlreadyInDestination ? 1U : 0U)
            : 0U;
    const std::size_t insertionIndex = siblingIndex.value_or(destinationSizeAfterRemoval);
    if (insertionIndex > destinationSizeAfterRemoval) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Sibling insertion index is out of range",
                                       duct::ErrorSubsystem::Application);
    }

    bool addedParentComponent = false;
    if (oldParentComp == nullptr) {
        auto addParent =
            world_->AddComponent<Parent>(child, Parent{.entity = duct::ecs::EntityHandle::Null()});
        if (addParent.IsErr()) {
            return duct::Result<void>::Err(std::move(addParent).TakeError());
        }
        addedParentComponent = true;
    }

    if (destinationChildren == nullptr) {
        auto addChildren = world_->AddComponent<Children>(parent);
        if (addChildren.IsErr()) {
            auto error = std::move(addChildren).TakeError();
            if (addedParentComponent) {
                auto rollback = world_->RemoveComponent<Parent>(child);
                if (rollback.IsErr()) {
                    error = std::move(error).WithRelated(std::move(rollback).TakeError());
                }
            }
            return duct::Result<void>::Err(std::move(error));
        }
    }

    oldParentComp = world_->TryGetComponent<Parent>(child);
    oldChildren = !oldParent.IsNull() ? world_->TryGetComponent<Children>(oldParent) : nullptr;
    destinationChildren = world_->TryGetComponent<Children>(parent);

    if (oldChildren != nullptr) {
        RemoveChildReference(*oldChildren, child);
    } else {
        std::erase(rootOrder_, child);
    }
    destinationChildren->entities.insert(
        destinationChildren->entities.begin() + static_cast<std::ptrdiff_t>(insertionIndex), child);
    oldParentComp->entity = parent;
    ++entityHierarchyRevision_;

    return MarkTransformDirty(child);
}

auto World::ClearParent(duct::ecs::EntityHandle child) -> duct::Result<void> {
    if (!world_->IsEntityValid(child)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound, "Child entity not found",
                                       duct::ErrorSubsystem::Application);
    }

    if (!GetParent(child).has_value()) {
        return duct::Result<void>::Ok();
    }
    return ClearParentAt(child, GetRootEntities().size());
}

auto World::ClearParentAt(duct::ecs::EntityHandle child, std::size_t rootIndex)
    -> duct::Result<void> {
    if (!world_->IsEntityValid(child)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound, "Child entity not found",
                                       duct::ErrorSubsystem::Application);
    }
    auto roots = GetRootEntities();
    std::erase(roots, child);
    if (rootIndex > roots.size()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Root insertion index is out of range",
                                       duct::ErrorSubsystem::Application);
    }
    DUCT_TRY(ValidateTransformDirtyTarget(*world_, child));
    if (auto* parent = world_->TryGetComponent<Parent>(child); parent && !parent->entity.IsNull()) {
        if (auto* children = world_->TryGetComponent<Children>(parent->entity)) {
            RemoveChildReference(*children, child);
        }
        parent->entity = duct::ecs::EntityHandle::Null();
    }
    roots.insert(roots.begin() + static_cast<std::ptrdiff_t>(rootIndex), child);
    rootOrder_ = std::move(roots);
    ++entityHierarchyRevision_;
    return MarkTransformDirty(child);
}

auto World::GetRootEntities() const -> std::vector<duct::ecs::EntityHandle> {
    std::vector<duct::ecs::EntityHandle> roots;
    roots.reserve(rootOrder_.size());
    for (const auto entity : rootOrder_) {
        if (world_->IsEntityValid(entity) && !GetParent(entity).has_value()) {
            roots.push_back(entity);
        }
    }
    return roots;
}

auto World::GetParent(duct::ecs::EntityHandle entity) const
    -> std::optional<duct::ecs::EntityHandle> {
    if (!world_->IsEntityValid(entity)) {
        return std::nullopt;
    }
    auto* parent = world_->TryGetComponent<Parent>(entity);
    if (parent == nullptr || parent->entity.IsNull()) {
        return std::nullopt;
    }
    return parent->entity;
}

auto World::GetChildren(duct::ecs::EntityHandle entity) const
    -> std::vector<duct::ecs::EntityHandle> {
    std::vector<duct::ecs::EntityHandle> result;
    if (!world_->IsEntityValid(entity)) {
        return result;
    }
    auto* children = world_->TryGetComponent<Children>(entity);
    if (children == nullptr) {
        return result;
    }
    for (auto child : children->entities) {
        if (world_->IsEntityValid(child)) {
            result.push_back(child);
        }
    }
    return result;
}

auto World::SetName(duct::ecs::EntityHandle entity, std::string name) -> duct::Result<void> {
    if (!world_->IsEntityValid(entity)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound, "Entity not found",
                                       duct::ErrorSubsystem::Application);
    }

    auto* existing = world_->TryGetComponent<Name>(entity);
    if (existing != nullptr) {
        if (existing->value == name)
            return duct::Result<void>::Ok();
        existing->value = std::move(name);
    } else {
        auto added = world_->AddComponent<Name>(entity, std::move(name));
        if (added.IsErr()) {
            return duct::Result<void>::Err(std::move(added).TakeError());
        }
    }
    ++entityHierarchyRevision_;
    return duct::Result<void>::Ok();
}

auto World::GetName(duct::ecs::EntityHandle entity) const -> std::string {
    auto* name = world_->TryGetComponent<Name>(entity);
    if (name == nullptr) {
        return {};
    }
    return name->value;
}

auto World::FindByName(std::string_view name) const -> std::vector<duct::ecs::EntityHandle> {
    std::vector<duct::ecs::EntityHandle> result;
    world_->ForEachEntityWith<const Name>([&](duct::ecs::EntityHandle entity, const Name& n) {
        if (n.value == name) {
            result.push_back(entity);
        }
    });
    return result;
}

auto World::SetTag(duct::ecs::EntityHandle entity, std::string tag) -> duct::Result<void> {
    if (!world_->IsEntityValid(entity)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound, "Entity not found",
                                       duct::ErrorSubsystem::Application);
    }

    // Empty tag means remove
    if (tag.empty()) {
        return RemoveTag(entity);
    }

    // Check uniqueness
    auto it = tagIndex_.find(tag);
    if (it != tagIndex_.end() && it->second != entity) {
        // Verify the cached holder still has this tag; direct ECS edits can stale the index.
        auto* indexedTag = world_->TryGetComponent<Tag>(it->second);
        if (indexedTag != nullptr && indexedTag->value == tag) {
            return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                           "Tag already exists on another entity",
                                           duct::ErrorSubsystem::Application);
        }
        tagIndex_.erase(it);
    }

    // Remove old tag from index if present
    auto* existing = world_->TryGetComponent<Tag>(entity);
    if (existing != nullptr && !existing->value.empty()) {
        tagIndex_.erase(existing->value);
    }

    // Set new tag
    if (existing != nullptr) {
        existing->value = tag;
    } else {
        auto added = world_->AddComponent<Tag>(entity, tag);
        if (added.IsErr()) {
            return duct::Result<void>::Err(std::move(added).TakeError());
        }
    }

    tagIndex_[tag] = entity;
    return duct::Result<void>::Ok();
}

auto World::RemoveTag(duct::ecs::EntityHandle entity) -> duct::Result<void> {
    if (!world_->IsEntityValid(entity)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound, "Entity not found",
                                       duct::ErrorSubsystem::Application);
    }

    auto* existing = world_->TryGetComponent<Tag>(entity);
    if (existing != nullptr) {
        if (!existing->value.empty()) {
            tagIndex_.erase(existing->value);
        }
        existing->value.clear();
    }
    return duct::Result<void>::Ok();
}

auto World::FindByTag(std::string_view tag) const -> std::optional<duct::ecs::EntityHandle> {
    auto it = tagIndex_.find(std::string(tag));
    if (it == tagIndex_.end()) {
        return std::nullopt;
    }
    // Verify the entity is still valid
    if (!world_->IsEntityValid(it->second)) {
        return std::nullopt;
    }
    auto* indexedTag = world_->TryGetComponent<Tag>(it->second);
    if (indexedTag == nullptr || indexedTag->value != tag) {
        return std::nullopt;
    }
    return it->second;
}

auto World::RebuildIndices() -> duct::Result<void> {
    ++entityHierarchyRevision_;
    tagIndex_.clear();
    idToEntity_.clear();

    std::vector<duct::ecs::EntityHandle> entitiesWithId;
    world_->ForEachEntityWith<const SceneId>(
        [&](duct::ecs::EntityHandle entity, const SceneId& /*id*/) {
            entitiesWithId.push_back(entity);
        });

    for (auto entity : entitiesWithId) {
        auto* sceneId = world_->TryGetComponent<SceneId>(entity);
        if (sceneId == nullptr || sceneId->value.IsNull()) {
            continue;
        }
        if (!world_->IsEntityValid(entity)) {
            continue;
        }
        auto it = idToEntity_.find(sceneId->value);
        if (it != idToEntity_.end()) {
            return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                           "Duplicate SceneEntityId in scene",
                                           duct::ErrorSubsystem::Application);
        }
        idToEntity_[sceneId->value] = entity;
    }

    std::vector<duct::core::SceneEntityId> missingRoots;
    for (const auto& [id, entity] : idToEntity_) {
        if (!GetParent(entity).has_value()) {
            missingRoots.push_back(id);
        }
    }
    std::unordered_set<duct::core::SceneEntityId, duct::core::SceneEntityIdHash> retained;
    std::erase_if(rootOrder_, [&](auto entity) {
        const auto id = GetSceneId(entity);
        return !id || GetParent(entity).has_value() || !retained.insert(*id).second;
    });
    std::ranges::sort(missingRoots, {}, [](auto id) { return std::pair{id.hi, id.lo}; });
    for (const auto id : missingRoots) {
        if (!retained.contains(id)) {
            rootOrder_.push_back(idToEntity_.at(id));
        }
    }

    std::vector<duct::ecs::EntityHandle> entitiesWithTag;
    world_->ForEachEntityWith<const Tag>([&](duct::ecs::EntityHandle entity, const Tag& /*tag*/) {
        entitiesWithTag.push_back(entity);
    });

    for (auto entity : entitiesWithTag) {
        auto* tag = world_->TryGetComponent<Tag>(entity);
        if (tag == nullptr || tag->value.empty())
            continue;

        if (!world_->IsEntityValid(entity))
            continue;

        auto it = tagIndex_.find(tag->value);
        if (it != tagIndex_.end()) {
            return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                           "Duplicate tag: " + tag->value,
                                           duct::ErrorSubsystem::Application);
        }
        tagIndex_[tag->value] = entity;
    }

    return duct::Result<void>::Ok();
}

auto World::EntityCount() const -> std::size_t {
    std::size_t count = 0;
    world_->ForEachEntityWith<const Transform>(
        [&count](duct::ecs::EntityHandle /*entity*/, const Transform& /*t*/) { ++count; });
    return count;
}

auto World::HasUnknownComponents(duct::core::SceneEntityId id) const -> bool {
    auto storeResult = world_->GetSingleton<UnknownComponentStore>();
    if (storeResult.IsErr()) {
        DUCT_ASSERT(false, "SceneUnknownComponentStore singleton required");
        return false;
    }
    const auto& byEntity = storeResult.Unwrap().get().byEntity;
    return byEntity.find(id) != byEntity.end();
}

auto World::GetUnknownComponents(duct::core::SceneEntityId id) const
    -> std::vector<UnknownComponentRecord> {
    auto storeResult = world_->GetSingleton<UnknownComponentStore>();
    if (storeResult.IsErr()) {
        DUCT_ASSERT(false, "SceneUnknownComponentStore singleton required");
        return {};
    }
    const auto& byEntity = storeResult.Unwrap().get().byEntity;
    auto found = byEntity.find(id);
    if (found == byEntity.end()) {
        return {};
    }
    return found->second;
}

} // namespace duct::scene
