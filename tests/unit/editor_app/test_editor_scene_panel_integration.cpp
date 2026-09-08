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
                             std::string_view tool = "select") -> ProductFrameView {
    return {
        .frameSerial = 17,
        .activeDocumentName = "Foundry Blockout",
        .selectedEntities = selected,
        .primarySelection = primary,
        .activeToolName = tool,
    };
}

[[nodiscard]] auto FindHierarchyKey(const SceneHierarchyModel& model, std::string_view label)
    -> UiKey {
    const auto found = std::find_if(
        model.rows.begin(), model.rows.end(),
        [label](const SceneHierarchyRowModel& row) { return row.label == label; });
    return found == model.rows.end() ? UiKey{} : found->key;
}

[[nodiscard]] auto FindInspectorRow(const InspectorModel& model, std::string_view label)
    -> const InspectorRowModel* {
    for (const InspectorSectionModel& section : model.sections) {
        const auto found = std::find_if(
            section.rows.begin(), section.rows.end(), [label](const InspectorRowModel& row) {
                return std::visit([label](const auto& typed) { return typed.label == label; }, row);
            });
        if (found != section.rows.end()) {
            return &*found;
        }
    }
    return nullptr;
}

constexpr std::size_t kCreateDeckIndex = SceneToolIndex(SceneTool::Create);
constexpr std::size_t kSelectDeckIndex = SceneToolIndex(SceneTool::Select);
constexpr std::size_t kHelpSectionIndex =
    static_cast<std::size_t>(SceneContextDeckSection::Help);

class EditorScenePanelIntegration : public ::testing::Test {
  protected:
    void SetUp() override {
        ASSERT_TRUE(tools_.Register(std::make_unique<SelectTool>()).IsOk());
        ASSERT_TRUE(tools_.Register(std::make_unique<TranslateTool>()).IsOk());
        ASSERT_TRUE(tools_.Register(std::make_unique<CreateTool>()).IsOk());
        ASSERT_TRUE(tools_.Activate("select").IsOk());
        sceneEdit_.SetToolManager(&tools_);
    }

    ToolManager tools_;
    editor_framework::EditContext editContext_{};
    SceneInteractionSession interaction_{};
    SelectionController selection_{};
    SceneEditCoordinator sceneEdit_{editContext_, interaction_, selection_};
};

TEST_F(EditorScenePanelIntegration, EmptySceneProjectsANonExpandedHierarchyLeaf) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    HierarchyUiState state;

    auto projected = HierarchyProjection::Project(
        {.sceneWorld = &sceneWorld, .frame = MakeFrame({}, std::nullopt), .uiState = &state});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    ASSERT_EQ(projected.Unwrap().Model().rows.size(), 1U);
    EXPECT_EQ(projected.Unwrap().Model().rows.front().kind, SceneHierarchyRowKind::SceneRoot);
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
    HierarchyUiState state;
    auto projected = HierarchyProjection::Project(
        {.sceneWorld = &sceneWorld, .frame = MakeFrame(selected, parentId), .uiState = &state});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    auto projection = std::move(projected).Unwrap();

    ASSERT_EQ(projection.Model().rows.size(), 3U);
    EXPECT_EQ(projection.Model().rows[0].kind, SceneHierarchyRowKind::SceneRoot);
    EXPECT_FALSE(projection.Model().rows[0].selectable);
    EXPECT_TRUE(projection.Model().rows[1].selected);
    EXPECT_FALSE(projection.Model().rows[1].visibilityActionEnabled);
    EXPECT_EQ(projection.Model().rows[2].depth, 2U);

    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    SceneInteractionSession interaction;
    SelectionController selection;
    SceneEditCoordinator sceneEdit(editContext, interaction, selection);
    const UiKey childKey = FindHierarchyKey(projection.Model(), "Loading Platform");
    ASSERT_TRUE(childKey.IsValid());
    const std::array<SceneHierarchyIntent, 1> selectIntent{
        SelectSceneHierarchyRowIntent{.key = childKey}};
    ASSERT_TRUE(DispatchHierarchyIntents(state, projection, selectIntent, sceneEdit).IsOk());
    ASSERT_TRUE(editContext.selection.primary.has_value());
    EXPECT_EQ(*editContext.selection.primary, child.Unwrap());

    const UiKey parentKey = FindHierarchyKey(projection.Model(), "Architecture");
    const std::array<SceneHierarchyIntent, 1> collapseIntent{
        SetSceneHierarchyRowExpandedIntent{.key = parentKey, .expanded = false}};
    ASSERT_TRUE(
        DispatchHierarchyIntents(state, projection, collapseIntent, sceneEdit).IsOk());
    const std::array selectedChild{childId};
    auto collapsed = HierarchyProjection::Project(
        {.sceneWorld = &sceneWorld, .frame = MakeFrame(selectedChild, childId), .uiState = &state});
    ASSERT_TRUE(collapsed.IsOk()) << collapsed.GetError().Message();
    auto visibleRows = ProjectSceneHierarchyRows(collapsed.Unwrap().Model());
    ASSERT_TRUE(visibleRows.IsOk()) << visibleRows.GetError().Message();
    EXPECT_EQ(visibleRows.Unwrap().size(), 2U);

    const std::array<SceneHierarchyIntent, 1> unsupportedVisibility{
        SetSceneHierarchyRowVisibleIntent{.key = parentKey, .visible = false}};
    EXPECT_TRUE(DispatchHierarchyIntents(state, projection, unsupportedVisibility, sceneEdit)
                    .IsErr());
}

