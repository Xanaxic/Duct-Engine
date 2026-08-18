#include "engine/scene/scene_world.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/identity/typed_guid.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/render_visibility.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/velocity.h"
#include "engine/scene/transform_dirty.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::scene::detail {

class SceneSnapshotOperations final {
  public:
    static auto InitializeSnapshotCodecs(SceneWorld& scene) -> duct::Result<void>;
    static auto HasSnapshotCodec(const SceneWorld& scene, duct::ecs::ComponentTypeId type) noexcept
        -> bool;
    static auto GetSnapshotCodecDiagnosticName(const SceneWorld& scene,
                                               duct::ecs::ComponentTypeId type) noexcept
        -> std::optional<std::string_view>;
    static auto CaptureSubtree(SceneWorld& scene, duct::ecs::EntityHandle root)
        -> duct::Result<SceneSubtreeSnapshot>;
    static auto RestoreSubtree(SceneWorld& scene, const SceneSubtreeSnapshot& snapshot)
        -> duct::Result<void>;
    static auto DestroyEntity(SceneWorld& scene, duct::ecs::EntityHandle entity)
        -> duct::Result<void>;

  private:
    using Entity = duct::ecs::EntityHandle;
    using SceneId = duct::core::SceneEntityId;
    using IdIndex = std::unordered_map<SceneId, Entity, duct::core::SceneEntityIdHash>;
    using TagIndex =
        std::unordered_map<std::string, Entity, std::hash<std::string>, std::equal_to<std::string>>;
    using UnknownByEntity = std::unordered_map<SceneId, std::vector<UnknownComponentRecord>,
                                               duct::core::SceneEntityIdHash>;
    using DirtyQueued = std::unordered_set<Entity, Entity::Hash>;

    struct MeshRendererSnapshot {
        duct::core::AssetId meshAssetId{};
        duct::core::AssetId materialAssetId{};
        bool visible = true;
    };

    struct EnvironmentSnapshot {
        duct::core::AssetId environmentAssetId{};
        bool isActive = true;
    };

    struct WorldValidationContext {
        IdIndex observedIds{};
    };

    struct SnapshotValidationContext {
        std::unordered_map<SceneId, std::size_t, duct::core::SceneEntityIdHash> indices{};
        std::unordered_set<std::string, std::hash<std::string>, std::equal_to<std::string>> tags{};
    };

    struct SubtreeVisitContext {
        std::vector<Entity> entities{};
        std::unordered_set<Entity, Entity::Hash> visited{};
    };

    struct HierarchyState {
        Entity entity = Entity::Null();
        bool hasParent = false;
        Entity parent = Entity::Null();
        bool hasChildren = false;
        std::vector<Entity> children{};
    };

    struct RestoreContext {
        SceneWorld& scene;
        SceneUnknownComponentStore& unknownStore;
        TransformDirtyQueue& dirtyQueue;
        IdIndex idsBefore{};
        TagIndex tagsBefore{};
        UnknownByEntity unknownBefore{};
        std::vector<Entity> dirtyEntitiesBefore{};
        DirtyQueued dirtyQueuedBefore{};
        std::vector<HierarchyState> hierarchyBefore{};
        std::vector<Entity> created{};
        IdIndex createdById{};
    };

    struct DestroyContext {
        std::unordered_set<Entity, Entity::Hash> targets{};
        std::vector<SceneId> removedIds{};
        std::vector<std::string> removedTags{};
        Entity externalParent = Entity::Null();
    };

    static auto RegisterDefaultSnapshotCodecs(duct::ecs::ComponentSnapshotRegistry& codecs)
        -> duct::Result<void>;
    static auto RegisterCopyableSnapshotCodecs(duct::ecs::ComponentSnapshotRegistry& codecs)
        -> duct::Result<void>;
    static auto RegisterMeshRendererSnapshotCodec(duct::ecs::ComponentSnapshotRegistry& codecs)
        -> duct::Result<void>;
    static auto RegisterEnvironmentSnapshotCodec(duct::ecs::ComponentSnapshotRegistry& codecs)
        -> duct::Result<void>;
    static auto DefaultAccountedComponentTypes() -> std::unordered_set<duct::ecs::ComponentTypeId>;

    static auto ValidateWorldState(const SceneWorld& scene) -> duct::Result<void>;
    static auto ValidateDirtyQueue(const duct::ecs::World& world) -> duct::Result<void>;
    static auto ValidateSceneIdIndex(const SceneWorld& scene, WorldValidationContext& context)
        -> duct::Result<void>;
    static auto ValidateTagIndex(const SceneWorld& scene) -> duct::Result<void>;
    static auto CollectHierarchyEntities(const duct::ecs::World& world)
        -> std::unordered_set<Entity, Entity::Hash>;
    static auto
    ValidateParentReferences(const duct::ecs::World& world,
                             const std::unordered_set<Entity, Entity::Hash>& hierarchyEntities)
        -> duct::Result<void>;
    static auto
    ValidateChildrenReferences(const duct::ecs::World& world,
                               const std::unordered_set<Entity, Entity::Hash>& hierarchyEntities)
        -> duct::Result<void>;
    static auto
    ValidateParentChains(const duct::ecs::World& world,
                         const std::unordered_set<Entity, Entity::Hash>& hierarchyEntities)
        -> duct::Result<void>;
    static auto ValidateUnknownStore(const duct::ecs::World& world, const IdIndex& observedIds)
        -> duct::Result<void>;

    static auto ValidateSnapshot(const SceneWorld& scene, const SceneSubtreeSnapshot& snapshot)
        -> duct::Result<void>;
    static auto ValidateSnapshotEntities(const SceneWorld& scene,
                                         const SceneSubtreeSnapshot& snapshot,
                                         SnapshotValidationContext& context) -> duct::Result<void>;
    static auto ValidateSnapshotComponents(const SceneWorld& scene,
                                           const SceneSubtreeSnapshot::EntitySnapshot& entity)
        -> duct::Result<void>;
    static auto ValidateSnapshotHierarchy(const SceneWorld& scene,
                                          const SceneSubtreeSnapshot& snapshot,
                                          const SnapshotValidationContext& context)
        -> duct::Result<void>;
    static auto ValidateSnapshotParentGroups(const SceneWorld& scene,
                                             const SceneSubtreeSnapshot& snapshot,
                                             const SnapshotValidationContext& context)
        -> duct::Result<void>;
    static auto ValidateSnapshotParentChains(const SceneSubtreeSnapshot& snapshot,
                                             const SnapshotValidationContext& context)
        -> duct::Result<void>;

    static auto ValidateSubtree(const SceneWorld& scene, Entity root)
        -> duct::Result<std::vector<Entity>>;
    static auto VisitSubtree(const SceneWorld& scene, Entity entity, SubtreeVisitContext& context)
        -> duct::Result<void>;

    static auto CaptureEntity(const SceneWorld& scene, Entity entity,
                              const SceneUnknownComponentStore& unknownStore)
        -> duct::Result<SceneSubtreeSnapshot::EntitySnapshot>;
    static auto CaptureParentMetadata(const SceneWorld& scene, Entity entity,
                                      SceneSubtreeSnapshot::EntitySnapshot& snapshot)
        -> duct::Result<void>;
    static auto CaptureComponents(const SceneWorld& scene, Entity entity,
                                  SceneSubtreeSnapshot::EntitySnapshot& snapshot)
        -> duct::Result<void>;

