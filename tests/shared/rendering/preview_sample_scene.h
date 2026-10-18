#pragma once

#include "engine/camera/camera_component.h"
#include "engine/core/error/result.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"

#include <string>
#include <string_view>

namespace duct::tests::rendering {

inline auto LoadPreviewSampleResources(resource::AssetRegistry& assets,
                                       resource::Registry& resources) -> Result<void> {
    auto loadMesh = [&](core::AssetId assetId, std::string_view label) -> Result<void> {
        auto typeResult = assets.GetRegisteredTypeHash(assetId);
        if (typeResult.IsErr()) {
            return duct::PropagateError(std::move(typeResult).TakeError(),
                                        std::string(label) + " asset is not registered");
        }
        auto pathResult = assets.GetPath(assetId);
        if (pathResult.IsErr()) {
            return duct::PropagateError(std::move(pathResult).TakeError(),
                                        std::string(label) + " asset path lookup failed");
        }
        if (label == "mesh") {
            auto loaded = resources.Load<resource::MeshResource>(pathResult.Unwrap());
            if (loaded.IsErr()) {
                return Result<void>::Err(std::move(loaded).TakeError());
            }
        } else if (label == "texture") {
            auto loaded = resources.Load<resource::TextureResource>(pathResult.Unwrap());
            if (loaded.IsErr()) {
                return Result<void>::Err(std::move(loaded).TakeError());
            }
        } else {
            auto loaded = resources.Load<resource::MaterialResource>(pathResult.Unwrap());
            if (loaded.IsErr()) {
                return Result<void>::Err(std::move(loaded).TakeError());
            }
        }
        return Result<void>::Ok();
    };

    auto mesh = loadMesh(scene_renderer::kPreviewMeshAssetId, "mesh");
    if (mesh.IsErr()) {
        return mesh;
    }
    auto texture = loadMesh(scene_renderer::kPreviewTextureAssetId, "texture");
    if (texture.IsErr()) {
        return texture;
    }
    return loadMesh(scene_renderer::kPreviewMaterialAssetId, "material");
}

inline auto BootstrapPreviewSampleScene(ecs::World& world, scene::World& sceneWorld,
                                        resource::AssetRegistry& assets,
                                        resource::Registry& resources) -> Result<void> {
    auto loaded = LoadPreviewSampleResources(assets, resources);
    if (loaded.IsErr()) {
        return loaded;
    }

    auto meshEntityResult = sceneWorld.CreateEntity();
    if (meshEntityResult.IsErr()) {
        return duct::PropagateError(std::move(meshEntityResult).TakeError(),
                                    "preview sample mesh entity");
    }
    auto meshEntity = meshEntityResult.Unwrap();
    world.GetComponent<scene::Transform>(meshEntity).Unwrap().get().position =
        math::float3{0.0F, 0.0F, 0.0F};
    auto& meshRenderer = world.AddComponent<scene::MeshRenderer>(meshEntity).Unwrap().get();
    meshRenderer.meshRef.assetId = scene_renderer::kPreviewMeshAssetId;
    meshRenderer.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    meshRenderer.materials.back().assetId = scene_renderer::kPreviewMaterialAssetId;
    meshRenderer.visible = true;

    auto cameraEntityResult = sceneWorld.CreateEntity();
    if (cameraEntityResult.IsErr()) {
        return duct::PropagateError(std::move(cameraEntityResult).TakeError(),
                                    "preview sample camera entity");
    }
    auto cameraEntity = cameraEntityResult.Unwrap();
    {
        auto& transform = world.GetComponent<scene::Transform>(cameraEntity).Unwrap().get();
        transform.position = math::float3{0.0F, 0.0F, 5.0F};
        transform.rotation = math::Quat::Identity();
    }
    auto& camera = world.AddComponent<camera::CameraComponent>(cameraEntity).Unwrap().get();
    camera.projection = camera::ProjectionType::Perspective;
    camera.fovY = math::kPi / 4.0F;
    camera.nearPlane = 0.1F;
    camera.farPlane = 1000.0F;
    camera.priority = 0;
    camera.active = true;

    auto lightEntityResult = sceneWorld.CreateEntity();
    if (lightEntityResult.IsErr()) {
        return duct::PropagateError(std::move(lightEntityResult).TakeError(),
                                    "preview sample light entity");
    }
    auto& light =
        world.AddComponent<scene::DirectionalLight>(lightEntityResult.Unwrap()).Unwrap().get();
    scene::Transform lightPose;
    lightPose.rotation = math::TryFromToRotation({0, 0, -1}, {-0.35F, -0.8F, 0.45F}).Unwrap();
    DUCT_TRY(sceneWorld.SetTransform(lightEntityResult.Unwrap(), lightPose));
    light.color = math::float3{1.0F, 0.96F, 0.9F};
    light.intensity = 3.0F;
    light.ambientStrength = 0.04F;
    return Result<void>::Ok();
}

} // namespace duct::tests::rendering
