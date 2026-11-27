#include "editor_project_assets_fixture.h"

#include "editor-app/app/product/diagnostics/editor_output_log_store.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_session.h"
#include "editor-app/app/product/editor_asset_references.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/log/recent_log.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/rendering/render_assets/environment/cube_prefilter.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/rename_entity_command.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/temp_dir.h"
#include "tests/unit/editor_app/editor_box_resource_test_support.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/project_asset_write_session.h"
#include "tools/asset_importer/project_asset_import.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"

#include "tests/shared/scoped_env_var.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <future>
#include <gtest/gtest.h>
#include <optional>
#include <semaphore>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace duct::editor {

using project_assets_test::EditorProjectAssetsTest;

namespace {

class ReflectionPublicationTest : public EditorProjectAssetsTest {
  protected:
    void SetUp() override {
        EditorProjectAssetsTest::SetUp();
        core::TypeRegistry types;
        scene::Serializer serializer(types);
        ecs::World world;
        scene::World scene(world);
        auto bytes = serializer.Save(scene);
        ASSERT_TRUE(bytes.IsOk());
        scenePath = project.contentRoot / "Room.ductscene";
        ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
        ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
        Complete();
        ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
        Complete();
        sourceScene = asset_database::LoadSourceMeta(scenePath).Unwrap().assetId;
        probeId = core::GenerateSceneEntityIdV4();
    }
    auto Data(core::AssetId sceneId, std::string revision = "captured-inputs")
        -> Result<resource::ReflectionProbeData> {
        render_assets::CubeRadiance source{.size = 2};
        for (auto& face : source.faces)
            face.assign(4, {2, 3, 4, 1});
        DUCT_TRY_ASSIGN(auto filtered, render_assets::PrepareCubePrefilter(source));
        resource::ReflectionProbeResourceDesc output{.probeId = probeId,
                                                     .size = filtered.size,
                                                     .mipLevels = filtered.mipLevels,
                                                     .pixels = std::move(filtered.pixels),
                                                     .sourceScene = sceneId,
                                                     .sourceSceneRevision = std::move(revision)};
        const std::atomic_bool cancelled = false;
        for (std::uint32_t face = 0; face < 6; ++face)
            DUCT_TRY(render_assets::PrefilterCubeFace(source, face, output.pixels, 4, cancelled));
        return Result<resource::ReflectionProbeData>::Ok(
            std::make_shared<const resource::ReflectionProbeResourceDesc>(std::move(output)));
    }
    std::filesystem::path scenePath;
    core::AssetId sourceScene;
    core::SceneEntityId probeId;
};

} // namespace

TEST_F(ReflectionPublicationTest, IrradianceAndReflectionShareAtomicWriteAndCatalogAdoption) {
    core::TypeRegistry nameTypes;
    scene::Serializer nameSerializer(nameTypes);
    ecs::World nameWorld;
    scene::World namedScene(nameWorld);
    const auto entity = namedScene.CreateEntity().Unwrap();
    probeId = *namedScene.GetSceneId(entity);
    ASSERT_TRUE(namedScene.SetName(entity, "Hall volume").IsOk());
    const auto detailEntity = namedScene.CreateEntity().Unwrap();
    const auto detailId = *namedScene.GetSceneId(detailEntity);
    ASSERT_TRUE(namedScene.SetName(detailEntity, "Detail volume").IsOk());
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(scenePath, nameSerializer.Save(namedScene).Unwrap()).IsOk());
    ASSERT_TRUE(assets.Refresh().IsOk());
    Complete();
    // Different components on the same entity retain distinct asset identities.
    auto gi = tests::MakeUniformIrradianceVolume(
        probeId, resource::MakeIrradianceGrid({{-1, -1, -1}, {1, 1, 1}}, 2).Unwrap());
    gi.sourceScene = sourceScene;
    gi.sourceSceneRevision = "captured-inputs";
    const auto data = std::make_shared<const resource::IrradianceVolumeContent>(std::move(gi));
    auto fine = tests::MakeUniformIrradianceVolume(
        detailId,
        resource::MakeIrradianceGrid({{-.5F, -.5F, -.5F}, {.5F, .5F, .5F}}, .5F).Unwrap());
    fine.sourceScene = sourceScene;
    fine.sourceSceneRevision = "captured-inputs";
    const auto detail = std::make_shared<const resource::IrradianceVolumeContent>(std::move(fine));
    const std::array ids{probeId};
    const std::array volumeIds{probeId, detailId};
    auto reflection = assets.PrepareLightingBakeTargets(sourceScene, ids);
    auto volume = assets.PrepareLightingBakeTargets(sourceScene, volumeIds,
                                                    resource::asset_kind_ids::kIrradianceVolume);
    ASSERT_TRUE(reflection.IsOk());
    ASSERT_TRUE(volume.IsOk());
    EXPECT_NE(reflection.Unwrap()[0].assetId, volume.Unwrap()[0].assetId);
    reflection.Unwrap()[0].inputRevision = "reflection-stage-inputs";
    for (auto& target : volume.Unwrap())
        target.inputRevision = "irradiance-stage-inputs";
    const std::vector targets{reflection.Unwrap()[0], volume.Unwrap()[0], volume.Unwrap()[1]};
    // Cancellation is checked by the same transaction before any recipe/sidecar/blob commit.
    const std::atomic_bool cancelled{true};
    const auto stopped = asset_database::PublishLightingBake(
        project.projectRoot, project.contentRoot, targets, std::array{Data(sourceScene).Unwrap()},
        4, {}, cancelled, {}, std::array{data, detail});
    EXPECT_TRUE(stopped.IsErr());
    for (const auto& target : targets)
        EXPECT_FALSE(std::filesystem::exists(project.projectRoot / target.sourcePath));
    auto receipt =
        assets.PublishLightingBake(targets, {Data(sourceScene).Unwrap()}, 4, {}, {data, detail});
    ASSERT_TRUE(receipt.IsOk()) << FormatError(receipt.GetError());
    EXPECT_FALSE(receipt.Unwrap()->terminal);
    Complete();
    EXPECT_EQ(receipt.Unwrap()->catalogState, AssetCatalogState::Published);
    ASSERT_EQ(receipt.Unwrap()->artifacts.size(), 3U);
    const auto browser = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog, project.id,
                                                          assets.Snapshot()->sessionEpoch,
                                                          assets.Snapshot()->bakedLighting);
    ASSERT_TRUE(browser.IsOk());
    for (const auto& target : targets) {
        const auto row = std::ranges::find(browser.Unwrap().Assets(),
                                           "asset:" + core::FormatGuid(target.assetId),
                                           &ProjectContentAsset::stableId);
        ASSERT_NE(row, browser.Unwrap().Assets().end());
        const bool irradiance = target.kind == resource::asset_kind_ids::kIrradianceVolume;
        EXPECT_EQ(row->type, irradiance ? "Baked Irradiance" : "Baked Reflection");
        EXPECT_EQ(row->icon, irradiance ? ui_theme::EditorIconRole::EditorIrradianceVolume
                                        : ui_theme::EditorIconRole::EditorReflectionProbe);
        EXPECT_TRUE(
            row->label.starts_with(target.entity == detailId ? "Detail volume" : "Hall volume"));
    }
    for (const auto& target : targets) {
        EXPECT_TRUE(registry.IsRegistered(target.assetId));
        const auto record =
            std::ranges::find(assets.Snapshot()->catalog.assets, std::optional{target.assetId},
                              &asset_database::CatalogRecord::assetId);
        ASSERT_NE(record, assets.Snapshot()->catalog.assets.end());
        ASSERT_TRUE(record->artifact);
        EXPECT_EQ(record->artifact->kind, target.kind);
        EXPECT_EQ(record->inputState, asset_database::AssetInputState::Current);
    }
    auto repeated = assets.PrepareLightingBakeTargets(sourceScene, volumeIds,
                                                      resource::asset_kind_ids::kIrradianceVolume);
    ASSERT_TRUE(repeated.IsOk()) << FormatError(repeated.GetError());
    EXPECT_EQ(repeated.Unwrap()[0].assetId, volume.Unwrap()[0].assetId);
    EXPECT_EQ(repeated.Unwrap()[0].inputRevision, "irradiance-stage-inputs");
    const auto recipes = assets.ReadLightingBakeTargets(sourceScene);
    ASSERT_TRUE(recipes.IsOk());
    ASSERT_EQ(recipes.Unwrap().size(), 3U);
    const auto reflectionRecipe =
        std::ranges::find(recipes.Unwrap(), resource::asset_kind_ids::kReflectionProbe,
                          &asset_database::LightingBakeTarget::kind);
    ASSERT_NE(reflectionRecipe, recipes.Unwrap().end());
    EXPECT_EQ(reflectionRecipe->inputRevision, "reflection-stage-inputs");
    for (const auto& expected : {data, detail}) {
        const auto target = std::ranges::find(volume.Unwrap(), expected->description.volumeId,
                                              &asset_database::LightingBakeTarget::entity);
        ASSERT_NE(target, volume.Unwrap().end());
        const auto giArtifact = std::ranges::find(receipt.Unwrap()->artifacts, target->assetId,
                                                  &resource::ManifestEntry::assetId);
        ASSERT_NE(giArtifact, receipt.Unwrap()->artifacts.end());
        const auto bytes = vfs.ReadBinary(registry.GetPath(giArtifact->assetId).Unwrap());
        ASSERT_TRUE(bytes.IsOk());
        const auto decoded =
            resource::Traits<resource::IrradianceVolumeResource>::LoadFromBytes(bytes.Unwrap());
        ASSERT_TRUE(decoded.IsOk()) << FormatError(decoded.GetError());
        EXPECT_EQ(decoded.Unwrap().GetDesc().irradiance, expected->description.irradiance);
        EXPECT_EQ(decoded.Unwrap().GetDesc().geometry, expected->description.geometry);
        EXPECT_EQ(decoded.Unwrap().GetDesc().probeData, expected->description.probeData);
    }
    // All recipes participate in source reference checks, rather than being ignored as leaves.
    core::TypeRegistry types;
    ecs::World world;
    scene::World empty(world);
    ASSERT_TRUE(assets.Trash(sourceScene, empty, types).IsOk());
    Complete(true);
    EXPECT_NE(assets.Diagnostic().find("Irradiance Volume"), std::string::npos);
    ASSERT_TRUE(assets.CreateFolder("Unrelated").IsOk());
    Complete();
    ASSERT_TRUE(assets.RenameFolder("Unrelated", "Renamed").IsOk());
    Complete();
}

