#include "editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_document_source.h"

#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_registry.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_tools/editor_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace duct::editor {
namespace {

struct UnregisteredDeleteComponent {
    std::uint32_t value = 0;
};

struct RouterHarness {
    core::TypeRegistry types;
    ecs::World world;
    scene::SceneWorld sceneWorld{world};
    scene::SceneSerializer serializer{types};
    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    EditorSceneInteractionSession interaction;
    EditorSelectionController selection;
    std::optional<EditorSceneEditCoordinator> sceneEdit;
    editor_framework::EditorDocumentRegistry documents;
    EditorSceneBinding binding;
    EditorProjectSession projectSession;
    EditorDocumentController documentController;
    EditorToolManager toolManager;
    editor_framework::EditorCommandRegistry commandRegistry;
    EditorCommandRouter router;

    void SetUp() {
        ASSERT_TRUE(sceneWorld.InitializeSnapshotCodecs().IsOk());
        auto document = EditorSceneDocument::Create(
            EditorSceneDocumentSource::Unsaved("Untitled.ductscene"), sceneWorld, serializer,
            editContext.commandStack, std::nullopt, 1, false);
        ASSERT_TRUE(document.IsOk()) << document.GetError().Message();
        auto registered = documents.Register(std::move(document).Unwrap());
        ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
        documents.SetActiveDocument(registered.Unwrap());

        sceneEdit.emplace(editContext, interaction, selection);
        sceneEdit->SetToolManager(&toolManager);
        ASSERT_TRUE(documentController
                        .Initialize(EditorDocumentControllerDesc{
                            .documents = &documents,
                            .editContext = &editContext,
                            .serializer = &serializer,
                            .binding = &binding,
                            .projectSession = &projectSession,
                            .sceneEdit = &*sceneEdit,
                        })
                        .IsOk());
        ASSERT_TRUE(router
                        .Initialize(EditorCommandRouterDesc{
                            .commands = &commandRegistry,
                            .editContext = &editContext,
                            .documents = &documentController,
                            .tools = &toolManager,
                            .sceneEdit = &*sceneEdit,
                        })
                        .IsOk());
        ASSERT_TRUE(router.RegisterBuiltinCommands().IsOk());
    }

