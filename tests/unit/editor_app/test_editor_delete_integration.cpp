#include "editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_document_source.h"

#include "engine/core/io/vfs.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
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
    scene::World sceneWorld{world};
    scene::Serializer serializer{types};
    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    SceneInteractionSession interaction;
    SelectionController selection;
    std::optional<SceneEditCoordinator> sceneEdit;
    editor_framework::DocumentRegistry documents;
    SceneBinding binding;
    ProjectSession projectSession;
    io::VFS resourceVfs;
    resource::Registry resources{resourceVfs};
    resource::AssetRegistry assets;
    DocumentController documentController;
    ToolManager toolManager;
    editor_framework::CommandRegistry commandRegistry;
    CommandRouter router;

    void SetUp() {
        ASSERT_TRUE(sceneWorld.InitializeSnapshotCodecs().IsOk());
        auto document =
            SceneDocument::Create(SceneDocumentSource::Unsaved("Untitled.ductscene"), sceneWorld,
                                  serializer, editContext.commandStack, std::nullopt, 1, false);
        ASSERT_TRUE(document.IsOk()) << document.GetError().Message();
        auto registered = documents.Register(std::move(document).Unwrap());
        ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
        documents.SetActiveDocument(registered.Unwrap());

        sceneEdit.emplace(editContext, interaction, selection);
        sceneEdit->SetToolManager(&toolManager);
        sceneEdit->SetActiveDocument(documents.GetActiveDocument());
        ASSERT_TRUE(documentController
                        .Initialize(DocumentControllerDesc{
                            .documents = &documents,
                            .editContext = &editContext,
                            .serializer = &serializer,
                            .binding = &binding,
                            .projectSession = &projectSession,
                            .sceneEdit = &*sceneEdit,
                            .resources = &resources,
                            .assets = &assets,
                        })
                        .IsOk());
        ASSERT_TRUE(router
                        .Initialize(CommandRouterDesc{
                            .commands = &commandRegistry,
                            .editContext = &editContext,
                            .documents = &documentController,
                            .tools = &toolManager,
                            .sceneEdit = &*sceneEdit,
                        })
                        .IsOk());
        ASSERT_TRUE(router.RegisterBuiltinCommands().IsOk());
    }

    [[nodiscard]] auto Services() -> editor_framework::Services { return {}; }
};

[[nodiscard]] auto FindHierarchyKey(const HierarchyProjection& projection, std::string_view label)
    -> UiKey {
    const auto found =
        std::find_if(projection.Model().rows.begin(), projection.Model().rows.end(),
                     [label](const hierarchy::RowModel& row) { return row.label == label; });
    return found == projection.Model().rows.end() ? UiKey{} : found->key;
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

    HierarchyUiState state;
    auto projection = HierarchyProjection::Project(
        {.sceneWorld = &harness.sceneWorld,
         .frame = ProductFrameView{.frameSerial = 1,
                                   .activeDocumentName = "Untitled.ductscene",
                                   .activeDocumentType = editor_framework::DocumentType::Scene,
                                   .selectedEntities = {},
                                   .primarySelection = std::nullopt,
                                   .activeToolName = "select"},
         .uiState = &state});
    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    const auto rootKey = FindHierarchyKey(projection.Unwrap(), "Root");
    ASSERT_TRUE(rootKey.IsValid());
    const std::array<hierarchy::Intent, 1> intents{hierarchy::SelectRowIntent{.key = rootKey}};
    ASSERT_TRUE(DispatchHierarchyIntents(state, projection.Unwrap(), intents, *harness.sceneEdit,
                                         harness.sceneWorld)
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
                    ->RequestSelection(SelectionRequest{.source = SelectionSource::Hierarchy,
                                                        .targets = {deletedId}})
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
                    ->RequestSelection(SelectionRequest{.source = SelectionSource::Hierarchy,
                                                        .targets = {entityId}})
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
                    ->RequestSelection(SelectionRequest{.source = SelectionSource::Hierarchy,
                                                        .targets = {entityId}})
                    .IsOk());
    const editor_framework::CommandMergeKey mergeKey{.gestureId = 41};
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
                    ->RequestSelection(SelectionRequest{.source = SelectionSource::Hierarchy,
                                                        .targets = {entityId}})
                    .IsOk());
    auto* document = harness.documents.GetActiveDocument();
    ASSERT_NE(document, nullptr);
    harness.sceneEdit->SetActiveDocument(document);
    const auto* transform = harness.world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    GizmoObservation observation;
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
    ASSERT_TRUE(harness.sceneEdit->CancelActive(InteractionCancelReason::Escape).IsOk());
}

