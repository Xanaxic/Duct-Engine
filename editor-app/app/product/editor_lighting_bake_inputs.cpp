#include "editor_lighting_bake_inputs.h"

#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <algorithm>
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

FrozenLightingScene::FrozenLightingScene(resource::Registry& resources)
    : world_(std::make_unique<ecs::World>()), scene_(std::make_unique<scene::World>(*world_)),
      transforms_(std::make_unique<scene::ComputeWorldTransforms>(*world_)), resources_(resources) {
}
FrozenLightingScene::~FrozenLightingScene() = default;

auto FrozenLightingScene::Freeze(
    const scene::World& author, const resource::AssetRegistry& assets,
    resource::Registry& resources,
    std::optional<scene_renderer::RenderSceneEnvironmentFallback> environmentFallback)
    -> Result<std::unique_ptr<FrozenLightingScene>> {
    auto result = std::make_unique<FrozenLightingScene>(resources);
    DUCT_TRY(author.CloneTo(*result->scene_));
    result->transforms_->OnUpdate();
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
    result->world_->ForEachEntityWith<const scene::IrradianceVolume>([&](auto entity,
                                                                         const auto& volume) {
        if (status.IsErr())
            return;
        if (result->irradiance_) {
            status =
                Result<void>::Err(ErrorCode::InvalidData,
                                  "Only one irradiance volume may participate in lighting capture",
                                  ErrorSubsystem::Editor);
            return;
        }
        const auto* transform = result->world_->TryGetComponent<scene::LocalToWorld>(entity);
        DUCT_ASSERT(transform, "Scene clone provides world transforms");
        auto grid = scene::ComputeIrradianceGrid(volume, *transform);
        if (grid.IsErr()) {
            status = Result<void>::Err(std::move(grid).TakeError());
            return;
        }
        status = resource::ValidateIrradianceGrid(grid.Unwrap());
        if (status.IsOk()) {
            result->irradiance_ =
                IrradianceVolume{*result->scene_->GetSceneId(entity), grid.Unwrap()};
            volumes.push_back(entity);
        }
    });
    DUCT_TRY(std::move(status));
    // A new request never starts from previously authored GI. The capture request supplies only
    // its own previous complete round; final-tier round one receives an independent zero atlas.
    for (auto entity : volumes)
        DUCT_TRY(result->world_->RemoveComponent<scene::IrradianceVolume>(entity));

    if (result->probes_.empty() && !result->irradiance_)
        return Result<std::unique_ptr<FrozenLightingScene>>::Ok(std::move(result));
    FrozenResources held{.assets = assets,
                         .resources = resources,
                         .lease = result->resources_,
                         .dependencies = result->sourceAssets_};
    result->world_->ForEachEntityWith<scene::MeshRenderer>(
        [&](ecs::EntityHandle, scene::MeshRenderer& renderer) {
            if (status.IsErr())
                return;
            status = held.Hold(renderer.meshRef, held.meshes);
            for (auto& material : renderer.materials) {
                if (status.IsErr())
                    return;
                status = held.Material(material);
            }
        });
    DUCT_TRY(std::move(status));
    std::uint32_t activeEnvironments = 0;
    result->world_->ForEachEntityWith<scene::EnvironmentComponent>(
        [&](ecs::EntityHandle, scene::EnvironmentComponent& environment) {
            if (status.IsErr() || !environment.isActive)
                return;
            ++activeEnvironments;
            status = held.Hold(environment.environment, held.environments);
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
    return Result<std::unique_ptr<FrozenLightingScene>>::Ok(std::move(result));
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
