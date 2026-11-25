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
namespace {

class EditorProjectAssetsTest : public testing::Test {
  protected:
    void SetUp() override {
        auto created = tests::TempDir::Create("editor_project_assets");
        ASSERT_TRUE(created.IsOk());
        directory.emplace(std::move(created).Unwrap());
        project.id = core::GenerateProjectIdV4();
        project.projectRoot = directory->Path();
        project.contentRoot = directory->Subpath("Content");
        ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
        ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    }
    void TearDown() override {
        assets.Close();
        auto shutdown = jobs.Shutdown();
        ASSERT_TRUE(shutdown.IsOk()) << shutdown.GetError().Message();
    }
    void Complete(bool expectFailure = false) {
        auto pumped = jobs.PumpMainThreadJobs();
        ASSERT_TRUE(pumped.IsOk()) << pumped.GetError().Message();
        auto completed = assets.Poll();
        if (expectFailure) {
            ASSERT_TRUE(completed.IsErr());
        } else {
            ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
        }
        ASSERT_FALSE(assets.IsScanning());
    }
    void WriteMeshSource(const std::filesystem::path& contentFolder = {}) {
        const auto sourceDirectory = project.contentRoot / contentFolder;
        if (!contentFolder.empty()) {
            ASSERT_TRUE(std::filesystem::create_directories(sourceDirectory));
        }
        const auto source = sourceDirectory / "mesh.gltf";
        ASSERT_TRUE(
            io::WriteTextFileAtomic(
                source,
                R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
                "meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],
                "buffers":[{"uri":"mesh.bin","byteLength":48}],
                "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12}],
                "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
                             {"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"}],
                "materials":[{"name":"Surface"}]})")
                .IsOk());
        std::array<std::byte, 48> bytes{};
        const float one = 1.0F;
        std::memcpy(bytes.data() + 12, &one, 4);
        std::memcpy(bytes.data() + 32, &one, 4);
        bytes[40] = std::byte{1};
        bytes[44] = std::byte{2};
        ASSERT_TRUE(io::WriteBinaryFileAtomic(sourceDirectory / "mesh.bin", bytes).IsOk());
    }
    void WriteTwoMaterialMeshSource() {
        const auto source = project.contentRoot / "two_material.gltf";
        ASSERT_TRUE(
            io::WriteTextFileAtomic(
                source,
                R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
                "meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0},{"attributes":{"POSITION":0},"indices":1,"material":1}]}],
                "buffers":[{"uri":"two_material.bin","byteLength":48}],
                "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12}],
                "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
                             {"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"}],
                "materials":[{"name":"First"},{"name":"Second"}]})")
                .IsOk());
        std::array<std::byte, 48> bytes{};
        const float one = 1.0F;
        std::memcpy(bytes.data() + 12, &one, 4);
        std::memcpy(bytes.data() + 32, &one, 4);
        bytes[40] = std::byte{1};
        bytes[44] = std::byte{2};
        ASSERT_TRUE(
            io::WriteBinaryFileAtomic(project.contentRoot / "two_material.bin", bytes).IsOk());
    }
    std::optional<tests::TempDir> directory;
    config::Project project;
    jobs::JobSystem jobs;
    io::VFS vfs;
    resource::AssetRegistry registry;
    ProjectAssets assets;
};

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

} // namespace
TEST_F(EditorProjectAssetsTest, FolderCreationPublishesOnlyAtPollAndPreservesSnapshotOnConflict) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    const auto previous = assets.Snapshot();
    ASSERT_TRUE(assets.CreateFolder("Meshes").IsOk());
    EXPECT_EQ(assets.Snapshot(), previous);
    Complete();
    EXPECT_NE(std::ranges::find(assets.Snapshot()->catalog.folders, "Meshes"),
              assets.Snapshot()->catalog.folders.end());
    const auto created = assets.Snapshot();
    ASSERT_TRUE(assets.CreateFolder("Meshes").IsOk());
    Complete(true);
    EXPECT_EQ(assets.Snapshot(), created);
    EXPECT_FALSE(assets.Diagnostic().empty());
    EXPECT_TRUE(assets.CreateFolder("../Outside").IsErr());
}

TEST_F(EditorProjectAssetsTest, RenameFolderUpdatesLocatorsAndKeepsIdentity) {
    WriteMeshSource("Meshes");
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "Meshes/mesh.gltf", {}).IsOk());
    Complete();
    auto metadata = asset_database::LoadSourceMeta(project.contentRoot / "Meshes/mesh.gltf");
    ASSERT_TRUE(metadata.IsOk());
    const auto id = metadata.Unwrap().assetId;
    ASSERT_TRUE(io::WriteTextFileAtomic(project.contentRoot / "Meshes/notes.txt", "loose").IsOk());
    ASSERT_TRUE(assets.RenameFolder("Meshes", "Models").IsOk());
    Complete();
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Meshes"));
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Models/mesh.gltf"));
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Models/mesh.gltf.ductmeta"));
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Models/mesh.bin"));
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Models/notes.txt"));
    auto after = asset_database::LoadSourceMeta(project.contentRoot / "Models/mesh.gltf");
    ASSERT_TRUE(after.IsOk());
    EXPECT_EQ(after.Unwrap().assetId, id);
    EXPECT_EQ(after.Unwrap().subassets, metadata.Unwrap().subassets);
    EXPECT_TRUE(std::ranges::any_of(assets.Snapshot()->catalog.assets, [&](const auto& record) {
        return record.assetId == id && record.sourcePath == "Content/Models/mesh.gltf";
    }));
    EXPECT_NE(assets.Diagnostic().find("unregistered files moved"), std::string::npos);
}

TEST_F(EditorProjectAssetsTest, RenameFolderCollisionLeavesDiskUnchanged) {
    WriteMeshSource("Meshes");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Models"));
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    auto imported = assets.ImportSource(project.contentRoot / "Meshes/mesh.gltf", {});
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    Complete();
    const auto previous = assets.Snapshot();
    ASSERT_TRUE(assets.RenameFolder("Meshes", "Models").IsOk());
    Complete(true);
    EXPECT_EQ(assets.Snapshot(), previous);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Meshes/mesh.gltf"));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Models/mesh.gltf"));
    EXPECT_FALSE(assets.Diagnostic().empty());
}

TEST_F(EditorProjectAssetsTest, RenameFolderRejectsContentRootAndIllegalNames) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    EXPECT_TRUE(assets.RenameFolder({}, "Models").IsErr());
    EXPECT_TRUE(assets.RenameFolder("Meshes", "").IsErr());
    EXPECT_TRUE(assets.RenameFolder("Meshes", ".").IsErr());
    EXPECT_TRUE(assets.RenameFolder("Meshes", "..").IsErr());
    EXPECT_TRUE(assets.RenameFolder("Meshes", "a/b").IsErr());
    EXPECT_TRUE(assets.RenameFolder("Meshes", "a\\b").IsErr());
    EXPECT_FALSE(assets.IsScanning());
}

TEST_F(EditorProjectAssetsTest, RenameFolderInterruptedJournalRecoversOnOpen) {
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Meshes"));
    ASSERT_TRUE(io::WriteTextFileAtomic(project.contentRoot / "Meshes/keep.txt", "keep").IsOk());
    auto acquired = asset_database::WriteSession::Begin(project.projectRoot);
    ASSERT_TRUE(acquired.IsOk()) << acquired.GetError().Message();
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    std::vector<std::byte> keep{std::byte{'k'}, std::byte{'e'}, std::byte{'e'}, std::byte{'p'}};
    const auto hash = core::FormatSha256Hex(core::Sha256(keep));
    ASSERT_TRUE(io::WriteTextFileAtomic(staging / "before/1", "keep").IsOk());
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Models"));
    ASSERT_TRUE(io::WriteTextFileAtomic(project.contentRoot / "Models/keep.txt", "keep").IsOk());
    ASSERT_TRUE(std::filesystem::remove(project.contentRoot / "Meshes/keep.txt"));
    const auto journal =
        std::string(R"({"schemaVersion":2,"operation":")") + staging.filename().string() +
        R"(","committed":false,"files":[{"path":"Content/Models/keep.txt","beforeHash":"","afterHash":")" +
        hash + R"("},{"path":"Content/Meshes/keep.txt","beforeHash":")" + hash +
        R"(","afterHash":""}],"newDirectories":["Content/Models"],"directories":["Content/Models"]})";
    ASSERT_TRUE(
        io::WriteTextFileAtomic(project.projectRoot / ".duct/asset-transaction.json", journal)
            .IsOk());
    writer.reset();
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    std::ifstream restored(project.contentRoot / "Meshes/keep.txt", std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(restored),
                           std::istreambuf_iterator<char>()};
    EXPECT_EQ(text, "keep");
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Models"));
    EXPECT_FALSE(std::filesystem::exists(project.projectRoot / ".duct/asset-transaction.json"));
}

TEST_F(EditorProjectAssetsTest, MoveRepublishesIdentityLocationAndRetainsRuntimeBinding) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    auto metadata = asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf");
    ASSERT_TRUE(metadata.IsOk());
    const auto id = metadata.Unwrap().assetId;
    const auto oldPath = std::string(registry.GetPath(id).Unwrap());
    ASSERT_TRUE(assets.Move(id, "Models/renamed.gltf").IsOk());
    Complete();
    const auto& catalog = assets.Snapshot()->catalog;
    EXPECT_TRUE(std::ranges::any_of(catalog.assets, [&](const auto& record) {
        return record.assetId == id && record.sourcePath == "Content/Models/renamed.gltf";
    }));
    EXPECT_EQ(oldPath, registry.GetPath(id).Unwrap());
    EXPECT_TRUE(assets.Snapshot()->reboundAssets.empty());
}