TEST(EditorScenePanelIntegration, UndoDuringActiveGizmoPreviewWithEmptyHistoryCancels) {
    RouterHarness harness;
    harness.SetUp();
    const auto entity = harness.sceneWorld.CreateEntity().Unwrap();
    const auto entityId = harness.sceneWorld.GetSceneId(entity).value();
    ASSERT_TRUE(harness.sceneEdit
                    ->RequestSelection(SelectionRequest{.source = SelectionSource::Hierarchy,
                                                        .targets = {entityId}})
                    .IsOk());
    auto* document = harness.documents.GetActiveDocument();
    ASSERT_NE(document, nullptr);
    harness.sceneEdit->SetActiveDocument(document);
    const auto* transform = harness.world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    const scene::Transform before = *transform;
    scene::Transform preview = before;
    preview.position.x = 4.0F;
    GizmoObservation observation;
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
                    ->RequestSelection(SelectionRequest{.source = SelectionSource::Hierarchy,
                                                        .targets = {entityId}})
                    .IsOk());
    auto* document = harness.documents.GetActiveDocument();
    ASSERT_NE(document, nullptr);
    harness.sceneEdit->SetActiveDocument(document);
    const auto* transform = harness.world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    const scene::Transform before = *transform;
    scene::Transform preview = before;
    preview.position.x = 4.0F;
    GizmoObservation observation;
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

class SiblingDeleteTest : public ::testing::TestWithParam<bool> {};

TEST_P(SiblingDeleteTest, DeleteUndoRedoKeepsSiblingIdentityOrder) {
    RouterHarness harness;
    harness.SetUp();
    const auto parent = harness.sceneWorld.CreateEntity().Unwrap();
    const auto a = harness.sceneWorld.CreateEntity().Unwrap();
    const auto b = harness.sceneWorld.CreateEntity().Unwrap();
    const auto c = harness.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(harness.sceneWorld.SetParent(a, parent).IsOk());
    ASSERT_TRUE(harness.sceneWorld.SetParent(b, parent).IsOk());
    ASSERT_TRUE(harness.sceneWorld.SetParent(c, parent).IsOk());
    const auto aId = *harness.sceneWorld.GetSceneId(a);
    const auto bId = *harness.sceneWorld.GetSceneId(b);
    const auto cId = *harness.sceneWorld.GetSceneId(c);
    SelectionRequest request{.source = SelectionSource::Hierarchy,
                             .targets = GetParam() ? std::vector{cId, aId} : std::vector{aId, cId}};
    ASSERT_TRUE(harness.sceneEdit->RequestSelection(request).IsOk());
    auto services = harness.Services();
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.delete", services).IsOk());
    EXPECT_EQ(harness.sceneWorld.EntityCount(), 2U);
    EXPECT_EQ(harness.sceneWorld.GetChildren(parent), (std::vector<ecs::EntityHandle>{b}));
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.undo", services).IsOk());
    EXPECT_EQ(harness.sceneWorld.EntityCount(), 4U);
    EXPECT_FALSE(harness.editContext.commandStack.CanUndo());
    const auto children = harness.sceneWorld.GetChildren(parent);
    ASSERT_EQ(children.size(), 3U);
    EXPECT_EQ(harness.sceneWorld.GetSceneId(children[0]), aId);
    EXPECT_EQ(harness.sceneWorld.GetSceneId(children[1]), bId);
    EXPECT_EQ(harness.sceneWorld.GetSceneId(children[2]), cId);
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.redo", services).IsOk());
    EXPECT_EQ(harness.sceneWorld.EntityCount(), 2U);
    EXPECT_EQ(harness.sceneWorld.GetChildren(parent), (std::vector<ecs::EntityHandle>{b}));
}

INSTANTIATE_TEST_SUITE_P(SelectionOrder, SiblingDeleteTest, ::testing::Bool());

