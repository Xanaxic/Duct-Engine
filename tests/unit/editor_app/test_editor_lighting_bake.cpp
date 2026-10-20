#include "editor-app/app/product/editor_lighting_bake_inputs.h"

#include "engine/core/math/packing.h"
#include "engine/ecs/world.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/scene_world.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>

namespace duct::editor {
namespace {

auto CubePixels(float value) -> std::vector<std::byte> {
    const std::array<std::uint16_t, 4> pixel{math::FloatToHalfBits(value), 0, 0,
                                             math::FloatToHalfBits(1)};
    std::vector<std::byte> bytes(6 * sizeof(pixel));
    for (std::size_t face = 0; face < 6; ++face)
        std::memcpy(bytes.data() + face * sizeof(pixel), pixel.data(), sizeof(pixel));
    return bytes;
}

TEST(FrozenLightingScene, LeasesReuseResidentVersionsAndExcludeEveryLocalReflection) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World scene(world);
    ASSERT_TRUE(scene.InitializeSnapshotCodecs().IsOk());
    const core::AssetId meshId{0x7814, 1}, materialId{0x7814, 2}, textureId{0x7814, 3},
        environmentId{0x7814, 4};
    const auto registerAsset = [&]<typename T>(core::AssetId id, const char* path, T value) {
        EXPECT_TRUE(assets.RegisterAsset(id, path, resource::Traits<T>::GetTypeHash()).IsOk());
        return resources.RegisterLoaded<T>(path, std::move(value));
    };
    auto texture = registerAsset(
        textureId, "/author/albedo",
        resource::TextureResource{1,
                                  1,
                                  resource::TextureFormat::R8G8B8A8_UNorm,
                                  {std::byte{255}, std::byte{0}, std::byte{0}, std::byte{255}}});
    ASSERT_TRUE(texture.IsOk());
    resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = textureId;
    auto material =
        registerAsset(materialId, "/author/material",
                      resource::MaterialResource{
                          {0.25F, 0.5F, 0.75F, 1}, 0.6F, 0.3F, 1, {0.1F, 0.2F, 0.3F}, slots});
    ASSERT_TRUE(material.IsOk());
    std::vector<resource::StaticMeshVertex> vertices(3);
    vertices[0].position = {-1, 0, 0};
    vertices[1].position = {1, 0, 0};
    vertices[2].position = {0, 1, 0};
    auto mesh = registerAsset(meshId, "/author/mesh", resource::MeshResource{vertices, {0, 1, 2}});
    ASSERT_TRUE(mesh.IsOk());
    auto environmentCpu = resource::CreateEnvironmentResource({.envCubemapSize = 1,
                                                               .envCubemapMipLevels = 1,
                                                               .irradianceSize = 1,
                                                               .prefilterSize = 1,
                                                               .prefilterMipLevels = 1,
                                                               .envCubemapPixels = CubePixels(2),
                                                               .irradiancePixels = CubePixels(3),
                                                               .prefilterPixels = CubePixels(4)});
    ASSERT_TRUE(environmentCpu.IsOk());
    auto environment =
        registerAsset(environmentId, "/author/environment", std::move(environmentCpu).Unwrap());
    ASSERT_TRUE(environment.IsOk());
    auto model = scene.CreateEntity();
    ASSERT_TRUE(model.IsOk());
    const auto modelId = *scene.GetSceneId(model.Unwrap());
    auto renderer = world.AddComponent<scene::MeshRenderer>(model.Unwrap());
    ASSERT_TRUE(renderer.IsOk());
    renderer.Unwrap().get().meshRef.assetId = meshId;
    renderer.Unwrap().get().materials.push_back({.assetId = materialId});
    auto sky = scene.CreateEntity();
    ASSERT_TRUE(sky.IsOk());
    auto skyComponent = world.AddComponent<scene::EnvironmentComponent>(sky.Unwrap());
    ASSERT_TRUE(skyComponent.IsOk());
    skyComponent.Unwrap().get().environment.assetId = environmentId;
    const auto skyId = *scene.GetSceneId(sky.Unwrap());
    auto light = scene.CreateEntity();
    ASSERT_TRUE(light.IsOk());
    auto lighting = world.AddComponent<scene::DirectionalLight>(light.Unwrap());
    ASSERT_TRUE(lighting.IsOk());
    lighting.Unwrap().get().intensity = 2;
    const auto lightId = *scene.GetSceneId(light.Unwrap());
    auto probe = scene.CreateEntity();
    ASSERT_TRUE(probe.IsOk());
    const auto probeId = *scene.GetSceneId(probe.Unwrap());
    auto probeComponent = world.AddComponent<scene::ReflectionProbe>(probe.Unwrap());
    ASSERT_TRUE(probeComponent.IsOk());
    // An explicit local input that cannot load must still be excluded from reflection capture.
    probeComponent.Unwrap().get().reflection.assetId = {0x7814, 99};

