#include "editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"

#include "engine/camera/camera_component.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_document.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_surfaces/editor_scene_context_deck_surface.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/editor_tools/create_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/select_tool.h"
#include "engine/ui/editor_tools/translate_tool.h"

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace duct::editor {
namespace {

[[nodiscard]] auto MakeFrame(std::span<const core::SceneEntityId> selected,
                             std::optional<core::SceneEntityId> primary,
                             std::string_view tool = "select") -> EditorProductFrameView {
    return {
        .frameSerial = 17,
        .activeDocumentName = "Foundry Blockout",
        .selectedEntities = selected,
        .primarySelection = primary,
        .activeToolName = tool,
    };
}

[[nodiscard]] auto FindHierarchyKey(const EditorSceneHierarchyModel& model, std::string_view label)
    -> EditorUiKey {
    const auto found = std::find_if(
        model.rows.begin(), model.rows.end(),
        [label](const EditorSceneHierarchyRowModel& row) { return row.label == label; });
    return found == model.rows.end() ? EditorUiKey{} : found->key;
}

[[nodiscard]] auto FindInspectorRow(const EditorInspectorModel& model, std::string_view label)
    -> const EditorInspectorRowModel* {
    for (const EditorInspectorSectionModel& section : model.sections) {
        const auto found = std::find_if(
            section.rows.begin(), section.rows.end(), [label](const EditorInspectorRowModel& row) {
                return std::visit([label](const auto& typed) { return typed.label == label; }, row);
            });
        if (found != section.rows.end()) {
            return &*found;
        }
    }
    return nullptr;
}

constexpr std::size_t kCreateDeckIndex = EditorSceneToolIndex(EditorSceneTool::Create);
constexpr std::size_t kSelectDeckIndex = EditorSceneToolIndex(EditorSceneTool::Select);
constexpr std::size_t kHelpSectionIndex =
    static_cast<std::size_t>(EditorSceneContextDeckSection::Help);

class EditorScenePanelIntegration : public ::testing::Test {
  protected:
    void SetUp() override {
        ASSERT_TRUE(tools_.Register(std::make_unique<SelectTool>()).IsOk());
        ASSERT_TRUE(tools_.Register(std::make_unique<TranslateTool>()).IsOk());
        ASSERT_TRUE(tools_.Register(std::make_unique<CreateTool>()).IsOk());
        ASSERT_TRUE(tools_.Activate("select").IsOk());
        sceneEdit_.SetToolManager(&tools_);
    }

    EditorToolManager tools_;
    editor_framework::EditContext editContext_{};
    EditorSceneInteractionSession interaction_{};
    EditorSelectionController selection_{};
    EditorSceneEditCoordinator sceneEdit_{editContext_, interaction_, selection_};
};

TEST_F(EditorScenePanelIntegration, EmptySceneProjectsANonExpandedHierarchyLeaf) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    EditorHierarchyUiState state;

    auto projected = EditorHierarchyProjection::Project(
        {.sceneWorld = &sceneWorld, .frame = MakeFrame({}, std::nullopt), .uiState = &state});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    ASSERT_EQ(projected.Unwrap().Model().rows.size(), 1U);
    EXPECT_EQ(projected.Unwrap().Model().rows.front().kind, EditorSceneHierarchyRowKind::SceneRoot);
    EXPECT_FALSE(projected.Unwrap().Model().rows.front().expandable);
    EXPECT_FALSE(projected.Unwrap().Model().rows.front().expanded);
}

TEST_F(EditorScenePanelIntegration, HierarchyProjectsDurableTreeAndDispatchesRealSelection) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();
    ASSERT_TRUE(parent.IsOk()) << parent.GetError().Message();
    ASSERT_TRUE(child.IsOk()) << child.GetError().Message();
    ASSERT_TRUE(sceneWorld.SetName(parent.Unwrap(), "Architecture").IsOk());
    ASSERT_TRUE(sceneWorld.SetName(child.Unwrap(), "Loading Platform").IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(child.Unwrap(), parent.Unwrap()).IsOk());

    const core::SceneEntityId parentId = *sceneWorld.GetSceneId(parent.Unwrap());
    const core::SceneEntityId childId = *sceneWorld.GetSceneId(child.Unwrap());
    const std::array selected{parentId};
    EditorHierarchyUiState state;
    auto projected = EditorHierarchyProjection::Project(
        {.sceneWorld = &sceneWorld, .frame = MakeFrame(selected, parentId), .uiState = &state});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    auto projection = std::move(projected).Unwrap();

    ASSERT_EQ(projection.Model().rows.size(), 3U);
    EXPECT_EQ(projection.Model().rows[0].kind, EditorSceneHierarchyRowKind::SceneRoot);
    EXPECT_FALSE(projection.Model().rows[0].selectable);
    EXPECT_TRUE(projection.Model().rows[1].selected);
    EXPECT_FALSE(projection.Model().rows[1].visibilityActionEnabled);
    EXPECT_EQ(projection.Model().rows[2].depth, 2U);

    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    EditorSceneInteractionSession interaction;
    EditorSelectionController selection;
    EditorSceneEditCoordinator sceneEdit(editContext, interaction, selection);
    const EditorUiKey childKey = FindHierarchyKey(projection.Model(), "Loading Platform");
    ASSERT_TRUE(childKey.IsValid());
    const std::array<EditorSceneHierarchyIntent, 1> selectIntent{
        EditorSelectSceneHierarchyRowIntent{.key = childKey}};
    ASSERT_TRUE(DispatchEditorHierarchyIntents(state, projection, selectIntent, sceneEdit).IsOk());
    ASSERT_TRUE(editContext.selection.primary.has_value());
    EXPECT_EQ(*editContext.selection.primary, child.Unwrap());

    const EditorUiKey parentKey = FindHierarchyKey(projection.Model(), "Architecture");
    const std::array<EditorSceneHierarchyIntent, 1> collapseIntent{
        EditorSetSceneHierarchyRowExpandedIntent{.key = parentKey, .expanded = false}};
    ASSERT_TRUE(
        DispatchEditorHierarchyIntents(state, projection, collapseIntent, sceneEdit).IsOk());
    const std::array selectedChild{childId};
    auto collapsed = EditorHierarchyProjection::Project(
        {.sceneWorld = &sceneWorld, .frame = MakeFrame(selectedChild, childId), .uiState = &state});
    ASSERT_TRUE(collapsed.IsOk()) << collapsed.GetError().Message();
    auto visibleRows = ProjectEditorSceneHierarchyRows(collapsed.Unwrap().Model());
    ASSERT_TRUE(visibleRows.IsOk()) << visibleRows.GetError().Message();
    EXPECT_EQ(visibleRows.Unwrap().size(), 2U);

    const std::array<EditorSceneHierarchyIntent, 1> unsupportedVisibility{
        EditorSetSceneHierarchyRowVisibleIntent{.key = parentKey, .visible = false}};
    EXPECT_TRUE(DispatchEditorHierarchyIntents(state, projection, unsupportedVisibility, sceneEdit)
                    .IsErr());
}