TEST_F(EditorProjectAssetsTest, TrashAndRestorePublishIdentityStatesAndKeepArtifacts) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    auto meta = asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf");
    ASSERT_TRUE(meta.IsOk());
    const auto id = meta.Unwrap().assetId;
    const auto stableId = id;
    const auto artifactPath = std::string(registry.GetPath(id).Unwrap());
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    ASSERT_TRUE(assets.Trash(stableId, sceneWorld, types).IsOk());
    EXPECT_TRUE(assets.IsSceneMutationBlocked());
    Complete();
    EXPECT_FALSE(assets.IsSceneMutationBlocked());
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "mesh.gltf"));
    EXPECT_TRUE(vfs.Exists(artifactPath));
    EXPECT_TRUE(std::ranges::any_of(assets.Snapshot()->catalog.assets, [&](const auto& record) {
        return record.assetId == id &&
               record.presence == asset_database::AssetSourcePresence::Trashed;
    }));
    ASSERT_TRUE(assets.Restore(stableId).IsOk());
    Complete();
    auto restored = asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf");
    ASSERT_TRUE(restored.IsOk());
    EXPECT_EQ(restored.Unwrap().assetId, id);
    EXPECT_EQ(restored.Unwrap().subassets, meta.Unwrap().subassets);
    EXPECT_EQ(registry.GetPath(id).Unwrap(), artifactPath);
}

TEST_F(EditorProjectAssetsTest, OpenAndSavedSceneReferencesPreventTrash) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    auto meta = asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf");
    ASSERT_TRUE(meta.IsOk());
    const auto id = meta.Unwrap().assetId;
    const auto stableId = id;
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    auto mesh = world.AddComponent<scene::MeshRenderer>(entity.Unwrap());
    ASSERT_TRUE(mesh.IsOk());
    mesh.Unwrap().get().meshRef.assetId = id;
    ASSERT_TRUE(assets.Trash(stableId, sceneWorld, types).IsOk());
    Complete(true);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "mesh.gltf"));
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(project.contentRoot / "Saved.ductscene", bytes.Unwrap()).IsOk());
    ecs::World empty;
    scene::World emptyScene(empty);
    ASSERT_TRUE(assets.Trash(stableId, emptyScene, types).IsOk());
    Complete(true);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "mesh.gltf"));
    EXPECT_FALSE(assets.IsSceneMutationBlocked());
}

TEST_F(EditorProjectAssetsTest, MeshPlacementFollowsContentReimportWithoutReopen) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    const AssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    resource::Registry resources(vfs);
    auto prepared = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    EXPECT_EQ(prepared.Unwrap().meshId, id);
    ASSERT_EQ(prepared.Unwrap().materialIds.size(), 1U);
    EXPECT_FALSE(prepared.Unwrap().materialIds.front().IsNull());
    auto stale = payload;
    ++stale.sessionEpoch;
    EXPECT_TRUE(assets.PrepareMeshPlacement(stale, resources).IsErr());
    stale = payload;
    stale.projectId = core::GenerateProjectIdV4();
    EXPECT_TRUE(assets.PrepareMeshPlacement(stale, resources).IsErr());
    const auto boundPath = std::string(registry.GetPath(id).Unwrap());
    ASSERT_TRUE(assets.Reimport(id).IsOk());
    Complete();
    EXPECT_TRUE(assets.Snapshot()->reboundAssets.empty());
    auto retained = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(retained.IsOk()) << retained.GetError().Message();
    EXPECT_EQ(retained.Unwrap().meshId, id);
    EXPECT_EQ(boundPath, registry.GetPath(id).Unwrap());
    {
        std::ofstream changed(project.contentRoot / "mesh.gltf", std::ios::app);
        changed << '\n';
        ASSERT_TRUE(changed.good());
    }
    ASSERT_TRUE(assets.Reimport(id).IsOk());
    Complete();
    EXPECT_NE(boundPath, std::string(registry.GetPath(id).Unwrap()));
    EXPECT_NE(std::ranges::find(assets.Snapshot()->reboundAssets, id),
              assets.Snapshot()->reboundAssets.end());
    auto refreshed = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(refreshed.IsOk()) << refreshed.GetError().Message();
    assets.Close();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    EXPECT_TRUE(assets.PrepareMeshPlacement(payload, resources).IsErr());
    const AssetDragPayload reopened{project.id, assets.Snapshot()->sessionEpoch, id};
    auto current = assets.PrepareMeshPlacement(reopened, resources);
    ASSERT_TRUE(current.IsOk()) << current.GetError().Message();
    ASSERT_TRUE(io::WriteTextFileAtomic(project.contentRoot / "mesh.gltf", "changed").IsOk());
    EXPECT_TRUE(assets.PrepareMeshPlacement(reopened, resources).IsErr());
}

TEST_F(EditorProjectAssetsTest, ContentReimportRefreshesSceneAndPlacementResources) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    assets.Close();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness resources;
    ASSERT_TRUE(resources.Initialize().IsOk());
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    DomainSession domain;
    ASSERT_TRUE(domain.Initialize(engine).IsOk());
    ASSERT_TRUE(domain.ProjectAssets().Snapshot());
    const AssetDragPayload payload{project.id, domain.ProjectAssets().Snapshot()->sessionEpoch, id};
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.PlaceAsset(payload, {2.0F, 0.0F, 3.0F}).IsOk());
    const auto entity = *domain.EditContext().selection.primary;
    const auto* renderer = world.TryGetComponent<scene::MeshRenderer>(entity);
    ASSERT_NE(renderer, nullptr);
    auto oldMesh = duct::scene_renderer::FindLoadedResourceRef(
        renderer->meshRef, *engine.assetRegistry, *engine.resourceRegistry);
    ASSERT_TRUE(oldMesh.IsOk()) << oldMesh.GetError().Message();
    const auto oldMeshHandle = oldMesh.Unwrap();
    auto oldMeshResource = engine.resourceRegistry->Get(oldMeshHandle);
    ASSERT_TRUE(oldMeshResource.IsOk());
    EXPECT_EQ(oldMeshResource.Unwrap().get().GetVertexCount(), 3U);
    auto oldMaterial = duct::scene_renderer::FindLoadedResourceRef(
        renderer->materials.front(), *engine.assetRegistry, *engine.resourceRegistry);
    ASSERT_TRUE(oldMaterial.IsOk()) << oldMaterial.GetError().Message();
    const auto oldMaterialHandle = oldMaterial.Unwrap();
    const auto unloadedBefore = engine.resourceRegistry->GetUnloadedCount();
    ASSERT_TRUE(domain.EndFrame().IsOk());

    ASSERT_TRUE(
        io::WriteTextFileAtomic(
            project.contentRoot / "mesh.gltf",
            R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
            "meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],
            "buffers":[{"uri":"mesh.bin","byteLength":72}],
            "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":24}],
            "accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3"},
                         {"bufferView":1,"componentType":5125,"count":6,"type":"SCALAR"}],
            "materials":[{"name":"Surface"}]})")
            .IsOk());
    constexpr std::array<float, 12> positions{0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0};
    // A quad with consistent winding, sharing the diagonal between vertices 1 and 2.
    constexpr std::array<std::uint32_t, 6> indices{0, 1, 2, 1, 3, 2};
    std::array<std::byte, sizeof(positions) + sizeof(indices)> bytes{};
    std::memcpy(bytes.data(), positions.data(), sizeof(positions));
    std::memcpy(bytes.data() + sizeof(positions), indices.data(), sizeof(indices));
    ASSERT_TRUE(io::WriteBinaryFileAtomic(project.contentRoot / "mesh.bin", bytes).IsOk());

    ASSERT_TRUE(domain.ProjectAssets().Reimport(id).IsOk());
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_FALSE(engine.resourceRegistry->IsValid(oldMeshHandle));
    EXPECT_FALSE(engine.resourceRegistry->IsValid(oldMaterialHandle));
    const auto* refreshed = world.TryGetComponent<scene::MeshRenderer>(entity);
    ASSERT_NE(refreshed, nullptr);
    auto newMesh = duct::scene_renderer::FindLoadedResourceRef(
        refreshed->meshRef, *engine.assetRegistry, *engine.resourceRegistry);
    ASSERT_TRUE(newMesh.IsOk()) << newMesh.GetError().Message();
    const auto newMeshHandle = newMesh.Unwrap();
    EXPECT_NE(newMeshHandle, oldMeshHandle);
    auto newMeshResource = engine.resourceRegistry->Get(newMeshHandle);
    ASSERT_TRUE(newMeshResource.IsOk());
    // Verify the new indexed geometry, independently of vertex splitting for UV seams.
    const auto& mesh = newMeshResource.Unwrap().get();
    const auto vertices = mesh.GetVertices();
    const auto reimportedIndices = mesh.GetIndices();
    ASSERT_EQ(reimportedIndices.size(), indices.size());
    for (std::size_t corner = 0; corner < indices.size(); ++corner) {
        SCOPED_TRACE(corner);
        const auto index = reimportedIndices[corner];
        ASSERT_LT(index, vertices.size());
        const auto& position = vertices[index].position;
        const auto source = indices[corner] * 3;
        EXPECT_FLOAT_EQ(position.x, positions[source]);
        EXPECT_FLOAT_EQ(position.y, positions[source + 1]);
        EXPECT_FLOAT_EQ(position.z, positions[source + 2]);
    }
    auto newMaterial = duct::scene_renderer::FindLoadedResourceRef(
        refreshed->materials.front(), *engine.assetRegistry, *engine.resourceRegistry);
    ASSERT_TRUE(newMaterial.IsOk()) << newMaterial.GetError().Message();
    EXPECT_NE(newMaterial.Unwrap(), oldMaterialHandle);
    EXPECT_GT(engine.resourceRegistry->GetUnloadedCount(), unloadedBefore);
    ASSERT_TRUE(domain.PlaceAsset(payload, {0.0F, 0.0F, 0.0F}).IsOk());
}

