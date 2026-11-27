#pragma once

#include "editor_lightmap_scene.h"
#include "editor_resource_lease.h"
#include "engine/core/error/result.h"
#include "engine/resource/resource_types/lightmap_resource.h"

#include <memory>
#include <span>
#include <string>

namespace duct::scene {
class World;
struct LightmapSet;
} // namespace duct::scene

namespace duct::editor {

[[nodiscard]] auto LightmapFixedPairs(scene::LightmapBakeSettings settings,
                                      std::uint32_t overridePairs) -> std::uint32_t;
[[nodiscard]] auto LightmapTracePairLimit(std::uint32_t fixedPairs) -> std::uint32_t;
[[nodiscard]] auto HasStaticLightmapReceivers(const scene::World& world) -> bool;
[[nodiscard]] auto
RegisterLightmapAtlas(resource::Registry& resources, std::uint64_t scope,
                      resource::LightmapResourceDesc atlas, ResourceLease receiverMeshes,
                      scene::LightmapBakeSettings settings, std::uint32_t samplePairs)
    -> Result<std::shared_ptr<const scene::LightmapSet>>;

} // namespace duct::editor