TEST(EditorScenePanelIntegration, SelectingParentAndChildDeletesOnlyAncestorInOneStep) {
    RouterHarness harness;
    harness.SetUp();
    const auto parent = harness.sceneWorld.CreateEntity().Unwrap();
    const auto child = harness.sceneWorld.CreateEntity().Unwrap();
    const auto other = harness.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(harness.sceneWorld.SetParent(child, parent).IsOk());
    const auto parentId = *harness.sceneWorld.GetSceneId(parent);
    const auto childId = *harness.sceneWorld.GetSceneId(child);
    const auto otherId = *harness.sceneWorld.GetSceneId(other);
    ASSERT_TRUE(
        harness.sceneEdit->RequestSelection({.targets = {childId, parentId, otherId}}).IsOk());
    auto services = harness.Services();
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.delete", services).IsOk());
    EXPECT_EQ(harness.sceneWorld.EntityCount(), 0U);
    const auto restored = harness.router.ExecuteByName("duct.command.edit.undo", services);
    ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
    EXPECT_EQ(harness.sceneWorld.EntityCount(), 3U);
    EXPECT_FALSE(harness.editContext.commandStack.CanUndo());
    EXPECT_EQ(harness.sceneWorld.GetParent(*harness.sceneWorld.FindBySceneId(childId)),
              harness.sceneWorld.FindBySceneId(parentId));
    EXPECT_TRUE(harness.sceneWorld.FindBySceneId(otherId).has_value());
}

TEST(EditorScenePanelIntegration, DeleteAvailabilityUsesAnyValidSelectedEntity) {
    RouterHarness harness;
    harness.SetUp();
    const auto valid = harness.sceneWorld.CreateEntity().Unwrap();
    const auto stale = harness.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(harness.sceneWorld.DestroyEntity(stale).IsOk());
    harness.editContext.selection.selected = {stale, valid};
    harness.editContext.selection.primary = stale;
    auto command = harness.commandRegistry.Find("duct.command.edit.delete");
    ASSERT_TRUE(command.IsOk());
    auto availability = harness.commandRegistry.CanExecute(command.Unwrap(), {});
    ASSERT_TRUE(availability.IsOk());
    EXPECT_TRUE(availability.Unwrap().executable);
}

class SceneSelectionCommandTest : public ::testing::Test {
  protected:
    void SetUp() override { harness.SetUp(); }
    RouterHarness harness;
};

TEST_F(SceneSelectionCommandTest, SelectAllKeepsPrimaryAndDoesNotAddUndoHistory) {
    const auto a = harness.sceneWorld.CreateEntity().Unwrap();
    const auto b = harness.sceneWorld.CreateEntity().Unwrap();
    const auto c = harness.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(
        harness.sceneEdit->RequestSelection({.targets = {*harness.sceneWorld.GetSceneId(b)}})
            .IsOk());
    auto services = harness.Services();
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.select_all", services).IsOk());
    EXPECT_EQ(harness.editContext.selection.selected.size(), 3U);
    EXPECT_TRUE(harness.editContext.selection.Contains(a));
    EXPECT_TRUE(harness.editContext.selection.Contains(c));
    EXPECT_EQ(harness.editContext.selection.primary, b);
    EXPECT_EQ(harness.editContext.selection.selected.back(), b);
    EXPECT_FALSE(harness.editContext.commandStack.CanUndo());
}

TEST_F(SceneSelectionCommandTest, InvertSelectionUsesComplementAndLastTargetAsPrimary) {
    const auto a = harness.sceneWorld.CreateEntity().Unwrap();
    const auto b = harness.sceneWorld.CreateEntity().Unwrap();
    const auto c = harness.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(
        harness.sceneEdit->RequestSelection({.targets = {*harness.sceneWorld.GetSceneId(b)}})
            .IsOk());
    auto services = harness.Services();
    ASSERT_TRUE(
        harness.router.ExecuteByName("duct.command.edit.invert_selection", services).IsOk());
    EXPECT_EQ(harness.editContext.selection.selected.size(), 2U);
    EXPECT_TRUE(harness.editContext.selection.Contains(a));
    EXPECT_TRUE(harness.editContext.selection.Contains(c));
    EXPECT_FALSE(harness.editContext.selection.Contains(b));
    EXPECT_EQ(harness.editContext.selection.primary, harness.editContext.selection.selected.back());
}

TEST_F(SceneSelectionCommandTest, DeselectAllClearsThroughCommandRouter) {
    const auto a = harness.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(
        harness.sceneEdit->RequestSelection({.targets = {*harness.sceneWorld.GetSceneId(a)}})
            .IsOk());
    auto services = harness.Services();
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.deselect_all", services).IsOk());
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
    EXPECT_FALSE(harness.editContext.commandStack.CanUndo());
}