    static auto PreflightRestore(const SceneWorld& scene, const SceneSubtreeSnapshot& snapshot)
        -> duct::Result<void>;
    static auto CollectRestoreIds(const SceneWorld& scene, const SceneSubtreeSnapshot& snapshot)
        -> duct::Result<std::unordered_set<SceneId, duct::core::SceneEntityIdHash>>;
    static auto ValidateExternalParents(
        const SceneWorld& scene, const SceneSubtreeSnapshot& snapshot,
        const std::unordered_set<SceneId, duct::core::SceneEntityIdHash>& snapshotIds)
        -> duct::Result<void>;
    static auto SaveRestoreState(SceneWorld& scene, RestoreContext& context) -> duct::Result<void>;
    static void CollectHierarchyState(SceneWorld& scene, RestoreContext& context);
    static auto CreateRestoredEntities(const SceneSubtreeSnapshot& snapshot,
                                       RestoreContext& context) -> duct::Result<void>;
    static auto RestoreComponents(const SceneSubtreeSnapshot& snapshot, RestoreContext& context)
        -> duct::Result<void>;
    static auto RestoreNamesAndTags(const SceneSubtreeSnapshot& snapshot, RestoreContext& context)
        -> duct::Result<void>;
    static auto RestoreUnknownComponents(const SceneSubtreeSnapshot& snapshot,
                                         RestoreContext& context) -> duct::Result<void>;
    static auto RestoreHierarchyLinks(const SceneSubtreeSnapshot& snapshot, RestoreContext& context)
        -> duct::Result<void>;
    static auto ApplyRestore(const SceneSubtreeSnapshot& snapshot, RestoreContext& context)
        -> duct::Result<void>;
    static auto RestoreHierarchyState(RestoreContext& context) -> duct::Result<void>;
    static auto Rollback(RestoreContext& context) -> duct::Result<void>;

    static auto CollectDestroyContext(const std::vector<Entity>& subtree, Entity root,
                                      SceneWorld& scene, DestroyContext& context)
        -> duct::Result<void>;
    static auto CleanupDestroyedEntities(SceneWorld& scene, const DestroyContext& context,
                                         SceneUnknownComponentStore& unknownStore,
                                         TransformDirtyQueue& dirtyQueue) -> duct::Result<void>;
};