    const auto before = resources.GetLoadedCount();
    auto frozen = FrozenLightingScene::Freeze(scene, assets, resources);
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    auto snapshot = std::move(frozen).Unwrap();
    EXPECT_EQ(resources.GetLoadedCount(), before);
    EXPECT_EQ(snapshot->Probes().size(), 1U);
    EXPECT_EQ(snapshot->Probes()[0].probeId, probeId);
    EXPECT_EQ(snapshot->SourceAssets().size(), 4U);
    EXPECT_FALSE(snapshot->Scene().GetWorld().HasEntitiesWith<const scene::ReflectionProbe>());
    EXPECT_TRUE(world.HasEntitiesWith<const scene::ReflectionProbe>());
    const auto frozenModel = snapshot->Scene().FindBySceneId(modelId);
    ASSERT_TRUE(frozenModel.has_value());
    const auto* frozenRenderer =
        snapshot->Scene().GetWorld().TryGetComponent<scene::MeshRenderer>(*frozenModel);
    ASSERT_NE(frozenRenderer, nullptr);
    const auto frozenMesh = frozenRenderer->meshRef.GetCachedHandle();
    const auto frozenMaterial = frozenRenderer->materials[0].GetCachedHandle();
    EXPECT_EQ(frozenMesh, mesh.Unwrap());
    EXPECT_EQ(frozenMaterial, material.Unwrap());
    auto frozenMaterialCpu = resources.Get(frozenMaterial);
    ASSERT_TRUE(frozenMaterialCpu.IsOk());
    EXPECT_FLOAT_EQ(frozenMaterialCpu.Unwrap().get().GetMetallicFactor(), 0.6F);
    const auto frozenTexture = frozenMaterialCpu.Unwrap().get().GetBaseColorMap().GetCachedHandle();
    EXPECT_EQ(frozenTexture, texture.Unwrap());
    ASSERT_TRUE(resources.Unload(texture.Unwrap()).IsOk());
    auto replacement = resources.RegisterLoaded(
        "/author/albedo-republished",
        resource::TextureResource{1,
                                  1,
                                  resource::TextureFormat::R8G8B8A8_UNorm,
                                  {std::byte{0}, std::byte{0}, std::byte{255}, std::byte{255}}});
    ASSERT_TRUE(replacement.IsOk());
    EXPECT_NE(replacement.Unwrap(), frozenTexture);
    ASSERT_TRUE(assets.Unregister(textureId).IsOk());
    ASSERT_TRUE(assets
                    .RegisterAsset(textureId, "/author/albedo",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    auto frozenTextureCpu = resources.Get(frozenTexture);
    ASSERT_TRUE(frozenTextureCpu.IsOk());
    EXPECT_EQ(frozenTextureCpu.Unwrap().get().GetData()[0], std::byte{255});
    lighting.Unwrap().get().intensity = 9;
    ASSERT_TRUE(scene.SetTransform(model.Unwrap(), {.position = {8, 0, 0}}).IsOk());
    const auto frozenLight = snapshot->Scene().FindBySceneId(lightId);
    ASSERT_TRUE(frozenLight.has_value());
    EXPECT_FLOAT_EQ(snapshot->Scene()
                        .GetWorld()
                        .TryGetComponent<scene::DirectionalLight>(*frozenLight)
                        ->intensity,
                    2);
    EXPECT_FLOAT_EQ(
        snapshot->Scene().GetWorld().TryGetComponent<scene::Transform>(*frozenModel)->position.x,
        0);
    const auto frozenSky = snapshot->Scene().FindBySceneId(skyId);
    ASSERT_TRUE(frozenSky.has_value());
    const auto environmentHandle = snapshot->Scene()
                                       .GetWorld()
                                       .TryGetComponent<scene::EnvironmentComponent>(*frozenSky)
                                       ->environment.GetCachedHandle();
    EXPECT_EQ(environmentHandle, environment.Unwrap());
    auto frozenEnvironment = resources.Get(environmentHandle);
    ASSERT_TRUE(frozenEnvironment.IsOk());
    EXPECT_EQ(frozenEnvironment.Unwrap().get().GetPrefilterData().size(), 48U);
    snapshot.reset();
    EXPECT_EQ(resources.GetLoadedCount(), before);
}

TEST(FrozenLightingScene, CloneFailureReturnsNoSnapshotAndHoldsNoResources) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World scene(world);
    auto frozen = FrozenLightingScene::Freeze(scene, assets, resources);
    ASSERT_TRUE(frozen.IsErr());
    EXPECT_EQ(frozen.GetError().Code(), ErrorCode::NotInitialized);
    EXPECT_EQ(resources.GetLoadedCount(), 0U);
    EXPECT_EQ(resources.GetHeldRefCountTotal(), 0U);
}

TEST(FrozenLightingScene, ResourceFailureReleasesEveryProvisionalLease) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    const auto meshId = core::GenerateAssetIdV4();
    ASSERT_TRUE(assets
                    .RegisterAsset(meshId, "/author/mesh",
                                   resource::Traits<resource::MeshResource>::GetTypeHash())
                    .IsOk());
    std::vector<resource::StaticMeshVertex> vertices(3);
    auto mesh =
        resources.RegisterLoaded("/author/mesh", resource::MeshResource{vertices, {0, 1, 2}});
    ASSERT_TRUE(mesh.IsOk());
    ecs::World world;
    scene::World author(world);
    ASSERT_TRUE(author.InitializeSnapshotCodecs().IsOk());
    auto entity = author.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    auto renderer = world.AddComponent<scene::MeshRenderer>(entity.Unwrap());
    ASSERT_TRUE(renderer.IsOk());
    renderer.Unwrap().get().meshRef.assetId = meshId;
    renderer.Unwrap().get().materials.push_back({.assetId = core::GenerateAssetIdV4()});
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(entity.Unwrap()).IsOk());
    const auto count = resources.GetLoadedCount(), refs = resources.GetHeldRefCountTotal();
    auto failed = FrozenLightingScene::Freeze(author, assets, resources);
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(resources.GetLoadedCount(), count);
    EXPECT_EQ(resources.GetHeldRefCountTotal(), refs);
    EXPECT_TRUE(resources.IsValid(mesh.Unwrap()));
}

