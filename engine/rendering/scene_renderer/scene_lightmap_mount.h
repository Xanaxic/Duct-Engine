#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/artifact_id.h"

#include <memory>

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

[[nodiscard]] auto MountSceneLightmap(const resource::LightmapResource& lightmap,
                                      core::ArtifactId lightmapArtifactId,
                                      const resource::AssetRegistry& assets,
                                      resource::Registry& resources, scene::World& world)
    -> Result<MountedSceneLightmap>;

} // namespace duct::scene_renderer