auto SceneSnapshotOperations::RegisterDefaultSnapshotCodecs(
    duct::ecs::ComponentSnapshotRegistry& codecs) -> duct::Result<void> {
    DUCT_TRY(RegisterCopyableSnapshotCodecs(codecs));
    DUCT_TRY(RegisterMeshRendererSnapshotCodec(codecs));
    DUCT_TRY(RegisterEnvironmentSnapshotCodec(codecs));
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::RegisterCopyableSnapshotCodecs(
    duct::ecs::ComponentSnapshotRegistry& codecs) -> duct::Result<void> {
    DUCT_TRY(codecs.RegisterCopyable<Transform>());
    DUCT_TRY(codecs.RegisterCopyable<DirectionalLight>());
    DUCT_TRY(codecs.RegisterCopyable<Name>());
    DUCT_TRY(codecs.RegisterCopyable<Tag>());
    DUCT_TRY(codecs.RegisterCopyable<Velocity>());
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::RegisterMeshRendererSnapshotCodec(
    duct::ecs::ComponentSnapshotRegistry& codecs) -> duct::Result<void> {
    return codecs.Register<MeshRenderer, MeshRendererSnapshot>(
        "duct::scene::MeshRenderer",
        [](const MeshRenderer& value) -> duct::Result<MeshRendererSnapshot> {
            return duct::Result<MeshRendererSnapshot>::Ok(MeshRendererSnapshot{
                .meshAssetId = value.meshRef.assetId,
                .materialAssetId = value.materialRef.assetId,
                .visible = value.visible,
            });
        },
        [](duct::ecs::World& world, Entity entity,
           const MeshRendererSnapshot& snapshot) -> duct::Result<void> {
            MeshRenderer value{};
            value.meshRef.assetId = snapshot.meshAssetId;
            value.materialRef.assetId = snapshot.materialAssetId;
            value.meshRef.InvalidateCache();
            value.materialRef.InvalidateCache();
            value.visible = snapshot.visible;

            if (auto* existing = world.TryGetComponent<MeshRenderer>(entity); existing != nullptr) {
                *existing = value;
                return duct::Result<void>::Ok();
            }
            auto added = world.AddComponent<MeshRenderer>(entity, value);
            if (added.IsErr()) {
                return duct::Result<void>::Err(std::move(added).TakeError());
            }
            return duct::Result<void>::Ok();
        });
}

auto SceneSnapshotOperations::RegisterEnvironmentSnapshotCodec(
    duct::ecs::ComponentSnapshotRegistry& codecs) -> duct::Result<void> {
    return codecs.Register<EnvironmentComponent, EnvironmentSnapshot>(
        "duct::scene::EnvironmentComponent",
        [](const EnvironmentComponent& value) -> duct::Result<EnvironmentSnapshot> {
            return duct::Result<EnvironmentSnapshot>::Ok(EnvironmentSnapshot{
                .environmentAssetId = value.environment.assetId,
                .isActive = value.isActive,
            });
        },
        [](duct::ecs::World& world, Entity entity,
           const EnvironmentSnapshot& snapshot) -> duct::Result<void> {
            EnvironmentComponent value{};
            value.environment.assetId = snapshot.environmentAssetId;
            value.environment.InvalidateCache();
            value.isActive = snapshot.isActive;

            if (auto* existing = world.TryGetComponent<EnvironmentComponent>(entity);
                existing != nullptr) {
                *existing = value;
                return duct::Result<void>::Ok();
            }
            auto added = world.AddComponent<EnvironmentComponent>(entity, value);
            if (added.IsErr()) {
                return duct::Result<void>::Err(std::move(added).TakeError());
            }
            return duct::Result<void>::Ok();
        });
}

auto SceneSnapshotOperations::DefaultAccountedComponentTypes()
    -> std::unordered_set<duct::ecs::ComponentTypeId> {
    return {
        duct::ecs::ComponentTypeIdOf<duct::scene::SceneId>(),
        duct::ecs::ComponentTypeIdOf<LocalToWorld>(),
        duct::ecs::ComponentTypeIdOf<TransformDirty>(),
        duct::ecs::ComponentTypeIdOf<Parent>(),
        duct::ecs::ComponentTypeIdOf<Children>(),
        duct::ecs::ComponentTypeIdOf<RenderVisibility>(),
        duct::ecs::ComponentTypeIdOf<Transform>(),
        duct::ecs::ComponentTypeIdOf<DirectionalLight>(),
        duct::ecs::ComponentTypeIdOf<Name>(),
        duct::ecs::ComponentTypeIdOf<Tag>(),
        duct::ecs::ComponentTypeIdOf<Velocity>(),
        duct::ecs::ComponentTypeIdOf<MeshRenderer>(),
        duct::ecs::ComponentTypeIdOf<EnvironmentComponent>(),
    };
}

auto SceneSnapshotOperations::InitializeSnapshotCodecs(SceneWorld& scene) -> duct::Result<void> {
    if (scene.snapshotCodecsInitialized_) {
        return duct::Result<void>::Ok();
    }
    if (scene.world_ == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidState, "SceneWorld has no ECS World",
                                       duct::ErrorSubsystem::Application);
    }

    duct::ecs::ComponentSnapshotRegistry codecs;
    DUCT_TRY(RegisterDefaultSnapshotCodecs(codecs));
    scene.snapshotCodecs_ = std::move(codecs);
    scene.accountedComponentTypes_ = DefaultAccountedComponentTypes();
    scene.snapshotCodecsInitialized_ = true;
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::HasSnapshotCodec(const SceneWorld& scene,
                                               duct::ecs::ComponentTypeId type) noexcept -> bool {
    return scene.snapshotCodecs_.Contains(type);
}

auto SceneSnapshotOperations::GetSnapshotCodecDiagnosticName(
    const SceneWorld& scene, duct::ecs::ComponentTypeId type) noexcept
    -> std::optional<std::string_view> {
    return scene.snapshotCodecs_.GetDiagnosticName(type);
}

auto SceneSnapshotOperations::ValidateDirtyQueue(const duct::ecs::World& world)
    -> duct::Result<void> {
    auto queueResult = world.GetSingleton<TransformDirtyQueue>();
    if (queueResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "TransformDirtyQueue singleton required",
                                       duct::ErrorSubsystem::Application);
    }

    const auto& queue = queueResult.Unwrap().get();
    std::unordered_set<Entity, Entity::Hash> listed;
    listed.reserve(queue.entities.size());
    for (const auto entity : queue.entities) {
        if (!world.IsEntityValid(entity)) {
            return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound,
                                           "TransformDirtyQueue contains an invalid entity",
                                           duct::ErrorSubsystem::Application);
        }
        if (!listed.insert(entity).second) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "TransformDirtyQueue contains a duplicate entity",
                                           duct::ErrorSubsystem::Application);
        }
        if (queue.queued.find(entity) == queue.queued.end()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "TransformDirtyQueue vector and queued set disagree",
                                           duct::ErrorSubsystem::Application);
        }
    }
    if (listed.size() != queue.queued.size()) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "TransformDirtyQueue vector and queued set have different sizes",
            duct::ErrorSubsystem::Application);
    }
    for (const auto entity : queue.queued) {
        if (listed.find(entity) == listed.end()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "TransformDirtyQueue queued set contains an unlisted entity",
                duct::ErrorSubsystem::Application);
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateSceneIdIndex(const SceneWorld& scene,
                                                   WorldValidationContext& context)
    -> duct::Result<void> {
    const auto& world = *scene.world_;
    duct::Result<void> validation = duct::Result<void>::Ok();
    world.ForEachEntityWith<const duct::scene::SceneId>(
        [&](Entity entity, const duct::scene::SceneId& sceneId) {
            if (validation.IsErr()) {
                return;
            }
            if (sceneId.value.IsNull()) {
                validation =
                    duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                            "SceneId component contains a null persistent identity",
                                            duct::ErrorSubsystem::Application);
                return;
            }
            if (!context.observedIds.emplace(sceneId.value, entity).second) {
                validation = duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                                     "Duplicate SceneEntityId in scene",
                                                     duct::ErrorSubsystem::Application);
            }
        });
    if (validation.IsErr()) {
        return validation;
    }
    if (context.observedIds.size() != scene.idToEntity_.size()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "SceneEntityId index does not match ECS components",
                                       duct::ErrorSubsystem::Application);
    }
    for (const auto& [id, entity] : context.observedIds) {
        const auto indexed = scene.idToEntity_.find(id);
        if (indexed == scene.idToEntity_.end() || indexed->second != entity ||
            !world.IsEntityValid(entity)) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "SceneEntityId index disagrees with ECS components",
                                           duct::ErrorSubsystem::Application);
        }
    }
    for (const auto& [id, entity] : scene.idToEntity_) {
        const auto observed = context.observedIds.find(id);
        if (observed == context.observedIds.end() || observed->second != entity ||
            !world.IsEntityValid(entity)) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "SceneEntityId index contains a stale entry",
                                           duct::ErrorSubsystem::Application);
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateTagIndex(const SceneWorld& scene) -> duct::Result<void> {
    const auto& world = *scene.world_;
    TagIndex observedTags;
    duct::Result<void> validation = duct::Result<void>::Ok();
    world.ForEachEntityWith<const Tag>([&](Entity entity, const Tag& tag) {
        if (validation.IsErr() || tag.value.empty()) {
            return;
        }
        if (!observedTags.emplace(tag.value, entity).second) {
            validation = duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                                 "Duplicate tag in scene: " + tag.value,
                                                 duct::ErrorSubsystem::Application);
        }
    });
    if (validation.IsErr()) {
        return validation;
    }
    if (observedTags.size() != scene.tagIndex_.size()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Tag index does not match ECS components",
                                       duct::ErrorSubsystem::Application);
    }
    for (const auto& [tag, entity] : observedTags) {
        const auto indexed = scene.tagIndex_.find(tag);
        if (indexed == scene.tagIndex_.end() || indexed->second != entity ||
            !world.IsEntityValid(entity)) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Tag index disagrees with ECS components",
                                           duct::ErrorSubsystem::Application);
        }
    }
    for (const auto& [tag, entity] : scene.tagIndex_) {
        const auto observed = observedTags.find(tag);
        if (observed == observedTags.end() || observed->second != entity ||
            !world.IsEntityValid(entity)) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Tag index contains a stale entry",
                                           duct::ErrorSubsystem::Application);
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::CollectHierarchyEntities(const duct::ecs::World& world)
    -> std::unordered_set<Entity, Entity::Hash> {
    std::unordered_set<Entity, Entity::Hash> entities;
    world.ForEachEntityWith<const Parent>(
        [&](Entity entity, const Parent&) { entities.insert(entity); });
    world.ForEachEntityWith<const Children>(
        [&](Entity entity, const Children&) { entities.insert(entity); });
    return entities;
}

