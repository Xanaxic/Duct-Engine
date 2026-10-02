#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "engine/ui/editor_documents/create_entity_command.h"
#include "engine/ui/editor_documents/reparent_entity_command.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include "engine/core/identity/asset_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/project_asset_write_session.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

struct SceneDocumentHarness {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    duct::scene::Serializer serializer{typeRegistry};
    duct::editor_framework::CommandStack commandStack;
};

} // namespace

TEST(EditorSceneDocument, SaveAsCancelKeepsUnsavedDirtySource) {
    SceneDocumentHarness harness;
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::Unsaved("Untitled.ductscene"), harness.sceneWorld,
        harness.serializer, harness.commandStack, std::nullopt, 7, true);
    ASSERT_TRUE(doc.IsOk()) << doc.GetError().Message();
    const auto originalId = doc.Unwrap()->Id();

    auto saved = doc.Unwrap()->SaveAs(std::nullopt);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Cancelled);
    EXPECT_EQ(doc.Unwrap()->Id(), originalId);
    EXPECT_EQ(doc.Unwrap()->Source().kind, duct::editor::SceneDocumentSourceKind::Unsaved);
    EXPECT_TRUE(doc.Unwrap()->IsDirty());
}

TEST(EditorSceneDocument, SaveAsInsideProjectContentUpdatesSourceIdAndSavePoint) {
    auto temp = duct::tests::TempDir::Create("editor_scene_document_save_as_project").Unwrap();
    const auto contentRoot = temp.Subpath("Content");
    const auto target = contentRoot / "Scenes" / "Saved.ductscene";
    SceneDocumentHarness harness;
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::Unsaved("Untitled.ductscene"), harness.sceneWorld,
        harness.serializer, harness.commandStack, contentRoot, 9, true, temp.Path());
    ASSERT_TRUE(doc.IsOk()) << doc.GetError().Message();
    ASSERT_TRUE(doc.Unwrap()->IsDirty());

    auto saved = doc.Unwrap()->SaveAs(target);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_EQ(doc.Unwrap()->Source().kind, duct::editor::SceneDocumentSourceKind::ProjectSceneFile);
    EXPECT_EQ(doc.Unwrap()->Source().projectRelativePath.generic_string(),
              "Scenes/Saved.ductscene");
    EXPECT_EQ(doc.Unwrap()->DisplayName(), "Saved.ductscene");
    EXPECT_TRUE(doc.Unwrap()->SourcePath().has_value());
    EXPECT_TRUE(doc.Unwrap()->Id().IsPersistent());
    EXPECT_EQ(doc.Unwrap()->Id().projectRelativeSourcePath, "Scenes/Saved.ductscene");
    EXPECT_FALSE(doc.Unwrap()->IsDirty());
    EXPECT_TRUE(std::filesystem::exists(target));
}

TEST(EditorSceneDocument, SaveAsOutsideProjectContentUpdatesExternalSourceId) {
    auto temp = duct::tests::TempDir::Create("editor_scene_document_save_as_external").Unwrap();
    const auto contentRoot = temp.Subpath("Content");
    const auto target = temp.Subpath("External/Saved.ductscene");
    SceneDocumentHarness harness;
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::Unsaved("Untitled.ductscene"), harness.sceneWorld,
        harness.serializer, harness.commandStack, contentRoot, 11, true, temp.Path());
    ASSERT_TRUE(doc.IsOk()) << doc.GetError().Message();

    auto saved = doc.Unwrap()->SaveAs(target);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_EQ(doc.Unwrap()->Source().kind,
              duct::editor::SceneDocumentSourceKind::ExternalSceneFile);
    EXPECT_TRUE(doc.Unwrap()->Id().IsPersistent());
    EXPECT_FALSE(doc.Unwrap()->Id().externalSourcePath.empty());
    EXPECT_TRUE(doc.Unwrap()->Source().projectRelativePath.empty());
    EXPECT_FALSE(doc.Unwrap()->IsDirty());
    EXPECT_TRUE(std::filesystem::exists(target));
}

TEST(EditorSceneDocument, SaveWritesUnknownComponentsBack) {
    auto temp = duct::tests::TempDir::Create("editor_scene_document_unknown_save").Unwrap();
    const auto contentRoot = temp.Subpath("Content");
    const auto target = contentRoot / "Scenes" / "Unknown.ductscene";
    SceneDocumentHarness harness;
    auto entity = harness.sceneWorld.CreateEntity().Unwrap();
    const auto id = harness.sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto storeResult = harness.world.GetSingleton<duct::scene::UnknownComponentStore>();
    ASSERT_TRUE(storeResult.IsOk());
    const std::vector<std::byte> payload{std::byte{0xAA}, std::byte{0xBB}};
    storeResult.Unwrap().get().byEntity[id.value()].push_back(duct::scene::UnknownComponentRecord{
        .typeHash = 0xFEEDFACEU,
        .schemaVersion = 2U,
        .payload = payload,
    });

    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::Unsaved("Untitled.ductscene"), harness.sceneWorld,
        harness.serializer, harness.commandStack, contentRoot, 13, true, temp.Path());
    ASSERT_TRUE(doc.IsOk()) << doc.GetError().Message();
    auto saved = doc.Unwrap()->SaveAs(target);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Saved);

    std::ifstream file(target, std::ios::binary | std::ios::ate);
    ASSERT_TRUE(file.is_open());
    const auto size = file.tellg();
    ASSERT_GT(size, std::streampos{0});
    file.seekg(0, std::ios::beg);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    ASSERT_TRUE(file.good());

    duct::ecs::World loadedWorld;
    duct::scene::World loadedScene(loadedWorld);
    auto loaded = harness.serializer.Load(loadedScene, bytes);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    ASSERT_TRUE(loaded.Unwrap().HasUnknownComponents());
    auto records = loadedScene.GetUnknownComponents(id.value());
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0].typeHash, 0xFEEDFACEU);
    EXPECT_EQ(records[0].schemaVersion, 2u);
    EXPECT_EQ(records[0].payload, payload);
}