class EmptySelectionCommandTest
    : public ::testing::TestWithParam<std::pair<std::string_view, std::string_view>> {};

TEST_P(EmptySelectionCommandTest, GivesUnavailableReason) {
    RouterHarness harness;
    harness.SetUp();
    auto command = harness.commandRegistry.Find(GetParam().first);
    ASSERT_TRUE(command.IsOk());
    auto availability = harness.commandRegistry.CanExecute(command.Unwrap(), {});
    ASSERT_TRUE(availability.IsOk());
    EXPECT_FALSE(availability.Unwrap().executable);
    EXPECT_EQ(availability.Unwrap().reason, GetParam().second);
}

INSTANTIATE_TEST_SUITE_P(
    EmptyScene, EmptySelectionCommandTest,
    ::testing::Values(std::pair<std::string_view, std::string_view>{"duct.command.edit.select_all",
                                                                    "Scene is empty"},
                      std::pair<std::string_view, std::string_view>{
                          "duct.command.edit.invert_selection", "Scene is empty"},
                      std::pair<std::string_view, std::string_view>{
                          "duct.command.edit.deselect_all", "Nothing selected"}));

class SceneIdentitySelectionCommandTest : public ::testing::TestWithParam<std::string_view> {};

TEST_P(SceneIdentitySelectionCommandTest, AvailabilityMatchesSelectableIdentities) {
    RouterHarness harness;
    harness.SetUp();
    const auto unidentified = harness.world.CreateEntity();
    ASSERT_TRUE(harness.world.AddComponent<scene::Transform>(unidentified).IsOk());
    const auto command = harness.commandRegistry.Find(GetParam()).Unwrap();
    auto availability = harness.commandRegistry.CanExecute(command, {});
    ASSERT_TRUE(availability.IsOk());
    EXPECT_FALSE(availability.Unwrap().executable);
    EXPECT_EQ(availability.Unwrap().reason, "Scene is empty");

    const auto identified = harness.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(harness.world.RemoveComponent<scene::Transform>(identified).IsOk());
    availability = harness.commandRegistry.CanExecute(command, {});
    ASSERT_TRUE(availability.IsOk());
    EXPECT_TRUE(availability.Unwrap().executable);
    auto services = harness.Services();
    ASSERT_TRUE(harness.router.ExecuteByName(GetParam(), services).IsOk());
    ASSERT_EQ(harness.editContext.selection.selected.size(), 1U);
    EXPECT_EQ(harness.editContext.selection.primary, identified);
}

INSTANTIATE_TEST_SUITE_P(SceneIdentity, SceneIdentitySelectionCommandTest,
                         ::testing::Values("duct.command.edit.select_all",
                                           "duct.command.edit.invert_selection"));

TEST(EditorScenePanelIntegration, CreatesAllDeleteSnapshotsBeforeApplyingAnyChild) {
    RouterHarness harness;
    harness.SetUp();
    const auto good = harness.sceneWorld.CreateEntity().Unwrap();
    const auto bad = harness.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(harness.world.AddComponent<UnregisteredDeleteComponent>(bad).IsOk());
    ASSERT_TRUE(harness.sceneEdit
                    ->RequestSelection({.targets = {*harness.sceneWorld.GetSceneId(good),
                                                    *harness.sceneWorld.GetSceneId(bad)}})
                    .IsOk());
    auto services = harness.Services();
    const auto result = harness.router.ExecuteByName("duct.command.edit.delete", services);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(harness.sceneWorld.EntityCount(), 2U);
    EXPECT_TRUE(harness.world.IsEntityValid(good));
    EXPECT_FALSE(harness.editContext.commandStack.CanUndo());
}

class TopLevelDeleteOrderTest : public ::testing::TestWithParam<int> {};

