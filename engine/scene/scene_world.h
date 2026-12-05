#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_groups.h"
#include "engine/scene/scene_lightmaps.h"
#include "engine/scene/scene_subtree_snapshot.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::ecs {
class World;
} // namespace duct::ecs

namespace duct::scene {

namespace detail {
class SceneSnapshotOperations;
} // namespace detail

struct SubtreeEntityIdentity {
    duct::core::SceneEntityId id;
    bool retainTag = false;
};
using SubtreeIdentityMap = std::unordered_map<duct::core::SceneEntityId, SubtreeEntityIdentity,
                                              duct::core::SceneEntityIdHash>;

struct SubtreePlacement {
    std::optional<duct::core::SceneEntityId> parentId;
    std::optional<Transform> rootTransform;
    std::optional<std::string> rootName;
};

class World {
  public:
    explicit World(duct::ecs::World& world);

    [[nodiscard]] auto GetLayers() const noexcept -> std::span<const SceneLayer>;
    [[nodiscard]] auto FindLayer(SceneLayerId id) const noexcept -> const SceneLayer*;
    [[nodiscard]] auto CreateLayer(std::string name, std::array<std::uint8_t, 3> colorSrgb)
        -> Result<SceneLayerId>;
    [[nodiscard]] auto MoveLayer(scene::SceneLayerId id, std::size_t index) -> Result<void>;
    [[nodiscard]] auto InsertLayerAt(SceneLayer layer, std::size_t index) -> Result<void>;
    [[nodiscard]] auto RemoveLayer(SceneLayerId id) -> Result<void>;
    [[nodiscard]] auto RenameLayer(SceneLayerId id, std::string name) -> Result<void>;
    [[nodiscard]] auto SetLayerColor(SceneLayerId id, std::array<std::uint8_t, 3> colorSrgb)
        -> Result<void>;
    [[nodiscard]] auto SetLayerFlags(SceneLayerId id, bool hidden, bool locked) -> Result<void>;
    [[nodiscard]] auto GetEntityLayer(core::SceneEntityId entity) const noexcept -> SceneLayerId;
    [[nodiscard]] auto SetEntityLayer(core::SceneEntityId entity, SceneLayerId layer)
        -> Result<void>;

    [[nodiscard]] auto GetSelectionSets() const noexcept -> std::span<const SelectionSet>;
    [[nodiscard]] auto FindSelectionSet(SelectionSetId id) const noexcept -> const SelectionSet*;
    [[nodiscard]] auto CreateSelectionSet(std::string name,
                                          std::span<const core::SceneEntityId> members)
        -> Result<SelectionSetId>;
    [[nodiscard]] auto MoveSelectionSet(scene::SelectionSetId id, std::size_t index)
        -> Result<void>;
    [[nodiscard]] auto InsertSelectionSetAt(SelectionSet set, std::size_t index) -> Result<void>;
    [[nodiscard]] auto RemoveSelectionSet(SelectionSetId id) -> Result<void>;
    [[nodiscard]] auto RenameSelectionSet(SelectionSetId id, std::string name) -> Result<void>;
    [[nodiscard]] auto AddSelectionSetMembers(SelectionSetId id,
                                              std::span<const core::SceneEntityId> members)
        -> Result<void>;
    [[nodiscard]] auto RemoveSelectionSetMembers(SelectionSetId id,
                                                 std::span<const core::SceneEntityId> members)
        -> Result<void>;
    [[nodiscard]] auto SetSelectionSetMembers(SelectionSetId id,
                                              std::span<const core::SceneEntityId> members)
        -> Result<void>;

    // Transfer authored data together with the matching ECS state during document replacement.
    void SwapAuthoredSceneState(World& other) noexcept;

    [[nodiscard]] auto InitializeSnapshotCodecs() -> duct::Result<void>;

    [[nodiscard]] auto CaptureSubtree(duct::ecs::EntityHandle root) const
        -> duct::Result<SubtreeSnapshot>;
    // The destination must be empty. On failure its owner discards the unpublished destination.
    [[nodiscard]] auto CloneTo(World& destination) const -> duct::Result<void>;
    [[nodiscard]] auto RestoreSubtree(const SubtreeSnapshot& snapshot) -> duct::Result<void>;
    // Instantiates a snapshot with caller-owned identities. The root appends to parentId;
    // internal parents and Tag retention follow the mapping. Failure rolls back the world.
    [[nodiscard]] auto RestoreSubtreeWithIds(const SubtreeSnapshot& snapshot,
                                             const SubtreeIdentityMap& ids,
                                             const SubtreePlacement& placement)
        -> duct::Result<void>;

