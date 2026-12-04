#pragma once

#include "render_item.h"
#include "visibility_set.h"

#include "engine/core/math/geometry.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace duct::scene_renderer {

struct RenderItemBatchDiagnostics {
    std::size_t matchedEntityCount = 0;
    std::size_t generatedRenderItemCount = 0;
    std::size_t skippedInvalidResourceCount = 0;
    std::size_t skippedMissingResourceCount = 0;
    std::size_t conversionErrorCount = 0;
};

// Frame-local, backend-neutral scene extraction output. Emits static mesh
// items; the typed vectors below reserve stable contributor output slots for
// skinning, particle, terrain and procedural producers without changing the
// base contract.
class RenderItemBatch {
  public:
    void Clear() noexcept;
    void SetFrameSerial(std::uint64_t frameSerial) noexcept;
    [[nodiscard]] auto GetFrameSerial() const noexcept -> std::uint64_t;

    void AddStaticMeshItem(RenderItem item);
    void AddShadowCasterItem(RenderItem item, math::AABB worldBounds);

    [[nodiscard]] auto GetItems() const noexcept -> std::span<const RenderItem>;
    void AddOceanContactItem(const RenderItem& item) { oceanContactItems_.push_back(item); }
    [[nodiscard]] auto GetOceanContactItems() const noexcept -> std::span<const RenderItem> {
        return oceanContactItems_;
    }
    [[nodiscard]] auto GetShadowCasterItems() const noexcept -> std::span<const RenderItem>;
    [[nodiscard]] auto GetShadowCasterBounds() const noexcept -> std::span<const math::AABB>;
    [[nodiscard]] auto GetStaticMeshItems() const noexcept -> std::span<const RenderItem>;
    [[nodiscard]] auto GetSkinnedMeshItems() const noexcept -> std::span<const RenderItem>;
    [[nodiscard]] auto GetParticleItems() const noexcept -> std::span<const RenderItem>;
    [[nodiscard]] auto GetTerrainPatchItems() const noexcept -> std::span<const RenderItem>;
    [[nodiscard]] auto GetProceduralItems() const noexcept -> std::span<const RenderItem>;

    [[nodiscard]] auto GetVisibilitySet() const noexcept -> const VisibilitySet&;
    [[nodiscard]] auto GetVisibilitySet() noexcept -> VisibilitySet&;
    [[nodiscard]] auto GetDiagnostics() const noexcept -> const RenderItemBatchDiagnostics&;
    [[nodiscard]] auto GetDiagnostics() noexcept -> RenderItemBatchDiagnostics&;

  private:
    std::uint64_t frameSerial_ = 0;
    std::vector<RenderItem> items_;
    std::vector<RenderItem> staticMeshItems_;
    std::vector<RenderItem> shadowCasterItems_;
    std::vector<RenderItem> oceanContactItems_;
    std::vector<math::AABB> shadowCasterBounds_;
    std::vector<RenderItem> skinnedMeshItems_;
    std::vector<RenderItem> particleItems_;
    std::vector<RenderItem> terrainPatchItems_;
    std::vector<RenderItem> proceduralItems_;
    VisibilitySet visibilitySet_;
    RenderItemBatchDiagnostics diagnostics_{};
};

} // namespace duct::scene_renderer
