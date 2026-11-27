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

TEST_F(EditorProjectAssetsTest, CommittedFolderSurvivesFailedCatalogPublication) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    const auto catalogRevision = assets.Snapshot()->revision;
    const auto trashRecord = project.projectRoot / ".duct/trash" /
                             core::FormatGuid(core::GenerateAssetIdV4()) / "record.json";
    ASSERT_TRUE(io::WriteTextFileAtomic(trashRecord, "invalid trash record").IsOk());
    ASSERT_TRUE(assets.CreateFolder("Published").IsOk());
    const auto operationId = assets.OperationReceipt().operationId;
    Complete(true);
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Published"));
    const auto& receipt = assets.OperationReceipt();
    EXPECT_EQ(receipt.operationId, operationId);
    EXPECT_TRUE(receipt.terminal);
    EXPECT_EQ(receipt.commitState, AssetCommitState::Committed);
    EXPECT_EQ(receipt.catalogState, AssetCatalogState::Failed);
    EXPECT_FALSE(receipt.catalogDiagnostic.empty());
    ASSERT_TRUE(receipt.catalogError.has_value());
    EXPECT_EQ(receipt.catalogError->Code(), ErrorCode::InvalidData);
    EXPECT_EQ(receipt.catalogError->Subsystem(), ErrorSubsystem::Tooling);
    EXPECT_EQ(assets.Snapshot()->revision, catalogRevision);
}

TEST_F(EditorProjectAssetsTest, CancelledFolderPreviewCannotPublishAndCreatesNoJournal) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Empty"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    auto preview = assets.PreviewTrashFolder("Empty", sceneWorld, types);
    ASSERT_TRUE(preview.IsOk());
    EXPECT_TRUE(assets.IsScanning());
    EXPECT_FALSE(assets.TrashPreview());
    assets.CancelTrashPreview(preview.Unwrap());
    Complete();
    EXPECT_FALSE(assets.TrashPreview());
    EXPECT_FALSE(std::filesystem::exists(project.projectRoot / ".duct/asset-transaction.json"));
    auto next = assets.PreviewTrashFolder("Empty", sceneWorld, types);
    ASSERT_TRUE(next.IsOk());
    EXPECT_NE(preview.Unwrap(), next.Unwrap());
    Complete();
    ASSERT_TRUE(assets.TrashPreview());
    EXPECT_EQ(assets.TrashPreview()->requestId, next.Unwrap());
    EXPECT_TRUE(assets.TrashPreview()->preview);
}

TEST_F(EditorProjectAssetsTest, OpenPublishesOwnedSnapshotAtPoll) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    EXPECT_FALSE(assets.Snapshot());
    Complete();
    ASSERT_TRUE(assets.Snapshot()) << assets.Diagnostic();
    EXPECT_EQ(assets.Snapshot()->revision, 1U);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct")));
}

TEST_F(EditorProjectAssetsTest, ImportsHdrWithStableProjectIdentityAndReopensRegistration) {
    const auto external = directory->Subpath("Evening.hdr");
    {
        std::ofstream file(external, std::ios::binary);
        file << "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 2 +X 2\n";
        const std::array<unsigned char, 4> rgbe{32, 64, 128, 131};
        for (unsigned pixel = 0; pixel < 4; ++pixel)
            file.write(reinterpret_cast<const char*>(rgbe.data()), rgbe.size());
        ASSERT_TRUE(file.good());
    }
    // Use the same multithreaded path as Editor for full-resolution BC6H.
    ASSERT_TRUE(jobs.Shutdown().IsOk());
    ASSERT_TRUE(jobs.Initialize({}).IsOk());
    const auto complete = [&](auto timeout) {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        do {
            auto polled = assets.Poll();
            ASSERT_TRUE(polled.IsOk()) << FormatError(polled.GetError());
            if (!assets.IsScanning())
                return;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        } while (std::chrono::steady_clock::now() < deadline);
        FAIL() << "Timed out while waiting for HDRI publication";
    };
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    ASSERT_NO_FATAL_FAILURE(complete(std::chrono::seconds(10)));
    ASSERT_TRUE(assets.ImportSource(external, {}).IsOk());
    ASSERT_NO_FATAL_FAILURE(complete(std::chrono::minutes(10)));
    const auto stored = asset_database::LoadSourceMeta(project.contentRoot / "Evening.hdr");
    ASSERT_TRUE(stored.IsOk()) << FormatError(stored.GetError());
    const auto id = stored.Unwrap().assetId;
    ASSERT_TRUE(registry.IsRegistered(id));
    const auto path = std::string(registry.GetPath(id).Unwrap());
    ASSERT_TRUE(path.ends_with(".ductenv"));
    ASSERT_TRUE(vfs.Exists(path));
    auto decoded = resource::Traits<resource::EnvironmentResource>::LoadFromBytes(
        vfs.ReadBinary(path).Unwrap());
    ASSERT_TRUE(decoded.IsOk()) << FormatError(decoded.GetError());
    const auto record = std::ranges::find(assets.Snapshot()->catalog.assets, std::optional{id},
                                          &asset_database::CatalogRecord::assetId);
    ASSERT_NE(record, assets.Snapshot()->catalog.assets.end());
    ASSERT_TRUE(record->artifact);
    EXPECT_EQ(record->artifact->kind, resource::asset_kind_ids::kEnvironmentMap);
    EXPECT_EQ(record->inputState, asset_database::AssetInputState::Current);
    EXPECT_FALSE(record->artifact->artifactId.IsNull());

    assets.Close();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    ASSERT_NO_FATAL_FAILURE(complete(std::chrono::seconds(10)));
    ASSERT_TRUE(registry.IsRegistered(id));
    EXPECT_EQ(registry.GetPath(id).Unwrap(), path);
}