TEST_F(EditorProjectAssetsTest, PlacedMeshUndoRedoSaveAndStartupReopenKeepPersistentReferences) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    assets.Close();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness resources;
    ASSERT_TRUE(resources.Initialize().IsOk());
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    DomainSession domain;
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    ASSERT_TRUE(resources.assets.IsRegistered(id));
    ASSERT_TRUE(domain.ProjectAssets().Snapshot());
    const AssetDragPayload payload{project.id, domain.ProjectAssets().Snapshot()->sessionEpoch, id};
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    auto placed = domain.PlaceAsset(payload, {2.0F, 0.0F, 3.0F});
    ASSERT_TRUE(placed.IsOk()) << placed.GetError().Message();
    ASSERT_TRUE(domain.EditContext().selection.primary);
    const auto entity = *domain.EditContext().selection.primary;
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId);
    const auto* renderer = world.TryGetComponent<scene::MeshRenderer>(entity);
    ASSERT_NE(renderer, nullptr);
    EXPECT_EQ(renderer->meshRef.assetId, id);
    const auto materialId = renderer->materials.front().assetId;
    auto* document = domain.Documents().GetActiveDocument();
    ASSERT_NE(document, nullptr);
    ASSERT_TRUE(document->CommandStack().Undo(document->CommandContext()).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(*sceneId));
    // The entity is gone but the session placement lease still holds the references;
    // the render borrow path must resolve mesh and material after the delete.
    resource::Ref<resource::MeshResource> meshBorrow;
    meshBorrow.assetId = id;
    auto borrowedMesh =
        scene_renderer::FindLoadedResourceRef(meshBorrow, resources.assets, resources.resources);
    ASSERT_TRUE(borrowedMesh.IsOk()) << borrowedMesh.GetError().Message();
    EXPECT_TRUE(resources.resources.IsValid(borrowedMesh.Unwrap()));
    resource::Ref<resource::MaterialResource> materialBorrow;
    materialBorrow.assetId = materialId;
    auto borrowedMaterial = scene_renderer::FindLoadedResourceRef(materialBorrow, resources.assets,
                                                                  resources.resources);
    ASSERT_TRUE(borrowedMaterial.IsOk()) << borrowedMaterial.GetError().Message();
    ASSERT_TRUE(document->CommandStack().Redo(document->CommandContext()).IsOk());
    ASSERT_TRUE(sceneWorld.FindBySceneId(*sceneId));
    ASSERT_TRUE(document->Save().IsOk());
    EXPECT_FALSE(document->IsDirty());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
    ecs::World reopenedWorld;
    scene::World reopenedScene(reopenedWorld);
    engine.world = &reopenedWorld;
    engine.sceneWorld = &reopenedScene;
    ASSERT_TRUE(domain.Initialize(engine).IsOk());
    EXPECT_TRUE(resources.assets.IsRegistered(id));
    const auto reopenedEntity = reopenedScene.FindBySceneId(*sceneId);
    ASSERT_TRUE(reopenedEntity);
    const auto* reopenedRenderer =
        reopenedWorld.TryGetComponent<scene::MeshRenderer>(*reopenedEntity);
    ASSERT_NE(reopenedRenderer, nullptr);
    EXPECT_EQ(reopenedRenderer->meshRef.assetId, id);
    ASSERT_EQ(reopenedRenderer->materials.size(), 1U);
    EXPECT_EQ(reopenedRenderer->materials.front().assetId, materialId);
    resource::Ref<resource::MeshResource> reopenedMesh;
    reopenedMesh.assetId = reopenedRenderer->meshRef.assetId;
    auto reopenedLoaded =
        scene_renderer::FindLoadedResourceRef(reopenedMesh, resources.assets, resources.resources);
    ASSERT_TRUE(reopenedLoaded.IsOk()) << reopenedLoaded.GetError().Message();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_TRUE(domain.PlaceAsset(payload, {}).IsErr());
    EXPECT_FALSE(domain.Documents().GetActiveDocument()->IsDirty());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
}

TEST_F(EditorProjectAssetsTest,
       RepeatedPlacementHoldsOneSlotAndSessionCloseReleasesPlacementResources) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    assets.Close();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness resources;
    ASSERT_TRUE(resources.Initialize().IsOk());
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    const auto beforeSession = resources.resources.GetLoadedCount();
    DomainSession domain;
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    const auto sessionBaseline = resources.resources.GetLoadedCount();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const AssetDragPayload payload{project.id, domain.ProjectAssets().Snapshot()->sessionEpoch, id};
    ASSERT_TRUE(domain.PlaceAsset(payload, {1.0F, 0.0F, 0.0F}).IsOk());
    const auto placedCount = resources.resources.GetLoadedCount();
    EXPECT_GT(placedCount, sessionBaseline);
    ASSERT_TRUE(domain.PlaceAsset(payload, {2.0F, 0.0F, 0.0F}).IsOk());
    EXPECT_EQ(resources.resources.GetLoadedCount(), placedCount);
    const auto meshPath = std::string(resources.assets.GetPath(id).Unwrap());
    EXPECT_TRUE(resources.resources.FindLoaded<resource::MeshResource>(meshPath).IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
    EXPECT_EQ(resources.resources.GetLoadedCount(), beforeSession);
}

TEST_F(EditorProjectAssetsTest, RepeatedPlacementHoldsASingleReferencePerPlacedResource) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    assets.Close();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness resources;
    ASSERT_TRUE(resources.Initialize().IsOk());
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    DomainSession domain;
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const AssetDragPayload payload{project.id, domain.ProjectAssets().Snapshot()->sessionEpoch, id};
    ASSERT_TRUE(domain.PlaceAsset(payload, {1.0F, 0.0F, 0.0F}).IsOk());
    ASSERT_TRUE(domain.PlaceAsset(payload, {2.0F, 0.0F, 0.0F}).IsOk());

    const auto meshPath = std::string(resources.assets.GetPath(id).Unwrap());
    auto found = resources.resources.FindLoaded<resource::MeshResource>(meshPath);
    ASSERT_TRUE(found.IsOk());
    ASSERT_TRUE(resources.resources.Unload<resource::MeshResource>(found.Unwrap()).IsOk());
    EXPECT_FALSE(resources.resources.IsValid(found.Unwrap()));
    EXPECT_TRUE(resources.resources.FindLoaded<resource::MeshResource>(meshPath).IsErr());

    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
}

TEST_F(EditorProjectAssetsTest, PlaceMeshFailureReleasesPreparedPlacementReferences) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    assets.Close();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness resources;
    ASSERT_TRUE(resources.Initialize().IsOk());
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    DomainSession domain;
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    const auto sessionBaseline = resources.resources.GetLoadedCount();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const AssetDragPayload payload{project.id, domain.ProjectAssets().Snapshot()->sessionEpoch, id};

    domain.EditContext().sceneWorld = nullptr;
    EXPECT_TRUE(domain.PlaceAsset(payload, {1.0F, 0.0F, 0.0F}).IsErr());
    EXPECT_EQ(resources.resources.GetLoadedCount(), sessionBaseline);

    domain.EditContext().sceneWorld = &sceneWorld;
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
}

TEST_F(EditorProjectAssetsTest, UnknownContentBlocksTrashAndRestoreConflictPreservesArchive) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    const auto stableId = id;
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    const auto unknown = project.contentRoot / "unknown.asset";
    ASSERT_TRUE(io::WriteTextFileAtomic(unknown, "unknown references").IsOk());
    ASSERT_TRUE(assets.Trash(stableId, sceneWorld, types).IsOk());
    Complete(true);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "mesh.gltf"));
    ASSERT_TRUE(std::filesystem::remove(unknown));
    ASSERT_TRUE(assets.Reimport(stableId).IsOk());
    Complete();
    ASSERT_TRUE(assets.Trash(stableId, sceneWorld, types).IsOk());
    Complete();
    const auto archive = project.projectRoot / ".duct/trash" / core::FormatGuid(id) / "record.json";
    ASSERT_TRUE(std::filesystem::exists(archive));
    ASSERT_TRUE(io::WriteTextFileAtomic(project.contentRoot / "mesh.gltf", "occupied").IsOk());
    ASSERT_TRUE(assets.Restore(stableId).IsOk());
    Complete(true);
    EXPECT_TRUE(std::filesystem::exists(archive));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "mesh.gltf.ductmeta"));
}

