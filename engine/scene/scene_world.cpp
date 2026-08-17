#include "scene_world.h"

#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/transform_dirty.h"

#include <algorithm>
#include <functional>
#include <string>
#include <unordered_set>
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

auto EnsureUnknownComponentStore(duct::ecs::World& world) -> SceneUnknownComponentStore& {
    auto storeResult = world.GetSingleton<SceneUnknownComponentStore>();
    if (storeResult.IsOk()) {
        return storeResult.Unwrap().get();
    }
    return world.SetSingleton<SceneUnknownComponentStore>();
}

auto RequireTransformDirty(duct::ecs::World& world, duct::ecs::EntityHandle entity)
    -> duct::Result<void> {
    if (world.TryGetComponent<TransformDirty>(entity) == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "TransformDirty component required",
                                       duct::ErrorSubsystem::Application);
    }
    return duct::Result<void>::Ok();
}

void RemoveChildReference(Children& children, duct::ecs::EntityHandle child) {
    children.entities.erase(std::remove(children.entities.begin(), children.entities.end(), child),
                            children.entities.end());
}

auto CollectSubtree(
    duct::ecs::World& world, duct::ecs::EntityHandle root,
    std::vector<duct::ecs::EntityHandle>& out,
    std::unordered_set<duct::ecs::EntityHandle, duct::ecs::EntityHandle::Hash>& visited) -> void {
    if (!world.IsEntityValid(root))
        return;
    if (!visited.insert(root).second)
        return;

    auto* children = world.TryGetComponent<Children>(root);
    if (children != nullptr) {
        for (auto child : children->entities) {
            CollectSubtree(world, child, out, visited);
        }
    }
    out.push_back(root);
}

auto IsAncestor(duct::ecs::World& world, duct::ecs::EntityHandle entity,
                duct::ecs::EntityHandle target) -> bool {
    auto current = entity;
    std::vector<duct::ecs::EntityHandle> visited;

    while (true) {
        if (std::find(visited.begin(), visited.end(), current) != visited.end()) {
            return false; // Cycle in chain
        }
        if (current == target)
            return true;
        visited.push_back(current);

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

SceneWorld::SceneWorld(duct::ecs::World& world) : world_(&world) {
    (void)EnsureTransformDirtyQueue(world);
    (void)EnsureUnknownComponentStore(world);
}

auto SceneWorld::GetWorld() noexcept -> duct::ecs::World& {
    return *world_;
}

auto SceneWorld::GetWorld() const noexcept -> const duct::ecs::World& {
    return *world_;
}

auto SceneWorld::CreateEntity() -> duct::Result<duct::ecs::EntityHandle> {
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

    return duct::Result<duct::ecs::EntityHandle>::Ok(entity);
}

auto SceneWorld::CreateEntityWithId(duct::core::SceneEntityId id)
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

    return duct::Result<duct::ecs::EntityHandle>::Ok(entity);
}

auto SceneWorld::MarkTransformDirty(duct::ecs::EntityHandle entity) -> duct::Result<void> {
    return duct::scene::MarkTransformDirty(*world_, entity);
}

auto SceneWorld::SetTransform(duct::ecs::EntityHandle entity, Transform value)
    -> duct::Result<void> {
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

    auto dirtyResult = RequireTransformDirty(*world_, entity);
    if (dirtyResult.IsErr()) {
        return dirtyResult;
    }

    *transform = value;
    return MarkTransformDirty(entity);
}

auto SceneWorld::GetSceneId(duct::ecs::EntityHandle entity) const
    -> std::optional<duct::core::SceneEntityId> {
    auto* sceneId = world_->TryGetComponent<SceneId>(entity);
    if (sceneId == nullptr || sceneId->value.IsNull()) {
        return std::nullopt;
    }
    return sceneId->value;
}

auto SceneWorld::FindBySceneId(duct::core::SceneEntityId id) const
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

auto SceneWorld::DestroyEntity(duct::ecs::EntityHandle entity) -> duct::Result<void> {
    if (!world_->IsEntityValid(entity)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound,
                                       "Entity not found or invalid",
                                       duct::ErrorSubsystem::Application);
    }

    // Collect all descendants (deepest first) with cycle guard
    std::vector<duct::ecs::EntityHandle> subtree;
    std::unordered_set<duct::ecs::EntityHandle, duct::ecs::EntityHandle::Hash> visited;
    CollectSubtree(*world_, entity, subtree, visited);

    // Records die with their entity, otherwise Save would write ghost
    // records. A missing store is a mis-wire, never silently replaced.
    auto storeResult = world_->GetSingleton<SceneUnknownComponentStore>();
    if (storeResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "SceneUnknownComponentStore singleton required",
                                       duct::ErrorSubsystem::Application);
    }
    auto& unknownStore = storeResult.Unwrap().get();

    // Remove all tags and persistent ids from indices for entities being destroyed
    for (auto e : subtree) {
        auto* tag = world_->TryGetComponent<Tag>(e);
        if (tag != nullptr && !tag->value.empty()) {
            tagIndex_.erase(tag->value);
        }
        auto* sceneId = world_->TryGetComponent<SceneId>(e);
        if (sceneId != nullptr && !sceneId->value.IsNull()) {
            idToEntity_.erase(sceneId->value);
            unknownStore.byEntity.erase(sceneId->value);
        }
    }

    // Remove from parent's children list
    auto* parentComp = world_->TryGetComponent<Parent>(entity);
    if (parentComp != nullptr && !parentComp->entity.IsNull()) {
        auto* parentChildren = world_->TryGetComponent<Children>(parentComp->entity);
        if (parentChildren != nullptr) {
            RemoveChildReference(*parentChildren, entity);
        }
    }

    // Destroy entities (deepest first)
    for (auto e : subtree) {
        (void)world_->DestroyEntity(e);
    }

    return duct::Result<void>::Ok();
}

