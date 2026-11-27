#include "editor-app/app/product/editor_lighting_bake_inputs.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/log/log.h"
#include "engine/core/math/epsilon.h"
#include "engine/ecs/world.h"
#include "engine/rendering/render_core/render_indirect_lighting.h"
#include "engine/rendering/scene_renderer/physical_sky.h"
#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/rendering/scene_renderer/scene_lightmap_mount.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <map>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace duct::editor {
namespace {

struct FrozenResources {
    const resource::AssetRegistry& assets;
    resource::Registry& resources;
    ResourceLease& lease;
    std::vector<core::AssetId>& dependencies;
    template <typename T>
    using Handles = std::unordered_map<core::AssetId, resource::Handle<T>, core::AssetIdHash>;
    Handles<resource::MeshResource> meshes{};
    Handles<resource::MaterialResource> materials{};
    Handles<resource::TextureResource> textures{};
    Handles<resource::EnvironmentResource> environments{};

    template <typename T>
    auto Hold(const resource::Ref<T>& ref, Handles<T>& handles) -> Result<void> {
        if (ref.IsNull())
            return Result<void>::Ok();
        if (auto found = handles.find(ref.assetId); found != handles.end()) {
            ref.CacheHandle(found->second);
            return Result<void>::Ok();
        }
        DUCT_TRY_ASSIGN(auto handle,
                        resource::LoadResourceNow<T>(resources, assets,
                                                     resource::LoadRequest::For<T>(ref.assetId)));
        lease.Hold(ref.assetId, handle);
        handles.emplace(ref.assetId, handle);
        dependencies.push_back(ref.assetId);
        ref.CacheHandle(handle);
        return Result<void>::Ok();
    }
    auto Material(const resource::Ref<resource::MaterialResource>& ref) -> Result<void> {
        const bool held = materials.contains(ref.assetId);
        DUCT_TRY(Hold(ref, materials));
        if (ref.IsNull() || held)
            return Result<void>::Ok();
        DUCT_TRY_ASSIGN(auto material, resources.Get(ref.GetCachedHandle()));
        for (const auto& texture : material.get().TextureRefs())
            DUCT_TRY(Hold(texture.binding->texture, textures));
        return Result<void>::Ok();
    }
};
} // namespace