    [[nodiscard]] auto HasSnapshotCodec(duct::ecs::ComponentTypeId type) const noexcept -> bool;
    [[nodiscard]] auto
    GetSnapshotCodecDiagnosticName(duct::ecs::ComponentTypeId type) const noexcept
        -> std::optional<std::string_view>;

    template <typename T, typename SnapshotT, typename CaptureFn, typename RestoreFn>
    [[nodiscard]] auto RegisterSnapshotCodec(std::string_view diagnosticName, CaptureFn&& capture,
                                             RestoreFn&& restore) -> duct::Result<void>;

    [[nodiscard]] auto GetWorld() noexcept -> duct::ecs::World&;
    [[nodiscard]] auto GetWorld() const noexcept -> const duct::ecs::World&;

    // The publisher keeps the atlas resource live while the set is installed.
    [[nodiscard]] auto SetLightmaps(std::shared_ptr<const LightmapSet> lightmaps)
        -> duct::Result<void>;
    [[nodiscard]] auto GetLightmaps() const noexcept -> const LightmapSet* {
        return lightmaps_.get();
    }
    [[nodiscard]] auto ShareLightmaps() const noexcept -> std::shared_ptr<const LightmapSet> {
        return lightmaps_;
    }
    // Persistent asset reference, separate from the mounted runtime snapshot.
    [[nodiscard]] auto GetBakedLightmapAssetId() const noexcept -> core::AssetId;
    void SetBakedLightmapAssetId(core::AssetId id) noexcept;
    [[nodiscard]] auto GetLightmapBakeSettings() const noexcept -> LightmapBakeSettings {
        return lightmapBakeSettings_;
    }
    [[nodiscard]] auto SetLightmapBakeSettings(LightmapBakeSettings settings) -> Result<void>;

    // Creates an entity with a fresh persistent identity. Adds the standard
    // Transform/LocalToWorld/TransformDirty/SceneId components; on any failure
    // the half-built entity is rolled back and an error is returned so callers
    // never observe a partially constructed entity.
    [[nodiscard]] auto CreateEntity() -> duct::Result<duct::ecs::EntityHandle>;

    // Creates an entity bound to an existing persistent identity (load path).
    // Fails if the id is null or already present in this scene.
    [[nodiscard]] auto CreateEntityWithId(duct::core::SceneEntityId id)
        -> duct::Result<duct::ecs::EntityHandle>;

    [[nodiscard]] auto DestroyEntity(duct::ecs::EntityHandle entity) -> duct::Result<void>;

    // ── Persistent identity ──
    [[nodiscard]] auto GetSceneId(duct::ecs::EntityHandle entity) const
        -> std::optional<duct::core::SceneEntityId>;
    [[nodiscard]] auto FindBySceneId(duct::core::SceneEntityId id) const
        -> std::optional<duct::ecs::EntityHandle>;

    [[nodiscard]] auto MarkTransformDirty(duct::ecs::EntityHandle entity) -> duct::Result<void>;
    [[nodiscard]] auto SetTransform(duct::ecs::EntityHandle entity, Transform value)
        -> duct::Result<void>;

    [[nodiscard]] auto SetParent(duct::ecs::EntityHandle child, duct::ecs::EntityHandle parent)
        -> duct::Result<void>;
    // Reparents child and inserts it at siblingIndex in the destination
    // parent's resulting Children list. siblingIndex is interpreted after
    // removing child from its current position, so same-parent reorder is
    // deterministic. SetParent retains append semantics.
    [[nodiscard]] auto SetParentAt(duct::ecs::EntityHandle child, duct::ecs::EntityHandle parent,
                                   std::size_t siblingIndex) -> duct::Result<void>;
    [[nodiscard]] auto ClearParent(duct::ecs::EntityHandle child) -> duct::Result<void>;
    // Root insertion index is measured after removing child, if it is already a root.
    [[nodiscard]] auto ClearParentAt(duct::ecs::EntityHandle child, std::size_t rootIndex)
        -> duct::Result<void>;
    [[nodiscard]] auto GetRootEntities() const -> std::vector<duct::ecs::EntityHandle>;
    [[nodiscard]] auto GetParent(duct::ecs::EntityHandle entity) const
        -> std::optional<duct::ecs::EntityHandle>;
    [[nodiscard]] auto GetChildren(duct::ecs::EntityHandle entity) const
        -> std::vector<duct::ecs::EntityHandle>;

