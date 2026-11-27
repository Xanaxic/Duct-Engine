#pragma once

#include "shaders/src/common/ray_bake_constants.inc"

#include "engine/core/identity/artifact_id.h"
#include "engine/resource/resource_handle.h"

#include <array>
#include <cstdint>
#include <vector>

namespace duct::resource {
class MeshResource;
}

namespace duct::render_runtime {

enum class RayBakeBackend { Hardware, Software };

inline constexpr std::uint8_t kRayBakeLightmap = DUCT_RAY_BAKE_LIGHTMAP;
inline constexpr std::uint8_t kRayBakeProbe = DUCT_RAY_BAKE_PROBE;

// One partition per submitted build frame, including single large authored submeshes.
inline constexpr std::uint32_t kMaxRayBakeBlasPrimitives = 1U << 20;

struct RayBakeGeometryRange {
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
    friend auto operator==(const RayBakeGeometryRange&, const RayBakeGeometryRange&)
        -> bool = default;
};

struct RayBakeHardwareInstance {
    resource::Handle<resource::MeshResource> mesh;
    core::ArtifactId geometryKey;
    std::array<float, 12> objectToBake{};
    std::vector<RayBakeGeometryRange> ranges;
    std::uint8_t participation = kRayBakeLightmap;
};

using BakeUint4 = std::array<std::uint32_t, 4>;

struct alignas(16) SceneHeader {
    BakeUint4 geometry;     // node offset/count, triangle offset/count
    BakeUint4 materials;    // material offset/count, directional light offset/count (one record)
    BakeUint4 lightsAndSky; // local light offset/count, sky offset/texel count
    BakeUint4 origin;       // world-space origin.xyz as FP32 bits, MASK corner table offset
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
    BakeUint4 emission;    // Le.xyz, absolute MASK material record address (0 for Opaque)
};

inline constexpr std::uint32_t kRayBakeNoAux = DUCT_RAY_BAKE_NO_AUX;

static_assert(sizeof(SceneHeader) == 64 && alignof(SceneHeader) == 16);
static_assert(sizeof(GpuBvhNode) == 32 && alignof(GpuBvhNode) == 16);
static_assert(sizeof(GpuBakeTriangle) == 64 && alignof(GpuBakeTriangle) == 16);
static_assert(sizeof(GpuBakeTriangle) == DUCT_RAY_BAKE_TRIANGLE_WORDS * sizeof(BakeUint4));
static_assert(sizeof(GpuBakeMaterial) == 32 && alignof(GpuBakeMaterial) == 16);

} // namespace duct::render_runtime
