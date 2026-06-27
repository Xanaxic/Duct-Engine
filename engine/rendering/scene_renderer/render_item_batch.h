#pragma once

#include "render_item.h"
#include "visibility_set.h"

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

// Frame-local, backend-neutral scene extraction output. The first RF-04 producer emits static
// mesh items only; the typed vectors below reserve stable contributor output slots for later
// skinning, particle, terrain and procedural producers without reshaping the base contract.
class RenderItemBatch {
  public:
    void Clear() noexcept;
    void SetFrameSerial(std::uint64_t frameSerial) noexcept;
    [[nodiscard]] auto GetFrameSerial() const noexcept -> std::uint64_t;

    void AddStaticMeshItem(RenderItem item);

    [[nodiscard]] auto GetItems() const noexcept -> std::span<const RenderItem>;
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
    std::vector<RenderItem> skinnedMeshItems_;
    std::vector<RenderItem> particleItems_;
    std::vector<RenderItem> terrainPatchItems_;
    std::vector<RenderItem> proceduralItems_;
    VisibilitySet visibilitySet_;
    RenderItemBatchDiagnostics diagnostics_{};
};

} // namespace duct::scene_renderer