auto SceneSnapshotOperations::ValidateParentReferences(
    const duct::ecs::World& world,
    const std::unordered_set<Entity, Entity::Hash>& hierarchyEntities) -> duct::Result<void> {
    for (const auto entity : hierarchyEntities) {
        const auto* parent = world.TryGetComponent<Parent>(entity);
        if (parent == nullptr || parent->entity.IsNull()) {
            continue;
        }
        if (!world.IsEntityValid(parent->entity)) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Parent component references an invalid entity",
                                           duct::ErrorSubsystem::Application);
        }
        const auto* parentChildren = world.TryGetComponent<Children>(parent->entity);
        if (parentChildren == nullptr || std::count(parentChildren->entities.begin(),
                                                    parentChildren->entities.end(), entity) != 1) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Parent/Children components disagree",
                                           duct::ErrorSubsystem::Application);
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateChildrenReferences(
    const duct::ecs::World& world,
    const std::unordered_set<Entity, Entity::Hash>& hierarchyEntities) -> duct::Result<void> {
    for (const auto entity : hierarchyEntities) {
        const auto* children = world.TryGetComponent<Children>(entity);
        if (children == nullptr) {
            continue;
        }
        std::unordered_set<Entity, Entity::Hash> childSet;
        childSet.reserve(children->entities.size());
        for (const auto child : children->entities) {
            if (!world.IsEntityValid(child)) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::EntityNotFound,
                    "Children component contains an invalid child entity",
                    duct::ErrorSubsystem::Application);
            }
            if (!childSet.insert(child).second) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "Children component contains a duplicate child",
                                               duct::ErrorSubsystem::Application);
            }
            const auto* childParent = world.TryGetComponent<Parent>(child);
            if (childParent == nullptr || childParent->entity != entity) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "Children component disagrees with a child Parent component",
                    duct::ErrorSubsystem::Application);
            }
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateParentChains(
    const duct::ecs::World& world,
    const std::unordered_set<Entity, Entity::Hash>& hierarchyEntities) -> duct::Result<void> {
    for (const auto start : hierarchyEntities) {
        std::unordered_set<Entity, Entity::Hash> chain;
        auto current = start;
        while (world.IsEntityValid(current)) {
            if (!chain.insert(current).second) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "Scene hierarchy contains a parent cycle",
                                               duct::ErrorSubsystem::Application);
            }
            const auto* parent = world.TryGetComponent<Parent>(current);
            if (parent == nullptr || parent->entity.IsNull()) {
                break;
            }
            if (!world.IsEntityValid(parent->entity)) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "Scene hierarchy contains an invalid parent link",
                                               duct::ErrorSubsystem::Application);
            }
            current = parent->entity;
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateUnknownStore(const duct::ecs::World& world,
                                                   const IdIndex& observedIds)
    -> duct::Result<void> {
    auto storeResult = world.GetSingleton<SceneUnknownComponentStore>();
    if (storeResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "SceneUnknownComponentStore singleton required",
                                       duct::ErrorSubsystem::Application);
    }
    for (const auto& [id, records] : storeResult.Unwrap().get().byEntity) {
        if (id.IsNull() || observedIds.find(id) == observedIds.end()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "SceneUnknownComponentStore contains a record for a missing SceneEntityId",
                duct::ErrorSubsystem::Application);
        }
        (void)records;
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateWorldState(const SceneWorld& scene) -> duct::Result<void> {
    if (scene.world_ == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidState, "SceneWorld has no ECS World",
                                       duct::ErrorSubsystem::Application);
    }
    const auto& world = *scene.world_;
    DUCT_TRY(ValidateDirtyQueue(world));

    WorldValidationContext context;
    DUCT_TRY(ValidateSceneIdIndex(scene, context));
    DUCT_TRY(ValidateTagIndex(scene));

    const auto hierarchyEntities = CollectHierarchyEntities(world);
    DUCT_TRY(ValidateParentReferences(world, hierarchyEntities));
    DUCT_TRY(ValidateChildrenReferences(world, hierarchyEntities));
    DUCT_TRY(ValidateParentChains(world, hierarchyEntities));
    DUCT_TRY(ValidateUnknownStore(world, context.observedIds));
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateSnapshotComponents(
    const SceneWorld& scene, const SceneSubtreeSnapshot::EntitySnapshot& entity)
    -> duct::Result<void> {
    std::unordered_set<duct::ecs::ComponentTypeId> componentTypes;
    bool hasNameBlob = false;
    bool hasTagBlob = false;
    for (const auto& component : entity.components) {
        if (!component.blob.IsValid() || component.blob.Type() != component.type ||
            !scene.snapshotCodecs_.Contains(component.type) || component.diagnosticName.empty()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::ComponentTypeMismatch,
                "Scene subtree snapshot component blob identity or codec is invalid",
                duct::ErrorSubsystem::Application);
        }
        if (!componentTypes.insert(component.type).second) {
            return duct::Result<void>::Err(
                duct::ErrorCode::AlreadyExists,
                "Scene subtree snapshot contains duplicate component records",
                duct::ErrorSubsystem::Application);
        }
        hasNameBlob |= component.type == duct::ecs::ComponentTypeIdOf<Name>();
        hasTagBlob |= component.type == duct::ecs::ComponentTypeIdOf<Tag>();
    }
    if (hasNameBlob != entity.name.has_value() || hasTagBlob != entity.tag.has_value()) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "Scene subtree snapshot Name/Tag metadata disagrees with component blobs",
            duct::ErrorSubsystem::Application);
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateSnapshotEntities(const SceneWorld& scene,
                                                       const SceneSubtreeSnapshot& snapshot,
                                                       SnapshotValidationContext& context)
    -> duct::Result<void> {
    if (!scene.snapshotCodecsInitialized_) {
        return duct::Result<void>::Err(duct::ErrorCode::NotInitialized,
                                       "Scene snapshot codecs are not initialized",
                                       duct::ErrorSubsystem::Application);
    }
    if (snapshot.entities.empty() || snapshot.rootId.IsNull()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Scene subtree snapshot is empty or has a null root",
                                       duct::ErrorSubsystem::Application);
    }

    context.indices.reserve(snapshot.entities.size());
    bool rootFound = false;
    for (std::size_t index = 0; index < snapshot.entities.size(); ++index) {
        const auto& entity = snapshot.entities[index];
        if (entity.id.IsNull()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Scene subtree snapshot contains a null SceneEntityId",
                                           duct::ErrorSubsystem::Application);
        }
        if (!context.indices.emplace(entity.id, index).second) {
            return duct::Result<void>::Err(
                duct::ErrorCode::AlreadyExists,
                "Scene subtree snapshot contains duplicate SceneEntityId",
                duct::ErrorSubsystem::Application);
        }
        rootFound |= entity.id == snapshot.rootId;
        if (!entity.parentId.has_value() && entity.siblingIndex.has_value()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "Scene subtree snapshot has a sibling index without a parent",
                duct::ErrorSubsystem::Application);
        }
        if (entity.parentId.has_value() && entity.parentId->IsNull()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Scene subtree snapshot has a null parent id",
                                           duct::ErrorSubsystem::Application);
        }
        if (entity.tag.has_value() && !entity.tag->empty() &&
            !context.tags.insert(*entity.tag).second) {
            return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                           "Scene subtree snapshot contains duplicate Tag",
                                           duct::ErrorSubsystem::Application);
        }
        if (!entity.hasUnknownComponents && !entity.unknownComponents.empty()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "Scene subtree snapshot has unknown records without an unknown marker",
                duct::ErrorSubsystem::Application);
        }
        DUCT_TRY(ValidateSnapshotComponents(scene, entity));
    }
    if (!rootFound) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound,
                                       "Scene subtree snapshot root id is not present",
                                       duct::ErrorSubsystem::Application);
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateSnapshotParentGroups(const SceneWorld& scene,
                                                           const SceneSubtreeSnapshot& snapshot,
                                                           const SnapshotValidationContext& context)
    -> duct::Result<void> {
    std::unordered_map<SceneId, std::vector<std::size_t>, duct::core::SceneEntityIdHash>
        childrenByParent;
    for (std::size_t index = 0; index < snapshot.entities.size(); ++index) {
        const auto& entity = snapshot.entities[index];
        if (index == context.indices.at(snapshot.rootId)) {
            if (entity.parentId.has_value() &&
                context.indices.find(*entity.parentId) != context.indices.end()) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "Scene subtree snapshot root cannot have an internal parent",
                    duct::ErrorSubsystem::Application);
            }
        } else if (!entity.parentId.has_value()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Non-root scene subtree snapshot entity has no parent",
                                           duct::ErrorSubsystem::Application);
        }
        if (!entity.parentId.has_value()) {
            continue;
        }
        childrenByParent[*entity.parentId].push_back(index);
        if (context.indices.find(*entity.parentId) == context.indices.end() &&
            entity.id != snapshot.rootId) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "Only the snapshot root may reference an external parent",
                duct::ErrorSubsystem::Application);
        }
        if (!entity.siblingIndex.has_value()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Parented scene subtree entity has no sibling index",
                                           duct::ErrorSubsystem::Application);
        }
    }

    for (const auto& [parentId, childIndices] : childrenByParent) {
        const auto currentParent = scene.FindBySceneId(parentId);
        if (currentParent.has_value()) {
            const auto* children = scene.world_->TryGetComponent<Children>(*currentParent);
            if (children == nullptr) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "External snapshot parent has no Children component",
                                               duct::ErrorSubsystem::Application);
            }
            for (const auto childIndex : childIndices) {
                if (*snapshot.entities[childIndex].siblingIndex > children->entities.size()) {
                    return duct::Result<void>::Err(
                        duct::ErrorCode::InvalidData,
                        "Snapshot sibling index exceeds the external parent child list",
                        duct::ErrorSubsystem::Application);
                }
            }
            continue;
        }

        std::vector<bool> occupied(childIndices.size(), false);
        for (const auto childIndex : childIndices) {
            const auto siblingIndex = *snapshot.entities[childIndex].siblingIndex;
            if (siblingIndex >= occupied.size() || occupied[siblingIndex]) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "Snapshot sibling indices are not a complete unique order",
                    duct::ErrorSubsystem::Application);
            }
            occupied[siblingIndex] = true;
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateSnapshotParentChains(const SceneSubtreeSnapshot& snapshot,
                                                           const SnapshotValidationContext& context)
    -> duct::Result<void> {
    for (const auto& entity : snapshot.entities) {
        if (entity.id == snapshot.rootId) {
            continue;
        }
        std::unordered_set<SceneId, duct::core::SceneEntityIdHash> chain;
        auto current = entity.id;
        while (current != snapshot.rootId) {
            if (!chain.insert(current).second) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "Scene subtree snapshot contains a parent cycle",
                                               duct::ErrorSubsystem::Application);
            }
            const auto currentIndex = context.indices.find(current);
            if (currentIndex == context.indices.end() ||
                !snapshot.entities[currentIndex->second].parentId.has_value()) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "Scene subtree snapshot contains a disconnected entity",
                    duct::ErrorSubsystem::Application);
            }
            current = *snapshot.entities[currentIndex->second].parentId;
            if (context.indices.find(current) == context.indices.end()) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "Scene subtree snapshot contains an unresolved internal parent",
                    duct::ErrorSubsystem::Application);
            }
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateSnapshotHierarchy(const SceneWorld& scene,
                                                        const SceneSubtreeSnapshot& snapshot,
                                                        const SnapshotValidationContext& context)
    -> duct::Result<void> {
    DUCT_TRY(ValidateSnapshotParentGroups(scene, snapshot, context));
    return ValidateSnapshotParentChains(snapshot, context);
}

