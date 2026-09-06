#include "editor-app/app/workbench/document/editor_scene_document_source.h"

#include "engine/core/error/error_code.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/asset_database.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace {

struct SceneSaveHarness {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::scene::SceneSerializer serializer{typeRegistry};

    [[nodiscard]] auto Context(std::optional<std::filesystem::path> projectContentRoot = {})
        -> duct::editor::EditorSceneDocumentSaveContext {
        return duct::editor::EditorSceneDocumentSaveContext{
            .sceneWorld = &sceneWorld,
            .serializer = &serializer,
            .projectContentRoot = projectContentRoot,
            .projectRoot = projectContentRoot ? std::optional{projectContentRoot->parent_path()} : std::nullopt,
        };
    }
};

[[nodiscard]] auto ReadBinaryFile(const std::filesystem::path& path) -> std::vector<std::byte> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    EXPECT_TRUE(file.is_open()) << path.string();
    const auto size = file.tellg();
    EXPECT_GE(size, std::streampos{0});
    file.seekg(0, std::ios::beg);

    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    if (!bytes.empty()) {
        file.read(reinterpret_cast<char*>(bytes.data()), size);
        EXPECT_TRUE(file.good()) << path.string();
    }
    return bytes;
}

} // namespace

TEST(EditorSceneDocumentSource, UnsavedSaveReturnsSaveAsRequiredWithoutWriting) {
    auto temp = duct::tests::TempDir::Create("editor_doc_source_unsaved_save").Unwrap();
    SceneSaveHarness harness;
    const auto source = duct::editor::EditorSceneDocumentSource::Unsaved("Untitled.ductscene");

    auto saved = duct::editor::SaveSceneDocument(source, harness.Context(temp.Path()));

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::SaveAsRequired);
    EXPECT_EQ(saved.Unwrap().source.kind, duct::editor::EditorSceneDocumentSourceKind::Unsaved);
    EXPECT_FALSE(std::filesystem::exists(temp.Subpath("Untitled.ductscene")));
}

TEST(EditorSceneDocumentSource, SaveAsCancelIsNonErrorAndKeepsSource) {
    SceneSaveHarness harness;
    const auto source = duct::editor::EditorSceneDocumentSource::Unsaved("Untitled.ductscene");

    auto saved = duct::editor::SaveSceneDocumentAs(source, harness.Context(), std::nullopt);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Cancelled);
    EXPECT_EQ(saved.Unwrap().source.kind, duct::editor::EditorSceneDocumentSourceKind::Unsaved);
    EXPECT_EQ(saved.Unwrap().source.suggestedName, "Untitled.ductscene");
}

TEST(EditorSceneDocumentSource, SaveAsInsideProjectContentWritesProjectSceneFile) {
    auto temp = duct::tests::TempDir::Create("editor_doc_source_project_save_as").Unwrap();
    const auto contentRoot = temp.Subpath("Content");
    const auto target = contentRoot / "Scenes" / "Saved.ductscene";
    SceneSaveHarness harness;
    const auto source = duct::editor::EditorSceneDocumentSource::Unsaved("Untitled.ductscene");

    auto saved = duct::editor::SaveSceneDocumentAs(source, harness.Context(contentRoot), target);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_EQ(saved.Unwrap().source.kind,
              duct::editor::EditorSceneDocumentSourceKind::ProjectSceneFile);
    EXPECT_EQ(saved.Unwrap().source.projectRelativePath.generic_string(), "Scenes/Saved.ductscene");
    EXPECT_EQ(std::filesystem::weakly_canonical(saved.Unwrap().source.absolutePath),
              std::filesystem::weakly_canonical(target));
    ASSERT_TRUE(std::filesystem::exists(target));
    duct::ecs::World loadedWorld;
    duct::scene::SceneWorld loadedSceneWorld(loadedWorld);
    auto loaded = harness.serializer.Load(loadedSceneWorld, ReadBinaryFile(target));
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(loadedWorld.GetEntityCount(), 0u);
}

TEST(EditorSceneDocumentSource, SaveAsOutsideProjectContentWritesExternalSceneFile) {
    auto temp = duct::tests::TempDir::Create("editor_doc_source_external_save_as").Unwrap();
    const auto contentRoot = temp.Subpath("Content");
    const auto target = temp.Subpath("External/Saved.ductscene");
    SceneSaveHarness harness;
    const auto source = duct::editor::EditorSceneDocumentSource::Unsaved("Untitled.ductscene");

    auto saved = duct::editor::SaveSceneDocumentAs(source, harness.Context(contentRoot), target);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_EQ(saved.Unwrap().source.kind,
              duct::editor::EditorSceneDocumentSourceKind::ExternalSceneFile);
    EXPECT_TRUE(saved.Unwrap().source.projectRelativePath.empty());
    EXPECT_EQ(std::filesystem::weakly_canonical(saved.Unwrap().source.absolutePath),
              std::filesystem::weakly_canonical(target));
    EXPECT_TRUE(std::filesystem::exists(target));
}

TEST(EditorSceneDocumentSource, SaveProjectSceneFileWritesExistingTarget) {
    auto temp = duct::tests::TempDir::Create("editor_doc_source_project_save").Unwrap();
    const auto contentRoot = temp.Subpath("Content");
    const auto target = contentRoot / "Scenes" / "Main.ductscene";
    SceneSaveHarness harness;
    const auto source = duct::editor::EditorSceneDocumentSource::ProjectSceneFile(
        target, std::filesystem::path("Scenes/Main.ductscene"));

    auto saved = duct::editor::SaveSceneDocument(source, harness.Context(contentRoot));

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_TRUE(std::filesystem::exists(target));
    auto metadata = duct::asset_database::LoadSourceMeta(target);
    ASSERT_TRUE(metadata.IsOk()) << metadata.GetError().Message();
    EXPECT_EQ(saved.Unwrap().source.sourceAssetId, metadata.Unwrap().assetId);
    EXPECT_FALSE(saved.Unwrap().capturedRevision.empty());
    EXPECT_NE(saved.Unwrap().requestId, 0u);
}

TEST(EditorSceneDocumentSource, SaveExternalSceneFileWritesExistingTarget) {
    auto temp = duct::tests::TempDir::Create("editor_doc_source_external_save").Unwrap();
    const auto target = temp.Subpath("External/Main.ductscene");
    SceneSaveHarness harness;
    const auto source = duct::editor::EditorSceneDocumentSource::ExternalSceneFile(target);

    auto saved = duct::editor::SaveSceneDocument(source, harness.Context());

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().status, duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_TRUE(std::filesystem::exists(target));
}

TEST(EditorSceneDocumentSource, MissingSerializerIsExplicitError) {
    duct::editor::EditorSceneDocumentSaveContext context;
    const auto source = duct::editor::EditorSceneDocumentSource::ExternalSceneFile(
        std::filesystem::path("Saved.ductscene"));

    auto saved = duct::editor::SaveSceneDocument(source, context);

    ASSERT_TRUE(saved.IsErr());
    EXPECT_EQ(saved.GetError().Code(), duct::ErrorCode::InvalidData);
}
