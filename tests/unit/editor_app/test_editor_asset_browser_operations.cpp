#include "editor-app/app/product/editor_asset_browser_name_edit.h"
#include "editor-app/app/product/editor_asset_browser_path_form.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/project_id.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/resource/asset_registry.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/asset_database.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <thread>

namespace duct::editor {
namespace {

TEST(EditorAssetBrowserOperations, NextLabelUsesDefaultThenOrdinals) {
    EXPECT_EQ(NextNewFolderLabel({}), kAssetBrowserNewFolderLabel);
    const std::array<std::string_view, 1> taken{kAssetBrowserNewFolderLabel};
    EXPECT_EQ(NextNewFolderLabel(taken), "New Folder (2)");
    const std::array<std::string_view, 2> takenTwo{kAssetBrowserNewFolderLabel, "New Folder (2)"};
    EXPECT_EQ(NextNewFolderLabel(takenTwo), "New Folder (3)");
}

TEST(EditorAssetBrowserOperations, NextLabelSkipsCaseInsensitiveCollision) {
    const std::array<std::string_view, 1> taken{"new folder"};
#if defined(_WIN32)
    EXPECT_TRUE(asset_database::ContentNamesCollide("New Folder", "new folder"));
    EXPECT_EQ(NextNewFolderLabel(taken), "New Folder (2)");
#else
    EXPECT_FALSE(asset_database::ContentNamesCollide("New Folder", "new folder"));
    EXPECT_EQ(NextNewFolderLabel(taken), kAssetBrowserNewFolderLabel);
#endif
}

TEST(EditorAssetBrowserOperations, RejectsIllegalFolderNames) {
    for (const auto* name : {"CON", "nul.txt", "Lpt9.mesh", "bad.", "bad ", "a:b", "a?b"})
        EXPECT_TRUE(asset_database::ValidateContentName(name).IsErr()) << name;
    EXPECT_TRUE(asset_database::ValidateContentName("模型").IsOk());
    EXPECT_TRUE(asset_database::ValidateContentName("日本語").IsOk());
    EXPECT_TRUE(asset_database::ValidateContentName("cafe\xCC\x81").IsOk());
    EXPECT_TRUE(asset_database::ValidateContentName(std::string("a\0b", 3)).IsErr());
    EXPECT_TRUE(asset_database::ValidateContentName(std::string("\xFF", 1)).IsErr());
    EXPECT_TRUE(asset_database::ValidateContentName("Models").IsOk());
    EXPECT_FALSE(asset_database::ValidateContentName("").IsOk());
    EXPECT_FALSE(asset_database::ValidateContentName(".").IsOk());
    EXPECT_FALSE(asset_database::ValidateContentName("..").IsOk());
    EXPECT_FALSE(asset_database::ValidateContentName("a/b").IsOk());
    EXPECT_FALSE(asset_database::ValidateContentName("a\\b").IsOk());
}

TEST(EditorAssetBrowserOperations, PendingRenameSurvivesRevisionAndKeepsFolderOnIllegalOrEscape) {
    auto created = tests::TempDir::Create("editor_asset_browser_name_edit");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();
    auto scanned = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    const auto siblings = SiblingFolderLabels(catalog, std::string(kProjectContentRootId));
    const auto label = NextNewFolderLabel(siblings);
    const auto folderId = MakeContentFolderStableId(kProjectContentRootId, label);
    auto relativeResult = ContentRelativeFolderPath(folderId);
    ASSERT_TRUE(relativeResult.IsOk()) << relativeResult.GetError().Message();
    const auto relative = relativeResult.Unwrap();
    AssetBrowserNameEdit edit{
        .itemId = folderId,
        .parentFolderId = std::string(kProjectContentRootId),
        .previousName = label,
        .draft = label,
        .kind = AssetBrowserNameEditKind::CreatedFolder,
        .awaitingCatalog = true,
        .sessionEpoch = assets.Snapshot()->sessionEpoch,
        .operationId = assets.Snapshot()->revision,
    };
    ASSERT_TRUE(assets.CreateFolder(relative).IsOk());
    EXPECT_TRUE(edit.awaitingCatalog);
    EXPECT_EQ(edit.itemId, folderId);
    pump();
    auto afterCreate = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(afterCreate.IsOk()) << afterCreate.GetError().Message();
    catalog = std::move(afterCreate).Unwrap();
    EXPECT_TRUE(CatalogHasFolder(catalog, edit.itemId));
    EXPECT_GT(assets.Snapshot()->revision, edit.operationId);
    edit.awaitingCatalog = false;

    ASSERT_TRUE(assets.RenameFolder(relative, "..").IsErr());
    EXPECT_FALSE(asset_database::ValidateContentName("..").IsOk());
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / label));
    EXPECT_TRUE(CatalogHasFolder(catalog, edit.itemId));
    edit.draft = "..";
    EXPECT_EQ(edit.itemId, folderId);

