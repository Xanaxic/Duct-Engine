#pragma once

#include "render_item.h"

#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace duct::scene_renderer {

enum class VisibilityReason : std::uint8_t {
    Visible,
    NoActiveCamera,
    MissingRenderVisibility,
    StaleRenderVisibility,
    CulledByFrustum,
    HiddenByAuthoring,
    NullMeshReference,
    MissingMeshResource,
    InvalidResource,
};

struct VisibilityEntry {
    duct::core::SceneEntityId sourceSceneEntity{};
    duct::ecs::EntityHandle sourceRuntimeEntity{};
    VisibilityClassification classification = VisibilityClassification::Visible;
    VisibilityReason reason = VisibilityReason::Visible;
    std::uint64_t cullingGeneration = 0;
};

// Frame-local visibility snapshot. RF-04 populates it from CPU frustum culling results;
// RF-15 may replace the producer with GPU visibility without changing SceneRenderer output.
class VisibilitySet {
  public:
    void Clear() noexcept;
    void Add(VisibilityEntry entry);

    [[nodiscard]] auto GetEntries() const noexcept -> std::span<const VisibilityEntry>;
    [[nodiscard]] auto GetVisibleCount() const noexcept -> std::size_t;
    [[nodiscard]] auto GetCulledCount() const noexcept -> std::size_t;

  private:
    std::vector<VisibilityEntry> entries_;
    std::size_t visibleCount_ = 0;
    std::size_t culledCount_ = 0;
};

} // namespace duct::scene_renderer