TEST_F(ReflectionPublicationTest, LongRecipePublicationReloadsWithoutChangingItsAssetIdentity) {
    const auto folder = project.contentRoot / "Room_Lighting";
    const std::string extension = ".ductbake";
    ASSERT_LT(folder.native().size() + extension.size() + 1, 265U);
    const auto recipe =
        folder /
        (std::string(265 - folder.native().size() - extension.size() - 1, 'r') + extension);
    const auto target = asset_database::PrepareLightingBakeTarget(
        project.projectRoot, project.contentRoot, recipe, sourceScene, probeId);
    ASSERT_TRUE(target.IsOk()) << FormatError(target.GetError());
    const auto receipt =
        assets.PublishLightingBake({target.Unwrap()}, {Data(sourceScene).Unwrap()}, 4);
    ASSERT_TRUE(receipt.IsOk()) << FormatError(receipt.GetError());
    Complete();
    EXPECT_EQ(receipt.Unwrap()->catalogState, AssetCatalogState::Published);
    EXPECT_TRUE(registry.IsRegistered(target.Unwrap().assetId));

    assets.Close();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    const auto recipes = assets.ReadLightingBakeTargets(sourceScene);
    ASSERT_TRUE(recipes.IsOk()) << FormatError(recipes.GetError());
    ASSERT_EQ(recipes.Unwrap().size(), 1U);
    EXPECT_EQ(recipes.Unwrap().front().sourcePath, target.Unwrap().sourcePath);
    EXPECT_EQ(recipes.Unwrap().front().assetId, target.Unwrap().assetId);
    EXPECT_EQ(recipes.Unwrap().front().entity, probeId);
    EXPECT_TRUE(registry.IsRegistered(target.Unwrap().assetId));
}

