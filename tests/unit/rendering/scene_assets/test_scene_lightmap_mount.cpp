#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/scene_renderer/scene_lightmap_mount.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

namespace {

using namespace duct;

class SceneLightmapMount : public ::testing::Test {
  protected:
    void SetUp() override {
        auto directory = tests::TempDir::Create("scene_lightmap_mount");
        ASSERT_TRUE(directory.IsOk());
        temp.emplace(std::move(directory).Unwrap());
        const auto& path = temp->Path();
        const resource::MeshResource mesh({{{0, 0, 0}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
                                           {{1, 0, 0}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
                                           {{0, 1, 0}, {0, 0, 1}, {0, 1}, {1, 0, 0, 1}}},
                                          {0, 1, 2},
                                          std::vector<resource::MeshResource::SubMesh>{{0, 3, 0}});
        auto meshBytes = resource::WriteMeshToBytes(mesh);
        ASSERT_TRUE(meshBytes.IsOk()) << meshBytes.GetError().Message();
        ASSERT_TRUE(io::WriteBinaryFileAtomic(path / "mesh.ductmesh", meshBytes.Unwrap()).IsOk());
        ASSERT_TRUE(vfs.Mount({.virtualRoot = "/test/", .physicalRoot = path}).IsOk());
        ASSERT_TRUE(
            assets.RegisterAsset(meshId, "/test/mesh.ductmesh", meshType, meshArtifact).IsOk());
        ASSERT_TRUE(world.InitializeSnapshotCodecs().IsOk());
        for (int i = 0; i < 2; ++i) {
            const auto entity = world.CreateEntity().Unwrap();
            auto added = ecsWorld.AddComponent<scene::MeshRenderer>(entity);
            ASSERT_TRUE(added.IsOk());
            auto& renderer = added.Unwrap().get();
            renderer.mobility = scene::MeshMobility::Static;
            renderer.meshRef.assetId = meshId;
            desc.surfaces.push_back(
                {*world.GetSceneId(entity), meshId, meshArtifact, {.5F, .5F, .5F, 0}});
        }
        desc.inputRevision = Revision();
    }

    auto Revision() -> std::string {
        return scene_renderer::ComputeSceneLightmapInputRevision(world, assets, resources);
    }
    auto Mount(const resource::LightmapResourceDesc& input)
        -> Result<scene_renderer::MountedSceneLightmap> {
        return scene_renderer::MountSceneLightmap(resource::LightmapResource(input), atlasArtifact,
                                                  assets, resources, world);
    }

    std::optional<tests::TempDir> temp;
    io::VFS vfs;
    resource::Registry resources{vfs};
    resource::AssetRegistry assets;
    const core::AssetId meshId{1, 2};
    const core::ArtifactId meshArtifact{5, 6}, atlasArtifact{7, 8};
    const std::uint64_t meshType = resource::Traits<resource::MeshResource>::GetTypeHash();
    ecs::World ecsWorld, playEcs;
    scene::World world{ecsWorld}, play{playEcs};
    resource::LightmapResourceDesc desc{.pageWidth = 2,
                                        .pageHeight = 1,
                                        .planes = resource::LightmapPlaneSource::FromMemory(
                                            std::vector<std::byte>(32, std::byte{0x3C}))};
};

TEST_F(SceneLightmapMount, SharesAtlasAndExactMeshGenerationThroughWorldClone) {
    const resource::LightmapResource lightmap(std::move(desc));
    auto mount =
        scene_renderer::MountSceneLightmap(lightmap, atlasArtifact, assets, resources, world);
    ASSERT_TRUE(mount.IsOk()) << mount.GetError().Message();
    auto held = std::move(mount).Unwrap();
    ASSERT_TRUE(held);
    EXPECT_EQ(held.get(), world.GetLightmaps());
    ASSERT_EQ(held->surfaces.size(), 2U);
    EXPECT_EQ(held->artifactId, atlasArtifact);
    EXPECT_EQ(held->inputRevision, Revision());
    EXPECT_EQ(resources.GetHeldRefCountTotal(), 2U);
    const auto atlas = held->atlas;
    auto texture = resources.Get(atlas);
    ASSERT_TRUE(texture.IsOk());
    const auto& atlasDesc = texture.Unwrap().get().GetDesc();
    EXPECT_EQ(atlasDesc.pageWidth, 2U);
    EXPECT_EQ(atlasDesc.pageHeight, 1U);
    EXPECT_EQ(atlasDesc.pageCount, 1U);
    EXPECT_EQ(atlasDesc.planes.ByteCount(), 32U);
    const resource::Ref<resource::MeshResource> meshRef{meshId};
    auto resolved = scene_renderer::FindLoadedSceneMesh(meshRef, assets, resources, true);
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_EQ(resolved.Unwrap().artifact, meshArtifact);
    const auto meshHandle = resolved.Unwrap().handle;
    auto cloned = world.CloneTo(play);
    ASSERT_TRUE(cloned.IsOk()) << cloned.GetError().Message();

    auto reused =
        scene_renderer::MountSceneLightmap(lightmap, atlasArtifact, assets, resources, world);
    ASSERT_TRUE(reused.IsOk()) << reused.GetError().Message();
    EXPECT_EQ(reused.Unwrap()->atlas, atlas);
    EXPECT_EQ(resources.GetHeldRefCountTotal(), 4U);
    held.reset();
    reused.Unwrap().reset();

    // Reimport changes the manifest generation while Play still owns the baked generation.
    ASSERT_TRUE(assets.Unregister(meshId).IsOk());
    ASSERT_TRUE(assets.RegisterAsset(meshId, "/test/mesh.ductmesh", meshType, {20, 1}).IsOk());
    auto stale =
        scene_renderer::MountSceneLightmap(lightmap, atlasArtifact, assets, resources, world);
    ASSERT_TRUE(stale.IsErr());
    EXPECT_EQ(stale.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(world.GetLightmaps(), nullptr);
    EXPECT_EQ(resources.GetHeldRefCountTotal(), 2U);
    ASSERT_NE(play.GetLightmaps(), nullptr);
    EXPECT_EQ(play.GetLightmaps()->atlas, atlas);
    EXPECT_TRUE(resources.Get(meshHandle).IsOk());
    ASSERT_TRUE(play.SetLightmaps(nullptr).IsOk());
    EXPECT_EQ(resources.GetHeldRefCountTotal(), 0U);
    EXPECT_TRUE(resources.Get(atlas).IsErr());
    EXPECT_TRUE(resources.Get(meshHandle).IsErr());
}

TEST_F(SceneLightmapMount, RejectsIncompleteOrWrongGenerationSurfacesWithoutPartialMount) {
    ASSERT_TRUE(Mount(desc).IsOk());
    auto bad = desc;
    bad.surfaces.back().artifact = {99, 1};
    auto rejected = Mount(bad);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(world.GetLightmaps(), nullptr);
    EXPECT_EQ(resources.GetHeldRefCountTotal(), 0U);

    bad.surfaces.pop_back();
    rejected = Mount(bad);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(world.GetLightmaps(), nullptr);
    EXPECT_EQ(resources.GetHeldRefCountTotal(), 0U);
}

TEST_F(SceneLightmapMount, RejectsEditedInputsAndRemountsWhenRestored) {
    const auto entity = *world.FindBySceneId(desc.surfaces.front().entity);
    auto& renderer = *ecsWorld.TryGetComponent<scene::MeshRenderer>(entity);
    const core::AssetId materialId{1, 3};
    constexpr std::string_view materialPath = "/test/material";
    ASSERT_TRUE(assets
                    .RegisterAsset(materialId, std::string(materialPath),
                                   resource::Traits<resource::MaterialResource>::GetTypeHash(),
                                   {5, 7})
                    .IsOk());
    renderer.materials = {{materialId}};
    auto material = resources.RegisterLoaded(materialPath, resource::MaterialResource{});
    ASSERT_TRUE(material.IsOk());

    const auto lights = world.CreateEntity().Unwrap();
    auto& directional = ecsWorld.AddComponent<scene::DirectionalLight>(lights).Unwrap().get();
    auto& point = ecsWorld.AddComponent<scene::PointLight>(lights).Unwrap().get();
    desc.inputRevision = Revision();
    const auto expectStale = [&] {
        auto result = Mount(desc);
        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
        EXPECT_NE(result.GetError().Message().find("inputRevision"), std::string_view::npos);
        EXPECT_EQ(world.GetLightmaps(), nullptr);
    };
    const auto expectMounted = [&] {
        const auto result = Mount(desc);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        EXPECT_EQ(world.GetLightmaps()->inputRevision, desc.inputRevision);
    };

    ASSERT_NO_FATAL_FAILURE(expectMounted());
    ASSERT_TRUE(world.SetTransform(entity, {.position = {1, 0, 0}}).IsOk());
    ASSERT_NO_FATAL_FAILURE(expectStale());
    ASSERT_TRUE(world.SetTransform(entity, {}).IsOk());
    ASSERT_NO_FATAL_FAILURE(expectMounted());

    const float originalIntensity = directional.intensity;
    directional.intensity = originalIntensity + 1;
    ASSERT_NO_FATAL_FAILURE(expectStale());
    directional.intensity = originalIntensity;
    ASSERT_NO_FATAL_FAILURE(expectMounted());

    point.baked = !point.baked;
    ASSERT_NO_FATAL_FAILURE(expectStale());
    point.baked = !point.baked;
    ASSERT_NO_FATAL_FAILURE(expectMounted());

    // Change the material factors while retaining its AssetId, locator and ArtifactId.
    ASSERT_TRUE(resources.Unload(material.Unwrap()).IsOk());
    material = resources.RegisterLoaded(materialPath,
                                        resource::MaterialResource{{.25F, .5F, 1, 1}, 0, 1, 1, {}});
    ASSERT_TRUE(material.IsOk());
    ASSERT_NO_FATAL_FAILURE(expectStale());
    ASSERT_TRUE(resources.Unload(material.Unwrap()).IsOk());
    material = resources.RegisterLoaded(materialPath, resource::MaterialResource{});
    ASSERT_TRUE(material.IsOk());
    ASSERT_NO_FATAL_FAILURE(expectMounted());
    EXPECT_TRUE(resources.Unload(material.Unwrap()).IsOk());
}

TEST_F(SceneLightmapMount, EditorPolicyKeepsStaleLightingButRequiresExactReceivers) {
    using scene_renderer::LightmapMountPolicy;
    const auto light = world.CreateEntity().Unwrap();
    ecsWorld.AddComponent<scene::PointLight>(light).Unwrap().get().intensity = 3.0F;
    const auto mount = [&] {
        return scene_renderer::MountSceneLightmap(resource::LightmapResource(desc), atlasArtifact,
                                                  assets, resources, world, std::nullopt,
                                                  LightmapMountPolicy::AllowStaleLighting);
    };
    ASSERT_NE(Revision(), desc.inputRevision);
    const auto stale = mount();
    ASSERT_TRUE(stale.IsOk()) << FormatError(stale.GetError());
    EXPECT_EQ(world.GetLightmaps(), stale.Unwrap().get());
    EXPECT_EQ(world.GetLightmaps()->inputRevision, desc.inputRevision);

    const auto entity = *world.FindBySceneId(desc.surfaces.back().entity);
    auto& receiver = *ecsWorld.TryGetComponent<scene::MeshRenderer>(entity);
    receiver.mobility = scene::MeshMobility::Movable;
    const auto missing = mount();
    ASSERT_TRUE(missing.IsErr());
    EXPECT_EQ(missing.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(world.GetLightmaps(), nullptr);
    receiver.mobility = scene::MeshMobility::Static;
    ASSERT_TRUE(mount().IsOk());
    ASSERT_TRUE(assets.Unregister(meshId).IsOk());
    ASSERT_TRUE(assets.RegisterAsset(meshId, "/test/mesh.ductmesh", meshType, {20, 1}).IsOk());
    const auto replaced = mount();
    ASSERT_TRUE(replaced.IsErr());
    EXPECT_EQ(replaced.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(world.GetLightmaps(), nullptr);
}

} // namespace
