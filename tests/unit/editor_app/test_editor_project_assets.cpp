#include "editor-app/app/product/dispatch/editor_asset_browser_intent_dispatcher.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "tests/shared/temp_dir.h"
#include "tests/unit/editor_app/editor_box_resource_test_support.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <gtest/gtest.h>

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
    void WriteMeshSource() {
        const auto source = project.contentRoot / "mesh.gltf";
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
        ASSERT_TRUE(io::WriteBinaryFileAtomic(project.contentRoot / "mesh.bin", bytes).IsOk());
    }
    std::optional<tests::TempDir> directory;
    config::Project project;
    jobs::JobSystem jobs;
    io::VFS vfs;
    resource::AssetRegistry registry;
    EditorProjectAssets assets;
};

TEST_F(EditorProjectAssetsTest, OpenPublishesOwnedSnapshotAtPoll) {
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    EXPECT_FALSE(assets.Snapshot());
    Complete();
    ASSERT_TRUE(assets.Snapshot()) << assets.Diagnostic();
    EXPECT_EQ(assets.Snapshot()->revision, 1U);
    EXPECT_FALSE(std::filesystem::exists(directory->Subpath(".duct")));
}

TEST_F(EditorProjectAssetsTest, ImportRegistersAtPollAndReimportRetainsBindingsUntilReopen) {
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
    ASSERT_TRUE(assets.Reimport("asset:" + core::FormatGuid(id)).IsOk());
    Complete();
    EXPECT_EQ(oldPath, registry.GetPath(id).Unwrap());
    EXPECT_NE(std::ranges::find(assets.Snapshot()->reloadRequired, id),
              assets.Snapshot()->reloadRequired.end());
    auto projection = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog,
                                                             assets.Snapshot()->reloadRequired);
    ASSERT_TRUE(projection.IsOk());
    EXPECT_TRUE(std::ranges::any_of(projection.Unwrap().Assets(), [](const auto& asset) {
        return asset.status.find("ReloadRequired") != std::string::npos;
    }));
    assets.Close();
    EXPECT_FALSE(registry.IsRegistered(id));
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(registry.IsRegistered(id));
    EXPECT_NE(oldPath, registry.GetPath(id).Unwrap());
    EXPECT_TRUE(assets.Snapshot()->reloadRequired.empty());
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
    auto catalog = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(catalog.IsOk());
    EditorAssetBrowserProductState state;
    auto projection = EditorAssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    {
        std::ofstream source(project.contentRoot / "new.gltf");
        source << "source";
    }
    const std::array<EditorAssetBrowserIntent, 1> intents{
        EditorRequestAssetBrowserActionIntent{.action = EditorAssetBrowserAction::Refresh}};
    auto dispatched = DispatchEditorAssetBrowserIntents(
        state, projection.Unwrap(), intents, projection.Unwrap().Capabilities(), &assets);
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
    auto catalog = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(catalog.IsOk());
    EditorAssetBrowserProductState state;
    auto projection = EditorAssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    const std::array<EditorAssetBrowserIntent, 2> intents{
        EditorRequestAssetBrowserActionIntent{.action = EditorAssetBrowserAction::Refresh},
        EditorNavigateAssetBrowserFolderIntent{.stableId = "missing"}};
    auto dispatched = DispatchEditorAssetBrowserIntents(
        state, projection.Unwrap(), intents, projection.Unwrap().Capabilities(), &assets);
    EXPECT_TRUE(dispatched.IsErr());
    EXPECT_FALSE(assets.IsScanning());
    EXPECT_EQ(assets.Snapshot()->revision, 1U);
}

TEST_F(EditorProjectAssetsTest, ProjectionKeepsSourceAndArtifactFailuresDistinct) {
    asset_database::ProjectAssetCatalog source;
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
    auto catalog = EditorAssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(catalog.IsOk());
    auto projection = EditorAssetBrowserProjection::Project(catalog.Unwrap(), {});
    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    auto moved = std::move(projection).Unwrap();
    const auto& row = moved.Model().assets.front();
    EXPECT_EQ(row.status, "Source missing / Artifact recorded");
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
    auto before = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(before.IsOk());
    EditorAssetBrowserProductState state;
    state.selectedAssetId = before.Unwrap().Assets().front().stableId;
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Meshes"));
    const auto moved = project.contentRoot / "Meshes/two.gltf";
    std::filesystem::rename(path, moved);
    std::filesystem::rename(asset_database::SourceMetaPathFor(path),
                            asset_database::SourceMetaPathFor(moved));
    ASSERT_TRUE(assets.Refresh().IsOk());
    Complete();
    auto after = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(after.IsOk());
    ReconcileEditorAssetBrowserState(after.Unwrap(), state);
    EXPECT_EQ(state.selectedAssetId, before.Unwrap().Assets().front().stableId);
    EXPECT_EQ(state.currentFolderId, "content:/Meshes");
    EXPECT_TRUE(ValidateEditorAssetBrowserProductState(after.Unwrap(), state).IsOk());
}

