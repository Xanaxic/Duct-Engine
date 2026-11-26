#pragma once

#include "editor_resource_lease.h"
#include "engine/core/error/result.h"
#include "engine/core/math/double3.h"
#include "engine/core/math/mat4.h"
#include "engine/rendering/render_runtime/ray_bake_scene_layout.h"
#include "engine/rendering/scene_renderer/physical_sky.h"
#include "engine/scene/scene_lightmaps.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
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

using render_runtime::BakeUint4;
using render_runtime::GpuBakeMaterial;
using render_runtime::GpuBakeTriangle;
using render_runtime::GpuBvhNode;
using render_runtime::RayBakeBackend;
using render_runtime::SceneHeader;

struct alignas(16) TexelWorkItem {
    BakeUint4 position;  // local P, primitive ID
    BakeUint4 geometric; // Ng, receiver index
    BakeUint4 shading;   // Nref, chart ID local to receiver
    BakeUint4 sample;    // footprint in metres (FP32), valid (uint), barycentric w1/w2 (FP32)
};

static_assert(sizeof(TexelWorkItem) == 64 && alignof(TexelWorkItem) == 16);

struct PackedLightmapReceiver {
    core::SceneEntityId entity;
    scene::LightmapSurface surface;
    std::uint32_t x, y, size;
};

struct PackedRayBakeScene {
    SceneHeader header;
    math::double3 worldOrigin;
    std::vector<BakeUint4> scene;         // uint4 offsets; starts with header
    std::vector<std::uint32_t> maskAlpha; // Four linear mip-0 alpha texels per word.
    std::vector<render_runtime::RayBakeHardwareInstance> hardware;
    std::size_t maskMaterials = 0, maskTriangles = 0, alphaSourcePlanes = 0, alphaUniquePlanes = 0;
    std::size_t maskAuxBytes = 0;
    double bvhMs = 0.0, metadataMs = 0.0, skyMs = 0.0;
};

struct PackedLightmapScene {
    PackedRayBakeScene ray;
    std::uint32_t width, height; // Logic half-page; the output texture is width × (2 * height).
    std::vector<PackedLightmapReceiver> receivers; // indexed by packed receiver ID
    // u1, dense half-page row order; each texel occupies four uint4s. Uncovered texels are zero.
    std::vector<TexelWorkItem> texels;
    ResourceLease receiverMeshes;
    std::vector<core::AssetId> dependencies;
};

// The editor thread holds the registry leases; only the immutable views below are read by the job.
struct RayBakeScene {
    struct Instance {
        math::float4x4 transform;
        core::SceneEntityId instanceKey;
        std::string name;
        core::AssetId meshAsset;
        core::ArtifactId geometryKey;
        const resource::MeshResource* mesh;
        std::vector<core::AssetId> materials;
        std::uint8_t participation = render_runtime::kRayBakeLightmap;
    };
    ResourceLease meshes, shadingResources;
    std::vector<Instance> instances;
    std::unordered_map<core::AssetId, resource::Handle<resource::MeshResource>, core::AssetIdHash>
        meshHandles;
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

// Read a frozen world whose LocalToWorld components have already been updated.
[[nodiscard]] auto CollectRayBakeScene(scene::World& snapshot,
                                       const resource::AssetRegistry& assets,
                                       resource::Registry& resources, std::uint8_t participation,
                                       core::AssetId fallbackEnvironment = {})
    -> Result<RayBakeScene>;

[[nodiscard]] auto
FreezeRayBakeScene(const scene::World& author, const resource::AssetRegistry& assets,
                   resource::Registry& resources, core::AssetId fallbackEnvironment = {})
    -> Result<RayBakeScene>;
[[nodiscard]] auto PackRayBakeScene(const RayBakeScene& source, const std::atomic_bool& cancelled,
                                    RayBakeBackend backend = RayBakeBackend::Software)
    -> Result<PackedRayBakeScene>;

[[nodiscard]] auto
FreezeLightmapBakeScene(const scene::World& author, const resource::AssetRegistry& assets,
                        resource::Registry& resources, core::AssetId fallbackEnvironment)
    -> Result<RayBakeScene>;
[[nodiscard]] auto PackLightmapBakeScene(const RayBakeScene& source,
                                         const std::atomic_bool& cancelled,
                                         RayBakeBackend backend = RayBakeBackend::Software)
    -> Result<PackedLightmapScene>;

[[nodiscard]] auto
PrepareLightmapBakeScene(const scene::World& author, const resource::AssetRegistry& assets,
                         resource::Registry& resources, core::AssetId fallbackEnvironment = {})
    -> Result<PackedLightmapScene>;

} // namespace duct::editor
