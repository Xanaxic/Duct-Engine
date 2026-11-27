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

} // namespace duct::editor
