#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/ecs/component_snapshot.h"
#include "engine/scene/components/scene_unknown_component_store.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace duct::scene {

class SceneWorld;
namespace detail {
class SceneSnapshotOperations;
} // namespace detail

class SceneSubtreeSnapshot final {
  public:
    SceneSubtreeSnapshot() = default;
    ~SceneSubtreeSnapshot() = default;

    SceneSubtreeSnapshot(const SceneSubtreeSnapshot&) = delete;
    auto operator=(const SceneSubtreeSnapshot&) -> SceneSubtreeSnapshot& = delete;
    SceneSubtreeSnapshot(SceneSubtreeSnapshot&&) noexcept = default;
    auto operator=(SceneSubtreeSnapshot&&) noexcept -> SceneSubtreeSnapshot& = default;

    [[nodiscard]] auto RootId() const noexcept -> duct::core::SceneEntityId { return rootId; }
    [[nodiscard]] auto EntityCount() const noexcept -> std::size_t { return entities.size(); }

  private:
    struct ComponentSnapshot {
        duct::ecs::ComponentTypeId type{};
        std::string diagnosticName{};
        duct::ecs::ErasedComponentBlob blob{};
    };

    struct EntitySnapshot {
        duct::core::SceneEntityId id{};
        std::optional<duct::core::SceneEntityId> parentId{};
        std::optional<std::size_t> siblingIndex{};
        std::optional<std::string> name{};
        std::optional<std::string> tag{};
        std::vector<ComponentSnapshot> components{};
        bool hasUnknownComponents = false;
        std::vector<UnknownComponentRecord> unknownComponents{};
    };

    duct::core::SceneEntityId rootId{};
    std::vector<EntitySnapshot> entities{};

    friend class SceneWorld;
    friend class detail::SceneSnapshotOperations;
};

} // namespace duct::scene