namespace {
struct InputBytes {
    std::vector<std::byte> bytes;
    void Number(std::uint64_t value) {
        for (unsigned i = 0; i < 8; ++i)
            bytes.push_back(static_cast<std::byte>(value >> (i * 8)));
    }
    void Float(float value) { Number(std::bit_cast<std::uint32_t>(value)); }
    void CanonicalFloat(float value) { Float(value == 0.0F ? 0.0F : value); }
    void CanonicalVector(math::float3 value) {
        CanonicalFloat(value.x);
        CanonicalFloat(value.y);
        CanonicalFloat(value.z);
    }
    void Rotation(math::Quat q) {
        const bool negate = std::tuple{q.w, q.x, q.y, q.z} < std::tuple{0.F, 0.F, 0.F, 0.F};
        for (const auto component : {q.x, q.y, q.z, q.w})
            CanonicalFloat(negate ? -component : component);
    }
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
        Number(artifact.IsOk() ? artifact.Unwrap().hi : 0);
        Number(artifact.IsOk() ? artifact.Unwrap().lo : 0);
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
} // namespace

auto ReflectionLightmapInput::From(const scene::LightmapSet* mounted, std::string_view revision)
    -> ReflectionLightmapInput {
    if (!mounted || revision.empty() || mounted->inputRevision != revision)
        return {};
    return {mounted->artifactId, mounted->inputRevision,
            mounted->artifactId.IsNull() ? mounted->samplePairs : 0U,
            mounted->artifactId.IsNull() ? mounted->bakeSettings : std::nullopt};
}

void LightingBakeInputs::SelectReflectionInputs(std::string_view irradianceIdentity,
                                                ReflectionLightmapInput lightmap) {
    reflectionLightmap = std::move(lightmap);
    InputBytes revision;
    revision.Text(reflectionScene);
    revision.Text(irradianceIdentity);
    if (reflectionLightmap.revision.empty()) {
        revision.Text("no lightmap");
    } else if (!reflectionLightmap.artifact.IsNull()) {
        revision.Text("lightmap artifact");
        revision.Number(reflectionLightmap.artifact.hi);
        revision.Number(reflectionLightmap.artifact.lo);
        revision.Text(reflectionLightmap.revision);
    } else {
        revision.Text("surface lightmaps");
        revision.Text(reflectionLightmap.revision);
        revision.Number(reflectionLightmap.samplePairs);
        if (const auto settings = reflectionLightmap.lightmapSettings) {
            revision.Text("DLM0.v2/sobol-paired-pilot.v1/dual-signal-atrous.v1");
            revision.Float(settings->texelsPerMeter);
            revision.Number(settings->preferredPageEdge);
            revision.Number(static_cast<std::uint32_t>(settings->quality));
        }
    }
    reflections = revision.Revision();
}

auto CaptureLightingBakeInputs(
    scene::World& author, const resource::AssetRegistry& assets, resource::Registry& resources,
    std::string_view irradianceIdentity,
    std::optional<scene_renderer::RenderSceneEnvironmentFallback> environmentFallback,
    std::optional<ReflectionLightmapInput> selectedLightmap) -> LightingBakeInputs {
    auto& world = author.GetWorld();
    scene::ComputeWorldTransforms(world).OnUpdate();
    // Entity order in an ECS is not persistent identity. Sort physical records by SceneEntityId.
    std::map<std::pair<std::uint64_t, std::uint64_t>, InputBytes> giRecords, reflectionRecords;
    std::map<std::tuple<std::uint64_t, std::uint64_t, unsigned>, InputBytes> localLights,
        giLocalLights;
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
            InputBytes gi, reflection;
            if (const auto* mesh = world.TryGetComponent<scene::MeshRenderer>(entity);
                mesh && mesh->visible) {
                gi.Text("mesh");
                gi.Transform(transform);
                gi.Asset(mesh->meshRef.assetId, assets);
                gi.Number(mesh->materials.size());
                reflection.Text("mesh");
                reflection.Number(static_cast<unsigned>(mesh->mobility));
                reflection.Artifact(mesh->meshRef.assetId, assets);
                reflection.Number(mesh->materials.size());
                for (const auto& ref : mesh->materials) {
                    gi.Asset(ref.assetId, assets);
                    reflection.Artifact(ref.assetId, assets);
                    if (!ref.IsNull())
                        (void)scene_renderer::VisitLightingMaterial(
                            ref.assetId, assets, resources, [&](const auto& material) {
                                for (const auto& texture : material.TextureRefs()) {
                                    gi.Asset(texture.binding->texture.assetId, assets);
                                    reflection.Artifact(texture.binding->texture.assetId, assets);
                                }
                            });
                }
            }
            if (const auto* light = world.TryGetComponent<scene::DirectionalLight>(entity)) {
                gi.Text("directional");
                const auto direction = math::Normalize(transform.rotation.RotateVector({0, 0, -1}));
                // Canonical revision precision ignores light-axis rotation roundoff without
                // changing the direction used for rendering.
                constexpr double kDirectionInputStep = 1e-5;
                for (float component : {direction.x, direction.y, direction.z}) {
                    const auto canonical = static_cast<float>(
                        std::round(static_cast<double>(component) / kDirectionInputStep) *
                        kDirectionInputStep);
                    gi.Float(canonical == 0.0F ? 0.0F : canonical);
                }
                gi.Vector(light->color);
                gi.Float(light->intensity);
                reflection.Text("directional controls");
                reflection.Float(light->ambientStrength);
                reflection.Float(light->shadowDepthBias);
                reflection.Float(light->shadowNormalOffset);
                reflection.Float(light->shadowDistance);
                reflection.Float(light->angularDiameter);
                reflection.Number(light->castsShadow);
            }
            if (const auto* sky = world.TryGetComponent<scene::EnvironmentComponent>(entity);
                sky && sky->isActive) {
                activeEnvironment = true;
                if (sky->skyMode == scene::SkyMode::Physical) {
                    const auto settings = sky->PhysicalSky();
                    scene_renderer::AppendPhysicalSkyBakeInputs(gi, settings, physicalLighting);
                } else {
                    gi.Text("environment");
                    gi.Asset(sky->environment.assetId, assets);
                    reflection.Text("environment");
                    reflection.Artifact(sky->environment.assetId, assets);
                }
            }
            if (const auto* volume = world.TryGetComponent<scene::IrradianceVolume>(entity)) {
                gi.Text("irradiance");
                gi.Transform(transform);
                gi.Float(volume->spacing);
                gi.Vector(volume->spacingScale);
            }
            if (const auto* probe = world.TryGetComponent<scene::ReflectionProbe>(entity)) {
                reflection.Text("reflection");
                reflection.Transform(transform);
                reflection.Vector(probe->captureOffset);
                reflection.Number(probe->priority);
                reflection.Float(probe->blendDistance);
            }
            const auto key = std::pair{identity.value.hi, identity.value.lo};
            if (!gi.bytes.empty())
                giRecords.emplace(key, std::move(gi));
            if (!reflection.bytes.empty())
                reflectionRecords.emplace(key, std::move(reflection));
            const auto local = [&]<class Light>(const Light* light, unsigned kind) {
                constexpr bool spot = std::is_same_v<Light, scene::SpotLight>;
                constexpr bool rect = std::is_same_v<Light, scene::RectangleLight>;
                if (!light || !light->enabled || light->color == math::float3{} ||
                    scene::ValidateLocalLightFields(*light) != scene::LocalLightFieldIssue::None)
                    return;
                float energy;
                if constexpr (rect)
                    energy = light->luminance;
                else
                    energy = light->intensity;
                const auto position = transform.matrix.GetTranslation();
                if (energy == 0.0F || !math::IsFinite(position))
                    return;
                InputBytes record;
                record.CanonicalVector(position);
                if constexpr (spot || rect) {
                    const auto q = transform.rotation;
                    const auto lengthSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
                    if (!math::IsFinite(lengthSq) || lengthSq <= math::kEpsilon * math::kEpsilon)
                        return;
                    record.Rotation(q.Normalized());
                }
                record.CanonicalVector(light->color);
                record.CanonicalFloat(energy);
                record.CanonicalFloat(light->range);
                if constexpr (spot) {
                    record.CanonicalFloat(light->innerHalfAngle);
                    record.CanonicalFloat(light->outerHalfAngle);
                } else if constexpr (rect) {
                    record.CanonicalFloat(light->width);
                    record.CanonicalFloat(light->height);
                }
                const auto identity = std::tuple{key.first, key.second, kind};
                giLocalLights.emplace(identity, record);
                record.Number(light->baked);
                const bool shadows =
                    light->castsShadow && scene::ValidateLocalLightShadowFields(
                                              light->shadowDepthBias, light->shadowNormalOffset);
                record.Number(shadows);
                if (shadows) {
                    record.CanonicalFloat(light->shadowDepthBias);
                    record.CanonicalFloat(light->shadowNormalOffset);
                    if constexpr (!rect) {
                        if (light->color != math::float3{} && light->sourceRadius > 0.0F &&
                            scene::IsLocalLightSourceRadiusValid(light->sourceRadius))
                            record.CanonicalFloat(light->sourceRadius);
                    }
                }
                localLights.emplace(identity, std::move(record));
            };
            using scene_renderer::LocalLightKind;
            local(world.TryGetComponent<scene::PointLight>(entity),
                  static_cast<unsigned>(LocalLightKind::Point));
            local(world.TryGetComponent<scene::SpotLight>(entity),
                  static_cast<unsigned>(LocalLightKind::Spot));
            local(world.TryGetComponent<scene::RectangleLight>(entity),
                  static_cast<unsigned>(LocalLightKind::Rectangle));
        });
    InputBytes gi;
    // Algorithm identity invalidates existing bakes without changing the DIRV storage format.
    gi.Text("irradiance-ray-transport");
    gi.Number(2);
    const auto append = [](InputBytes& output, const auto& records) {
        for (const auto& [id, record] : records) {
            output.Number(id.first);
            output.Number(id.second);
            output.Number(record.bytes.size());
            output.bytes.insert(output.bytes.end(), record.bytes.begin(), record.bytes.end());
        }
    };
    append(gi, giRecords);
    gi.Number(giLocalLights.size());
    for (const auto& [id, record] : giLocalLights) {
        const auto [hi, lo, kind] = id;
        gi.Number(hi);
        gi.Number(lo);
        gi.Number(kind);
        gi.Number(record.bytes.size());
        gi.bytes.insert(gi.bytes.end(), record.bytes.begin(), record.bytes.end());
    }
    if (!activeEnvironment && environmentFallback) {
        gi.Text("fallback");
        gi.Asset(environmentFallback->environmentAssetId, assets);
        gi.Number(environmentFallback->drawSkybox);
    }
    LightingBakeInputs result{.irradiance = gi.Revision()};
    InputBytes reflections;
    // Reflection captures share Forward direct lighting and its shadow atlas.
    reflections.Text(
        "forward reflection: atlas 4096/10, tiles 128/256/512/1024, PCF 16, PCSS 16/24");
    reflections.Number(3);
    reflections.Text(result.irradiance);
    append(reflections, reflectionRecords);
    if (!activeEnvironment && environmentFallback)
        reflections.Artifact(environmentFallback->environmentAssetId, assets);
    reflections.Number(localLights.size());
    for (const auto& [id, record] : localLights) {
        const auto [hi, lo, kind] = id;
        reflections.Number(hi);
        reflections.Number(lo);
        reflections.Number(kind);
        reflections.Number(record.bytes.size());
        reflections.bytes.insert(reflections.bytes.end(), record.bytes.begin(), record.bytes.end());
    }
    result.reflectionScene = reflections.Revision();
    result.lightmaps = scene_renderer::ComputeSceneLightmapInputRevision(author, assets, resources,
                                                                         environmentFallback);
    result.SelectReflectionInputs(
        irradianceIdentity,
        selectedLightmap ? std::move(*selectedLightmap)
                         : ReflectionLightmapInput::From(author.GetLightmaps(), result.lightmaps));
    return result;
}

