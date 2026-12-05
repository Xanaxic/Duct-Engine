#include "editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"

#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/camera/camera_component.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/recent_log.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_surfaces/editor_scene_context_deck_surface.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/editor_tools/create_tool.h"
#include "engine/ui/editor_tools/editor_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/select_tool.h"
#include "engine/ui/editor_tools/translate_tool.h"

#include <gtest/gtest.h>

#include <array>
#include <limits>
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

[[nodiscard]] auto FindHierarchyKey(const hierarchy::Model& model, std::string_view label)
    -> UiKey {
    const auto found =
        std::find_if(model.rows.begin(), model.rows.end(),
                     [label](const hierarchy::RowModel& row) { return row.label == label; });
    return found == model.rows.end() ? UiKey{} : found->key;
}

[[nodiscard]] auto FindInspectorRow(const inspector::Model& model, std::string_view label)
    -> const inspector::RowModel* {
    for (const inspector::SectionModel& section : model.sections) {
        const auto found = std::find_if(
            section.rows.begin(), section.rows.end(), [label](const inspector::RowModel& row) {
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
constexpr std::size_t kHelpSectionIndex = static_cast<std::size_t>(SceneContextDeckSection::Help);

class EditorScenePanelIntegration : public ::testing::Test {
  protected:
    void SetUp() override {
        ASSERT_TRUE(tools_.Register(std::make_unique<SelectTool>()).IsOk());
        ASSERT_TRUE(tools_.Register(std::make_unique<TranslateTool>()).IsOk());
        ASSERT_TRUE(tools_.Register(std::make_unique<CreateTool>()).IsOk());
        ASSERT_TRUE(tools_.Activate("select").IsOk());
        sceneEdit_.SetToolManager(&tools_);
        ASSERT_TRUE(
            editor_framework::RegisterBuiltinActionsAndBindings(actions_, bindings_).IsOk());
        ASSERT_TRUE(router_
                        .Initialize({.commands = &commands_,
                                     .editContext = &editContext_,
                                     .documents = &documents_,
                                     .tools = &tools_,
                                     .sceneEdit = &sceneEdit_})
                        .IsOk());
        ASSERT_TRUE(router_.RegisterBuiltinCommands().IsOk());
    }

    ToolManager tools_;
    editor_framework::EditContext editContext_{};
    SceneInteractionSession interaction_{};
    SelectionController selection_{};
    SceneEditCoordinator sceneEdit_{editContext_, interaction_, selection_};
    editor_framework::ActionRegistry actions_;
    editor_framework::BindingRegistry bindings_{actions_};
    editor_framework::CommandRegistry commands_;
    DocumentController documents_;
    CommandRouter router_;
};

struct ToolSettingCase {
    ContextToolbarIntent intent;
    SceneToolSettings expected;
};

class SceneToolSettingIntegration : public EditorScenePanelIntegration,
                                    public ::testing::WithParamInterface<ToolSettingCase> {};

TEST_P(SceneToolSettingIntegration, DispatchUpdatesOnlyTheRequestedSetting) {
    const auto& test = GetParam();
    ASSERT_TRUE(DispatchContextToolbarIntents(std::span{&test.intent, 1}, sceneEdit_).IsOk());
    const auto& actual = sceneEdit_.ToolSettings();
    EXPECT_EQ(actual.space, test.expected.space);
    EXPECT_EQ(actual.pivotPoint, test.expected.pivotPoint);
    EXPECT_EQ(actual.gridSnap, test.expected.gridSnap);
    EXPECT_EQ(actual.angleSnap, test.expected.angleSnap);
    EXPECT_EQ(actual.gridSizeIndex, test.expected.gridSizeIndex);
    EXPECT_EQ(actual.angleStepIndex, test.expected.angleStepIndex);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST_P(SceneToolSettingIntegration, ProjectionReflectsTheOwnerSetting) {
    const auto& test = GetParam();
    ASSERT_TRUE(DispatchContextToolbarIntents(std::span{&test.intent, 1}, sceneEdit_).IsOk());
    auto projected = ProjectSceneControls(MakeFrame({}, std::nullopt, "translate"), {}, {},
                                          sceneEdit_.ToolSettings(), commands_, bindings_, {});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& toolbar = projected.Unwrap().contextToolbar;
    EXPECT_EQ(toolbar.coordinateSpace, test.expected.space);
    EXPECT_EQ(toolbar.pivotPoint, test.expected.pivotPoint);
    EXPECT_EQ(toolbar.gridSnap, test.expected.gridSnap);
    EXPECT_EQ(toolbar.angleSnap, test.expected.angleSnap);
    EXPECT_EQ(toolbar.gridSizeIndex, test.expected.gridSizeIndex);
    EXPECT_EQ(toolbar.angleStepIndex, test.expected.angleStepIndex);
    EXPECT_TRUE(toolbar.coordinateSpaceEnabled);
    EXPECT_TRUE(toolbar.gridSizeEnabled);
    EXPECT_TRUE(toolbar.angleStepEnabled);
    EXPECT_TRUE(toolbar.optionEnabled[static_cast<std::size_t>(SceneContextOption::GridSnap)]);
    EXPECT_TRUE(toolbar.optionEnabled[static_cast<std::size_t>(SceneContextOption::AngleSnap)]);
    EXPECT_TRUE(toolbar.pivotPointEnabled);
    EXPECT_FALSE(toolbar.optionEnabled[static_cast<std::size_t>(SceneContextOption::VertexSnap)]);
    EXPECT_FALSE(toolbar.optionEnabled[static_cast<std::size_t>(SceneContextOption::SurfaceSnap)]);
    EXPECT_FALSE(
        toolbar.optionEnabled[static_cast<std::size_t>(SceneContextOption::LockSelection)]);
}

INSTANTIATE_TEST_SUITE_P(
    ContextBar, SceneToolSettingIntegration,
    ::testing::Values(ToolSettingCase{SelectCoordinateSpaceIntent{CoordinateSpace::Local},
                                      {.space = CoordinateSpace::Local}},
                      ToolSettingCase{ToggleSceneContextOptionIntent{SceneContextOption::GridSnap},
                                      {.gridSnap = false}},
                      ToolSettingCase{ToggleSceneContextOptionIntent{SceneContextOption::AngleSnap},
                                      {.angleSnap = false}},
                      ToolSettingCase{SetGridSizeIntent{2}, {.gridSizeIndex = 2}},
                      ToolSettingCase{SetAngleStepIntent{5}, {.angleStepIndex = 5}},
                      ToolSettingCase{SelectPivotPointIntent{PivotPoint::Active},
                                      {.pivotPoint = PivotPoint::Active}},
                      ToolSettingCase{SelectPivotPointIntent{PivotPoint::Individual},
                                      {.pivotPoint = PivotPoint::Individual}}));

class InvalidSceneToolSettings : public EditorScenePanelIntegration,
                                 public ::testing::WithParamInterface<SceneToolSettings> {};

TEST_P(InvalidSceneToolSettings, OwnerRejectsInvalidSettingsWithoutChangingState) {
    const SceneToolSettings before{.space = CoordinateSpace::Local,
                                   .gridSnap = false,
                                   .angleSnap = false,
                                   .gridSizeIndex = 2,
                                   .angleStepIndex = 5};
    ASSERT_TRUE(sceneEdit_.SetToolSettings(before).IsOk());

    auto result = sceneEdit_.SetToolSettings(GetParam());

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    const auto& actual = sceneEdit_.ToolSettings();
    EXPECT_EQ(actual.space, before.space);
    EXPECT_EQ(actual.gridSnap, before.gridSnap);
    EXPECT_EQ(actual.angleSnap, before.angleSnap);
    EXPECT_EQ(actual.gridSizeIndex, before.gridSizeIndex);
    EXPECT_EQ(actual.angleStepIndex, before.angleStepIndex);
}

INSTANTIATE_TEST_SUITE_P(
    Owner, InvalidSceneToolSettings,
    ::testing::Values(SceneToolSettings{.space = static_cast<CoordinateSpace>(255)},
                      SceneToolSettings{.gridSizeIndex = std::numeric_limits<std::size_t>::max()},
                      SceneToolSettings{
                          .angleStepIndex = std::numeric_limits<std::size_t>::max()}));

class RejectedSceneToolSetting : public EditorScenePanelIntegration,
                                 public ::testing::WithParamInterface<ContextToolbarIntent> {};

TEST_P(RejectedSceneToolSetting, RejectedIntentLeavesTheEntireBatchUnapplied) {
    const std::array<ContextToolbarIntent, 3> intents{
        ToggleSceneContextOptionIntent{SceneContextOption::GridSnap}, GetParam(),
        ToggleSceneContextOptionIntent{SceneContextOption::AngleSnap}};
    auto result = DispatchContextToolbarIntents(intents, sceneEdit_);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_TRUE(sceneEdit_.ToolSettings().gridSnap);
    EXPECT_EQ(sceneEdit_.ToolSettings().space, CoordinateSpace::World);
    EXPECT_EQ(sceneEdit_.ToolSettings().gridSizeIndex, 1U);
    EXPECT_EQ(sceneEdit_.ToolSettings().angleStepIndex, 3U);
}

INSTANTIATE_TEST_SUITE_P(
    ContextBar, RejectedSceneToolSetting,
    ::testing::Values(
        ContextToolbarIntent{SelectPivotPointIntent{static_cast<PivotPoint>(255)}},
        ContextToolbarIntent{ToggleSceneContextOptionIntent{SceneContextOption::VertexSnap}},
        ContextToolbarIntent{ToggleSceneContextOptionIntent{SceneContextOption::SurfaceSnap}},
        ContextToolbarIntent{ToggleSceneContextOptionIntent{SceneContextOption::LockSelection}},
        ContextToolbarIntent{SelectCoordinateSpaceIntent{static_cast<CoordinateSpace>(255)}},
        ContextToolbarIntent{SetGridSizeIntent{std::numeric_limits<std::size_t>::max()}},
        ContextToolbarIntent{SetAngleStepIntent{std::numeric_limits<std::size_t>::max()}}));

TEST_F(EditorScenePanelIntegration, EmptySceneProjectsANonExpandedHierarchyLeaf) {
    ecs::World world;
    scene::World sceneWorld(world);
    HierarchyUiState state;

    auto projected = HierarchyProjection::Project(
        {.sceneWorld = &sceneWorld, .frame = MakeFrame({}, std::nullopt), .uiState = &state});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    ASSERT_EQ(projected.Unwrap().Model().rows.size(), 1U);
    EXPECT_EQ(projected.Unwrap().Model().rows.front().kind, hierarchy::RowKind::SceneRoot);
    EXPECT_FALSE(projected.Unwrap().Model().rows.front().expandable);
    EXPECT_FALSE(projected.Unwrap().Model().rows.front().expanded);
}

TEST_F(EditorScenePanelIntegration, HierarchyProjectsDurableTreeAndDispatchesRealSelection) {
    ecs::World world;
    scene::World sceneWorld(world);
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
    const HierarchyCapabilities capabilities{.visibility = true, .locking = true};
    auto projected = HierarchyProjection::Project({.sceneWorld = &sceneWorld,
                                                   .frame = MakeFrame(selected, parentId),
                                                   .uiState = &state,
                                                   .capabilities = capabilities});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    auto projection = std::move(projected).Unwrap();

    ASSERT_EQ(projection.Model().rows.size(), 3U);
    EXPECT_EQ(projection.Model().rows[0].kind, hierarchy::RowKind::SceneRoot);
    EXPECT_FALSE(projection.Model().rows[0].selectable);
    EXPECT_TRUE(projection.Model().rows[1].selected);
    EXPECT_TRUE(projection.Model().rows[1].visibilityActionEnabled);
    EXPECT_EQ(projection.Model().rows[2].depth, 2U);

    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    SceneInteractionSession interaction;
    SelectionController selection;
    SceneEditCoordinator sceneEdit(editContext, interaction, selection);
    const UiKey childKey = FindHierarchyKey(projection.Model(), "Loading Platform");
    ASSERT_TRUE(childKey.IsValid());
    const std::array<hierarchy::Intent, 1> selectIntent{
        hierarchy::SelectRowIntent{.key = childKey}};
    ASSERT_TRUE(
        DispatchHierarchyIntents(state, projection, selectIntent, sceneEdit, sceneWorld).IsOk());
    ASSERT_TRUE(editContext.selection.primary.has_value());
    EXPECT_EQ(*editContext.selection.primary, child.Unwrap());

    const UiKey parentKey = FindHierarchyKey(projection.Model(), "Architecture");
    const std::array<hierarchy::Intent, 1> collapseIntent{
        hierarchy::SetRowExpandedIntent{.key = parentKey, .expanded = false}};
    ASSERT_TRUE(
        DispatchHierarchyIntents(state, projection, collapseIntent, sceneEdit, sceneWorld).IsOk());
    const std::array selectedChild{childId};
    auto collapsed = HierarchyProjection::Project(
        {.sceneWorld = &sceneWorld, .frame = MakeFrame(selectedChild, childId), .uiState = &state});
    ASSERT_TRUE(collapsed.IsOk()) << collapsed.GetError().Message();
    auto visibleRows = hierarchy::ProjectRows(collapsed.Unwrap().Model());
    ASSERT_TRUE(visibleRows.IsOk()) << visibleRows.GetError().Message();
    EXPECT_EQ(visibleRows.Unwrap().size(), 2U);

    const std::array<hierarchy::Intent, 1> hideParent{
        hierarchy::SetRowVisibleIntent{.key = parentKey, .visible = false}};
    ASSERT_TRUE(
        DispatchHierarchyIntents(state, projection, hideParent, sceneEdit, sceneWorld, capabilities)
            .IsOk());
    EXPECT_TRUE(sceneEdit.HiddenSceneIds().contains(parentId));
    EXPECT_FALSE(sceneEdit.HiddenSceneIds().contains(childId));
    const std::array<hierarchy::Intent, 1> lockChild{
        hierarchy::SetRowLockedIntent{.key = childKey, .locked = true}};
    ASSERT_TRUE(
        DispatchHierarchyIntents(state, projection, lockChild, sceneEdit, sceneWorld, capabilities)
            .IsOk());
    EXPECT_TRUE(sceneEdit.LockedSceneIds().contains(childId));
    ASSERT_TRUE(sceneEdit.DeselectAll().IsOk());
    ASSERT_TRUE(DispatchHierarchyIntents(state, projection, selectIntent, sceneEdit, sceneWorld,
                                         capabilities)
                    .IsOk());
    EXPECT_EQ(editContext.selection.primary, child.Unwrap());
    auto withState = HierarchyProjection::Project({.sceneWorld = &sceneWorld,
                                                   .frame = MakeFrame(selectedChild, childId),
                                                   .uiState = &state,
                                                   .capabilities = capabilities,
                                                   .hidden = &sceneEdit.HiddenSceneIds(),
                                                   .locked = &sceneEdit.LockedSceneIds()});
    ASSERT_TRUE(withState.IsOk());
    EXPECT_FALSE(withState.Unwrap().Model().rows[1].visible);
    EXPECT_TRUE(withState.Unwrap().Model().rows[2].locked);
    EXPECT_TRUE(withState.Unwrap().Model().rows[2].selectable);

    const auto visible = [&] {
        auto current = HierarchyProjection::Project({.sceneWorld = &sceneWorld,
                                                     .frame = MakeFrame(selectedChild, childId),
                                                     .uiState = &state,
                                                     .capabilities = capabilities});
        if (current.IsErr())
            return Result<std::vector<std::size_t>>::Err(std::move(current).TakeError());
        return hierarchy::ProjectRows(current.Unwrap().Model());
    };
    const auto apply = [&](hierarchy::Intent intent) {
        return DispatchHierarchyIntents(state, projection, {&intent, 1}, sceneEdit, sceneWorld,
                                        capabilities);
    };
    ASSERT_TRUE(apply(hierarchy::SetRowExpandedIntent{.key = parentKey, .expanded = true}).IsOk());
    ASSERT_TRUE(apply(hierarchy::SetFilterIntent{.filter = "loading"}).IsOk());
    EXPECT_EQ(visible().Unwrap(), (std::vector<std::size_t>{0, 1, 2}));
    ASSERT_TRUE(apply(hierarchy::SetRowExpandedIntent{.key = parentKey, .expanded = false}).IsOk());
    EXPECT_EQ(visible().Unwrap(), (std::vector<std::size_t>{0, 1}));
    ASSERT_TRUE(apply(hierarchy::SetFilterIntent{}).IsOk());
    EXPECT_EQ(visible().Unwrap(), (std::vector<std::size_t>{0, 1, 2}));
    EXPECT_FALSE(state.collapsedEntities.contains(parentId));
}

TEST_F(EditorScenePanelIntegration, HierarchySortsNamesIgnoringCaseAndPreservesPrimaryIdentity) {
    ecs::World world;
    scene::World sceneWorld(world);
    HierarchyUiState state;
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(parent, "Collection").IsOk());
    constexpr std::array authored{"beta", "Alpha", "alpha", "Zebra"};
    std::array<core::SceneEntityId, authored.size()> selected{};
    for (std::size_t i = 0; i < authored.size(); ++i) {
        const auto child = sceneWorld.CreateEntity().Unwrap();
        ASSERT_TRUE(sceneWorld.SetName(child, authored[i]).IsOk());
        ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
        selected[i] = *sceneWorld.GetSceneId(child);
    }

    for (const auto sort :
         {hierarchy::Sort::Manual, hierarchy::Sort::Name, hierarchy::Sort::Type}) {
        state.sort = sort;
        auto projected = HierarchyProjection::Project({.sceneWorld = &sceneWorld,
                                                       .frame = MakeFrame(selected, selected[0]),
                                                       .uiState = &state});
        ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
        const auto rows = projected.Unwrap().Model().rows;
        ASSERT_EQ(rows.size(), authored.size() + 2U);
        const std::array sorted{"Alpha", "alpha", "beta", "Zebra"};
        const auto& expected = sort == hierarchy::Sort::Manual ? authored : sorted;
        for (std::size_t i = 0; i < expected.size(); ++i) {
            EXPECT_EQ(rows[i + 2].label, expected[i]);
            EXPECT_EQ(rows[i + 2].primary, rows[i + 2].entity == selected[0]);
            EXPECT_TRUE(rows[i + 2].selected);
        }
        EXPECT_FALSE(rows.front().primary);
    }
}

TEST_F(EditorScenePanelIntegration, EffectiveFlagsInheritOnlyDownwardAndPreserveLocalChildFlags) {
    ecs::World world;
    scene::World sceneWorld(world);
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    const auto peer = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(peer, parent).IsOk());
    const auto parentId = *sceneWorld.GetSceneId(parent);
    const auto childId = *sceneWorld.GetSceneId(child);
    const auto peerId = *sceneWorld.GetSceneId(peer);
    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    SceneInteractionSession interaction;
    SelectionController selection;
    SceneEditCoordinator sceneEdit(editContext, interaction, selection);

    ASSERT_TRUE(sceneEdit.SetEntityLocked(childId, true).IsOk());
    EXPECT_EQ(sceneEdit.FindLockSource(parentId), std::nullopt);
    EXPECT_EQ(sceneEdit.FindSubtreeLockSource(std::span{&parentId, 1}), SceneLockSource{childId});
    ASSERT_TRUE(sceneEdit.SetEntityLocked(parentId, true).IsOk());
    ASSERT_TRUE(sceneEdit.SetEntityVisible(parentId, false).IsOk());
    EXPECT_EQ(sceneEdit.FindLockSource(childId), SceneLockSource{childId});
    EXPECT_EQ(sceneEdit.FindLockSource(peerId), SceneLockSource{parentId});
    EXPECT_TRUE(sceneEdit.EffectiveHiddenSceneIds().contains(peerId));
    EXPECT_FALSE(sceneEdit.HiddenSceneIds().contains(peerId));

    ASSERT_TRUE(sceneEdit.SetEntityLocked(parentId, false).IsOk());
    EXPECT_TRUE(sceneEdit.EffectiveLockedSceneIds().contains(childId));
    EXPECT_FALSE(sceneEdit.EffectiveLockedSceneIds().contains(peerId));
}

TEST_F(EditorScenePanelIntegration, GroupActionsAndLockLocationPreserveSceneEntities) {
    ecs::World storage;
    scene::World world(storage);
    editContext_.sceneWorld = &world;
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto document =
        SceneDocument::Create(SceneDocumentSource::Unsaved("Group interaction.ductscene"), world,
                              serializer, editContext_.commandStack, std::nullopt, 1, false);
    ASSERT_TRUE(document.IsOk());
    sceneEdit_.SetActiveDocument(document.Unwrap().get());
    const auto a = world.CreateEntity().Unwrap();
    ASSERT_TRUE(world.SetName(a, "West Sconce").IsOk());
    const auto aId = *world.GetSceneId(a);
    ASSERT_TRUE(sceneEdit_.RequestSelection({.targets = {aId}}).IsOk());
    constexpr HierarchyCapabilities capabilities{
        .layers = true, .selectionSets = true, .visibility = true, .locking = true};
    HierarchyUiState state;
    const auto project = [&] {
        const auto selected = sceneEdit_.SelectedSceneIds();
        return HierarchyProjection::Project(
            {.sceneWorld = &world,
             .frame = MakeFrame(selected, sceneEdit_.PrimarySceneEntity()),
             .uiState = &state,
             .capabilities = capabilities,
             .hidden = &sceneEdit_.HiddenSceneIds(),
             .locked = &sceneEdit_.LockedSceneIds()});
    };
    const auto apply = [&](hierarchy::Intent intent) {
        auto model = project();
        ASSERT_TRUE(model.IsOk()) << model.GetError().Message();
        const auto next = DispatchHierarchyIntents(state, model.Unwrap(), std::span{&intent, 1},
                                                   sceneEdit_, world, capabilities);
        ASSERT_TRUE(next.IsOk()) << next.GetError().Message();
    };
    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::SelectTabIntent{hierarchy::Tab::Layers}));
    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::NewGroupIntent{}));
    ASSERT_EQ(world.GetLayers().size(), 2U);
    const auto layer = world.GetLayers()[1].id;
    ASSERT_TRUE(state.nameEdit);
    EXPECT_EQ(state.nameEdit->draft, "New Layer");
    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::SetRenameDraftIntent{"Lighting"}));
    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::CommitRenameIntent{}));
    const auto key = [&](std::string_view name) {
        auto model = project();
        return model.IsOk() ? FindHierarchyKey(model.Unwrap().Model(), name) : UiKey{};
    };
    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::FocusRowIntent{key("Lighting")}));
    ASSERT_NO_FATAL_FAILURE(
        apply(hierarchy::GroupActionIntent{key("Lighting"), hierarchy::GroupAction::AddSelected}));
    EXPECT_EQ(world.GetEntityLayer(aId), layer);
    auto assigned = project();
    ASSERT_TRUE(assigned.IsOk());
    const auto& rows = assigned.Unwrap().Model().rows;
    ASSERT_EQ(rows.size(), 3U);
    EXPECT_FALSE(rows[1].group->canAdd);
    EXPECT_TRUE(rows[1].group->canRemove);
    EXPECT_EQ(assigned.Unwrap().Model().selection.name, "West Sconce");
    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::SetLayerColorIntent{key("Lighting"), 3}));
    EXPECT_EQ(world.FindLayer(layer)->colorSrgb, scene::kDefaultLayerPaletteSrgb[3]);
    ASSERT_NO_FATAL_FAILURE(
        apply(hierarchy::SetRowExpandedIntent{.key = key("Lighting"), .expanded = false}));
    EXPECT_EQ(sceneEdit_.PrimarySceneEntity(), aId);

    ASSERT_TRUE(sceneEdit_.SetLayerFlags(layer, false, true).IsOk());
    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::SelectTabIntent{hierarchy::Tab::Scene}));
    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::PulseLockSourceIntent{key("West Sconce")}));
    const auto lock = sceneEdit_.TakeLockPulse();
    ASSERT_EQ(lock, SceneLockSource{layer});
    LocateHierarchyLock(state, world, *lock);
    EXPECT_EQ(state.activeTab, hierarchy::Tab::Layers);
    EXPECT_FLOAT_EQ(state.pulseSeconds, 0.5F);
    const auto pulsing = project();
    ASSERT_TRUE(pulsing.IsOk());
    EXPECT_FLOAT_EQ(pulsing.Unwrap().Model().rows[1].lockPulseAlpha, 1.0F);

    ASSERT_NO_FATAL_FAILURE(
        apply(hierarchy::GroupActionIntent{key("West Sconce"), hierarchy::GroupAction::Delete}));
    EXPECT_EQ(world.GetEntityLayer(aId), scene::kDefaultSceneLayerId);
    EXPECT_TRUE(world.FindBySceneId(aId));
    EXPECT_EQ(sceneEdit_.PrimarySceneEntity(), aId);

    editor_framework::Services services;
    ASSERT_TRUE(router_.ExecuteByName("duct.command.hierarchy.new_set", services).IsOk());
    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::SelectTabIntent{hierarchy::Tab::Sets}));
    ASSERT_EQ(world.GetSelectionSets().size(), 1U);
    const auto set = world.GetSelectionSets()[0].id;
    EXPECT_EQ(world.FindSelectionSet(set)->members, (std::vector{aId}));
    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::GroupActionIntent{
        key("Selection Set"), hierarchy::GroupAction::RemoveSelected}));
    EXPECT_TRUE(world.FindSelectionSet(set)->members.empty());
    ASSERT_NO_FATAL_FAILURE(apply(
        hierarchy::GroupActionIntent{key("Selection Set"), hierarchy::GroupAction::AddSelected}));
    ASSERT_NO_FATAL_FAILURE(
        apply(hierarchy::GroupActionIntent{key("West Sconce"), hierarchy::GroupAction::Delete}));
    EXPECT_TRUE(world.FindSelectionSet(set)->members.empty());
    EXPECT_TRUE(world.FindBySceneId(aId));
    ASSERT_TRUE(editContext_.commandStack.Undo(document.Unwrap()->CommandContext()).IsOk());
    EXPECT_EQ(world.FindSelectionSet(set)->members, (std::vector{aId}));

    const auto otherSet = world.CreateSelectionSet("Other", {}).Unwrap();
    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::ReorderGroupIntent{key("Selection Set"), 1}));
    ASSERT_EQ(world.GetSelectionSets()[0].id, otherSet);
    EXPECT_EQ(world.FindSelectionSet(set)->members, (std::vector{aId}));
    ASSERT_TRUE(editContext_.commandStack.Undo(document.Unwrap()->CommandContext()).IsOk());
    EXPECT_EQ(world.GetSelectionSets()[0].id, set);

    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::SelectTabIntent{hierarchy::Tab::Layers}));
    const auto background = world.CreateLayer("Background", {0, 0, 0}).Unwrap();
    ASSERT_NO_FATAL_FAILURE(apply(hierarchy::ReorderGroupIntent{key("Lighting"), 2}));
    ASSERT_EQ(world.GetLayers()[1].id, background);
    ASSERT_EQ(world.GetLayers()[2].id, layer);
    ASSERT_TRUE(editContext_.commandStack.Undo(document.Unwrap()->CommandContext()).IsOk());
    EXPECT_EQ(world.GetLayers()[1].id, layer);
}

