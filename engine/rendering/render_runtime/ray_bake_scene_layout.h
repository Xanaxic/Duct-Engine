#pragma once

#include "shaders/common/ray_bake_constants.inc"

#include <array>
#include <cstdint>

namespace duct::render_runtime {

using BakeUint4 = std::array<std::uint32_t, 4>;

struct alignas(16) SceneHeader {
    BakeUint4 geometry;     // node offset/count, triangle offset/count
    BakeUint4 materials;    // material offset/count, directional light offset/count (one record)
    BakeUint4 lightsAndSky; // local light offset/count, sky offset/texel count
    BakeUint4 origin;       // world-space origin.xyz as FP32 bits, zero
};

struct alignas(16) GpuBvhNode {
    BakeUint4 minimum; // bmin.xyz, left or first triangle
    BakeUint4 maximum; // bmax.xyz, right or (0x80000000 | count)
};

struct alignas(16) GpuBakeTriangle {
    BakeUint4 p0; // position.xyz, material index
    BakeUint4 p1; // position.xyz, primitive ID (independent of BVH order)
    BakeUint4 p2; // position.xyz, participation and flags
    BakeUint4 ng; // geometric normal.xyz, auxiliary record index
};

struct alignas(16) GpuBakeMaterial {
    BakeUint4 reflectance; // rho.xyz, flags (bit 0: double sided)
    BakeUint4 emission;    // Le.xyz, zero
};

inline constexpr std::uint32_t kRayBakeLightmap = DUCT_RAY_BAKE_LIGHTMAP;
inline constexpr std::uint32_t kRayBakeNoAux = 0xffffffffU;

static_assert(sizeof(SceneHeader) == 64 && alignof(SceneHeader) == 16);
static_assert(sizeof(GpuBvhNode) == 32 && alignof(GpuBvhNode) == 16);
static_assert(sizeof(GpuBakeTriangle) == 64 && alignof(GpuBakeTriangle) == 16);
static_assert(sizeof(GpuBakeTriangle) == DUCT_RAY_BAKE_TRIANGLE_WORDS * sizeof(BakeUint4));
static_assert(sizeof(GpuBakeMaterial) == 32 && alignof(GpuBakeMaterial) == 16);

} // namespace duct::render_runtime