auto SceneSnapshotOperations::ValidateSnapshot(const SceneWorld& scene,
                                               const SceneSubtreeSnapshot& snapshot)
    -> duct::Result<void> {
    SnapshotValidationContext context;
    DUCT_TRY(ValidateSnapshotEntities(scene, snapshot, context));
    return ValidateSnapshotHierarchy(scene, snapshot, context);
}

auto SceneSnapshotOperations::VisitSubtree(const SceneWorld& scene, Entity entity,
                                           SubtreeVisitContext& context) -> duct::Result<void> {
    if (!scene.world_->IsEntityValid(entity)) {
        return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound,
                                       "Scene hierarchy references an invalid entity",
                                       duct::ErrorSubsystem::Application);
    }
    if (!context.visited.insert(entity).second) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Scene hierarchy contains a cycle or duplicate child",
                                       duct::ErrorSubsystem::Application);
    }
    if (!scene.GetSceneId(entity).has_value()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Scene hierarchy entity has no indexed SceneId",
                                       duct::ErrorSubsystem::Application);
    }
    context.entities.push_back(entity);

    const auto* children = scene.world_->TryGetComponent<Children>(entity);
    if (children == nullptr) {
        return duct::Result<void>::Ok();
    }
    std::unordered_set<Entity, Entity::Hash> localChildren;
    localChildren.reserve(children->entities.size());
    for (const auto child : children->entities) {
        if (!localChildren.insert(child).second) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Scene hierarchy contains a duplicate child reference",
                                           duct::ErrorSubsystem::Application);
        }
        const auto* parent = scene.world_->TryGetComponent<Parent>(child);
        if (parent == nullptr || parent->entity != entity) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Scene Parent/Children components disagree",
                                           duct::ErrorSubsystem::Application);
        }
        DUCT_TRY(VisitSubtree(scene, child, context));
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateSubtree(const SceneWorld& scene, Entity root)
    -> duct::Result<std::vector<Entity>> {
    auto worldValidation = ValidateWorldState(scene);
    if (worldValidation.IsErr()) {
        return duct::Result<std::vector<Entity>>::Err(std::move(worldValidation).TakeError());
    }
    if (!scene.world_->IsEntityValid(root)) {
        return duct::Result<std::vector<Entity>>::Err(duct::ErrorCode::EntityNotFound,
                                                      "Root entity not found or invalid",
                                                      duct::ErrorSubsystem::Application);
    }

    SubtreeVisitContext context;
    auto visitResult = VisitSubtree(scene, root, context);
    if (visitResult.IsErr()) {
        return duct::Result<std::vector<Entity>>::Err(std::move(visitResult).TakeError());
    }
    return duct::Result<std::vector<Entity>>::Ok(std::move(context.entities));
}