FrozenLightingScene::FrozenLightingScene(resource::Registry& resources)
    : world_(std::make_unique<ecs::World>()), scene_(std::make_unique<scene::World>(*world_)),
      transforms_(std::make_unique<scene::ComputeWorldTransforms>(*world_)), resources_(resources) {
}
FrozenLightingScene::~FrozenLightingScene() = default;

auto FrozenLightingScene::Freeze(
    const scene::World& author, const resource::AssetRegistry& assets,
    resource::Registry& resources,
    std::optional<scene_renderer::RenderSceneEnvironmentFallback> environmentFallback,
    std::string_view lightmapRevision, std::optional<RayBakeScene>* sharedRays,
    std::uint8_t participation) -> Result<std::unique_ptr<FrozenLightingScene>> {
    const auto started = std::chrono::steady_clock::now();
    auto result = std::make_unique<FrozenLightingScene>(resources);
    DUCT_TRY(author.CloneTo(*result->scene_));
    result->transforms_->OnUpdate();
    // Collect from the author snapshot, not after reflection's resource substitutions.
    std::optional<RayBakeScene> rays;
    if (sharedRays) {
        const auto fallback =
            environmentFallback ? environmentFallback->environmentAssetId : core::AssetId{};
        DUCT_TRY_ASSIGN(
            rays, CollectRayBakeScene(*result->scene_, assets, resources, participation, fallback));
        rays->freezeMs =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started)
                .count();
    }
    const auto* mounted = result->scene_->GetLightmaps();
    if (!mounted || lightmapRevision.empty() || mounted->inputRevision != lightmapRevision)
        DUCT_TRY(result->SetMountedLightmap(nullptr));
    auto status = Result<void>::Ok();
    std::vector<ecs::EntityHandle> probes;
    result->world_->ForEachEntityWith<const scene::ReflectionProbe>(
        [&](ecs::EntityHandle entity, const scene::ReflectionProbe& probe) {
            if (status.IsErr())
                return;
            const auto* id = result->world_->TryGetComponent<scene::SceneId>(entity);
            if (id == nullptr || id->value.IsNull()) {
                status = Result<void>::Err(ErrorCode::InvalidData,
                                           "Reflection capture requires a stable SceneEntityId",
                                           ErrorSubsystem::Editor);
                return;
            }
            probes.push_back(entity);
            const auto* transform = result->world_->TryGetComponent<scene::LocalToWorld>(entity);
            DUCT_ASSERT(transform, "Scene clone provides world transforms");
            const auto volume = scene::ComputeReflectionProbeVolume(probe, *transform);
            if (volume.invalid != scene::ReflectionProbeInvalidReason::None) {
                result->invalidProbes_.push_back({id->value, volume.invalid});
                return;
            }
            result->probes_.push_back({.probeId = id->value,
                                       .capturePosition = volume.capturePosition,
                                       .boxMin = volume.bounds.min,
                                       .boxMax = volume.bounds.max,
                                       .priority = probe.priority,
                                       .blendDistance = probe.blendDistance});
        });
    DUCT_TRY(std::move(status));
    // Remove outside the ECS query. No local result, including another probe's published cube,
    // may feed reflection capture. The author world and its published refs stay untouched.
    for (auto entity : probes)
        DUCT_TRY(result->world_->RemoveComponent<scene::ReflectionProbe>(entity));

    std::vector<ecs::EntityHandle> volumes;
    result->world_->ForEachEntityWith<const scene::IrradianceVolume>(
        [&](auto entity, const auto& volume) {
            if (status.IsErr())
                return;
            const auto* transform = result->world_->TryGetComponent<scene::LocalToWorld>(entity);
            DUCT_ASSERT(transform, "Scene clone provides world transforms");
            auto grid = scene::ComputeIrradianceGrid(volume, *transform);
            if (grid.IsErr()) {
                status = Result<void>::Err(std::move(grid).TakeError());
                return;
            }
            status = resource::ValidateIrradianceGrid(grid.Unwrap());
            if (status.IsOk()) {
                result->irradiance_.push_back({*result->scene_->GetSceneId(entity), grid.Unwrap()});
                volumes.push_back(entity);
            }
        });
    DUCT_TRY(std::move(status));
    if (result->irradiance_.size() > render::kIrradianceVolumeSlots)
        return Result<std::unique_ptr<FrozenLightingScene>>::Err(
            ErrorCode::InvalidData, "Too many irradiance volumes", ErrorSubsystem::Editor);
    std::ranges::sort(result->irradiance_, [](const auto& a, const auto& b) {
        return render_assets::IrradianceRegionPrecedes(a.grid, a.entity, b.grid, b.entity);
    });
    // The ray scene never samples authored GI. Reflection receives the explicitly selected
    // complete irradiance snapshot in its view request instead of resolving it from this world.
    for (auto entity : volumes)
        DUCT_TRY(result->world_->RemoveComponent<scene::IrradianceVolume>(entity));

    if (result->probes_.empty() && result->irradiance_.empty()) {
        if (sharedRays)
            *sharedRays = std::move(rays);
        return Result<std::unique_ptr<FrozenLightingScene>>::Ok(std::move(result));
    }
    FrozenResources held{.assets = assets,
                         .resources = resources,
                         .lease = result->resources_,
                         .dependencies = result->sourceAssets_};
    result->world_->ForEachEntityWith<scene::MeshRenderer>(
        [&](ecs::EntityHandle, scene::MeshRenderer& renderer) {
            if (status.IsErr() || !renderer.visible)
                return;
            status = held.Hold(renderer.meshRef, held.meshes);
            for (auto& material : renderer.materials) {
                if (status.IsErr())
                    return;
                status = held.Material(material);
            }
        });
    DUCT_TRY(std::move(status));
    // Pin mesh data on the owner thread. Welding and indexing run on the bake worker.
    if ((participation & render_runtime::kRayBakeProbe) != 0) {
        result->world_->ForEachEntityWith<const scene::MeshRenderer, const scene::LocalToWorld>(
            [&](auto, const auto& renderer, const auto& transform) {
                if (status.IsErr() || !renderer.visible || renderer.meshRef.IsNull())
                    return;
                status = [&]() -> Result<void> {
                    DUCT_TRY_ASSIGN(auto mesh, resources.Get(renderer.meshRef.GetCachedHandle()));
                    ShellInput input{.transform = transform.matrix, .mesh = &mesh.get()};
                    for (const auto& submesh : mesh.get().GetSubMeshes()) {
                        if (submesh.materialSlot < renderer.materials.size() &&
                            !renderer.materials[submesh.materialSlot].IsNull()) {
                            DUCT_TRY_ASSIGN(
                                auto material,
                                resources.Get(
                                    renderer.materials[submesh.materialSlot].GetCachedHandle()));
                            if (material.get().GetAlphaMode() !=
                                resource::MaterialAlphaMode::Opaque)
                                continue;
                        }
                        input.indices.push_back(mesh.get().GetIndices().subspan(
                            submesh.indexOffset, submesh.indexCount));
                    }
                    if (!input.indices.empty())
                        result->shellInputs_.push_back(std::move(input));
                    return Result<void>::Ok();
                }();
            });
        DUCT_TRY(std::move(status));
    }
    std::uint32_t activeEnvironments = 0;
    result->world_->ForEachEntityWith<scene::EnvironmentComponent>(
        [&](ecs::EntityHandle, scene::EnvironmentComponent& environment) {
            if (status.IsErr() || !environment.isActive)
                return;
            ++activeEnvironments;
            if (environment.skyMode == scene::SkyMode::Physical) {
                const auto issue = scene::ValidatePhysicalSkyFields(environment.PhysicalSky());
                if (issue != scene::PhysicalSkyFieldIssue::None)
                    status = Result<void>::Err(ErrorCode::InvalidData,
                                               scene::PhysicalSkyIssueMessage(issue),
                                               ErrorSubsystem::Editor);
            } else {
                status = held.Hold(environment.environment, held.environments);
            }
        });
    DUCT_TRY(std::move(status));
    if (activeEnvironments == 0 && environmentFallback &&
        !environmentFallback->environmentAssetId.IsNull()) {
        DUCT_TRY_ASSIGN(auto entity, result->scene_->CreateEntity());
        DUCT_TRY_ASSIGN(auto added,
                        result->world_->AddComponent<scene::EnvironmentComponent>(entity));
        added.get().environment.assetId = environmentFallback->environmentAssetId;
        DUCT_TRY(held.Hold(added.get().environment, held.environments));
    }
    std::ranges::sort(result->sourceAssets_,
                      [](auto a, auto b) { return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo; });
    if (sharedRays)
        *sharedRays = std::move(rays);
    return Result<std::unique_ptr<FrozenLightingScene>>::Ok(std::move(result));
}