TEST_F(EditorProjectAssetsTest, UnchangedReimportRetainsBindingsAcrossReopen) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    EXPECT_EQ(registry.GetEntryCount(), 0U);
    Complete();
    auto metadata = asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf");
    ASSERT_TRUE(metadata.IsOk());
    const auto id = metadata.Unwrap().assetId;
    ASSERT_TRUE(registry.IsRegistered(id));
    const auto oldPath = std::string(registry.GetPath(id).Unwrap());
    EXPECT_TRUE(vfs.Exists(oldPath));
    ASSERT_TRUE(assets.Reimport(id).IsOk());
    Complete();
    EXPECT_EQ(oldPath, registry.GetPath(id).Unwrap());
    EXPECT_TRUE(assets.Snapshot()->reboundAssets.empty());
    auto projection = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(projection.IsOk());
    assets.Close();
    EXPECT_FALSE(registry.IsRegistered(id));
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(registry.IsRegistered(id));
    EXPECT_EQ(oldPath, registry.GetPath(id).Unwrap());
    EXPECT_TRUE(assets.Snapshot()->reboundAssets.empty());
}

TEST_F(EditorProjectAssetsTest, CloseDiscardsRegistrationAfterCompletedFilePublication) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    assets.Close();
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "mesh.gltf.ductmeta"));
    EXPECT_EQ(registry.GetEntryCount(), 0U);
    EXPECT_FALSE(assets.Snapshot());
}

TEST_F(EditorProjectAssetsTest, RefreshIntentStartsQueryAndPublishesNewSource) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    auto catalog = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(catalog.IsOk());
    AssetBrowserProductState state;
    auto projection = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    {
        std::ofstream source(project.contentRoot / "new.gltf");
        source << "source";
    }
    const std::array<asset_browser::Intent, 1> intents{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::Refresh}};
    auto dispatched =
        AssetBrowserSession{}.Apply(state, projection.Unwrap(), intents,
                                    projection.Unwrap().Capabilities(), {.assets = &assets});
    ASSERT_TRUE(dispatched.IsOk()) << dispatched.GetError().Message();
    EXPECT_TRUE(assets.IsScanning());
    EXPECT_TRUE(assets.Snapshot()->catalog.assets.empty());
    Complete();
    ASSERT_EQ(assets.Snapshot()->catalog.assets.size(), 1U);
    EXPECT_EQ(assets.Snapshot()->catalog.assets.front().sourcePath, "Content/new.gltf");
}

TEST_F(EditorProjectAssetsTest, InvalidIntentBatchDoesNotStartRefresh) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    auto catalog = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(catalog.IsOk());
    AssetBrowserProductState state;
    auto projection = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    const std::array<asset_browser::Intent, 2> intents{
        asset_browser::RequestActionIntent{.action = asset_browser::Action::Refresh},
        asset_browser::NavigateFolderIntent{.stableId = "missing"}};
    auto dispatched =
        AssetBrowserSession{}.Apply(state, projection.Unwrap(), intents,
                                    projection.Unwrap().Capabilities(), {.assets = &assets});
    EXPECT_TRUE(dispatched.IsErr());
    EXPECT_FALSE(assets.IsScanning());
    EXPECT_EQ(assets.Snapshot()->revision, 1U);
}

