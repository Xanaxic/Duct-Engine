#include "scene_lightmap_mount.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace duct::scene_renderer {
namespace {

struct MountedResources {
    explicit MountedResources(resource::Registry& registry) : resources(registry) {}
    ~MountedResources() {
        const auto unload = [&](auto handle) {
            const auto result = resources.Unload(handle);
            if (result.IsErr())
                DUCT_LOG_ERROR_OBJECT(log::Category{"SceneLightmap"}, result.GetError());
        };
        for (const auto mesh : meshes)
            unload(mesh);
        if (!set.atlas.IsNull())
            unload(set.atlas);
    }

    resource::Registry& resources;
    scene::LightmapSet set;
    std::vector<resource::Handle<resource::MeshResource>> meshes;
};

} // namespace

auto MountSceneLightmap(const resource::LightmapResource& lightmap,
                        core::ArtifactId lightmapArtifactId, const resource::AssetRegistry& assets,
                        resource::Registry& resources, scene::World& world)
    -> Result<MountedSceneLightmap> {
    using R = Result<MountedSceneLightmap>;
    if (lightmapArtifactId.IsNull())
        return R::Err(ErrorCode::InvalidData, "Lightmap atlas requires an ArtifactId",
                      ErrorSubsystem::Rendering);
    const auto& desc = lightmap.GetDesc();
    DUCT_TRY(resource::ValidateLightmap(desc));
    auto owner = std::make_shared<MountedResources>(resources);
    auto& set = owner->set;
    const auto key = "/@lightmap-atlas/" + core::FormatGuid(lightmapArtifactId);
    auto existing = resources.FindLoaded<resource::TextureResource>(key);
    if (existing.IsOk()) {
        DUCT_TRY_ASSIGN(set.atlas, resources.Load<resource::TextureResource>(key));
    } else if (existing.GetError().Code() == ErrorCode::ResourceNotFound) {
        DUCT_TRY_ASSIGN(set.atlas,
                        resources.RegisterLoaded(
                            key, resource::TextureResource{
                                     desc.width, desc.height * 2,
                                     resource::TextureFormat::R16G16B16A16_SFloat, desc.pixels}));
    } else {
        return R::Err(std::move(existing).TakeError());
    }

    std::vector<std::pair<core::AssetId, core::ArtifactId>> retained;
    owner->meshes.reserve(desc.surfaces.size());
    for (const auto& surface : desc.surfaces) {
        const auto entity = world.FindBySceneId(surface.entity);
        const auto* mesh =
            entity ? world.GetWorld().TryGetComponent<scene::MeshRenderer>(*entity) : nullptr;
        if (!mesh || mesh->mobility != scene::MeshMobility::Static ||
            mesh->meshRef.assetId != surface.mesh)
            continue;
        const auto artifact = assets.GetRegisteredArtifact(surface.mesh);
        if (artifact.IsErr() || artifact.Unwrap() != surface.artifact)
            continue;

        const auto identity = std::pair{surface.mesh, surface.artifact};
        if (std::ranges::find(retained, identity) == retained.end()) {
            DUCT_TRY_ASSIGN(const auto handle,
                            resource::LoadMeshArtifact(surface.mesh, assets, resources));
            owner->meshes.push_back(handle);
            retained.push_back(identity);
        }
        set.surfaces.emplace(surface.entity, scene::LightmapSurface{surface.mesh, surface.artifact,
                                                                    surface.uvScaleBias});
    }
    if (set.surfaces.empty()) {
        DUCT_TRY(world.SetLightmaps(nullptr));
        return R::Ok({});
    }
    MountedSceneLightmap mounted(std::move(owner), &set);
    DUCT_TRY(world.SetLightmaps(mounted));
    return R::Ok(std::move(mounted));
}

} // namespace duct::scene_renderer
