#include "editor_lightmap_bake.h"

#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"

namespace duct::editor {

auto HasStaticLightmapReceivers(const scene::World& world) -> bool {
    bool hasReceivers = false;
    world.GetWorld().ForEachEntityWith<const scene::MeshRenderer>([&](auto, const auto& renderer) {
        hasReceivers |= renderer.visible && renderer.mobility == scene::MeshMobility::Static &&
                        !renderer.meshRef.IsNull();
    });
    return hasReceivers;
}

auto RegisterLightmapAtlas(resource::Registry& resources, std::uint64_t scope, std::uint32_t width,
                           std::uint32_t height, std::span<const PackedLightmapReceiver> receivers,
                           std::vector<std::byte> pixels, ResourceLease receiverMeshes,
                           std::string inputRevision, std::uint32_t samplePairs)
    -> Result<std::shared_ptr<const scene::LightmapSet>> {
    struct PublishedLightmaps {
        ResourceLease resources;
        scene::LightmapSet set;
    };
    auto owner = std::make_shared<PublishedLightmaps>();
    owner->resources = std::move(receiverMeshes);
    auto& set = owner->set;
    set.inputRevision = std::move(inputRevision);
    set.samplePairs = samplePairs;
    for (const auto& receiver : receivers)
        set.surfaces.emplace(receiver.entity, receiver.surface);
    DUCT_TRY_ASSIGN(set.atlas,
                    resources.RegisterLoaded(
                        "/@lighting-bake/lightmaps/" + std::to_string(scope),
                        resource::TextureResource{width, height * 2,
                                                  resource::TextureFormat::R16G16B16A16_SFloat,
                                                  std::move(pixels)}));
    owner->resources.Hold({}, set.atlas);
    // The Author and Play snapshots share both the immutable set and its exact resource lease.
    return Result<std::shared_ptr<const scene::LightmapSet>>::Ok({std::move(owner), &set});
}

} // namespace duct::editor
