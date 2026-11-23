#pragma once

#include "editor_lightmap_scene.h"
#include "editor_resource_lease.h"
#include "engine/core/error/result.h"

#include <memory>
#include <span>
#include <string>

namespace duct::scene {
class World;
struct LightmapSet;
} // namespace duct::scene

namespace duct::editor {

[[nodiscard]] auto HasStaticLightmapReceivers(const scene::World& world) -> bool;
[[nodiscard]] auto RegisterLightmapAtlas(resource::Registry& resources, std::uint64_t scope,
                                         std::uint32_t width, std::uint32_t height,
                                         std::span<const PackedLightmapReceiver> receivers,
                                         std::vector<std::byte> pixels,
                                         ResourceLease receiverMeshes, std::string inputRevision)
    -> Result<std::shared_ptr<const scene::LightmapSet>>;

} // namespace duct::editor