TEST_F(ReflectionPublicationTest, FirstPublicationCancellationDoesNotCreateAnOrphanRecipe) {
    const auto path = project.contentRoot / "Room_Lighting/Probe.ductbake";
    auto target = asset_database::PrepareLightingBakeTarget(
        project.projectRoot, project.contentRoot, path, sourceScene, probeId);
    ASSERT_TRUE(target.IsOk());
    auto data = Data(sourceScene).Unwrap();
    std::weak_ptr<const resource::ReflectionProbeResourceDesc> retained = data;
    resource::ReflectionProbeResource cpu(data);
    EXPECT_EQ(&cpu.GetDesc(), data.get()); // Snapshot and resource share the same pixel owner.
    // Use the real asynchronous scheduler: single-thread mode executes Submit inline.
    ASSERT_TRUE(jobs.Shutdown().IsOk());
    ASSERT_TRUE(jobs.Initialize({.workerCount = 1}).IsOk());
    std::binary_semaphore release{0};
    std::promise<void> started;
    auto ready = started.get_future();
    auto blocker = jobs.Submit({.body = [&](jobs::JobContext&) {
        started.set_value();
        release.acquire();
    }});
    ASSERT_TRUE(blocker.IsOk());
    const bool running = ready.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
    if (!running) {
        release.release();
        FAIL() << "Shared worker did not start";
    }
    auto receipt = assets.PublishLightingBake({target.Unwrap()}, {data}, 4);
    if (receipt.IsOk())
        assets.CancelOperation(receipt.Unwrap()->operationId);
    release.release();
    ASSERT_TRUE(receipt.IsOk());
    ASSERT_TRUE(jobs.Wait(blocker.Unwrap()).IsOk());
    data.reset();
    EXPECT_FALSE(retained.expired());
    EXPECT_FALSE(assets.IsSceneMutationBlocked());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (assets.IsScanning() && std::chrono::steady_clock::now() < deadline) {
        auto result = assets.Poll();
        if (result.IsErr())
            EXPECT_EQ(result.GetError().Code(), ErrorCode::OperationCancelled);
        std::this_thread::yield();
    }
    ASSERT_FALSE(assets.IsScanning());
    EXPECT_TRUE(receipt.Unwrap()->terminal);
    EXPECT_EQ(receipt.Unwrap()->commitState, AssetCommitState::NotCommitted);
    EXPECT_FALSE(std::filesystem::exists(path));
    EXPECT_FALSE(std::filesystem::exists(asset_database::SourceMetaPathFor(path)));
    ASSERT_TRUE(jobs.Shutdown().IsOk());
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    auto retry = asset_database::PrepareLightingBakeTarget(project.projectRoot, project.contentRoot,
                                                           path, sourceScene, probeId);
    ASSERT_TRUE(retry.IsOk());
    auto committed = assets.PublishLightingBake({retry.Unwrap()}, {Data(sourceScene).Unwrap()}, 4);
    ASSERT_TRUE(committed.IsOk());
    Complete();
    EXPECT_EQ(committed.Unwrap()->catalogState, AssetCatalogState::Published);
    EXPECT_EQ(asset_database::LoadSourceMeta(path).Unwrap().assetId, retry.Unwrap().assetId);
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Room_Lighting/Probe (2).ductbake"));
}

TEST_F(ReflectionPublicationTest, CatalogFailureIsTerminalForNewAndPreviouslyRegisteredTargets) {
    auto target =
        asset_database::PrepareLightingBakeTarget(project.projectRoot, project.contentRoot,
                                                  "Probe.ductbake", sourceScene, probeId)
            .Unwrap();
    const auto invalidRecord = project.projectRoot / ".duct/trash" /
                               core::FormatGuid(core::GenerateAssetIdV4()) / "record.json";
    for (bool linked : {false, true}) {
        const auto before = assets.Snapshot();
        std::string oldPath;
        if (linked)
            oldPath = registry.GetPath(target.assetId).Unwrap();
        ASSERT_TRUE(io::WriteTextFileAtomic(invalidRecord, "invalid trash record").IsOk());
        auto receipt = assets.PublishLightingBake(
            {target}, {Data(sourceScene, linked ? "next" : "first").Unwrap()}, 4);
        ASSERT_TRUE(receipt.IsOk());
        Complete(true);
        EXPECT_TRUE(receipt.Unwrap()->terminal);
        EXPECT_EQ(receipt.Unwrap()->commitState, AssetCommitState::Committed);
        EXPECT_EQ(receipt.Unwrap()->catalogState, AssetCatalogState::Failed);
        EXPECT_EQ(assets.Snapshot(), before);
        if (linked)
            EXPECT_EQ(registry.GetPath(target.assetId).Unwrap(), oldPath);
        else
            EXPECT_FALSE(registry.IsRegistered(target.assetId));
        std::filesystem::remove(invalidRecord);
        auto retry = assets.PublishLightingBake({target}, {Data(sourceScene).Unwrap()}, 4);
        ASSERT_TRUE(retry.IsOk());
        Complete();
        EXPECT_EQ(retry.Unwrap()->catalogState, AssetCatalogState::Published);
        // The older operation's proof is not overwritten by a later success.
        EXPECT_EQ(receipt.Unwrap()->catalogState, AssetCatalogState::Failed);
    }
}

TEST_F(ReflectionPublicationTest, AdoptionFailureDoesNotPretendAnExistingRegistrationIsSuccess) {
    auto target =
        asset_database::PrepareLightingBakeTarget(project.projectRoot, project.contentRoot,
                                                  "Probe.ductbake", sourceScene, probeId)
            .Unwrap();
    auto receipt = assets.PublishLightingBake({target}, {Data(sourceScene).Unwrap()}, 4);
    ASSERT_TRUE(receipt.IsOk());
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk()); // Files committed; owner has not adopted them.
    ASSERT_TRUE(registry
                    .RegisterAsset(target.assetId, "/wrong-type",
                                   resource::Traits<resource::MeshResource>::GetTypeHash())
                    .IsOk());
    const auto before = assets.Snapshot();
    ASSERT_TRUE(assets.Poll().IsErr());
    EXPECT_TRUE(receipt.Unwrap()->terminal);
    EXPECT_EQ(receipt.Unwrap()->commitState, AssetCommitState::Committed);
    EXPECT_EQ(receipt.Unwrap()->catalogState, AssetCatalogState::Failed);
    EXPECT_EQ(assets.Snapshot(), before);
    EXPECT_EQ(registry.GetPath(target.assetId).Unwrap(), "/wrong-type");
    ASSERT_TRUE(registry.Unregister(target.assetId).IsOk());
    auto retry = assets.PublishLightingBake({target}, {Data(sourceScene).Unwrap()}, 4);
    ASSERT_TRUE(retry.IsOk());
    Complete();
    EXPECT_EQ(retry.Unwrap()->catalogState, AssetCatalogState::Published);
}

TEST_F(ReflectionPublicationTest, PreparingAfterCommittedAdoptionFailureKeepsTheTargetIdentity) {
    const auto invalidRecord = project.projectRoot / ".duct/trash" /
                               core::FormatGuid(core::GenerateAssetIdV4()) / "record.json";
    for (const bool catalogFailure : {true, false}) {
        SCOPED_TRACE(catalogFailure ? "catalog query" : "runtime adoption");
        probeId = core::GenerateSceneEntityIdV4();
        const std::array authors{probeId};
        auto prepared = assets.PrepareLightingBakeTargets(sourceScene, authors);
        ASSERT_TRUE(prepared.IsOk());
        ASSERT_EQ(prepared.Unwrap().size(), 1U);
        const auto target = prepared.Unwrap().front();
        const auto before = assets.Snapshot();
        if (catalogFailure) {
            ASSERT_TRUE(io::WriteTextFileAtomic(invalidRecord, "invalid trash record").IsOk());
        } else {
            ASSERT_TRUE(registry
                            .RegisterAsset(target.assetId, "/wrong-type",
                                           resource::Traits<resource::MeshResource>::GetTypeHash())
                            .IsOk());
        }
        auto failed =
            assets.PublishLightingBake(prepared.Unwrap(), {Data(sourceScene).Unwrap()}, 4);
        ASSERT_TRUE(failed.IsOk());
        ASSERT_NO_FATAL_FAILURE(Complete(true));
        EXPECT_EQ(failed.Unwrap()->commitState, AssetCommitState::Committed);
        EXPECT_EQ(failed.Unwrap()->catalogState, AssetCatalogState::Failed);
        EXPECT_EQ(assets.Snapshot(), before);
        const auto recipe = ReadBinaryFile(project.projectRoot / target.sourcePath).Unwrap();
        const auto artifact = project.projectRoot / failed.Unwrap()->artifacts.front().path;
        const auto payload = ReadBinaryFile(artifact).Unwrap();
        if (catalogFailure) {
            ASSERT_TRUE(std::filesystem::remove(invalidRecord));
        } else {
            ASSERT_TRUE(registry.Unregister(target.assetId).IsOk());
        }
        // The UI prepares again. It does not retain or supply the failed operation's target.
        auto retryTargets = assets.PrepareLightingBakeTargets(sourceScene, authors);
        ASSERT_TRUE(retryTargets.IsOk());
        ASSERT_EQ(retryTargets.Unwrap().size(), 1U);
        ASSERT_EQ(retryTargets.Unwrap().front().assetId, target.assetId);
        EXPECT_EQ(retryTargets.Unwrap().front().sourcePath, target.sourcePath);
        EXPECT_EQ(ReadBinaryFile(project.projectRoot / target.sourcePath).Unwrap(), recipe);
        EXPECT_EQ(ReadBinaryFile(artifact).Unwrap(), payload);
        auto retry =
            assets.PublishLightingBake(retryTargets.Unwrap(), {Data(sourceScene).Unwrap()}, 4);
        ASSERT_TRUE(retry.IsOk());
        ASSERT_NO_FATAL_FAILURE(Complete());
        EXPECT_EQ(retry.Unwrap()->catalogState, AssetCatalogState::Published);
        EXPECT_EQ(asset_database::LoadSourceMeta(project.projectRoot / target.sourcePath)
                      .Unwrap()
                      .assetId,
                  target.assetId);
    }
}

