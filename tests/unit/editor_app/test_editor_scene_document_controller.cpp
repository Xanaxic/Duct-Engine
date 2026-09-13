#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"

#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"

#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/core/hash/crc32.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_database/project_asset_write_session.h"

#include <gtest/gtest.h>

#if defined(DUCT_PLATFORM_WINDOWS) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <array>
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
    duct::scene::World sceneWorld{world};
    duct::scene::Serializer serializer{typeRegistry};
    duct::editor_framework::CommandStack commandStack;
    duct::editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    duct::editor::SceneInteractionSession interaction;
    duct::editor::SelectionController selectionController;
    std::optional<duct::editor::SceneEditCoordinator> sceneEdit;
    duct::editor_framework::DocumentRegistry documents;
    duct::editor::SceneBinding binding;
    duct::editor::ProjectSession projectSession;

    ControllerHarness() { sceneEdit.emplace(editContext, interaction, selectionController); }

    [[nodiscard]] auto Controller() -> duct::editor::SceneDocumentController {
        return duct::editor::SceneDocumentController(
            duct::editor::SceneDocumentControllerDesc{
                .documents = &documents,
                .sceneWorld = &sceneWorld,
                .serializer = &serializer,
                .commandStack = &commandStack,
                .sceneEdit = &*sceneEdit,
                .binding = &binding,
                .projectSession = &projectSession,
            });
    }

    void SetProject(std::filesystem::path projectRoot, std::filesystem::path contentRoot) {
        std::filesystem::create_directories(contentRoot);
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
        -> duct::editor_framework::DocumentInstanceId {
        auto doc = duct::editor::SceneDocument::Create(
            duct::editor::SceneDocumentSource::Unsaved("Untitled.ductscene"), sceneWorld,
            serializer, commandStack, ProjectContentRoot(), 41, requiresInitialSave,
            projectSession.HasProject() ? std::optional{projectSession.project->projectRoot} : std::nullopt);
        EXPECT_TRUE(doc.IsOk()) << doc.GetError().Message();
        auto handle = documents.Register(std::move(doc).Unwrap());
        EXPECT_TRUE(handle.IsOk()) << handle.GetError().Message();
        documents.SetActiveDocument(handle.Unwrap());
        binding = duct::editor::SceneBinding{
            .requiresInitialSave = requiresInitialSave,
        };
        return handle.Unwrap();
    }

    [[nodiscard]] auto RegisterProjectScene(const std::filesystem::path& absolutePath,
                                            const std::filesystem::path& relativePath)
        -> duct::editor_framework::DocumentInstanceId {
        auto doc = duct::editor::SceneDocument::Create(
            duct::editor::SceneDocumentSource::ProjectSceneFile(absolutePath, relativePath),
            sceneWorld, serializer, commandStack, ProjectContentRoot(), 0, false,
            projectSession.project->projectRoot);
        EXPECT_TRUE(doc.IsOk()) << doc.GetError().Message();
        auto handle = documents.Register(std::move(doc).Unwrap());
        EXPECT_TRUE(handle.IsOk()) << handle.GetError().Message();
        documents.SetActiveDocument(handle.Unwrap());
        binding = duct::editor::SceneBinding{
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

[[nodiscard]] auto SaveFixtureSceneFile(duct::scene::Serializer& serializer,
                                        const std::filesystem::path& path, std::size_t entityCount)
    -> duct::Result<void> {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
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

void AppendU32Le(std::vector<std::byte>& data, std::uint32_t value) {
    data.push_back(static_cast<std::byte>(value & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 8U) & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 16U) & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 24U) & 0xFFU));
}

void AppendU64Le(std::vector<std::byte>& data, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        data.push_back(static_cast<std::byte>((value >> shift) & 0xFFULL));
    }
}

void AppendSceneEntityIdLe(std::vector<std::byte>& data, duct::core::SceneEntityId id) {
    AppendU64Le(data, id.hi);
    AppendU64Le(data, id.lo);
}

