#include "editor-app/app/product/editor_asset_browser_folder_edit.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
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
#include <cstring>
#include <filesystem>
#include <ranges>
#include <string>
#include <string_view>

namespace duct::editor {
namespace {

TEST(EditorAssetBrowserFolderEdit, NextLabelUsesDefaultThenOrdinals) {
    EXPECT_EQ(NextNewFolderLabel({}), kEditorAssetBrowserNewFolderLabel);
    const std::array<std::string_view, 1> taken{kEditorAssetBrowserNewFolderLabel};
    EXPECT_EQ(NextNewFolderLabel(taken), "New Folder (2)");
    const std::array<std::string_view, 2> takenTwo{kEditorAssetBrowserNewFolderLabel, "New Folder (2)"};
    EXPECT_EQ(NextNewFolderLabel(takenTwo), "New Folder (3)");
}

TEST(EditorAssetBrowserFolderEdit, RejectsIllegalFolderNames) {
    EXPECT_TRUE(FolderNameIsLegal("Models"));
    EXPECT_FALSE(FolderNameIsLegal(""));
    EXPECT_FALSE(FolderNameIsLegal("."));
    EXPECT_FALSE(FolderNameIsLegal(".."));
    EXPECT_FALSE(FolderNameIsLegal("a/b"));
    EXPECT_FALSE(FolderNameIsLegal("a\\b"));
}

TEST(EditorAssetBrowserFolderEdit, PendingRenameSurvivesRevisionAndKeepsFolderOnIllegalOrEscape) {
    auto created = tests::TempDir::Create("editor_asset_browser_folder_edit");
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
    EditorProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();
    auto scanned = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(scanned.IsOk()) << scanned.GetError().Message();
    auto catalog = std::move(scanned).Unwrap();
    const auto siblings = SiblingFolderLabels(catalog, std::string(kEditorProjectContentRootId));
    const auto label = NextNewFolderLabel(siblings);
    const auto folderId = MakeContentFolderStableId(kEditorProjectContentRootId, label);
    auto relativeResult = ContentRelativeFolderPath(folderId);
    ASSERT_TRUE(relativeResult.IsOk()) << relativeResult.GetError().Message();
    const auto relative = relativeResult.Unwrap();
    EditorAssetBrowserFolderEdit edit{
        .folderId = folderId,
        .parentFolderId = std::string(kEditorProjectContentRootId),
        .previousName = label,
        .draft = label,
        .kind = EditorAssetBrowserFolderEditKind::Created,
        .awaitingCatalog = true,
        .sessionEpoch = assets.Snapshot()->sessionEpoch,
        .submittedRevision = assets.Snapshot()->revision,
    };
    ASSERT_TRUE(assets.CreateFolder(relative).IsOk());
    EXPECT_TRUE(edit.awaitingCatalog);
    EXPECT_EQ(edit.folderId, folderId);
    pump();
    auto afterCreate = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(afterCreate.IsOk()) << afterCreate.GetError().Message();
    catalog = std::move(afterCreate).Unwrap();
    EXPECT_TRUE(CatalogHasFolder(catalog, edit.folderId));
    EXPECT_GT(assets.Snapshot()->revision, edit.submittedRevision);
    edit.awaitingCatalog = false;

    ASSERT_TRUE(assets.RenameFolder(relative, "..").IsErr());
    EXPECT_FALSE(FolderNameIsLegal(".."));
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / label));
    EXPECT_TRUE(CatalogHasFolder(catalog, edit.folderId));
    edit.draft = "..";
    EXPECT_EQ(edit.folderId, folderId);