TEST_F(EditorScenePanelIntegration, InspectorProjectsTypedReflectionAndCommitsOrCancelsEdits) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    ASSERT_TRUE(sceneWorld.SetName(entity.Unwrap(), "Camera Rig").IsOk());
    ASSERT_TRUE(world.AddComponent<camera::CameraComponent>(entity.Unwrap()).IsOk());
    auto reflection = editor_framework::ReflectionContext::Create();
    ASSERT_TRUE(reflection.IsOk()) << reflection.GetError().Message();

    const core::SceneEntityId id = *sceneWorld.GetSceneId(entity.Unwrap());
    const std::array selected{id};
    InspectorUiState state;
    auto projected = InspectorProjection::Project({.sceneWorld = &sceneWorld,
                                                         .reflection = &reflection.Unwrap(),
                                                         .frame = MakeFrame(selected, id),
                                                         .uiState = &state});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    auto projection = std::move(projected).Unwrap();

    ASSERT_NE(FindInspectorRow(projection.Model(), "Position"), nullptr);
    EXPECT_TRUE(std::holds_alternative<InspectorFloat3RowModel>(
        *FindInspectorRow(projection.Model(), "Position")));
    EXPECT_TRUE(std::holds_alternative<InspectorBoolRowModel>(
        *FindInspectorRow(projection.Model(), "Active")));
    EXPECT_TRUE(std::holds_alternative<InspectorIntegerRowModel>(
        *FindInspectorRow(projection.Model(), "Priority")));
    EXPECT_TRUE(std::holds_alternative<InspectorFloatRowModel>(
        *FindInspectorRow(projection.Model(), "Fov Y")));
    EXPECT_TRUE(std::holds_alternative<InspectorEnumRowModel>(
        *FindInspectorRow(projection.Model(), "Projection")));

    const auto& positionRow =
        std::get<InspectorFloat3RowModel>(*FindInspectorRow(projection.Model(), "Position"));
    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    SceneInteractionSession interaction;
    SelectionController selection;
    SceneEditCoordinator coordinator{editContext, interaction, selection};
    scene::SceneSerializer serializer(reflection.Unwrap().Types());
    auto document = editor_documents::SceneDocument::Create(
        "Scenes/Inspector.ductscene", {}, sceneWorld, serializer, editContext.commandStack);
    ASSERT_TRUE(document.IsOk()) << document.GetError().Message();
    auto ownedDocument = std::move(document).Unwrap();
    coordinator.SetActiveDocument(ownedDocument.get());
    const InspectorOwnerObservation owner{.paneDrawn = true,
                                                .observedKey = positionRow.key,
                                                .pointerInsideControl = true};
    const std::array<InspectorIntent, 3> commitEdit{
        EditInspectorPropertyIntent{.key = positionRow.key,
                                          .phase = PropertyEditPhase::Begin},
        EditInspectorPropertyIntent{.key = positionRow.key,
                                          .phase = PropertyEditPhase::Update,
                                          .value = math::float3{4.0F, 5.0F, 6.0F}},
        EditInspectorPropertyIntent{.key = positionRow.key,
                                          .phase = PropertyEditPhase::Commit},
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

    const std::array<InspectorIntent, 2> beginAndUpdate{
        EditInspectorPropertyIntent{.key = positionRow.key,
                                          .phase = PropertyEditPhase::Begin},
        EditInspectorPropertyIntent{.key = positionRow.key,
                                          .phase = PropertyEditPhase::Update,
                                          .value = math::float3{9.0F, 8.0F, 7.0F}},
    };
    ASSERT_TRUE(
        coordinator
            .DispatchInspector(beginAndUpdate, owner, projection, reflection.Unwrap())
            .IsOk());
    const std::array<InspectorIntent, 1> cancelEdit{EditInspectorPropertyIntent{
        .key = positionRow.key, .phase = PropertyEditPhase::Cancel}};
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
    auto reflection = editor_framework::ReflectionContext::Create();
    ASSERT_TRUE(reflection.IsOk()) << reflection.GetError().Message();

    const std::array selected{id};
    InspectorUiState state;

    // Plain entity keeps "Editable"; the status switches only when unknown
    // records are present.
    auto cleanProjected = InspectorProjection::Project({.sceneWorld = &sceneWorld,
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

    auto unknownProjected = InspectorProjection::Project({.sceneWorld = &sceneWorld,
                                                                .reflection = &reflection.Unwrap(),
                                                                .frame = MakeFrame(selected, id),
                                                                .uiState = &state});
    ASSERT_TRUE(unknownProjected.IsOk()) << unknownProjected.GetError().Message();
    EXPECT_EQ(unknownProjected.Unwrap().Model().identity.status, "Has unknown components");
    // The entity stays unlocked; this is not a whole-document lock.
    EXPECT_FALSE(unknownProjected.Unwrap().Model().identity.locked);
}

TEST_F(EditorScenePanelIntegration, InspectorProjectsAfterSerializerLoadAndSave) {
    auto reflection = editor_framework::ReflectionContext::Create();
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
    InspectorUiState state;
    auto projected = InspectorProjection::Project({.sceneWorld = &loadedScene,
                                                         .reflection = &reflection.Unwrap(),
                                                         .frame = MakeFrame(selected, id),
                                                         .uiState = &state});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    EXPECT_EQ(projected.Unwrap().Model().identity.status, "Editable");
    EXPECT_FALSE(projected.Unwrap().Model().identity.locked);
}

TEST_F(EditorScenePanelIntegration, ToolboxAndContextBarFailClosedAroundRealToolCapabilities) {
    SceneControlsUiState uiState;
    auto projected =
        ProjectSceneControls(MakeFrame({}, std::nullopt, "select"), {}, uiState);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& projection = projected.Unwrap();
    EXPECT_EQ(projection.toolbox.selectedTool, SceneTool::Select);
    EXPECT_EQ(projection.toolbox.toolEnabled, (std::array<bool, kSceneToolCount>{
                                                  true, true, true, true, false, false, true}));
    EXPECT_FALSE(projection.toolbox.contextDeckControlsEnabled);
    EXPECT_EQ(projection.contextToolbar.optionEnabled,
              (std::array<bool, 5>{false, false, false, false, false}));

    SceneControlsUiState state;
    const std::array<ToolboxIntent, 2> rejectedBatch{
        SelectToolboxToolIntent{.tool = SceneTool::Move},
        SelectToolboxToolIntent{.tool = SceneTool::Transform},
    };
    EXPECT_TRUE(DispatchToolboxIntents(state, rejectedBatch, sceneEdit_, std::nullopt).IsErr());
    EXPECT_EQ(tools_.ActiveToolName(), "select");

    const std::array<ToolboxIntent, 1> moveIntent{
        SelectToolboxToolIntent{.tool = SceneTool::Move}};
    ASSERT_TRUE(DispatchToolboxIntents(state, moveIntent, sceneEdit_, std::nullopt).IsOk());
    EXPECT_EQ(tools_.ActiveToolName(), "translate");

    const std::array<ToolboxIntent, 1> createIntent{
        SelectToolboxToolIntent{.tool = SceneTool::Create}};
    ASSERT_TRUE(DispatchToolboxIntents(state, createIntent, sceneEdit_, std::nullopt).IsOk());
    EXPECT_EQ(tools_.ActiveToolName(), "create");

    auto createProjected =
        ProjectSceneControls(MakeFrame({}, std::nullopt, "create"), {}, state);
    ASSERT_TRUE(createProjected.IsOk()) << createProjected.GetError().Message();
    EXPECT_EQ(createProjected.Unwrap().toolbox.selectedTool, SceneTool::Create);
    EXPECT_TRUE(createProjected.Unwrap().toolbox.contextDeckControlsEnabled);
    EXPECT_FALSE(createProjected.Unwrap().toolbox.contextDeckOpen);
    const auto* createDeck = std::get_if<SceneCreateDeckModel>(
        &createProjected.Unwrap().toolbox.contextDecks[SceneToolIndex(SceneTool::Create)]
             .content);
    ASSERT_NE(createDeck, nullptr);
    EXPECT_EQ(createDeck->type, 0U);
    EXPECT_TRUE(SurfaceIsReady(createDeck->capabilities.types[0]));
    EXPECT_FALSE(SurfaceIsReady(createDeck->capabilities.types[1]));

    const std::array<ToolboxIntent, 1> boxType{
        SceneContextDeckIntent{SelectSceneCreateTypeIntent{0}}};
    EXPECT_TRUE(DispatchToolboxIntents(state, boxType, sceneEdit_, std::nullopt).IsOk());
    EXPECT_EQ(tools_.ActiveToolName(), "create");

    const std::array<ToolboxIntent, 1> unsupportedType{
        SceneContextDeckIntent{SelectSceneCreateTypeIntent{2}}};
    auto unsupportedTypeResult =
        DispatchToolboxIntents(state, unsupportedType, sceneEdit_, std::nullopt);
    EXPECT_TRUE(unsupportedTypeResult.IsErr());
    EXPECT_EQ(unsupportedTypeResult.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(tools_.ActiveToolName(), "create");

    const std::array<ToolboxIntent, 1> collapseDeck{
        SceneContextDeckIntent{CollapseSceneContextDeckIntent{}}};
    auto collapseResult =
        DispatchToolboxIntents(state, collapseDeck, sceneEdit_, SceneTool::Create);
    EXPECT_TRUE(collapseResult.IsErr());
    EXPECT_EQ(collapseResult.GetError().Code(), duct::ErrorCode::InvalidState);
    const std::array<ToolboxIntent, 1> reopenDeck{
        SetToolboxContextDeckOpenIntent{true}};
    auto reopenResult = DispatchToolboxIntents(state, reopenDeck, sceneEdit_, std::nullopt);
    EXPECT_TRUE(reopenResult.IsErr());
    EXPECT_EQ(reopenResult.GetError().Code(), duct::ErrorCode::InvalidState);

    const std::array<ToolboxIntent, 1> deckIntentWithoutProvenance{SceneContextDeckIntent{
        ToggleSceneContextDeckSectionIntent{SceneContextDeckSection::Help}}};
    auto orphanResult =
        DispatchToolboxIntents(state, deckIntentWithoutProvenance, sceneEdit_, std::nullopt);
    EXPECT_TRUE(orphanResult.IsErr());
    EXPECT_EQ(orphanResult.GetError().Code(), duct::ErrorCode::InvalidState);

    const std::array<ToolboxIntent, 1> unsupportedDeckControl{SceneContextDeckIntent{
        SetSceneContextDeckOptionIntent{SceneContextDeckOption::GridSnap, true}}};
    auto unsupportedControlResult = DispatchToolboxIntents(
        state, unsupportedDeckControl, sceneEdit_, SceneTool::Create);
    EXPECT_TRUE(unsupportedControlResult.IsErr());
    EXPECT_EQ(unsupportedControlResult.GetError().Code(), duct::ErrorCode::InvalidData);

    const std::array<ContextToolbarIntent, 1> unsupportedContext{
        ToggleSceneContextOptionIntent{.option = SceneContextOption::GridSnap}};
    EXPECT_TRUE(DispatchSceneContextToolbarIntents(unsupportedContext).IsErr());
}

TEST_F(EditorScenePanelIntegration, ContextDeckSectionTogglePersistsAcrossProjection) {
    SceneControlsUiState state;
    const std::array<ToolboxIntent, 1> toggleHelp{SceneContextDeckIntent{
        ToggleSceneContextDeckSectionIntent{SceneContextDeckSection::Help}}};
    ASSERT_TRUE(
        DispatchToolboxIntents(state, toggleHelp, sceneEdit_, SceneTool::Create).IsOk());
    EXPECT_FALSE(state.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);

    auto reprojected =
        ProjectSceneControls(MakeFrame({}, std::nullopt, "create"), {}, state);
    ASSERT_TRUE(reprojected.IsOk()) << reprojected.GetError().Message();
    EXPECT_FALSE(
        reprojected.Unwrap().toolbox.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);

    ASSERT_TRUE(
        DispatchToolboxIntents(state, toggleHelp, sceneEdit_, SceneTool::Create).IsOk());
    EXPECT_TRUE(state.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);
}

TEST_F(EditorScenePanelIntegration, ContextDeckScrollPersistsAcrossProjection) {
    SceneControlsUiState state;
    const std::array<ToolboxIntent, 1> scroll{SceneContextDeckIntent{
        SetSceneContextDeckScrollIntent{18.0F}}};
    ASSERT_TRUE(
        DispatchToolboxIntents(state, scroll, sceneEdit_, SceneTool::Create).IsOk());
    EXPECT_FLOAT_EQ(state.contextDecks[kCreateDeckIndex].scrollOffset, 18.0F);

    auto reprojected =
        ProjectSceneControls(MakeFrame({}, std::nullopt, "create"), {}, state);
    ASSERT_TRUE(reprojected.IsOk()) << reprojected.GetError().Message();
    EXPECT_FLOAT_EQ(reprojected.Unwrap().toolbox.contextDecks[kCreateDeckIndex].scrollOffset, 18.0F);
}

TEST_F(EditorScenePanelIntegration, ContextDeckViewStateIsIsolatedPerTool) {
    SceneControlsUiState state;
    const std::array<ToolboxIntent, 1> toggleHelp{SceneContextDeckIntent{
        ToggleSceneContextDeckSectionIntent{SceneContextDeckSection::Help}}};
    ASSERT_TRUE(
        DispatchToolboxIntents(state, toggleHelp, sceneEdit_, SceneTool::Create).IsOk());
    EXPECT_FALSE(state.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);
    EXPECT_TRUE(state.contextDecks[kSelectDeckIndex].sections[kHelpSectionIndex]);

    const std::array<ToolboxIntent, 1> scroll{SceneContextDeckIntent{
        SetSceneContextDeckScrollIntent{12.0F}}};
    ASSERT_TRUE(
        DispatchToolboxIntents(state, scroll, sceneEdit_, SceneTool::Select).IsOk());
    EXPECT_FLOAT_EQ(state.contextDecks[kSelectDeckIndex].scrollOffset, 12.0F);
    EXPECT_FLOAT_EQ(state.contextDecks[kCreateDeckIndex].scrollOffset, 0.0F);
}

TEST_F(EditorScenePanelIntegration, FailedToolboxBatchCommitsNeitherToolNorViewState) {
    ASSERT_TRUE(tools_.Activate("create").IsOk());

    SceneControlsUiState state;
    const std::array<ToolboxIntent, 3> mixedBatch{
        SelectToolboxToolIntent{.tool = SceneTool::Move},
        SceneContextDeckIntent{
            ToggleSceneContextDeckSectionIntent{SceneContextDeckSection::Help}},
        SceneContextDeckIntent{SetSceneContextDeckOptionIntent{
            SceneContextDeckOption::GridSnap, true}},
    };
    auto failed =
        DispatchToolboxIntents(state, mixedBatch, sceneEdit_, SceneTool::Create);
    EXPECT_TRUE(failed.IsErr());
    EXPECT_EQ(tools_.ActiveToolName(), "create");
    EXPECT_TRUE(state.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);
    EXPECT_FLOAT_EQ(state.contextDecks[kCreateDeckIndex].scrollOffset, 0.0F);
}

} // namespace
} // namespace duct::editor
