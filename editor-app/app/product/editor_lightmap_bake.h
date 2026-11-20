#pragma once

#include "editor_resource_lease.h"
#include "engine/core/error/result.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"

namespace duct::scene {
class World;
struct LightmapSet;
} // namespace duct::scene

namespace duct::editor {

struct BakedLightmaps {
    ResourceLease resources;
    std::shared_ptr<const scene::LightmapSet> lightmaps;
};

[[nodiscard]] auto HasStaticLightmapReceivers(const scene::World& world) -> bool;
[[nodiscard]] auto BakeLightmaps(const scene::World& frozen,
                                 std::span<const resource::IrradianceVolumeData> transport,
                                 const resource::AssetRegistry& assets,
                                 resource::Registry& resources, std::uint64_t scope)
    -> Result<BakedLightmaps>;

} // namespace duct::editor