TEST_F(EditorScenePanelIntegration, SelectionSetCommandsOnlyRecordChangedMembers) {
    ecs::World storage;
    scene::World world(storage);
    editContext_.sceneWorld = &world;
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    auto document =
        SceneDocument::Create(SceneDocumentSource::Unsaved("Membership.ductscene"), world,
                              serializer, editContext_.commandStack, std::nullopt, 1, false);
    ASSERT_TRUE(document.IsOk());
    sceneEdit_.SetActiveDocument(document.Unwrap().get());
    const auto create = [&] { return world.GetSceneId(world.CreateEntity().Unwrap()).value(); };
    const auto a = create();
    const auto b = create();
    const auto c = create();
    const auto d = create();
    const auto absent = core::GenerateSceneEntityIdV4();
    const auto set = world.CreateSelectionSet("Set", std::array{a, b}).Unwrap();
    const auto members = [&] { return world.FindSelectionSet(set)->members; };
    const auto depth = [&] { return editContext_.commandStack.GetUndoCursor(); };

    ASSERT_TRUE(sceneEdit_.AddSelectionSetMembers(set, std::array{c, a, absent, c, d}).IsOk());
    EXPECT_EQ(members(), (std::vector{a, b, c, d}));
    EXPECT_EQ(depth(), 1U);
    ASSERT_TRUE(sceneEdit_.AddSelectionSetMembers(set, std::array{c, absent, a, c}).IsOk());
    EXPECT_EQ(depth(), 1U);

    ASSERT_TRUE(sceneEdit_.RemoveSelectionSetMembers(set, std::array{b, absent, d, b}).IsOk());
    EXPECT_EQ(members(), (std::vector{a, c}));
    EXPECT_EQ(depth(), 2U);
    ASSERT_TRUE(sceneEdit_.RemoveSelectionSetMembers(set, std::array{b, absent, d, d}).IsOk());
    EXPECT_EQ(depth(), 2U);

    ASSERT_TRUE(editContext_.commandStack.Undo(document.Unwrap()->CommandContext()).IsOk());
    EXPECT_EQ(members(), (std::vector{a, b, c, d}));
    ASSERT_TRUE(editContext_.commandStack.Undo(document.Unwrap()->CommandContext()).IsOk());
    EXPECT_EQ(members(), (std::vector{a, b}));
    EXPECT_EQ(depth(), 0U);
}