// Appends one unknown component record to a v6 scene file, preserving every
// existing byte and computing the payload CRC.
void AppendUnknownRecord(std::vector<std::byte>& data, duct::core::SceneEntityId entity,
                         std::uint64_t typeHash, std::uint32_t schemaVersion,
                         const std::vector<std::byte>& payload) {
    const auto entityCount =
        static_cast<std::uint32_t>(data[8]) | (static_cast<std::uint32_t>(data[9]) << 8) |
        (static_cast<std::uint32_t>(data[10]) << 16) | (static_cast<std::uint32_t>(data[11]) << 24);
    std::size_t offset = 12 + static_cast<std::size_t>(entityCount) * 16;
    const auto metadataSize = static_cast<std::uint32_t>(data[offset]) |
                              (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
                              (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
                              (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    const std::size_t recordCountPos = offset + 4 + metadataSize;

    std::vector<std::byte> result;
    result.insert(result.end(), data.begin(),
                  data.begin() + static_cast<std::ptrdiff_t>(recordCountPos));
    const auto recordCount = static_cast<std::uint32_t>(data[recordCountPos]) |
                             (static_cast<std::uint32_t>(data[recordCountPos + 1]) << 8) |
                             (static_cast<std::uint32_t>(data[recordCountPos + 2]) << 16) |
                             (static_cast<std::uint32_t>(data[recordCountPos + 3]) << 24);
    AppendU32Le(result, recordCount + 1U);
    result.insert(result.end(), data.begin() + static_cast<std::ptrdiff_t>(recordCountPos + 4),
                  data.end());

    AppendSceneEntityIdLe(result, entity);
    AppendU64Le(result, typeHash);
    AppendU32Le(result, schemaVersion);
    AppendU32Le(result, static_cast<std::uint32_t>(payload.size()));
    AppendU32Le(result, duct::core::Crc32(std::span<const std::byte>{payload}));
    result.insert(result.end(), payload.begin(), payload.end());
    data = std::move(result);
}

// One-entity v6 scene with an appended unknown record; returns the entity id.
auto MakeUnknownRecordSceneBytes(duct::scene::Serializer& serializer,
                                 duct::core::SceneEntityId& outEntityId) -> std::vector<std::byte> {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    auto entity = sceneWorld.CreateEntity().Unwrap();
    outEntityId = sceneWorld.GetSceneId(entity).value();

    auto saved = serializer.Save(sceneWorld);
    EXPECT_TRUE(saved.IsOk()) << saved.GetError().Message();
    auto data = saved.Unwrap();
    const std::vector<std::byte> payload{std::byte{0xAB}, std::byte{0xCD}, std::byte{0xEF}};
    AppendUnknownRecord(data, outEntityId, 0xDEADBEEFU, 3U, payload);
    return data;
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
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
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
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
    auto* active = harness.documents.GetActiveDocument();
    ASSERT_NE(active, nullptr);
    EXPECT_EQ(active->Id().projectRelativeSourcePath, "Scenes/Opened.ductscene");
    EXPECT_FALSE(active->IsDirty());
    EXPECT_EQ(harness.binding.scenePath, std::filesystem::weakly_canonical(target));
    EXPECT_TRUE(harness.binding.loadedFromDisk);
    EXPECT_FALSE(harness.binding.requiresInitialSave);
}

TEST(EditorSceneDocumentController, OpenSceneClearsSelectionThroughCoordinator) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_open_selection").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    const auto target = contentRoot / "Scenes" / "Opened.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(handle.IsValid());
    auto created = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    harness.editContext.selection.SelectSingle(created.Unwrap());
    const auto generation = harness.sceneEdit->SelectionGeneration();
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, target, 1).IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(target);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
    EXPECT_EQ(harness.sceneEdit->SelectionGeneration(), generation + 1U);
}

TEST(EditorDocumentController, UnsavedDocumentScanIncludesInactiveDocuments) {
    auto temp = duct::tests::TempDir::Create("editor_document_controller_inactive_dirty").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto active = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(active.IsValid());

    auto inactiveDirtyDoc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::Unsaved("Scratch.ductscene"), harness.sceneWorld,
        harness.serializer, harness.commandStack, harness.ProjectContentRoot(), 9001, true);
    ASSERT_TRUE(inactiveDirtyDoc.IsOk()) << inactiveDirtyDoc.GetError().Message();
    auto inactiveHandle = harness.documents.Register(std::move(inactiveDirtyDoc).Unwrap());
    ASSERT_TRUE(inactiveHandle.IsOk()) << inactiveHandle.GetError().Message();
    harness.documents.SetActiveDocument(active);

    duct::editor::DocumentController controller;
    auto initialized = controller.Initialize(duct::editor::DocumentControllerDesc{
        .documents = &harness.documents,
        .editContext = &harness.editContext,
        .serializer = &harness.serializer,
        .binding = &harness.binding,
        .projectSession = &harness.projectSession,
        .sceneEdit = &*harness.sceneEdit,
    });
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();

    EXPECT_TRUE(controller.HasUnsavedDocument());
    EXPECT_FALSE(controller.CanSaveSceneNow());
}

