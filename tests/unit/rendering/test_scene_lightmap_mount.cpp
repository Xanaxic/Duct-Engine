#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/scene_renderer/scene_lightmap_mount.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

namespace {

using namespace duct;

TEST(SceneLightmapMount, SharesAtlasAndExactMeshGenerationThroughWorldClone) {
    auto temp = tests::TempDir::Create("scene_lightmap_mount");
    ASSERT_TRUE(temp.IsOk());
    const auto& path = temp.Unwrap().Path();
    const resource::MeshResource mesh({{{0, 0, 0}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
                                       {{1, 0, 0}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
                                       {{0, 1, 0}, {0, 0, 1}, {0, 1}, {1, 0, 0, 1}}},
                                      {0, 1, 2},
                                      std::vector<resource::MeshResource::SubMesh>{{0, 3, 0}});
    auto meshBytes = resource::WriteMeshToBytes(mesh);
    ASSERT_TRUE(meshBytes.IsOk()) << meshBytes.GetError().Message();
    ASSERT_TRUE(io::WriteBinaryFileAtomic(path / "mesh.ductmesh", meshBytes.Unwrap()).IsOk());
    io::VFS vfs;
    ASSERT_TRUE(vfs.Mount({.virtualRoot = "/test/", .physicalRoot = path}).IsOk());
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    const core::AssetId meshId{1, 2};
    const core::ArtifactId meshArtifact{5, 6}, atlasArtifact{7, 8};
    const auto meshType = resource::Traits<resource::MeshResource>::GetTypeHash();
    ASSERT_TRUE(assets.RegisterAsset(meshId, "/test/mesh.ductmesh", meshType, meshArtifact).IsOk());

    ecs::World ecsWorld, playEcs;
    scene::World world(ecsWorld), play(playEcs);
    ASSERT_TRUE(world.InitializeSnapshotCodecs().IsOk());
    resource::LightmapResourceDesc desc{
        .width = 2, .height = 1, .pixels = std::vector<std::byte>(32, std::byte{0x3C})};
    for (const bool current : {true, true, false}) {
        const auto entity = world.CreateEntity().Unwrap();
        auto added = ecsWorld.AddComponent<scene::MeshRenderer>(entity);
        ASSERT_TRUE(added.IsOk());
        auto& renderer = added.Unwrap().get();
        renderer.mobility = scene::MeshMobility::Static;
        renderer.meshRef.assetId = meshId;
        desc.surfaces.push_back({*world.GetSceneId(entity),
                                 meshId,
                                 current ? meshArtifact : core::ArtifactId{99, 1},
                                 {.5F, .5F, .5F, 0}});
    }
    const auto obsoleteEntity = desc.surfaces.back().entity;
    const resource::LightmapResource lightmap(std::move(desc));
    auto mount =
        scene_renderer::MountSceneLightmap(lightmap, atlasArtifact, assets, resources, world);
    ASSERT_TRUE(mount.IsOk()) << mount.GetError().Message();
    auto held = std::move(mount).Unwrap();
    ASSERT_TRUE(held);
    EXPECT_EQ(held.get(), world.GetLightmaps());
    ASSERT_EQ(held->surfaces.size(), 2U);
    EXPECT_FALSE(held->surfaces.contains(obsoleteEntity));
    EXPECT_EQ(resources.GetHeldRefCountTotal(), 2U);
    const auto atlas = held->atlas;
    auto texture = resources.Get(atlas);
    ASSERT_TRUE(texture.IsOk());
    EXPECT_EQ(texture.Unwrap().get().GetWidth(), 2U);
    EXPECT_EQ(texture.Unwrap().get().GetHeight(), 2U);
    EXPECT_EQ(texture.Unwrap().get().GetFormat(), resource::TextureFormat::R16G16B16A16_SFloat);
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
    ASSERT_TRUE(stale.IsOk()) << stale.GetError().Message();
    EXPECT_FALSE(stale.Unwrap());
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

} // namespace