TEST_F(EditorProjectAssetsTest, PlacementAcceptsRepeatedMaterialSlotAndRejectsMissingArtifact) {
    WriteMeshSource();
    const auto source = project.contentRoot / "mesh.gltf";
    std::ifstream stream(source);
    std::string json{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    stream.close();
    const std::string primitive = R"({"attributes":{"POSITION":0},"indices":1,"material":0})";
    const auto pos = json.find(primitive);
    ASSERT_NE(pos, std::string::npos);
    json.replace(pos, primitive.size(), primitive + "," + primitive);
    ASSERT_TRUE(io::WriteTextFileAtomic(source, json).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(source, {}).IsOk());
    Complete();
    const auto id = asset_database::LoadSourceMeta(source).Unwrap().assetId;
    resource::Registry resources(vfs);
    const auto emptyCount = resources.GetLoadedCount();
    const AssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    {
        auto placed = assets.PrepareMeshPlacement(payload, resources);
        ASSERT_TRUE(placed.IsOk()) << placed.GetError().Message();
        EXPECT_FALSE(placed.Unwrap().materialIds.empty());
    }
    EXPECT_EQ(resources.GetLoadedCount(), emptyCount);
    const auto& records = assets.Snapshot()->catalog.assets;
    const auto root = std::ranges::find_if(records, [&](const auto& r) { return r.assetId == id; });
    ASSERT_NE(root, records.end());
    ASSERT_TRUE(std::filesystem::remove(project.projectRoot / root->artifact->latestOutputPath));
    EXPECT_TRUE(assets.PrepareMeshPlacement(payload, resources).IsErr());
    EXPECT_EQ(resources.GetLoadedCount(), emptyCount);
}

TEST_F(EditorProjectAssetsTest, PlacementIgnoresUnrelatedTrashButRejectsChangedSelectedInput) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    const auto source = project.contentRoot / "mesh.gltf";
    ASSERT_TRUE(assets.ImportSource(source, {}).IsOk());
    Complete();
    const auto id = asset_database::LoadSourceMeta(source).Unwrap().assetId;
    const AssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    const auto unrelated =
        project.projectRoot / ".duct/trash" / core::FormatGuid(core::GenerateAssetIdV4());
    ASSERT_TRUE(std::filesystem::create_directories(unrelated));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(unrelated / "record.json", "corrupt unrelated archive").IsOk());
    const std::atomic_bool cancelled = false;
    EXPECT_TRUE(
        asset_database::QueryAssets({project.projectRoot, project.contentRoot}, cancelled).IsErr());
    resource::Registry resources(vfs);
    {
        auto placed = assets.PrepareMeshPlacement(payload, resources);
        ASSERT_TRUE(placed.IsOk()) << FormatError(placed.GetError());
        EXPECT_TRUE(resources.GetLoadedCount() > 0);
    }
    EXPECT_EQ(resources.GetLoadedCount(), 0U);

    const auto buffer = project.contentRoot / "mesh.bin";
    const auto time = std::filesystem::last_write_time(buffer);
    {
        std::fstream changed(buffer, std::ios::binary | std::ios::in | std::ios::out);
        ASSERT_TRUE(changed.put('\x40').good());
    }
    std::filesystem::last_write_time(buffer, time);
    const auto rejected = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_NE(rejected.GetError().Message().find("mesh.bin"), std::string_view::npos);
    EXPECT_EQ(resources.GetLoadedCount(), 0U);
}

TEST_F(EditorProjectAssetsTest, PlacementTextureDecodeFailureRollsBackOnlyItsOwnReferences) {
    WriteMeshSource();
    const auto source = project.contentRoot / "mesh.gltf";
    std::ifstream file(source);
    std::string json{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    file.close();
    const std::string suffix = R"("materials":[{"name":"Surface"}])";
    const auto offset = json.find(suffix);
    ASSERT_NE(offset, std::string::npos);
    json.replace(
        offset, suffix.size(),
        R"("images":[{"uri":"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAQAAAAECAYAAACp8Z5+AAAAFUlEQVR4nGNsaPj/nwEJMCFziBMAAMRTAwYbI5ydAAAAAElFTkSuQmCC"}],)"
        R"("textures":[{"source":0}],"materials":[{"name":"Surface","pbrMetallicRoughness":)"
        R"({"baseColorTexture":{"index":0},"metallicRoughnessTexture":{"index":0}}}])");
    ASSERT_TRUE(io::WriteTextFileAtomic(source, json).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(source, {}).IsOk());
    Complete();
    const auto id = asset_database::LoadSourceMeta(source).Unwrap().assetId;
    const auto& snapshot = *assets.Snapshot();
    const auto corrupt = std::ranges::find_if(snapshot.catalog.assets, [](const auto& row) {
        return row.artifact &&
               row.artifact->kind == resource::asset_kind_ids::kMetallicRoughnessTexture;
    });
    ASSERT_NE(corrupt, snapshot.catalog.assets.end());
    const auto path = project.projectRoot / corrupt->artifact->latestOutputPath;
    ASSERT_TRUE(io::WriteTextFileAtomic(path, "corrupt texture payload").IsOk());
    resource::Registry resources(vfs);
    const auto preloaded =
        resources.Load<resource::MeshResource>(registry.GetPath(id).Unwrap()).Unwrap();
    const auto before = resources.GetHeldRefCountTotal();
    const auto dropped =
        assets.PrepareMeshPlacement({project.id, snapshot.sessionEpoch, id}, resources);
    ASSERT_TRUE(dropped.IsErr());
    EXPECT_EQ(resources.GetHeldRefCountTotal(), before);
    EXPECT_EQ(resources.GetLoadedCount(), 1U);
    EXPECT_TRUE(resources.IsValid(preloaded));
    EXPECT_TRUE(resources.Unload(preloaded).IsOk());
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

TEST_F(EditorProjectAssetsTest, RegisteredSceneTrashRestoreAndRemovalValidation) {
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
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    auto meta = asset_database::LoadSourceMeta(scenePath);
    ASSERT_TRUE(meta.IsOk());
    const auto id = meta.Unwrap().assetId;
    const auto stableId = id;
    std::atomic_bool cancelled = false;
    auto validated =
        ValidateProjectAssetRemoval(project.projectRoot, project.contentRoot, scenePath,
                                    std::array{id}, bytes.Unwrap(), cancelled);
    ASSERT_TRUE(validated.IsOk()) << validated.GetError().Message();
    ASSERT_TRUE(assets.Trash(stableId, sceneWorld, types).IsOk());
    Complete();
    const auto archive = project.projectRoot / ".duct/trash" / core::FormatGuid(id);
    EXPECT_FALSE(std::filesystem::exists(scenePath));
    EXPECT_TRUE(std::filesystem::exists(archive / "record.json"));
    EXPECT_TRUE(std::filesystem::exists(archive / "package" / "Main.ductscene"));
    ASSERT_TRUE(assets.Restore(stableId).IsOk());
    Complete();
    auto restored = asset_database::LoadSourceMeta(scenePath);
    ASSERT_TRUE(restored.IsOk());
    EXPECT_EQ(restored.Unwrap().assetId, id);
    EXPECT_FALSE(restored.Unwrap().imported.has_value());
}

TEST_F(EditorProjectAssetsTest, TrashFolderInternalSceneReferencesDoNotBlock) {
    WriteMeshSource("Meshes");
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "Meshes/mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "Meshes/mesh.gltf").Unwrap().assetId;
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    auto mesh = world.AddComponent<scene::MeshRenderer>(entity.Unwrap());
    ASSERT_TRUE(mesh.IsOk());
    mesh.Unwrap().get().meshRef.assetId = id;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Meshes/Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    const auto sceneId = asset_database::LoadSourceMeta(scenePath).Unwrap().assetId;
    ecs::World empty;
    scene::World emptyScene(empty);
    auto preview = assets.PreviewTrashFolder("Meshes", emptyScene, types);
    ASSERT_TRUE(preview.IsOk()) << preview.GetError().Message();
    EXPECT_TRUE(assets.IsScanning());
    Complete();
    ASSERT_TRUE(assets.TrashPreview()->preview);
    EXPECT_EQ(assets.TrashPreview()->requestId, preview.Unwrap());
    EXPECT_EQ(assets.TrashPreview()->preview->folderName, "Meshes");
    EXPECT_EQ(assets.TrashPreview()->preview->entries.size(), 2U);
    ASSERT_TRUE(assets.TrashFolder("Meshes", emptyScene, types).IsOk());
    Complete();
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Meshes"));
    EXPECT_TRUE(std::filesystem::exists(project.projectRoot / ".duct/trash" / core::FormatGuid(id) /
                                        "record.json"));
    EXPECT_TRUE(std::filesystem::exists(project.projectRoot / ".duct/trash" /
                                        core::FormatGuid(sceneId) / "package" / "Main.ductscene"));
}

TEST_F(EditorProjectAssetsTest, TrashFolderExternalSceneReferenceLeavesDiskUnchanged) {
    WriteMeshSource("Meshes");
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "Meshes/mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "Meshes/mesh.gltf").Unwrap().assetId;
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    auto mesh = world.AddComponent<scene::MeshRenderer>(entity.Unwrap());
    ASSERT_TRUE(mesh.IsOk());
    mesh.Unwrap().get().meshRef.assetId = id;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    ASSERT_TRUE(io::WriteBinaryFileAtomic(project.contentRoot / "Outside.ductscene", bytes.Unwrap())
                    .IsOk());
    ecs::World empty;
    scene::World emptyScene(empty);
    auto preview = assets.PreviewTrashFolder("Meshes", emptyScene, types);
    ASSERT_TRUE(preview.IsOk());
    Complete();
    EXPECT_FALSE(assets.TrashPreview()->preview);
    EXPECT_NE(assets.TrashPreview()->error.find("Outside.ductscene"), std::string::npos);
    ASSERT_TRUE(assets.TrashFolder("Meshes", emptyScene, types).IsOk());
    Complete(true);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Meshes/mesh.gltf"));
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Meshes/mesh.bin"));
    EXPECT_FALSE(std::filesystem::exists(project.projectRoot / ".duct/trash" /
                                         core::FormatGuid(id) / "record.json"));
}

TEST_F(EditorProjectAssetsTest, TrashFolderUnregisteredLooseFileRefusesWholeFolder) {
    WriteMeshSource("Meshes");
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "Meshes/mesh.gltf", {}).IsOk());
    Complete();
    ASSERT_TRUE(io::WriteTextFileAtomic(project.contentRoot / "Meshes/loose.glb", "{}").IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    auto preview = assets.PreviewTrashFolder("Meshes", sceneWorld, types);
    ASSERT_TRUE(preview.IsOk());
    Complete();
    EXPECT_FALSE(assets.TrashPreview()->preview);
    EXPECT_NE(assets.TrashPreview()->error.find("loose.glb"), std::string::npos);
    ASSERT_TRUE(assets.TrashFolder("Meshes", sceneWorld, types).IsOk());
    Complete(true);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Meshes/mesh.gltf"));
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Meshes/loose.glb"));
}

TEST_F(EditorProjectAssetsTest, TrashFolderDeletesEmptyDirectoryAndRejectsContentRoot) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    EXPECT_TRUE(assets.TrashFolder({}, sceneWorld, types).IsErr());
    ASSERT_TRUE(assets.CreateFolder("Empty").IsOk());
    Complete();
    auto preview = assets.PreviewTrashFolder("Empty", sceneWorld, types);
    ASSERT_TRUE(preview.IsOk()) << preview.GetError().Message();
    Complete();
    ASSERT_TRUE(assets.TrashPreview()->preview);
    EXPECT_TRUE(assets.TrashPreview()->preview->entries.empty());
    ASSERT_TRUE(assets.TrashFolder("Empty", sceneWorld, types).IsOk());
    Complete();
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Empty"));
}

