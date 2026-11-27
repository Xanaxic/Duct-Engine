#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/lighting_bake_package.h"

#include "engine/core/io/path_codec.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/resource_registry.h"
#include "tests/shared/temp_dir.h"

#include <algorithm>
#include <array>
#include <gtest/gtest.h>
#include <stdexcept>

namespace {

using namespace duct;

TEST(LightingBakePackage, PublishesSurfaceLightmapAloneAndAtomicallyWithReflection) {
    auto temp = tests::TempDir::Create("surface_lightmap_package");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    const auto root = std::filesystem::canonical(temp.Unwrap().Path());
    const auto content = root / "Content";
    ASSERT_TRUE(std::filesystem::create_directories(content / "Scenes"));
    const auto scenePath = content / "Scenes/Test.ductscene";
    const auto scene = core::GenerateAssetIdV4();
    const auto mesh = core::GenerateAssetIdV4();
    const auto receiver = core::GenerateSceneEntityIdV4();
    auto prepared =
        asset_database::PrepareSurfaceLightmapBakeTarget(root, content, scenePath, scene);
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    auto target = std::move(prepared).Unwrap();
    auto recipePath = std::filesystem::path("Content/Scenes/Test_Lighting") /
                      ("Surface Lightmap " + core::FormatGuid(scene) + ".ductbake");
    EXPECT_EQ(target.sourcePath, recipePath);
    EXPECT_TRUE(target.entity.IsNull());
    EXPECT_FALSE(std::filesystem::exists(root / recipePath));
    const std::array sources{
        asset_database::LightingBakeSourceAsset{mesh, ".duct/artifacts/receiver/mesh.ductmesh"}};
    const std::atomic_bool cancelled{false};
    std::optional<resource::LightmapResourceDesc> payload{
        resource::LightmapResourceDesc{.sourceScene = scene,
                                       .pageWidth = 1,
                                       .pageHeight = 2,
                                       .inputRevision = "first-lightmap",
                                       .dependencies = {mesh},
                                       .surfaces = {{receiver, mesh, {3, 4}, {1, .5F, 0, 0}}},
                                       .planes = resource::LightmapPlaneSource::FromMemory(
                                           std::vector<std::byte>(32, std::byte{0x3C}))}};

    const auto alone =
        asset_database::PublishLightingBake(root, content, std::span{&target, 1}, {}, 0, sources,
                                            cancelled, {}, {}, payload, "first-scene");
    ASSERT_TRUE(alone.IsOk()) << alone.GetError().Message();
    ASSERT_EQ(alone.Unwrap().artifacts.size(), 1U);
    EXPECT_EQ(asset_database::LoadSourceMeta(root / recipePath).Unwrap().assetId, target.assetId);
    const auto reopened =
        asset_database::PrepareSurfaceLightmapBakeTarget(root, content, scenePath, scene);
    ASSERT_TRUE(reopened.IsOk()) << reopened.GetError().Message();
    EXPECT_EQ(reopened.Unwrap().assetId, target.assetId);
    auto probeTarget = asset_database::PrepareLightingBakeTarget(
        root, content, content / "Scenes/Test_Lighting/Reflection.ductbake", scene, receiver);
    ASSERT_TRUE(probeTarget.IsOk()) << probeTarget.GetError().Message();
    const auto probeRecipe = root / probeTarget.Unwrap().sourcePath;
    target.lightmapQuality = asset_database::LightmapRecipeQuality{16.F, 2048, 512, 1, 32};
    const std::array targets{target, std::move(probeTarget).Unwrap()};
    const std::array<resource::ReflectionProbeData, 1> probes{
        std::make_shared<resource::ReflectionProbeResourceDesc>(
            resource::ReflectionProbeResourceDesc{.probeId = receiver,
                                                  .size = 1,
                                                  .mipLevels = 1,
                                                  .pixels = std::vector<std::byte>(6 * 8),
                                                  .sourceScene = scene,
                                                  .sourceSceneRevision = "probe-scene"})};
    io::VFS vfs;
    ASSERT_TRUE(vfs.Mount({.virtualRoot = "/test/", .physicalRoot = root}).IsOk());
    auto recipeKey = io::PathToGenericUtf8(recipePath);
    ASSERT_TRUE(recipeKey.IsOk());
    const auto virtualRecipe = "/test/" + recipeKey.Unwrap();
    const auto originalOutput = "/test/" + alone.Unwrap().artifacts.front().path;
    auto previousRecipe = vfs.ReadBinary(virtualRecipe);
    auto previousIndex = vfs.ReadBinary("/test/.duct/assets.json");
    auto previousOutput = vfs.ReadBinary(originalOutput);
    ASSERT_TRUE(previousRecipe.IsOk());
    const auto oldRecipe = asset_database::InspectLightingBakeRecipe(previousRecipe.Unwrap());
    ASSERT_TRUE(oldRecipe.IsOk());
    ASSERT_TRUE(oldRecipe.Unwrap().lightmapQuality);
    EXPECT_FALSE(oldRecipe.Unwrap().lightmapQuality->qualityTier);
    ASSERT_TRUE(previousIndex.IsOk());
    ASSERT_TRUE(previousOutput.IsOk());
    payload->inputRevision = "second-lightmap";
    std::vector<std::byte> changed(32, std::byte{0x3C});
    changed.front() = std::byte{0x35};
    payload->planes = resource::LightmapPlaneSource::FromMemory(changed);
    EXPECT_THROW((void)asset_database::PublishLightingBake(
                     root, content, targets, probes, 4, sources, cancelled,
                     [](asset_database::CommitStage stage, std::size_t index) {
                         // Both packages are visible on disk; only the manifest is left to publish.
                         if (stage == asset_database::CommitStage::FilePublished && index == 5)
                             throw std::runtime_error("interrupt mixed lighting commit");
                     },
                     {}, payload, "second-scene"),
                 std::runtime_error);
    auto recovered = asset_database::WriteSession::Begin(root);
    ASSERT_TRUE(recovered.IsOk()) << recovered.GetError().Message();
    recovered.Unwrap().reset();
    EXPECT_FALSE(std::filesystem::exists(probeRecipe));
    EXPECT_FALSE(std::filesystem::exists(asset_database::SourceMetaPathFor(probeRecipe)));
    EXPECT_EQ(vfs.ReadBinary(virtualRecipe).Unwrap(), previousRecipe.Unwrap());
    EXPECT_EQ(vfs.ReadBinary("/test/.duct/assets.json").Unwrap(), previousIndex.Unwrap());
    EXPECT_EQ(vfs.ReadBinary(originalOutput).Unwrap(), previousOutput.Unwrap());

    const auto both = asset_database::PublishLightingBake(
        root, content, targets, probes, 4, sources, cancelled, {}, {}, payload, "second-scene");
    ASSERT_TRUE(both.IsOk()) << both.GetError().Message();
    ASSERT_EQ(both.Unwrap().artifacts.size(), 2U);
    EXPECT_EQ(asset_database::LoadSourceMeta(probeRecipe).Unwrap().assetId, targets[1].assetId);
    auto database = asset_database::LoadOrCreateDatabase(root);
    ASSERT_TRUE(database.IsOk()) << database.GetError().Message();
    const auto& entries = database.Unwrap().GetEntries();
    ASSERT_EQ(entries.size(), 2U);
    const auto entry =
        std::ranges::find(entries, target.assetId, &asset_database::AssetDatabaseEntry::assetId);
    ASSERT_NE(entry, entries.end());
    EXPECT_EQ(entry->kind, resource::asset_kind_ids::kSurfaceLightmap);
    EXPECT_EQ(entry->format, "DLM0:2");
    EXPECT_EQ(entry->latestOutputPath,
              ".duct/artifacts/" + core::FormatGuid(entry->artifactId) + "/lightmap.ductlightmap");
    resource::Registry registry(vfs);
    const auto loaded =
        registry.Load<resource::LightmapResource>("/test/" + entry->latestOutputPath);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    auto resource = registry.Get(loaded.Unwrap());
    ASSERT_TRUE(resource.IsOk());
    const auto& desc = resource.Unwrap().get().GetDesc();
    EXPECT_EQ(desc.inputRevision, payload->inputRevision);
    EXPECT_EQ(desc.sourceScene, scene);
    EXPECT_EQ(desc.dependencies, payload->dependencies);
    std::vector<std::byte> readback(changed.size());
    ASSERT_TRUE(desc.planes.Read(0, readback).IsOk());
    EXPECT_EQ(readback, changed);
    ASSERT_EQ(desc.surfaces.size(), 1U);
    EXPECT_EQ(desc.surfaces.front().entity, receiver);
    EXPECT_EQ(desc.surfaces.front().mesh, mesh);
    auto recipeBytes = vfs.ReadBinary(virtualRecipe);
    ASSERT_TRUE(recipeBytes.IsOk());
    auto recipe = asset_database::InspectLightingBakeRecipe(recipeBytes.Unwrap());
    ASSERT_TRUE(recipe.IsOk()) << recipe.GetError().Message();
    EXPECT_EQ(recipe.Unwrap().inputRevision, desc.inputRevision);
    EXPECT_EQ(recipe.Unwrap().sourceAssets, desc.dependencies);
    EXPECT_EQ(recipe.Unwrap().sourceScene, desc.sourceScene);
    EXPECT_EQ(recipe.Unwrap().kind, entry->kind);
    ASSERT_TRUE(recipe.Unwrap().lightmapQuality);
    EXPECT_EQ(recipe.Unwrap().lightmapQuality->qualityTier, 1u);
    EXPECT_EQ(recipe.Unwrap().lightmapQuality->pilotPairs, 32u);
    EXPECT_EQ(recipe.Unwrap().lightmapQuality->samplePairs, 512u);
}

} // namespace