    // Changes when the authored entity list, hierarchy order, or names may have changed.
    [[nodiscard]] auto EntityHierarchyRevision() const noexcept -> std::uint64_t {
        return entityHierarchyRevision_;
    }

    [[nodiscard]] auto SetName(duct::ecs::EntityHandle entity, std::string name)
        -> duct::Result<void>;
    [[nodiscard]] auto GetName(duct::ecs::EntityHandle entity) const -> std::string;
    [[nodiscard]] auto FindByName(std::string_view name) const
        -> std::vector<duct::ecs::EntityHandle>;

    [[nodiscard]] auto SetTag(duct::ecs::EntityHandle entity, std::string tag)
        -> duct::Result<void>;
    [[nodiscard]] auto RemoveTag(duct::ecs::EntityHandle entity) -> duct::Result<void>;
    [[nodiscard]] auto FindByTag(std::string_view tag) const
        -> std::optional<duct::ecs::EntityHandle>;

    [[nodiscard]] auto RebuildIndices() -> duct::Result<void>;
    [[nodiscard]] auto EntityCount() const -> std::size_t;

    // ── Unknown component records ──
    // Query the World singleton store; the only public surface for opaque
    // unknown-component payloads loaded from a scene file. A missing store is
    // a scene runtime mis-wire: debug/development assert, then treat as empty.
    [[nodiscard]] auto HasUnknownComponents(duct::core::SceneEntityId id) const -> bool;
    [[nodiscard]] auto GetUnknownComponents(duct::core::SceneEntityId id) const
        -> std::vector<UnknownComponentRecord>;

  private:
    friend class detail::SceneSnapshotOperations;
    friend class Serializer;

    [[nodiscard]] auto SetParentInternal(duct::ecs::EntityHandle child,
                                         duct::ecs::EntityHandle parent,
                                         std::optional<std::size_t> siblingIndex)
        -> duct::Result<void>;

    std::vector<duct::ecs::EntityHandle> rootOrder_;
    std::uint64_t entityHierarchyRevision_ = 0;
    std::vector<SceneLayer> layers_{{.name = "Default"}};
    std::unordered_map<core::SceneEntityId, SceneLayerId, core::SceneEntityIdHash> entityLayers_;
    std::vector<SelectionSet> selectionSets_;

    duct::ecs::World* world_ = nullptr;
    std::shared_ptr<const LightmapSet> lightmaps_;
    LightmapBakeSettings lightmapBakeSettings_{};
    core::AssetId bakedLightmapAssetId_{};
    std::unordered_map<std::string, duct::ecs::EntityHandle, std::hash<std::string>,
                       std::equal_to<std::string>>
        tagIndex_;
    std::unordered_map<duct::core::SceneEntityId, duct::ecs::EntityHandle,
                       duct::core::SceneEntityIdHash>
        idToEntity_;
    duct::ecs::ComponentSnapshotRegistry snapshotCodecs_;
    std::unordered_set<duct::ecs::ComponentTypeId> accountedComponentTypes_;
    bool snapshotCodecsInitialized_ = false;
};

template <typename T, typename SnapshotT, typename CaptureFn, typename RestoreFn>
auto World::RegisterSnapshotCodec(std::string_view diagnosticName, CaptureFn&& capture,
                                  RestoreFn&& restore) -> duct::Result<void> {
    if (!snapshotCodecsInitialized_) {
        return duct::Result<void>::Err(
            duct::ErrorCode::NotInitialized,
            "Scene snapshot codecs must be initialized before registering an extension codec",
            duct::ErrorSubsystem::Application);
    }
    auto registered = snapshotCodecs_.Register<T, SnapshotT>(
        diagnosticName, std::forward<CaptureFn>(capture), std::forward<RestoreFn>(restore));
    if (registered.IsErr()) {
        return registered;
    }
    accountedComponentTypes_.insert(duct::ecs::ComponentTypeIdOf<T>());
    return duct::Result<void>::Ok();
}

} // namespace duct::scene
