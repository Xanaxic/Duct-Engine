#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/ecs/component_snapshot.h"
#include "engine/scene/components/scene_unknown_component_store.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace duct::scene {

class World;
struct SubtreeEntityMetadata {
    duct::core::SceneEntityId id;
    std::optional<std::string> name;
    std::optional<std::string> tag;
};
namespace detail {
class SceneSnapshotOperations;
} // namespace detail

class SubtreeSnapshot final {
  public:
    SubtreeSnapshot() = default;
    ~SubtreeSnapshot() = default;

    SubtreeSnapshot(const SubtreeSnapshot&) = delete;
    auto operator=(const SubtreeSnapshot&) -> SubtreeSnapshot& = delete;
    SubtreeSnapshot(SubtreeSnapshot&&) noexcept = default;
    auto operator=(SubtreeSnapshot&&) noexcept -> SubtreeSnapshot& = default;

    [[nodiscard]] auto RootId() const noexcept -> duct::core::SceneEntityId { return rootId; }
    [[nodiscard]] auto EntityCount() const noexcept -> std::size_t { return entities.size(); }

    [[nodiscard]] auto EntityMetadata() const -> std::vector<SubtreeEntityMetadata>;

  private:
    struct ComponentSnapshot {
        duct::ecs::ComponentTypeId type{};
        std::string diagnosticName{};
        duct::ecs::ErasedComponentBlob blob{};
    };

    struct EntitySnapshot {
        duct::core::SceneEntityId id{};
        std::optional<duct::core::SceneEntityId> parentId{};
        // Position at capture, in the children list or the scene root list.
        std::optional<std::size_t> siblingIndex{};
        std::optional<std::string> name{};
        std::optional<std::string> tag{};
        std::vector<ComponentSnapshot> components{};
        bool hasUnknownComponents = false;
        std::vector<UnknownComponentRecord> unknownComponents{};
    };

    duct::core::SceneEntityId rootId{};
    std::vector<EntitySnapshot> entities{};

    friend class World;
    friend class detail::SceneSnapshotOperations;
};

} // namespace duct::scene
