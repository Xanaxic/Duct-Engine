#include "scene_lightmap_mount.h"

#include "loaded_resource_resolver.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/physical_sky.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_types/lightmap_codec.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <bit>
#include <map>
#include <span>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duct::scene_renderer {
namespace {

struct InputBytes {
    std::vector<std::byte> bytes;
    void Number(std::uint64_t value) {
        for (unsigned i = 0; i < 8; ++i)
            bytes.push_back(static_cast<std::byte>(value >> (i * 8)));
    }
    void Float(float value) { Number(std::bit_cast<std::uint32_t>(value == 0.0F ? 0.0F : value)); }
    void Vector(math::float3 value) {
        Float(value.x);
        Float(value.y);
        Float(value.z);
    }
    void Text(std::string_view value) {
        Number(value.size());
        const auto data = std::as_bytes(std::span{value.data(), value.size()});
        bytes.insert(bytes.end(), data.begin(), data.end());
    }
    void Asset(core::AssetId id, const resource::AssetRegistry& assets) {
        Number(id.hi);
        Number(id.lo);
        const auto path = assets.GetPath(id);
        Text(path.IsOk() ? path.Unwrap() : std::string_view{});
    }
    void Artifact(core::AssetId id, const resource::AssetRegistry& assets) {
        Asset(id, assets);
        const auto artifact = assets.GetRegisteredArtifact(id);
        if (artifact.IsOk()) {
            Number(artifact.Unwrap().hi);
            Number(artifact.Unwrap().lo);
        } else {
            Number(0);
            Number(0);
        }
    }
    void Transform(const scene::LocalToWorld& transform) {
        for (const auto& row : transform.matrix.m)
            for (float value : row)
                Float(value);
        Float(transform.rotation.x);
        Float(transform.rotation.y);
        Float(transform.rotation.z);
        Float(transform.rotation.w);
    }
    auto Revision() const -> std::string { return core::FormatSha256Hex(core::Sha256(bytes)); }
};

void AppendSurfaceMaterial(InputBytes& lightmap, const resource::MaterialResource& m,
                           const resource::AssetRegistry& assets) {
    const auto base = m.GetBaseColorFactor();
    lightmap.Vector({base.x, base.y, base.z});
    lightmap.Vector(m.GetEmissiveFactor());
    lightmap.Float(m.GetMetallicFactor());
    lightmap.Number(static_cast<std::uint32_t>(m.GetAlphaMode()));
    lightmap.Number(m.IsDoubleSided());
    const auto textures = m.TextureRefs();
    for (const auto& texture : textures)
        lightmap.Artifact(texture.binding->texture.assetId, assets);
    if (m.GetAlphaMode() == resource::MaterialAlphaMode::Mask) {
        lightmap.Text("ray mask coverage");
        const auto& sampling =
            textures[static_cast<std::size_t>(resource::MaterialTextureSlot::BaseColor)]
                .binding->sampling;
        const auto& t = sampling.transform;
        lightmap.Float(base.w);
        lightmap.Float(m.GetAlphaCutoff());
        lightmap.Number(sampling.texCoord);
        lightmap.Float(t.offset.x);
        lightmap.Float(t.offset.y);
        lightmap.Float(t.rotation);
        lightmap.Float(t.scale.x);
        lightmap.Float(t.scale.y);
        lightmap.Number(static_cast<std::uint32_t>(sampling.sampler.wrapU));
        lightmap.Number(static_cast<std::uint32_t>(sampling.sampler.wrapV));
        lightmap.Number(static_cast<std::uint32_t>(sampling.sampler.minFilter));
    }
}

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

auto InvalidMount(std::string message) -> Error {
    return Error{ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Rendering};
}

auto MatchReceivers(const scene::LightmapSet& set, const resource::AssetRegistry& assets,
                    resource::Registry& resources, const scene::World& world,
                    std::vector<resource::Handle<resource::MeshResource>>& heldMeshes)
    -> Result<bool> {
    // Inspect the same manifest geometry as the baker, not an older ordinary path-cache mesh.
    struct ReceiverMesh {
        core::ArtifactId artifact;
        resource::Handle<resource::MeshResource> handle;
    };
    std::unordered_map<core::AssetId, ReceiverMesh, core::AssetIdHash> meshes;
    std::size_t covered = 0;
    bool matches = true;
    auto validation = Result<void>::Ok();
    world.GetWorld().ForEachEntityWith<const scene::MeshRenderer>([&](auto entity,
                                                                      const auto& renderer) {
        if (validation.IsErr() || !matches || !renderer.visible ||
            renderer.mobility != scene::MeshMobility::Static || renderer.meshRef.IsNull())
            return;
        validation = [&]() -> Result<void> {
            const auto meshId = renderer.meshRef.assetId;
            auto entry = meshes.find(meshId);
            if (entry == meshes.end()) {
                DUCT_TRY_ASSIGN(const auto meshArtifact, assets.GetRegisteredArtifact(meshId));
                DUCT_TRY_ASSIGN(const auto handle,
                                resource::LoadMeshArtifact(meshId, assets, resources));
                heldMeshes.push_back(handle);
                entry = meshes.emplace(meshId, ReceiverMesh{meshArtifact, handle}).first;
            }
            DUCT_TRY_ASSIGN(const auto mesh, resources.Get(entry->second.handle));
            for (const auto& part : mesh.get().GetSubMeshes()) {
                if (part.indexCount == 0)
                    continue;
                if (part.materialSlot < renderer.materials.size()) {
                    const auto& ref = renderer.materials[part.materialSlot];
                    if (!ref.IsNull()) {
                        bool opaque = false;
                        DUCT_TRY(VisitLightingMaterial(
                            ref.assetId, assets, resources, [&](const auto& material) {
                                opaque =
                                    material.GetAlphaMode() == resource::MaterialAlphaMode::Opaque;
                            }));
                        if (!opaque)
                            continue;
                    }
                }
                const auto id = world.GetSceneId(entity);
                const auto surface = id ? set.surfaces.find(*id) : set.surfaces.end();
                if (surface == set.surfaces.end() || surface->second.mesh != meshId ||
                    surface->second.artifact != entry->second.artifact)
                    matches = false;
                ++covered;
                break;
            }
            return Result<void>::Ok();
        }();
    });
    DUCT_TRY(std::move(validation));
    return Result<bool>::Ok(matches && covered == set.surfaces.size());
}

auto LoadMount(const resource::LightmapResource& lightmap, core::ArtifactId artifact,
               const resource::AssetRegistry& assets, resource::Registry& resources,
               scene::World& world, std::string_view revision, LightmapMountPolicy policy,
               std::optional<scene::LightmapBakeSettings> settings, std::uint32_t fixedPairs)
    -> Result<MountedSceneLightmap> {
    using R = Result<MountedSceneLightmap>;
    if (artifact.IsNull())
        return R::Err(InvalidMount("Lightmap atlas requires an ArtifactId"));
    const auto& desc = lightmap.GetDesc();
    DUCT_TRY(resource::ValidateLightmapLayout(desc));
    if (policy == LightmapMountPolicy::Exact && desc.inputRevision != revision)
        return R::Err(InvalidMount("Surface lightmap is out of date (inputRevision mismatch)"));

    auto owner = std::make_shared<MountedResources>(resources);
    auto& set = owner->set;
    set.artifactId = artifact;
    set.inputRevision = desc.inputRevision;
    set.bakeSettings = settings;
    set.samplePairs = fixedPairs;
    for (std::uint32_t slot = 0; slot < desc.surfaces.size(); ++slot) {
        const auto& surface = desc.surfaces[slot];
        set.surfaces.emplace(surface.entity,
                             scene::LightmapSurface{.mesh = surface.mesh,
                                                    .artifact = surface.artifact,
                                                    .uvScaleBias = surface.uvScaleBias,
                                                    .pageIndex = surface.pageIndex,
                                                    .tilesX = surface.tilesX,
                                                    .tilesY = surface.tilesY,
                                                    .surfaceSlot = slot});
    }

    DUCT_TRY_ASSIGN(const bool compatible,
                    MatchReceivers(set, assets, resources, world, owner->meshes));
    if (!compatible)
        return R::Err(InvalidMount("Lightmap surfaces do not match the current receivers"));

    const auto key = "/@lightmap-atlas/" + core::FormatGuid(artifact);
    auto existing = resources.FindLoaded<resource::LightmapResource>(key);
    if (existing.IsOk()) {
        DUCT_TRY_ASSIGN(set.atlas, resources.Load<resource::LightmapResource>(key));
    } else if (existing.GetError().Code() == ErrorCode::ResourceNotFound) {
        DUCT_TRY_ASSIGN(set.atlas, resources.RegisterLoaded(key, resource::LightmapResource{desc}));
    } else {
        return R::Err(std::move(existing).TakeError());
    }
    return R::Ok(MountedSceneLightmap(std::move(owner), &set));
}
} // namespace

