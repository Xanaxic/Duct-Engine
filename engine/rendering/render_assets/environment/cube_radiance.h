#pragma once

#include "engine/core/error/assert.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"

#include <array>
#include <cstdint>
#include <vector>

namespace duct::render_assets {

// Linear HDR, +X,-X,+Y,-Y,+Z,-Z. Rows run from the top of each image downward.
struct CubeRadiance {
    std::uint32_t size = 0;
    std::array<std::vector<math::float4>, 6> faces{};
};

inline constexpr std::array<math::float3, 6> kCubeForward{
    math::float3{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
inline constexpr std::array<math::float3, 6> kCubeUp{
    math::float3{0, 1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {0, 1, 0}, {0, 1, 0}};
inline constexpr std::array<math::float3, 6> kCubeRight{
    math::float3{0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {-1, 0, 0}};

[[nodiscard]] inline auto CubeDirection(std::uint32_t face, float u, float v) -> math::float3 {
    DUCT_ASSERT(face < 6, "Cube face index out of range");
    return math::Normalize(kCubeForward[face] + kCubeRight[face] * u - kCubeUp[face] * v);
}

} // namespace duct::render_assets