    edit.draft.clear();
    EXPECT_FALSE(FolderNameIsLegal(edit.draft));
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

TEST(EditorAssetBrowserFolderEdit, FolderTrashConfirmationListsEntriesAndBlocksWriterOnPreviewError) {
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
    EditorProjectAssets assets;
    ASSERT_TRUE(assets.Open(project, jobs).IsOk());
    auto pump = [&] {
        ASSERT_TRUE(jobs.PumpMainThreadJobs().IsOk());
        auto polled = assets.Poll();
        ASSERT_TRUE(polled.IsOk()) << polled.GetError().Message();
        ASSERT_FALSE(assets.IsScanning());
    };
    pump();

    EditorFolderTrashPreview listingPreview;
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
    ASSERT_TRUE(io::WriteTextFileAtomic(project.contentRoot / "Loose" / "orphan.glb", "glb").IsOk());
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    core::TypeRegistry types;
    auto blocked = PrepareFolderTrashConfirmation(assets, "content:/Loose", sceneWorld, types, {});
    ASSERT_TRUE(blocked.IsOk()) << blocked.GetError().Message();
    EXPECT_FALSE(blocked.Unwrap().canCommit);
    EXPECT_NE(blocked.Unwrap().listing.find("unregistered"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Loose" / "orphan.glb"));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorAssetBrowserFolderEdit, SuccessfulFolderDeleteHidesLiveCardsAndFillsTrashView) {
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
    EditorProjectAssets assets;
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
    scene::SceneWorld sceneWorld(world);
    core::TypeRegistry types;
    scene::SceneSerializer serializer(types);
    auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    const auto scenePath = project.contentRoot / "Scenes" / "Main.ductscene";
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, bytes.Unwrap()).IsOk());
    ASSERT_TRUE(assets.RegisterAuthoredSource(scenePath).IsOk());
    pump();
    auto prepared =
        PrepareFolderTrashConfirmation(assets, "content:/Scenes", sceneWorld, types, {});
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    ASSERT_TRUE(prepared.Unwrap().canCommit) << prepared.Unwrap().listing;
    EXPECT_NE(prepared.Unwrap().listing.find("Main.ductscene"), std::string::npos);
    EXPECT_NE(prepared.Unwrap().listing.find("Scene"), std::string::npos);
    ASSERT_TRUE(assets.TrashFolder("Scenes", sceneWorld, types).IsOk());
    pump();
    EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Scenes"));
    auto catalog = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(catalog.IsOk()) << catalog.GetError().Message();
    EditorAssetBrowserProductState live;
    live.currentFolderId = std::string(kEditorProjectContentRootId);
    auto liveProjected = EditorAssetBrowserProjection::Project(catalog.Unwrap(), live);
    ASSERT_TRUE(liveProjected.IsOk()) << liveProjected.GetError().Message();
    EXPECT_FALSE(std::ranges::any_of(liveProjected.Unwrap().Model().assets, [](const auto& asset) {
        return asset.label == "Main" || asset.trashed;
    }));
    EditorAssetBrowserProductState trash;
    trash.currentFolderId = std::string(kEditorProjectTrashRootId);
    trash.history = {std::string(kEditorProjectContentRootId),
                     std::string(kEditorProjectTrashRootId)};
    trash.historyIndex = 1;
    auto trashProjected = EditorAssetBrowserProjection::Project(catalog.Unwrap(), trash);
    ASSERT_TRUE(trashProjected.IsOk()) << trashProjected.GetError().Message();
    const auto trashRow = std::ranges::find_if(
        trashProjected.Unwrap().Model().assets, [](const auto& asset) {
            return asset.label == "Main" && asset.trashed && asset.type == "Scene";
        });
    ASSERT_NE(trashRow, trashProjected.Unwrap().Model().assets.end());
    ASSERT_TRUE(assets.Restore(std::string(trashRow->stableId)).IsOk());
    pump();
    EXPECT_TRUE(std::filesystem::exists(scenePath));
    auto restoredCatalog = EditorAssetBrowserCatalog::FromCatalog(assets.Snapshot()->catalog);
    ASSERT_TRUE(restoredCatalog.IsOk()) << restoredCatalog.GetError().Message();
    auto restoredLive = EditorAssetBrowserProjection::Project(restoredCatalog.Unwrap(), live);
    ASSERT_TRUE(restoredLive.IsOk()) << restoredLive.GetError().Message();
    EXPECT_TRUE(std::ranges::any_of(restoredLive.Unwrap().Model().assets, [](const auto& asset) {
        return asset.label == "Main" && !asset.trashed && asset.type == "Scene";
    }));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

TEST(EditorAssetBrowserFolderEdit, ExternalReferencePreviewDoesNotTrashFolder) {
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
    EditorProjectAssets assets;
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
    scene::SceneWorld sceneWorld(world);
    core::TypeRegistry types;
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    auto mesh = world.AddComponent<scene::MeshRenderer>(entity.Unwrap());
    ASSERT_TRUE(mesh.IsOk());
    mesh.Unwrap().get().meshRef.assetId = id;
    scene::SceneSerializer serializer(types);
    auto sceneBytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(sceneBytes.IsOk());
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(project.contentRoot / "Outside.ductscene", sceneBytes.Unwrap())
            .IsOk());
    ecs::World empty;
    scene::SceneWorld emptyScene(empty);
    auto blocked =
        PrepareFolderTrashConfirmation(assets, "content:/Meshes", emptyScene, types, {});
    ASSERT_TRUE(blocked.IsOk()) << blocked.GetError().Message();
    EXPECT_FALSE(blocked.Unwrap().canCommit);
    EXPECT_NE(blocked.Unwrap().listing.find("Outside.ductscene"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(meshes / "mesh.gltf"));
    EXPECT_FALSE(std::filesystem::exists(project.projectRoot / ".duct/trash" /
                                         core::FormatGuid(id) / "record.json"));
    assets.Close();
    ASSERT_TRUE(jobs.Shutdown().IsOk());
}

} // namespace
} // namespace duct::editor
