#pragma once

#include "engine/core/identity/entity_handle.h"
#include "engine/core/math/geometry.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace duct::scene_renderer {

struct CullingCandidate {
    duct::ecs::EntityHandle entity{};
    duct::math::AABB worldBounds{};
};

// Owning, view-local frustum classification. Entities missing from visibleByEntity were not
// frustum-tested and stay conservatively visible to the extractor.
class ViewCullingResult {
  public:
    std::uint64_t generation = 0;
    bool hasActiveCamera = false;
    std::unordered_map<duct::ecs::EntityHandle, bool, duct::ecs::EntityHandle::Hash> visibleByEntity;

    [[nodiscard]] auto IsCulled(duct::ecs::EntityHandle entity) const noexcept -> bool {
        const auto it = visibleByEntity.find(entity);
        if (it == visibleByEntity.end()) {
            return false;
        }
        return !it->second;
    }

    [[nodiscard]] auto IsClassifiedVisible(duct::ecs::EntityHandle entity) const noexcept -> bool {
        const auto it = visibleByEntity.find(entity);
        if (it == visibleByEntity.end()) {
            return false;
        }
        return it->second;
    }
};

} // namespace duct::scene_renderer