TEST(EditorDocumentController, SyncBindingFromActiveDocumentNoopsWithoutScene) {
    auto temp = duct::tests::TempDir::Create("editor_document_controller_sync_noop").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto stale = contentRoot / "Scenes" / "Stale.ductscene";
    harness.binding = duct::editor::SceneBinding{.scenePath = stale};

    duct::editor::DocumentController controller;
    auto initialized = controller.Initialize(duct::editor::DocumentControllerDesc{
        .documents = &harness.documents,
        .editContext = &harness.editContext,
        .serializer = &harness.serializer,
        .binding = &harness.binding,
        .projectSession = &harness.projectSession,
        .sceneEdit = &*harness.sceneEdit,
    });
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    ASSERT_TRUE(controller.SyncBindingFromActiveDocument(&harness.sceneWorld).IsOk());
    EXPECT_EQ(harness.binding.scenePath, stale);
}

TEST(EditorSceneDocumentController, OpenSceneCarriesUnknownComponentLoadReport) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_unknown_open").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto target = contentRoot / "Scenes" / "Opened.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterUnsaved(false);
    ASSERT_TRUE(handle.IsValid());

    duct::core::SceneEntityId entityId{};
    auto bytes = MakeUnknownRecordSceneBytes(harness.serializer, entityId);
    ASSERT_TRUE(
        duct::editor::WriteBinaryFileAtomic(target, std::span<const std::byte>{bytes}).IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(target);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    auto result = std::move(opened).Unwrap();
    EXPECT_EQ(result.status, duct::editor::OpenSceneDocumentStatus::Opened);
    EXPECT_TRUE(result.report.HasUnknownComponents());
    ASSERT_EQ(result.report.unknownComponents.size(), 1u);
    EXPECT_EQ(result.report.unknownComponents[0].typeHash, 0xDEADBEEFU);
    EXPECT_EQ(result.report.unknownComponents[0].schemaVersion, 3u);
    EXPECT_EQ(result.report.unknownComponents[0].count, 1u);
    ASSERT_EQ(result.report.unknownComponents[0].entities.size(), 1u);
    EXPECT_EQ(result.report.unknownComponents[0].entities[0], entityId);
    // The opaque payload is live in the new world's store.
    EXPECT_TRUE(harness.sceneWorld.HasUnknownComponents(entityId));
}