auto SceneSnapshotOperations::CaptureParentMetadata(const SceneWorld& scene, Entity entity,
                                                    SceneSubtreeSnapshot::EntitySnapshot& snapshot)
    -> duct::Result<void> {
    const auto* parent = scene.world_->TryGetComponent<Parent>(entity);
    if (parent == nullptr || parent->entity.IsNull()) {
        return duct::Result<void>::Ok();
    }
    const auto parentId = scene.GetSceneId(parent->entity);
    const auto* parentChildren = scene.world_->TryGetComponent<Children>(parent->entity);
    if (!parentId.has_value() || parentChildren == nullptr) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Scene subtree parent is not persistently resolvable",
                                       duct::ErrorSubsystem::Application);
    }
    const auto found =
        std::find(parentChildren->entities.begin(), parentChildren->entities.end(), entity);
    if (found == parentChildren->entities.end()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Scene subtree sibling index is not persistently resolvable",
                                       duct::ErrorSubsystem::Application);
    }
    snapshot.parentId = *parentId;
    snapshot.siblingIndex =
        static_cast<std::size_t>(std::distance(parentChildren->entities.begin(), found));
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::CaptureComponents(const SceneWorld& scene, Entity entity,
                                                SceneSubtreeSnapshot::EntitySnapshot& snapshot)
    -> duct::Result<void> {
    const auto sceneId = scene.GetSceneId(entity);
    if (!sceneId.has_value()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "Scene subtree entity has no persistent SceneEntityId",
                                       duct::ErrorSubsystem::Application);
    }
    auto componentResult = scene.world_->ForEachComponentOnEntity(
        entity, [&](const duct::ecs::ComponentPresence& component) -> duct::Result<void> {
            if (scene.snapshotCodecs_.Contains(component.type)) {
                auto blobResult = scene.snapshotCodecs_.Clone(component.type, component.instance);
                if (blobResult.IsErr()) {
                    return duct::Result<void>::Err(std::move(blobResult).TakeError());
                }
                snapshot.components.push_back(SceneSubtreeSnapshot::ComponentSnapshot{
                    .type = component.type,
                    .diagnosticName = std::string(component.diagnosticName),
                    .blob = std::move(blobResult).Unwrap(),
                });
                return duct::Result<void>::Ok();
            }
            if (scene.accountedComponentTypes_.find(component.type) !=
                scene.accountedComponentTypes_.end()) {
                return duct::Result<void>::Ok();
            }
            return duct::Result<void>::Err(duct::ErrorCode::ComponentTypeNotFound,
                                           "No Scene snapshot codec is registered for component " +
                                               std::string(component.diagnosticName) +
                                               " on SceneEntityId " +
                                               duct::core::FormatGuid(*sceneId),
                                           duct::ErrorSubsystem::Application);
        });
    if (componentResult.IsErr()) {
        return duct::Result<void>::Err(std::move(componentResult).TakeError());
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::CaptureEntity(const SceneWorld& scene, Entity entity,
                                            const SceneUnknownComponentStore& unknownStore)
    -> duct::Result<SceneSubtreeSnapshot::EntitySnapshot> {
    const auto sceneId = scene.GetSceneId(entity);
    if (!sceneId.has_value()) {
        return duct::Result<SceneSubtreeSnapshot::EntitySnapshot>::Err(
            duct::ErrorCode::InvalidData, "Scene subtree entity has no persistent SceneEntityId",
            duct::ErrorSubsystem::Application);
    }

    SceneSubtreeSnapshot::EntitySnapshot snapshot;
    snapshot.id = *sceneId;
    DUCT_TRY(CaptureParentMetadata(scene, entity, snapshot));
    if (const auto* name = scene.world_->TryGetComponent<Name>(entity); name != nullptr) {
        snapshot.name = name->value;
    }
    if (const auto* tag = scene.world_->TryGetComponent<Tag>(entity); tag != nullptr) {
        snapshot.tag = tag->value;
    }

    const auto unknown = unknownStore.byEntity.find(*sceneId);
    if (unknown != unknownStore.byEntity.end()) {
        snapshot.hasUnknownComponents = true;
        snapshot.unknownComponents = unknown->second;
    }
    DUCT_TRY(CaptureComponents(scene, entity, snapshot));
    return duct::Result<SceneSubtreeSnapshot::EntitySnapshot>::Ok(std::move(snapshot));
}

auto SceneSnapshotOperations::CaptureSubtree(SceneWorld& scene, Entity root)
    -> duct::Result<SceneSubtreeSnapshot> {
    if (!scene.snapshotCodecsInitialized_) {
        return duct::Result<SceneSubtreeSnapshot>::Err(duct::ErrorCode::NotInitialized,
                                                       "Scene snapshot codecs are not initialized",
                                                       duct::ErrorSubsystem::Application);
    }

    auto subtreeResult = ValidateSubtree(scene, root);
    if (subtreeResult.IsErr()) {
        return duct::Result<SceneSubtreeSnapshot>::Err(std::move(subtreeResult).TakeError());
    }
    const auto entities = std::move(subtreeResult).Unwrap();
    const auto rootId = scene.GetSceneId(root);
    if (!rootId.has_value()) {
        return duct::Result<SceneSubtreeSnapshot>::Err(
            duct::ErrorCode::InvalidData, "Scene subtree root has no persistent SceneEntityId",
            duct::ErrorSubsystem::Application);
    }
    const auto storeResult = scene.world_->GetSingleton<SceneUnknownComponentStore>();
    if (storeResult.IsErr()) {
        return duct::Result<SceneSubtreeSnapshot>::Err(
            duct::ErrorCode::ComponentRequired, "SceneUnknownComponentStore singleton required",
            duct::ErrorSubsystem::Application);
    }

    SceneSubtreeSnapshot snapshot;
    snapshot.rootId = *rootId;
    snapshot.entities.reserve(entities.size());
    const auto& unknownStore = storeResult.Unwrap().get();
    for (const auto entity : entities) {
        auto entityResult = CaptureEntity(scene, entity, unknownStore);
        if (entityResult.IsErr()) {
            return duct::Result<SceneSubtreeSnapshot>::Err(std::move(entityResult).TakeError());
        }
        snapshot.entities.push_back(std::move(entityResult).Unwrap());
    }
    return duct::Result<SceneSubtreeSnapshot>::Ok(std::move(snapshot));
}

auto SceneSnapshotOperations::CollectRestoreIds(const SceneWorld& scene,
                                                const SceneSubtreeSnapshot& snapshot)
    -> duct::Result<
        std::unordered_set<SceneSnapshotOperations::SceneId, duct::core::SceneEntityIdHash>> {
    std::unordered_set<SceneId, duct::core::SceneEntityIdHash> snapshotIds;
    snapshotIds.reserve(snapshot.entities.size());
    for (const auto& entity : snapshot.entities) {
        if (scene.idToEntity_.find(entity.id) != scene.idToEntity_.end()) {
            return duct::Result<std::unordered_set<SceneId, duct::core::SceneEntityIdHash>>::Err(
                duct::ErrorCode::AlreadyExists,
                "Restore would collide with an existing SceneEntityId",
                duct::ErrorSubsystem::Application);
        }
        snapshotIds.insert(entity.id);
        if (entity.tag.has_value() && !entity.tag->empty() &&
            scene.tagIndex_.find(*entity.tag) != scene.tagIndex_.end()) {
            return duct::Result<std::unordered_set<SceneId, duct::core::SceneEntityIdHash>>::Err(
                duct::ErrorCode::AlreadyExists, "Restore would collide with an existing Tag",
                duct::ErrorSubsystem::Application);
        }
    }
    return duct::Result<std::unordered_set<SceneId, duct::core::SceneEntityIdHash>>::Ok(
        std::move(snapshotIds));
}

auto SceneSnapshotOperations::ValidateExternalParents(
    const SceneWorld& scene, const SceneSubtreeSnapshot& snapshot,
    const std::unordered_set<SceneId, duct::core::SceneEntityIdHash>& snapshotIds)
    -> duct::Result<void> {
    for (const auto& entity : snapshot.entities) {
        if (!entity.parentId.has_value() ||
            snapshotIds.find(*entity.parentId) != snapshotIds.end()) {
            continue;
        }
        const auto externalParent = scene.FindBySceneId(*entity.parentId);
        if (!externalParent.has_value()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::EntityNotFound,
                "Restore requires an external parent that is not present",
                duct::ErrorSubsystem::Application);
        }
        const auto* children = scene.world_->TryGetComponent<Children>(*externalParent);
        if (children == nullptr || !entity.siblingIndex.has_value() ||
            *entity.siblingIndex > children->entities.size()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "Restore external parent cannot accept the snapshot sibling index",
                duct::ErrorSubsystem::Application);
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::PreflightRestore(const SceneWorld& scene,
                                               const SceneSubtreeSnapshot& snapshot)
    -> duct::Result<void> {
    auto idsResult = CollectRestoreIds(scene, snapshot);
    if (idsResult.IsErr()) {
        return duct::Result<void>::Err(std::move(idsResult).TakeError());
    }
    return ValidateExternalParents(scene, snapshot, idsResult.Unwrap());
}

void SceneSnapshotOperations::CollectHierarchyState(SceneWorld& scene, RestoreContext& context) {
    const auto hierarchyEntities = CollectHierarchyEntities(*scene.world_);
    context.hierarchyBefore.reserve(hierarchyEntities.size());
    for (const auto entity : hierarchyEntities) {
        HierarchyState state;
        state.entity = entity;
        if (const auto* parent = scene.world_->TryGetComponent<Parent>(entity); parent != nullptr) {
            state.hasParent = true;
            state.parent = parent->entity;
        }
        if (const auto* children = scene.world_->TryGetComponent<Children>(entity);
            children != nullptr) {
            state.hasChildren = true;
            state.children = children->entities;
        }
        context.hierarchyBefore.push_back(std::move(state));
    }
}

auto SceneSnapshotOperations::SaveRestoreState(SceneWorld& scene, RestoreContext& context)
    -> duct::Result<void> {
    context.idsBefore = scene.idToEntity_;
    context.tagsBefore = scene.tagIndex_;
    context.unknownBefore = context.unknownStore.byEntity;
    context.dirtyEntitiesBefore = context.dirtyQueue.entities;
    context.dirtyQueuedBefore = context.dirtyQueue.queued;
    CollectHierarchyState(scene, context);
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::CreateRestoredEntities(const SceneSubtreeSnapshot& snapshot,
                                                     RestoreContext& context)
    -> duct::Result<void> {
    context.created.reserve(snapshot.entities.size());
    context.createdById.reserve(snapshot.entities.size());
    for (const auto& entity : snapshot.entities) {
        auto createdResult = context.scene.CreateEntityWithId(entity.id);
        if (createdResult.IsErr()) {
            return duct::Result<void>::Err(std::move(createdResult).TakeError());
        }
        const auto createdEntity = std::move(createdResult).Unwrap();
        context.created.push_back(createdEntity);
        context.createdById.emplace(entity.id, createdEntity);
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::RestoreComponents(const SceneSubtreeSnapshot& snapshot,
                                                RestoreContext& context) -> duct::Result<void> {
    for (const auto& entity : snapshot.entities) {
        const auto target = context.createdById.at(entity.id);
        for (const auto& component : entity.components) {
            auto restored = context.scene.snapshotCodecs_.Restore(*context.scene.world_, target,
                                                                  component.blob);
            if (restored.IsErr()) {
                return duct::Result<void>::Err(std::move(restored).TakeError());
            }
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::RestoreNamesAndTags(const SceneSubtreeSnapshot& snapshot,
                                                  RestoreContext& context) -> duct::Result<void> {
    for (const auto& entity : snapshot.entities) {
        const auto target = context.createdById.at(entity.id);
        if (entity.name.has_value()) {
            auto named = context.scene.SetName(target, *entity.name);
            if (named.IsErr()) {
                return duct::Result<void>::Err(std::move(named).TakeError());
            }
        }
        if (entity.tag.has_value() && !entity.tag->empty()) {
            auto tagged = context.scene.SetTag(target, *entity.tag);
            if (tagged.IsErr()) {
                return duct::Result<void>::Err(std::move(tagged).TakeError());
            }
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::RestoreUnknownComponents(const SceneSubtreeSnapshot& snapshot,
                                                       RestoreContext& context)
    -> duct::Result<void> {
    for (const auto& entity : snapshot.entities) {
        if (entity.hasUnknownComponents) {
            context.unknownStore.byEntity[entity.id] = entity.unknownComponents;
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::RestoreHierarchyLinks(const SceneSubtreeSnapshot& snapshot,
                                                    RestoreContext& context) -> duct::Result<void> {
    for (const auto& entity : snapshot.entities) {
        if (!entity.parentId.has_value()) {
            continue;
        }
        Entity parent = Entity::Null();
        const auto internalParent = context.createdById.find(*entity.parentId);
        if (internalParent != context.createdById.end()) {
            parent = internalParent->second;
        } else {
            const auto externalParent = context.scene.FindBySceneId(*entity.parentId);
            if (!externalParent.has_value()) {
                return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound,
                                               "Restore external parent disappeared during commit",
                                               duct::ErrorSubsystem::Application);
            }
            parent = *externalParent;
        }
        auto linked = context.scene.SetParentAt(context.createdById.at(entity.id), parent,
                                                *entity.siblingIndex);
        if (linked.IsErr()) {
            return duct::Result<void>::Err(std::move(linked).TakeError());
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ApplyRestore(const SceneSubtreeSnapshot& snapshot,
                                           RestoreContext& context) -> duct::Result<void> {
    DUCT_TRY(CreateRestoredEntities(snapshot, context));
    DUCT_TRY(RestoreComponents(snapshot, context));
    DUCT_TRY(RestoreNamesAndTags(snapshot, context));
    DUCT_TRY(RestoreUnknownComponents(snapshot, context));
    DUCT_TRY(RestoreHierarchyLinks(snapshot, context));
    return ValidateWorldState(context.scene);
}

auto SceneSnapshotOperations::RestoreHierarchyState(RestoreContext& context) -> duct::Result<void> {
    for (const auto& state : context.hierarchyBefore) {
        if (!context.scene.world_->IsEntityValid(state.entity)) {
            return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound,
                                           "Rollback lost a pre-existing hierarchy entity",
                                           duct::ErrorSubsystem::Application);
        }
        auto* currentParent = context.scene.world_->TryGetComponent<Parent>(state.entity);
        if (state.hasParent) {
            if (currentParent == nullptr) {
                auto added =
                    context.scene.world_->AddComponent<Parent>(state.entity, Parent{state.parent});
                if (added.IsErr()) {
                    return duct::Result<void>::Err(std::move(added).TakeError());
                }
            } else {
                currentParent->entity = state.parent;
            }
        } else if (currentParent != nullptr) {
            auto removed = context.scene.world_->RemoveComponent<Parent>(state.entity);
            if (removed.IsErr()) {
                return duct::Result<void>::Err(std::move(removed).TakeError());
            }
        }

        auto* currentChildren = context.scene.world_->TryGetComponent<Children>(state.entity);
        if (state.hasChildren) {
            if (currentChildren == nullptr) {
                auto added = context.scene.world_->AddComponent<Children>(state.entity);
                if (added.IsErr()) {
                    return duct::Result<void>::Err(std::move(added).TakeError());
                }
                currentChildren = context.scene.world_->TryGetComponent<Children>(state.entity);
            }
            currentChildren->entities = state.children;
        } else if (currentChildren != nullptr) {
            auto removed = context.scene.world_->RemoveComponent<Children>(state.entity);
            if (removed.IsErr()) {
                return duct::Result<void>::Err(std::move(removed).TakeError());
            }
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::Rollback(RestoreContext& context) -> duct::Result<void> {
    auto rollbackResult = RestoreHierarchyState(context);
    if (!context.created.empty()) {
        auto destroyed =
            context.scene.world_->DestroyEntities(std::span<const Entity>{context.created});
        if (destroyed.IsErr() && rollbackResult.IsOk()) {
            rollbackResult = duct::Result<void>::Err(std::move(destroyed).TakeError());
        } else if (destroyed.IsErr()) {
            auto error = std::move(rollbackResult).TakeError();
            rollbackResult = duct::Result<void>::Err(
                std::move(error).WithRelated(std::move(destroyed).TakeError()));
        }
    }

    context.scene.idToEntity_ = context.idsBefore;
    context.scene.tagIndex_ = context.tagsBefore;
    context.unknownStore.byEntity = context.unknownBefore;
    context.dirtyQueue.entities = context.dirtyEntitiesBefore;
    context.dirtyQueue.queued = context.dirtyQueuedBefore;
    return rollbackResult;
}

auto SceneSnapshotOperations::RestoreSubtree(SceneWorld& scene,
                                             const SceneSubtreeSnapshot& snapshot)
    -> duct::Result<void> {
    DUCT_TRY(ValidateSnapshot(scene, snapshot));
    DUCT_TRY(ValidateWorldState(scene));
    auto queueResult = scene.world_->GetSingleton<TransformDirtyQueue>();
    if (queueResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "TransformDirtyQueue singleton required",
                                       duct::ErrorSubsystem::Application);
    }
    auto storeResult = scene.world_->GetSingleton<SceneUnknownComponentStore>();
    if (storeResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "SceneUnknownComponentStore singleton required",
                                       duct::ErrorSubsystem::Application);
    }
    DUCT_TRY(PreflightRestore(scene, snapshot));

    RestoreContext context{scene, storeResult.Unwrap().get(), queueResult.Unwrap().get()};
    DUCT_TRY(SaveRestoreState(scene, context));
    auto applyResult = ApplyRestore(snapshot, context);
    if (applyResult.IsOk()) {
        return duct::Result<void>::Ok();
    }

    auto error = std::move(applyResult).TakeError();
    auto rollbackResult = Rollback(context);
    if (rollbackResult.IsErr()) {
        error = std::move(error).WithRelated(std::move(rollbackResult).TakeError());
    }
    return duct::Result<void>::Err(std::move(error));
}

auto SceneSnapshotOperations::CollectDestroyContext(const std::vector<Entity>& subtree, Entity root,
                                                    SceneWorld& scene, DestroyContext& context)
    -> duct::Result<void> {
    context.targets.reserve(subtree.size());
    context.removedIds.reserve(subtree.size());
    context.removedTags.reserve(subtree.size());
    for (const auto target : subtree) {
        context.targets.insert(target);
        const auto sceneId = scene.GetSceneId(target);
        if (!sceneId.has_value()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Destroy target has no persistent SceneEntityId",
                                           duct::ErrorSubsystem::Application);
        }
        context.removedIds.push_back(*sceneId);
        const auto* tag = scene.world_->TryGetComponent<Tag>(target);
        if (tag != nullptr && !tag->value.empty()) {
            context.removedTags.push_back(tag->value);
        }
    }

    const auto* parent = scene.world_->TryGetComponent<Parent>(root);
    if (parent != nullptr && !parent->entity.IsNull()) {
        context.externalParent = parent->entity;
        if (context.targets.find(context.externalParent) != context.targets.end()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Destroy target has an internal parent cycle",
                                           duct::ErrorSubsystem::Application);
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::CleanupDestroyedEntities(SceneWorld& scene,
                                                       const DestroyContext& context,
                                                       SceneUnknownComponentStore& unknownStore,
                                                       TransformDirtyQueue& dirtyQueue)
    -> duct::Result<void> {
    if (!context.externalParent.IsNull()) {
        auto* parentChildren = scene.world_->TryGetComponent<Children>(context.externalParent);
        if (parentChildren != nullptr) {
            parentChildren->entities.erase(
                std::remove_if(parentChildren->entities.begin(), parentChildren->entities.end(),
                               [&](Entity child) {
                                   return context.targets.find(child) != context.targets.end();
                               }),
                parentChildren->entities.end());
        }
    }
    for (const auto id : context.removedIds) {
        scene.idToEntity_.erase(id);
        unknownStore.byEntity.erase(id);
    }
    for (const auto& tag : context.removedTags) {
        scene.tagIndex_.erase(tag);
    }
    dirtyQueue.entities.erase(std::remove_if(dirtyQueue.entities.begin(), dirtyQueue.entities.end(),
                                             [&](Entity queuedEntity) {
                                                 return context.targets.find(queuedEntity) !=
                                                        context.targets.end();
                                             }),
                              dirtyQueue.entities.end());
    for (const auto target : context.targets) {
        dirtyQueue.queued.erase(target);
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::DestroyEntity(SceneWorld& scene, Entity entity)
    -> duct::Result<void> {
    auto subtreeResult = ValidateSubtree(scene, entity);
    if (subtreeResult.IsErr()) {
        return duct::Result<void>::Err(std::move(subtreeResult).TakeError());
    }
    auto storeResult = scene.world_->GetSingleton<SceneUnknownComponentStore>();
    if (storeResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "SceneUnknownComponentStore singleton required",
                                       duct::ErrorSubsystem::Application);
    }
    auto queueResult = scene.world_->GetSingleton<TransformDirtyQueue>();
    if (queueResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "TransformDirtyQueue singleton required",
                                       duct::ErrorSubsystem::Application);
    }

    const auto subtree = std::move(subtreeResult).Unwrap();
    DestroyContext context;
    DUCT_TRY(CollectDestroyContext(subtree, entity, scene, context));
    std::vector<Entity> destroyOrder(subtree.rbegin(), subtree.rend());
    auto destroyResult = scene.world_->DestroyEntities(std::span<const Entity>{destroyOrder});
    if (destroyResult.IsErr()) {
        return duct::Result<void>::Err(std::move(destroyResult).TakeError());
    }
    return CleanupDestroyedEntities(scene, context, storeResult.Unwrap().get(),
                                    queueResult.Unwrap().get());
}

} // namespace duct::scene::detail

namespace duct::scene {

auto SceneWorld::InitializeSnapshotCodecs() -> duct::Result<void> {
    return detail::SceneSnapshotOperations::InitializeSnapshotCodecs(*this);
}

auto SceneWorld::HasSnapshotCodec(duct::ecs::ComponentTypeId type) const noexcept -> bool {
    return detail::SceneSnapshotOperations::HasSnapshotCodec(*this, type);
}

auto SceneWorld::GetSnapshotCodecDiagnosticName(duct::ecs::ComponentTypeId type) const noexcept
    -> std::optional<std::string_view> {
    return detail::SceneSnapshotOperations::GetSnapshotCodecDiagnosticName(*this, type);
}

auto SceneWorld::CaptureSubtree(duct::ecs::EntityHandle root)
    -> duct::Result<SceneSubtreeSnapshot> {
    return detail::SceneSnapshotOperations::CaptureSubtree(*this, root);
}

auto SceneWorld::RestoreSubtree(const SceneSubtreeSnapshot& snapshot) -> duct::Result<void> {
    return detail::SceneSnapshotOperations::RestoreSubtree(*this, snapshot);
}

auto SceneWorld::DestroyEntity(duct::ecs::EntityHandle entity) -> duct::Result<void> {
    return detail::SceneSnapshotOperations::DestroyEntity(*this, entity);
}

} // namespace duct::scene