TEST_F(EditorScenePanelIntegration, LayerFlagsAreIndependentAndProtectAuthoredSceneEdits) {
    ecs::World world;
    scene::World sceneWorld(world);
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    const auto destination = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(parent, "Rig").IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
    const auto parentId = *sceneWorld.GetSceneId(parent);
    const auto childId = *sceneWorld.GetSceneId(child);
    const auto destinationId = *sceneWorld.GetSceneId(destination);
    const std::array selected{parentId};

    auto reflection = editor_framework::ReflectionContext::Create();
    ASSERT_TRUE(reflection.IsOk());
    scene::Serializer serializer(reflection.Unwrap().Types());
    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    SceneInteractionSession interaction;
    SelectionController selection;
    SceneEditCoordinator edit(editContext, interaction, selection);
    auto document =
        SceneDocument::Create(SceneDocumentSource::Unsaved("Groups.ductscene"), sceneWorld,
                              serializer, editContext.commandStack, std::nullopt, 1, false);
    ASSERT_TRUE(document.IsOk());
    edit.SetActiveDocument(document.Unwrap().get());
    ASSERT_TRUE(edit.RequestSelection({.targets = {parentId}}).IsOk());

    const auto created = edit.CreateLayer("Lights", {1, 2, 3});
    ASSERT_TRUE(created.IsOk());
    const auto layer = created.Unwrap();
    ASSERT_TRUE(edit.AssignEntitiesLayer(selected, layer).IsOk());

    const auto frame = MakeFrame(selected, parentId);
    InspectorUiState inspectorState;
    auto editable = InspectorProjection::Project({.sceneWorld = &sceneWorld,
                                                  .reflection = &reflection.Unwrap(),
                                                  .frame = frame,
                                                  .uiState = &inspectorState});
    ASSERT_TRUE(editable.IsOk());
    const auto* row = FindInspectorRow(editable.Unwrap().Model(), "Position");
    ASSERT_NE(row, nullptr);
    const auto position = std::get<inspector::Float3RowModel>(*row).key;

    ASSERT_TRUE(edit.ObserveGizmo({.entityId = parentId,
                                   .candidate = {.position = {3.0F, 2.0F, 1.0F}},
                                   .available = true,
                                   .usingGizmo = true,
                                   .changed = true,
                                   .started = true})
                    .IsOk());
    ASSERT_TRUE(interaction.IsActive());
    ASSERT_TRUE(edit.SetLayerFlags(layer, true, true).IsOk());
    EXPECT_FALSE(interaction.IsActive());
    EXPECT_EQ(world.GetComponent<scene::Transform>(parent).Unwrap().get().position, math::float3{});
    EXPECT_TRUE(edit.HiddenSceneIds().empty());
    EXPECT_TRUE(edit.LockedSceneIds().empty());
    EXPECT_TRUE(edit.EffectiveHiddenSceneIds().contains(parentId));
    EXPECT_FALSE(edit.EffectiveHiddenSceneIds().contains(childId));
    EXPECT_TRUE(edit.EffectiveLockedSceneIds().contains(parentId));
    EXPECT_FALSE(edit.EffectiveLockedSceneIds().contains(childId));
    EXPECT_EQ(edit.FindLockSource(parentId), SceneLockSource{layer});
    EXPECT_EQ(edit.FindLockSource(childId), std::nullopt);

    ASSERT_TRUE(edit.SetEntityLocked(parentId, true).IsOk());
    EXPECT_EQ(edit.FindLockSource(parentId), SceneLockSource{parentId});
    EXPECT_EQ(edit.FindLockSource(childId), SceneLockSource{parentId});
    ASSERT_TRUE(edit.SetEntityLocked(parentId, false).IsOk());

    HierarchyUiState treeState;
    auto tree = HierarchyProjection::Project({.sceneWorld = &sceneWorld,
                                              .frame = frame,
                                              .uiState = &treeState,
                                              .hidden = &edit.HiddenSceneIds(),
                                              .locked = &edit.LockedSceneIds()});
    ASSERT_TRUE(tree.IsOk());
    const auto rows = tree.Unwrap().Model().rows;
    ASSERT_EQ(rows.size(), 4U);
    EXPECT_TRUE(rows[1].locked);
    EXPECT_FALSE(rows[1].visible);
    EXPECT_FALSE(rows[2].locked);
    EXPECT_TRUE(rows[2].visible);

    auto inspector = InspectorProjection::Project({.sceneWorld = &sceneWorld,
                                                   .reflection = &reflection.Unwrap(),
                                                   .frame = frame,
                                                   .uiState = &inspectorState,
                                                   .readOnly = true,
                                                   .lockSource = edit.FindLockSource(parentId)});
    ASSERT_TRUE(inspector.IsOk());
    EXPECT_EQ(inspector.Unwrap().Model().identity.status, "Layer: Lights");
    EXPECT_TRUE(inspector.Unwrap().Model().identity.locked);
    const auto* lockedRow = FindInspectorRow(inspector.Unwrap().Model(), "Position");
    ASSERT_NE(lockedRow, nullptr);
    EXPECT_EQ(std::get<inspector::Float3RowModel>(*lockedRow).access,
              inspector::PropertyAccess::ReadOnly);
    const std::array beginEdit{inspector::Intent{inspector::EditPropertyIntent{
        .key = position, .phase = inspector::PropertyEditPhase::Begin}}};
    ASSERT_TRUE(edit.DispatchInspector(
                        beginEdit,
                        {.paneDrawn = true, .observedKey = position, .pointerInsideControl = true},
                        editable.Unwrap(), reflection.Unwrap())
                    .IsOk());
    EXPECT_FALSE(interaction.IsActive());
    EXPECT_EQ(edit.TakeLockPulse(), SceneLockSource{layer});
    EXPECT_FALSE(edit.CanTransformSelection());
    ASSERT_TRUE(
        edit.ObserveGizmo(
                {.entityId = parentId, .available = true, .usingGizmo = true, .started = true})
            .IsOk());
    EXPECT_FALSE(interaction.IsActive());
    EXPECT_EQ(edit.TakeLockPulse(), SceneLockSource{layer});
    ASSERT_TRUE(edit.RenameEntity(parentId, "Blocked").IsOk());
    EXPECT_EQ(edit.TakeLockPulse(), SceneLockSource{layer});
    EXPECT_EQ(sceneWorld.GetName(parent), "Rig");
    ASSERT_TRUE(edit.MoveHierarchyEntities(selected, destinationId, 0).IsOk());
    EXPECT_EQ(edit.TakeLockPulse(), SceneLockSource{layer});
    EXPECT_FALSE(sceneWorld.GetParent(parent));
    const std::array movable{destinationId};
    ASSERT_TRUE(edit.MoveHierarchyEntities(movable, parentId, 0).IsOk());
    EXPECT_EQ(edit.TakeLockPulse(), SceneLockSource{layer});
    EXPECT_FALSE(sceneWorld.GetParent(destination));
    ASSERT_TRUE(edit.DeleteSelected().IsOk());
    EXPECT_EQ(edit.TakeLockPulse(), SceneLockSource{layer});
    ASSERT_TRUE(edit.Cut().IsOk());
    EXPECT_EQ(edit.TakeLockPulse(), SceneLockSource{layer});
    EXPECT_TRUE(sceneWorld.FindBySceneId(parentId));

    ASSERT_TRUE(edit.UnlockAllLayers().IsOk());
    EXPECT_TRUE(sceneWorld.FindLayer(layer)->hidden);
    EXPECT_FALSE(edit.FindLockSource(parentId));
    ASSERT_TRUE(edit.UnhideAllLayers().IsOk());
    EXPECT_TRUE(edit.EffectiveHiddenSceneIds().empty());
    ASSERT_TRUE(editContext.commandStack.Undo(document.Unwrap()->CommandContext()).IsOk());
    EXPECT_TRUE(sceneWorld.FindLayer(layer)->hidden);
    ASSERT_TRUE(editContext.commandStack.Undo(document.Unwrap()->CommandContext()).IsOk());
    EXPECT_EQ(edit.FindLockSource(parentId), SceneLockSource{layer});
}