auto SceneWorld::SetParent(duct::ecs::EntityHandle child, duct::ecs::EntityHandle parent)
    -> duct::Result<void> {
    return SetParentInternal(child, parent, std::nullopt);
}

auto SceneWorld::SetParentAt(duct::ecs::EntityHandle child, duct::ecs::EntityHandle parent,
                             std::size_t siblingIndex) -> duct::Result<void> {
    if (parent.IsNull()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "SetParentAt requires a non-null parent",
                                       duct::ErrorSubsystem::Application);
    }
    return SetParentInternal(child, parent, siblingIndex);
}

auto SceneWorld::SetParentInternal(duct::ecs::EntityHandle child, duct::ecs::EntityHandle parent,
                                   std::optional<std::size_t> siblingIndex) -> duct::Result<void> {
    if (!world_->IsEntityValid(child)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound, "Child entity not found",
                                       duct::ErrorSubsystem::Application);
    }

    if (parent.IsNull()) {
        return ClearParent(child);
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
    }
    destinationChildren->entities.insert(
        destinationChildren->entities.begin() + static_cast<std::ptrdiff_t>(insertionIndex), child);
    oldParentComp->entity = parent;

    return MarkTransformDirty(child);
}

auto SceneWorld::ClearParent(duct::ecs::EntityHandle child) -> duct::Result<void> {
    if (!world_->IsEntityValid(child)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound, "Child entity not found",
                                       duct::ErrorSubsystem::Application);
    }

    auto* parentComp = world_->TryGetComponent<Parent>(child);
    if (parentComp != nullptr && !parentComp->entity.IsNull()) {
        auto dirtyResult = ValidateTransformDirtyTarget(*world_, child);
        if (dirtyResult.IsErr()) {
            return dirtyResult;
        }

        // Remove child from old parent's Children
        auto* oldChildren = world_->TryGetComponent<Children>(parentComp->entity);
        if (oldChildren != nullptr) {
            RemoveChildReference(*oldChildren, child);
        }
        parentComp->entity = duct::ecs::EntityHandle::Null();
        return MarkTransformDirty(child);
    }

    return duct::Result<void>::Ok();
}

auto SceneWorld::GetParent(duct::ecs::EntityHandle entity) const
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

auto SceneWorld::GetChildren(duct::ecs::EntityHandle entity) const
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

auto SceneWorld::SetName(duct::ecs::EntityHandle entity, std::string name) -> duct::Result<void> {
    if (!world_->IsEntityValid(entity)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound, "Entity not found",
                                       duct::ErrorSubsystem::Application);
    }

    auto* existing = world_->TryGetComponent<Name>(entity);
    if (existing != nullptr) {
        existing->value = std::move(name);
    } else {
        auto added = world_->AddComponent<Name>(entity, std::move(name));
        if (added.IsErr()) {
            return duct::Result<void>::Err(std::move(added).TakeError());
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneWorld::GetName(duct::ecs::EntityHandle entity) const -> std::string {
    auto* name = world_->TryGetComponent<Name>(entity);
    if (name == nullptr) {
        return {};
    }
    return name->value;
}

auto SceneWorld::FindByName(std::string_view name) const -> std::vector<duct::ecs::EntityHandle> {
    std::vector<duct::ecs::EntityHandle> result;
    world_->ForEachEntityWith<const Name>([&](duct::ecs::EntityHandle entity, const Name& n) {
        if (n.value == name) {
            result.push_back(entity);
        }
    });
    return result;
}

auto SceneWorld::SetTag(duct::ecs::EntityHandle entity, std::string tag) -> duct::Result<void> {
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
        (void)world_->AddComponent<Tag>(entity, tag);
    }

    tagIndex_[tag] = entity;
    return duct::Result<void>::Ok();
}

auto SceneWorld::RemoveTag(duct::ecs::EntityHandle entity) -> duct::Result<void> {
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

auto SceneWorld::FindByTag(std::string_view tag) const -> std::optional<duct::ecs::EntityHandle> {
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

auto SceneWorld::RebuildIndices() -> duct::Result<void> {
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

auto SceneWorld::GetSceneEntityCount() const -> std::size_t {
    std::size_t count = 0;
    world_->ForEachEntityWith<const Transform>(
        [&count](duct::ecs::EntityHandle /*entity*/, const Transform& /*t*/) { ++count; });
    return count;
}

auto SceneWorld::HasUnknownComponents(duct::core::SceneEntityId id) const -> bool {
    auto storeResult = world_->GetSingleton<SceneUnknownComponentStore>();
    if (storeResult.IsErr()) {
        DUCT_ASSERT(false, "SceneUnknownComponentStore singleton required");
        return false;
    }
    const auto& byEntity = storeResult.Unwrap().get().byEntity;
    return byEntity.find(id) != byEntity.end();
}

auto SceneWorld::GetUnknownComponents(duct::core::SceneEntityId id) const
    -> std::vector<UnknownComponentRecord> {
    auto storeResult = world_->GetSingleton<SceneUnknownComponentStore>();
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