    [[nodiscard]] auto Services() -> editor_framework::EditorServices { return {}; }
};

[[nodiscard]] auto FindHierarchyKey(const EditorHierarchyProjection& projection,
                                    std::string_view label) -> EditorUiKey {
    const auto found = std::find_if(
        projection.Model().rows.begin(), projection.Model().rows.end(),
        [label](const EditorSceneHierarchyRowModel& row) { return row.label == label; });
    return found == projection.Model().rows.end() ? EditorUiKey{} : found->key;
}

TEST(EditorScenePanelIntegration, HierarchySelectionDeleteRemovesSubtreeAndUndoRestores) {
    RouterHarness harness;
    harness.SetUp();
    const auto root = harness.sceneWorld.CreateEntity().Unwrap();
    const auto child = harness.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(harness.sceneWorld.SetName(root, "Root").IsOk());
    ASSERT_TRUE(harness.sceneWorld.SetName(child, "Child").IsOk());
    ASSERT_TRUE(harness.sceneWorld.SetParent(child, root).IsOk());
    const auto rootId = harness.sceneWorld.GetSceneId(root).value();

    EditorHierarchyUiState state;
    auto projection = EditorHierarchyProjection::Project(
        {.sceneWorld = &harness.sceneWorld,
         .frame = EditorProductFrameView{.frameSerial = 1,
                                         .activeDocumentName = "Untitled.ductscene",
                                         .activeDocumentType =
                                             editor_framework::EditorDocumentType::Scene,
                                         .selectedEntities = {},
                                         .primarySelection = std::nullopt,
                                         .activeToolName = "select"},
         .uiState = &state});
    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    const auto rootKey = FindHierarchyKey(projection.Unwrap(), "Root");
    ASSERT_TRUE(rootKey.IsValid());
    const std::array<EditorSceneHierarchyIntent, 1> intents{
        EditorSelectSceneHierarchyRowIntent{.key = rootKey}};
    ASSERT_TRUE(
        DispatchEditorHierarchyIntents(state, projection.Unwrap(), intents, *harness.sceneEdit)
            .IsOk());
    ASSERT_TRUE(harness.editContext.selection.primary.has_value());
    EXPECT_EQ(*harness.editContext.selection.primary, root);

    auto services = harness.Services();
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.delete", services).IsOk());
    EXPECT_FALSE(harness.sceneWorld.FindBySceneId(rootId).has_value());
    EXPECT_FALSE(harness.editContext.selection.primary.has_value());
    EXPECT_TRUE(harness.editContext.selection.selected.empty());

    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.undo", services).IsOk());
    const auto restoredRoot = harness.sceneWorld.FindBySceneId(rootId);
    ASSERT_TRUE(restoredRoot.has_value());
    EXPECT_EQ(harness.sceneWorld.GetName(*restoredRoot), "Root");
    EXPECT_EQ(harness.sceneWorld.GetChildren(*restoredRoot).size(), 1U);
}

TEST(EditorScenePanelIntegration, DeleteReconcilesStalePrimarySelection) {
    RouterHarness harness;
    harness.SetUp();
    const auto deleted = harness.sceneWorld.CreateEntity().Unwrap();
    const auto deletedId = harness.sceneWorld.GetSceneId(deleted).value();
    ASSERT_TRUE(harness.sceneEdit
                    ->RequestSelection(EditorSelectionRequest{
                        .source = EditorSelectionSource::Hierarchy, .target = deletedId})
                    .IsOk());

    auto services = harness.Services();
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.delete", services).IsOk());

    EXPECT_FALSE(harness.editContext.selection.HasSelection());
}

TEST(EditorScenePanelIntegration, DeleteFailurePreservesSelection) {
    RouterHarness harness;
    harness.SetUp();
    const auto entity = harness.sceneWorld.CreateEntity().Unwrap();
    const auto entityId = harness.sceneWorld.GetSceneId(entity).value();
    ASSERT_TRUE(
        harness.world
            .AddComponent<UnregisteredDeleteComponent>(entity, UnregisteredDeleteComponent{9})
            .IsOk());
    ASSERT_TRUE(harness.sceneEdit
                    ->RequestSelection(EditorSelectionRequest{
                        .source = EditorSelectionSource::Hierarchy, .target = entityId})
                    .IsOk());
    const auto entityCountBefore = harness.world.GetEntityCount();

    auto services = harness.Services();
    const auto result = harness.router.ExecuteByName("duct.command.edit.delete", services);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::ComponentTypeNotFound);
    EXPECT_EQ(harness.world.GetEntityCount(), entityCountBefore);
    EXPECT_TRUE(harness.world.IsEntityValid(entity));
    ASSERT_TRUE(harness.editContext.selection.primary.has_value());
    EXPECT_EQ(*harness.editContext.selection.primary, entity);
    EXPECT_TRUE(harness.editContext.selection.Contains(entity));
    EXPECT_FALSE(harness.editContext.commandStack.CanUndo());
}

TEST(EditorScenePanelIntegration, DeleteDuringActiveMergeGestureDoesNotMutateScene) {
    RouterHarness harness;
    harness.SetUp();
    const auto entity = harness.sceneWorld.CreateEntity().Unwrap();
    const auto entityId = harness.sceneWorld.GetSceneId(entity).value();
    ASSERT_TRUE(harness.sceneEdit
                    ->RequestSelection(EditorSelectionRequest{
                        .source = EditorSelectionSource::Hierarchy, .target = entityId})
                    .IsOk());
    const editor_framework::EditorCommandMergeKey mergeKey{.gestureId = 41};
    ASSERT_TRUE(harness.editContext.commandStack.BeginMergeGesture(mergeKey).IsOk());

    auto services = harness.Services();
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.delete", services).IsOk());
    EXPECT_TRUE(harness.world.IsEntityValid(entity));
    EXPECT_FALSE(harness.editContext.commandStack.CanUndo());
    editor_documents::SceneCommandContext context(harness.sceneWorld);
    ASSERT_TRUE(harness.editContext.commandStack.CancelMergeGesture(mergeKey, context).IsOk());
}