TEST_F(EditorProjectAssetsTest, ProjectionKeepsSourceAndArtifactFailuresDistinct) {
    asset_database::Catalog source;
    source.projectRoot = project.projectRoot;
    source.contentRoot = project.contentRoot;
    source.folders.emplace_back("");
    source.assets.push_back(
        {.sourcePath = "Content/missing.glb",
         .assetId = core::GenerateAssetIdV4(),
         .presence = asset_database::AssetSourcePresence::Missing,
         .identity = asset_database::AssetIdentityState::Valid,
         .artifactState = asset_database::AssetArtifactState::Recorded,
         .diagnostic = "Source is missing; recorded artifact remains available"});
    auto catalog = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(catalog.IsOk());
    auto projection = AssetBrowserProjection::Project(catalog.Unwrap(), {});
    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    auto moved = std::move(projection).Unwrap();
    const auto& row = moved.Model().assets.front();
    EXPECT_EQ(row.status, "Source missing");
    EXPECT_EQ(row.sourcePath, "Content/missing.glb");
    EXPECT_EQ(row.diagnostic, source.assets.front().diagnostic);
}

TEST_F(EditorProjectAssetsTest, CloseDiscardsCompletedUnpublishedResult) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
    assets.Close();
    ASSERT_TRUE(assets.Poll().IsOk());
    EXPECT_FALSE(assets.Snapshot());
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(assets.Snapshot());
    EXPECT_GT(assets.Snapshot()->sessionEpoch, 0U);
}

TEST_F(EditorProjectAssetsTest, RefreshKeepsPreviousSnapshotAliveAndAdvancesRevision) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    const auto previous = assets.Snapshot();
    ASSERT_TRUE(previous);
    {
        std::ofstream stream(project.contentRoot / "added.gltf");
        stream << "source";
    }
    ASSERT_TRUE(assets.Refresh().IsOk());
    EXPECT_EQ(assets.Snapshot(), previous);
    EXPECT_TRUE(assets.Refresh().IsErr());
    Complete();
    ASSERT_TRUE(assets.Snapshot());
    EXPECT_EQ(assets.Snapshot()->revision, 2U);
    EXPECT_EQ(assets.Snapshot()->catalog.assets.size(), 1U);
    EXPECT_TRUE(previous->catalog.assets.empty());
}

TEST_F(EditorProjectAssetsTest, FailedRefreshPreservesSuccessfulSnapshotAndDiagnostic) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    const auto previous = assets.Snapshot();
    ASSERT_TRUE(std::filesystem::remove(project.contentRoot));
    ASSERT_TRUE(assets.Refresh().IsOk());
    Complete(true);
    EXPECT_EQ(assets.Snapshot(), previous);
    EXPECT_FALSE(assets.Diagnostic().empty());
}

TEST_F(EditorProjectAssetsTest, SelectionFollowsSidecarIdentityAfterSourceMove) {
    const auto path = project.contentRoot / "one.gltf";
    {
        std::ofstream stream(path);
        stream << "source";
    }
    const asset_database::SourceMeta meta{core::GenerateAssetIdV4(), {}};
    ASSERT_TRUE(asset_database::WriteSourceMeta(path, meta).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(assets.Snapshot());
    auto before = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(before.IsOk());
    AssetBrowserProductState state;
    state.selectedAssetId = before.Unwrap().Assets().front().stableId;
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Meshes"));
    const auto moved = project.contentRoot / "Meshes/two.gltf";
    std::filesystem::rename(path, moved);
    std::filesystem::rename(asset_database::SourceMetaPathFor(path),
                            asset_database::SourceMetaPathFor(moved));
    ASSERT_TRUE(assets.Refresh().IsOk());
    Complete();
    auto after = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(after.IsOk());
    ReconcileAssetBrowserState(after.Unwrap(), state);
    EXPECT_EQ(state.selectedAssetId, before.Unwrap().Assets().front().stableId);
    EXPECT_EQ(state.currentFolderId, "content:/Meshes");
    EXPECT_TRUE(ValidateAssetBrowserProductState(after.Unwrap(), state).IsOk());
}

TEST_F(EditorProjectAssetsTest, DomainSnapshotSurvivesFrameCompletionAndAbort) {
    project.id = core::GenerateProjectIdV4();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness resources;
    auto mounted = resources.Initialize();
    ASSERT_TRUE(mounted.IsOk()) << mounted.GetError().Message();
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld{world};
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    DomainSession domain;
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const auto snapshot = domain.ProjectAssets().Snapshot();
    ASSERT_TRUE(snapshot) << domain.ProjectAssets().Diagnostic();
    ASSERT_TRUE(domain.EndFrame().IsOk());
    EXPECT_EQ(domain.ProjectAssets().Snapshot(), snapshot);
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.AbortFrame().IsOk());
    EXPECT_EQ(domain.ProjectAssets().Snapshot(), snapshot);
    domain.Shutdown();
}

