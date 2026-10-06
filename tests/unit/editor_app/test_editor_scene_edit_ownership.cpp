#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "tests/shared/editor/scene_document_test_support.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_id.h"
#include "engine/ui/editor_tools/editor_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/select_tool.h"
#include "engine/ui/editor_tools/translate_tool.h"

#include <gtest/gtest.h>

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>

namespace duct::editor {
namespace {

struct OwnershipHarness {
    editor_framework::EditContext editContext{};
    SceneInteractionSession interaction{};
    SelectionController selection{};
    SceneEditCoordinator coordinator{editContext, interaction, selection};
    tests::StubSceneDocument document{};
    ToolManager tools{};

    OwnershipHarness() {
        coordinator.SetToolManager(&tools);
        coordinator.SetActiveDocument(&document);
        EXPECT_TRUE(tools.Register(std::make_unique<SelectTool>()).IsOk());
        EXPECT_TRUE(tools.Register(std::make_unique<TranslateTool>()).IsOk());
        EXPECT_TRUE(tools.Activate("select").IsOk());
    }
};

[[nodiscard]] auto ReadTransform(scene::World& world, ecs::EntityHandle entity)
    -> scene::Transform {
    const auto* transform = world.GetWorld().TryGetComponent<scene::Transform>(entity);
    EXPECT_NE(transform, nullptr);
    return transform != nullptr ? *transform : scene::Transform{};
}

[[nodiscard]] auto MakeGizmoObservation(core::SceneEntityId entityId,
                                        const scene::Transform& source,
                                        const scene::Transform& candidate, bool usingGizmo,
                                        bool changed) -> GizmoObservation {
    GizmoObservation observation;
    observation.entityId = entityId;
    observation.source = source;
    observation.candidate = candidate;
    observation.available = true;
    observation.usingGizmo = usingGizmo;
    observation.changed = changed;
    observation.started = usingGizmo;
    observation.ended = !usingGizmo;
    return observation;
}

TEST(EditorSceneEditOwnership, HierarchySelectionWritesOnlyThroughTheController) {
    ecs::World world;
    scene::World sceneWorld(world);
    auto created = sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entity = created.Unwrap();
    const auto id = *sceneWorld.GetSceneId(entity);

    OwnershipHarness harness;
    harness.editContext.sceneWorld = &sceneWorld;
    harness.coordinator.BeginFrame();
    ASSERT_TRUE(harness.coordinator
                    .RequestSelection(
                        SelectionRequest{.source = SelectionSource::Hierarchy, .targets = {id}})
                    .IsOk());
    ASSERT_TRUE(harness.editContext.selection.primary.has_value());
    EXPECT_EQ(*harness.editContext.selection.primary, entity);
    EXPECT_EQ(harness.coordinator.SelectionGeneration(), 2U);

    ASSERT_TRUE(harness.coordinator
                    .RequestSelection(
                        SelectionRequest{.source = SelectionSource::Hierarchy, .targets = {id}})
                    .IsOk());
    EXPECT_EQ(harness.coordinator.SelectionGeneration(), 2U);

    ASSERT_TRUE(
        harness.coordinator.RequestSelection(SelectionRequest{.source = SelectionSource::Hierarchy})
            .IsOk());
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
    EXPECT_EQ(harness.coordinator.SelectionGeneration(), 3U);
}

TEST(EditorSceneEditOwnership, MissingTargetDoesNotLeaveAPartialSelection) {
    ecs::World world;
    scene::World sceneWorld(world);
    OwnershipHarness harness;
    harness.editContext.sceneWorld = &sceneWorld;
    const auto missing = core::GenerateSceneEntityIdV4();
    const auto result = harness.coordinator.RequestSelection(
        SelectionRequest{.source = SelectionSource::Viewport, .targets = {missing}});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::EntityNotFound);
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
}

TEST(EditorSceneEditOwnership, AbortFrameRestoresGizmoPreview) {
    ecs::World world;
    scene::World sceneWorld(world);
    auto created = sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entity = created.Unwrap();
    const auto id = *sceneWorld.GetSceneId(entity);
    const scene::Transform before = ReadTransform(sceneWorld, entity);
    scene::Transform preview = before;
    preview.position.x = 7.0F;

    OwnershipHarness harness;
    harness.editContext.sceneWorld = &sceneWorld;
    ASSERT_TRUE(harness.coordinator.RequestSelection({.targets = {id}}).IsOk());
    harness.coordinator.BeginFrame();
    ASSERT_TRUE(
        harness.coordinator.ObserveGizmo(MakeGizmoObservation(id, before, preview, true, true))
            .IsOk());
    EXPECT_TRUE(harness.coordinator.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(sceneWorld, entity).position.x, 7.0F);

    ASSERT_TRUE(harness.coordinator.AbortFrame(InteractionCancelReason::FrameAborted).IsOk());
    EXPECT_FALSE(harness.coordinator.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(sceneWorld, entity).position.x, before.position.x);
}

TEST(EditorSceneEditOwnership, CancelErrorStillReleasesGizmoSession) {
    ecs::World world;
    scene::World sceneWorld(world);
    auto created = sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entity = created.Unwrap();
    const auto id = *sceneWorld.GetSceneId(entity);
    const scene::Transform before = ReadTransform(sceneWorld, entity);
    scene::Transform preview = before;
    preview.position.x = 4.0F;

    OwnershipHarness harness;
    harness.editContext.sceneWorld = &sceneWorld;
    ASSERT_TRUE(harness.coordinator.RequestSelection({.targets = {id}}).IsOk());
    ASSERT_TRUE(
        harness.coordinator.ObserveGizmo(MakeGizmoObservation(id, before, preview, true, true))
            .IsOk());
    ASSERT_TRUE(sceneWorld.DestroyEntity(entity).IsOk());

    const auto cancelled = harness.coordinator.CancelActive(InteractionCancelReason::Escape);
    ASSERT_TRUE(cancelled.IsErr());
    EXPECT_FALSE(harness.coordinator.HasActiveInteraction());
}

TEST(EditorSceneEditOwnership, RequestToolCancelsThenActivates) {
    ecs::World world;
    scene::World sceneWorld(world);
    auto created = sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entity = created.Unwrap();
    const auto id = *sceneWorld.GetSceneId(entity);
    const scene::Transform before = ReadTransform(sceneWorld, entity);
    scene::Transform preview = before;
    preview.position.x = 3.0F;

    OwnershipHarness harness;
    harness.editContext.sceneWorld = &sceneWorld;
    ASSERT_TRUE(harness.coordinator.RequestSelection({.targets = {id}}).IsOk());
    ASSERT_TRUE(
        harness.coordinator.ObserveGizmo(MakeGizmoObservation(id, before, preview, true, true))
            .IsOk());
    ASSERT_TRUE(harness.coordinator.RequestTool(ToolId::Move).IsOk());
    EXPECT_FALSE(harness.coordinator.HasActiveInteraction());
    EXPECT_EQ(harness.tools.ActiveToolName(), "translate");
    EXPECT_FLOAT_EQ(ReadTransform(sceneWorld, entity).position.x, before.position.x);
}

TEST(EditorSceneEditOwnership, RequestToolSameToolDoesNotCancelActiveGizmo) {
    OwnershipHarness harness;
    ASSERT_TRUE(harness.coordinator.RequestTool(ToolId::Move).IsOk());

    ecs::World world;
    scene::World sceneWorld(world);
    auto created = sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entity = created.Unwrap();
    const auto id = *sceneWorld.GetSceneId(entity);
    harness.editContext.sceneWorld = &sceneWorld;
    ASSERT_TRUE(harness.coordinator.RequestSelection({.targets = {id}}).IsOk());
    const scene::Transform before = ReadTransform(sceneWorld, entity);
    ASSERT_TRUE(
        harness.coordinator.ObserveGizmo(MakeGizmoObservation(id, before, before, true, false))
            .IsOk());
    ASSERT_TRUE(harness.coordinator.RequestTool(ToolId::Move).IsOk());
    EXPECT_TRUE(harness.coordinator.HasActiveInteraction());
    EXPECT_EQ(harness.tools.ActiveToolName(), "translate");
}

TEST(EditorSceneEditOwnership, DocumentLifecycleClearBumpsSelectionGeneration) {
    OwnershipHarness harness;
    const auto generation = harness.coordinator.SelectionGeneration();
    ASSERT_TRUE(
        harness.coordinator
            .RequestSelection(SelectionRequest{.source = SelectionSource::DocumentLifecycle})
            .IsOk());
    EXPECT_FALSE(harness.editContext.selection.HasSelection());
    EXPECT_EQ(harness.coordinator.SelectionGeneration(), generation + 1U);
}

class SelectionControllerTest : public ::testing::Test {
  protected:
    void SetUp() override {
        harness_.editContext.sceneWorld = &sceneWorld_;
        for (auto& entity : entities_) {
            auto created = sceneWorld_.CreateEntity();
            ASSERT_TRUE(created.IsOk());
            entity = created.Unwrap();
        }
    }
    auto Apply(SelectionMode mode, std::initializer_list<std::size_t> indices) -> Result<void> {
        SelectionRequest request{.source = SelectionSource::Hierarchy, .mode = mode};
        for (const auto index : indices) {
            request.targets.push_back(*sceneWorld_.GetSceneId(entities_[index]));
        }
        return harness_.coordinator.RequestSelection(request);
    }
    ecs::World world_;
    scene::World sceneWorld_{world_};
    OwnershipHarness harness_;
    std::array<ecs::EntityHandle, 3> entities_{};
};

TEST_F(SelectionControllerTest, ToggleAddsTargetAndMakesItPrimary) {
    ASSERT_TRUE(Apply(SelectionMode::Replace, {0}).IsOk());
    ASSERT_TRUE(Apply(SelectionMode::Toggle, {1}).IsOk());
    EXPECT_EQ(harness_.editContext.selection.selected,
              (std::vector<ecs::EntityHandle>{entities_[0], entities_[1]}));
    EXPECT_EQ(harness_.editContext.selection.primary, entities_[1]);
}

TEST_F(SelectionControllerTest, ToggleRemovesPrimaryAndUsesFirstRemaining) {
    ASSERT_TRUE(Apply(SelectionMode::Replace, {0, 1}).IsOk());
    ASSERT_TRUE(Apply(SelectionMode::Toggle, {1}).IsOk());
    EXPECT_EQ(harness_.editContext.selection.selected,
              (std::vector<ecs::EntityHandle>{entities_[0]}));
    EXPECT_EQ(harness_.editContext.selection.primary, entities_[0]);
}

TEST_F(SelectionControllerTest, ExtendKeepsExistingAndMakesLastTargetPrimary) {
    ASSERT_TRUE(Apply(SelectionMode::Replace, {0}).IsOk());
    ASSERT_TRUE(Apply(SelectionMode::Extend, {2, 1}).IsOk());
    EXPECT_EQ(harness_.editContext.selection.selected,
              (std::vector<ecs::EntityHandle>{entities_[0], entities_[2], entities_[1]}));
    EXPECT_EQ(harness_.editContext.selection.primary, entities_[1]);
}

TEST_F(SelectionControllerTest, ReplaceEmptyClearsSelection) {
    ASSERT_TRUE(Apply(SelectionMode::Replace, {0, 1}).IsOk());
    ASSERT_TRUE(Apply(SelectionMode::Replace, {}).IsOk());
    EXPECT_FALSE(harness_.editContext.selection.HasSelection());
}

class EmptySelectionRequestTest : public SelectionControllerTest,
                                  public ::testing::WithParamInterface<SelectionMode> {};

TEST_P(EmptySelectionRequestTest, KeepsSelectionAndGeneration) {
    ASSERT_TRUE(Apply(SelectionMode::Replace, {0, 1}).IsOk());
    const auto generation = harness_.coordinator.SelectionGeneration();
    ASSERT_TRUE(Apply(GetParam(), {}).IsOk());
    EXPECT_EQ(harness_.editContext.selection.selected,
              (std::vector<ecs::EntityHandle>{entities_[0], entities_[1]}));
    EXPECT_EQ(harness_.coordinator.SelectionGeneration(), generation);
}

INSTANTIATE_TEST_SUITE_P(EmptyTargets, EmptySelectionRequestTest,
                         ::testing::Values(SelectionMode::Toggle, SelectionMode::Extend));

TEST_F(SelectionControllerTest, ReconcileRemovesDestroyedTargets) {
    ASSERT_TRUE(Apply(SelectionMode::Replace, {0, 1}).IsOk());
    ASSERT_TRUE(sceneWorld_.DestroyEntity(entities_[1]).IsOk());
    ASSERT_TRUE(harness_.coordinator.ReconcileSelection().IsOk());
    EXPECT_EQ(harness_.editContext.selection.selected,
              (std::vector<ecs::EntityHandle>{entities_[0]}));
    EXPECT_EQ(harness_.editContext.selection.primary, entities_[0]);
}

TEST_F(SelectionControllerTest, InvalidLastTargetDoesNotPartiallyChangeSelection) {
    ASSERT_TRUE(Apply(SelectionMode::Replace, {0}).IsOk());
    const auto generation = harness_.coordinator.SelectionGeneration();
    const auto result = harness_.coordinator.RequestSelection(
        {.mode = SelectionMode::Extend,
         .targets = {*sceneWorld_.GetSceneId(entities_[1]), core::GenerateSceneEntityIdV4()}});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::EntityNotFound);
    EXPECT_EQ(harness_.editContext.selection.selected,
              (std::vector<ecs::EntityHandle>{entities_[0]}));
    EXPECT_EQ(harness_.coordinator.SelectionGeneration(), generation);
}

} // namespace
} // namespace duct::editor
