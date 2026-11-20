#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "engine/ui/editor_documents/create_entity_command.h"
#include "engine/ui/editor_documents/delete_entity_command.h"
#include "engine/ui/editor_documents/instantiate_subtree_command.h"
#include "engine/ui/editor_documents/reparent_entity_command.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include "engine/core/identity/asset_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/project_asset_write_session.h"

#include <gtest/gtest.h>

#include <array>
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

TEST(EditorSceneDocument, ReopensLocalLightsFromDiskAndRestoresThemOnUndo) {
    using namespace duct;
    auto temp = tests::TempDir::Create("scene_document_local_lights").Unwrap();
    const auto path = temp.Subpath("Local lights.ductscene");
    SceneDocumentHarness author;
    const auto original = author.sceneWorld.CreateEntity().Unwrap();
    const auto id = author.sceneWorld.GetSceneId(original).value();
    const scene::SpotLight spot{.color = {0.3F, 0.5F, 2},
                                .intensity = 4,
                                .range = 7,
                                .innerHalfAngle = 0.1F,
                                .outerHalfAngle = 0.7F,
                                .enabled = false};
    ASSERT_TRUE(author.world.AddComponent<scene::PointLight>(original).IsOk());
    ASSERT_TRUE(author.world.AddComponent<scene::SpotLight>(original, spot).IsOk());
    const scene::RectangleLight rectangle{.color = {1.2F, 0.4F, 0.8F},
                                          .luminance = 28.0F,
                                          .width = 1.85F,
                                          .height = 0.27F,
                                          .range = 4.0F,
                                          .enabled = false};
    const math::Quat tilted = math::Quat::FromEuler(.5F, .2F, -.1F);
    ASSERT_TRUE(
        author.sceneWorld.SetTransform(original, {.position = {1, 2, 3}, .rotation = tilted})
            .IsOk());
    ASSERT_TRUE(author.world.AddComponent<scene::RectangleLight>(original, rectangle).IsOk());
    auto created = editor::SceneDocument::Create(
        editor::SceneDocumentSource::Unsaved("Local lights.ductscene"), author.sceneWorld,
        author.serializer, author.commandStack, std::nullopt, 1, true);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto saved = created.Unwrap()->SaveAs(path);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    ASSERT_EQ(saved.Unwrap().status, editor::SaveSceneDocumentStatus::Saved);
    created.Unwrap().reset();

    SceneDocumentHarness reopened;
    auto file = editor::ReadBinaryFile(path, editor::kMaxSceneFileBytes);
    ASSERT_TRUE(file.IsOk()) << file.GetError().Message();
    auto opened = reopened.serializer.Load(reopened.sceneWorld, file.Unwrap());
    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    ASSERT_FALSE(opened.Unwrap().HasUnknownComponents());
    const auto checkLights = [&](core::SceneEntityId lightId) {
        const auto entity = reopened.sceneWorld.FindBySceneId(lightId);
        ASSERT_TRUE(entity.has_value());
        const auto* point = reopened.world.TryGetComponent<scene::PointLight>(*entity);
        const auto* restored = reopened.world.TryGetComponent<scene::SpotLight>(*entity);
        ASSERT_NE(point, nullptr);
        ASSERT_NE(restored, nullptr);
        EXPECT_TRUE(point->enabled);
        EXPECT_EQ(point->color, (math::float3{1, 1, 1}));
        EXPECT_EQ(point->intensity, 0);
        EXPECT_EQ(point->range, 5);
        EXPECT_EQ(restored->enabled, spot.enabled);
        EXPECT_EQ(restored->color, spot.color);
        EXPECT_EQ(restored->intensity, spot.intensity);
        EXPECT_EQ(restored->range, spot.range);
        EXPECT_EQ(restored->innerHalfAngle, spot.innerHalfAngle);
        EXPECT_EQ(restored->outerHalfAngle, spot.outerHalfAngle);
        const auto* panel = reopened.world.TryGetComponent<scene::RectangleLight>(*entity);
        ASSERT_NE(panel, nullptr);
        EXPECT_EQ(panel->color, rectangle.color);
        EXPECT_EQ(panel->luminance, rectangle.luminance);
        EXPECT_EQ(panel->width, rectangle.width);
        EXPECT_EQ(panel->height, rectangle.height);
        EXPECT_EQ(panel->range, rectangle.range);
        EXPECT_FALSE(panel->enabled);
        const auto* pose = reopened.world.TryGetComponent<scene::Transform>(*entity);
        ASSERT_NE(pose, nullptr);
        EXPECT_EQ(pose->position, (math::float3{1, 2, 3}));
        EXPECT_NEAR(std::abs(math::Dot(pose->rotation, tilted)), 1.0F, 1e-6F);
    };
    checkLights(id);
    ASSERT_TRUE(reopened.sceneWorld.InitializeSnapshotCodecs().IsOk());
    auto document = editor::SceneDocument::Create(
        editor::SceneDocumentSource::Unsaved("Reopened.ductscene"), reopened.sceneWorld,
        reopened.serializer, reopened.commandStack, std::nullopt, 2, false);
    ASSERT_TRUE(document.IsOk()) << document.GetError().Message();
    auto deleted = editor_documents::DeleteEntityCommand::Create(reopened.sceneWorld, id);
    ASSERT_TRUE(deleted.IsOk()) << deleted.GetError().Message();
    auto& context = document.Unwrap()->CommandContext();
    ASSERT_TRUE(reopened.commandStack.Execute(std::move(deleted).Unwrap(), context).IsOk());
    EXPECT_FALSE(reopened.sceneWorld.FindBySceneId(id).has_value());
    ASSERT_TRUE(reopened.commandStack.Undo(context).IsOk());
    checkLights(id);
    ASSERT_TRUE(reopened.commandStack.Redo(context).IsOk());
    EXPECT_FALSE(reopened.sceneWorld.FindBySceneId(id).has_value());
    ASSERT_TRUE(reopened.commandStack.Undo(context).IsOk());

    auto clipboard = editor_documents::CaptureSceneClipboard(reopened.sceneWorld, std::array{id});
    ASSERT_TRUE(clipboard.IsOk()) << clipboard.GetError().Message();
    auto paste = editor_documents::CreatePasteEntitiesCommand(reopened.sceneWorld,
                                                              clipboard.Unwrap(), std::nullopt);
    ASSERT_TRUE(paste.IsOk()) << paste.GetError().Message();
    ASSERT_EQ(paste.Unwrap().selection.size(), 1U);
    const auto pastedId = paste.Unwrap().selection.front();
    EXPECT_NE(pastedId, id);
    ASSERT_TRUE(reopened.commandStack.Execute(std::move(paste.Unwrap().command), context).IsOk());
    checkLights(pastedId);
    auto reparent =
        editor_documents::ReparentEntityCommand::Create(reopened.sceneWorld, pastedId, id);
    ASSERT_TRUE(reparent.IsOk()) << reparent.GetError().Message();
    ASSERT_TRUE(reopened.commandStack.Execute(std::move(reparent).Unwrap(), context).IsOk());
    const auto pastedEntity = reopened.sceneWorld.FindBySceneId(pastedId);
    ASSERT_TRUE(pastedEntity.has_value());
    EXPECT_EQ(reopened.sceneWorld.GetParent(*pastedEntity), reopened.sceneWorld.FindBySceneId(id));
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