TEST_F(EditorProjectAssetsTest, DomainSnapshotSurvivesFrameCompletionAndAbort) {
    project.id = core::GenerateProjectIdV4();
    project.defaultScene = "Main.ductscene";
    test_support::EditorBoxResourceHarness resources;
    auto mounted = resources.Initialize();
    ASSERT_TRUE(mounted.IsOk()) << mounted.GetError().Message();
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::SceneWorld sceneWorld{world};
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    EditorDomainSession domain;
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
    ASSERT_TRUE(domain.BeginFrame(sceneWorld).IsOk());
    const auto snapshot = domain.ProjectAssets().Snapshot();
    ASSERT_TRUE(snapshot) << domain.ProjectAssets().Diagnostic();
    ASSERT_TRUE(domain.EndFrame().IsOk());
    EXPECT_EQ(domain.ProjectAssets().Snapshot(), snapshot);
    ASSERT_TRUE(domain.BeginFrame(sceneWorld).IsOk());
    ASSERT_TRUE(domain.AbortFrame().IsOk());
    EXPECT_EQ(domain.ProjectAssets().Snapshot(), snapshot);
    domain.Shutdown();
}

TEST_F(EditorProjectAssetsTest, RefreshPreservesValidForwardNavigation) {
    asset_database::ProjectAssetCatalog data;
    data.contentRoot = project.contentRoot;
    data.projectRoot = project.projectRoot;
    data.folders = {"", "Meshes", "Textures"};
    auto catalog = EditorAssetBrowserCatalog::FromCatalog(data);
    ASSERT_TRUE(catalog.IsOk());
    EditorAssetBrowserProductState state;
    state.currentFolderId = "content:/Meshes";
    state.history = {"content:/", state.currentFolderId, "content:/Textures"};
    state.historyIndex = 1;
    ReconcileEditorAssetBrowserState(catalog.Unwrap(), state);
    EXPECT_EQ(state.historyIndex, 1U);
    EXPECT_EQ(state.history.size(), 3U);
    auto projected = EditorAssetBrowserProjection::Project(catalog.Unwrap(), state);
    ASSERT_TRUE(projected.IsOk());
    EXPECT_TRUE(projected.Unwrap().Model().canNavigateForward);
}

TEST_F(EditorProjectAssetsTest, RemovedFolderReturnsToExistingAncestorAndPrunesHistory) {
    asset_database::ProjectAssetCatalog data;
    data.contentRoot = project.contentRoot;
    data.projectRoot = project.projectRoot;
    data.folders = {"", "Meshes"};
    auto catalog = EditorAssetBrowserCatalog::FromCatalog(data);
    ASSERT_TRUE(catalog.IsOk());
    EditorAssetBrowserProductState state;
    state.currentFolderId = "content:/Meshes/Removed";
    state.history = {"content:/", "content:/Meshes", state.currentFolderId};
    state.historyIndex = 2;
    state.collapsedFolderIds.insert(state.currentFolderId);
    ReconcileEditorAssetBrowserState(catalog.Unwrap(), state);
    EXPECT_EQ(state.currentFolderId, "content:/Meshes");
    EXPECT_EQ(state.history.size(), 2U);
    EXPECT_TRUE(state.collapsedFolderIds.empty());
    EXPECT_TRUE(ValidateEditorAssetBrowserProductState(catalog.Unwrap(), state).IsOk());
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
    ASSERT_TRUE(assets.Move("asset:" + core::FormatGuid(id), "Models/renamed.gltf").IsOk());
    Complete();
    const auto& catalog = assets.Snapshot()->catalog;
    EXPECT_TRUE(std::ranges::any_of(catalog.assets, [&](const auto& record) {
        return record.assetId == id && record.sourcePath == "Content/Models/renamed.gltf";
    }));
    EXPECT_EQ(oldPath, registry.GetPath(id).Unwrap());
    EXPECT_TRUE(assets.Snapshot()->reloadRequired.empty());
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
    const auto stableId = "asset:" + core::FormatGuid(id);
    const auto artifactPath = std::string(registry.GetPath(id).Unwrap());
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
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
    const auto stableId = "asset:" + core::FormatGuid(id);
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    core::TypeRegistry types;
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    auto mesh = world.AddComponent<scene::MeshRenderer>(entity.Unwrap());
    ASSERT_TRUE(mesh.IsOk());
    mesh.Unwrap().get().meshRef.assetId = id;
    ASSERT_TRUE(assets.Trash(stableId, sceneWorld, types).IsOk());
    Complete(true);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "mesh.gltf"));
    scene::SceneSerializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(project.contentRoot / "Saved.ductscene", bytes.Unwrap()).IsOk());
    ecs::World empty;
    scene::SceneWorld emptyScene(empty);
    ASSERT_TRUE(assets.Trash(stableId, emptyScene, types).IsOk());
    Complete(true);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "mesh.gltf"));
    EXPECT_FALSE(assets.IsSceneMutationBlocked());
}