TEST(EditorSceneDocumentController, OpenSceneFailureKeepsPreviousUnknownStore) {
    auto temp =
        duct::tests::TempDir::Create("editor_scene_doc_controller_rollback_unknown").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    const auto invalidPath = contentRoot / "Scenes" / "Invalid.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);

    duct::core::SceneEntityId entityId{};
    auto bytes = MakeUnknownRecordSceneBytes(harness.serializer, entityId);
    auto loaded = harness.serializer.Load(harness.sceneWorld, bytes);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_TRUE(loaded.Unwrap().HasUnknownComponents());
    EXPECT_TRUE(harness.sceneWorld.HasUnknownComponents(entityId));

    const auto handle = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(handle.IsValid());
    const std::vector<std::byte> invalidBytes{std::byte{'b'}, std::byte{'a'}, std::byte{'d'}};
    ASSERT_TRUE(
        duct::editor::WriteBinaryFileAtomic(invalidPath, std::span<const std::byte>{invalidBytes})
            .IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(invalidPath);

    ASSERT_TRUE(opened.IsErr());
    // Old world and its unknown store are fully restored.
    EXPECT_EQ(harness.world.GetEntityCount(), 1u);
    EXPECT_TRUE(harness.sceneWorld.HasUnknownComponents(entityId));
    auto records = harness.sceneWorld.GetUnknownComponents(entityId);
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0].typeHash, 0xDEADBEEFU);
    EXPECT_EQ(records[0].payload,
              (std::vector<std::byte>{std::byte{0xAB}, std::byte{0xCD}, std::byte{0xEF}}));
}

TEST(EditorSceneDocumentController, OpenSceneSwitchDoesNotLeakPreviousUnknownStore) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_switch_unknown").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto currentPath = contentRoot / "Scenes" / "Current.ductscene";
    const auto target = contentRoot / "Scenes" / "Opened.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);

    duct::core::SceneEntityId entityId{};
    auto bytes = MakeUnknownRecordSceneBytes(harness.serializer, entityId);
    auto loaded = harness.serializer.Load(harness.sceneWorld, bytes);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_TRUE(harness.sceneWorld.HasUnknownComponents(entityId));

    const auto handle = harness.RegisterProjectScene(currentPath, "Scenes/Current.ductscene");
    ASSERT_TRUE(handle.IsValid());
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, target, 2).IsOk());
    auto controller = harness.Controller();

    auto opened = controller.OpenScene(target);

    ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
    EXPECT_EQ(opened.Unwrap().status, duct::editor::OpenSceneDocumentStatus::Opened);
    EXPECT_EQ(harness.world.GetEntityCount(), 2u);
    // The old scene's opaque records do not leak into the new world.
    EXPECT_FALSE(harness.sceneWorld.HasUnknownComponents(entityId));
    EXPECT_TRUE(harness.sceneWorld.GetUnknownComponents(entityId).empty());
}

struct QuitControl final : duct::app::IApplicationControl {
    void RequestQuit() override { quit = true; }
    bool quit = false;
};

TEST(EditorSceneDocumentController, SaveAsFailureKeepsSourceIdentityAndBinding) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_save_as_fail").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto target = contentRoot / "Scenes" / "Saved.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterUnsaved();
    const auto originalId = harness.documents.GetActiveDocument()->Id();
    auto writer = duct::asset_database::WriteSession::Begin(temp.Subpath("Project"));
    ASSERT_TRUE(writer.IsOk());
    auto controller = harness.Controller();

    auto saved = controller.SaveActiveSceneAs(target);

    EXPECT_TRUE(saved.IsErr());
    EXPECT_EQ(harness.documents.ActiveDocument(), handle);
    EXPECT_EQ(harness.documents.GetActiveDocument()->Id(), originalId);
    EXPECT_EQ(harness.documents.GetActiveDocument()->SourcePath(), std::nullopt);
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
    EXPECT_TRUE(harness.binding.scenePath.empty());
    EXPECT_TRUE(harness.binding.requiresInitialSave);
    EXPECT_FALSE(std::filesystem::exists(target));
    EXPECT_FALSE(std::filesystem::exists(duct::asset_database::SourceMetaPathFor(target)));
}