TEST_P(TopLevelDeleteOrderTest, UndoPreservesProjectedRootOrderLikeSingleDelete) {
    RouterHarness harness;
    harness.SetUp();
    const std::array<core::SceneEntityId, 3> ids{
        core::SceneEntityId{1, 0}, core::SceneEntityId{2, 0}, core::SceneEntityId{3, 0}};
    for (const auto id : ids) {
        ASSERT_TRUE(harness.sceneWorld.CreateEntityWithId(id).IsOk());
    }
    SelectionRequest request;
    request.targets.assign(ids.begin(), ids.begin() + GetParam());
    ASSERT_TRUE(harness.sceneEdit->RequestSelection(request).IsOk());
    auto services = harness.Services();
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.delete", services).IsOk());
    ASSERT_TRUE(harness.router.ExecuteByName("duct.command.edit.undo", services).IsOk());
    HierarchyUiState state;
    auto projected =
        HierarchyProjection::Project({.sceneWorld = &harness.sceneWorld,
                                      .frame = {.frameSerial = 17, .activeDocumentName = "Scene"},
                                      .uiState = &state});
    ASSERT_TRUE(projected.IsOk());
    const auto& rows = projected.Unwrap().Model().rows;
    ASSERT_EQ(rows.size(), 4U);
    for (std::size_t index = 0; index < ids.size(); ++index) {
        auto address = projected.Unwrap().Resolve(rows[index + 1].key);
        ASSERT_TRUE(address.IsOk());
        EXPECT_EQ(address.Unwrap().entity, ids[index]);
    }
}

INSTANTIATE_TEST_SUITE_P(RootCount, TopLevelDeleteOrderTest, ::testing::Values(1, 2));

TEST(EditorSceneCommands, RouterParentsInSelectionOrderAndUndoesTheWholeBatch) {
    RouterHarness h;
    h.SetUp();
    const auto oldParent = h.sceneWorld.CreateEntity().Unwrap();
    const auto parent = h.sceneWorld.CreateEntity().Unwrap();
    const auto first = h.sceneWorld.CreateEntity().Unwrap();
    const auto middle = h.sceneWorld.CreateEntity().Unwrap();
    const auto last = h.sceneWorld.CreateEntity().Unwrap();
    const auto descendant = h.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(h.sceneWorld.SetParent(descendant, first).IsOk());
    ASSERT_TRUE(
        h.sceneWorld.SetTransform(parent, {.position = {10, 0, 0}, .scale = {2, 2, 2}}).IsOk());
    ASSERT_TRUE(h.sceneWorld.SetTransform(first, {.position = {4, 0, 0}}).IsOk());
    ASSERT_TRUE(h.sceneWorld.SetParent(first, oldParent).IsOk());
    ASSERT_TRUE(h.sceneWorld.SetParent(middle, oldParent).IsOk());
    ASSERT_TRUE(h.sceneWorld.SetParent(last, oldParent).IsOk());
    ASSERT_TRUE(
        h.sceneEdit
            ->RequestSelection(
                {.targets = {*h.sceneWorld.GetSceneId(first), *h.sceneWorld.GetSceneId(descendant),
                             *h.sceneWorld.GetSceneId(last), *h.sceneWorld.GetSceneId(parent)}})
            .IsOk());
    auto services = h.Services();
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.object.set_parent", services).IsOk());
    EXPECT_EQ(h.sceneWorld.GetParent(first), parent);
    EXPECT_EQ(h.sceneWorld.GetParent(last), parent);
    EXPECT_EQ(h.sceneWorld.GetParent(descendant), first);
    ASSERT_EQ(h.sceneWorld.GetChildren(parent).size(), 2U);
    EXPECT_EQ(h.sceneWorld.GetChildren(parent)[0], first);
    EXPECT_EQ(h.sceneWorld.GetChildren(parent)[1], last);
    EXPECT_FLOAT_EQ(h.world.TryGetComponent<scene::Transform>(first)->position.x, -3.0F);
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.edit.undo", services).IsOk());
    EXPECT_EQ(h.sceneWorld.GetChildren(oldParent)[0], first);
    EXPECT_EQ(h.sceneWorld.GetChildren(oldParent)[1], middle);
    EXPECT_EQ(h.sceneWorld.GetChildren(oldParent)[2], last);
    EXPECT_FLOAT_EQ(h.world.TryGetComponent<scene::Transform>(first)->position.x, 4.0F);
    EXPECT_FALSE(h.editContext.commandStack.CanUndo());
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.edit.redo", services).IsOk());
    ASSERT_TRUE(h.sceneEdit
                    ->RequestSelection({.targets = {*h.sceneWorld.GetSceneId(first),
                                                    *h.sceneWorld.GetSceneId(last)}})
                    .IsOk());
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.object.clear_parent", services).IsOk());
    EXPECT_FALSE(h.sceneWorld.GetParent(first).has_value());
    EXPECT_FALSE(h.sceneWorld.GetParent(last).has_value());
    EXPECT_FLOAT_EQ(h.world.TryGetComponent<scene::Transform>(first)->position.x, 4.0F);
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.edit.undo", services).IsOk());
    EXPECT_EQ(h.sceneWorld.GetParent(first), parent);
    EXPECT_EQ(h.sceneWorld.GetChildren(parent)[0], first);
    EXPECT_EQ(h.sceneWorld.GetChildren(parent)[1], last);
    ASSERT_TRUE(h.sceneEdit
                    ->RequestSelection({.targets = {*h.sceneWorld.GetSceneId(parent),
                                                    *h.sceneWorld.GetSceneId(first)}})
                    .IsOk());
    const auto command = h.commandRegistry.Find("duct.command.object.set_parent").Unwrap();
    EXPECT_FALSE(h.commandRegistry.CanExecute(command, {}).Unwrap().executable);
}

