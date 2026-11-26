#pragma once

#include "engine/core/math/geometry.h"
#include "engine/core/math/vec2.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <span>
#include <vector>

namespace duct::render_assets {

// The closed oriented boundaries of one mesh (including cavity shells). Shading properties do
// not establish containment. Positions are in the same space as the query point.
struct IrradianceSolid {
    math::AABB bounds;
    std::vector<std::array<math::float3, 3>> triangles;
    // The double-precision solid-angle oracle handles exact boundary cases.
    [[nodiscard]] auto Contains(math::float3 position) const noexcept -> bool;
    // Prepare once before the first batched query. Must not race with queries.
    void BuildProjection();
    [[nodiscard]] auto ContainsProjected(math::float3 position) const noexcept -> bool;

  private:
    struct ProjectionNode {
        math::float2 min, max; // YZ bounds
        std::uint32_t first, count, right;
    };
    std::vector<std::uint32_t> projectedOrder_;
    std::vector<ProjectionNode> projection_;
};

// Input is validated triangle geometry. Weld exact positions (including UV/normal seams),
// retain only components whose directed edges balance (closed oriented chains). Touching solid
// shells may share an edge; open boundary edges do not balance. No epsilon sealing.
[[nodiscard]] auto MakeIrradianceSolid(std::span<const math::float3> positions,
                                       std::span<const std::uint32_t> indices,
                                       const std::atomic_bool* cancelled = nullptr)
    -> IrradianceSolid;

} // namespace duct::render_assets