    edit.draft.clear();
    EXPECT_FALSE(asset_database::ValidateContentName(edit.draft).IsOk());
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / label));

    edit = {};
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / label));
    ASSERT_TRUE(io::WriteTextFileAtomic(project.contentRoot / label / "notes.txt", "keep").IsOk());
    ASSERT_TRUE(assets.RenameFolder(relative, "Models").IsOk());
    pump();
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / label));
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Models" / "notes.txt"));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorAssetBrowserOperations,
     FolderTrashConfirmationListsEntriesAndBlocksWriterOnPreviewError) {
    auto created = tests::TempDir::Create("editor_asset_browser_folder_trash_block");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();

    FolderTrashPreview listingPreview;
    listingPreview.folderName = "Meshes";
    listingPreview.entries.push_back(
        {.sourcePath = "Content/Meshes/mesh.gltf", .typeName = "Static Mesh"});
    listingPreview.entries.push_back(
        {.sourcePath = "Content/Meshes/Main.ductscene", .typeName = "Scene"});
    const auto listing = FormatFolderTrashConfirmation(listingPreview);
    EXPECT_NE(listing.find("Meshes"), std::string::npos);
    EXPECT_NE(listing.find("Static Mesh"), std::string::npos);
    EXPECT_NE(listing.find("Scene"), std::string::npos);
    EXPECT_NE(listing.find("Content/Meshes/mesh.gltf"), std::string::npos);
    EXPECT_NE(listing.find("Content/Meshes/Main.ductscene"), std::string::npos);

    ASSERT_TRUE(assets.CreateFolder("Loose").IsOk());
    pump();
    ASSERT_TRUE(
        io::WriteTextFileAtomic(project.contentRoot / "Loose" / "orphan.glb", "glb").IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    auto blocked = PrepareFolderTrashConfirmation(assets, "content:/Loose", sceneWorld, types, {});
    ASSERT_TRUE(blocked.IsOk()) << blocked.GetError().Message();
    EXPECT_FALSE(blocked.Unwrap().dialog.canCommit);
    pump();
    ASSERT_TRUE(assets.TrashPreview());
    EXPECT_NE(assets.TrashPreview()->error.find("unregistered"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Loose" / "orphan.glb"));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorAssetBrowserOperations, SuccessfulFolderDeleteHidesLiveCardsAndFillsTrashView) {
    auto created = tests::TempDir::Create("editor_asset_browser_folder_trash_commit");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();
    ASSERT_TRUE(assets.CreateFolder("Scenes").IsOk());
    pump();
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes" / "Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    pump();
    auto prepared =
        PrepareFolderTrashConfirmation(assets, "content:/Scenes", sceneWorld, types, {});
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    EXPECT_FALSE(prepared.Unwrap().dialog.canCommit);
    pump();
    ASSERT_TRUE(assets.TrashPreview()->preview) << assets.TrashPreview()->error;
    const auto listing = FormatFolderTrashConfirmation(*assets.TrashPreview()->preview);
    EXPECT_NE(listing.find("Main.ductscene"), std::string::npos);
    EXPECT_NE(listing.find("Scene"), std::string::npos);
    ASSERT_TRUE(assets.TrashFolder("Scenes", sceneWorld, types).IsOk());
    pump();
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Scenes"));
    auto catalog = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    AssetBrowserProductState live;
    live.currentFolderId = std::string(kProjectContentRootId);
    auto liveProjected = AssetBrowserProjection::Project(catalog.Unwrap(), live);
    ASSERT_TRUE(liveProjected.IsOk()) << liveProjected.GetError().Message();
    const auto main =
        std::ranges::find_if(liveProjected.Unwrap().Model().assets, [](const auto& asset) {
            return asset.label == "Main" && asset.trashed;
        });
    ASSERT_NE(main, liveProjected.Unwrap().Model().assets.end());
    EXPECT_FALSE(liveProjected.Unwrap().HasAsset(main->stableId));
    AssetBrowserProductState trash;
    trash.currentFolderId = std::string(kProjectTrashRootId);
    trash.history = {std::string(kProjectContentRootId), std::string(kProjectTrashRootId)};
    trash.historyIndex = 1;
    auto trashProjected = AssetBrowserProjection::Project(catalog.Unwrap(), trash);
    ASSERT_TRUE(trashProjected.IsOk()) << trashProjected.GetError().Message();
    const auto trashRow =
        std::ranges::find_if(trashProjected.Unwrap().Model().assets, [](const auto& asset) {
            return asset.label == "Main" && asset.trashed && asset.type == "Scene";
        });
    ASSERT_NE(trashRow, trashProjected.Unwrap().Model().assets.end());
    auto restoredId = AssetIdFromBrowserKey(trashRow->stableId);
    ASSERT_TRUE(restoredId.IsOk()) << restoredId.GetError().Message();
    ASSERT_TRUE(assets.Restore(std::move(restoredId).Unwrap()).IsOk());
    pump();
    EXPECT_TRUE(std::filesystem::exists(scenePath));
    auto restoredCatalog = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(restoredCatalog.IsOk()) << restoredCatalog.GetError().Message();
    auto restoredLive = AssetBrowserProjection::Project(restoredCatalog.Unwrap(), live);
    ASSERT_TRUE(restoredLive.IsOk()) << restoredLive.GetError().Message();
    EXPECT_TRUE(std::ranges::any_of(restoredLive.Unwrap().Model().assets, [](const auto& asset) {
        return asset.label == "Main" && !asset.trashed && asset.type == "Scene";
    }));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorAssetBrowserOperations, ExternalReferencePreviewDoesNotTrashFolder) {
    auto created = tests::TempDir::Create("editor_asset_browser_folder_trash_ref");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    const auto meshes = project.contentRoot / "Meshes";
    ASSERT_TRUE(std::filesystem::create_directory(meshes));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(
            meshes / "mesh.gltf",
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
    ASSERT_TRUE(io::WriteBinaryFileAtomic(meshes / "mesh.bin", bytes).IsOk());

    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    io::VFS vfs;
    resource::AssetRegistry registry;
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();
    ASSERT_TRUE(assets.ImportSource(meshes / "mesh.gltf", {}).IsOk());
    pump();
    const auto id = asset_database::LoadSourceMeta(meshes / "mesh.gltf").Unwrap().assetId;
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    auto mesh = world.AddComponent<scene::MeshRenderer>(entity.Unwrap());
    ASSERT_TRUE(mesh.IsOk());
    mesh.Unwrap().get().meshRef.assetId = id;
    scene::Serializer serializer(types);
    auto sceneBytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(sceneBytes.IsOk());
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(project.contentRoot / "Outside.ductscene", sceneBytes.Unwrap())
            .IsOk());
    ecs::World empty;
    scene::World emptyScene(empty);
    auto blocked = PrepareFolderTrashConfirmation(assets, "content:/Meshes", emptyScene, types, {});
    ASSERT_TRUE(blocked.IsOk()) << blocked.GetError().Message();
    EXPECT_FALSE(blocked.Unwrap().dialog.canCommit);
    pump();
    ASSERT_TRUE(assets.TrashPreview());
    EXPECT_NE(assets.TrashPreview()->error.find("Outside.ductscene"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(meshes / "mesh.gltf"));
    EXPECT_FALSE(std::filesystem::exists(project.projectRoot / ".duct/trash" /
                                         core::FormatGuid(id) / "record.json"));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorAssetBrowserOperations, PreviewReturnsImmediatelyAndCancelDoesNotDelete) {
    auto created = tests::TempDir::Create("editor_asset_browser_folder_trash_cancel");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Props"));
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 1}).IsOk());
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    ASSERT_TRUE(assets.CompleteInitialQuery().IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    auto prepared = PrepareFolderTrashConfirmation(assets, "content:/Props", sceneWorld, types, {});
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    auto confirmation = std::move(prepared).Unwrap();
    EXPECT_EQ(confirmation.dialog.phase, AssetPathDialogPhase::Preparing);
    EXPECT_EQ(confirmation.dialog.status, kAssetBrowserPreparingFolderDeletion);
    EXPECT_TRUE(confirmation.dialog.listing.empty());
    EXPECT_FALSE(confirmation.dialog.canCommit);
    EXPECT_NE(confirmation.dialog.previewRequestId, 0U);
    EXPECT_TRUE(assets.IsScanning());
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Props"));
    ASSERT_TRUE(assets.Snapshot());
    EXPECT_EQ(assets.Snapshot()->sessionEpoch, confirmation.dialog.sessionEpoch);
    assets.CancelTrashPreview(confirmation.dialog.previewRequestId);
    for (int attempt = 0; attempt < 2000 && assets.IsScanning(); ++attempt) {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        ASSERT_TRUE(assets.Poll().IsOk());
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_FALSE(assets.IsScanning());
    EXPECT_FALSE(assets.TrashPreview());
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Props"));
    EXPECT_FALSE(std::filesystem::exists(project.projectRoot / ".duct/asset-transaction.json"));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorAssetBrowserOperations, ClosedSessionDoesNotPublishLatePreview) {
    auto created = tests::TempDir::Create("editor_asset_browser_folder_trash_close");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot / "Props"));
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.workerCount = 1}).IsOk());
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    ASSERT_TRUE(assets.CompleteInitialQuery().IsOk());
    ecs::World world;
    scene::World sceneWorld(world);
    core::TypeRegistry types;
    auto prepared = PrepareFolderTrashConfirmation(assets, "content:/Props", sceneWorld, types, {});
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    const auto requestId = prepared.Unwrap().dialog.previewRequestId;
    EXPECT_NE(requestId, 0U);
    assets.Close();
    EXPECT_FALSE(assets.TrashPreview());
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Props"));
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorAssetBrowserOperations, NewReferenceAfterPreviewBlocksDeleteAndKeepsError) {
    auto created = tests::TempDir::Create("editor_asset_browser_folder_trash_stale");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    const auto meshes = project.contentRoot / "Meshes";
    ASSERT_TRUE(std::filesystem::create_directory(meshes));
    ASSERT_TRUE(
        io::WriteTextFileAtomic(
            meshes / "mesh.gltf",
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
    ASSERT_TRUE(io::WriteBinaryFileAtomic(meshes / "mesh.bin", bytes).IsOk());

    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    io::VFS vfs;
    resource::AssetRegistry registry;
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs, &registry, &vfs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();
    ASSERT_TRUE(assets.ImportSource(meshes / "mesh.gltf", {}).IsOk());
    pump();
    const auto id = asset_database::LoadSourceMeta(meshes / "mesh.gltf").Unwrap().assetId;
    ecs::World world;
    scene::World emptyScene(world);
    core::TypeRegistry types;
    auto prepared =
        PrepareFolderTrashConfirmation(assets, "content:/Meshes", emptyScene, types, {});
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    auto dialog = std::move(prepared).Unwrap().dialog;
    EXPECT_EQ(dialog.phase, AssetPathDialogPhase::Preparing);
    pump();
    ASSERT_TRUE(PublishFolderTrashPreview(dialog, assets.TrashPreview()));
    EXPECT_EQ(dialog.phase, AssetPathDialogPhase::Ready);
    EXPECT_TRUE(dialog.canCommit);
    EXPECT_TRUE(dialog.error.empty());
    EXPECT_NE(dialog.listing.find("mesh.gltf"), std::string::npos);

    ecs::World referenced;
    scene::World referencedScene(referenced);
    auto entity = referencedScene.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    auto mesh = referenced.AddComponent<scene::MeshRenderer>(entity.Unwrap());
    ASSERT_TRUE(mesh.IsOk());
    mesh.Unwrap().get().meshRef.assetId = id;
    scene::Serializer serializer(types);
    auto sceneBytes = serializer.Save(referencedScene);
    ASSERT_TRUE(sceneBytes.IsOk());
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(project.contentRoot / "Outside.ductscene", sceneBytes.Unwrap())
            .IsOk());
    ASSERT_TRUE(assets.TrashFolder("Meshes", referencedScene, types).IsOk());
    dialog.operationId = assets.OperationReceipt().operationId;
    dialog.phase = AssetPathDialogPhase::Executing;
    ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
    auto finished = assets.Poll();
    ASSERT_TRUE(finished.IsErr());
    ASSERT_FALSE(assets.IsScanning());
    ApplyAssetOperationReceipt(dialog, assets.OperationReceipt(), assets.Diagnostic());
    EXPECT_EQ(dialog.phase, AssetPathDialogPhase::Failed);
    EXPECT_FALSE(dialog.canCommit);
    EXPECT_FALSE(dialog.refreshOnly);
    EXPECT_FALSE(dialog.error.empty());
    EXPECT_EQ(dialog.error.find("did not commit"), std::string::npos);
    EXPECT_NE(dialog.listing.find("mesh.gltf"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(meshes / "mesh.gltf"));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorAssetBrowserOperations, CommittedCatalogRefreshFailureIsRefreshOnly) {
    auto created = tests::TempDir::Create("editor_asset_browser_folder_refresh_fail");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&](bool expectFailure = false) {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        if (expectFailure)
            ASSERT_TRUE(polled.IsErr());
        else
            ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();
    const auto catalogRevision = assets.Snapshot()->revision;
    const auto trashRecord = project.projectRoot / ".duct/trash" /
                             core::FormatGuid(core::GenerateAssetIdV4()) / "record.json";
    ASSERT_TRUE(io::WriteTextFileAtomic(trashRecord, "invalid trash record").IsOk());
    ASSERT_TRUE(assets.CreateFolder("Published").IsOk());
    AssetPathDialogStatus dialog;
    dialog.sessionEpoch = assets.Snapshot()->sessionEpoch;
    dialog.operationId = assets.OperationReceipt().operationId;
    dialog.phase = AssetPathDialogPhase::Executing;
    dialog.listing = "Rename Published";
    pump(true);
    const auto& receipt = assets.OperationReceipt();
    EXPECT_EQ(receipt.commitState, AssetCommitState::Committed);
    EXPECT_EQ(receipt.catalogState, AssetCatalogState::Failed);
    ASSERT_TRUE(receipt.catalogError.has_value());
    EXPECT_EQ(receipt.catalogError->Code(), ErrorCode::InvalidData);
    EXPECT_EQ(receipt.catalogError->Subsystem(), ErrorSubsystem::Tooling);
    EXPECT_FALSE(receipt.catalogDiagnostic.empty());
    ApplyAssetOperationReceipt(dialog, receipt, assets.Diagnostic());
    EXPECT_EQ(dialog.phase, AssetPathDialogPhase::CatalogRefreshFailed);
    EXPECT_TRUE(dialog.refreshOnly);
    EXPECT_TRUE(dialog.canCommit);
    EXPECT_NE(dialog.error.find(kAssetBrowserCatalogRefreshFailed), std::string::npos);
    EXPECT_EQ(dialog.listing, "Rename Published");
    EXPECT_EQ(AssetPathDialogPrimaryLabel(asset_browser::Action::Trash, dialog), "Refresh");
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Published"));
    EXPECT_EQ(assets.Snapshot()->revision, catalogRevision);

    std::filesystem::remove_all(trashRecord.parent_path());
    ASSERT_TRUE(assets.Refresh().IsOk());
    pump();
    EXPECT_NE(std::ranges::find(assets.Snapshot()->catalog.folders, "Published"),
              assets.Snapshot()->catalog.folders.end());

    assets.Close();
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    pump();
    EXPECT_NE(std::ranges::find(assets.Snapshot()->catalog.folders, "Published"),
              assets.Snapshot()->catalog.folders.end());
    EXPECT_EQ(assets.OperationReceipt().commitState, AssetCommitState::NotCommitted);
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorAssetBrowserOperations, ReceiptIgnoresLateResultFromClosedSession) {
    AssetPathDialogStatus dialog;
    dialog.sessionEpoch = 3;
    dialog.operationId = 9;
    dialog.phase = AssetPathDialogPhase::Executing;
    AssetOperationReceipt late;
    late.terminal = true;
    late.sessionEpoch = 4;
    late.operationId = 9;
    late.commitState = AssetCommitState::Committed;
    late.catalogState = AssetCatalogState::Published;
    ApplyAssetOperationReceipt(dialog, late, "stale");
    EXPECT_EQ(dialog.phase, AssetPathDialogPhase::Executing);
    late.sessionEpoch = 3;
    late.operationId = 8;
    ApplyAssetOperationReceipt(dialog, late, "stale");
    EXPECT_EQ(dialog.phase, AssetPathDialogPhase::Executing);
}

TEST(EditorAssetBrowserOperations, BeginRenameRejectsMissingCatalog) {
    const auto begun = BeginRename("content:/Meshes", nullptr, false, false);
    EXPECT_EQ(begun.rejection, "Rename requires a catalog");
    EXPECT_FALSE(begun.edit.has_value());
}

TEST(EditorAssetBrowserOperations, BeginRenameRejectsContentRoot) {
    asset_database::Catalog source;
    source.folders = {"", "Meshes"};
    auto scanned = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    const auto begun = BeginRename(kProjectContentRootId, &catalog, false, false);
    EXPECT_EQ(begun.rejection, "Content root cannot be renamed");
    EXPECT_FALSE(begun.edit.has_value());
}

TEST(EditorAssetBrowserOperations, BeginAssetRenameReadsRegisteredAsset) {
    const auto assetId = core::GenerateAssetIdV4();
    asset_database::Catalog source;
    source.folders = {""};
    source.assets.push_back({
        .sourcePath = "Content/Meshes/hub.ductmesh",
        .assetId = assetId,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
    });
    auto scanned = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    const auto key = std::string(kAssetBrowserAssetKeyPrefix) + core::FormatGuid(assetId);
    const auto begun = BeginRename(key, &catalog, false, false);
    ASSERT_TRUE(begun.edit.has_value()) << begun.rejection;
    EXPECT_EQ(begun.edit->kind, AssetBrowserNameEditKind::Asset);
    EXPECT_EQ(begun.edit->itemId, key);
    EXPECT_EQ(begun.edit->previousName, "hub");
    EXPECT_EQ(begun.edit->draft, "hub");
    EXPECT_TRUE(begun.edit->focusRequested);
}

TEST(EditorAssetBrowserOperations, BeginAssetRenameRejectsUnavailableSource) {
    asset_database::Catalog source;
    source.folders = {""};
    source.assets.push_back({.sourcePath = "Content/loose.glb"});
    auto scanned = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    ASSERT_EQ(catalog.Assets().size(), 1U);
    const auto begun = BeginRename(catalog.Assets().front().stableId, &catalog, false, false);
    EXPECT_EQ(begun.rejection, "Asset cannot be renamed");
    EXPECT_FALSE(begun.edit.has_value());
}

TEST(EditorAssetBrowserOperations, BeginAssetRenameRejectsChildAsset) {
    const auto sourceId = core::GenerateAssetIdV4();
    const auto meshId = core::GenerateAssetIdV4();
    const auto materialId = core::GenerateAssetIdV4();
    asset_database::Catalog source;
    source.folders = {""};
    source.assets.push_back({
        .sourcePath = "Content/Meshes/helmet.glb",
        .assetId = meshId,
        .sourceAssetId = sourceId,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact = asset_database::AssetDatabaseEntry{.assetId = meshId,
                                                       .sourcePath = "Content/Meshes/helmet.glb",
                                                       .kind = resource::ManifestAssetKind::Mesh},
    });
    source.assets.push_back({
        .sourcePath = "Content/Meshes/helmet.glb",
        .subassetKey = "Material_0",
        .assetId = materialId,
        .sourceAssetId = sourceId,
        .identity = asset_database::AssetIdentityState::Valid,
        .artifactState = asset_database::AssetArtifactState::Recorded,
        .artifact =
            asset_database::AssetDatabaseEntry{.assetId = materialId,
                                               .sourcePath = "Content/Meshes/helmet.glb",
                                               .kind = resource::ManifestAssetKind::Material},
    });
    auto scanned = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    const auto child = std::ranges::find_if(
        catalog.Assets(), [](const auto& asset) { return !asset.parentStableId.empty(); });
    ASSERT_NE(child, catalog.Assets().end());
    const auto begun = BeginRename(child->stableId, &catalog, false, false);
    EXPECT_EQ(begun.rejection, "Child assets cannot be renamed");
    EXPECT_FALSE(begun.edit.has_value());
}

TEST(EditorAssetBrowserOperations, AssetRenameCommitsAndPollsToCatalog) {
    auto created = tests::TempDir::Create("editor_asset_browser_asset_rename");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Meshes"));
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    ecs::World world;
    scene::World sceneWorld(world);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    const auto scenePath = project.contentRoot / "Meshes" / "pivot.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    pump();
    auto scanned = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    const auto pivot = std::ranges::find(catalog.Assets(), "pivot", &ProjectContentAsset::label);
    ASSERT_NE(pivot, catalog.Assets().end());
    ASSERT_TRUE(pivot->sourceAvailable);

    auto begun = BeginRename(pivot->stableId, &catalog, false, false);
    ASSERT_TRUE(begun.edit.has_value()) << begun.rejection;
    std::optional<AssetBrowserNameEdit> edit = std::move(begun.edit);
    ApplyRenameDraft(*edit, "hub");
    std::string feedback;
    ASSERT_TRUE(CommitRename(edit, assets, feedback).IsOk()) << feedback;
    ASSERT_TRUE(edit.has_value());
    EXPECT_TRUE(edit->awaitingCatalog);
    pump();
    auto polled = PollNameEditAfterWrite(*edit, assets.Snapshot().get(), assets.OperationReceipt(),
                                         assets.Diagnostic());
    ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
    const auto after = std::move(polled).Unwrap();
    EXPECT_TRUE(after.clearEdit);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Meshes" / "hub.ductscene"));
    EXPECT_FALSE(std::filesystem::exists(scenePath));

    std::optional<AssetBrowserNameEdit> typedSuffix = AssetBrowserNameEdit{
        .itemId = pivot->stableId,
        .previousName = "hub",
        .draft = "rig.ductscene",
        .kind = AssetBrowserNameEditKind::Asset,
    };
    ASSERT_TRUE(CommitRename(typedSuffix, assets, feedback).IsOk()) << feedback;
    ASSERT_TRUE(typedSuffix.has_value());
    pump();
    auto typedPoll = PollNameEditAfterWrite(*typedSuffix, assets.Snapshot().get(),
                                            assets.OperationReceipt(), assets.Diagnostic());
    ASSERT_TRUE(typedPoll.IsOk()) << typedPoll.GetError().Message();
    EXPECT_TRUE(typedPoll.Unwrap().clearEdit);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Meshes" / "rig.ductscene"));
    EXPECT_FALSE(
        std::filesystem::exists(project.contentRoot / "Meshes" / "rig.ductscene.ductscene"));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorAssetBrowserOperations, CommitKeepsEditAndFocusWhenNameIsIllegal) {
    ProjectAssets assets;
    std::optional<AssetBrowserNameEdit> edit = AssetBrowserNameEdit{
        .itemId = "content:/Meshes",
        .parentFolderId = std::string(kProjectContentRootId),
        .previousName = "Meshes",
        .draft = "..",
        .kind = AssetBrowserNameEditKind::Folder,
    };
    std::string feedback;
    const auto committed = CommitRename(edit, assets, feedback);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    ASSERT_TRUE(edit.has_value());
    EXPECT_EQ(edit->draft, "..");
    EXPECT_TRUE(edit->focusRequested);
    EXPECT_FALSE(edit->awaitingCatalog);
    const auto invalid = asset_database::ValidateContentName("..");
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(feedback, FormatError(invalid.GetError()));
}

TEST(EditorAssetBrowserOperations, CommitRejectsWhileWaitingForCatalog) {
    ProjectAssets assets;
    std::optional<AssetBrowserNameEdit> edit = AssetBrowserNameEdit{
        .itemId = "content:/Meshes",
        .parentFolderId = std::string(kProjectContentRootId),
        .previousName = "Meshes",
        .draft = "Models",
        .kind = AssetBrowserNameEditKind::Folder,
        .awaitingCatalog = true,
    };
    std::string feedback;
    const auto committed = CommitRename(edit, assets, feedback);
    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_EQ(committed.GetError().Message(), "Rename commit requires an active rename");
    ASSERT_TRUE(edit.has_value());
    EXPECT_TRUE(edit->awaitingCatalog);
    EXPECT_TRUE(feedback.empty());
}

TEST(EditorAssetBrowserOperations, PollRestoresExistingRenameWhenWriteDoesNotCommit) {
    AssetBrowserNameEdit edit{
        .itemId = "content:/Meshes",
        .parentFolderId = std::string(kProjectContentRootId),
        .previousName = "Meshes",
        .draft = "Models",
        .kind = AssetBrowserNameEditKind::Folder,
        .awaitingCatalog = true,
        .sessionEpoch = 7,
        .operationId = 3,
    };
    ProjectAssetSnapshot snapshot;
    snapshot.sessionEpoch = 7;
    snapshot.catalog.folders = {"", "Meshes"};
    AssetOperationReceipt receipt;
    receipt.operationId = 3;
    receipt.sessionEpoch = 7;
    auto polled = PollNameEditAfterWrite(edit, &snapshot, receipt, "disk name collides");
    ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
    const auto after = std::move(polled).Unwrap();
    EXPECT_FALSE(after.clearEdit);
    EXPECT_FALSE(after.selectFolder);
    ASSERT_TRUE(after.feedback.has_value());
    EXPECT_EQ(*after.feedback, "disk name collides");
    EXPECT_FALSE(edit.awaitingCatalog);
    EXPECT_TRUE(edit.focusRequested);
    EXPECT_EQ(edit.draft, "Models");
}

TEST(EditorAssetBrowserOperations, PollClearsExpiredSessionWithoutSelecting) {
    AssetBrowserNameEdit edit{
        .itemId = "content:/Meshes",
        .parentFolderId = std::string(kProjectContentRootId),
        .previousName = "Meshes",
        .draft = "Models",
        .kind = AssetBrowserNameEditKind::Folder,
        .awaitingCatalog = true,
        .sessionEpoch = 7,
        .operationId = 3,
    };
    ProjectAssetSnapshot snapshot;
    snapshot.sessionEpoch = 8;
    snapshot.catalog.folders = {"", "Models"};
    AssetOperationReceipt receipt;
    receipt.terminal = true;
    receipt.operationId = 3;
    receipt.sessionEpoch = 7;
    receipt.commitState = AssetCommitState::Committed;
    receipt.catalogState = AssetCatalogState::Published;
    auto polled = PollNameEditAfterWrite(edit, &snapshot, receipt, {});
    ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
    const auto after = std::move(polled).Unwrap();
    EXPECT_TRUE(after.clearEdit);
    EXPECT_FALSE(after.selectFolder);
    ASSERT_TRUE(after.feedback.has_value());
    EXPECT_EQ(*after.feedback, "Asset project session changed");
}

TEST(EditorAssetBrowserOperations, BeginNewFolderRejectsMissingCatalog) {
    ProjectAssets assets;
    auto begun =
        BeginNewFolder(kProjectContentRootId, kProjectContentRootId, nullptr, assets, false);
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    const auto result = std::move(begun).Unwrap();
    EXPECT_EQ(result.rejection, "Folder creation requires a catalog");
    EXPECT_FALSE(result.edit.has_value());
    EXPECT_TRUE(result.parentId.empty());
}

TEST(EditorAssetBrowserOperations, BeginNewFolderRejectsBusyEdit) {
    ProjectAssets assets;
    auto begun =
        BeginNewFolder(kProjectContentRootId, kProjectContentRootId, nullptr, assets, true);
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    const auto result = std::move(begun).Unwrap();
    EXPECT_EQ(result.rejection, "Folder creation requires an idle project");
    EXPECT_FALSE(result.edit.has_value());
    EXPECT_TRUE(result.parentId.empty());
}

TEST(EditorAssetBrowserOperations, BeginNewFolderRejectsUnknownParent) {
    asset_database::Catalog source;
    source.folders = {"", "Meshes"};
    auto scanned = AssetBrowserCatalog::FromCatalog(source);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    ProjectAssets assets;
    auto begun = BeginNewFolder("content:/Missing", kProjectContentRootId, &catalog, assets, false);
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    const auto result = std::move(begun).Unwrap();
    EXPECT_EQ(result.rejection, "Folder creation target does not exist");
    EXPECT_FALSE(result.edit.has_value());
    EXPECT_TRUE(result.parentId.empty());
}

TEST(EditorAssetBrowserOperations, BeginNewFolderStartsEditAndAsksToNavigate) {
    auto created = tests::TempDir::Create("editor_asset_browser_begin_new_folder");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    config::Project project;
    project.id = core::GenerateProjectIdV4();
    project.name = "Test";
    project.projectRoot = directory.Path();
    project.contentRoot = directory.Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    ProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();
    ASSERT_TRUE(assets.CreateFolder("Meshes").IsOk());
    pump();
    auto scanned = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    auto begun = BeginNewFolder("content:/Meshes", kProjectContentRootId, &catalog, assets, false);
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto result = std::move(begun).Unwrap();
    EXPECT_TRUE(result.rejection.empty());
    EXPECT_TRUE(result.navigateToParent);
    EXPECT_EQ(result.parentId, "content:/Meshes");
    ASSERT_TRUE(result.edit.has_value());
    EXPECT_EQ(result.edit->kind, AssetBrowserNameEditKind::CreatedFolder);
    EXPECT_TRUE(result.edit->awaitingCatalog);
    EXPECT_EQ(result.edit->itemId, "content:/Meshes/New Folder");
    pump();
    auto afterCreate = AssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(afterCreate.IsOk()) << afterCreate.GetError().Message();
    EXPECT_TRUE(CatalogHasFolder(afterCreate.Unwrap(), result.edit->itemId));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

} // namespace
} // namespace duct::editor
