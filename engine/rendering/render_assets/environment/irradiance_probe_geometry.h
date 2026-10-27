#pragma once

#include "engine/core/math/geometry.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace duct::render_assets {

// The closed oriented boundaries of one mesh (including cavity shells). Shading properties do
// not establish containment. Positions are in the same space as the query point.
struct IrradianceSolid {
    math::AABB bounds;
    std::vector<std::array<math::float3, 3>> triangles;
    [[nodiscard]] auto Contains(math::float3 position) const noexcept -> bool;
};

// Input is validated triangle geometry. Weld exact positions (including UV/normal seams),
// retain only components whose directed edges balance (closed oriented chains). Touching solid
// shells may share an edge; open boundary edges do not balance. No epsilon sealing.
[[nodiscard]] auto MakeIrradianceSolid(std::span<const math::float3> positions,
                                       std::span<const std::uint32_t> indices) -> IrradianceSolid;

} // namespace duct::render_assets