TEST_F(EditorProjectAssetsTest, RefreshPreservesValidForwardNavigation) {
    asset_database::Catalog data;
    data.contentRoot = project.contentRoot;
    data.projectRoot = project.projectRoot;
    data.folders = {"", "Meshes", "Textures"};
    auto catalog = AssetBrowserCatalog::FromCatalog(data);
    ASSERT_TRUE(catalog.IsOk());
    AssetBrowserProductState state;
    state.currentFolderId = "content:/Meshes";
    state.history = {"content:/", state.currentFolderId, "content:/Textures"};
    state.historyIndex = 1;
    ReconcileAssetBrowserState(catalog.Unwrap(), state);
    EXPECT_EQ(state.historyIndex, 1U);
    EXPECT_EQ(state.history.size(), 3U);
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projected.IsOk());
    EXPECT_TRUE(projected.Unwrap().Model().canNavigateForward);
}

TEST_F(EditorProjectAssetsTest, RemovedFolderReturnsToExistingAncestorAndPrunesHistory) {
    asset_database::Catalog data;
    data.contentRoot = project.contentRoot;
    data.projectRoot = project.projectRoot;
    data.folders = {"", "Meshes"};
    auto catalog = AssetBrowserCatalog::FromCatalog(data);
    ASSERT_TRUE(catalog.IsOk());
    AssetBrowserProductState state;
    state.currentFolderId = "content:/Meshes/Removed";
    state.history = {"content:/", "content:/Meshes", state.currentFolderId};
    state.historyIndex = 2;
    state.collapsedFolderIds.insert(state.currentFolderId);
    ReconcileAssetBrowserState(catalog.Unwrap(), state);
    EXPECT_EQ(state.currentFolderId, "content:/Meshes");
    EXPECT_EQ(state.history.size(), 2U);
    EXPECT_TRUE(state.collapsedFolderIds.empty());
    EXPECT_TRUE(ValidateAssetBrowserProductState(catalog.Unwrap(), state).IsOk());
}

TEST_F(EditorProjectAssetsTest, MissingSourceKeepsPublishedRuntimeArtifactAvailableOnReopen) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    const auto path = std::string(registry.GetPath(id).Unwrap());
    assets.Close();
    ASSERT_TRUE(std::filesystem::remove(project.contentRoot / "mesh.gltf"));
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(registry.IsRegistered(id));
    EXPECT_EQ(registry.GetPath(id).Unwrap(), path);
    resource::Registry resources(vfs);
    const AssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    EXPECT_TRUE(assets.PrepareMeshPlacement(payload, resources).IsErr());
}