TEST_F(ReflectionPublicationTest, ForeignDamagedRecipesDoNotBlockTheCurrentScene) {
    const auto otherScenePath = project.contentRoot / "Other.ductscene";
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(otherScenePath, ReadBinaryFile(scenePath).Unwrap()).IsOk());
    ASSERT_TRUE(assets.RegisterAuthoredSource(otherScenePath).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto otherScene = asset_database::LoadSourceMeta(otherScenePath).Unwrap().assetId;
    const std::array authors{probeId};
    auto otherTargets = assets.PrepareLightingBakeTargets(otherScene, authors).Unwrap();
    auto otherPublication =
        assets.PublishLightingBake(otherTargets, {Data(otherScene).Unwrap()}, 4);
    ASSERT_TRUE(otherPublication.IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto otherPath = project.projectRoot / otherTargets.front().sourcePath;
    const auto goodRecipe = ReadBinaryFile(otherPath).Unwrap();
    const std::string goodText(reinterpret_cast<const char*>(goodRecipe.data()), goodRecipe.size());
    std::string badDependencies = goodText;
    const auto dependencies = badDependencies.find("\"sourceAssets\": []");
    ASSERT_NE(dependencies, std::string::npos);
    badDependencies.replace(dependencies, std::string_view{"\"sourceAssets\": []"}.size(),
                            "\"sourceAssets\": [{}]");
    const std::array damage{std::string{"{"}, badDependencies,
                            std::string(asset_database::kMaxLightingBakeRecipeBytes + 1, ' '),
                            std::string{}};
    for (std::size_t index = 0; index < damage.size(); ++index) {
        SCOPED_TRACE(index);
        if (index == 3) {
            ASSERT_TRUE(std::filesystem::remove(otherPath));
            ASSERT_TRUE(std::filesystem::create_directory(otherPath)); // Reading the file fails.
        } else {
            ASSERT_TRUE(io::WriteTextFileAtomic(otherPath, damage[index]).IsOk());
        }
        auto prepared = assets.PrepareLightingBakeTargets(sourceScene, authors);
        ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
        auto published =
            assets.PublishLightingBake(prepared.Unwrap(), {Data(sourceScene).Unwrap()}, 4);
        ASSERT_TRUE(published.IsOk());
        ASSERT_NO_FATAL_FAILURE(Complete());
        const auto foreign =
            std::ranges::find(assets.Snapshot()->bakedLighting, otherTargets.front().assetId,
                              &BakedLightingAsset::assetId);
        ASSERT_NE(foreign, assets.Snapshot()->bakedLighting.end());
        EXPECT_FALSE(foreign->diagnostic.empty());
        EXPECT_TRUE(assets.ReadLightingBakeTargets(sourceScene).IsOk());
        // The selected Scene's own damaged recipe remains a hard failure.
        const auto ownPath = project.projectRoot / prepared.Unwrap().front().sourcePath;
        const auto ownRecipe = ReadBinaryFile(ownPath).Unwrap();
        ASSERT_TRUE(io::WriteTextFileAtomic(ownPath, "{").IsOk());
        EXPECT_TRUE(assets.ReadLightingBakeTargets(sourceScene).IsErr());
        EXPECT_TRUE(assets.PrepareLightingBakeTargets(sourceScene, authors).IsErr());
        ASSERT_TRUE(io::WriteBinaryFileAtomic(ownPath, ownRecipe).IsOk());
        if (index == 3)
            ASSERT_TRUE(std::filesystem::remove(otherPath));
        ASSERT_TRUE(io::WriteBinaryFileAtomic(otherPath, goodRecipe).IsOk());
        ASSERT_TRUE(assets.Refresh().IsOk());
        ASSERT_NO_FATAL_FAILURE(Complete());
    }
}

TEST_F(ReflectionPublicationTest, PreparingAfterCancellationAtCommitKeepsTheTargetIdentity) {
    const std::array authors{probeId};
    auto prepared = assets.PrepareLightingBakeTargets(sourceScene, authors).Unwrap();
    const auto target = prepared.front();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
    ASSERT_TRUE(jobs.Initialize({.workerCount = 1}).IsOk());
    std::promise<void> committed;
    auto ready = committed.get_future();
    std::binary_semaphore release{0};
    auto receipt =
        assets.PublishLightingBake(prepared, {Data(sourceScene).Unwrap()}, 4,
                                   [&](asset_database::CommitStage stage, std::size_t) {
                                       if (stage == asset_database::CommitStage::CommitMarked) {
                                           committed.set_value();
                                           release.acquire();
                                       }
                                   });
    ASSERT_TRUE(receipt.IsOk());
    const bool reachedCommit = ready.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
    if (reachedCommit)
        assets.CancelOperation(receipt.Unwrap()->operationId);
    release.release();
    if (!reachedCommit) {
        assets.Close();
        FAIL() << "Publication did not reach its commit marker";
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    bool cancelled = false;
    while (assets.IsScanning() && std::chrono::steady_clock::now() < deadline) {
        auto polled = assets.Poll();
        if (polled.IsErr()) {
            EXPECT_EQ(polled.GetError().Code(), ErrorCode::OperationCancelled);
            cancelled = true;
        }
        std::this_thread::yield();
    }
    if (assets.IsScanning()) {
        assets.Close();
        FAIL() << "Cancelled publication did not retire";
    }
    EXPECT_TRUE(cancelled);
    EXPECT_EQ(receipt.Unwrap()->commitState, AssetCommitState::Committed);
    EXPECT_EQ(receipt.Unwrap()->catalogState, AssetCatalogState::Failed);
    auto retryTargets = assets.PrepareLightingBakeTargets(sourceScene, authors);
    ASSERT_TRUE(retryTargets.IsOk());
    ASSERT_EQ(retryTargets.Unwrap().size(), 1U);
    EXPECT_EQ(retryTargets.Unwrap().front().assetId, target.assetId);
    EXPECT_EQ(retryTargets.Unwrap().front().sourcePath, target.sourcePath);
}

TEST_F(ReflectionPublicationTest,
       AssociatedMovedRecipeIsValidatedAfterItsOwnershipBecomesUnreadable) {
    const std::array authors{probeId};
    auto targets = assets.PrepareLightingBakeTargets(sourceScene, authors).Unwrap();
    auto receipt = assets.PublishLightingBake(targets, {Data(sourceScene).Unwrap()}, 4);
    ASSERT_TRUE(receipt.IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto from = project.projectRoot / targets.front().sourcePath;
    const auto to = project.contentRoot / "Shared/Result.ductbake";
    ASSERT_TRUE(std::filesystem::create_directory(to.parent_path()));
    std::filesystem::rename(from, to);
    std::filesystem::rename(asset_database::SourceMetaPathFor(from),
                            asset_database::SourceMetaPathFor(to));
    ASSERT_TRUE(assets.Refresh().IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    auto moved = assets.PrepareLightingBakeTargets(sourceScene, authors);
    ASSERT_TRUE(moved.IsOk());
    EXPECT_EQ(moved.Unwrap().front().assetId, targets.front().assetId);
    EXPECT_EQ(moved.Unwrap().front().sourcePath, to.lexically_relative(project.projectRoot));
    ASSERT_TRUE(io::WriteTextFileAtomic(to, "{").IsOk());
    ASSERT_TRUE(assets.Refresh().IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const std::array associated{targets.front().assetId};
    EXPECT_TRUE(assets.ReadLightingBakeTargets(sourceScene, associated).IsErr());
    EXPECT_TRUE(assets
                    .PrepareLightingBakeTargets(sourceScene, authors,
                                                resource::asset_kind_ids::kReflectionProbe,
                                                associated)
                    .IsErr());
}

TEST_F(ReflectionPublicationTest,
       SaveAsRebindsWritableTargetsWithoutChangingTheOriginalScenePackage) {
    auto reflection = editor_framework::ReflectionContext::Create().Unwrap();
    scene::Serializer serializer(reflection.Types());
    ecs::World world;
    scene::World sceneWorld(world);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    probeId = *sceneWorld.GetSceneId(entity);
    auto& probe = world.AddComponent<scene::ReflectionProbe>(entity).Unwrap().get();
    for (const bool linked : {false, true}) {
        auto original = assets.PrepareLightingBakeTargets(sourceScene, std::array{probeId});
        ASSERT_TRUE(original.IsOk());
        ASSERT_EQ(original.Unwrap().size(), 1U);
        const auto originalTarget = original.Unwrap()[0];
        std::vector<std::byte> oldRecipe, oldCube;
        std::filesystem::path originalOutput;
        if (linked) {
            auto publish =
                assets.PublishLightingBake(original.Unwrap(), {Data(sourceScene).Unwrap()}, 4);
            ASSERT_TRUE(publish.IsOk());
            Complete();
            oldRecipe = ReadBinaryFile(project.projectRoot / originalTarget.sourcePath).Unwrap();
            originalOutput = project.projectRoot / publish.Unwrap()->artifacts[0].path;
            oldCube = ReadBinaryFile(originalOutput).Unwrap();
            probe.reflection.assetId = originalTarget.assetId;
        } else {
            EXPECT_FALSE(std::filesystem::exists(project.projectRoot / originalTarget.sourcePath));
            probe.reflection = {};
        }
        auto source = SceneDocumentSource::ProjectSceneFile(scenePath, "Room.ductscene");
        source.sourceAssetId = sourceScene;
        editor_framework::CommandStack stack;
        auto document =
            SceneDocument::Create(source, sceneWorld, serializer, stack, project.contentRoot, 7,
                                  false, project.projectRoot, &assets)
                .Unwrap();
        const auto destination =
            project.contentRoot / (linked ? "Linked.ductscene" : "Pending.ductscene");
        ASSERT_TRUE(document->SaveAs(destination).IsOk());
        Complete();
        const auto nextScene = *document->Source().sourceAssetId;
        EXPECT_NE(nextScene, sourceScene);
        EXPECT_EQ(probe.reflection.assetId, linked ? originalTarget.assetId : core::AssetId{});
        auto next = assets.PrepareLightingBakeTargets(nextScene, std::array{probeId});
        ASSERT_TRUE(next.IsOk());
        ASSERT_EQ(next.Unwrap().size(), 1U);
        EXPECT_EQ(next.Unwrap()[0].sourceScene, nextScene);
        EXPECT_NE(next.Unwrap()[0].assetId, originalTarget.assetId);
        EXPECT_NE(next.Unwrap()[0].sourcePath, originalTarget.sourcePath);
        auto publication = assets.PublishLightingBake(next.Unwrap(), {Data(nextScene).Unwrap()}, 4);
        ASSERT_TRUE(publication.IsOk());
        Complete();
        EXPECT_EQ(publication.Unwrap()->catalogState, AssetCatalogState::Published);
        if (linked) {
            EXPECT_EQ(ReadBinaryFile(project.projectRoot / originalTarget.sourcePath).Unwrap(),
                      oldRecipe);
            EXPECT_EQ(ReadBinaryFile(originalOutput).Unwrap(), oldCube);
        }
        // Reopening uses the persisted Scene identity, not the former document's address.
        ASSERT_TRUE(assets.Refresh().IsOk());
        Complete();
        auto reopened = assets.PrepareLightingBakeTargets(
            asset_database::LoadSourceMeta(destination).Unwrap().assetId, std::array{probeId});
        ASSERT_TRUE(reopened.IsOk());
        EXPECT_EQ(reopened.Unwrap()[0].assetId, next.Unwrap()[0].assetId);
        EXPECT_EQ(reopened.Unwrap()[0].sourcePath, next.Unwrap()[0].sourcePath);
    }
}

TEST_F(ReflectionPublicationTest, ProbeDisplayNamesDoNotParticipateInFilesystemIdentity) {
    ecs::World world;
    scene::World sceneWorld(world);
    std::vector<core::SceneEntityId> ids;
    std::vector<ecs::EntityHandle> entities;
    constexpr std::array names{"Probe: North", "Room/Probe", "CON", "Probe."};
    for (const std::string name : names) {
        auto entity = sceneWorld.CreateEntity().Unwrap();
        ASSERT_TRUE(sceneWorld.SetName(entity, name).IsOk());
        ids.push_back(*sceneWorld.GetSceneId(entity));
        entities.push_back(entity);
    }
    auto targets = assets.PrepareLightingBakeTargets(sourceScene, ids);
    ASSERT_TRUE(targets.IsOk());
    ASSERT_EQ(targets.Unwrap().size(), ids.size());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto& target = targets.Unwrap()[i];
        EXPECT_TRUE(asset_database::ValidateContentName(target.sourcePath.stem().string()).IsOk());
        EXPECT_NE(target.sourcePath.string().find(core::FormatGuid(ids[i])), std::string::npos);
        EXPECT_EQ(sceneWorld.GetName(entities[i]), names[i]);
    }
}

TEST_F(ReflectionPublicationTest, BatchPublicationHasOneCommitAndAdoptionAcrossProbeCounts) {
    ASSERT_TRUE(jobs.Shutdown().IsOk());
    ASSERT_TRUE(jobs.Initialize({.workerCount = 1}).IsOk());
    for (const std::size_t count : {1U, 10U, 100U}) {
        std::vector<core::SceneEntityId> ids;
        std::vector<resource::ReflectionProbeData> data;
        for (std::size_t i = 0; i < count; ++i) {
            probeId = core::GenerateSceneEntityIdV4();
            ids.push_back(probeId);
            data.push_back(Data(sourceScene).Unwrap());
        }
        const auto prepareStart = std::chrono::steady_clock::now();
        auto targets = assets.PrepareLightingBakeTargets(sourceScene, ids);
        ASSERT_TRUE(targets.IsOk());
        const auto submitStart = std::chrono::steady_clock::now();
        const auto revision = assets.Snapshot()->revision;
        std::atomic_uint commits = 0;
        auto receipt =
            assets.PublishLightingBake(std::move(targets).Unwrap(), std::move(data), 4,
                                       [&](asset_database::CommitStage stage, std::size_t) {
                                           if (stage == asset_database::CommitStage::CommitMarked)
                                               ++commits;
                                       });
        const auto submitEnd = std::chrono::steady_clock::now();
        ASSERT_TRUE(receipt.IsOk());
        EXPECT_FALSE(assets.IsSceneMutationBlocked());
        const auto deadline = submitEnd + std::chrono::seconds(30);
        while (assets.IsScanning() && std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE(assets.Poll().IsOk()) << assets.Diagnostic();
            std::this_thread::yield();
        }
        ASSERT_FALSE(assets.IsScanning());
        const auto end = std::chrono::steady_clock::now();
        EXPECT_EQ(commits.load(), 1U);
        EXPECT_EQ(assets.Snapshot()->revision, revision + 1);
        EXPECT_EQ(receipt.Unwrap()->artifacts.size(), count);
        EXPECT_EQ(receipt.Unwrap()->catalogState, AssetCatalogState::Published);
        std::printf(
            "[BAKE_PUBLICATION] probes=%zu cube=2 samples=4 prepareOwnerMs=%.3f submitOwnerMs=%.3f "
            "completeWallMs=%.3f commits=%u catalogAdoptions=1\n",
            count, std::chrono::duration<double, std::milli>(submitStart - prepareStart).count(),
            std::chrono::duration<double, std::milli>(submitEnd - submitStart).count(),
            std::chrono::duration<double, std::milli>(end - submitStart).count(), commits.load());
    }
}

TEST_F(ReflectionPublicationTest, ClosingCompletesTheReceiptWithoutClaimingAdoption) {
    auto target =
        asset_database::PrepareLightingBakeTarget(project.projectRoot, project.contentRoot,
                                                  "Probe.ductbake", sourceScene, probeId)
            .Unwrap();
    auto receipt = assets.PublishLightingBake({target}, {Data(sourceScene).Unwrap()}, 4);
    ASSERT_TRUE(receipt.IsOk());
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
    assets.Close();
    EXPECT_TRUE(receipt.Unwrap()->terminal);
    EXPECT_EQ(receipt.Unwrap()->commitState, AssetCommitState::Committed);
    EXPECT_EQ(receipt.Unwrap()->catalogState, AssetCatalogState::Failed);
}

TEST_F(EditorProjectAssetsTest,
       ReflectionBakeTargetHasIndependentIdentityAndPublishesOneRecoverablePackage) {
    WriteMeshSource();
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    ecs::World world;
    scene::World sceneWorld(world);
    auto sceneBytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(sceneBytes.IsOk());
    const auto scenePath = project.contentRoot / "Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, sceneBytes.Unwrap()).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto dependency =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    const auto sourceScene = asset_database::LoadSourceMeta(scenePath).Unwrap().assetId;
    const auto probeId = core::GenerateSceneEntityIdV4();
    auto target = asset_database::PrepareLightingBakeTarget(
        project.projectRoot, project.contentRoot, "Room.ductbake", sourceScene, probeId);
    ASSERT_TRUE(target.IsOk()) << target.GetError().Message();
    Complete();
    const auto id = target.Unwrap().assetId;
    EXPECT_NE(id, sourceScene);
    EXPECT_FALSE(
        registry.IsRegistered(id)); // Target alone is not a published reflection reference.
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Room.ductbake"));
    EXPECT_FALSE(std::filesystem::exists(
        asset_database::SourceMetaPathFor(project.contentRoot / "Room.ductbake")));
    render_assets::CubeRadiance source{.size = 2};
    for (auto& face : source.faces)
        face.assign(4, {2, 3, 4, 1});
    const std::atomic_bool cancelled = false;
    auto prepared = render_assets::PrepareCubePrefilter(source);
    ASSERT_TRUE(prepared.IsOk());
    resource::ReflectionProbeResourceDesc filtered{.probeId = probeId,
                                                   .size = prepared.Unwrap().size,
                                                   .mipLevels = prepared.Unwrap().mipLevels,
                                                   .pixels = std::move(prepared).Unwrap().pixels,
                                                   .sourceScene = sourceScene,
                                                   .sourceSceneRevision = "source-revision"};
    for (std::uint32_t face = 0; face < 6; ++face)
        ASSERT_TRUE(
            render_assets::PrefilterCubeFace(source, face, filtered.pixels, 4, cancelled).IsOk());
    const std::array targets{target.Unwrap()};
    std::array probes{std::move(filtered)};
    probes[0].sourceAssets = {dependency};
    const auto payload = [&] {
        return std::vector<resource::ReflectionProbeData>{
            std::make_shared<const resource::ReflectionProbeResourceDesc>(probes[0])};
    };
    auto published = assets.PublishLightingBake({targets.begin(), targets.end()}, payload(), 4);
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_FALSE(published.Unwrap()->terminal);
    EXPECT_FALSE(assets.IsSceneMutationBlocked());
    Complete();
    EXPECT_TRUE(published.Unwrap()->terminal);
    EXPECT_EQ(published.Unwrap()->catalogState, AssetCatalogState::Published);
    EXPECT_EQ(published.Unwrap()->catalogRevision, assets.Snapshot()->revision);
    ASSERT_EQ(published.Unwrap()->artifacts.size(), 1U);
    auto again = asset_database::PrepareLightingBakeTarget(project.projectRoot, project.contentRoot,
                                                           "Room.ductbake", sourceScene, probeId);
    ASSERT_TRUE(again.IsOk());
    EXPECT_EQ(again.Unwrap().assetId, id);
    ASSERT_TRUE(registry.IsRegistered(id));
    auto record = std::ranges::find(assets.Snapshot()->catalog.assets, std::optional{id},
                                    &asset_database::CatalogRecord::assetId);
    ASSERT_NE(record, assets.Snapshot()->catalog.assets.end());
    EXPECT_EQ(record->artifactState, asset_database::AssetArtifactState::Recorded);
    EXPECT_EQ(record->inputState, asset_database::AssetInputState::Current);
    ASSERT_TRUE(record->artifact);
    EXPECT_EQ(record->artifact->kind, resource::asset_kind_ids::kReflectionProbe);
    const auto originalOutput = project.projectRoot / record->artifact->latestOutputPath;
    EXPECT_EQ(originalOutput.filename(), "reflection.ductreflection");
    EXPECT_EQ(originalOutput.parent_path().filename(),
              core::FormatGuid(record->artifact->artifactId));

    // A real bake recipe must not block path-only moves or unrelated identity-based trash.
    ASSERT_TRUE(assets.CreateFolder("Other").IsOk());
    Complete();
    ASSERT_TRUE(assets.RenameFolder("Other", "Elsewhere").IsOk());
    Complete();
    const auto unrelatedScene = project.contentRoot / "Other.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(unrelatedScene, sceneBytes.Unwrap()).IsOk());
    ASSERT_TRUE(assets.RegisterAuthoredSource(unrelatedScene).IsOk());
    Complete();
    const auto unrelatedId = asset_database::LoadSourceMeta(unrelatedScene).Unwrap().assetId;
    ASSERT_TRUE(assets.Move(unrelatedId, "Elsewhere/Other.ductscene").IsOk());
    Complete();
    ASSERT_TRUE(assets.Trash(unrelatedId, sceneWorld, types).IsOk());
    Complete();
    ASSERT_TRUE(assets.TrashFolder("Elsewhere", sceneWorld, types).IsOk());
    Complete();
    for (auto referenced : {sourceScene, dependency}) {
        ASSERT_TRUE(assets.Trash(referenced, sceneWorld, types).IsOk());
        Complete(true);
        EXPECT_NE(assets.Diagnostic().find("Room.ductbake"), std::string::npos);
    }
    auto originalBytes = ReadBinaryFile(originalOutput);
    auto originalIndex = ReadBinaryFile(asset_database::PathForProject(project.projectRoot));
    auto originalRecipe = ReadBinaryFile(project.projectRoot / target.Unwrap().sourcePath);
    ASSERT_TRUE(originalBytes.IsOk());
    ASSERT_TRUE(originalIndex.IsOk());
    ASSERT_TRUE(originalRecipe.IsOk());
    const auto originalSidecar = ReadBinaryFile(
        asset_database::SourceMetaPathFor(project.projectRoot / target.Unwrap().sourcePath));
    ASSERT_TRUE(originalSidecar.IsOk());
    const auto sourceDependencies = probes[0].sourceAssets;
    for (std::uint64_t i = 0; i < 5000; ++i) {
        const core::AssetId sourceId{0x8be7, i + 1};
        ASSERT_TRUE(registry
                        .RegisterAsset(
                            sourceId, "/recipe-inputs/" + std::string(120, 'x') + std::to_string(i),
                            resource::Traits<resource::MeshResource>::GetTypeHash())
                        .IsOk());
        probes[0].sourceAssets.push_back(sourceId);
    }
    auto oversized = assets.PublishLightingBake({targets.begin(), targets.end()}, payload(), 4);
    ASSERT_TRUE(oversized.IsOk());
    Complete(true);
    ASSERT_TRUE(oversized.Unwrap()->terminal);
    ASSERT_TRUE(oversized.Unwrap()->writeError);
    EXPECT_EQ(oversized.Unwrap()->commitState, AssetCommitState::NotCommitted);
    EXPECT_NE(oversized.Unwrap()->writeError->Message().find("1 MiB"), std::string::npos);
    EXPECT_EQ(ReadBinaryFile(originalOutput).Unwrap(), originalBytes.Unwrap());
    EXPECT_EQ(ReadBinaryFile(asset_database::PathForProject(project.projectRoot)).Unwrap(),
              originalIndex.Unwrap());
    EXPECT_EQ(ReadBinaryFile(project.projectRoot / target.Unwrap().sourcePath).Unwrap(),
              originalRecipe.Unwrap());
    EXPECT_EQ(ReadBinaryFile(asset_database::SourceMetaPathFor(project.projectRoot /
                                                               target.Unwrap().sourcePath))
                  .Unwrap(),
              originalSidecar.Unwrap());
    probes[0].sourceAssets = sourceDependencies;
    probes[0].sourceSceneRevision = "next-revision";
    const std::vector<asset_database::LightingBakeSourceAsset> dependencies{
        {dependency, std::string(registry.GetPath(dependency).Unwrap())}};
    const std::atomic_bool cancelledBeforeCommit = true;
    EXPECT_TRUE(asset_database::PublishLightingBake(project.projectRoot, project.contentRoot,
                                                    targets, payload(), 8, dependencies,
                                                    cancelledBeforeCommit)
                    .IsErr());
    EXPECT_THROW((void)asset_database::PublishLightingBake(
                     project.projectRoot, project.contentRoot, targets, payload(), 8, dependencies,
                     cancelled,
                     [](asset_database::CommitStage stage, std::size_t) {
                         if (stage == asset_database::CommitStage::FilePublished)
                             throw std::runtime_error("interrupted reflection package publication");
                     }),
                 std::runtime_error);
    auto recovered = asset_database::WriteSession::Begin(project.projectRoot);
    ASSERT_TRUE(recovered.IsOk());
    recovered.Unwrap().reset();
    EXPECT_EQ(ReadBinaryFile(originalOutput).Unwrap(), originalBytes.Unwrap());
    EXPECT_EQ(ReadBinaryFile(asset_database::PathForProject(project.projectRoot)).Unwrap(),
              originalIndex.Unwrap());
    EXPECT_EQ(ReadBinaryFile(project.projectRoot / target.Unwrap().sourcePath).Unwrap(),
              originalRecipe.Unwrap());
    EXPECT_EQ(ReadBinaryFile(scenePath).Unwrap(),
              sceneBytes.Unwrap()); // Never saves/associates the Scene.
    auto republished = assets.PublishLightingBake({targets.begin(), targets.end()}, payload(), 8);
    ASSERT_TRUE(republished.IsOk()) << republished.GetError().Message();
    Complete();
    EXPECT_EQ(asset_database::LoadSourceMeta(project.projectRoot / target.Unwrap().sourcePath)
                  .Unwrap()
                  .assetId,
              id);
    asset_importer::PurgeProjectCacheRequest keepPrevious;
    keepPrevious.inUsePaths.push_back(originalOutput);
    ASSERT_TRUE(
        asset_importer::PurgeRebuildableProjectCache(project.projectRoot, keepPrevious).IsOk());
    EXPECT_TRUE(std::filesystem::exists(originalOutput));
    ASSERT_TRUE(asset_importer::PurgeRebuildableProjectCache(project.projectRoot).IsOk());
    EXPECT_FALSE(std::filesystem::exists(originalOutput));
    EXPECT_TRUE(std::filesystem::exists(scenePath));
    EXPECT_TRUE(std::filesystem::exists(project.projectRoot / target.Unwrap().sourcePath));
    const auto latest = std::ranges::find(assets.Snapshot()->catalog.assets, std::optional{id},
                                          &asset_database::CatalogRecord::assetId);
    ASSERT_NE(latest, assets.Snapshot()->catalog.assets.end());
    ASSERT_TRUE(latest->artifact);
    EXPECT_TRUE(std::filesystem::exists(project.projectRoot / latest->artifact->latestOutputPath));
}

} // namespace duct::editor

namespace duct::editor {
TEST_F(ReflectionPublicationTest, BakedReflectionBrowserReadsSavedNamesAndOverlaysUndoableRename) {
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    ecs::World ecs;
    scene::World world(ecs);
    const auto entity = world.CreateEntityWithId(probeId).Unwrap();
    ASSERT_TRUE(world.SetName(entity, "Hall Probe").IsOk());
    auto& component = ecs.AddComponent<scene::ReflectionProbe>(entity).Unwrap().get();
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, serializer.Save(world).Unwrap()).IsOk());
    auto targets = assets.PrepareLightingBakeTargets(sourceScene, std::array{probeId});
    ASSERT_TRUE(targets.IsOk());
    auto published = assets.PublishLightingBake(targets.Unwrap(), {Data(sourceScene).Unwrap()}, 4);
    ASSERT_TRUE(published.IsOk());
    Complete();
    const auto& snapshot = *assets.Snapshot();
    ASSERT_EQ(snapshot.bakedLighting.size(), 1U);
    EXPECT_EQ(snapshot.bakedLighting.front().name, "Hall Probe");
    auto catalog = AssetBrowserCatalog::FromCatalog(snapshot.catalog, snapshot.projectId,
                                                    snapshot.sessionEpoch, snapshot.bakedLighting);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState state;
    state.selectedAssetId = "asset:" + core::FormatGuid(targets.Unwrap()[0].assetId);
    ReconcileAssetBrowserState(catalog.Unwrap(), state);
    const auto label = [&](const scene::World* live) {
        auto projection =
            AssetBrowserProjection::Project(catalog.Unwrap(), state, sourceScene, live);
        EXPECT_TRUE(projection.IsOk());
        if (projection.IsErr())
            return std::string{};
        const auto* asset =
            asset_browser::FindAsset(projection.Unwrap().Model(), state.selectedAssetId);
        EXPECT_NE(asset, nullptr);
        return asset ? std::string(asset->label) : std::string{};
    };
    EXPECT_EQ(label(nullptr), "Hall Probe");
    editor_framework::CommandStack stack;
    editor_documents::SceneCommandContext context(world);
    ASSERT_TRUE(stack
                    .Execute(std::make_unique<editor_documents::RenameEntityCommand>(
                                 probeId, "Hall Probe", "Entrance Probe"),
                             context)
                    .IsOk());
    EXPECT_EQ(label(&world), "Entrance Probe");
    EXPECT_EQ(label(nullptr), "Hall Probe"); // unopened Scene still uses saved metadata
    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_EQ(label(&world), "Hall Probe");
    EXPECT_TRUE(component.reflection.IsNull()); // grouping does not infer linked/Baked state
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, serializer.Save(world).Unwrap()).IsOk());
    ASSERT_TRUE(assets.Refresh().IsOk());
    Complete();
    EXPECT_EQ(assets.Snapshot()->bakedLighting.front().name, "Hall Probe");
    const auto bakeId = targets.Unwrap()[0].assetId;
    ASSERT_TRUE(assets.Move(sourceScene, "Renamed.ductscene").IsOk());
    Complete();
    scenePath = project.contentRoot / "Renamed.ductscene";
    ASSERT_TRUE(assets.Move(bakeId, "Stored.ductbake").IsOk());
    Complete();
    auto moved = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog, {}, 0,
                                                  assets.Snapshot()->bakedLighting);
    ASSERT_TRUE(moved.IsOk());
    const auto movedRow = std::ranges::find(moved.Unwrap().Assets(), state.selectedAssetId,
                                            &ProjectContentAsset::stableId);
    ASSERT_NE(movedRow, moved.Unwrap().Assets().end());
    EXPECT_EQ(movedRow->displayLocation, "Renamed / Hall Probe");
    // Generated children keep the same managed delete/restore path as independent assets.
    ASSERT_TRUE(assets.Trash(bakeId, world, types).IsOk());
    Complete();
    ASSERT_EQ(assets.Snapshot()->bakedLighting.size(), 1U);
    EXPECT_EQ(assets.Snapshot()->bakedLighting.front().name, "Hall Probe");
    ASSERT_TRUE(assets.Restore(bakeId).IsOk());
    Complete();
    EXPECT_EQ(assets.Snapshot()->bakedLighting.front().assetId, bakeId);
    // A damaged names envelope is row-local, and a damaged recipe keeps a visible asset too.
    ASSERT_TRUE(io::WriteTextFileAtomic(scenePath, "damaged scene").IsOk());
    ASSERT_TRUE(assets.Refresh().IsOk());
    Complete();
    EXPECT_FALSE(assets.Snapshot()->bakedLighting.front().diagnostic.empty());
    const auto path = project.contentRoot / "Stored.ductbake";
    ASSERT_TRUE(io::WriteTextFileAtomic(path, "damaged recipe").IsOk());
    ASSERT_TRUE(assets.Refresh().IsOk());
    Complete();
    const auto& broken = *assets.Snapshot();
    auto brokenCatalog = AssetBrowserCatalog::FromCatalog(
        broken.catalog, broken.projectId, broken.sessionEpoch, broken.bakedLighting);
    ASSERT_TRUE(brokenCatalog.IsOk());
    ReconcileAssetBrowserState(brokenCatalog.Unwrap(), state);
    auto projection = AssetBrowserProjection::Project(brokenCatalog.Unwrap(), state);
    ASSERT_TRUE(projection.IsOk());
    const auto* row = asset_browser::FindAsset(projection.Unwrap().Model(), state.selectedAssetId);
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->type, "Baked Reflection");
    EXPECT_EQ(row->label, "Missing Probe");
    EXPECT_EQ(row->displayLocation, "Missing Scene / Missing Probe");
    EXPECT_FALSE(row->diagnostic.empty());
}
} // namespace duct::editor