TEST_F(EditorProjectAssetsTest, TrashFolderOpenSceneDocumentRefusesAndKeepsBinding) {
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Meshes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Meshes/Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    editor_framework::DocumentRegistry documents;
    editor_framework::CommandStack commandStack;
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs, &documents).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    auto document = SceneDocument::Create(
        SceneDocumentSource::ProjectSceneFile(scenePath, "Meshes/Main.ductscene"), sceneWorld,
        serializer, commandStack, project.contentRoot, 0, true, project.projectRoot, &assets);
    ASSERT_TRUE(document.IsOk()) << document.GetError().Message();
    auto handle = documents.Register(std::move(document).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    documents.SetActiveDocument(handle.Unwrap());
    auto trashed = assets.TrashFolder("Meshes", sceneWorld, types, "Meshes/Main.ductscene");
    ASSERT_TRUE(trashed.IsErr());
    EXPECT_NE(std::string(trashed.GetError().Message()).find("Close documents"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(scenePath));
    ASSERT_TRUE(documents.GetActiveDocument()->SourcePath().has_value());
    EXPECT_EQ(*documents.GetActiveDocument()->SourcePath(), scenePath);
    EXPECT_TRUE(documents.GetActiveDocument()->IsDirty());
}

TEST_F(EditorProjectAssetsTest, TrashFolderDirtyOpenSceneCancelLeavesDiskUnchanged) {
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Scenes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    editor_framework::DocumentRegistry documents;
    editor_framework::CommandStack commandStack;
    ASSERT_TRUE(assets.Open(project, jobs, nullptr, nullptr, &documents).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    const auto beforeMeta = asset_database::LoadSourceMeta(scenePath).Unwrap().assetId;
    auto document = SceneDocument::Create(
        SceneDocumentSource::ProjectSceneFile(scenePath, "Scenes/Main.ductscene"), sceneWorld,
        serializer, commandStack, project.contentRoot, 0, true, project.projectRoot, &assets);
    ASSERT_TRUE(document.IsOk());
    auto handle = documents.Register(std::move(document).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    documents.SetActiveDocument(handle.Unwrap());
    ASSERT_TRUE(assets.TrashFolder("Scenes", sceneWorld, types).IsErr());
    EXPECT_TRUE(std::filesystem::exists(scenePath));
    EXPECT_TRUE(std::filesystem::exists(asset_database::SourceMetaPathFor(scenePath)));
    EXPECT_EQ(asset_database::LoadSourceMeta(scenePath).Unwrap().assetId, beforeMeta);
    EXPECT_EQ(documents.GetActiveDocument()->Id().projectRelativeSourcePath,
              "Scenes/Main.ductscene");
}

TEST_F(EditorProjectAssetsTest, TrashFolderDirtyOpenSceneSaveThenCloseDeletesFolder) {
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Scenes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    editor_framework::DocumentRegistry documents;
    editor_framework::CommandStack commandStack;
    ASSERT_TRUE(assets.Open(project, jobs, nullptr, nullptr, &documents).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    auto document = SceneDocument::Create(
        SceneDocumentSource::ProjectSceneFile(scenePath, "Scenes/Main.ductscene"), sceneWorld,
        serializer, commandStack, project.contentRoot, 0, true, project.projectRoot, &assets);
    ASSERT_TRUE(document.IsOk());
    auto handle = documents.Register(std::move(document).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    documents.SetActiveDocument(handle.Unwrap());
    ASSERT_TRUE(documents.GetActiveDocument()->Save().IsOk());
    Complete();
    ASSERT_TRUE(documents.Unregister(handle.Unwrap()).IsOk());
    ASSERT_TRUE(assets.TrashFolder("Scenes", sceneWorld, types).IsOk());
    Complete();
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Scenes"));
}

TEST_F(EditorProjectAssetsTest, TrashFolderDirtyOpenSceneDiscardThenCloseDeletesFolder) {
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Scenes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    editor_framework::DocumentRegistry documents;
    editor_framework::CommandStack commandStack;
    ASSERT_TRUE(assets.Open(project, jobs, nullptr, nullptr, &documents).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    auto document = SceneDocument::Create(
        SceneDocumentSource::ProjectSceneFile(scenePath, "Scenes/Main.ductscene"), sceneWorld,
        serializer, commandStack, project.contentRoot, 0, true, project.projectRoot, &assets);
    ASSERT_TRUE(document.IsOk());
    auto handle = documents.Register(std::move(document).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    documents.SetActiveDocument(handle.Unwrap());
    ASSERT_TRUE(documents.GetActiveDocument()->IsDirty());
    ASSERT_TRUE(documents.Unregister(handle.Unwrap()).IsOk());
    ASSERT_TRUE(assets.TrashFolder("Scenes", sceneWorld, types).IsOk());
    Complete();
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Scenes"));
}

TEST_F(EditorProjectAssetsTest, RenameFolderRelocatesDirtyOpenSceneThenSaveCloseReopen) {
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Scenes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    editor_framework::DocumentRegistry documents;
    editor_framework::CommandStack commandStack;
    ASSERT_TRUE(assets.Open(project, jobs, nullptr, nullptr, &documents).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    const auto assetId = asset_database::LoadSourceMeta(scenePath).Unwrap().assetId;
    auto document = SceneDocument::Create(
        SceneDocumentSource::ProjectSceneFile(scenePath, "Scenes/Main.ductscene"), sceneWorld,
        serializer, commandStack, project.contentRoot, 0, true, project.projectRoot, &assets);
    ASSERT_TRUE(document.IsOk()) << document.GetError().Message();
    auto handle = documents.Register(std::move(document).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    documents.SetActiveDocument(handle.Unwrap());
    ASSERT_TRUE(assets.RenameFolder("Scenes", "Levels").IsOk());
    Complete();
    const auto relocated = project.contentRoot / "Levels/Main.ductscene";
    auto* sceneDocument = dynamic_cast<SceneDocument*>(documents.GetActiveDocument());
    ASSERT_NE(sceneDocument, nullptr);
    EXPECT_EQ(sceneDocument->SourcePath(), std::optional<std::filesystem::path>(relocated));
    EXPECT_EQ(sceneDocument->Id().projectRelativeSourcePath, "Levels/Main.ductscene");
    EXPECT_EQ(sceneDocument->Source().sourceAssetId, assetId);
    EXPECT_TRUE(sceneDocument->IsDirty());
    ASSERT_TRUE(sceneDocument->Save().IsOk());
    EXPECT_FALSE(sceneDocument->IsDirty());
    EXPECT_EQ(asset_database::LoadSourceMeta(relocated).Unwrap().assetId, assetId);
    ASSERT_TRUE(documents.Unregister(handle.Unwrap()).IsOk());
    auto reopened = SceneDocument::Create(
        SceneDocumentSource::ProjectSceneFile(relocated, "Levels/Main.ductscene"), sceneWorld,
        serializer, commandStack, project.contentRoot, 0, false, project.projectRoot, &assets);
    ASSERT_TRUE(reopened.IsOk()) << reopened.GetError().Message();
    EXPECT_EQ(reopened.Unwrap()->Source().sourceAssetId, assetId);
    EXPECT_EQ(reopened.Unwrap()->Id().projectRelativeSourcePath, "Levels/Main.ductscene");
    EXPECT_FALSE(std::filesystem::exists(scenePath));
}

TEST_F(EditorProjectAssetsTest, FolderRenameSyncsSceneBindingFromActiveDocument) {
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Scenes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    editor_framework::DocumentRegistry documents;
    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    SceneInteractionSession interaction;
    SelectionController selectionController;
    SceneEditCoordinator sceneEdit(editContext, interaction, selectionController);
    SceneBinding binding{.scenePath = scenePath, .loadedFromDisk = true};
    ProjectSession projectSession;
    projectSession.project = project;
    ASSERT_TRUE(assets.Open(project, jobs, nullptr, nullptr, &documents).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    auto document = SceneDocument::Create(
        SceneDocumentSource::ProjectSceneFile(scenePath, "Scenes/Main.ductscene"), sceneWorld,
        serializer, editContext.commandStack, project.contentRoot, 0, true, project.projectRoot,
        &assets);
    ASSERT_TRUE(document.IsOk()) << document.GetError().Message();
    auto handle = documents.Register(std::move(document).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    documents.SetActiveDocument(handle.Unwrap());
    resource::Registry resourcesStore{vfs};
    DocumentController controller;
    ASSERT_TRUE(controller
                    .Initialize(DocumentControllerDesc{
                        .documents = &documents,
                        .editContext = &editContext,
                        .serializer = &serializer,
                        .binding = &binding,
                        .projectSession = &projectSession,
                        .sceneEdit = &sceneEdit,
                        .projectAssets = &assets,
                        .resources = &resourcesStore,
                        .assets = &registry,
                    })
                    .IsOk());
    ASSERT_TRUE(assets.RenameFolder("Scenes", "Levels").IsOk());
    Complete();
    const auto relocated = project.contentRoot / "Levels/Main.ductscene";
    auto* sceneDocument = dynamic_cast<SceneDocument*>(documents.GetActiveDocument());
    ASSERT_NE(sceneDocument, nullptr);
    EXPECT_EQ(sceneDocument->SourcePath(), std::optional<std::filesystem::path>(relocated));
    EXPECT_EQ(binding.scenePath, scenePath);
    ASSERT_TRUE(controller.SyncBindingFromActiveDocument(&sceneWorld).IsOk());
    EXPECT_EQ(binding.scenePath, relocated);
}

TEST_F(EditorProjectAssetsTest, BeginFrameSyncsSceneBindingAfterFolderRename) {
    project.name = "Assets";
    project.projectPath = directory->Path() / "Assets.ductproj";
    project.engineConfigPath = directory->Path() / "engine.toml";
    project.defaultScene = "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteTextFileAtomic(project.engineConfigPath, "[rendering]\nmode = \"clear\"\n")
                    .IsOk());
    ASSERT_TRUE(config::WriteProjectManifestAtomic(project, project.projectPath).IsOk());
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Scenes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    test_support::BoxResourceHarness resources;
    auto mounted = resources.Initialize();
    ASSERT_TRUE(mounted.IsOk()) << mounted.GetError().Message();
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    DomainSession domain;
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    EXPECT_EQ(domain.SceneBinding().scenePath.lexically_normal(), scenePath.lexically_normal());
    auto renamed = domain.ProjectAssets().RenameFolder("Scenes", "Levels");
    ASSERT_TRUE(renamed.IsOk()) << (renamed.IsErr() ? renamed.GetError().Message()
                                                    : domain.ProjectAssets().Diagnostic());
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
    EXPECT_EQ(domain.SceneBinding().scenePath.lexically_normal(), scenePath.lexically_normal());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk()) << domain.ProjectAssets().Diagnostic();
    const auto relocated = project.contentRoot / "Levels/Main.ductscene";
    EXPECT_EQ(domain.SceneBinding().scenePath.lexically_normal(), relocated.lexically_normal());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
}

TEST_F(EditorProjectAssetsTest, RenameFolderRewritesDefaultSceneThenReload) {
    project.name = "Assets";
    project.projectPath = directory->Path() / "Assets.ductproj";
    project.engineConfigPath = directory->Path() / "engine.toml";
    project.defaultScene = "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteTextFileAtomic(project.engineConfigPath, "[rendering]\nmode = \"clear\"\n")
                    .IsOk());
    ASSERT_TRUE(config::WriteProjectManifestAtomic(project, project.projectPath).IsOk());
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Scenes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(project.contentRoot / "Scenes/Main.ductscene", bytes.Unwrap())
            .IsOk());
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(
        assets.RegisterAuthoredSource(project.contentRoot / "Scenes/Main.ductscene").IsOk());
    Complete();
    ASSERT_TRUE(assets.RenameFolder("Scenes", "Levels").IsOk());
    Complete();
    auto loaded = config::LoadProject(project.projectPath);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(loaded.Unwrap().defaultScene.generic_string(), "Levels/Main.ductscene");
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Levels/Main.ductscene"));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Scenes/Main.ductscene"));
}

TEST_F(EditorProjectAssetsTest, TrashFolderInterruptedJournalRecoversOnOpen) {
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Meshes"));
    ASSERT_TRUE(io::WriteTextFileAtomic(project.contentRoot / "Meshes/keep.txt", "keep").IsOk());
    auto acquired = asset_database::WriteSession::Begin(project.projectRoot);
    ASSERT_TRUE(acquired.IsOk()) << acquired.GetError().Message();
    auto writer = std::move(acquired).Unwrap();
    const auto staging = writer->StagingRoot();
    std::vector<std::byte> keep{std::byte{'k'}, std::byte{'e'}, std::byte{'e'}, std::byte{'p'}};
    const auto hash = core::FormatSha256Hex(core::Sha256(keep));
    ASSERT_TRUE(io::WriteTextFileAtomic(staging / "before/0", "keep").IsOk());
    ASSERT_TRUE(std::filesystem::remove(project.contentRoot / "Meshes/keep.txt"));
    const auto journal =
        std::string(R"({"schemaVersion":2,"operation":")") + staging.filename().string() +
        R"(","committed":false,"files":[{"path":"Content/Meshes/keep.txt","beforeHash":")" + hash +
        R"(","afterHash":""}],"newDirectories":[],"directories":[]})";
    ASSERT_TRUE(
        io::WriteTextFileAtomic(project.projectRoot / ".duct/asset-transaction.json", journal)
            .IsOk());
    writer.reset();
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    std::ifstream restored(project.contentRoot / "Meshes/keep.txt", std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(restored),
                           std::istreambuf_iterator<char>()};
    EXPECT_EQ(text, "keep");
    EXPECT_FALSE(std::filesystem::exists(project.projectRoot / ".duct/asset-transaction.json"));
}

TEST_F(EditorProjectAssetsTest, MoveRelocatesOpenSceneThenSaveCloseReopen) {
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Scenes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    editor_framework::DocumentRegistry documents;
    editor_framework::CommandStack commandStack;
    ASSERT_TRUE(assets.Open(project, jobs, nullptr, nullptr, &documents).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    const auto assetId = asset_database::LoadSourceMeta(scenePath).Unwrap().assetId;
    const auto stableId = assetId;
    auto document = SceneDocument::Create(
        SceneDocumentSource::ProjectSceneFile(scenePath, "Scenes/Main.ductscene"), sceneWorld,
        serializer, commandStack, project.contentRoot, 0, true, project.projectRoot, &assets);
    ASSERT_TRUE(document.IsOk()) << document.GetError().Message();
    auto handle = documents.Register(std::move(document).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    documents.SetActiveDocument(handle.Unwrap());
    ASSERT_TRUE(assets.Move(stableId, "Levels/Main.ductscene").IsOk());
    Complete();
    const auto relocated = project.contentRoot / "Levels/Main.ductscene";
    auto* sceneDocument = dynamic_cast<SceneDocument*>(documents.GetActiveDocument());
    ASSERT_NE(sceneDocument, nullptr);
    EXPECT_EQ(sceneDocument->SourcePath(), std::optional<std::filesystem::path>(relocated));
    EXPECT_EQ(sceneDocument->Id().projectRelativeSourcePath, "Levels/Main.ductscene");
    EXPECT_TRUE(sceneDocument->IsDirty());
    ASSERT_TRUE(sceneDocument->Save().IsOk());
    EXPECT_FALSE(sceneDocument->IsDirty());
    EXPECT_EQ(asset_database::LoadSourceMeta(relocated).Unwrap().assetId, assetId);
    ASSERT_TRUE(documents.Unregister(handle.Unwrap()).IsOk());
    auto reopened = SceneDocument::Create(
        SceneDocumentSource::ProjectSceneFile(relocated, "Levels/Main.ductscene"), sceneWorld,
        serializer, commandStack, project.contentRoot, 0, false, project.projectRoot, &assets);
    ASSERT_TRUE(reopened.IsOk()) << reopened.GetError().Message();
    EXPECT_EQ(reopened.Unwrap()->Source().sourceAssetId, assetId);
    EXPECT_FALSE(std::filesystem::exists(scenePath));
}

TEST_F(EditorProjectAssetsTest, TrashOpenDirtySceneRefusesAndKeepsBinding) {
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Scenes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    editor_framework::DocumentRegistry documents;
    editor_framework::CommandStack commandStack;
    ASSERT_TRUE(assets.Open(project, jobs, nullptr, nullptr, &documents).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    const auto assetId = asset_database::LoadSourceMeta(scenePath).Unwrap().assetId;
    const auto stableId = assetId;
    auto document = SceneDocument::Create(
        SceneDocumentSource::ProjectSceneFile(scenePath, "Scenes/Main.ductscene"), sceneWorld,
        serializer, commandStack, project.contentRoot, 0, true, project.projectRoot, &assets);
    ASSERT_TRUE(document.IsOk()) << document.GetError().Message();
    auto handle = documents.Register(std::move(document).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    documents.SetActiveDocument(handle.Unwrap());
    auto trashed = assets.Trash(stableId, sceneWorld, types);
    ASSERT_TRUE(trashed.IsErr());
    EXPECT_NE(std::string(trashed.GetError().Message()).find("Close this document"),
              std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(scenePath));
    EXPECT_TRUE(documents.GetActiveDocument()->IsDirty());
    EXPECT_EQ(*documents.GetActiveDocument()->SourcePath(), scenePath);
}

TEST_F(EditorProjectAssetsTest, ClosedDefaultSceneMoveRewritesManifestAndTrashRefuses) {
    project.name = "Assets";
    project.projectPath = directory->Path() / "Assets.ductproj";
    project.engineConfigPath = directory->Path() / "engine.toml";
    project.defaultScene = "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteTextFileAtomic(project.engineConfigPath, "[rendering]\nmode = \"clear\"\n")
                    .IsOk());
    ASSERT_TRUE(config::WriteProjectManifestAtomic(project, project.projectPath).IsOk());
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Scenes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    const auto assetId = asset_database::LoadSourceMeta(scenePath).Unwrap().assetId;
    const auto stableId = assetId;
    auto trashed = assets.Trash(stableId, sceneWorld, types);
    ASSERT_TRUE(trashed.IsErr());
    EXPECT_NE(std::string(trashed.GetError().Message()).find("default scene"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(scenePath));
    auto loadedBefore = config::LoadProject(project.projectPath);
    ASSERT_TRUE(loadedBefore.IsOk()) << loadedBefore.GetError().Message();
    EXPECT_EQ(loadedBefore.Unwrap().defaultScene.generic_string(), "Scenes/Main.ductscene");
    ASSERT_TRUE(assets.Move(stableId, "Levels/Main.ductscene").IsOk());
    Complete();
    auto loaded = config::LoadProject(project.projectPath);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(loaded.Unwrap().defaultScene.generic_string(), "Levels/Main.ductscene");
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Levels/Main.ductscene"));
    EXPECT_FALSE(std::filesystem::exists(scenePath));
}

TEST_F(EditorProjectAssetsTest, OrdinaryClosedSceneMoveTrashAndRestore) {
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Scenes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes/Side.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    const auto assetId = asset_database::LoadSourceMeta(scenePath).Unwrap().assetId;
    const auto stableId = assetId;
    ASSERT_TRUE(assets.Move(stableId, "Levels/Side.ductscene").IsOk());
    Complete();
    const auto moved = project.contentRoot / "Levels/Side.ductscene";
    EXPECT_TRUE(std::filesystem::exists(moved));
    EXPECT_EQ(asset_database::LoadSourceMeta(moved).Unwrap().assetId, assetId);
    ASSERT_TRUE(assets.Trash(stableId, sceneWorld, types).IsOk());
    Complete();
    EXPECT_FALSE(std::filesystem::exists(moved));
    ASSERT_TRUE(assets.Restore(stableId).IsOk());
    Complete();
    EXPECT_TRUE(std::filesystem::exists(moved));
    EXPECT_EQ(asset_database::LoadSourceMeta(moved).Unwrap().assetId, assetId);
}

TEST_F(EditorProjectAssetsTest, NativeSceneReimportIsRejectedWhileGltfReimports) {
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Scenes"));
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes/Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto sceneId = asset_database::LoadSourceMeta(scenePath).Unwrap().assetId;
    const auto meshId =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    auto reimportScene = assets.Reimport(sceneId);
    ASSERT_TRUE(reimportScene.IsErr());
    EXPECT_NE(std::string(reimportScene.GetError().Message()).find("importable"),
              std::string::npos);
    ASSERT_TRUE(assets.Reimport(meshId).IsOk());
    Complete();
}

TEST_F(EditorProjectAssetsTest, RecoveredSessionAllowsWritesWithoutReopen) {
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Meshes"));
    const auto source = project.contentRoot / "Meshes/Main.ductscene";
    ASSERT_TRUE(io::WriteTextFileAtomic(source, "scene").IsOk());
    const auto id = core::GenerateAssetIdV4();
    ASSERT_TRUE(asset_database::WriteSourceMeta(source, asset_database::SourceMeta{id, {}}).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    const auto observe = [&](asset_database::CommitStage stage, std::size_t) {
        if (stage == asset_database::CommitStage::JournalPrepared)
            throw std::runtime_error("folder rename interrupted after journal");
    };
    auto renamed = assets.RenameFolder("Meshes", "Models", observe);
    ASSERT_TRUE(renamed.IsOk());
    Complete(true);
    EXPECT_TRUE(std::filesystem::exists(project.projectRoot / ".duct/asset-transaction.json"));
    EXPECT_EQ(assets.WriteAdmission(), AssetWriteAdmission::RecoveryRequired);
    const auto historical = std::string(assets.OperationReceipt().writeDiagnostic);
    EXPECT_FALSE(historical.empty());
    EXPECT_TRUE(assets.CreateFolder("Props").IsErr());
    ASSERT_TRUE(assets.Refresh().IsOk());
    Complete();
    EXPECT_EQ(assets.WriteAdmission(), AssetWriteAdmission::Healthy);
    EXPECT_EQ(std::string(assets.OperationReceipt().writeDiagnostic), historical);
    EXPECT_EQ(assets.OperationReceipt().commitState, AssetCommitState::RecoveryRequired);
    ASSERT_TRUE(assets.CreateFolder("Props").IsOk());
    Complete();
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Props"));
}

TEST_F(EditorProjectAssetsTest, RenameFolderInterruptedAfterFilePublishRecoversOnRefresh) {
    WriteMeshSource("Meshes");
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "Meshes/mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "Meshes/mesh.gltf").Unwrap().assetId;
    const auto observe = [&](asset_database::CommitStage stage, std::size_t) {
        if (stage == asset_database::CommitStage::FilePublished)
            throw std::runtime_error("folder rename interrupted after file publication");
    };
    ASSERT_TRUE(assets.RenameFolder("Meshes", "Models", observe).IsOk());
    Complete(true);
    // The directory was relocated and the rewritten index published before the interruption.
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Models/mesh.gltf"));
    EXPECT_TRUE(std::filesystem::exists(project.projectRoot / ".duct/asset-transaction.json"));
    EXPECT_EQ(assets.WriteAdmission(), AssetWriteAdmission::RecoveryRequired);
    const auto& receipt = assets.OperationReceipt();
    EXPECT_TRUE(receipt.terminal);
    EXPECT_EQ(receipt.commitState, AssetCommitState::RecoveryRequired);
    EXPECT_FALSE(receipt.writeDiagnostic.empty());
    EXPECT_TRUE(assets.CreateFolder("Props").IsErr());
    ASSERT_TRUE(assets.Refresh().IsOk());
    Complete();
    EXPECT_EQ(assets.WriteAdmission(), AssetWriteAdmission::Healthy);
    EXPECT_FALSE(std::filesystem::exists(project.projectRoot / ".duct/asset-transaction.json"));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Models"));
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Meshes/mesh.gltf"));
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Meshes/mesh.gltf.ductmeta"));
    auto metadata = asset_database::LoadSourceMeta(project.contentRoot / "Meshes/mesh.gltf");
    ASSERT_TRUE(metadata.IsOk());
    EXPECT_EQ(metadata.Unwrap().assetId, id);
    EXPECT_TRUE(std::ranges::any_of(assets.Snapshot()->catalog.assets, [&](const auto& record) {
        return record.assetId == id && record.sourcePath == "Content/Meshes/mesh.gltf";
    }));
    ASSERT_TRUE(assets.CreateFolder("Props").IsOk());
    Complete();
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Props"));
}

TEST_F(EditorProjectAssetsTest, FailedRecoveryKeepsWriteAdmissionBlocked) {
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Meshes"));
    const auto source = project.contentRoot / "Meshes/Main.ductscene";
    ASSERT_TRUE(io::WriteTextFileAtomic(source, "scene").IsOk());
    const auto id = core::GenerateAssetIdV4();
    ASSERT_TRUE(asset_database::WriteSourceMeta(source, asset_database::SourceMeta{id, {}}).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    const auto observe = [&](asset_database::CommitStage stage, std::size_t) {
        if (stage == asset_database::CommitStage::JournalPrepared)
            throw std::runtime_error("folder rename interrupted after journal");
    };
    auto renamed = assets.RenameFolder("Meshes", "Models", observe);
    ASSERT_TRUE(renamed.IsOk());
    Complete(true);
    const auto historical = std::string(assets.OperationReceipt().writeDiagnostic);
    ASSERT_TRUE(io::WriteTextFileAtomic(project.projectRoot / ".duct/asset-transaction.json",
                                        "{not-a-journal")
                    .IsOk());
    ASSERT_TRUE(assets.Refresh().IsOk());
    Complete(true);
    EXPECT_EQ(assets.WriteAdmission(), AssetWriteAdmission::RecoveryRequired);
    EXPECT_TRUE(assets.CreateFolder("Props").IsErr());
    EXPECT_EQ(std::string(assets.OperationReceipt().writeDiagnostic), historical);
}

TEST_F(EditorProjectAssetsTest, RenameFolderAppliesCaseOnlySpellingAndKeepsIdentity) {
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Meshes"));
    const auto source = project.contentRoot / "Meshes/Main.ductscene";
    ASSERT_TRUE(io::WriteTextFileAtomic(source, "scene").IsOk());
    const auto id = core::GenerateAssetIdV4();
    ASSERT_TRUE(asset_database::WriteSourceMeta(source, asset_database::SourceMeta{id, {}}).IsOk());
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(assets.RenameFolder("Meshes", "meshes").IsOk());
    Complete();
    bool foundMeshes = false;
    for (const auto& entry : std::filesystem::directory_iterator(project.contentRoot)) {
        if (entry.is_directory() && entry.path().filename().string() == "meshes")
            foundMeshes = true;
    }
    EXPECT_TRUE(foundMeshes);
    const auto relocated = project.contentRoot / "meshes" / "Main.ductscene";
    EXPECT_TRUE(std::filesystem::exists(relocated));
    EXPECT_EQ(asset_database::LoadSourceMeta(relocated).Unwrap().assetId, id);
}

TEST_F(EditorProjectAssetsTest, RenameFolderRejectsADifferentDirectoryAtTheDestination) {
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Meshes"));
#ifdef _WIN32
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Models"));
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(assets.RenameFolder("Meshes", "Models").IsOk());
#else
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "meshes"));
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    Complete();
    ASSERT_TRUE(assets.RenameFolder("Meshes", "meshes").IsOk());
#endif
    Complete(true);
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Meshes"));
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

TEST_F(EditorProjectAssetsTest, PlacesMultiMaterialMeshWithOneMaterialPerSlot) {
    WriteTwoMaterialMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "two_material.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "two_material.gltf").Unwrap().assetId;
    resource::Registry resources(vfs);
    auto meshPath = std::string(registry.GetPath(id).Unwrap());
    auto loadedMesh = resources.Load<resource::MeshResource>(meshPath);
    ASSERT_TRUE(loadedMesh.IsOk()) << loadedMesh.GetError().Message();
    auto mesh = resources.Get(loadedMesh.Unwrap());
    ASSERT_TRUE(mesh.IsOk());
    const auto& submeshes = mesh.Unwrap().get().GetAsset().submeshes;
    ASSERT_EQ(submeshes.size(), 2U);
    ASSERT_EQ(submeshes[0].materialSlot, 0U);
    ASSERT_EQ(submeshes[1].materialSlot, 1U);

    const AssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    auto prepared = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    ASSERT_EQ(prepared.Unwrap().materialIds.size(), 2U);
    auto first = scene_renderer::FindLoadedResourceRef(
        resource::Ref<resource::MaterialResource>{prepared.Unwrap().materialIds[0]}, registry,
        resources);
    auto second = scene_renderer::FindLoadedResourceRef(
        resource::Ref<resource::MaterialResource>{prepared.Unwrap().materialIds[1]}, registry,
        resources);
    EXPECT_TRUE(first.IsOk()) << first.GetError().Message();
    EXPECT_TRUE(second.IsOk()) << second.GetError().Message();

    assets.Close();
    project.defaultScene = "Main.ductscene";
    test_support::BoxResourceHarness box;
    ASSERT_TRUE(box.Initialize().IsOk());
    ASSERT_TRUE(box.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    box.Bind(engine);
    DomainSession domain;
    ASSERT_TRUE(domain.Initialize(engine).IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const AssetDragPayload placedPayload{project.id,
                                         domain.ProjectAssets().Snapshot()->sessionEpoch, id};
    ASSERT_TRUE(domain.PlaceAsset(placedPayload, {}).IsOk());
    const auto entity = domain.EditContext().selection.primary;
    ASSERT_TRUE(entity.has_value());
    const auto* renderer = world.TryGetComponent<scene::MeshRenderer>(*entity);
    ASSERT_NE(renderer, nullptr);
    ASSERT_EQ(renderer->materials.size(), 2U);
    EXPECT_EQ(renderer->materials[0].assetId, prepared.Unwrap().materialIds[0]);
    EXPECT_EQ(renderer->materials[1].assetId, prepared.Unwrap().materialIds[1]);
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
}

TEST_F(EditorProjectAssetsTest, PlacementRejectsMissingSlotMaterial) {
    WriteTwoMaterialMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "two_material.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "two_material.gltf").Unwrap().assetId;
    const auto root =
        std::ranges::find_if(assets.Snapshot()->catalog.assets,
                             [&](const auto& record) { return record.assetId == id; });
    ASSERT_NE(root, assets.Snapshot()->catalog.assets.end());
    ASSERT_TRUE(root->artifact.has_value());
    auto output = io::PathFromUtf8(root->artifact->latestOutputPath);
    ASSERT_TRUE(output.IsOk());
    const auto manifestPath =
        asset_importer::MakeManifestOutputPath(project.projectRoot / output.Unwrap());
    std::ifstream input(manifestPath, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    input.close();
    std::vector<std::byte> bytes(text.size());
    std::memcpy(bytes.data(), text.data(), text.size());
    auto parsed = asset_manifest_io::ParseManifestFromJson(bytes);
    ASSERT_TRUE(parsed.IsOk()) << parsed.GetError().Message();
    auto manifest = std::move(parsed).Unwrap();
    std::erase_if(manifest.assets, [](const auto& entry) {
        return entry.kind == duct::resource::asset_kind_ids::kMaterial && entry.slot == 1;
    });
    auto written = asset_manifest_io::WriteManifestToJson(manifest);
    ASSERT_TRUE(written.IsOk()) << written.GetError().Message();
    ASSERT_TRUE(io::WriteBinaryFileAtomic(manifestPath, written.Unwrap()).IsOk());

    resource::Registry resources(vfs);
    const AssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    auto placed = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(placed.IsErr());
    EXPECT_NE(
        placed.GetError().Message().find("Mesh material slot has no imported material identity"),
        std::string_view::npos);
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

TEST_F(EditorProjectAssetsTest, MoveRejectsAnExternalGltfReferenceToAnOwnedAttachment) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    auto metadata = asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf");
    ASSERT_TRUE(metadata.IsOk()) << metadata.GetError().Message();
    std::filesystem::copy_file(project.contentRoot / "mesh.gltf",
                               project.contentRoot / "other.gltf");
    ASSERT_TRUE(assets.Move(metadata.Unwrap().assetId, "Moved/mesh.gltf").IsOk());
    Complete(true);
    EXPECT_NE(assets.Diagnostic().find("other.gltf"), std::string_view::npos);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "mesh.gltf"));
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "mesh.bin"));
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Moved/mesh.gltf"));
    auto retained = asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf");
    ASSERT_TRUE(retained.IsOk());
    EXPECT_EQ(retained.Unwrap().assetId, metadata.Unwrap().assetId);
}

TEST(EditorLargeScene, MeasureMeshPlacement) {
    const auto root = tests::ScopedEnvVar::GetEnv("DUCT_EDITOR_SCENE_BENCH_ROOT");
    const auto name = tests::ScopedEnvVar::GetEnv("DUCT_EDITOR_SCENE_BENCH_PROJECT");
    if (!root || !name)
        GTEST_SKIP() << "Set the isolated benchmark fixture root and project name";
    const auto path = std::filesystem::path(*root) / *name;
    const auto project = config::LoadProject(path / (*name + ".ductproj"));
    ASSERT_TRUE(project.IsOk()) << FormatError(project.GetError());
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 8}).IsOk());
    io::VFS vfs;
    resource::AssetRegistry registry;
    resource::Registry resources{vfs};
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project.Unwrap(), jobs, &registry, &vfs).IsOk());
    while (assets.IsScanning()) {
        const auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << FormatError(polled.GetError());
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    ASSERT_TRUE(assets.Snapshot());
    const auto& snapshot = *assets.Snapshot();
    const std::string_view mesh =
        std::string_view(*name) == "Bistro" ? "/BistroInterior.ductmesh" : "/Base.ductmesh";
    const auto row = std::ranges::find_if(snapshot.catalog.assets, [&](const auto& record) {
        return record.artifact && record.artifact->latestOutputPath.ends_with(mesh);
    });
    ASSERT_NE(row, snapshot.catalog.assets.end());
    ASSERT_TRUE(row->assetId);
    const auto start = std::chrono::steady_clock::now();
    const auto prepared = assets.PrepareMeshPlacement(
        {snapshot.projectId, snapshot.sessionEpoch, *row->assetId}, resources);
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    std::printf("placement project=%s seconds=%.6f resources=%zu\n", name->c_str(), seconds,
                resources.GetLoadedCount());
    assets.Close();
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