TEST_F(EditorScenePanelIntegration, InspectorProjectsTypedReflectionAndCommitsOrCancelsEdits) {
    ecs::World world;
    scene::World sceneWorld(world);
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
    EXPECT_TRUE(std::holds_alternative<inspector::Float3RowModel>(
        *FindInspectorRow(projection.Model(), "Position")));
    EXPECT_TRUE(std::holds_alternative<inspector::BoolRowModel>(
        *FindInspectorRow(projection.Model(), "Active")));
    EXPECT_TRUE(std::holds_alternative<inspector::IntegerRowModel>(
        *FindInspectorRow(projection.Model(), "Priority")));
    EXPECT_TRUE(std::holds_alternative<inspector::FloatRowModel>(
        *FindInspectorRow(projection.Model(), "Fov Y")));
    EXPECT_TRUE(std::holds_alternative<inspector::EnumRowModel>(
        *FindInspectorRow(projection.Model(), "Projection")));

    const auto& positionRow =
        std::get<inspector::Float3RowModel>(*FindInspectorRow(projection.Model(), "Position"));
    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    SceneInteractionSession interaction;
    SelectionController selection;
    SceneEditCoordinator coordinator{editContext, interaction, selection};
    scene::Serializer serializer(reflection.Unwrap().Types());
    auto document = editor::SceneDocument::Create(
        editor::SceneDocumentSource::Unsaved("Inspector.ductscene"), sceneWorld, serializer,
        editContext.commandStack, std::nullopt, 1, false);
    ASSERT_TRUE(document.IsOk()) << document.GetError().Message();
    auto ownedDocument = std::move(document).Unwrap();
    coordinator.SetActiveDocument(ownedDocument.get());
    const inspector::OwnerObservation owner{
        .paneDrawn = true, .observedKey = positionRow.key, .pointerInsideControl = true};
    const std::array<inspector::Intent, 3> commitEdit{
        inspector::EditPropertyIntent{.key = positionRow.key,
                                      .phase = inspector::PropertyEditPhase::Begin},
        inspector::EditPropertyIntent{.key = positionRow.key,
                                      .phase = inspector::PropertyEditPhase::Update,
                                      .value = math::float3{4.0F, 5.0F, 6.0F}},
        inspector::EditPropertyIntent{.key = positionRow.key,
                                      .phase = inspector::PropertyEditPhase::Commit},
    };
    ASSERT_TRUE(
        coordinator.DispatchInspector(commitEdit, owner, projection, reflection.Unwrap()).IsOk());
    EXPECT_FALSE(editContext.commandStack.IsMergeGestureActive());
    EXPECT_EQ(world.GetComponent<scene::Transform>(entity.Unwrap()).Unwrap().get().position,
              (math::float3{4.0F, 5.0F, 6.0F}));
    ASSERT_TRUE(editContext.commandStack.Undo(ownedDocument->CommandContext()).IsOk());
    EXPECT_EQ(world.GetComponent<scene::Transform>(entity.Unwrap()).Unwrap().get().position,
              math::float3{});

    const std::array<inspector::Intent, 2> beginAndUpdate{
        inspector::EditPropertyIntent{.key = positionRow.key,
                                      .phase = inspector::PropertyEditPhase::Begin},
        inspector::EditPropertyIntent{.key = positionRow.key,
                                      .phase = inspector::PropertyEditPhase::Update,
                                      .value = math::float3{9.0F, 8.0F, 7.0F}},
    };
    ASSERT_TRUE(
        coordinator.DispatchInspector(beginAndUpdate, owner, projection, reflection.Unwrap())
            .IsOk());
    const std::array<inspector::Intent, 1> cancelEdit{inspector::EditPropertyIntent{
        .key = positionRow.key, .phase = inspector::PropertyEditPhase::Cancel}};
    ASSERT_TRUE(
        coordinator.DispatchInspector(cancelEdit, owner, projection, reflection.Unwrap()).IsOk());
    EXPECT_FALSE(editContext.commandStack.IsMergeGestureActive());
    EXPECT_EQ(world.GetComponent<scene::Transform>(entity.Unwrap()).Unwrap().get().position,
              math::float3{});

    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto parentId = *sceneWorld.GetSceneId(parent);
    ASSERT_TRUE(sceneWorld.SetName(parent, "Architecture").IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(entity.Unwrap(), parent).IsOk());
    ASSERT_TRUE(coordinator.RequestSelection({.targets = {id}}).IsOk());
    ASSERT_TRUE(coordinator.SetEntityLocked(parentId, true).IsOk());
    EXPECT_FALSE(coordinator.CanTransformSelection());

    auto locked = InspectorProjection::Project({.sceneWorld = &sceneWorld,
                                                .reflection = &reflection.Unwrap(),
                                                .frame = MakeFrame(selected, id),
                                                .uiState = &state,
                                                .readOnly = true,
                                                .lockSource = coordinator.FindLockSource(id)});
    ASSERT_TRUE(locked.IsOk());
    EXPECT_TRUE(locked.Unwrap().Model().identity.locked);
    EXPECT_EQ(locked.Unwrap().Model().identity.status, "Architecture");
    ASSERT_NE(FindInspectorRow(locked.Unwrap().Model(), "Position"), nullptr);
    EXPECT_EQ(
        std::get<inspector::Float3RowModel>(*FindInspectorRow(locked.Unwrap().Model(), "Position"))
            .access,
        inspector::PropertyAccess::ReadOnly);

    ASSERT_TRUE(
        coordinator.DispatchInspector(commitEdit, owner, projection, reflection.Unwrap()).IsOk());
    ASSERT_TRUE(coordinator
                    .ObserveGizmo({.entityId = id,
                                   .candidate = {.position = {3.0F, 2.0F, 1.0F}},
                                   .available = true,
                                   .usingGizmo = true,
                                   .changed = true,
                                   .started = true},
                                  {.imageFocused = true})
                    .IsOk());
    EXPECT_FALSE(interaction.IsActive());
    EXPECT_EQ(world.GetComponent<scene::Transform>(entity.Unwrap()).Unwrap().get().position,
              math::float3{});
    ASSERT_TRUE(coordinator.RenameEntity(id, "Blocked").IsOk());
    EXPECT_EQ(sceneWorld.GetName(entity.Unwrap()), "Camera Rig");
    ASSERT_TRUE(coordinator.MoveHierarchyEntities(selected, std::nullopt, 1).IsOk());
    EXPECT_EQ(sceneWorld.GetParent(entity.Unwrap()), parent);

    ASSERT_TRUE(coordinator.SetEntityLocked(parentId, false).IsOk());
    ASSERT_TRUE(coordinator.SetEntityLocked(id, true).IsOk());
    ASSERT_TRUE(coordinator.RequestSelection({.targets = {parentId}}).IsOk());
    EXPECT_TRUE(coordinator.CanTransformSelection());
    ASSERT_TRUE(coordinator.RenameEntity(parentId, "Arcade").IsOk());
    EXPECT_EQ(sceneWorld.GetName(parent), "Arcade");
}

