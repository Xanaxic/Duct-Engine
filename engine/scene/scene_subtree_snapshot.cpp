#include "engine/scene/scene_world.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/identity/typed_guid.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/ocean.h"
#include "engine/scene/components/reflection_probe.h"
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
    static auto InitializeSnapshotCodecs(World& scene) -> duct::Result<void>;
    static auto HasSnapshotCodec(const World& scene, duct::ecs::ComponentTypeId type) noexcept
        -> bool;
    static auto GetSnapshotCodecDiagnosticName(const World& scene,
                                               duct::ecs::ComponentTypeId type) noexcept
        -> std::optional<std::string_view>;
    static auto CaptureSubtree(const World& scene, duct::ecs::EntityHandle root)
        -> duct::Result<SubtreeSnapshot>;
    static auto CloneTo(const World& scene, World& destination) -> duct::Result<void>;
    static auto RestoreSubtree(World& scene, const SubtreeSnapshot& snapshot,
                               const SubtreeIdentityMap& ids, const SubtreePlacement* placement)
        -> duct::Result<void>;
    static auto DestroyEntity(World& scene, duct::ecs::EntityHandle entity) -> duct::Result<void>;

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
        std::vector<duct::core::AssetId> materialAssetIds;
        bool visible = true;
        MeshMobility mobility = MeshMobility::Movable;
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
        World& scene;
        UnknownComponentStore& unknownStore;
        TransformDirtyQueue& dirtyQueue;
        const SubtreeIdentityMap& ids;
        const SubtreePlacement* placement;
        IdIndex idsBefore{};
        std::vector<Entity> rootsBefore;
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

    static auto ValidateWorldState(const World& scene) -> duct::Result<void>;
    static auto ValidateDirtyQueue(const duct::ecs::World& world) -> duct::Result<void>;
    static auto ValidateSceneIdIndex(const World& scene, WorldValidationContext& context)
        -> duct::Result<void>;
    static auto ValidateTagIndex(const World& scene) -> duct::Result<void>;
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

    static auto ValidateSnapshot(const World& scene, const SubtreeSnapshot& snapshot)
        -> duct::Result<void>;
    static auto ValidateSnapshotEntities(const World& scene, const SubtreeSnapshot& snapshot,
                                         SnapshotValidationContext& context) -> duct::Result<void>;
    static auto ValidateSnapshotComponents(const World& scene,
                                           const SubtreeSnapshot::EntitySnapshot& entity)
        -> duct::Result<void>;
    static auto ValidateSnapshotHierarchy(const SubtreeSnapshot& snapshot,
                                          const SnapshotValidationContext& context)
        -> duct::Result<void>;
    static auto ValidateSnapshotParentGroups(const SubtreeSnapshot& snapshot,
                                             const SnapshotValidationContext& context)
        -> duct::Result<void>;
    static auto ValidateSnapshotParentChains(const SubtreeSnapshot& snapshot,
                                             const SnapshotValidationContext& context)
        -> duct::Result<void>;

    static auto ValidateSubtree(const World& scene, Entity root)
        -> duct::Result<std::vector<Entity>>;
    static auto VisitSubtree(const World& scene, Entity entity, SubtreeVisitContext& context)
        -> duct::Result<void>;

    static auto CaptureEntity(const World& scene, Entity entity,
                              const UnknownComponentStore& unknownStore)
        -> duct::Result<SubtreeSnapshot::EntitySnapshot>;
    static auto CaptureSubtreeContents(const World& scene, SceneId rootId,
                                       std::span<const Entity> entities,
                                       const UnknownComponentStore& unknownStore)
        -> duct::Result<SubtreeSnapshot>;
    static auto CaptureParentMetadata(const World& scene, Entity entity,
                                      SubtreeSnapshot::EntitySnapshot& snapshot)
        -> duct::Result<void>;
    static auto CaptureComponents(const World& scene, Entity entity, SceneId sceneId,
                                  SubtreeSnapshot::EntitySnapshot& snapshot) -> duct::Result<void>;

    static auto PreflightRestore(const World& scene, const SubtreeSnapshot& snapshot,
                                 const SubtreeIdentityMap& ids, const SubtreePlacement* placement)
        -> duct::Result<void>;
    static auto CollectRestoreIds(const World& scene, const SubtreeSnapshot& snapshot,
                                  const SubtreeIdentityMap& ids)
        -> duct::Result<std::unordered_set<SceneId, duct::core::SceneEntityIdHash>>;
    static auto ValidateExternalParents(
        const World& scene, const SubtreeSnapshot& snapshot,
        const std::unordered_set<SceneId, duct::core::SceneEntityIdHash>& snapshotIds)
        -> duct::Result<void>;
    static auto SaveRestoreState(World& scene, RestoreContext& context) -> duct::Result<void>;
    static void CollectHierarchyState(World& scene, RestoreContext& context);
    static auto CreateRestoredEntities(const SubtreeSnapshot& snapshot, RestoreContext& context)
        -> duct::Result<void>;
    static auto RestoreComponents(const SubtreeSnapshot& snapshot, RestoreContext& context)
        -> duct::Result<void>;
    static auto RestoreNamesAndTags(const SubtreeSnapshot& snapshot, RestoreContext& context)
        -> duct::Result<void>;
    static auto RestoreUnknownComponents(const SubtreeSnapshot& snapshot, RestoreContext& context)
        -> duct::Result<void>;
    static auto RestoreHierarchyLinks(const SubtreeSnapshot& snapshot, RestoreContext& context)
        -> duct::Result<void>;
    static auto ApplyRestore(const SubtreeSnapshot& snapshot, RestoreContext& context)
        -> duct::Result<void>;
    static auto RestoreBatch(World& scene, std::span<const SubtreeSnapshot> snapshots,
                             const SubtreeIdentityMap& ids, const SubtreePlacement* placement)
        -> duct::Result<void>;
    static auto RestoreHierarchyState(RestoreContext& context) -> duct::Result<void>;
    static auto Rollback(RestoreContext& context) -> duct::Result<void>;

    static auto CollectDestroyContext(const std::vector<Entity>& subtree, Entity root, World& scene,
                                      DestroyContext& context) -> duct::Result<void>;
    static auto CleanupDestroyedEntities(World& scene, const DestroyContext& context,
                                         UnknownComponentStore& unknownStore,
                                         TransformDirtyQueue& dirtyQueue) -> duct::Result<void>;
};