TEST(EditorSceneDocumentController, BusyWriterDoesNotReturnSaved) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_busy_save").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk());
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.binding.requiresInitialSave = true;
    auto writer = duct::asset_database::WriteSession::Begin(temp.Subpath("Project"));
    ASSERT_TRUE(writer.IsOk());
    auto controller = harness.Controller();

    auto saved = controller.SaveActiveScene();
    EXPECT_TRUE(saved.IsErr());
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
    EXPECT_TRUE(harness.binding.requiresInitialSave);
    EXPECT_FALSE(std::filesystem::exists(path));
}

TEST(EditorSceneDocumentController, DirectSaveAndSaveActiveSceneCommitIdentityTogether) {
    auto temp = duct::tests::TempDir::Create("editor_scene_doc_controller_save_contract").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk());
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    harness.documents.SetActiveDocument(handle.Unwrap());
    auto* sceneDocument =
        dynamic_cast<duct::editor::SceneDocument*>(harness.documents.GetActiveDocument());
    ASSERT_NE(sceneDocument, nullptr);
    auto controller = harness.Controller();

    auto saved = controller.SaveActiveScene();
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap(), duct::editor::SaveSceneDocumentStatus::Saved);
    auto metadata = duct::asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(metadata.IsOk()) << metadata.GetError().Message();
    EXPECT_EQ(sceneDocument->Source().sourceAssetId, metadata.Unwrap().assetId);
    EXPECT_FALSE(sceneDocument->IsDirty());
    EXPECT_EQ(harness.binding.scenePath, std::filesystem::weakly_canonical(path));

    auto again = sceneDocument->Save();
    ASSERT_TRUE(again.IsOk()) << again.GetError().Message();
    auto againMeta = duct::asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(againMeta.IsOk());
    EXPECT_EQ(againMeta.Unwrap().assetId, metadata.Unwrap().assetId);
    EXPECT_EQ(sceneDocument->Source().sourceAssetId, metadata.Unwrap().assetId);
}

TEST(EditorDocumentController, SaveAndCloseQuitsOnlyAfterCommittedSave) {
    auto temp = duct::tests::TempDir::Create("editor_doc_controller_close_save").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk());
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.binding.requiresInitialSave = true;

    duct::editor::DocumentController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::DocumentControllerDesc{
                        .documents = &harness.documents,
                        .editContext = &harness.editContext,
                        .serializer = &harness.serializer,
                        .binding = &harness.binding,
                        .projectSession = &harness.projectSession,
                        .sceneEdit = &*harness.sceneEdit,
                    })
                    .IsOk());
    auto requested = controller.RequestClose(duct::editor::CloseRequestSource::PlatformClose);
    EXPECT_EQ(requested, duct::app::CloseDecision::Defer);

    QuitControl quit;
    duct::app::EngineContext engine{.applicationControl = &quit, .sceneWorld = &harness.sceneWorld};
    auto closed =
        controller.CompletePendingClose(engine, duct::editor::PendingCloseAction::SaveAndClose);
    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    EXPECT_TRUE(quit.quit);
    EXPECT_FALSE(controller.PendingClose().has_value());
    EXPECT_FALSE(harness.documents.GetActiveDocument()->IsDirty());
    auto metadata = duct::asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(metadata.IsOk());
    EXPECT_FALSE(metadata.Unwrap().assetId.IsNull());
}

TEST(EditorDocumentController, SaveAndCloseBusyWriterKeepsPendingClose) {
    auto temp = duct::tests::TempDir::Create("editor_doc_controller_close_busy").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk());
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.binding.requiresInitialSave = true;
    auto writer = duct::asset_database::WriteSession::Begin(temp.Subpath("Project"));
    ASSERT_TRUE(writer.IsOk());

    duct::editor::DocumentController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::DocumentControllerDesc{
                        .documents = &harness.documents,
                        .editContext = &harness.editContext,
                        .serializer = &harness.serializer,
                        .binding = &harness.binding,
                        .projectSession = &harness.projectSession,
                        .sceneEdit = &*harness.sceneEdit,
                    })
                    .IsOk());
    EXPECT_EQ(controller.RequestClose(duct::editor::CloseRequestSource::PlatformClose),
              duct::app::CloseDecision::Defer);

    QuitControl quit;
    duct::app::EngineContext engine{.applicationControl = &quit, .sceneWorld = &harness.sceneWorld};
    auto closed =
        controller.CompletePendingClose(engine, duct::editor::PendingCloseAction::SaveAndClose);
    EXPECT_TRUE(closed.IsErr());
    EXPECT_FALSE(quit.quit);
    ASSERT_TRUE(controller.PendingClose().has_value());
    EXPECT_FALSE(controller.PendingClose()->errorMessage.empty());
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
    EXPECT_FALSE(std::filesystem::exists(path));
}

