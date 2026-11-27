#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/scene/scene_lightmaps.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace duct::resource {
class AssetRegistry;
class LightmapResource;
class MaterialResource;
class Registry;
} // namespace duct::resource
namespace duct::scene {
struct LightmapSet;
class World;
} // namespace duct::scene

namespace duct::scene_renderer {

// The snapshot owns its atlas and receiver mesh references. Release all copies (including
// World and its Play clones) on the registry owner thread before destroying the registry.
using MountedSceneLightmap = std::shared_ptr<const scene::LightmapSet>;

[[nodiscard]] auto ComputeSceneLightmapInputRevision(
    scene::World& world, const resource::AssetRegistry& assets, resource::Registry& resources,
    std::optional<RenderSceneEnvironmentFallback> environmentFallback = std::nullopt)
    -> std::string;

// Read actual material inputs regardless of cache residency. The visitor borrows the resource
// only for the call. Never use this owner-thread IO path during render extraction.
[[nodiscard]] auto VisitLightingMaterial(
    core::AssetId id, const resource::AssetRegistry& assets, resource::Registry& resources,
    const std::function<void(const resource::MaterialResource&)>& visit) -> Result<void>;

enum class LightmapMountPolicy { Exact, AllowStaleLighting };

// The mounted atlas has already been validated. Recheck only the current receiver set.
[[nodiscard]] auto SceneLightmapReceiversMatch(const scene::LightmapSet& set,
                                               const resource::AssetRegistry& assets,
                                               resource::Registry& resources,
                                               const scene::World& world) -> Result<bool>;

// A failed mount detaches the previous snapshot. Both policies require exact receiver geometry.
[[nodiscard]] auto MountSceneLightmap(
    const resource::LightmapResource& lightmap, core::ArtifactId lightmapArtifactId,
    const resource::AssetRegistry& assets, resource::Registry& resources, scene::World& world,
    std::optional<RenderSceneEnvironmentFallback> environmentFallback = std::nullopt,
    LightmapMountPolicy policy = LightmapMountPolicy::Exact) -> Result<MountedSceneLightmap>;

// Use the revision already computed for this world on the registry owner thread.
[[nodiscard]] auto MountSceneLightmapAtRevision(
    const resource::LightmapResource& lightmap, core::ArtifactId lightmapArtifactId,
    const resource::AssetRegistry& assets, resource::Registry& resources, scene::World& world,
    std::string_view currentRevision, LightmapMountPolicy policy = LightmapMountPolicy::Exact,
    std::optional<scene::LightmapBakeSettings> settings = {}, std::uint32_t fixedPairs = 0)
    -> Result<MountedSceneLightmap>;

} // namespace duct::scene_renderer