TEST_F(EditorScenePanelIntegration, InspectorMarksUnknownComponentsInIdentityStatus) {
    ecs::World world;
    scene::World sceneWorld(world);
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

    auto storeResult = world.GetSingleton<scene::UnknownComponentStore>();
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
    scene::Serializer serializer(reflection.Unwrap().Types());

    ecs::World world;
    scene::World sceneWorld(world);
    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    ASSERT_TRUE(world.AddComponent<scene::MeshRenderer>(entity.Unwrap()).IsOk());
    const core::SceneEntityId id = *sceneWorld.GetSceneId(entity.Unwrap());

    auto saved = serializer.Save(sceneWorld);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();

    ecs::World loadedWorld;
    scene::World loadedScene(loadedWorld);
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

TEST_F(EditorScenePanelIntegration, ToolboxProjectsUnavailableToolsAsDisabled) {
    SceneControlsUiState uiState;
    auto projected = ProjectSceneControls(MakeFrame({}, std::nullopt, "select"), {}, uiState,
                                          sceneEdit_.ToolSettings(), commands_, bindings_, {});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const auto& projection = projected.Unwrap();
    EXPECT_EQ(projection.toolbox.selectedTool, SceneTool::Select);
    EXPECT_TRUE(projection.toolbox.toolEnabled[SceneToolIndex(SceneTool::Select)]);
    EXPECT_TRUE(projection.toolbox.toolEnabled[SceneToolIndex(SceneTool::Move)]);
    EXPECT_TRUE(projection.toolbox.toolEnabled[SceneToolIndex(SceneTool::Rotate)]);
    EXPECT_TRUE(projection.toolbox.toolEnabled[SceneToolIndex(SceneTool::Scale)]);
    EXPECT_TRUE(projection.toolbox.toolEnabled[SceneToolIndex(SceneTool::Create)]);
    EXPECT_FALSE(projection.toolbox.toolEnabled[SceneToolIndex(SceneTool::Transform)]);
    EXPECT_FALSE(projection.toolbox.toolEnabled[SceneToolIndex(SceneTool::Pivot)]);
    EXPECT_FALSE(projection.toolbox.contextDeckControlsEnabled);
}

TEST_F(EditorScenePanelIntegration, RejectedToolSelectionBatchKeepsTheActiveTool) {
    SceneControlsUiState state;
    const std::array<ToolboxIntent, 2> rejectedBatch{
        SelectToolboxToolIntent{.tool = SceneTool::Move},
        SelectToolboxToolIntent{.tool = SceneTool::Transform},
    };
    EXPECT_TRUE(DispatchToolboxIntents(state, rejectedBatch, sceneEdit_, std::nullopt).IsErr());
    EXPECT_EQ(tools_.ActiveToolName(), "select");
}

struct ToolSelectionCase {
    SceneTool tool;
    std::string_view activeName;
};

class AvailableToolSelection : public EditorScenePanelIntegration,
                               public ::testing::WithParamInterface<ToolSelectionCase> {};

TEST_P(AvailableToolSelection, SelectionActivatesTheRequestedTool) {
    SceneControlsUiState state;
    const std::array<ToolboxIntent, 1> intent{SelectToolboxToolIntent{.tool = GetParam().tool}};
    ASSERT_TRUE(DispatchToolboxIntents(state, intent, sceneEdit_, std::nullopt).IsOk());
    EXPECT_EQ(tools_.ActiveToolName(), GetParam().activeName);
}

INSTANTIATE_TEST_SUITE_P(Toolbox, AvailableToolSelection,
                         ::testing::Values(ToolSelectionCase{SceneTool::Move, "translate"},
                                           ToolSelectionCase{SceneTool::Create, "create"}));

TEST_F(EditorScenePanelIntegration, CreateDeckProjectsAvailableGeometryTypes) {
    SceneControlsUiState state;
    auto createProjected =
        ProjectSceneControls(MakeFrame({}, std::nullopt, "create"), {}, state,
                             sceneEdit_.ToolSettings(), commands_, bindings_, {});
    ASSERT_TRUE(createProjected.IsOk()) << createProjected.GetError().Message();
    EXPECT_EQ(createProjected.Unwrap().toolbox.selectedTool, SceneTool::Create);
    EXPECT_TRUE(createProjected.Unwrap().toolbox.contextDeckControlsEnabled);
    EXPECT_FALSE(createProjected.Unwrap().toolbox.contextDeckOpen);
    const auto* createDeck = std::get_if<SceneCreateDeckModel>(
        &createProjected.Unwrap().toolbox.contextDecks[SceneToolIndex(SceneTool::Create)].content);
    ASSERT_NE(createDeck, nullptr);
    EXPECT_EQ(createDeck->type, 0U);
    EXPECT_TRUE(SurfaceIsReady(createDeck->capabilities.types[0]));
    EXPECT_FALSE(SurfaceIsReady(createDeck->capabilities.types[1]));
}

TEST_F(EditorScenePanelIntegration, SelectingBoxTypeKeepsCreateToolActive) {
    ASSERT_TRUE(tools_.Activate("create").IsOk());
    SceneControlsUiState state;
    const std::array<ToolboxIntent, 1> boxType{
        SceneContextDeckIntent{SelectSceneCreateTypeIntent{0}}};
    EXPECT_TRUE(DispatchToolboxIntents(state, boxType, sceneEdit_, std::nullopt).IsOk());
    EXPECT_EQ(tools_.ActiveToolName(), "create");
}

TEST_F(EditorScenePanelIntegration, ResetDeckProjectsAvailabilityAndDispatchesUndoableEdit) {
    ecs::World ecs;
    scene::World world{ecs};
    editContext_.sceneWorld = &world;
    const auto entity = world.CreateEntity().Unwrap();
    ASSERT_TRUE(world.SetTransform(entity, {.position = {4, 5, 6}}).IsOk());
    auto reflection = editor_framework::ReflectionContext::Create().Unwrap();
    scene::Serializer serializer(reflection.Types());
    auto document =
        SceneDocument::Create(SceneDocumentSource::Unsaved("Reset.ductscene"), world, serializer,
                              editContext_.commandStack, std::nullopt, 1, false)
            .Unwrap();
    sceneEdit_.SetActiveDocument(document.get());
    const auto id = *world.GetSceneId(entity);
    ASSERT_TRUE(sceneEdit_.RequestSelection({.targets = {id}}).IsOk());
    const std::array selected{id};
    auto projection = ProjectSceneControls(MakeFrame(selected, id, "translate"), {}, {},
                                           sceneEdit_.ToolSettings(), commands_, bindings_, {});
    ASSERT_TRUE(projection.IsOk());
    const auto& moveDeck =
        projection.Unwrap().toolbox.contextDecks[SceneToolIndex(SceneTool::Move)];
    EXPECT_TRUE(std::get<SceneTransformDeckModel>(moveDeck.content).resetEnabled);
    SceneControlsUiState state;
    const std::array<ToolboxIntent, 1> reset{SceneContextDeckIntent{ExecuteSceneResetIntent{0}}};
    ASSERT_TRUE(DispatchToolboxIntents(state, reset, sceneEdit_, SceneTool::Move).IsOk());
    EXPECT_EQ(ecs.TryGetComponent<scene::Transform>(entity)->position, math::float3{});
    ASSERT_TRUE(editContext_.commandStack.Undo(document->CommandContext()).IsOk());
    EXPECT_EQ(ecs.TryGetComponent<scene::Transform>(entity)->position, (math::float3{4, 5, 6}));
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
    sceneEdit_.SetActiveDocument(nullptr);
    editContext_.sceneWorld = nullptr;
}

struct RejectedDeckCase {
    ToolboxIntent intent;
    std::optional<SceneTool> deckTool;
    ErrorCode error;
};

class RejectedToolboxDeckIntent : public EditorScenePanelIntegration,
                                  public ::testing::WithParamInterface<RejectedDeckCase> {};

TEST_P(RejectedToolboxDeckIntent, UnsupportedIntentKeepsTheActiveTool) {
    ASSERT_TRUE(tools_.Activate("create").IsOk());
    SceneControlsUiState state;
    const auto& test = GetParam();
    auto result =
        DispatchToolboxIntents(state, std::span{&test.intent, 1}, sceneEdit_, test.deckTool);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), test.error);
    EXPECT_EQ(tools_.ActiveToolName(), "create");
}