TEST_F(EditorScenePanelIntegration, InspectorProjectsTypedReflectionAndCommitsOrCancelsEdits) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    ASSERT_TRUE(sceneWorld.SetName(entity.Unwrap(), "Camera Rig").IsOk());
    ASSERT_TRUE(world.AddComponent<camera::CameraComponent>(entity.Unwrap()).IsOk());
    auto reflection = editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(reflection.IsOk()) << reflection.GetError().Message();

    const core::SceneEntityId id = *sceneWorld.GetSceneId(entity.Unwrap());
    const std::array selected{id};
    EditorInspectorUiState state;
    auto projected = EditorInspectorProjection::Project({.sceneWorld = &sceneWorld,
                                                         .reflection = &reflection.Unwrap(),
                                                         .frame = MakeFrame(selected, id),
                                                         .uiState = &state});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    auto projection = std::move(projected).Unwrap();

    ASSERT_NE(FindInspectorRow(projection.Model(), "Position"), nullptr);
    EXPECT_TRUE(std::holds_alternative<EditorInspectorFloat3RowModel>(
        *FindInspectorRow(projection.Model(), "Position")));
    EXPECT_TRUE(std::holds_alternative<EditorInspectorBoolRowModel>(
        *FindInspectorRow(projection.Model(), "Active")));
    EXPECT_TRUE(std::holds_alternative<EditorInspectorIntegerRowModel>(
        *FindInspectorRow(projection.Model(), "Priority")));
    EXPECT_TRUE(std::holds_alternative<EditorInspectorFloatRowModel>(
        *FindInspectorRow(projection.Model(), "Fov Y")));
    EXPECT_TRUE(std::holds_alternative<EditorInspectorEnumRowModel>(
        *FindInspectorRow(projection.Model(), "Projection")));

    const auto& positionRow =
        std::get<EditorInspectorFloat3RowModel>(*FindInspectorRow(projection.Model(), "Position"));
    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    EditorSceneInteractionSession interaction;
    EditorSelectionController selection;
    EditorSceneEditCoordinator coordinator{editContext, interaction, selection};
    scene::SceneSerializer serializer(reflection.Unwrap().Types());
    auto document = editor_documents::SceneDocument::Create(
        "Scenes/Inspector.ductscene", {}, sceneWorld, serializer, editContext.commandStack);
    ASSERT_TRUE(document.IsOk()) << document.GetError().Message();
    auto ownedDocument = std::move(document).Unwrap();
    coordinator.SetActiveDocument(ownedDocument.get());
    const EditorInspectorOwnerObservation owner{.paneDrawn = true,
                                                .observedKey = positionRow.key,
                                                .pointerInsideControl = true};
    const std::array<EditorInspectorIntent, 3> commitEdit{
        EditorEditInspectorPropertyIntent{.key = positionRow.key,
                                          .phase = EditorPropertyEditPhase::Begin},
        EditorEditInspectorPropertyIntent{.key = positionRow.key,
                                          .phase = EditorPropertyEditPhase::Update,
                                          .value = math::float3{4.0F, 5.0F, 6.0F}},
        EditorEditInspectorPropertyIntent{.key = positionRow.key,
                                          .phase = EditorPropertyEditPhase::Commit},
    };
    ASSERT_TRUE(coordinator
                    .DispatchInspector(commitEdit, owner, projection, reflection.Unwrap())
                    .IsOk());
    EXPECT_FALSE(editContext.commandStack.IsMergeGestureActive());
    EXPECT_EQ(world.GetComponent<scene::Transform>(entity.Unwrap()).Unwrap().get().position,
              (math::float3{4.0F, 5.0F, 6.0F}));
    ASSERT_TRUE(editContext.commandStack.Undo(ownedDocument->CommandContext()).IsOk());
    EXPECT_EQ(world.GetComponent<scene::Transform>(entity.Unwrap()).Unwrap().get().position,
              math::float3{});

    const std::array<EditorInspectorIntent, 2> beginAndUpdate{
        EditorEditInspectorPropertyIntent{.key = positionRow.key,
                                          .phase = EditorPropertyEditPhase::Begin},
        EditorEditInspectorPropertyIntent{.key = positionRow.key,
                                          .phase = EditorPropertyEditPhase::Update,
                                          .value = math::float3{9.0F, 8.0F, 7.0F}},
    };
    ASSERT_TRUE(
        coordinator
            .DispatchInspector(beginAndUpdate, owner, projection, reflection.Unwrap())
            .IsOk());
    const std::array<EditorInspectorIntent, 1> cancelEdit{EditorEditInspectorPropertyIntent{
        .key = positionRow.key, .phase = EditorPropertyEditPhase::Cancel}};
    ASSERT_TRUE(
        coordinator.DispatchInspector(cancelEdit, owner, projection, reflection.Unwrap())
            .IsOk());
    EXPECT_FALSE(editContext.commandStack.IsMergeGestureActive());
    EXPECT_EQ(world.GetComponent<scene::Transform>(entity.Unwrap()).Unwrap().get().position,
              math::float3{});
}