auto FrozenLightingScene::SetMountedLightmap(scene_renderer::MountedSceneLightmap lightmap)
    -> Result<void> {
    return scene_->SetLightmaps(std::move(lightmap));
}

auto FrozenLightingScene::LocateProbe(std::uint32_t index) const noexcept -> ProbeLocation {
    for (const auto& volume : irradiance_) {
        if (index < volume.grid.SkyProbeCount())
            return {volume, index};
        index -= volume.grid.SkyProbeCount();
    }
    DUCT_ASSERT(false, "Probe index must belong to the frozen volume set");
    return {irradiance_.front(), 0};
}
auto FrozenLightingScene::SkyProbeCount() const noexcept -> std::uint32_t {
    std::uint32_t count = 0;
    for (const auto& volume : irradiance_)
        count += volume.grid.SkyProbeCount();
    return count;
}

void FrozenLightingScene::BuildProjectedQueries(const std::atomic_bool& cancelled) {
    const auto started = std::chrono::steady_clock::now();
    for (const auto& input : shellInputs_) {
        std::vector<math::float3> positions;
        positions.reserve(input.mesh->GetVertices().size());
        for (const auto& vertex : input.mesh->GetVertices()) {
            if ((positions.size() & 4095u) == 0 && cancelled.load(std::memory_order_relaxed))
                return;
            const auto p = input.transform *
                           math::float4{vertex.position.x, vertex.position.y, vertex.position.z, 1};
            positions.push_back({p.x, p.y, p.z});
        }
        std::vector<std::uint32_t> indices;
        for (const auto part : input.indices)
            indices.insert(indices.end(), part.begin(), part.end());
        const auto& m = input.transform.m;
        const math::float3 x{m[0][0], m[0][1], m[0][2]}, y{m[1][0], m[1][1], m[1][2]},
            z{m[2][0], m[2][1], m[2][2]};
        if (math::Dot(math::Cross(x, y), z) < 0)
            for (std::size_t i = 0; i < indices.size(); i += 3)
                std::swap(indices[i + 1], indices[i + 2]);
        auto solid = render_assets::MakeIrradianceSolid(positions, indices, &cancelled);
        if (cancelled.load(std::memory_order_relaxed))
            return;
        if (!solid.triangles.empty()) {
            solid.BuildProjection();
            solids_.push_back(std::move(solid));
        }
    }
    shellInputs_.clear();
    DUCT_LOG_INFO(
        log::Category{"LightingBake"}, "Irradiance shell build: shells=%zu ms=%.3f", solids_.size(),
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started)
            .count());
}
auto FrozenLightingScene::IsInsideSolid(math::float3 position) const noexcept -> bool {
    return std::ranges::any_of(
        solids_, [&](const auto& solid) { return solid.ContainsProjected(position); });
}

auto FrozenLightingScene::RenderWorld() noexcept -> scene_renderer::RenderSceneWorldDesc {
    return {.world = world_.get(),
            .sceneWorld = scene_.get(),
            .computeWorldTransforms = transforms_.get()};
}
auto FrozenLightingScene::Scene() const noexcept -> const scene::World& {
    return *scene_;
}

} // namespace duct::editor
