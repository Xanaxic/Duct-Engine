#include "editor-app/app/workbench/document/editor_scene_document.h"

#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <vector>

namespace {

struct SceneDocumentHarness {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::scene::SceneSerializer serializer{typeRegistry};
    duct::editor_framework::EditorCommandStack commandStack;
};

} // namespace

TEST(EditorSceneDocument, SaveAsCancelKeepsUnsavedDirtySource) {
    SceneDocumentHarness harness;
    auto doc = duct::editor::EditorSceneDocument::Create(
        duct::editor::EditorSceneDocumentSource::Unsaved("Untitled.ductscene"), harness.sceneWorld,
        harness.serializer, harness.commandStack, std::nullopt, 7, true);
    ASSERT_TRUE(doc.IsOk()) << doc.GetError().Message();
    const auto originalId = doc.Unwrap()->Id();

    auto saved = doc.Unwrap()->SaveAs(std::nullopt);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Cancelled);
    EXPECT_EQ(doc.Unwrap()->Id(), originalId);
    EXPECT_EQ(doc.Unwrap()->Source().kind, duct::editor::EditorSceneDocumentSourceKind::Unsaved);
    EXPECT_TRUE(doc.Unwrap()->IsDirty());
}

TEST(EditorSceneDocument, SaveAsInsideProjectContentUpdatesSourceIdAndSavePoint) {
    auto temp = duct::tests::TempDir::Create("editor_scene_document_save_as_project").Unwrap();
    const auto contentRoot = temp.Subpath("Content");
    const auto target = contentRoot / "Scenes" / "Saved.ductscene";
    SceneDocumentHarness harness;
    auto doc = duct::editor::EditorSceneDocument::Create(
        duct::editor::EditorSceneDocumentSource::Unsaved("Untitled.ductscene"), harness.sceneWorld,
        harness.serializer, harness.commandStack, contentRoot, 9, true);
    ASSERT_TRUE(doc.IsOk()) << doc.GetError().Message();
    ASSERT_TRUE(doc.Unwrap()->IsDirty());

    auto saved = doc.Unwrap()->SaveAs(target);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_EQ(doc.Unwrap()->Source().kind,
              duct::editor::EditorSceneDocumentSourceKind::ProjectSceneFile);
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
    auto doc = duct::editor::EditorSceneDocument::Create(
        duct::editor::EditorSceneDocumentSource::Unsaved("Untitled.ductscene"), harness.sceneWorld,
        harness.serializer, harness.commandStack, contentRoot, 11, true);
    ASSERT_TRUE(doc.IsOk()) << doc.GetError().Message();

    auto saved = doc.Unwrap()->SaveAs(target);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_EQ(doc.Unwrap()->Source().kind,
              duct::editor::EditorSceneDocumentSourceKind::ExternalSceneFile);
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

    auto storeResult = harness.world.GetSingleton<duct::scene::SceneUnknownComponentStore>();
    ASSERT_TRUE(storeResult.IsOk());
    const std::vector<std::byte> payload{std::byte{0xAA}, std::byte{0xBB}};
    storeResult.Unwrap().get().byEntity[id.value()].push_back(duct::scene::UnknownComponentRecord{
        .typeHash = 0xFEEDFACEU,
        .schemaVersion = 2U,
        .payload = payload,
    });

    auto doc = duct::editor::EditorSceneDocument::Create(
        duct::editor::EditorSceneDocumentSource::Unsaved("Untitled.ductscene"), harness.sceneWorld,
        harness.serializer, harness.commandStack, contentRoot, 13, true);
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
    duct::scene::SceneWorld loadedScene(loadedWorld);
    auto loaded = harness.serializer.Load(loadedScene, bytes);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    ASSERT_TRUE(loaded.Unwrap().HasUnknownComponents());
    auto records = loadedScene.GetUnknownComponents(id.value());
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0].typeHash, 0xFEEDFACEU);
    EXPECT_EQ(records[0].schemaVersion, 2u);
    EXPECT_EQ(records[0].payload, payload);
}