TEST_F(EditorScenePanelIntegration, InspectorMarksUnknownComponentsInIdentityStatus) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    const core::SceneEntityId id = *sceneWorld.GetSceneId(entity.Unwrap());
    auto reflection = editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(reflection.IsOk()) << reflection.GetError().Message();

    const std::array selected{id};
    EditorInspectorUiState state;

    // Plain entity keeps "Editable"; the status switches only when unknown
    // records are present.
    auto cleanProjected = EditorInspectorProjection::Project({.sceneWorld = &sceneWorld,
                                                              .reflection = &reflection.Unwrap(),
                                                              .frame = MakeFrame(selected, id),
                                                              .uiState = &state});
    ASSERT_TRUE(cleanProjected.IsOk()) << cleanProjected.GetError().Message();
    EXPECT_EQ(cleanProjected.Unwrap().Model().identity.status, "Editable");

    auto storeResult = world.GetSingleton<scene::SceneUnknownComponentStore>();
    ASSERT_TRUE(storeResult.IsOk());
    storeResult.Unwrap().get().byEntity[id].push_back(scene::UnknownComponentRecord{
        .typeHash = 0xDEADBEEFU,
        .schemaVersion = 1,
        .payload = {std::byte{0x01}},
    });

    auto unknownProjected = EditorInspectorProjection::Project({.sceneWorld = &sceneWorld,
                                                                .reflection = &reflection.Unwrap(),
                                                                .frame = MakeFrame(selected, id),
                                                                .uiState = &state});
    ASSERT_TRUE(unknownProjected.IsOk()) << unknownProjected.GetError().Message();
    EXPECT_EQ(unknownProjected.Unwrap().Model().identity.status, "Has unknown components");
    // The entity stays unlocked; this is not a whole-document lock.
    EXPECT_FALSE(unknownProjected.Unwrap().Model().identity.locked);
}