INSTANTIATE_TEST_SUITE_P(
    Toolbox, RejectedToolboxDeckIntent,
    ::testing::Values(RejectedDeckCase{SceneContextDeckIntent{SelectSceneCreateTypeIntent{2}},
                                       std::nullopt, ErrorCode::InvalidData},
                      RejectedDeckCase{SceneContextDeckIntent{CollapseSceneContextDeckIntent{}},
                                       SceneTool::Create, ErrorCode::InvalidState},
                      RejectedDeckCase{SetToolboxContextDeckOpenIntent{true}, std::nullopt,
                                       ErrorCode::InvalidState},
                      RejectedDeckCase{SceneContextDeckIntent{ToggleSceneContextDeckSectionIntent{
                                           SceneContextDeckSection::Help}},
                                       std::nullopt, ErrorCode::InvalidState},
                      RejectedDeckCase{SceneContextDeckIntent{SetSceneContextDeckOptionIntent{
                                           SceneContextDeckOption::GridSnap, true}},
                                       SceneTool::Create, ErrorCode::InvalidData}));

TEST_F(EditorScenePanelIntegration, ContextDeckSectionTogglePersistsAcrossProjection) {
    SceneControlsUiState state;
    const std::array<ToolboxIntent, 1> toggleHelp{
        SceneContextDeckIntent{ToggleSceneContextDeckSectionIntent{SceneContextDeckSection::Help}}};
    ASSERT_TRUE(DispatchToolboxIntents(state, toggleHelp, sceneEdit_, SceneTool::Create).IsOk());
    EXPECT_FALSE(state.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);

    auto reprojected = ProjectSceneControls(MakeFrame({}, std::nullopt, "create"), {}, state,
                                            sceneEdit_.ToolSettings(), commands_, bindings_, {});
    ASSERT_TRUE(reprojected.IsOk()) << reprojected.GetError().Message();
    EXPECT_FALSE(
        reprojected.Unwrap().toolbox.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);

    ASSERT_TRUE(DispatchToolboxIntents(state, toggleHelp, sceneEdit_, SceneTool::Create).IsOk());
    EXPECT_TRUE(state.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);
}