TEST(EditorSceneDocument, BusyWriterPreservesDirtyDocumentAndMissingSaveAsTarget) {
    auto temp = duct::tests::TempDir::Create("scene_save_writer_busy").Unwrap();
    const auto content = temp.Subpath("Content");
    SceneDocumentHarness harness;
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::Unsaved("Untitled.ductscene"), harness.sceneWorld,
        harness.serializer, harness.commandStack, content, 17, true, temp.Path());
    ASSERT_TRUE(doc.IsOk());
    const auto previousId = doc.Unwrap()->Id();
    auto writer = duct::asset_database::WriteSession::Begin(temp.Path());
    ASSERT_TRUE(writer.IsOk());
    auto saved = doc.Unwrap()->SaveAs(content / "Main.ductscene");
    EXPECT_TRUE(saved.IsErr());
    EXPECT_TRUE(doc.Unwrap()->IsDirty());
    EXPECT_EQ(doc.Unwrap()->Id(), previousId);
    EXPECT_FALSE(std::filesystem::exists(content / "Main.ductscene"));
    EXPECT_FALSE(std::filesystem::exists(content / "Main.ductscene.ductmeta"));
}

TEST(EditorSceneDocument, DiskWriteFailureKeepsDirtyDocument) {
    auto temp = duct::tests::TempDir::Create("scene_save_disk_failure").Unwrap();
    const auto content = temp.Subpath("Content");
    const auto path = content / "Main.ductscene";
    ASSERT_TRUE(std::filesystem::create_directories(path));
    SceneDocumentHarness harness;
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, content, 0, true,
        temp.Path());
    ASSERT_TRUE(doc.IsOk());
    const auto previousId = doc.Unwrap()->Id();
    auto saved = doc.Unwrap()->Save();
    EXPECT_TRUE(saved.IsErr());
    EXPECT_TRUE(doc.Unwrap()->IsDirty());
    EXPECT_EQ(doc.Unwrap()->Id(), previousId);
    EXPECT_FALSE(doc.Unwrap()->Source().sourceAssetId.has_value());
    EXPECT_TRUE(std::filesystem::is_directory(path));
    EXPECT_FALSE(std::filesystem::exists(duct::asset_database::SourceMetaPathFor(path)));
}

TEST(EditorSceneDocument, SidecarIdentityConflictDoesNotSwapAssetId) {
    auto temp = duct::tests::TempDir::Create("scene_save_sidecar_conflict").Unwrap();
    const auto content = temp.Subpath("Content");
    const auto path = content / "Main.ductscene";
    SceneDocumentHarness harness;
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, content, 0, true,
        temp.Path());
    ASSERT_TRUE(doc.IsOk());
    ASSERT_TRUE(doc.Unwrap()->Save().IsOk());
    const auto original = doc.Unwrap()->Source().sourceAssetId;
    ASSERT_TRUE(original.has_value());
    duct::asset_database::SourceMeta conflicting;
    conflicting.assetId = duct::core::GenerateAssetIdV4();
    ASSERT_TRUE(duct::asset_database::WriteSourceMeta(path, conflicting).IsOk());
    EXPECT_NE(conflicting.assetId, *original);

    auto saved = doc.Unwrap()->Save();
    EXPECT_TRUE(saved.IsErr());
    EXPECT_EQ(doc.Unwrap()->Source().sourceAssetId, original);
    auto onDisk = duct::asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(onDisk.IsOk());
    EXPECT_EQ(onDisk.Unwrap().assetId, conflicting.assetId);
    EXPECT_NE(onDisk.Unwrap().assetId, *original);
}