TEST_F(EditorProjectAssetsTest, RegisterAuthoredSourceWritesSidecarAndKeepsAssetId) {
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    ecs::World world;
    scene::World sceneWorld(world);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    const auto scenePath = project.contentRoot / "Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk()) << assets.Diagnostic();
    const auto sidecar = asset_database::SourceMetaPathFor(scenePath);
    EXPECT_TRUE(std::filesystem::exists(sidecar));
    Complete();
    EXPECT_FALSE(std::filesystem::exists(asset_database::PathForProject(project.projectRoot)));
    auto meta = asset_database::LoadSourceMeta(scenePath);
    ASSERT_TRUE(meta.IsOk()) << meta.GetError().Message();
    EXPECT_FALSE(meta.Unwrap().assetId.IsNull());
    EXPECT_TRUE(meta.Unwrap().subassets.empty());
    EXPECT_FALSE(meta.Unwrap().imported.has_value());
    const auto id = meta.Unwrap().assetId;
    const auto record = std::ranges::find_if(
        assets.Snapshot()->catalog.assets, [&](const auto& asset) { return asset.assetId == id; });
    ASSERT_NE(record, assets.Snapshot()->catalog.assets.end());
    EXPECT_EQ(record->identity, asset_database::AssetIdentityState::Valid);
    EXPECT_TRUE(record->nativeAuthoredSource);
    EXPECT_EQ(record->artifactState, asset_database::AssetArtifactState::NotApplicable);
    auto projection = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    EXPECT_TRUE(std::ranges::any_of(projection.Unwrap().Assets(), [](const auto& asset) {
        return asset.label == "Main" && asset.type == "Scene" && asset.status.empty();
    }));
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    EXPECT_FALSE(assets.IsScanning());
    auto again = asset_database::LoadSourceMeta(scenePath);
    ASSERT_TRUE(again.IsOk());
    EXPECT_EQ(again.Unwrap().assetId, id);
    assets.Close();
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    auto reopened = asset_database::LoadSourceMeta(scenePath);
    ASSERT_TRUE(reopened.IsOk());
    EXPECT_EQ(reopened.Unwrap().assetId, id);
    EXPECT_FALSE(reopened.Unwrap().imported.has_value());
}

TEST_F(EditorProjectAssetsTest, RegisterAuthoredSourceScanningDoesNotCreateSidecar) {
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    ecs::World world;
    scene::World sceneWorld(world);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    const auto scenePath = project.contentRoot / "Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(assets.CreateFolder("Busy").IsOk());
    EXPECT_TRUE(assets.IsScanning());
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsErr());
    EXPECT_FALSE(std::filesystem::exists(asset_database::SourceMetaPathFor(scenePath)));
    Complete();
}

TEST_F(EditorProjectAssetsTest, ScanningProjectRejectsSceneSaveWithoutClearingDirty) {
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    ecs::World world;
    scene::World sceneWorld(world);
    editor_framework::CommandStack commandStack;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(assets.CreateFolder("Busy").IsOk());
    EXPECT_TRUE(assets.IsScanning());
    const auto scenePath = project.contentRoot / "Main.ductscene";
    auto document = SceneDocument::Create(
        SceneDocumentSource::ProjectSceneFile(scenePath, "Main.ductscene"), sceneWorld, serializer,
        commandStack, project.contentRoot, 0, true, project.projectRoot, &assets);
    ASSERT_TRUE(document.IsOk());
    auto saved = document.Unwrap()->Save();
    EXPECT_TRUE(saved.IsErr());
    EXPECT_TRUE(document.Unwrap()->IsDirty());
    EXPECT_FALSE(std::filesystem::exists(scenePath));
    Complete();
}

TEST_F(EditorProjectAssetsTest, SaveActiveSceneRegistersNativeSource) {
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    ecs::World world;
    scene::World sceneWorld(world);
    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    SceneInteractionSession interaction;
    SelectionController selectionController;
    SceneEditCoordinator sceneEdit(editContext, interaction, selectionController);
    editor_framework::DocumentRegistry documents;
    SceneBinding binding;
    ProjectSession projectSession;
    projectSession.project = project;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    const auto scenePath = project.contentRoot / "Scenes" / "Main.ductscene";
    auto document = SceneDocument::Create(
        SceneDocumentSource::ProjectSceneFile(scenePath, "Scenes/Main.ductscene"), sceneWorld,
        serializer, editContext.commandStack, project.contentRoot, 0, true, project.projectRoot,
        &assets);
    ASSERT_TRUE(document.IsOk()) << document.GetError().Message();
    auto handle = documents.Register(std::move(document).Unwrap());
    ASSERT_TRUE(handle.IsOk()) << handle.GetError().Message();
    documents.SetActiveDocument(handle.Unwrap());
    auto* sceneDocument = dynamic_cast<SceneDocument*>(documents.GetActiveDocument());
    ASSERT_NE(sceneDocument, nullptr);
    SceneDocumentController controller(SceneDocumentControllerDesc{
        .documents = &documents,
        .sceneWorld = &sceneWorld,
        .serializer = &serializer,
        .commandStack = &editContext.commandStack,
        .sceneEdit = &sceneEdit,
        .binding = &binding,
        .projectSession = &projectSession,
        .projectAssets = &assets,
    });
    auto saved = controller.SaveActiveScene();
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap(), SaveSceneDocumentStatus::Saved);
    EXPECT_TRUE(std::filesystem::exists(scenePath));
    auto meta = asset_database::LoadSourceMeta(scenePath);
    ASSERT_TRUE(meta.IsOk()) << meta.GetError().Message();
    EXPECT_FALSE(meta.Unwrap().assetId.IsNull());
    EXPECT_FALSE(meta.Unwrap().imported.has_value());
    EXPECT_EQ(sceneDocument->Source().sourceAssetId, meta.Unwrap().assetId);
    EXPECT_FALSE(sceneDocument->IsDirty());
    Complete();
}