TEST_F(EditorScenePanelIntegration, ContextDeckScrollPersistsAcrossProjection) {
    SceneControlsUiState state;
    const std::array<ToolboxIntent, 1> scroll{
        SceneContextDeckIntent{SetSceneContextDeckScrollIntent{18.0F}}};
    ASSERT_TRUE(DispatchToolboxIntents(state, scroll, sceneEdit_, SceneTool::Create).IsOk());
    EXPECT_FLOAT_EQ(state.contextDecks[kCreateDeckIndex].scrollOffset, 18.0F);

    auto reprojected = ProjectSceneControls(MakeFrame({}, std::nullopt, "create"), {}, state,
                                            sceneEdit_.ToolSettings(), commands_, bindings_, {});
    ASSERT_TRUE(reprojected.IsOk()) << reprojected.GetError().Message();
    EXPECT_FLOAT_EQ(reprojected.Unwrap().toolbox.contextDecks[kCreateDeckIndex].scrollOffset,
                    18.0F);
}

TEST_F(EditorScenePanelIntegration, ContextDeckViewStateIsIsolatedPerTool) {
    SceneControlsUiState state;
    const std::array<ToolboxIntent, 1> toggleHelp{
        SceneContextDeckIntent{ToggleSceneContextDeckSectionIntent{SceneContextDeckSection::Help}}};
    ASSERT_TRUE(DispatchToolboxIntents(state, toggleHelp, sceneEdit_, SceneTool::Create).IsOk());
    EXPECT_FALSE(state.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);
    EXPECT_TRUE(state.contextDecks[kSelectDeckIndex].sections[kHelpSectionIndex]);

    const std::array<ToolboxIntent, 1> scroll{
        SceneContextDeckIntent{SetSceneContextDeckScrollIntent{12.0F}}};
    ASSERT_TRUE(DispatchToolboxIntents(state, scroll, sceneEdit_, SceneTool::Select).IsOk());
    EXPECT_FLOAT_EQ(state.contextDecks[kSelectDeckIndex].scrollOffset, 12.0F);
    EXPECT_FLOAT_EQ(state.contextDecks[kCreateDeckIndex].scrollOffset, 0.0F);
}

TEST_F(EditorScenePanelIntegration, FailedToolboxBatchCommitsNeitherToolNorViewState) {
    ASSERT_TRUE(tools_.Activate("create").IsOk());

    SceneControlsUiState state;
    const std::array<ToolboxIntent, 3> mixedBatch{
        SelectToolboxToolIntent{.tool = SceneTool::Move},
        SceneContextDeckIntent{ToggleSceneContextDeckSectionIntent{SceneContextDeckSection::Help}},
        SceneContextDeckIntent{
            SetSceneContextDeckOptionIntent{SceneContextDeckOption::GridSnap, true}},
    };
    auto failed = DispatchToolboxIntents(state, mixedBatch, sceneEdit_, SceneTool::Create);
    EXPECT_TRUE(failed.IsErr());
    EXPECT_EQ(tools_.ActiveToolName(), "create");
    EXPECT_TRUE(state.contextDecks[kCreateDeckIndex].sections[kHelpSectionIndex]);
    EXPECT_FLOAT_EQ(state.contextDecks[kCreateDeckIndex].scrollOffset, 0.0F);
}

class HierarchySelectionTest : public EditorScenePanelIntegration {
  protected:
    void SetUp() override {
        EditorScenePanelIntegration::SetUp();
        editContext_.sceneWorld = &sceneWorld_;
        for (auto& entity : entities_) {
            auto created = sceneWorld_.CreateEntity();
            ASSERT_TRUE(created.IsOk());
            entity = created.Unwrap();
        }
        ASSERT_TRUE(sceneWorld_.SetName(entities_[1], "A").IsOk());
        ASSERT_TRUE(sceneWorld_.SetName(entities_[2], "B").IsOk());
        ASSERT_TRUE(sceneWorld_.SetName(entities_[4], "C").IsOk());
        ASSERT_TRUE(sceneWorld_.SetParent(entities_[1], entities_[0]).IsOk());
        ASSERT_TRUE(sceneWorld_.SetParent(entities_[2], entities_[0]).IsOk());
        ASSERT_TRUE(sceneWorld_.SetParent(entities_[3], entities_[2]).IsOk());
        ASSERT_TRUE(sceneWorld_.SetParent(entities_[4], entities_[0]).IsOk());
        state_.collapsedEntities.insert(*sceneWorld_.GetSceneId(entities_[2]));
        auto projected = HierarchyProjection::Project(
            {.sceneWorld = &sceneWorld_, .frame = MakeFrame({}, std::nullopt), .uiState = &state_});
        ASSERT_TRUE(projected.IsOk());
        projection_.emplace(std::move(projected).Unwrap());
        ASSERT_TRUE(
            sceneEdit_.RequestSelection({.targets = {*sceneWorld_.GetSceneId(entities_[1])}})
                .IsOk());
    }
    auto Click(std::string_view label, bool ctrl, bool shift) -> Result<void> {
        const std::array<hierarchy::Intent, 1> intents{hierarchy::SelectRowIntent{
            .key = FindHierarchyKey(projection_->Model(), label), .ctrl = ctrl, .shift = shift}};
        return DispatchHierarchyIntents(state_, *projection_, intents, sceneEdit_, sceneWorld_);
    }
    ecs::World world_;
    scene::World sceneWorld_{world_};
    std::array<ecs::EntityHandle, 5> entities_{};
    HierarchyUiState state_;
    std::optional<HierarchyProjection> projection_;
};

