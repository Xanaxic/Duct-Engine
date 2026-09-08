#pragma once

#include "engine/core/identity/entity_handle.h"
#include "engine/core/math/geometry.h"
#include <cstdint>
#include <vector>

namespace duct::scene_renderer {
struct CullingCandidate {
    duct::ecs::EntityHandle entity{};
    duct::math::AABB worldBounds{};
};
struct EntityVisibility {
    duct::ecs::EntityHandle entity{};
    bool visible = true;
};

// Owning, view-local classification. Unclassified entities remain conservatively visible.
// Construction orders the contiguous entries for entity lookup and preserves the first duplicate.
class ViewCullingResult {
  public:
    ViewCullingResult() = default;
    ViewCullingResult(std::uint64_t generation, bool hasActiveCamera,
                      std::vector<EntityVisibility> classifications);
    std::uint64_t generation = 0;
    bool hasActiveCamera = false;
    [[nodiscard]] auto IsCulled(duct::ecs::EntityHandle entity) const noexcept -> bool;
    [[nodiscard]] auto IsClassifiedVisible(duct::ecs::EntityHandle entity) const noexcept -> bool;

  private:
    [[nodiscard]] auto Find(duct::ecs::EntityHandle entity) const noexcept
        -> const EntityVisibility*;
    std::vector<EntityVisibility> classifications_;
};
} // namespace duct::scene_renderer
