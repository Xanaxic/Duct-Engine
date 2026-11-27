#include "editor-app/app/product/editor_lightmap_bake.h"

#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"
#include "shaders/src/common/lightmap_bake_constants.inc"

namespace duct::editor {

auto LightmapFixedPairs(scene::LightmapBakeSettings settings, std::uint32_t overridePairs)
    -> std::uint32_t {
    if (overridePairs != 0)
        return overridePairs;
    return settings.quality == scene::LightmapQuality::Preview ? DUCT_LM_PREVIEW_PAIRS : 0;
}

auto LightmapTracePairLimit(std::uint32_t fixedPairs) -> std::uint32_t {
    return fixedPairs != 0 ? fixedPairs : DUCT_LM_PILOT_PAIRS + DUCT_LM_FINAL_MAX_PAIRS;
}

auto HasStaticLightmapReceivers(const scene::World& world) -> bool {
    bool hasReceivers = false;
    world.GetWorld().ForEachEntityWith<const scene::MeshRenderer>([&](auto, const auto& renderer) {
        hasReceivers |= renderer.visible && renderer.mobility == scene::MeshMobility::Static &&
                        !renderer.meshRef.IsNull();
    });
    return hasReceivers;
}

auto RegisterLightmapAtlas(resource::Registry& resources, std::uint64_t scope,
                           resource::LightmapResourceDesc atlas, ResourceLease receiverMeshes,
                           scene::LightmapBakeSettings settings, std::uint32_t samplePairs)
    -> Result<std::shared_ptr<const scene::LightmapSet>> {
    struct PublishedLightmaps {
        ResourceLease resources;
        scene::LightmapSet set;
    };
    auto owner = std::make_shared<PublishedLightmaps>();
    owner->resources = std::move(receiverMeshes);
    auto& set = owner->set;
    set.inputRevision = atlas.inputRevision;
    set.samplePairs = samplePairs;
    set.bakeSettings = settings;
    for (std::uint32_t slot = 0; slot < atlas.surfaces.size(); ++slot) {
        const auto& receiver = atlas.surfaces[slot];
        set.surfaces.emplace(receiver.entity,
                             scene::LightmapSurface{.mesh = receiver.mesh,
                                                    .artifact = receiver.artifact,
                                                    .uvScaleBias = receiver.uvScaleBias,
                                                    .pageIndex = receiver.pageIndex,
                                                    .tilesX = receiver.tilesX,
                                                    .tilesY = receiver.tilesY,
                                                    .surfaceSlot = slot});
    }
    DUCT_TRY_ASSIGN(set.atlas,
                    resources.RegisterLoaded("/@lighting-bake/lightmaps/" + std::to_string(scope),
                                             resource::LightmapResource{std::move(atlas)}));
    owner->resources.Hold({}, set.atlas);
    // The Author and Play snapshots share both the immutable set and its exact resource lease.
    return Result<std::shared_ptr<const scene::LightmapSet>>::Ok({std::move(owner), &set});
}

} // namespace duct::editor