TEST(EditorSceneCommands, ResetSkipsZeroValuesAndDoesNotRecordAnEmptyEdit) {
    RouterHarness h;
    h.SetUp();
    const auto first = h.sceneWorld.CreateEntity().Unwrap();
    const auto second = h.sceneWorld.CreateEntity().Unwrap();
    const auto rotation = math::Quat::FromAxisAngle({0, 0, 1}, 0.5F);
    ASSERT_TRUE(
        h.sceneWorld
            .SetTransform(second, {.position = {7, 8, 9}, .rotation = rotation, .scale = {2, 3, 4}})
            .IsOk());
    ASSERT_TRUE(h.sceneEdit
                    ->RequestSelection({.targets = {*h.sceneWorld.GetSceneId(first),
                                                    *h.sceneWorld.GetSceneId(second)}})
                    .IsOk());
    auto services = h.Services();
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.object.reset_position", services).IsOk());
    EXPECT_EQ(h.world.TryGetComponent<scene::Transform>(second)->position, math::float3{});
    EXPECT_EQ(h.world.TryGetComponent<scene::Transform>(second)->rotation, rotation);
    EXPECT_EQ(h.world.TryGetComponent<scene::Transform>(second)->scale, (math::float3{2, 3, 4}));
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.object.reset_position", services).IsOk());
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.edit.undo", services).IsOk());
    EXPECT_EQ(h.world.TryGetComponent<scene::Transform>(second)->position, (math::float3{7, 8, 9}));
    EXPECT_FALSE(h.editContext.commandStack.CanUndo());
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.object.reset_rotation", services).IsOk());
    EXPECT_EQ(h.world.TryGetComponent<scene::Transform>(second)->rotation, math::Quat::Identity());
    EXPECT_EQ(h.world.TryGetComponent<scene::Transform>(second)->position, (math::float3{7, 8, 9}));
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.object.reset_scale", services).IsOk());
    EXPECT_EQ(h.world.TryGetComponent<scene::Transform>(second)->scale, (math::float3{1, 1, 1}));
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.edit.undo", services).IsOk());
    EXPECT_EQ(h.world.TryGetComponent<scene::Transform>(second)->scale, (math::float3{2, 3, 4}));
}

TEST(EditorSceneCommands, RouterCreatesEmptyChildAndBoxAndSelectsTheirStableIdentity) {
    RouterHarness h;
    h.SetUp();
    auto services = h.Services();
    EXPECT_FALSE(h.sceneEdit->CanCreateEmptyChild());
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.create.empty", services).IsOk());
    const auto parent = *h.editContext.selection.primary;
    EXPECT_EQ(h.sceneWorld.GetName(parent), "Empty");
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.create.empty_child", services).IsOk());
    const auto child = *h.editContext.selection.primary;
    EXPECT_NE(child, parent);
    EXPECT_EQ(h.sceneWorld.GetParent(child), parent);
    EXPECT_EQ(h.editContext.selection.selected.size(), 1U);
    const auto childId = *h.sceneWorld.GetSceneId(child);
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.edit.undo", services).IsOk());
    EXPECT_FALSE(h.sceneWorld.FindBySceneId(childId).has_value());
    ASSERT_TRUE(h.router.ExecuteByName("duct.command.create.mesh.box", services).IsOk());
    const auto box = *h.editContext.selection.primary;
    EXPECT_EQ(h.sceneWorld.GetName(box), "Box");
    EXPECT_EQ(h.world.TryGetComponent<scene::Transform>(box)->position, math::float3{});
    EXPECT_EQ(h.editContext.selection.selected.size(), 1U);
}

} // namespace
} // namespace duct::editor