class HierarchyShiftSelectionTest : public HierarchySelectionTest,
                                    public ::testing::WithParamInterface<bool> {};

TEST_P(HierarchyShiftSelectionTest, ExtendsVisibleRangeWithoutCollapsedChildren) {
    ASSERT_TRUE(Click("C", GetParam(), true).IsOk());
    EXPECT_EQ(editContext_.selection.selected,
              (std::vector<ecs::EntityHandle>{entities_[1], entities_[2], entities_[4]}));
    EXPECT_EQ(editContext_.selection.primary, entities_[4]);
    EXPECT_FALSE(editContext_.selection.Contains(entities_[3]));
}

INSTANTIATE_TEST_SUITE_P(Modifiers, HierarchyShiftSelectionTest, ::testing::Bool());

TEST_F(HierarchySelectionTest, ShiftWithHiddenPrimaryExtendsOnlyClickedRow) {
    ASSERT_TRUE(
        sceneEdit_.RequestSelection({.targets = {*sceneWorld_.GetSceneId(entities_[3])}}).IsOk());
    ASSERT_TRUE(Click("C", false, true).IsOk());
    EXPECT_EQ(editContext_.selection.selected,
              (std::vector<ecs::EntityHandle>{entities_[3], entities_[4]}));
    EXPECT_EQ(editContext_.selection.primary, entities_[4]);
}

TEST_F(HierarchySelectionTest, CtrlClickAddsAndThenRemovesRow) {
    ASSERT_TRUE(Click("B", true, false).IsOk());
    EXPECT_EQ(editContext_.selection.selected,
              (std::vector<ecs::EntityHandle>{entities_[1], entities_[2]}));
    ASSERT_TRUE(Click("B", true, false).IsOk());
    EXPECT_EQ(editContext_.selection.selected, (std::vector<ecs::EntityHandle>{entities_[1]}));
}

class HierarchyRenameTest : public EditorScenePanelIntegration {
  protected:
    void SetUp() override {
        EditorScenePanelIntegration::SetUp();
        editContext_.sceneWorld = &world_;
        reflection_.emplace(editor_framework::ReflectionContext::Create().Unwrap());
        serializer_ = std::make_unique<scene::Serializer>(reflection_->Types());
        document_ =
            SceneDocument::Create(SceneDocumentSource::Unsaved("Rename.ductscene"), world_,
                                  *serializer_, editContext_.commandStack, std::nullopt, 1, false)
                .Unwrap();
        sceneEdit_.SetActiveDocument(document_.get());
        entity_ = world_.CreateEntity().Unwrap();
        ASSERT_TRUE(world_.SetName(entity_, "Original").IsOk());
        id_ = *world_.GetSceneId(entity_);
        ASSERT_TRUE(sceneEdit_.RequestSelection({.targets = {id_}}).IsOk());
    }
    void TearDown() override {
        sceneEdit_.SetActiveDocument(nullptr);
        editContext_.sceneWorld = nullptr;
    }
    auto Dispatch(std::span<const hierarchy::Intent> intents) -> Result<void> {
        const auto selected = sceneEdit_.SelectedSceneIds();
        DUCT_TRY_ASSIGN(
            auto projection,
            HierarchyProjection::Project(
                {.sceneWorld = &world_, .frame = MakeFrame(selected, id_), .uiState = &state_}));
        return DispatchHierarchyIntents(state_, projection, intents, sceneEdit_, world_);
    }
    void BeginEdit() {
        const std::array selected{id_};
        auto projection = HierarchyProjection::Project(
            {.sceneWorld = &world_, .frame = MakeFrame(selected, id_), .uiState = &state_});
        ASSERT_TRUE(projection.IsOk());
        const std::array<hierarchy::Intent, 1> begin{hierarchy::BeginRenameIntent{
            .key = FindHierarchyKey(projection.Unwrap().Model(), "Original")}};
        ASSERT_TRUE(Dispatch(begin).IsOk());
    }
    ecs::World ecs_;
    scene::World world_{ecs_};
    std::optional<editor_framework::ReflectionContext> reflection_;
    std::unique_ptr<scene::Serializer> serializer_;
    std::unique_ptr<SceneDocument> document_;
    ecs::EntityHandle entity_{};
    core::SceneEntityId id_{};
    HierarchyUiState state_;
};

TEST_F(HierarchyRenameTest, BeginExpandsCollapsedAncestorsAndSceneRoot) {
    const auto parent = world_.CreateEntity().Unwrap();
    ASSERT_TRUE(world_.SetName(parent, "Parent").IsOk());
    ASSERT_TRUE(world_.SetParent(entity_, parent).IsOk());
    const auto parentId = *world_.GetSceneId(parent);
    state_.sceneRootExpanded = false;
    state_.collapsedEntities.insert(parentId);
    BeginEdit();
    EXPECT_TRUE(state_.sceneRootExpanded);
    EXPECT_FALSE(state_.collapsedEntities.contains(parentId));
    ASSERT_TRUE(state_.nameEdit);
    EXPECT_EQ(state_.nameEdit->entity, id_);
    EXPECT_TRUE(state_.nameEdit->focusRequested);
}

TEST_F(HierarchyRenameTest, DeletedTargetSilentlyEndsEditing) {
    BeginEdit();
    ASSERT_TRUE(world_.DestroyEntity(entity_).IsOk());
    ASSERT_TRUE(Dispatch({}).IsOk());
    EXPECT_FALSE(state_.nameEdit.has_value());
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST_F(HierarchyRenameTest, DocumentChangeSilentlyEndsEditing) {
    BeginEdit();
    const auto generation = sceneEdit_.DocumentGeneration();
    ASSERT_TRUE(sceneEdit_.NotifyDocumentChanging().IsOk());
    EXPECT_EQ(sceneEdit_.DocumentGeneration(), generation);
    ASSERT_TRUE(Dispatch({}).IsOk());
    ASSERT_TRUE(state_.nameEdit.has_value()) << "Opening a dialog does not replace the document";

    auto replacement =
        SceneDocument::Create(SceneDocumentSource::Unsaved("Replacement.ductscene"), world_,
                              *serializer_, editContext_.commandStack, std::nullopt, 2, false);
    ASSERT_TRUE(replacement.IsOk()) << FormatError(replacement.GetError());
    sceneEdit_.SetActiveDocument(replacement.Unwrap().get());
    document_ = std::move(replacement).Unwrap();
    EXPECT_EQ(sceneEdit_.DocumentGeneration(), generation + 1);
    ASSERT_TRUE(Dispatch({}).IsOk());
    EXPECT_FALSE(state_.nameEdit.has_value());
    EXPECT_EQ(world_.GetName(entity_), "Original");
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST_F(HierarchyRenameTest, FailedCommitReportsErrorAndPreservesDraftWithoutStoppingDispatch) {
    BeginEdit();
    const auto generation = sceneEdit_.DocumentGeneration();
    const editor_framework::CommandMergeKey gesture{.gestureId = 1};
    ASSERT_TRUE(document_->CommandStack().BeginMergeGesture(gesture).IsOk());
    const auto before = log::SnapshotRecentEntries().nextSequence;
    const std::array<hierarchy::Intent, 3> commit{hierarchy::SetRenameDraftIntent{.name = "Lamp"},
                                                  hierarchy::CommitRenameIntent{},
                                                  hierarchy::SetFilterIntent{.filter = "Original"}};
    const auto renamed = Dispatch(commit);
    ASSERT_TRUE(renamed.IsOk());
    EXPECT_EQ(sceneEdit_.DocumentGeneration(), generation);
    const auto messages = log::ReadRecentDelta(before - 1);
    const auto diagnostic = std::ranges::find_if(messages.entries, [](const auto& entry) {
        return entry.entry.category == "HierarchyRename";
    });
    ASSERT_NE(diagnostic, messages.entries.end());
    EXPECT_EQ(diagnostic->entry.level, log::Level::Error);
    EXPECT_NE(diagnostic->entry.message.find("Rename requires an editable scene"),
              std::string::npos);
    ASSERT_TRUE(state_.nameEdit);
    EXPECT_EQ(state_.nameEdit->draft, "Lamp");
    EXPECT_TRUE(state_.nameEdit->focusRequested);
    EXPECT_EQ(world_.GetName(entity_), "Original");
    EXPECT_EQ(state_.filter, "Original");
    ASSERT_TRUE(document_->CommandStack().CommitMergeGesture(gesture).IsOk());
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

} // namespace
} // namespace duct::editor