TEST_F(EditorProjectAssetsTest, ReimportRejectsUnknownAssetId) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    auto missing = assets.Reimport(core::GenerateAssetIdV4());
    ASSERT_TRUE(missing.IsErr());
    EXPECT_EQ(missing.GetError().Message(), "Asset operation asset is no longer present");
}

TEST_F(EditorProjectAssetsTest, ReimportFollowsSubassetIdentityToSource) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto sourceId =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    const auto child =
        std::ranges::find_if(assets.Snapshot()->catalog.assets, [&](const auto& record) {
            return record.sourceAssetId == sourceId && record.assetId &&
                   *record.assetId != sourceId;
        });
    ASSERT_NE(child, assets.Snapshot()->catalog.assets.end());
    ASSERT_TRUE(assets.Reimport(*child->assetId).IsOk());
    Complete();
}

TEST_F(EditorProjectAssetsTest, ExternalMultiFileImportCreatesOneSourceFolder) {
    WriteMeshSource();
    auto external = tests::TempDir::Create("external_model_package");
    ASSERT_TRUE(external.IsOk()) << external.GetError().Message();
    for (const auto* name : {"mesh.gltf", "mesh.bin"}) {
        std::filesystem::rename(project.contentRoot / name, external.Unwrap().Path() / name);
    }
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(external.Unwrap().Subpath("mesh.gltf"), {}).IsOk());
    Complete();
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "mesh/mesh.gltf"));
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "mesh/mesh.bin"));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "mesh.gltf"));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "mesh.bin"));
}

TEST_F(EditorProjectAssetsTest, AttachmentsAreAbsentFromContentSearchAndSourceTree) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    auto catalog = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState state;
    auto projected = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& model = projected.Unwrap().Model();
    const auto content = asset_browser::ProjectAssets(model);
    const auto tree = asset_browser::ProjectSourceTreeAssets(model, state.currentFolderId);
    ASSERT_FALSE(content.empty());
    ASSERT_FALSE(tree.empty());
    for (const auto index : content) {
        EXPECT_NE(model.assets[index].sourcePath, "Content/mesh.bin");
    }
    for (const auto index : tree) {
        EXPECT_NE(model.assets[index].sourcePath, "Content/mesh.bin");
    }
    state.search = "mesh.bin";
    auto searched = AssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(searched.IsOk()) << searched.GetError().Message();
    EXPECT_TRUE(asset_browser::ProjectAssets(searched.Unwrap().Model()).empty());
    const auto& searchedModel = searched.Unwrap().Model();
    for (const auto index :
         asset_browser::ProjectSourceTreeAssets(searchedModel, state.currentFolderId)) {
        EXPECT_NE(searchedModel.assets[index].sourcePath, "Content/mesh.bin");
    }
}

TEST_F(EditorProjectAssetsTest, ImportCompletionPublishesFeedbackAndLogsExactlyOnce) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    AssetBrowserSession session;
    AssetBrowserProductState state;
    const auto sequence = log::SnapshotRecentEntries().nextSequence - 1;
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    ASSERT_TRUE(session.Poll(state, assets).IsOk());
    Complete();
    for (int frame = 0; frame < 8; ++frame) {
        ASSERT_TRUE(session.Poll(state, assets).IsOk());
    }
    EXPECT_EQ(session.Feedback(), "Asset import published.");
    const auto delta = log::ReadRecentDelta(sequence);
    std::size_t entries = 0;
    for (const auto& entry : delta.entries) {
        if (entry.entry.category == "AssetBrowser") {
            ++entries;
            EXPECT_EQ(entry.entry.level, log::Level::Info);
            EXPECT_EQ(entry.entry.message, session.Feedback());
        }
    }
    EXPECT_EQ(entries, 1U);
}