TEST_F(EditorProjectAssetsTest, MeshPlacementValidatesSessionSourceAndRuntimeGeneration) {
    WriteMeshSource();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    ASSERT_TRUE(assets.ImportSource(project.contentRoot / "mesh.gltf", {}).IsOk());
    Complete();
    const auto id =
        asset_database::LoadSourceMeta(project.contentRoot / "mesh.gltf").Unwrap().assetId;
    const EditorAssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    resource::ResourceRegistry resources(vfs);
    auto prepared = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    EXPECT_EQ(prepared.Unwrap().meshId, id);
    EXPECT_FALSE(prepared.Unwrap().materialId.IsNull());
    auto stale = payload;
    ++stale.sessionEpoch;
    EXPECT_TRUE(assets.PrepareMeshPlacement(stale, resources).IsErr());
    stale = payload;
    stale.projectId = core::GenerateProjectIdV4();
    EXPECT_TRUE(assets.PrepareMeshPlacement(stale, resources).IsErr());
    ASSERT_TRUE(assets.Reimport("asset:" + core::FormatGuid(id)).IsOk());
    Complete();
    EXPECT_TRUE(assets.PrepareMeshPlacement(payload, resources).IsErr());
    assets.Close();
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    Complete();
    EXPECT_TRUE(assets.PrepareMeshPlacement(payload, resources).IsErr());
    const EditorAssetDragPayload reopened{project.id, assets.Snapshot()->sessionEpoch, id};
    auto current = assets.PrepareMeshPlacement(reopened, resources);
    ASSERT_TRUE(current.IsOk()) << current.GetError().Message();
    ASSERT_TRUE(io::WriteTextFileAtomic(project.contentRoot / "mesh.gltf", "changed").IsOk());
    EXPECT_TRUE(assets.PrepareMeshPlacement(reopened, resources).IsErr());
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
    test_support::EditorBoxResourceHarness resources;
    ASSERT_TRUE(resources.Initialize().IsOk());
    ASSERT_TRUE(resources.vfs.Mount({"/project", project.contentRoot}).IsOk());
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    app::EngineContext engine{};
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.world = &world;
    engine.sceneWorld = &sceneWorld;
    resources.Bind(engine);
    EditorDomainSession domain;
    auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    ASSERT_TRUE(resources.assets.IsRegistered(id));
    ASSERT_TRUE(domain.ProjectAssets().Snapshot());
    const EditorAssetDragPayload payload{project.id,
                                         domain.ProjectAssets().Snapshot()->sessionEpoch, id};
    ASSERT_TRUE(domain.BeginFrame(sceneWorld).IsOk());
    auto placed = domain.PlaceAsset(payload, {2.0F, 0.0F, 3.0F});
    ASSERT_TRUE(placed.IsOk()) << placed.GetError().Message();
    ASSERT_TRUE(domain.EditContext().selection.primary);
    const auto entity = *domain.EditContext().selection.primary;
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId);
    const auto* renderer = world.TryGetComponent<scene::MeshRenderer>(entity);
    ASSERT_NE(renderer, nullptr);
    EXPECT_EQ(renderer->meshRef.assetId, id);
    const auto materialId = renderer->materialRef.assetId;
    auto* document = domain.Documents().GetActiveDocument();
    ASSERT_NE(document, nullptr);
    ASSERT_TRUE(document->CommandStack().Undo(document->CommandContext()).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(*sceneId));
    ASSERT_TRUE(document->CommandStack().Redo(document->CommandContext()).IsOk());
    ASSERT_TRUE(sceneWorld.FindBySceneId(*sceneId));
    ASSERT_TRUE(document->Save().IsOk());
    EXPECT_FALSE(document->IsDirty());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Shutdown();
    ecs::World reopenedWorld;
    scene::SceneWorld reopenedScene(reopenedWorld);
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
    EXPECT_EQ(reopenedRenderer->materialRef.assetId, materialId);
    ASSERT_TRUE(domain.BeginFrame(reopenedScene).IsOk());
    EXPECT_TRUE(domain.PlaceAsset(payload, {}).IsErr());
    EXPECT_FALSE(domain.Documents().GetActiveDocument()->IsDirty());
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
    const auto stableId = "asset:" + core::FormatGuid(id);
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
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

TEST_F(EditorProjectAssetsTest, PlacementRejectsMultipleSubmeshesAndMissingArtifact) {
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
    resource::ResourceRegistry resources(vfs);
    const EditorAssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    auto placed = assets.PrepareMeshPlacement(payload, resources);
    ASSERT_TRUE(placed.IsErr());
    EXPECT_NE(placed.GetError().Message().find("submesh"), std::string_view::npos);
    const auto& records = assets.Snapshot()->catalog.assets;
    const auto root = std::ranges::find_if(records, [&](const auto& r) { return r.assetId == id; });
    ASSERT_NE(root, records.end());
    ASSERT_TRUE(std::filesystem::remove(project.projectRoot / root->artifact->latestOutputPath));
    EXPECT_TRUE(assets.PrepareMeshPlacement(payload, resources).IsErr());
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
    resource::ResourceRegistry resources(vfs);
    const EditorAssetDragPayload payload{project.id, assets.Snapshot()->sessionEpoch, id};
    EXPECT_TRUE(assets.PrepareMeshPlacement(payload, resources).IsErr());
}

} // namespace duct::editor