TEST(EditorSceneDocument, EditAfterCapturedRevisionDoesNotMarkSaved) {
    auto temp = duct::tests::TempDir::Create("scene_save_edit_during_save").Unwrap();
    const auto content = temp.Subpath("Content");
    const auto path = content / "Main.ductscene";
    SceneDocumentHarness harness;
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, content, 0, true,
        temp.Path());
    ASSERT_TRUE(doc.IsOk());
    auto request = doc.Unwrap()->CaptureSaveRequest();
    ASSERT_TRUE(request.IsOk()) << request.GetError().Message();
    ASSERT_TRUE(harness.sceneWorld.CreateEntity().IsOk());
    auto completed = doc.Unwrap()->CompleteSaveRequest(std::move(request).Unwrap());
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
    EXPECT_EQ(completed.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_TRUE(doc.Unwrap()->IsDirty());
    auto metadata = duct::asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(metadata.IsOk());
    EXPECT_EQ(doc.Unwrap()->Source().sourceAssetId, metadata.Unwrap().assetId);
    EXPECT_TRUE(std::filesystem::exists(path));
}

TEST(EditorSceneDocument, DirectSavePublishesSceneAndIdentityTogether) {
    auto temp = duct::tests::TempDir::Create("scene_save_identity").Unwrap();
    const auto content = temp.Subpath("Content");
    const auto path = content / "Main.ductscene";
    SceneDocumentHarness harness;
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, content, 0, true,
        temp.Path());
    ASSERT_TRUE(doc.IsOk());
    auto saved = doc.Unwrap()->Save();
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    auto metadata = duct::asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(metadata.IsOk());
    EXPECT_EQ(doc.Unwrap()->Source().sourceAssetId, metadata.Unwrap().assetId);
    EXPECT_FALSE(doc.Unwrap()->IsDirty());
    ASSERT_TRUE(doc.Unwrap()->SaveAs(content / "Second.ductscene").IsOk());
    auto second = duct::asset_database::LoadSourceMeta(content / "Second.ductscene");
    ASSERT_TRUE(second.IsOk());
    EXPECT_NE(second.Unwrap().assetId, metadata.Unwrap().assetId);
}

TEST(EditorSceneDocument, CreateEntityCommandSavePreservesSceneState) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    auto reflection = duct::editor_framework::ReflectionContext::Create().Unwrap();
    duct::scene::Serializer serializer{reflection.Types()};
    duct::editor_framework::CommandStack stack;
    auto temp = duct::tests::TempDir::Create("scene_document_create_command").Unwrap();
    const auto savePath = temp.Subpath("Command.ductscene");
    auto document = duct::editor::SceneDocument::Create(
                        duct::editor::SceneDocumentSource::ExternalSceneFile(savePath), sceneWorld,
                        serializer, stack, std::nullopt, 0, false)
                        .Unwrap();

    auto command =
        std::make_unique<duct::editor_documents::CreateEntityCommand>(std::nullopt, "Persistent");
    const auto entityId = command->EntityId();
    ASSERT_TRUE(
        document->CommandStack().Execute(std::move(command), document->CommandContext()).IsOk());
    EXPECT_TRUE(document->IsDirty());

    ASSERT_TRUE(document->Save().IsOk());
    EXPECT_FALSE(document->IsDirty());

    duct::ecs::World loadedWorld;
    duct::scene::World loadedScene{loadedWorld};
    const auto bytes = duct::editor::ReadBinaryFile(savePath);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    ASSERT_TRUE(serializer.Load(loadedScene, bytes.Unwrap()).IsOk());
    const auto loaded = loadedScene.FindBySceneId(entityId);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loadedScene.GetName(*loaded), "Persistent");
}

TEST(EditorSceneDocument, ReparentEntityCommandSavePreservesSceneState) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    auto reflection = duct::editor_framework::ReflectionContext::Create().Unwrap();
    duct::scene::Serializer serializer{reflection.Types()};
    duct::editor_framework::CommandStack stack;
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    auto temp = duct::tests::TempDir::Create("scene_document_reparent_command").Unwrap();
    const auto savePath = temp.Subpath("Reparent.ductscene");
    auto document = duct::editor::SceneDocument::Create(
                        duct::editor::SceneDocumentSource::ExternalSceneFile(savePath), sceneWorld,
                        serializer, stack, std::nullopt, 0, false)
                        .Unwrap();

    auto command = duct::editor_documents::ReparentEntityCommand::Create(
        sceneWorld, sceneWorld.GetSceneId(child).value(), sceneWorld.GetSceneId(parent).value());
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();
    ASSERT_TRUE(document->CommandStack()
                    .Execute(std::move(command).Unwrap(), document->CommandContext())
                    .IsOk());
    EXPECT_TRUE(document->IsDirty());
    ASSERT_TRUE(document->Save().IsOk());
    EXPECT_FALSE(document->IsDirty());

    const auto bytes = duct::editor::ReadBinaryFile(savePath);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    duct::ecs::World loadedWorld;
    duct::scene::World loadedScene{loadedWorld};
    ASSERT_TRUE(serializer.Load(loadedScene, bytes.Unwrap()).IsOk());
    const auto loadedChild = loadedScene.FindBySceneId(sceneWorld.GetSceneId(child).value());
    const auto loadedParent = loadedScene.FindBySceneId(sceneWorld.GetSceneId(parent).value());
    ASSERT_TRUE(loadedChild.has_value());
    ASSERT_TRUE(loadedParent.has_value());
    EXPECT_EQ(loadedScene.GetParent(*loadedChild), *loadedParent);
}