TEST_F(EditorProjectAssetsTest, ImportWarningsReachOutputLogWithoutFillingTheStatusBar) {
    WriteMeshSource();
    auto source = project.contentRoot / "mesh.gltf";
    ASSERT_TRUE(io::WriteTextFileAtomic(source, R"({
        "asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0},
                                  {"attributes":{"POSITION":0},"indices":1,"material":1}]}],
        "buffers":[{"uri":"mesh.bin","byteLength":48}],
        "bufferViews":[{"buffer":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
                     {"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"}],
        "images":[{"uri":"normal.tga"}],"textures":[{"source":0}],
        "materials":[{"name":"First","normalTexture":{"index":0}},
                     {"name":"Second","normalTexture":{"index":0}}]})")
                    .IsOk());
    std::array<std::byte, 18 + 4 * 4 * 3> image{};
    image[2] = std::byte{2}; // Uncompressed BGR, (128, 128, 0) has negative tangent-space Z.
    image[12] = image[14] = std::byte{4};
    image[16] = std::byte{24};
    for (std::size_t i = 18; i < image.size(); i += 3)
        image[i + 1] = image[i + 2] = std::byte{128};
    ASSERT_TRUE(io::WriteBinaryFileAtomic(project.contentRoot / "normal.tga", image).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    AssetBrowserSession session;
    AssetBrowserProductState state;
    const auto sequence = log::SnapshotRecentEntries().nextSequence - 1;
    ASSERT_TRUE(assets.ImportSource(source, {}).IsOk());
    Complete();
    for (int frame = 0; frame < 2; ++frame)
        ASSERT_TRUE(session.Poll(state, assets).IsOk());
    EXPECT_EQ(session.Feedback(), "Asset import published (2 warnings).");
    std::vector<std::string> details;
    for (const auto& entry : log::ReadRecentDelta(sequence).entries) {
        if (entry.entry.category == "AssetBrowser") {
            EXPECT_EQ(entry.entry.level, log::Level::Warn);
            details.push_back(entry.entry.message);
        }
    }
    ASSERT_EQ(details.size(), 2U);
    EXPECT_TRUE(details[0].starts_with("Material slot 0 normal: negative Z texels=16"));
    EXPECT_TRUE(details[1].starts_with("Material slot 1 normal: negative Z texels=16"));
}

TEST_F(EditorProjectAssetsTest, FailedOperationLogsOneWarningWhenItsReceiptIsReceived) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Exists"));
    AssetBrowserSession session;
    AssetBrowserProductState state;
    const auto sequence = log::SnapshotRecentEntries().nextSequence - 1;
    ASSERT_TRUE(assets.CreateFolder("Exists").IsOk());
    Complete(true);
    for (int frame = 0; frame < 8; ++frame) {
        ASSERT_TRUE(session.Poll(state, assets).IsOk());
    }
    EXPECT_FALSE(session.Feedback().empty());
    const auto delta = log::ReadRecentDelta(sequence);
    std::size_t entries = 0;
    for (const auto& entry : delta.entries) {
        if (entry.entry.category == "AssetBrowser") {
            ++entries;
            EXPECT_EQ(entry.entry.level, log::Level::Warn);
        }
    }
    EXPECT_EQ(entries, 1U);
}

TEST_F(EditorProjectAssetsTest, AuthoredPublicationWithoutFeedbackKeepsOutputLogUsable) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    AssetBrowserSession session;
    AssetBrowserProductState state;
    OutputLogStore output;
    OutputLogUiState outputState;
    ASSERT_TRUE(output.Sync(outputState, true).IsOk());
    const auto sequence = log::SnapshotRecentEntries().nextSequence - 1;
    assets.NotifyAuthoredSourceCommitted({});
    Complete();
    ASSERT_TRUE(assets.OperationReceipt().terminal);
    EXPECT_EQ(assets.OperationReceipt().commitState, AssetCommitState::Committed);
    EXPECT_EQ(assets.OperationReceipt().catalogState, AssetCatalogState::Published);
    for (int frame = 0; frame < 8; ++frame) {
        ASSERT_TRUE(session.Poll(state, assets).IsOk());
        auto synced = output.Sync(outputState, true);
        ASSERT_TRUE(synced.IsOk()) << synced.GetError().Message();
    }
    for (const auto& entry : log::ReadRecentDelta(sequence).entries)
        EXPECT_FALSE(entry.entry.message.empty()) << entry.entry.category;
}

} // namespace duct::editor