TEST_F(EditorScenePanelIntegration, InspectorProjectsAfterSerializerLoadAndSave) {
    auto reflection = editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(reflection.IsOk()) << reflection.GetError().Message();
    scene::SceneSerializer serializer(reflection.Unwrap().Types());

    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    ASSERT_TRUE(world.AddComponent<scene::MeshRenderer>(entity.Unwrap()).IsOk());
    const core::SceneEntityId id = *sceneWorld.GetSceneId(entity.Unwrap());

    auto saved = serializer.Save(sceneWorld);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();

    ecs::World loadedWorld;
    scene::SceneWorld loadedScene(loadedWorld);
    auto loaded = serializer.Load(loadedScene, saved.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_FALSE(loaded.Unwrap().HasUnknownComponents());

    const std::array selected{id};
    EditorInspectorUiState state;
    auto projected = EditorInspectorProjection::Project({.sceneWorld = &loadedScene,
                                                         .reflection = &reflection.Unwrap(),
                                                         .frame = MakeFrame(selected, id),
                                                         .uiState = &state});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    EXPECT_EQ(projected.Unwrap().Model().identity.status, "Editable");
    EXPECT_FALSE(projected.Unwrap().Model().identity.locked);
}

TEST_F(EditorScenePanelIntegration, ToolboxAndContextBarFailClosedAroundRealToolCapabilities) {
    EditorSceneControlsUiState uiState;
    auto projected =
        ProjectEditorSceneControls(MakeFrame({}, std::nullopt, "select"), {}, uiState);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& projection = projected.Unwrap();
    EXPECT_EQ(projection.toolbox.selectedTool, EditorSceneTool::Select);
    EXPECT_EQ(projection.toolbox.toolEnabled, (std::array<bool, kEditorSceneToolCount>{
                                                  true, true, true, true, false, false, true}));
    EXPECT_FALSE(projection.toolbox.contextDeckControlsEnabled);
    EXPECT_EQ(projection.contextToolbar.optionEnabled,
              (std::array<bool, 5>{false, false, false, false, false}));

    EditorSceneControlsUiState state;
    const std::array<EditorToolboxIntent, 2> rejectedBatch{
        EditorSelectToolboxToolIntent{.tool = EditorSceneTool::Move},
        EditorSelectToolboxToolIntent{.tool = EditorSceneTool::Transform},
    };
    EXPECT_TRUE(DispatchEditorToolboxIntents(state, rejectedBatch, sceneEdit_, std::nullopt).IsErr());
    EXPECT_EQ(tools_.ActiveToolName(), "select");

    const std::array<EditorToolboxIntent, 1> moveIntent{
        EditorSelectToolboxToolIntent{.tool = EditorSceneTool::Move}};
    ASSERT_TRUE(DispatchEditorToolboxIntents(state, moveIntent, sceneEdit_, std::nullopt).IsOk());
    EXPECT_EQ(tools_.ActiveToolName(), "translate");

    const std::array<EditorToolboxIntent, 1> createIntent{
        EditorSelectToolboxToolIntent{.tool = EditorSceneTool::Create}};
    ASSERT_TRUE(DispatchEditorToolboxIntents(state, createIntent, sceneEdit_, std::nullopt).IsOk());
    EXPECT_EQ(tools_.ActiveToolName(), "create");

    auto createProjected =
        ProjectEditorSceneControls(MakeFrame({}, std::nullopt, "create"), {}, state);
    ASSERT_TRUE(createProjected.IsOk()) << createProjected.GetError().Message();
    EXPECT_EQ(createProjected.Unwrap().toolbox.selectedTool, EditorSceneTool::Create);
    EXPECT_TRUE(createProjected.Unwrap().toolbox.contextDeckControlsEnabled);
    EXPECT_FALSE(createProjected.Unwrap().toolbox.contextDeckOpen);
    const auto* createDeck = std::get_if<EditorSceneCreateDeckModel>(
        &createProjected.Unwrap().toolbox.contextDecks[EditorSceneToolIndex(EditorSceneTool::Create)]
             .content);
    ASSERT_NE(createDeck, nullptr);
    EXPECT_EQ(createDeck->type, 0U);
    EXPECT_TRUE(EditorSurfaceIsReady(createDeck->capabilities.types[0]));
    EXPECT_FALSE(EditorSurfaceIsReady(createDeck->capabilities.types[1]));

    const std::array<EditorToolboxIntent, 1> boxType{
        EditorSceneContextDeckIntent{EditorSelectSceneCreateTypeIntent{0}}};
    EXPECT_TRUE(DispatchEditorToolboxIntents(state, boxType, sceneEdit_, std::nullopt).IsOk());
    EXPECT_EQ(tools_.ActiveToolName(), "create");

    const std::array<EditorToolboxIntent, 1> unsupportedType{
        EditorSceneContextDeckIntent{EditorSelectSceneCreateTypeIntent{2}}};
    auto unsupportedTypeResult =
        DispatchEditorToolboxIntents(state, unsupportedType, sceneEdit_, std::nullopt);
    EXPECT_TRUE(unsupportedTypeResult.IsErr());
    EXPECT_EQ(unsupportedTypeResult.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(tools_.ActiveToolName(), "create");

    const std::array<EditorToolboxIntent, 1> collapseDeck{
        EditorSceneContextDeckIntent{EditorCollapseSceneContextDeckIntent{}}};
    auto collapseResult =
        DispatchEditorToolboxIntents(state, collapseDeck, sceneEdit_, EditorSceneTool::Create);
    EXPECT_TRUE(collapseResult.IsErr());
    EXPECT_EQ(collapseResult.GetError().Code(), duct::ErrorCode::InvalidState);
    const std::array<EditorToolboxIntent, 1> reopenDeck{
        EditorSetToolboxContextDeckOpenIntent{true}};
    auto reopenResult = DispatchEditorToolboxIntents(state, reopenDeck, sceneEdit_, std::nullopt);
    EXPECT_TRUE(reopenResult.IsErr());
    EXPECT_EQ(reopenResult.GetError().Code(), duct::ErrorCode::InvalidState);

    const std::array<EditorToolboxIntent, 1> deckIntentWithoutProvenance{EditorSceneContextDeckIntent{
        EditorToggleSceneContextDeckSectionIntent{EditorSceneContextDeckSection::Help}}};
    auto orphanResult =
        DispatchEditorToolboxIntents(state, deckIntentWithoutProvenance, sceneEdit_, std::nullopt);
    EXPECT_TRUE(orphanResult.IsErr());
    EXPECT_EQ(orphanResult.GetError().Code(), duct::ErrorCode::InvalidState);

    const std::array<EditorToolboxIntent, 1> unsupportedDeckControl{EditorSceneContextDeckIntent{
        EditorSetSceneContextDeckOptionIntent{EditorSceneContextDeckOption::GridSnap, true}}};
    auto unsupportedControlResult = DispatchEditorToolboxIntents(
        state, unsupportedDeckControl, sceneEdit_, EditorSceneTool::Create);
    EXPECT_TRUE(unsupportedControlResult.IsErr());
    EXPECT_EQ(unsupportedControlResult.GetError().Code(), duct::ErrorCode::InvalidData);

    const std::array<EditorContextToolbarIntent, 1> unsupportedContext{
        EditorToggleSceneContextOptionIntent{.option = EditorSceneContextOption::GridSnap}};
    EXPECT_TRUE(DispatchEditorSceneContextToolbarIntents(unsupportedContext).IsErr());
}

TEST_F(EditorScenePanelIntegration, ContextDeckSectionTogglePersistsAcrossProjection) {
    EditorSceneControlsUiState state;
    const std::array<EditorToolboxIntent, 1> toggleHelp{EditorSceneContextDeckIntent{
        EditorToggleSceneContextDeckSectionIntent{EditorSceneContextDeckSection::Help}}};
    ASSERT_TRUE(
        DispatchEditorToolboxIntents(state, toggleHelp, sceneEdit_, EditorSceneTool::Create).IsOk());
    EXPECT_FALSE(state.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);

    auto reprojected =
        ProjectEditorSceneControls(MakeFrame({}, std::nullopt, "create"), {}, state);
    ASSERT_TRUE(reprojected.IsOk()) << reprojected.GetError().Message();
    EXPECT_FALSE(
        reprojected.Unwrap().toolbox.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);

    ASSERT_TRUE(
        DispatchEditorToolboxIntents(state, toggleHelp, sceneEdit_, EditorSceneTool::Create).IsOk());
    EXPECT_TRUE(state.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);
}

TEST_F(EditorScenePanelIntegration, ContextDeckScrollPersistsAcrossProjection) {
    EditorSceneControlsUiState state;
    const std::array<EditorToolboxIntent, 1> scroll{EditorSceneContextDeckIntent{
        EditorSetSceneContextDeckScrollIntent{18.0F}}};
    ASSERT_TRUE(
        DispatchEditorToolboxIntents(state, scroll, sceneEdit_, EditorSceneTool::Create).IsOk());
    EXPECT_FLOAT_EQ(state.contextDecks[kCreateDeckIndex].scrollOffset, 18.0F);

    auto reprojected =
        ProjectEditorSceneControls(MakeFrame({}, std::nullopt, "create"), {}, state);
    ASSERT_TRUE(reprojected.IsOk()) << reprojected.GetError().Message();
    EXPECT_FLOAT_EQ(reprojected.Unwrap().toolbox.contextDecks[kCreateDeckIndex].scrollOffset, 18.0F);
}

TEST_F(EditorScenePanelIntegration, ContextDeckViewStateIsIsolatedPerTool) {
    EditorSceneControlsUiState state;
    const std::array<EditorToolboxIntent, 1> toggleHelp{EditorSceneContextDeckIntent{
        EditorToggleSceneContextDeckSectionIntent{EditorSceneContextDeckSection::Help}}};
    ASSERT_TRUE(
        DispatchEditorToolboxIntents(state, toggleHelp, sceneEdit_, EditorSceneTool::Create).IsOk());
    EXPECT_FALSE(state.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);
    EXPECT_TRUE(state.contextDecks[kSelectDeckIndex].sections[kHelpSectionIndex]);

    const std::array<EditorToolboxIntent, 1> scroll{EditorSceneContextDeckIntent{
        EditorSetSceneContextDeckScrollIntent{12.0F}}};
    ASSERT_TRUE(
        DispatchEditorToolboxIntents(state, scroll, sceneEdit_, EditorSceneTool::Select).IsOk());
    EXPECT_FLOAT_EQ(state.contextDecks[kSelectDeckIndex].scrollOffset, 12.0F);
    EXPECT_FLOAT_EQ(state.contextDecks[kCreateDeckIndex].scrollOffset, 0.0F);
}

TEST_F(EditorScenePanelIntegration, FailedToolboxBatchCommitsNeitherToolNorViewState) {
    ASSERT_TRUE(tools_.Activate("create").IsOk());

    EditorSceneControlsUiState state;
    const std::array<EditorToolboxIntent, 3> mixedBatch{
        EditorSelectToolboxToolIntent{.tool = EditorSceneTool::Move},
        EditorSceneContextDeckIntent{
            EditorToggleSceneContextDeckSectionIntent{EditorSceneContextDeckSection::Help}},
        EditorSceneContextDeckIntent{EditorSetSceneContextDeckOptionIntent{
            EditorSceneContextDeckOption::GridSnap, true}},
    };
    auto failed =
        DispatchEditorToolboxIntents(state, mixedBatch, sceneEdit_, EditorSceneTool::Create);
    EXPECT_TRUE(failed.IsErr());
    EXPECT_EQ(tools_.ActiveToolName(), "create");
    EXPECT_TRUE(state.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);
    EXPECT_FLOAT_EQ(state.contextDecks[kCreateDeckIndex].scrollOffset, 0.0F);
}

} // namespace
} // namespace duct::editor
