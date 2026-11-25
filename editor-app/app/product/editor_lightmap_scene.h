#pragma once

#include "editor_resource_lease.h"
#include "engine/core/error/result.h"
#include "engine/core/math/double3.h"
#include "engine/core/math/mat4.h"
#include "engine/rendering/scene_renderer/physical_sky.h"
#include "engine/scene/scene_lightmaps.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace duct::resource {
class AssetRegistry;
class Registry;
class EnvironmentResource;
class MaterialResource;
class MeshResource;
class TextureResource;
} // namespace duct::resource

namespace duct::scene {
class World;
}

namespace duct::editor {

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
    BakeUint4 p1; // position.xyz, receiver index
    BakeUint4 p2; // position.xyz, primitive ID (stable even when BVH changes the array order)
    BakeUint4 n0;
    BakeUint4 n1;
    BakeUint4 n2;
    BakeUint4 ng;
};

struct alignas(16) GpuBakeMaterial {
    BakeUint4 reflectance; // rho.xyz, flags (bit 0: double sided)
    BakeUint4 emission;    // Le.xyz, zero
};

struct alignas(16) TexelWorkItem {
    BakeUint4 position;  // local P, primitive ID
    BakeUint4 geometric; // Ng, receiver index
    BakeUint4 shading;   // Nref, chart ID local to receiver
    BakeUint4 sample;    // footprint in metres (FP32), valid (uint), barycentric w1/w2 (FP32)
};

static_assert(sizeof(SceneHeader) == 64 && alignof(SceneHeader) == 16);
static_assert(sizeof(GpuBvhNode) == 32 && alignof(GpuBvhNode) == 16);
static_assert(sizeof(GpuBakeTriangle) == 112 && alignof(GpuBakeTriangle) == 16);
static_assert(sizeof(GpuBakeMaterial) == 32 && alignof(GpuBakeMaterial) == 16);
static_assert(sizeof(TexelWorkItem) == 64 && alignof(TexelWorkItem) == 16);

struct PackedLightmapReceiver {
    core::SceneEntityId entity;
    scene::LightmapSurface surface;
    std::uint32_t x, y, size;
};

struct PackedLightmapScene {
    SceneHeader header;
    math::double3 worldOrigin;
    std::uint32_t width, height; // Logic half-page; the output texture is width × (2 * height).
    std::vector<PackedLightmapReceiver> receivers; // indexed by packed receiver ID
    std::vector<BakeUint4> scene;                  // u0, starts with header; offsets in uint4 units
    // u1, dense half-page row order; each texel occupies four uint4s. Uncovered texels are zero.
    std::vector<TexelWorkItem> texels;
    ResourceLease receiverMeshes;
    std::vector<core::AssetId> dependencies;
};

// The editor thread holds the registry leases; only the immutable views below are read by the job.
struct LightmapBakeSource {
    struct Receiver {
        core::SceneEntityId entity;
        std::string name;
        scene::LightmapSurface surface;
        math::float4x4 transform;
        const resource::MeshResource* mesh;
        std::vector<core::AssetId> materials;
    };
    ResourceLease receiverMeshes, shadingResources;
    std::vector<Receiver> receivers;
    std::unordered_map<core::AssetId, const resource::MaterialResource*, core::AssetIdHash>
        materials;
    std::unordered_map<core::AssetId, const resource::TextureResource*, core::AssetIdHash> textures;
    scene_renderer::RenderLightingData lighting;
    struct PhysicalEnvironment {
        scene::PhysicalSkySettings sky;
        scene_renderer::PhysicalSun sun;
    };
    std::optional<PhysicalEnvironment> physical;
    const resource::EnvironmentResource* environment = nullptr;
    core::AssetId environmentAsset{};
    double freezeMs = 0.0;
};

[[nodiscard]] auto
FreezeLightmapBakeScene(const scene::World& author, const resource::AssetRegistry& assets,
                        resource::Registry& resources, core::AssetId fallbackEnvironment)
    -> Result<LightmapBakeSource>;
[[nodiscard]] auto PackLightmapBakeScene(const LightmapBakeSource& source,
                                         const std::atomic_bool& cancelled)
    -> Result<PackedLightmapScene>;

[[nodiscard]] auto
PrepareLightmapBakeScene(const scene::World& author, const resource::AssetRegistry& assets,
                         resource::Registry& resources, core::AssetId fallbackEnvironment = {})
    -> Result<PackedLightmapScene>;

} // namespace duct::editor