auto VisitLightingMaterial(core::AssetId id, const resource::AssetRegistry& assets,
                           resource::Registry& resources,
                           const std::function<void(const resource::MaterialResource&)>& visit)
    -> Result<void> {
    auto loaded =
        FindLoadedResourceRef(resource::Ref<resource::MaterialResource>{id}, assets, resources);
    const auto read = [&](resource::Handle<resource::MaterialResource> handle) -> Result<void> {
        DUCT_TRY_ASSIGN(const auto material, resources.Get(handle));
        visit(material.get());
        return Result<void>::Ok();
    };
    if (loaded.IsOk())
        return read(loaded.Unwrap());
    if (!IsOptionalResourceMissing(loaded.GetError().Code()))
        return Result<void>::Err(std::move(loaded).TakeError());
    DUCT_TRY_ASSIGN(
        const auto lease,
        resource::LoadResourceNow<resource::MaterialResource>(
            resources, assets, resource::LoadRequest::For<resource::MaterialResource>(id)));
    auto result = read(lease);
    auto released = resources.Unload(lease);
    if (released.IsErr()) {
        if (result.IsErr())
            return Result<void>::Err(
                std::move(result).TakeError().WithRelated(std::move(released).TakeError()));
        return released;
    }
    return result;
}

auto SceneLightmapReceiversMatch(const scene::LightmapSet& set,
                                 const resource::AssetRegistry& assets,
                                 resource::Registry& resources, const scene::World& world)
    -> Result<bool> {
    MountedResources temporary(resources);
    return MatchReceivers(set, assets, resources, world, temporary.meshes);
}