TEST(EditorDocumentController, OperatingSystemShutdownSavesSilentlyWithoutInteractiveClose) {
    auto temp = duct::tests::TempDir::Create("editor_doc_controller_os_shutdown_save").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk());
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.binding.requiresInitialSave = true;

    duct::editor::DocumentController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::DocumentControllerDesc{
                        .documents = &harness.documents,
                        .editContext = &harness.editContext,
                        .serializer = &harness.serializer,
                        .binding = &harness.binding,
                        .projectSession = &harness.projectSession,
                        .sceneEdit = &*harness.sceneEdit,
                    })
                    .IsOk());
    duct::app::EngineContext engine{.sceneWorld = &harness.sceneWorld};

    auto decision = controller.RequestOperatingSystemShutdown(engine);

    EXPECT_EQ(decision, duct::app::CloseDecision::Proceed);
    EXPECT_FALSE(controller.PendingClose().has_value())
        << "OS shutdown must never enter the interactive close workflow";
    EXPECT_FALSE(harness.documents.GetActiveDocument()->IsDirty());
    auto metadata = duct::asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(metadata.IsOk());
    EXPECT_FALSE(metadata.Unwrap().assetId.IsNull());

    // Idempotent: a second shutdown request finds nothing left to save.
    EXPECT_EQ(controller.RequestOperatingSystemShutdown(engine), duct::app::CloseDecision::Proceed);
}

TEST(EditorDocumentController, OperatingSystemShutdownDiscardsUnsavableSceneWithoutPrompt) {
    auto temp = duct::tests::TempDir::Create("editor_doc_controller_os_shutdown_discard").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterUnsaved(true);
    ASSERT_TRUE(handle.IsValid());

    duct::editor::DocumentController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::DocumentControllerDesc{
                        .documents = &harness.documents,
                        .editContext = &harness.editContext,
                        .serializer = &harness.serializer,
                        .binding = &harness.binding,
                        .projectSession = &harness.projectSession,
                        .sceneEdit = &*harness.sceneEdit,
                    })
                    .IsOk());
    duct::app::EngineContext engine{.sceneWorld = &harness.sceneWorld};

    auto decision = controller.RequestOperatingSystemShutdown(engine);

    // The unsaved doc has no path: no silent save is possible, so the shutdown discards the
    // changes instead of blocking on a Save-As dialog the OS will not wait for.
    EXPECT_EQ(decision, duct::app::CloseDecision::Proceed);
    EXPECT_FALSE(controller.PendingClose().has_value());
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
}

