#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"

#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"

#include "engine/core/config/project_config.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct ControllerHarness {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::scene::SceneSerializer serializer{typeRegistry};
    duct::editor_framework::EditorCommandStack commandStack;
    duct::editor_framework::EditorSelection selection;
    duct::editor_framework::EditorDocumentRegistry documents;
    duct::editor::EditorSceneBinding binding;
    duct::editor::EditorProjectSession projectSession;

    [[nodiscard]] auto Controller() -> duct::editor::EditorSceneDocumentController {
        return duct::editor::EditorSceneDocumentController(
            duct::editor::EditorSceneDocumentControllerDesc{
                .documents = &documents,
                .sceneWorld = &sceneWorld,
                .serializer = &serializer,
                .commandStack = &commandStack,
                .selection = &selection,
                .binding = &binding,
                .projectSession = &projectSession,
            });
    }

    void SetProject(std::filesystem::path projectRoot, std::filesystem::path contentRoot) {
        projectSession.project = duct::config::Project{
            .name = "ControllerProject",
            .projectPath = projectRoot / "ControllerProject.ductproj",
            .projectRoot = std::move(projectRoot),
            .contentRoot = std::move(contentRoot),
            .defaultScene = "Scenes/Main.ductscene",
            .engineConfigPath = "Config/engine.toml",
        };
    }

    [[nodiscard]] auto RegisterUnsaved(bool requiresInitialSave = true)
        -> duct::editor_framework::EditorDocumentInstanceId {
        auto doc = duct::editor::EditorSceneDocument::Create(
            duct::editor::EditorSceneDocumentSource::Unsaved("Untitled.ductscene"), sceneWorld,
            serializer, commandStack, ProjectContentRoot(), 41, requiresInitialSave);
        EXPECT_TRUE(doc.IsOk()) << doc.GetError().Message();
        auto handle = documents.Register(std::move(doc).Unwrap());
        EXPECT_TRUE(handle.IsOk()) << handle.GetError().Message();
        documents.SetActiveDocument(handle.Unwrap());
        binding = duct::editor::EditorSceneBinding{
            .requiresInitialSave = requiresInitialSave,
        };
        return handle.Unwrap();
    }

    [[nodiscard]] auto RegisterProjectScene(const std::filesystem::path& absolutePath,
                                            const std::filesystem::path& relativePath)
        -> duct::editor_framework::EditorDocumentInstanceId {
        auto doc = duct::editor::EditorSceneDocument::Create(
            duct::editor::EditorSceneDocumentSource::ProjectSceneFile(absolutePath, relativePath),
            sceneWorld, serializer, commandStack, ProjectContentRoot(), 0, false);
        EXPECT_TRUE(doc.IsOk()) << doc.GetError().Message();
        auto handle = documents.Register(std::move(doc).Unwrap());
        EXPECT_TRUE(handle.IsOk()) << handle.GetError().Message();
        documents.SetActiveDocument(handle.Unwrap());
        binding = duct::editor::EditorSceneBinding{
            .scenePath = absolutePath,
            .loadedFromDisk = true,
            .requiresInitialSave = false,
        };
        return handle.Unwrap();
    }

    [[nodiscard]] auto ProjectContentRoot() const -> std::optional<std::filesystem::path> {
        if (projectSession.HasProject()) {
            return projectSession.project->contentRoot;
        }
        return std::nullopt;
    }
};

[[nodiscard]] auto SaveFixtureSceneFile(duct::scene::SceneSerializer& serializer,
                                        const std::filesystem::path& path, std::size_t entityCount)
    -> duct::Result<void> {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    for (std::size_t i = 0; i < entityCount; ++i) {
        auto entity = sceneWorld.CreateEntity();
        if (entity.IsErr()) {
            return duct::Result<void>::Err(std::move(entity).TakeError());
        }
    }

    auto bytes = serializer.Save(sceneWorld);
    if (bytes.IsErr()) {
        return duct::Result<void>::Err(std::move(bytes).TakeError());
    }
    const auto& payload = bytes.Unwrap();
    return duct::editor::WriteBinaryFileAtomic(path, std::span<const std::byte>{payload});
}

} // namespace

TEST(EditorSceneDocumentController, UnsavedSaveReturnsSaveAsRequired) {
    ControllerHarness harness;
    const auto handle = harness.RegisterUnsaved();
    ASSERT_TRUE(handle.IsValid());
    auto controller = harness.Controller();

    auto saved = controller.SaveActiveScene();

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap(), duct::editor::SaveSceneDocumentStatus::SaveAsRequired);
    EXPECT_TRUE(harness.binding.scenePath.empty());
    EXPECT_TRUE(harness.binding.requiresInitialSave);
}

TEST(EditorSceneDocumentController, SaveAsCancelKeepsUnsavedDocument) {
    ControllerHarness harness;
    const auto handle = harness.RegisterUnsaved();
    const auto originalId = harness.documents.GetActiveDocument()->Id();
    auto controller = harness.Controller();

    auto saved = controller.SaveActiveSceneAs(std::nullopt);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap(), duct::editor::SaveSceneDocumentStatus::Cancelled);
    EXPECT_EQ(harness.documents.ActiveDocument(), handle);
    ASSERT_NE(harness.documents.GetActiveDocument(), nullptr);
    EXPECT_EQ(harness.documents.GetActiveDocument()->Id(), originalId);
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
    EXPECT_TRUE(harness.binding.scenePath.empty());
}