auto ComputeSceneLightmapInputRevision(
    scene::World& scene, const resource::AssetRegistry& assets, resource::Registry& resources,
    std::optional<RenderSceneEnvironmentFallback> environmentFallback) -> std::string {
    auto& world = scene.GetWorld();
    scene::ComputeWorldTransforms(world).OnUpdate();
    // Keep the DLM0 input identity stable across editor and runtime entity order.
    std::map<std::pair<std::uint64_t, std::uint64_t>, InputBytes> records;
    bool activeEnvironment = false;
    bool hasPhysicalSky = false;
    world.ForEachEntityWith<const scene::EnvironmentComponent>([&](auto, const auto& sky) {
        hasPhysicalSky |= sky.isActive && sky.skyMode == scene::SkyMode::Physical;
    });
    scene_renderer::RenderLightingData physicalLighting;
    if (hasPhysicalSky) {
        scene_renderer::RenderLightingSystem(world).OnUpdate();
        physicalLighting = world.GetSingleton<scene_renderer::RenderLightingData>().Unwrap().get();
    }
    world.ForEachEntityWith<const scene::SceneId, const scene::LocalToWorld>(
        [&](auto entity, const auto& identity, const auto& transform) {
            InputBytes lightmap;
            if (const auto* mesh = world.TryGetComponent<scene::MeshRenderer>(entity);
                mesh && mesh->visible && mesh->mobility == scene::MeshMobility::Static &&
                !mesh->meshRef.IsNull()) {
                lightmap.Text("static mesh");
                lightmap.Transform(transform);
                lightmap.Artifact(mesh->meshRef.assetId, assets);
                lightmap.Number(mesh->materials.size());
                for (const auto& ref : mesh->materials) {
                    lightmap.Artifact(ref.assetId, assets);
                    // Material fields and referenced texture generations retain their existing
                    // identity. A genuinely missing/unreadable asset contributes its identity only;
                    // the baker itself reports the load failure when freezing required inputs.
                    if (!ref.IsNull())
                        (void)VisitLightingMaterial(
                            ref.assetId, assets, resources,
                            [&](const auto& m) { AppendSurfaceMaterial(lightmap, m, assets); });
                }
            }
            if (const auto* light = world.TryGetComponent<scene::DirectionalLight>(entity)) {
                lightmap.Text("directional");
                lightmap.Vector(math::Normalize(transform.rotation.RotateVector({0, 0, -1})));
                lightmap.Vector(light->color);
                lightmap.Float(light->intensity);
            }
            const auto local = [&]<typename Light>(const Light* lamp, std::string_view kind) {
                if (!lamp)
                    return;
                lightmap.Text(kind);
                // Local emitters use their position and orientation, not the entity's scale.
                // An omnidirectional emitter has no orientation.
                lightmap.Vector(transform.matrix.GetTranslation());
                if constexpr (!std::is_same_v<Light, scene::PointLight>) {
                    const auto q = transform.rotation;
                    const bool negate =
                        std::tuple{q.w, q.x, q.y, q.z} < std::tuple{0.F, 0.F, 0.F, 0.F};
                    for (const auto component : {q.x, q.y, q.z, q.w})
                        lightmap.Float(negate ? -component : component);
                }
                lightmap.Number(lamp->enabled);
                lightmap.Number(lamp->baked);
                lightmap.Vector(lamp->color);
                lightmap.Float(lamp->range);
                if constexpr (std::is_same_v<Light, scene::RectangleLight>) {
                    lightmap.Float(lamp->luminance);
                    lightmap.Float(lamp->width);
                    lightmap.Float(lamp->height);
                } else {
                    lightmap.Float(lamp->intensity);
                    if constexpr (std::is_same_v<Light, scene::SpotLight>) {
                        lightmap.Float(lamp->innerHalfAngle);
                        lightmap.Float(lamp->outerHalfAngle);
                    }
                }
            };
            local(world.TryGetComponent<scene::PointLight>(entity), "point");
            local(world.TryGetComponent<scene::SpotLight>(entity), "spot");
            local(world.TryGetComponent<scene::RectangleLight>(entity), "rectangle");
            if (const auto* sky = world.TryGetComponent<scene::EnvironmentComponent>(entity);
                sky && sky->isActive) {
                activeEnvironment = true;
                if (sky->skyMode == scene::SkyMode::Physical) {
                    const auto settings = sky->PhysicalSky();
                    scene_renderer::AppendPhysicalSkyBakeInputs(lightmap, settings,
                                                                physicalLighting);
                } else {
                    lightmap.Text("environment");
                    lightmap.Artifact(sky->environment.assetId, assets);
                }
            }
            if (!lightmap.bytes.empty())
                records.emplace(std::pair{identity.value.hi, identity.value.lo},
                                std::move(lightmap));
        });
    InputBytes lightmaps;
    lightmaps.Text("surface lightmaps");
    for (const auto& [id, record] : records) {
        lightmaps.Number(id.first);
        lightmaps.Number(id.second);
        lightmaps.Number(record.bytes.size());
        lightmaps.bytes.insert(lightmaps.bytes.end(), record.bytes.begin(), record.bytes.end());
    }
    if (!activeEnvironment && environmentFallback)
        lightmaps.Artifact(environmentFallback->environmentAssetId, assets);
    return lightmaps.Revision();
}

