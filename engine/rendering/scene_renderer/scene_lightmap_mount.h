#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace duct::resource {
class AssetRegistry;
class LightmapResource;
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

// Requires resident scene material inputs. A failed mount detaches the previous snapshot.
[[nodiscard]] auto
MountSceneLightmap(const resource::LightmapResource& lightmap, core::ArtifactId lightmapArtifactId,
                   const resource::AssetRegistry& assets, resource::Registry& resources,
                   scene::World& world,
                   std::optional<RenderSceneEnvironmentFallback> environmentFallback = std::nullopt)
    -> Result<MountedSceneLightmap>;

// Use the current revision already computed from this world's resident inputs on the owner thread.
[[nodiscard]] auto MountSceneLightmapAtRevision(const resource::LightmapResource& lightmap,
                                                core::ArtifactId lightmapArtifactId,
                                                const resource::AssetRegistry& assets,
                                                resource::Registry& resources, scene::World& world,
                                                std::string_view currentRevision)
    -> Result<MountedSceneLightmap>;

} // namespace duct::scene_renderer
