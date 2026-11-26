#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/mat4.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include "engine/scene/scene_lightmaps.h"

#include <cstdint>
#include <optional>

namespace duct::scene_renderer {

enum class RenderItemKind : std::uint8_t {
    StaticMesh,
    SkinnedMesh,
    Particle,
    TerrainPatch,
    Procedural,
};

enum class RenderQueue : std::uint8_t {
    Opaque,
    AlphaTest,
    Transparent,
    ShadowCaster,
};

enum class VisibilityClassification : std::uint8_t {
    Visible,
    Culled,
    HiddenByAuthoring,
    SkippedNullResource,
    SkippedInvalidResource,
    SkippedMissingResource,
};

struct RenderItemInstanceRange {
    std::uint32_t firstInstance = 0;
    std::uint32_t instanceCount = 1;
};

struct RenderItemMotionData {
    bool hasPreviousTransform = false;
    bool writesMotionVector = false;
};

// Backend-neutral scene extraction intent. This type deliberately carries scene/resource
// identity and CPU extraction data only; RHI buffers, descriptors, pipelines and backend draw
// command handles remain in the migration conversion layer.
struct RenderItem {
    RenderItemKind kind = RenderItemKind::StaticMesh;
    RenderQueue queue = RenderQueue::Opaque;
    VisibilityClassification visibility = VisibilityClassification::Visible;

    duct::core::SceneEntityId sourceSceneEntity{};
    duct::ecs::EntityHandle sourceRuntimeEntity{};

    duct::core::AssetId meshAssetId{};
    duct::core::AssetId materialAssetId{};
    duct::resource::Handle<duct::resource::MeshResource> resolvedMesh{};
    duct::resource::Handle<duct::resource::MaterialResource> resolvedMaterial{};
    std::optional<scene::LightmapSurface> lightmap;

    duct::math::float4x4 worldFromLocal = duct::math::float4x4::Identity();
    duct::math::float4x4 previousWorldFromLocal = duct::math::float4x4::Identity();
    duct::math::float3 localBoundsCenter{};

    std::uint64_t sortKey = 0;
    std::uint32_t submeshIndex = 0;
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::uint32_t materialSlot = 0;
    std::uint32_t materialModelId = 0;
    RenderItemInstanceRange instanceRange{};
    RenderItemMotionData motion{};
};

} // namespace duct::scene_renderer