auto MountSceneLightmap(const resource::LightmapResource& lightmap,
                        core::ArtifactId lightmapArtifactId, const resource::AssetRegistry& assets,
                        resource::Registry& resources, scene::World& world,
                        std::optional<RenderSceneEnvironmentFallback> environmentFallback,
                        LightmapMountPolicy policy) -> Result<MountedSceneLightmap> {
    return MountSceneLightmapAtRevision(
        lightmap, lightmapArtifactId, assets, resources, world,
        ComputeSceneLightmapInputRevision(world, assets, resources, environmentFallback), policy);
}

auto MountSceneLightmapAtRevision(const resource::LightmapResource& lightmap,
                                  core::ArtifactId lightmapArtifactId,
                                  const resource::AssetRegistry& assets,
                                  resource::Registry& resources, scene::World& world,
                                  std::string_view currentRevision, LightmapMountPolicy policy,
                                  std::optional<scene::LightmapBakeSettings> settings,
                                  std::uint32_t fixedPairs) -> Result<MountedSceneLightmap> {
    // Retain the old owner until the replacement holds its resources.
    auto mounted = LoadMount(lightmap, lightmapArtifactId, assets, resources, world,
                             currentRevision, policy, settings, fixedPairs);
    if (mounted.IsErr()) {
        DUCT_TRY(world.SetLightmaps(nullptr));
        return Result<MountedSceneLightmap>::Err(std::move(mounted).TakeError());
    }
    DUCT_TRY(world.SetLightmaps(mounted.Unwrap()));
    return mounted;
}

} // namespace duct::scene_renderer