TEST(EditorSceneDocumentController, SaveAsInsideProjectRekeysDocumentAndBinding) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_save_as").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto target = contentRoot / "Scenes" / "Saved.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterUnsaved();
    const auto oldId = harness.documents.GetActiveDocument()->Id();
    auto controller = harness.Controller();

    auto saved = controller.SaveActiveSceneAs(target);

    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap(), duct::editor::SaveSceneDocumentStatus::Saved);
    EXPECT_TRUE(harness.documents.Find(oldId).IsErr());
    ASSERT_EQ(harness.documents.ActiveDocument(), handle);
    auto* active = harness.documents.GetActiveDocument();
    ASSERT_NE(active, nullptr);
    EXPECT_EQ(active->Id().projectRelativeSourcePath, "Scenes/Saved.ductscene");
    EXPECT_FALSE(active->IsDirty());
    EXPECT_EQ(harness.binding.scenePath, std::filesystem::weakly_canonical(target));
    EXPECT_TRUE(harness.binding.loadedFromDisk);
    EXPECT_FALSE(harness.binding.requiresInitialSave);
}

TEST(EditorSceneDocumentController, OpenSceneRejectsDirtyActiveDocument) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_dirty_open").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto target = contentRoot / "Scenes" / "Opened.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterUnsaved();
    ASSERT_TRUE(handle.IsValid());
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, target, 1).IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(target);

    ASSERT_TRUE(opened.IsErr());
    EXPECT_EQ(opened.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(harness.world.GetEntityCount(), 0U);
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
}

TEST(EditorSceneDocumentController, OpenSceneReplaceDirtyPolicyCommitsSelectedScene) {
    auto temp =
        duct::tests::TempDir::Create("editor_scene_doc_controller_replace_dirty_open").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto target = contentRoot / "Scenes" / "Opened.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterUnsaved();
    ASSERT_TRUE(handle.IsValid());
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, target, 2).IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(target, duct::editor::OpenSceneDirtyPolicy::ReplaceDirty);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_EQ(opened.Unwrap().status, duct::editor::OpenSceneDocumentStatus::Opened);
    EXPECT_EQ(harness.world.GetEntityCount(), 2U);
    auto* active = harness.documents.GetActiveDocument();
    ASSERT_NE(active, nullptr);
    EXPECT_EQ(active->Id().projectRelativeSourcePath, "Scenes/Opened.ductscene");
    EXPECT_FALSE(active->IsDirty());
    EXPECT_FALSE(harness.selection.HasSelection());
    EXPECT_EQ(harness.binding.scenePath, std::filesystem::weakly_canonical(target));
}

TEST(EditorSceneDocumentController, OpenSceneInvalidFileKeepsWorldAndDocument) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_invalid_open").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    const auto invalidPath = contentRoot / "Scenes" / "Invalid.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    ASSERT_TRUE(harness.sceneWorld.CreateEntity().IsOk());
    const auto handle = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(handle.IsValid());
    const auto originalId = harness.documents.GetActiveDocument()->Id();
    const std::vector<std::byte> invalidBytes{std::byte{'b'}, std::byte{'a'}, std::byte{'d'}};
    ASSERT_TRUE(
        duct::editor::WriteBinaryFileAtomic(invalidPath, std::span<const std::byte>{invalidBytes})
            .IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(invalidPath);

    ASSERT_TRUE(opened.IsErr());
    EXPECT_EQ(harness.world.GetEntityCount(), 1U);
    ASSERT_NE(harness.documents.GetActiveDocument(), nullptr);
    EXPECT_EQ(harness.documents.GetActiveDocument()->Id(), originalId);
    EXPECT_EQ(harness.binding.scenePath, currentPath);
}

TEST(EditorSceneDocumentController, OpenSceneLoadsIntoTempWorldThenReplacesDocument) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_open").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    const auto target = contentRoot / "Scenes" / "Opened.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(handle.IsValid());
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, target, 2).IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(target);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_EQ(opened.Unwrap().status, duct::editor::OpenSceneDocumentStatus::Opened);
    EXPECT_EQ(harness.world.GetEntityCount(), 2U);
    EXPECT_FALSE(harness.selection.HasSelection());
    auto* active = harness.documents.GetActiveDocument();
    ASSERT_NE(active, nullptr);
    EXPECT_EQ(active->Id().projectRelativeSourcePath, "Scenes/Opened.ductscene");
    EXPECT_FALSE(active->IsDirty());
    EXPECT_EQ(harness.binding.scenePath, std::filesystem::weakly_canonical(target));
    EXPECT_TRUE(harness.binding.loadedFromDisk);
    EXPECT_FALSE(harness.binding.requiresInitialSave);
}

TEST(EditorDocumentController, UnsavedDocumentScanIncludesInactiveDocuments) {
    auto temp =
        duct::tests::TempDir::Create("editor_document_controller_inactive_dirty").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto active = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(active.IsValid());

    auto inactiveDirtyDoc = duct::editor::EditorSceneDocument::Create(
        duct::editor::EditorSceneDocumentSource::Unsaved("Scratch.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, harness.ProjectContentRoot(),
        9001, true);
    ASSERT_TRUE(inactiveDirtyDoc.IsOk()) << inactiveDirtyDoc.GetError().Message();
    auto inactiveHandle = harness.documents.Register(std::move(inactiveDirtyDoc).Unwrap());
    ASSERT_TRUE(inactiveHandle.IsOk()) << inactiveHandle.GetError().Message();
    harness.documents.SetActiveDocument(active);

    duct::editor_framework::EditContext editContext;
    editContext.sceneWorld = &harness.sceneWorld;
    duct::editor::EditorDocumentController controller;
    auto initialized = controller.Initialize(duct::editor::EditorDocumentControllerDesc{
        .documents = &harness.documents,
        .editContext = &editContext,
        .serializer = &harness.serializer,
        .binding = &harness.binding,
        .projectSession = &harness.projectSession,
    });
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();

    EXPECT_TRUE(controller.HasUnsavedDocument());
    EXPECT_FALSE(controller.CanSaveSceneNow());
}