TEST(EditorDocumentController, OperatingSystemShutdownSaveFailureStillProceeds) {
    auto temp = duct::tests::TempDir::Create("editor_doc_controller_os_shutdown_fail").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto path = contentRoot / "Scenes" / "Main.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    auto doc = duct::editor::SceneDocument::Create(
        duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Scenes/Main.ductscene"),
        harness.sceneWorld, harness.serializer, harness.commandStack, contentRoot, 0, true,
        temp.Subpath("Project"));
    ASSERT_TRUE(doc.IsOk());
    auto handle = harness.documents.Register(std::move(doc).Unwrap());
    ASSERT_TRUE(handle.IsOk());
    harness.documents.SetActiveDocument(handle.Unwrap());
    harness.binding.requiresInitialSave = true;
    auto writer = duct::asset_database::WriteSession::Begin(temp.Subpath("Project"));
    ASSERT_TRUE(writer.IsOk());

    duct::editor::DocumentController controller;
    ASSERT_TRUE(controller
                    .Initialize(duct::editor::DocumentControllerDesc{
                        .documents = &harness.documents,
                        .editContext = &harness.editContext,
                        .serializer = &harness.serializer,
                        .binding = &harness.binding,
                        .projectSession = &harness.projectSession,
                        .sceneEdit = &*harness.sceneEdit,
                    })
                    .IsOk());
    duct::app::EngineContext engine{.sceneWorld = &harness.sceneWorld};

    auto decision = controller.RequestOperatingSystemShutdown(engine);

    // A failed silent save must not block shutdown; the process exits and loses the edits.
    EXPECT_EQ(decision, duct::app::CloseDecision::Proceed);
    EXPECT_FALSE(controller.PendingClose().has_value());
    EXPECT_TRUE(harness.documents.GetActiveDocument()->IsDirty());
    EXPECT_FALSE(std::filesystem::exists(path));
}

TEST(EditorSceneDocumentController, RepeatedSceneReplacementKeepsOneDocumentAndReleasesEntities) {
    auto temp = duct::tests::TempDir::Create("editor_scene_replacement_lifetime").Unwrap();
    const auto contentRoot = temp.Subpath("Project/Content");
    const auto populatedPath = contentRoot / "Scenes" / "Populated.ductscene";
    const auto emptyPath = contentRoot / "Scenes" / "Empty.ductscene";
    ControllerHarness harness;
    harness.SetProject(temp.Subpath("Project"), contentRoot);
    const auto handle = harness.RegisterProjectScene(emptyPath, "Scenes/Empty.ductscene");
    ASSERT_TRUE(handle.IsValid());
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, populatedPath, 1000).IsOk());
    ASSERT_TRUE(SaveFixtureSceneFile(harness.serializer, emptyPath, 0).IsOk());
    auto controller = harness.Controller();

#if defined(DUCT_PLATFORM_WINDOWS) && defined(_DEBUG)
    std::array<std::size_t, 6> liveBytes{};
    std::array<std::size_t, 6> liveBlocks{};
#endif
    for (int cycle = 0; cycle < 56; ++cycle) {
        {
            auto opened = controller.OpenScene(populatedPath);
            ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
            ASSERT_EQ(harness.world.GetEntityCount(), 1000U);
            ASSERT_EQ(harness.documents.DocumentCount(), 1U);
        }
        {
            auto opened = controller.OpenScene(emptyPath);
            ASSERT_TRUE(opened.IsOk()) << opened.GetError().Message();
        }
        ASSERT_EQ(harness.world.GetEntityCount(), 0U);
        ASSERT_EQ(harness.documents.DocumentCount(), 1U);
        ASSERT_EQ(harness.documents.GetActiveDocument()->Id().projectRelativeSourcePath,
                  "Scenes/Empty.ductscene");
#if defined(DUCT_PLATFORM_WINDOWS) && defined(_DEBUG)
        if (cycle >= 5 && (cycle - 5) % 10 == 0) {
            _CrtMemState state{};
            _CrtMemCheckpoint(&state);
            const auto index = static_cast<std::size_t>((cycle - 5) / 10);
            liveBytes[index] = state.lSizes[_NORMAL_BLOCK];
            liveBlocks[index] = state.lCounts[_NORMAL_BLOCK];
        }
#endif
    }
#if defined(DUCT_PLATFORM_WINDOWS) && defined(_DEBUG)
    // Diagnostic snapshots are taken at the same empty-scene boundary after warmup.
    // Process-wide allocator measurements are evidence, not a universal leak assertion.
    for (std::size_t index = 0; index < liveBytes.size(); ++index) {
        RecordProperty("live_bytes_after_" + std::to_string(index * 10),
                       std::to_string(liveBytes[index]));
        RecordProperty("live_blocks_after_" + std::to_string(index * 10),
                       std::to_string(liveBlocks[index]));
    }
#endif
}