TEST(EditorScenePanelIntegration, DeleteDuringActiveGizmoSessionDoesNotMutateScene) {
    RouterHarness harness;
    harness.SetUp();
    const auto entity = harness.sceneWorld.CreateEntity().Unwrap();
    const auto entityId = harness.sceneWorld.GetSceneId(entity).value();
    ASSERT_TRUE(harness.sceneEdit
                    ->RequestSelection(EditorSelectionRequest{
                        .source = EditorSelectionSource::Hierarchy, .target = entityId})
                    .IsOk());
    auto* document = harness.documents.GetActiveDocument();
    ASSERT_NE(document, nullptr);
    harness.sceneEdit->SetActiveDocument(document);
    const auto* transform = harness.world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    EditorGizmoObservation observation;
    observation.entityId = entityId;
    observation.source = *transform;
    observation.candidate = *transform;
    observation.available = true;
    observation.usingGizmo = true;
    observation.started = true;
    ASSERT_TRUE(harness.sceneEdit->ObserveGizmo(observation).IsOk());

    auto services = harness.Services();
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.delete", services).IsOk());
    EXPECT_TRUE(harness.world.IsEntityValid(entity));
    ASSERT_TRUE(harness.sceneEdit->CancelActive(EditorInteractionCancelReason::Escape).IsOk());
}

TEST(EditorScenePanelIntegration, UndoDuringActiveGizmoPreviewWithEmptyHistoryCancels) {
    RouterHarness harness;
    harness.SetUp();
    const auto entity = harness.sceneWorld.CreateEntity().Unwrap();
    const auto entityId = harness.sceneWorld.GetSceneId(entity).value();
    ASSERT_TRUE(harness.sceneEdit
                    ->RequestSelection(EditorSelectionRequest{
                        .source = EditorSelectionSource::Hierarchy, .target = entityId})
                    .IsOk());
    auto* document = harness.documents.GetActiveDocument();
    ASSERT_NE(document, nullptr);
    harness.sceneEdit->SetActiveDocument(document);
    const auto* transform = harness.world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    const scene::Transform before = *transform;
    scene::Transform preview = before;
    preview.position.x = 4.0F;
    EditorGizmoObservation observation;
    observation.entityId = entityId;
    observation.source = before;
    observation.candidate = preview;
    observation.available = true;
    observation.usingGizmo = true;
    observation.changed = true;
    observation.started = true;
    ASSERT_TRUE(harness.sceneEdit->ObserveGizmo(observation).IsOk());
    EXPECT_TRUE(harness.sceneEdit->HasActiveInteraction());
    EXPECT_FALSE(harness.editContext.commandStack.CanUndo());
    const auto* previewed = harness.world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(previewed, nullptr);
    EXPECT_FLOAT_EQ(previewed->position.x, 4.0F);

    auto services = harness.Services();
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.undo", services).IsOk());
    EXPECT_FALSE(harness.sceneEdit->HasActiveInteraction());
    const auto* restored = harness.world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(restored, nullptr);
    EXPECT_FLOAT_EQ(restored->position.x, before.position.x);
    EXPECT_FALSE(harness.editContext.commandStack.CanUndo());
}

TEST(EditorScenePanelIntegration, RedoDuringActiveGizmoPreviewWithEmptyHistoryCancels) {
    RouterHarness harness;
    harness.SetUp();
    const auto entity = harness.sceneWorld.CreateEntity().Unwrap();
    const auto entityId = harness.sceneWorld.GetSceneId(entity).value();
    ASSERT_TRUE(harness.sceneEdit
                    ->RequestSelection(EditorSelectionRequest{
                        .source = EditorSelectionSource::Hierarchy, .target = entityId})
                    .IsOk());
    auto* document = harness.documents.GetActiveDocument();
    ASSERT_NE(document, nullptr);
    harness.sceneEdit->SetActiveDocument(document);
    const auto* transform = harness.world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    const scene::Transform before = *transform;
    scene::Transform preview = before;
    preview.position.x = 4.0F;
    EditorGizmoObservation observation;
    observation.entityId = entityId;
    observation.source = before;
    observation.candidate = preview;
    observation.available = true;
    observation.usingGizmo = true;
    observation.changed = true;
    observation.started = true;
    ASSERT_TRUE(harness.sceneEdit->ObserveGizmo(observation).IsOk());
    EXPECT_TRUE(harness.sceneEdit->HasActiveInteraction());
    EXPECT_FALSE(harness.editContext.commandStack.CanRedo());

    auto services = harness.Services();
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.redo", services).IsOk());
    EXPECT_FALSE(harness.sceneEdit->HasActiveInteraction());
    const auto* restored = harness.world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(restored, nullptr);
    EXPECT_FLOAT_EQ(restored->position.x, before.position.x);
}

} // namespace
} // namespace duct::editor