TEST(FrozenLightingScene, ViewportEnvironmentFallbackIsFrozenAsCaptureRadiance) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    const auto id = core::GenerateAssetIdV4();
    ASSERT_TRUE(assets
                    .RegisterAsset(id, "/author/sky",
                                   resource::Traits<resource::EnvironmentResource>::GetTypeHash())
                    .IsOk());
    auto value = resource::CreateEnvironmentResource({.envCubemapSize = 1,
                                                      .envCubemapMipLevels = 1,
                                                      .irradianceSize = 1,
                                                      .prefilterSize = 1,
                                                      .prefilterMipLevels = 1,
                                                      .envCubemapPixels = CubePixels(2),
                                                      .irradiancePixels = CubePixels(3),
                                                      .prefilterPixels = CubePixels(4)});
    ASSERT_TRUE(value.IsOk());
    auto original = resources.RegisterLoaded("/author/sky", std::move(value).Unwrap());
    ASSERT_TRUE(original.IsOk());
    ecs::World world;
    scene::World author(world);
    ASSERT_TRUE(author.InitializeSnapshotCodecs().IsOk());
    auto probe = author.CreateEntity();
    ASSERT_TRUE(probe.IsOk());
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(probe.Unwrap()).IsOk());
    auto frozen = FrozenLightingScene::Freeze(author, assets, resources,
                                              scene_renderer::RenderSceneEnvironmentFallback{
                                                  .environmentAssetId = id, .drawSkybox = false});
    ASSERT_TRUE(frozen.IsOk());
    EXPECT_EQ(frozen.Unwrap()->SourceAssets().size(), 1U);
    bool found = false;
    frozen.Unwrap()->Scene().GetWorld().ForEachEntityWith<const scene::EnvironmentComponent>(
        [&](auto, const auto& sky) {
            found = true;
            EXPECT_TRUE(sky.isActive);
            EXPECT_EQ(sky.environment.assetId, id);
            EXPECT_EQ(sky.environment.GetCachedHandle(), original.Unwrap());
        });
    EXPECT_TRUE(found);
    EXPECT_EQ(author.EntityCount(), 1U);
}

} // namespace
} // namespace duct::editor

namespace duct::editor {
TEST(FrozenLightingScene, InvalidProbesAreReportedByIdentityAndDoNotSuppressValidCapture) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    ecs::World world;
    scene::World author(world);
    ASSERT_TRUE(author.InitializeSnapshotCodecs().IsOk());
    auto good = author.CreateEntity();
    auto bad = author.CreateEntity();
    ASSERT_TRUE(good.IsOk());
    ASSERT_TRUE(bad.IsOk());
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(good.Unwrap()).IsOk());
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(bad.Unwrap()).IsOk());
    ASSERT_TRUE(author.SetTransform(bad.Unwrap(), {.scale = {0, 1, 1}}).IsOk());
    auto frozen = FrozenLightingScene::Freeze(author, assets, resources);
    ASSERT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    ASSERT_EQ(frozen.Unwrap()->Probes().size(), 1U);
    EXPECT_EQ(frozen.Unwrap()->Probes()[0].probeId, *author.GetSceneId(good.Unwrap()));
    ASSERT_EQ(frozen.Unwrap()->InvalidProbes().size(), 1U);
    EXPECT_EQ(frozen.Unwrap()->InvalidProbes()[0].entity, *author.GetSceneId(bad.Unwrap()));
    EXPECT_EQ(frozen.Unwrap()->InvalidProbes()[0].reason,
              scene::ReflectionProbeInvalidReason::BoxSize);
    EXPECT_FALSE(
        frozen.Unwrap()->Scene().GetWorld().HasEntitiesWith<const scene::ReflectionProbe>());
}
} // namespace duct::editor