auto SceneSnapshotOperations::RegisterDefaultSnapshotCodecs(
    duct::ecs::ComponentSnapshotRegistry& codecs) -> duct::Result<void> {
    DUCT_TRY(RegisterCopyableSnapshotCodecs(codecs));
    DUCT_TRY(RegisterMeshRendererSnapshotCodec(codecs));
    DUCT_TRY(RegisterEnvironmentSnapshotCodec(codecs));
    DUCT_TRY((codecs.Register<ReflectionProbe, ReflectionProbe>(
        "duct::scene::ReflectionProbe",
        [](const ReflectionProbe& value) -> Result<ReflectionProbe> {
            auto snapshot = value;
            snapshot.reflection.InvalidateCache();
            return Result<ReflectionProbe>::Ok(snapshot);
        },
        [](ecs::World& world, Entity entity, const ReflectionProbe& snapshot) -> Result<void> {
            auto value = snapshot;
            value.reflection.InvalidateCache();
            if (auto* existing = world.TryGetComponent<ReflectionProbe>(entity)) {
                *existing = value;
            } else {
                auto added = world.AddComponent<ReflectionProbe>(entity, value);
                if (added.IsErr())
                    return Result<void>::Err(std::move(added).TakeError());
            }
            return Result<void>::Ok();
        })));
    DUCT_TRY((codecs.Register<IrradianceVolume, IrradianceVolume>(
        "duct::scene::IrradianceVolume",
        [](const IrradianceVolume& value) -> Result<IrradianceVolume> {
            auto snapshot = value;
            snapshot.irradiance.InvalidateCache();
            return Result<IrradianceVolume>::Ok(snapshot);
        },
        [](ecs::World& world, Entity entity, const IrradianceVolume& snapshot) -> Result<void> {
            auto value = snapshot;
            value.irradiance.InvalidateCache();
            if (auto* existing = world.TryGetComponent<IrradianceVolume>(entity)) {
                *existing = value;
            } else {
                auto added = world.AddComponent<IrradianceVolume>(entity, value);
                if (added.IsErr())
                    return Result<void>::Err(std::move(added).TakeError());
            }
            return Result<void>::Ok();
        })));
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::RegisterCopyableSnapshotCodecs(
    duct::ecs::ComponentSnapshotRegistry& codecs) -> duct::Result<void> {
    DUCT_TRY(codecs.RegisterCopyable<Transform>());
    DUCT_TRY(codecs.RegisterCopyable<DirectionalLight>());
    DUCT_TRY(codecs.RegisterCopyable<PointLight>());
    DUCT_TRY(codecs.RegisterCopyable<SpotLight>());
    DUCT_TRY(codecs.RegisterCopyable<RectangleLight>());
    DUCT_TRY(codecs.RegisterCopyable<OceanComponent>());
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
            MeshRendererSnapshot snapshot;
            snapshot.meshAssetId = value.meshRef.assetId;
            snapshot.visible = value.visible;
            snapshot.mobility = value.mobility;
            snapshot.materialAssetIds.reserve(value.materials.size());
            for (const auto& material : value.materials) {
                snapshot.materialAssetIds.push_back(material.assetId);
            }
            return duct::Result<MeshRendererSnapshot>::Ok(std::move(snapshot));
        },
        [](duct::ecs::World& world, Entity entity,
           const MeshRendererSnapshot& snapshot) -> duct::Result<void> {
            MeshRenderer value{};
            value.meshRef.assetId = snapshot.meshAssetId;
            value.meshRef.InvalidateCache();
            value.materials.reserve(snapshot.materialAssetIds.size());
            for (const auto& materialAssetId : snapshot.materialAssetIds) {
                duct::resource::Ref<duct::resource::MaterialResource> material;
                material.assetId = materialAssetId;
                material.InvalidateCache();
                value.materials.push_back(material);
            }
            value.visible = snapshot.visible;
            value.mobility = snapshot.mobility;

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
    return codecs.Register<EnvironmentComponent, EnvironmentComponent>(
        "duct::scene::EnvironmentComponent",
        [](const EnvironmentComponent& value) -> duct::Result<EnvironmentComponent> {
            auto snapshot = value;
            snapshot.environment.InvalidateCache();
            return duct::Result<EnvironmentComponent>::Ok(snapshot);
        },
        [](duct::ecs::World& world, Entity entity,
           const EnvironmentComponent& snapshot) -> duct::Result<void> {
            if (auto* existing = world.TryGetComponent<EnvironmentComponent>(entity);
                existing != nullptr) {
                *existing = snapshot;
                return duct::Result<void>::Ok();
            }
            auto added = world.AddComponent<EnvironmentComponent>(entity, snapshot);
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
        duct::ecs::ComponentTypeIdOf<Transform>(),
        duct::ecs::ComponentTypeIdOf<DirectionalLight>(),
        duct::ecs::ComponentTypeIdOf<PointLight>(),
        duct::ecs::ComponentTypeIdOf<SpotLight>(),
        duct::ecs::ComponentTypeIdOf<RectangleLight>(),
        duct::ecs::ComponentTypeIdOf<Name>(),
        duct::ecs::ComponentTypeIdOf<Tag>(),
        duct::ecs::ComponentTypeIdOf<Velocity>(),
        duct::ecs::ComponentTypeIdOf<MeshRenderer>(),
        duct::ecs::ComponentTypeIdOf<EnvironmentComponent>(),
        duct::ecs::ComponentTypeIdOf<OceanComponent>(),
        duct::ecs::ComponentTypeIdOf<ReflectionProbe>(),
        duct::ecs::ComponentTypeIdOf<IrradianceVolume>(),
    };
}

auto SceneSnapshotOperations::InitializeSnapshotCodecs(World& scene) -> duct::Result<void> {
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

auto SceneSnapshotOperations::HasSnapshotCodec(const World& scene,
                                               duct::ecs::ComponentTypeId type) noexcept -> bool {
    return scene.snapshotCodecs_.Contains(type);
}

auto SceneSnapshotOperations::GetSnapshotCodecDiagnosticName(
    const World& scene, duct::ecs::ComponentTypeId type) noexcept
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

auto SceneSnapshotOperations::ValidateSceneIdIndex(const World& scene,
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

auto SceneSnapshotOperations::ValidateTagIndex(const World& scene) -> duct::Result<void> {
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
    auto storeResult = world.GetSingleton<UnknownComponentStore>();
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

auto SceneSnapshotOperations::ValidateWorldState(const World& scene) -> duct::Result<void> {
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
    const World& scene, const SubtreeSnapshot::EntitySnapshot& entity) -> duct::Result<void> {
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

auto SceneSnapshotOperations::ValidateSnapshotEntities(const World& scene,
                                                       const SubtreeSnapshot& snapshot,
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
        if (entity.id != snapshot.rootId && !entity.parentId.has_value() &&
            entity.siblingIndex.has_value()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "Non-root scene subtree snapshot entity has a sibling index without a parent",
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

auto SceneSnapshotOperations::ValidateSnapshotParentGroups(const SubtreeSnapshot& snapshot,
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
            continue;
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

auto SceneSnapshotOperations::ValidateSnapshotParentChains(const SubtreeSnapshot& snapshot,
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

auto SceneSnapshotOperations::ValidateSnapshotHierarchy(const SubtreeSnapshot& snapshot,
                                                        const SnapshotValidationContext& context)
    -> duct::Result<void> {
    DUCT_TRY(ValidateSnapshotParentGroups(snapshot, context));
    return ValidateSnapshotParentChains(snapshot, context);
}

auto SceneSnapshotOperations::ValidateSnapshot(const World& scene, const SubtreeSnapshot& snapshot)
    -> duct::Result<void> {
    SnapshotValidationContext context;
    DUCT_TRY(ValidateSnapshotEntities(scene, snapshot, context));
    return ValidateSnapshotHierarchy(snapshot, context);
}

auto SceneSnapshotOperations::VisitSubtree(const World& scene, Entity entity,
                                           SubtreeVisitContext& context) -> duct::Result<void> {
    struct Frame {
        Entity entity;
        std::size_t nextChild = 0;
        std::unordered_set<Entity, Entity::Hash> localChildren;
    };
    std::vector<Frame> stack;
    stack.push_back({entity, 0, {}});
    while (!stack.empty()) {
        auto& frame = stack.back();
        // Increment nextChild before descending, so entry checks run exactly once.
        if (frame.nextChild == 0) {
            if (!scene.world_->IsEntityValid(frame.entity)) {
                return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound,
                                               "Scene hierarchy references an invalid entity",
                                               duct::ErrorSubsystem::Application);
            }
            if (!context.visited.insert(frame.entity).second) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "Scene hierarchy contains a cycle or duplicate child",
                    duct::ErrorSubsystem::Application);
            }
            if (!scene.GetSceneId(frame.entity).has_value()) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "Scene hierarchy entity has no indexed SceneId",
                                               duct::ErrorSubsystem::Application);
            }
            context.entities.push_back(frame.entity);
        }
        const auto* children = scene.world_->TryGetComponent<Children>(frame.entity);
        if (children == nullptr || frame.nextChild == children->entities.size()) {
            stack.pop_back();
            continue;
        }
        if (frame.nextChild == 0) {
            frame.localChildren.reserve(children->entities.size());
        }
        const auto child = children->entities[frame.nextChild++];
        if (!frame.localChildren.insert(child).second) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Scene hierarchy contains a duplicate child reference",
                                           duct::ErrorSubsystem::Application);
        }
        const auto* parent = scene.world_->TryGetComponent<Parent>(child);
        if (parent == nullptr || parent->entity != frame.entity) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Scene Parent/Children components disagree",
                                           duct::ErrorSubsystem::Application);
        }
        stack.push_back({child, 0, {}});
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ValidateSubtree(const World& scene, Entity root)
    -> duct::Result<std::vector<Entity>> {
    DUCT_TRY(ValidateWorldState(scene));
    if (!scene.world_->IsEntityValid(root)) {
        return duct::Result<std::vector<Entity>>::Err(duct::ErrorCode::EntityNotFound,
                                                      "Root entity not found or invalid",
                                                      duct::ErrorSubsystem::Application);
    }

    SubtreeVisitContext context;
    DUCT_TRY(VisitSubtree(scene, root, context));
    return duct::Result<std::vector<Entity>>::Ok(std::move(context.entities));
}

auto SceneSnapshotOperations::CaptureParentMetadata(const World& scene, Entity entity,
                                                    SubtreeSnapshot::EntitySnapshot& snapshot)
    -> duct::Result<void> {
    const auto* parent = scene.world_->TryGetComponent<Parent>(entity);
    if (parent == nullptr || parent->entity.IsNull()) {
        const auto roots = scene.GetRootEntities();
        const auto found = std::find(roots.begin(), roots.end(), entity);
        if (found == roots.end()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Scene subtree root is not in root order",
                                           duct::ErrorSubsystem::Application);
        }
        snapshot.siblingIndex = static_cast<std::size_t>(found - roots.begin());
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

auto SceneSnapshotOperations::CaptureComponents(const World& scene, Entity entity, SceneId sceneId,
                                                SubtreeSnapshot::EntitySnapshot& snapshot)
    -> duct::Result<void> {
    auto componentResult = scene.world_->ForEachComponentOnEntity(
        entity, [&](const duct::ecs::ComponentPresence& component) -> duct::Result<void> {
            if (scene.snapshotCodecs_.Contains(component.type)) {
                auto blobResult = scene.snapshotCodecs_.Clone(component.type, component.instance);
                if (blobResult.IsErr()) {
                    return duct::Result<void>::Err(std::move(blobResult).TakeError());
                }
                snapshot.components.push_back(SubtreeSnapshot::ComponentSnapshot{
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
                                               duct::core::FormatGuid(sceneId),
                                           duct::ErrorSubsystem::Application);
        });
    if (componentResult.IsErr()) {
        return duct::Result<void>::Err(std::move(componentResult).TakeError());
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::CaptureEntity(const World& scene, Entity entity,
                                            const UnknownComponentStore& unknownStore)
    -> duct::Result<SubtreeSnapshot::EntitySnapshot> {
    const auto sceneId = scene.GetSceneId(entity);
    if (!sceneId.has_value()) {
        return duct::Result<SubtreeSnapshot::EntitySnapshot>::Err(
            duct::ErrorCode::InvalidData, "Scene subtree entity has no persistent SceneEntityId",
            duct::ErrorSubsystem::Application);
    }

    SubtreeSnapshot::EntitySnapshot snapshot;
    snapshot.id = *sceneId;
    snapshot.layer = scene.GetEntityLayer(*sceneId);
    for (const auto& set : scene.selectionSets_) {
        const auto member = std::ranges::find(set.members, *sceneId);
        if (member != set.members.end())
            snapshot.selectionSets.emplace_back(set.id, member - set.members.begin());
    }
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
    DUCT_TRY(CaptureComponents(scene, entity, *sceneId, snapshot));
    return duct::Result<SubtreeSnapshot::EntitySnapshot>::Ok(std::move(snapshot));
}

auto SceneSnapshotOperations::CaptureSubtree(const World& scene, Entity root)
    -> duct::Result<SubtreeSnapshot> {
    if (!scene.snapshotCodecsInitialized_) {
        return duct::Result<SubtreeSnapshot>::Err(duct::ErrorCode::NotInitialized,
                                                  "Scene snapshot codecs are not initialized",
                                                  duct::ErrorSubsystem::Application);
    }

    DUCT_TRY_ASSIGN(const auto entities, ValidateSubtree(scene, root));
    const auto rootId = scene.GetSceneId(root);
    if (!rootId.has_value()) {
        return duct::Result<SubtreeSnapshot>::Err(
            duct::ErrorCode::InvalidData, "Scene subtree root has no persistent SceneEntityId",
            duct::ErrorSubsystem::Application);
    }
    const auto storeResult = scene.world_->GetSingleton<UnknownComponentStore>();
    if (storeResult.IsErr()) {
        return duct::Result<SubtreeSnapshot>::Err(duct::ErrorCode::ComponentRequired,
                                                  "SceneUnknownComponentStore singleton required",
                                                  duct::ErrorSubsystem::Application);
    }

    return CaptureSubtreeContents(scene, *rootId, entities, storeResult.Unwrap().get());
}

auto SceneSnapshotOperations::CaptureSubtreeContents(const World& scene, SceneId rootId,
                                                     std::span<const Entity> entities,
                                                     const UnknownComponentStore& unknownStore)
    -> duct::Result<SubtreeSnapshot> {
    SubtreeSnapshot snapshot;
    snapshot.rootId = rootId;
    snapshot.entities.reserve(entities.size());
    for (const auto entity : entities) {
        auto entityResult = CaptureEntity(scene, entity, unknownStore);
        if (entityResult.IsErr()) {
            return duct::Result<SubtreeSnapshot>::Err(std::move(entityResult).TakeError());
        }
        snapshot.entities.push_back(std::move(entityResult).Unwrap());
    }
    return duct::Result<SubtreeSnapshot>::Ok(std::move(snapshot));
}

auto SceneSnapshotOperations::CloneTo(const World& scene, World& destination)
    -> duct::Result<void> {
    if (!scene.snapshotCodecsInitialized_) {
        return duct::Result<void>::Err(duct::ErrorCode::NotInitialized,
                                       "Scene snapshot codecs are not initialized",
                                       duct::ErrorSubsystem::Application);
    }
    if (destination.world_->GetEntityCount() != 0) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                       "Scene clone requires an empty destination world",
                                       duct::ErrorSubsystem::Application);
    }
    DUCT_TRY(ValidateWorldState(scene));
    DUCT_TRY_ASSIGN(const auto store, scene.world_->GetSingleton<UnknownComponentStore>());
    const auto roots = scene.GetRootEntities();
    std::vector<SubtreeSnapshot> snapshots;
    snapshots.reserve(roots.size());
    SubtreeVisitContext forest;
    for (const auto root : roots) {
        const auto begin = forest.entities.size();
        DUCT_TRY(VisitSubtree(scene, root, forest));
        DUCT_TRY_ASSIGN(auto snapshot,
                        CaptureSubtreeContents(
                            scene, *scene.GetSceneId(root),
                            std::span<const Entity>{forest.entities}.subspan(begin), store.get()));
        snapshots.push_back(std::move(snapshot));
    }
    if (forest.entities.size() != scene.world_->GetEntityCount()) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "Scene clone requires persistent identities for all entities",
            duct::ErrorSubsystem::Application);
    }
    destination.snapshotCodecs_ = scene.snapshotCodecs_;
    destination.accountedComponentTypes_ = scene.accountedComponentTypes_;
    destination.snapshotCodecsInitialized_ = true;
    DUCT_TRY(ValidateWorldState(destination));
    SubtreeIdentityMap ids;
    ids.reserve(forest.entities.size());
    for (const auto& snapshot : snapshots) {
        DUCT_TRY(ValidateSnapshot(destination, snapshot));
        for (const auto& entity : snapshot.entities)
            ids.emplace(entity.id, SubtreeEntityIdentity{entity.id, true});
    }
    // The validated source forest has unique IDs/tags and no external parents. The empty
    // destination admits the entire forest; one transaction owns all roots and their rollback.
    DUCT_TRY(RestoreBatch(destination, snapshots, ids, nullptr));
    destination.layers_ = scene.layers_;
    destination.entityLayers_ = scene.entityLayers_;
    destination.selectionSets_ = scene.selectionSets_;
    destination.lightmaps_ = scene.lightmaps_;
    destination.lightmapBakeSettings_ = scene.lightmapBakeSettings_;
    destination.bakedLightmapAssetId_ = scene.bakedLightmapAssetId_;
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::CollectRestoreIds(const World& scene, const SubtreeSnapshot& snapshot,
                                                const SubtreeIdentityMap& ids)
    -> duct::Result<
        std::unordered_set<SceneSnapshotOperations::SceneId, duct::core::SceneEntityIdHash>> {
    std::unordered_set<SceneId, duct::core::SceneEntityIdHash> snapshotIds;
    snapshotIds.reserve(snapshot.entities.size());
    std::unordered_set<SceneId, duct::core::SceneEntityIdHash> destinationIds;
    if (ids.size() != snapshot.entities.size()) {
        return duct::Result<decltype(snapshotIds)>::Err(
            duct::ErrorCode::InvalidData, "Restore identity mapping must cover the snapshot",
            duct::ErrorSubsystem::Application);
    }
    for (const auto& entity : snapshot.entities) {
        const auto mapped = ids.find(entity.id);
        if (mapped == ids.end() || mapped->second.id.IsNull() ||
            !destinationIds.insert(mapped->second.id).second) {
            return duct::Result<decltype(snapshotIds)>::Err(
                duct::ErrorCode::InvalidData, "Restore identities must be complete and unique",
                duct::ErrorSubsystem::Application);
        }
        if (scene.idToEntity_.contains(mapped->second.id)) {
            return duct::Result<std::unordered_set<SceneId, duct::core::SceneEntityIdHash>>::Err(
                duct::ErrorCode::AlreadyExists,
                "Restore would collide with an existing SceneEntityId",
                duct::ErrorSubsystem::Application);
        }
        snapshotIds.insert(entity.id);
        if (mapped->second.retainTag && entity.tag.has_value() && !entity.tag->empty() &&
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
    const World& scene, const SubtreeSnapshot& snapshot,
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
        const std::size_t childCount = children != nullptr ? children->entities.size() : 0U;
        if (!entity.siblingIndex.has_value() || *entity.siblingIndex > childCount) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "Restore external parent cannot accept the snapshot sibling index",
                duct::ErrorSubsystem::Application);
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::PreflightRestore(const World& scene, const SubtreeSnapshot& snapshot,
                                               const SubtreeIdentityMap& ids,
                                               const SubtreePlacement* placement)
    -> duct::Result<void> {
    return CollectRestoreIds(scene, snapshot, ids).AndThen([&](auto snapshotIds) {
        if (placement != nullptr) {
            if (placement->parentId.has_value() && !scene.FindBySceneId(*placement->parentId)) {
                return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound,
                                               "Restore destination parent is not present",
                                               duct::ErrorSubsystem::Application);
            }
            return duct::Result<void>::Ok();
        }
        return ValidateExternalParents(scene, snapshot, snapshotIds);
    });
}

void SceneSnapshotOperations::CollectHierarchyState(World& scene, RestoreContext& context) {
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

auto SceneSnapshotOperations::SaveRestoreState(World& scene, RestoreContext& context)
    -> duct::Result<void> {
    context.idsBefore = scene.idToEntity_;
    context.rootsBefore = scene.rootOrder_;
    context.tagsBefore = scene.tagIndex_;
    context.unknownBefore = context.unknownStore.byEntity;
    context.dirtyEntitiesBefore = context.dirtyQueue.entities;
    context.dirtyQueuedBefore = context.dirtyQueue.queued;
    CollectHierarchyState(scene, context);
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::CreateRestoredEntities(const SubtreeSnapshot& snapshot,
                                                     RestoreContext& context)
    -> duct::Result<void> {
    for (const auto& entity : snapshot.entities) {
        DUCT_TRY_ASSIGN(const auto createdEntity,
                        context.scene.CreateEntityWithId(context.ids.at(entity.id).id));
        context.created.push_back(createdEntity);
        context.createdById.emplace(entity.id, createdEntity);
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::RestoreComponents(const SubtreeSnapshot& snapshot,
                                                RestoreContext& context) -> duct::Result<void> {
    for (const auto& entity : snapshot.entities) {
        const auto target = context.createdById.at(entity.id);
        for (const auto& component : entity.components) {
            if (!context.ids.at(entity.id).retainTag &&
                component.type == duct::ecs::ComponentTypeIdOf<Tag>()) {
                continue;
            }
            auto restored = context.scene.snapshotCodecs_.Restore(*context.scene.world_, target,
                                                                  component.blob);
            if (restored.IsErr()) {
                return duct::Result<void>::Err(std::move(restored).TakeError());
            }
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::RestoreNamesAndTags(const SubtreeSnapshot& snapshot,
                                                  RestoreContext& context) -> duct::Result<void> {
    for (const auto& entity : snapshot.entities) {
        const auto target = context.createdById.at(entity.id);
        if (entity.name.has_value()) {
            DUCT_TRY(context.scene.SetName(target, *entity.name));
        }
        if (context.ids.at(entity.id).retainTag && entity.tag.has_value() && !entity.tag->empty()) {
            DUCT_TRY(context.scene.SetTag(target, *entity.tag));
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::RestoreUnknownComponents(const SubtreeSnapshot& snapshot,
                                                       RestoreContext& context)
    -> duct::Result<void> {
    for (const auto& entity : snapshot.entities) {
        if (entity.hasUnknownComponents) {
            context.unknownStore.byEntity[context.ids.at(entity.id).id] = entity.unknownComponents;
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::RestoreHierarchyLinks(const SubtreeSnapshot& snapshot,
                                                    RestoreContext& context) -> duct::Result<void> {
    for (const auto& entity : snapshot.entities) {
        const bool placedRoot = context.placement != nullptr && entity.id == snapshot.rootId;
        const auto parentId = placedRoot ? context.placement->parentId : entity.parentId;
        if (!parentId.has_value()) {
            if (!placedRoot && entity.siblingIndex) {
                DUCT_TRY(context.scene.ClearParentAt(context.createdById.at(entity.id),
                                                     *entity.siblingIndex));
            }
            continue;
        }
        Entity parent = Entity::Null();
        const auto internalParent = context.createdById.find(*parentId);
        if (!placedRoot && internalParent != context.createdById.end()) {
            parent = internalParent->second;
        } else {
            const auto externalParent = context.scene.FindBySceneId(*parentId);
            if (!externalParent.has_value()) {
                return duct::Result<void>::Err(duct::ErrorCode::EntityNotFound,
                                               "Restore external parent disappeared during commit",
                                               duct::ErrorSubsystem::Application);
            }
            parent = *externalParent;
        }
        const auto child = context.createdById.at(entity.id);
        auto linked = placedRoot ? context.scene.SetParent(child, parent)
                                 : context.scene.SetParentAt(child, parent, *entity.siblingIndex);
        if (linked.IsErr()) {
            return duct::Result<void>::Err(std::move(linked).TakeError());
        }
    }
    return duct::Result<void>::Ok();
}

auto SceneSnapshotOperations::ApplyRestore(const SubtreeSnapshot& snapshot, RestoreContext& context)
    -> duct::Result<void> {
    DUCT_TRY(CreateRestoredEntities(snapshot, context));
    DUCT_TRY(RestoreComponents(snapshot, context));
    DUCT_TRY(RestoreNamesAndTags(snapshot, context));
    DUCT_TRY(RestoreUnknownComponents(snapshot, context));
    DUCT_TRY(RestoreHierarchyLinks(snapshot, context));
    if (context.placement != nullptr) {
        const auto root = context.createdById.at(snapshot.rootId);
        if (context.placement->rootTransform.has_value()) {
            DUCT_TRY(context.scene.SetTransform(root, *context.placement->rootTransform));
        }
        if (context.placement->rootName.has_value()) {
            DUCT_TRY(context.scene.SetName(root, *context.placement->rootName));
        }
    }
    return duct::Result<void>::Ok();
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
    context.scene.rootOrder_ = std::move(context.rootsBefore);
    context.scene.tagIndex_ = context.tagsBefore;
    context.unknownStore.byEntity = context.unknownBefore;
    context.dirtyQueue.entities = context.dirtyEntitiesBefore;
    context.dirtyQueue.queued = context.dirtyQueuedBefore;
    return rollbackResult;
}

auto SceneSnapshotOperations::RestoreSubtree(World& scene, const SubtreeSnapshot& snapshot,
                                             const SubtreeIdentityMap& ids,
                                             const SubtreePlacement* placement)
    -> duct::Result<void> {
    DUCT_TRY(ValidateSnapshot(scene, snapshot));
    DUCT_TRY(ValidateWorldState(scene));
    DUCT_TRY(PreflightRestore(scene, snapshot, ids, placement));
    return RestoreBatch(scene, std::span{&snapshot, 1}, ids, placement);
}

auto SceneSnapshotOperations::RestoreBatch(World& scene, std::span<const SubtreeSnapshot> snapshots,
                                           const SubtreeIdentityMap& ids,
                                           const SubtreePlacement* placement)
    -> duct::Result<void> {
    auto queueResult = scene.world_->GetSingleton<TransformDirtyQueue>();
    if (queueResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "TransformDirtyQueue singleton required",
                                       duct::ErrorSubsystem::Application);
    }
    auto storeResult = scene.world_->GetSingleton<UnknownComponentStore>();
    if (storeResult.IsErr()) {
        return duct::Result<void>::Err(duct::ErrorCode::ComponentRequired,
                                       "SceneUnknownComponentStore singleton required",
                                       duct::ErrorSubsystem::Application);
    }
    RestoreContext context{scene, storeResult.Unwrap().get(), queueResult.Unwrap().get(), ids,
                           placement};
    DUCT_TRY(SaveRestoreState(scene, context));
    context.created.reserve(ids.size());
    context.createdById.reserve(ids.size());
    auto applyResult = duct::Result<void>::Ok();
    for (const auto& snapshot : snapshots) {
        applyResult = ApplyRestore(snapshot, context);
        if (applyResult.IsErr())
            break;
    }
    if (applyResult.IsOk())
        applyResult = ValidateWorldState(scene);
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
                                                    World& scene, DestroyContext& context)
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

auto SceneSnapshotOperations::CleanupDestroyedEntities(World& scene, const DestroyContext& context,
                                                       UnknownComponentStore& unknownStore,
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
    std::erase_if(scene.rootOrder_, [&](Entity root) { return context.targets.contains(root); });
    for (const auto id : context.removedIds) {
        scene.idToEntity_.erase(id);
        unknownStore.byEntity.erase(id);
        scene.entityLayers_.erase(id);
    }
    for (auto& set : scene.selectionSets_) {
        std::erase_if(set.members, [&](auto id) { return !scene.idToEntity_.contains(id); });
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

auto SceneSnapshotOperations::DestroyEntity(World& scene, Entity entity) -> duct::Result<void> {
    auto subtreeResult = ValidateSubtree(scene, entity);
    if (subtreeResult.IsErr()) {
        return duct::Result<void>::Err(std::move(subtreeResult).TakeError());
    }
    auto storeResult = scene.world_->GetSingleton<UnknownComponentStore>();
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

auto SubtreeSnapshot::EntityMetadata() const -> std::vector<SubtreeEntityMetadata> {
    std::vector<SubtreeEntityMetadata> ids;
    ids.reserve(entities.size());
    for (const auto& entity : entities) {
        ids.push_back({entity.id, entity.name, entity.tag});
    }
    return ids;
}

auto World::InitializeSnapshotCodecs() -> duct::Result<void> {
    return detail::SceneSnapshotOperations::InitializeSnapshotCodecs(*this);
}

auto World::HasSnapshotCodec(duct::ecs::ComponentTypeId type) const noexcept -> bool {
    return detail::SceneSnapshotOperations::HasSnapshotCodec(*this, type);
}

auto World::GetSnapshotCodecDiagnosticName(duct::ecs::ComponentTypeId type) const noexcept
    -> std::optional<std::string_view> {
    return detail::SceneSnapshotOperations::GetSnapshotCodecDiagnosticName(*this, type);
}

auto World::CaptureSubtree(duct::ecs::EntityHandle root) const -> duct::Result<SubtreeSnapshot> {
    return detail::SceneSnapshotOperations::CaptureSubtree(*this, root);
}

auto World::CloneTo(World& destination) const -> duct::Result<void> {
    return detail::SceneSnapshotOperations::CloneTo(*this, destination);
}

auto World::RestoreSubtree(const SubtreeSnapshot& snapshot) -> duct::Result<void> {
    SubtreeIdentityMap ids;
    for (const auto& entity : snapshot.entities) {
        ids.emplace(entity.id, SubtreeEntityIdentity{entity.id, true});
    }
    DUCT_TRY(detail::SceneSnapshotOperations::RestoreSubtree(*this, snapshot, ids, nullptr));
    for (const auto& entity : snapshot.entities) {
        if (!entity.layer.IsNull() && FindLayer(entity.layer))
            entityLayers_.emplace(entity.id, entity.layer);
    }
    for (auto& set : selectionSets_) {
        std::vector<std::pair<std::size_t, core::SceneEntityId>> restored;
        for (const auto& entity : snapshot.entities) {
            for (const auto& [setId, index] : entity.selectionSets) {
                if (setId == set.id)
                    restored.emplace_back(index, entity.id);
            }
        }
        std::ranges::sort(restored, {}, &decltype(restored)::value_type::first);
        for (const auto& [index, entity] : restored) {
            const auto at = static_cast<std::ptrdiff_t>(std::min(index, set.members.size()));
            set.members.insert(set.members.begin() + at, entity);
        }
    }
    return Result<void>::Ok();
}

auto World::RestoreSubtreeWithIds(const SubtreeSnapshot& snapshot, const SubtreeIdentityMap& ids,
                                  const SubtreePlacement& placement) -> duct::Result<void> {
    DUCT_TRY(detail::SceneSnapshotOperations::RestoreSubtree(*this, snapshot, ids, &placement));
    for (const auto& entity : snapshot.entities) {
        if (!entity.layer.IsNull() && FindLayer(entity.layer))
            entityLayers_.emplace(ids.at(entity.id).id, entity.layer);
    }
    return Result<void>::Ok();
}

auto World::DestroyEntity(duct::ecs::EntityHandle entity) -> duct::Result<void> {
    DUCT_TRY(detail::SceneSnapshotOperations::DestroyEntity(*this, entity));
    ++entityHierarchyRevision_;
    return duct::Result<void>::Ok();
}

} // namespace duct::scene
