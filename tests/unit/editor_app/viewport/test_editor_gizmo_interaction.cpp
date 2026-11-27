#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "tests/shared/editor/scene_document_test_support.h"
#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/angle.h"
#include "engine/core/math/epsilon.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_id.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_tools/editor_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/rotate_tool.h"
#include "engine/ui/editor_tools/scale_tool.h"
#include "engine/ui/editor_tools/select_tool.h"
#include "engine/ui/editor_tools/translate_tool.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>

namespace duct::editor {
namespace {

[[nodiscard]] auto ReadTransform(scene::World& world, ecs::EntityHandle entity)
    -> scene::Transform {
    const auto* transform = world.GetWorld().TryGetComponent<scene::Transform>(entity);
    EXPECT_NE(transform, nullptr);
    return transform != nullptr ? *transform : scene::Transform{};
}

[[nodiscard]] auto MakeObservation(core::SceneEntityId entityId, const scene::Transform& source,
                                   const scene::Transform& candidate, bool usingGizmo, bool changed)
    -> GizmoObservation {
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

class GizmoInteractionFixture : public ::testing::Test {
  protected:
    void SetUp() override {
        world_ = std::make_unique<ecs::World>();
        sceneWorld_ = std::make_unique<scene::World>(*world_);
        auto reflResult = editor_framework::ReflectionContext::Create();
        ASSERT_TRUE(reflResult.IsOk()) << reflResult.GetError().Message();
        reflection_ =
            std::make_unique<editor_framework::ReflectionContext>(std::move(reflResult).Unwrap());
        serializer_ = std::make_unique<scene::Serializer>(reflection_->Types());

        editContext_.sceneWorld = sceneWorld_.get();
        coordinator_.SetToolManager(&tools_);
        ASSERT_TRUE(tools_.Register(std::make_unique<SelectTool>()).IsOk());
        ASSERT_TRUE(tools_.Register(std::make_unique<TranslateTool>()).IsOk());
        ASSERT_TRUE(tools_.Activate("translate").IsOk());

        auto docResult = editor::SceneDocument::Create(
            editor::SceneDocumentSource::Unsaved("Gizmo.ductscene"), *sceneWorld_, *serializer_,
            editContext_.commandStack, std::nullopt, 1, false);
        ASSERT_TRUE(docResult.IsOk()) << docResult.GetError().Message();
        document_ = std::move(docResult).Unwrap();
        coordinator_.SetActiveDocument(document_.get());

        auto created = sceneWorld_->CreateEntity();
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        entityA_ = created.Unwrap();
        idA_ = *sceneWorld_->GetSceneId(entityA_);
        auto createdB = sceneWorld_->CreateEntity();
        ASSERT_TRUE(createdB.IsOk()) << createdB.GetError().Message();
        entityB_ = createdB.Unwrap();
        idB_ = *sceneWorld_->GetSceneId(entityB_);
        beforeA_ = ReadTransform(*sceneWorld_, entityA_);
        beforeB_ = ReadTransform(*sceneWorld_, entityB_);
        ASSERT_TRUE(coordinator_.RequestSelection({.targets = {idA_}}).IsOk());
    }

    auto Observe(const GizmoObservation& observation) -> Result<void> {
        return coordinator_.ObserveGizmo(observation);
    }

    ecs::World& World() { return *world_; }
    scene::World& SceneWorld() { return *sceneWorld_; }
    editor_framework::IDocument& Document() { return *document_; }

    editor_framework::EditContext editContext_{};
    SceneInteractionSession interaction_{};
    SelectionController selection_{};
    SceneEditCoordinator coordinator_{editContext_, interaction_, selection_};
    ToolManager tools_{};

    std::unique_ptr<ecs::World> world_;
    std::unique_ptr<scene::World> sceneWorld_;
    std::unique_ptr<editor_framework::ReflectionContext> reflection_;
    std::unique_ptr<scene::Serializer> serializer_;
    std::unique_ptr<editor_framework::IDocument> document_;
    ecs::EntityHandle entityA_{};
    ecs::EntityHandle entityB_{};
    core::SceneEntityId idA_{};
    core::SceneEntityId idB_{};
    scene::Transform beforeA_{};
    scene::Transform beforeB_{};
};

class GizmoDragFixture : public GizmoInteractionFixture {
  protected:
    void SetUp() override {
        GizmoInteractionFixture::SetUp();
        ASSERT_FALSE(HasFatalFailure());
        guard_ =
            std::make_unique<dgui::test::ImGuiContextGuard>(800.0F, 600.0F, 0.0F, nullptr, nullptr);
        auto initialized = draw_.Initialize();
        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        ASSERT_TRUE(coordinator_.RequestSelection({.targets = {idA_}}).IsOk());
        ASSERT_TRUE(tools_.Register(std::make_unique<RotateTool>()).IsOk());
    }

    auto DrawAt(float x, float y, bool down) -> Result<void> {
        dgui::test::QueueMousePosition(x, y);
        dgui::test::QueuePrimaryMouseButton(down);
        dgui::test::ImGuiWindowScope window{"Tool viewport", 800.0F, 600.0F};
        DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(runtime_, draw_.ui));
        DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
        auto view = math::float4x4::Identity();
        view.m[3][2] = -5.0F;
        const auto projection = math::float4x4::Ortho(-2.0F, 2.0F, -1.5F, 1.5F, 0.1F, 10.0F);
        ToolFrameDesc desc{.editContext = &editContext_,
                           .viewportRect = &viewport_,
                           .viewMatrix = &view.m[0][0],
                           .projMatrix = &projection.m[0][0],
                           .orthographic = true,
                           .canvas = &canvas,
                           .dguiContext = &frame.Context(),
                           .activationAllowed = true,
                           .gizmoSettings = coordinator_.GizmoToolSettings()};
        DUCT_TRY_ASSIGN(desc.gizmoTransform, coordinator_.GizmoTransform());
        auto tick = tools_.Tick(desc);
        auto ended = frame.End();
        DUCT_TRY(std::move(tick));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto drawData, std::move(ended));
        return coordinator_.ObserveGizmo(tools_.LastGizmoObservation());
    }

    void Drag(float fromX, float fromY, float toX, float toY) {
        ASSERT_TRUE(DrawAt(fromX, fromY, false).IsOk());
        ASSERT_TRUE(DrawAt(fromX, fromY, false).IsOk());
        ASSERT_TRUE(DrawAt(fromX, fromY, true).IsOk());
        ASSERT_TRUE(tools_.LastGizmoObservation().usingGizmo);
        ASSERT_TRUE(DrawAt(toX, toY, true).IsOk());
        ASSERT_TRUE(DrawAt(toX, toY, false).IsOk());
    }

    std::unique_ptr<dgui::test::ImGuiContextGuard> guard_;
    tests::ui_draw::Context draw_;
    dgui::Runtime runtime_;
    editor_widgets::ViewportRect viewport_{0.0F, 0.0F, 800.0F, 600.0F};
};

TEST_F(GizmoDragFixture, LocalDragProjectsOntoTheRotatedEntityAxis) {
    World().TryGetComponent<scene::Transform>(entityA_)->rotation =
        math::Quat::FromAxisAngle({0.0F, 0.0F, 1.0F}, math::DegreesToRadians(45.0F));
    const std::array<ContextToolbarIntent, 2> intents{
        SelectCoordinateSpaceIntent{CoordinateSpace::Local},
        ToggleSceneContextOptionIntent{SceneContextOption::GridSnap}};
    ASSERT_TRUE(DispatchContextToolbarIntents(intents, coordinator_).IsOk());
    Drag(420.0F, 280.0F, 460.0F, 280.0F);
    ASSERT_FALSE(HasFatalFailure());
    // 200 px/m: 40 px is 0.2 m along world X. Its projection onto the 45° local X
    // axis is (0.1, 0.1, 0) in world space.
    const auto position = ReadTransform(SceneWorld(), entityA_).position;
    EXPECT_NEAR(position.x, 0.1F, 0.0001F);
    EXPECT_NEAR(position.y, 0.1F, 0.0001F);
    EXPECT_NEAR(position.z, 0.0F, 0.0001F);
}

struct TranslationSnapCase {
    std::size_t gridIndex;
    bool snapping;
    float expectedX;
};

class GizmoTranslationSnap : public GizmoDragFixture,
                             public ::testing::WithParamInterface<TranslationSnapCase> {};

TEST_P(GizmoTranslationSnap, DragUsesTheSelectedGridStep) {
    const auto& test = GetParam();
    std::vector<ContextToolbarIntent> intents{SetGridSizeIntent{test.gridIndex}};
    if (!test.snapping) {
        intents.emplace_back(ToggleSceneContextOptionIntent{SceneContextOption::GridSnap});
    }
    ASSERT_TRUE(DispatchContextToolbarIntents(intents, coordinator_).IsOk());
    Drag(445.0F, 300.0F, 497.0F, 300.0F);
    ASSERT_FALSE(HasFatalFailure());
    // 52 px / 200 px/m = 0.26 m. Nearest 16 cm is 32 cm; nearest 8 cm is 24 cm.
    const auto position = ReadTransform(SceneWorld(), entityA_).position;
    EXPECT_NEAR(position.x, test.expectedX, 0.0001F);
    EXPECT_NEAR(position.y, 0.0F, 0.0001F);
    EXPECT_NEAR(position.z, 0.0F, 0.0001F);
}

INSTANTIATE_TEST_SUITE_P(ContextBar, GizmoTranslationSnap,
                         ::testing::Values(TranslationSnapCase{1, true, 0.32F},
                                           TranslationSnapCase{0, true, 0.24F},
                                           TranslationSnapCase{1, false, 0.26F}));

struct AngleSnapCase {
    std::size_t angleIndex;
    bool snapping;
    float expectedDegrees;
};

class GizmoAngleSnap : public GizmoDragFixture,
                       public ::testing::WithParamInterface<AngleSnapCase> {};

TEST_P(GizmoAngleSnap, DragUsesTheSelectedAngleStep) {
    const auto& test = GetParam();
    std::vector<ContextToolbarIntent> intents{SetAngleStepIntent{test.angleIndex}};
    if (!test.snapping) {
        intents.emplace_back(ToggleSceneContextOptionIntent{SceneContextOption::AngleSnap});
    }
    ASSERT_TRUE(DispatchContextToolbarIntents(intents, coordinator_).IsOk());
    ASSERT_TRUE(coordinator_.RequestTool(ToolId::Rotate).IsOk());
    Drag(448.0F, 300.0F, 499.0F, 260.0F);
    ASSERT_FALSE(HasFatalFailure());
    // atan(40/99) is 22.0007°; its unit vector differs from 22° by less than 0.00002.
    // This turn rounds to 15° with a 15° step and 30° with a 30° step.
    const auto rotatedX = ReadTransform(SceneWorld(), entityA_).rotation.RotateVector({1, 0, 0});
    const float expected = math::DegreesToRadians(test.expectedDegrees);
    EXPECT_NEAR(rotatedX.x, std::cos(expected), 0.0001F);
    EXPECT_NEAR(rotatedX.y, std::sin(expected), 0.0001F);
    EXPECT_NEAR(rotatedX.z, 0.0F, 0.0001F);
}

INSTANTIATE_TEST_SUITE_P(ContextBar, GizmoAngleSnap,
                         ::testing::Values(AngleSnapCase{3, true, 15.0F},
                                           AngleSnapCase{4, true, 30.0F},
                                           AngleSnapCase{3, false, 22.0F}));

class InvalidGizmoSnapStep : public GizmoInteractionFixture,
                             public ::testing::WithParamInterface<GizmoSettings> {};

TEST_P(InvalidGizmoSnapStep, TickRejectsInvalidStepsBeforeDrawing) {
    auto result = tools_.Tick({.editContext = &editContext_, .gizmoSettings = GetParam()});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_FALSE(tools_.LastGizmoObservation().available);
}

INSTANTIATE_TEST_SUITE_P(
    SnapSteps, InvalidGizmoSnapStep,
    ::testing::Values(GizmoSettings{.translationStep = std::numeric_limits<float>::quiet_NaN()},
                      GizmoSettings{.translationStep = std::numeric_limits<float>::infinity()},
                      GizmoSettings{.translationStep = -0.1F},
                      GizmoSettings{.angleStepDegrees = std::numeric_limits<float>::quiet_NaN()},
                      GizmoSettings{.angleStepDegrees = std::numeric_limits<float>::infinity()},
                      GizmoSettings{.angleStepDegrees = -15.0F}));

TEST_F(GizmoInteractionFixture, TwentyPreviewsCommitOneUndoableCommand) {
    scene::Transform candidate = beforeA_;
    coordinator_.BeginFrame();
    for (int i = 1; i <= 20; ++i) {
        candidate.position.x = static_cast<float>(i);
        ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, candidate, true, true)).IsOk());
        EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, static_cast<float>(i));
        EXPECT_TRUE(coordinator_.HasActiveInteraction());
    }
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, candidate, false, true)).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, 20.0F);
    EXPECT_TRUE(editContext_.commandStack.CanUndo());
    EXPECT_FALSE(editContext_.commandStack.CanRedo());

    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
    EXPECT_TRUE(editContext_.commandStack.CanRedo());

    ASSERT_TRUE(editContext_.commandStack.Redo(Document().CommandContext()).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, 20.0F);
}

TEST_F(GizmoInteractionFixture, UnchangedReleaseDoesNotEnterHistory) {
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, beforeA_, true, false)).IsOk());
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, beforeA_, false, false)).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, SelectingBWhileDraggingARestoresAAndLeavesB) {
    scene::Transform preview = beforeA_;
    preview.position.x = 9.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_
                    .RequestSelection(
                        SelectionRequest{.source = SelectionSource::Hierarchy, .targets = {idB_}})
                    .IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, beforeB_.position.x);

    EXPECT_TRUE(interaction_.AwaitingPointerRelease());

    scene::Transform bPreview = beforeB_;
    bPreview.position.x = 5.0F;
    GizmoObservation held = MakeObservation(idB_, beforeB_, bPreview, true, true);
    held.started = false;
    held.ended = false;
    ASSERT_TRUE(Observe(held).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, beforeB_.position.x);

    GizmoObservation falseStart = MakeObservation(idB_, beforeB_, bPreview, true, true);
    ASSERT_TRUE(Observe(falseStart).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, beforeB_.position.x);
}

TEST_F(GizmoInteractionFixture, NewPressAfterCancelCanBeginOnB) {
    scene::Transform preview = beforeA_;
    preview.position.x = 9.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_
                    .RequestSelection(
                        SelectionRequest{.source = SelectionSource::Hierarchy, .targets = {idB_}})
                    .IsOk());
    ASSERT_TRUE(Observe(MakeObservation(idB_, beforeB_, beforeB_, false, false)).IsOk());
    EXPECT_FALSE(interaction_.AwaitingPointerRelease());

    scene::Transform bPreview = beforeB_;
    bPreview.position.x = 5.0F;
    ASSERT_TRUE(Observe(MakeObservation(idB_, beforeB_, bPreview, true, true)).IsOk());
    EXPECT_TRUE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, 5.0F);
    ASSERT_TRUE(coordinator_.CancelActive(InteractionCancelReason::Escape).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, beforeB_.position.x);
}

TEST_F(GizmoInteractionFixture, UsingWithoutStartDoesNotBegin) {
    scene::Transform preview = beforeA_;
    preview.position.x = 3.0F;
    GizmoObservation held = MakeObservation(idA_, beforeA_, preview, true, true);
    held.started = false;
    held.ended = false;
    ASSERT_TRUE(Observe(held).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, ObservationForBDoesNotWriteBWhileFrozenOnA) {
    scene::Transform preview = beforeA_;
    preview.position.x = 8.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    scene::Transform bPreview = beforeB_;
    bPreview.position.x = 6.0F;
    ASSERT_TRUE(Observe(MakeObservation(idB_, beforeB_, bPreview, true, true)).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, beforeB_.position.x);
}

TEST_F(GizmoInteractionFixture, EscapeRestoresBefore) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_.CancelActive(InteractionCancelReason::Escape).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, WindowFocusLostRestoresBefore) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_.CancelActive(InteractionCancelReason::WindowFocusLost).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, PointerCaptureLostRestoresBefore) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_.CancelActive(InteractionCancelReason::PointerCaptureLost).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, FrameAbortRestoresBefore) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_.AbortFrame(InteractionCancelReason::FrameAborted).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, ToolChangeRestoresBefore) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_.RequestTool(ToolId::Select).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_EQ(tools_.ActiveToolName(), "select");
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, DocumentChangingRestoresBefore) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_.NotifyDocumentChanging().IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, EndFrameWithoutOwnerObservationCancels) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    coordinator_.BeginFrame();
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_.EndFrame().IsOk());
    EXPECT_TRUE(coordinator_.HasActiveInteraction());

    coordinator_.BeginFrame();
    ASSERT_TRUE(coordinator_.EndFrame().IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, UnavailableObservationCancelsActiveGizmo) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    GizmoObservation lost;
    lost.usingGizmo = true;
    ASSERT_TRUE(Observe(lost).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, NonFiniteCandidateCancelsActiveGizmo) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    scene::Transform illegal = preview;
    illegal.position.x = std::numeric_limits<float>::quiet_NaN();
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, illegal, true, true)).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, ViewportFocusLostCancelsInsteadOfCommit) {
    scene::Transform preview = beforeA_;
    preview.position.x = 4.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    const auto cancelled =
        coordinator_.ObserveGizmo(MakeObservation(idA_, beforeA_, preview, false, true),
                                  GizmoOwnerFacts{.imageFocused = false});
    ASSERT_TRUE(cancelled.IsOk()) << cancelled.GetError().Message();
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST_F(GizmoInteractionFixture, ViewportFocusLostWhileHeldCancels) {
    scene::Transform preview = beforeA_;
    preview.position.x = 4.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    GizmoObservation held = MakeObservation(idA_, beforeA_, preview, true, true);
    held.started = false;
    held.ended = false;
    ASSERT_TRUE(coordinator_.ObserveGizmo(held, GizmoOwnerFacts{.imageFocused = false}).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST_F(GizmoInteractionFixture, NavigationCaptureCancelsActiveGizmo) {
    scene::Transform preview = beforeA_;
    preview.position.x = 4.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    GizmoObservation held = MakeObservation(idA_, beforeA_, preview, true, true);
    held.started = false;
    held.ended = false;
    ASSERT_TRUE(
        coordinator_.ObserveGizmo(held, GizmoOwnerFacts{.navigationCaptured = true}).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST_F(GizmoInteractionFixture, OperationMismatchCancelsActiveGizmo) {
    scene::Transform preview = beforeA_;
    preview.position.x = 4.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    GizmoObservation rotated = MakeObservation(idA_, beforeA_, preview, true, true);
    rotated.started = false;
    rotated.ended = false;
    rotated.operation = editor_widgets::GizmoOperation::Rotate;
    ASSERT_TRUE(Observe(rotated).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST_F(GizmoInteractionFixture, ReleaseWithoutEndEdgeCancels) {
    scene::Transform preview = beforeA_;
    preview.position.x = 4.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    GizmoObservation dropped = MakeObservation(idA_, beforeA_, preview, false, true);
    dropped.ended = false;
    ASSERT_TRUE(Observe(dropped).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST(EditorGizmoInteraction, CommitExecuteFailureLeavesSessionIdle) {
    ecs::World world;
    scene::World sceneWorld(world);
    auto created = sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entity = created.Unwrap();
    const auto id = *sceneWorld.GetSceneId(entity);
    const scene::Transform before = ReadTransform(sceneWorld, entity);
    scene::Transform after = before;
    after.position.x = 11.0F;

    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    SceneInteractionSession interaction;
    SelectionController selection;
    SceneEditCoordinator coordinator{editContext, interaction, selection};
    tests::StubSceneDocument document;
    coordinator.SetActiveDocument(&document);
    ASSERT_TRUE(coordinator.RequestSelection({.targets = {id}}).IsOk());

    ASSERT_TRUE(coordinator.ObserveGizmo(MakeObservation(id, before, after, true, true)).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(sceneWorld, entity).position.x, 11.0F);
    const auto committed =
        coordinator.ObserveGizmo(MakeObservation(id, before, after, false, true));
    ASSERT_TRUE(committed.IsErr());
    EXPECT_FALSE(coordinator.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(sceneWorld, entity).position.x, before.position.x);
}

struct PivotRotationCase {
    PivotPoint point;
    float firstX;
    float firstY;
    float secondX;
    float secondY;
};

TEST_F(GizmoInteractionFixture, LocalAxesUsePrimaryWorldRotationAndWorldAxesStayIdentity) {
    const float half = std::sqrt(0.5F);
    ASSERT_TRUE(SceneWorld()
                    .SetTransform(entityA_, {.position = {1, 0, 0}, .rotation = {0, 0, half, half}})
                    .IsOk());
    ASSERT_TRUE(SceneWorld().SetTransform(entityB_, {.position = {2, 0, 0}}).IsOk());
    ASSERT_TRUE(SceneWorld().SetParent(entityB_, entityA_).IsOk());
    ASSERT_TRUE(coordinator_.RequestSelection({.targets = {idB_}}).IsOk());
    auto pivot = coordinator_.GizmoTransform().Unwrap();
    EXPECT_EQ(pivot.rotation, math::Quat::Identity());
    EXPECT_NEAR(pivot.position.x, 1.0F, 0.00001F);
    EXPECT_NEAR(pivot.position.y, 2.0F, 0.00001F);
    auto settings = coordinator_.ToolSettings();
    settings.space = CoordinateSpace::Local;
    ASSERT_TRUE(coordinator_.SetToolSettings(settings).IsOk());
    pivot = coordinator_.GizmoTransform().Unwrap();
    EXPECT_NEAR(pivot.rotation.x, 0.0F, 0.00001F);
    EXPECT_NEAR(pivot.rotation.y, 0.0F, 0.00001F);
    EXPECT_NEAR(pivot.rotation.z, half, 0.00001F);
    EXPECT_NEAR(pivot.rotation.w, half, 0.00001F);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());

    auto child = ReadTransform(SceneWorld(), entityB_);
    child.scale = {math::kEpsilon * 0.5F, 0.0F, math::kEpsilon * 0.5F};
    ASSERT_TRUE(SceneWorld().SetTransform(entityB_, child).IsOk());
    const auto collapsedPivot = coordinator_.GizmoTransform();
    ASSERT_TRUE(collapsedPivot.IsOk()) << collapsedPivot.GetError().Message();
    EXPECT_NEAR(collapsedPivot.Unwrap().rotation.z, half, 0.00001F);
    EXPECT_NEAR(collapsedPivot.Unwrap().rotation.w, half, 0.00001F);
    ASSERT_TRUE(coordinator_.ResetScale().IsOk());
    EXPECT_EQ(ReadTransform(SceneWorld(), entityB_).scale, (math::float3{1, 1, 1}));
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(ReadTransform(SceneWorld(), entityB_).scale, child.scale);
    EXPECT_TRUE(coordinator_.GizmoTransform().IsOk());
}

struct ScaleRecoveryCase {
    std::size_t axis;
    CoordinateSpace space;
};

class GizmoScaleRecovery : public GizmoDragFixture,
                           public ::testing::WithParamInterface<ScaleRecoveryCase> {};

TEST_P(GizmoScaleRecovery, ThinAxisRecoversByAnAbsoluteIncrementAndCanBeFlattenedAgain) {
    constexpr float kThinScale = math::kEpsilon * 0.5F;
    auto initial = beforeA_;
    const std::array initialAxes{&initial.scale.x, &initial.scale.y, &initial.scale.z};
    *initialAxes[GetParam().axis] = kThinScale;
    if (GetParam().space == CoordinateSpace::Local) {
        initial.rotation = math::Quat::FromAxisAngle({0, 0, 1}, math::DegreesToRadians(45.0F));
    }
    ASSERT_TRUE(SceneWorld().SetTransform(entityA_, initial).IsOk());
    // This reproduces the matrix-decomposition failure reported by the editor.
    ASSERT_TRUE(math::float4x4::TRS(initial.position, initial.rotation, initial.scale)
                    .TryDecompose()
                    .IsErr());
    auto settings = coordinator_.ToolSettings();
    settings.space = GetParam().space;
    ASSERT_TRUE(coordinator_.SetToolSettings(settings).IsOk());
    ASSERT_TRUE(tools_.Register(std::make_unique<ScaleTool>()).IsOk());
    ASSERT_TRUE(tools_.Activate("scale").IsOk());
    auto drawn = DrawAt(10, 10, false);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    const auto pivot = coordinator_.GizmoTransform().Unwrap();
    EXPECT_NEAR(pivot.rotation.z, initial.rotation.z, 0.00001F);
    EXPECT_NEAR(pivot.rotation.w, initial.rotation.w, 0.00001F);

    const auto axes = [](math::float3 scale) { return std::array{scale.x, scale.y, scale.z}; };
    const auto drag = [&](float increment) {
        const auto source = coordinator_.GizmoTransform().Unwrap();
        auto candidate = source;
        const std::array candidateAxes{&candidate.scale.x, &candidate.scale.y, &candidate.scale.z};
        *candidateAxes[GetParam().axis] += increment;
        auto observation = MakeObservation(idA_, source, candidate, true, true);
        observation.operation = editor_widgets::GizmoOperation::Scale;
        const std::array deltaAxes{&observation.scaleDelta.x, &observation.scaleDelta.y,
                                   &observation.scaleDelta.z};
        *deltaAxes[GetParam().axis] = increment;
        auto observed = Observe(observation);
        ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
        const auto preview = ReadTransform(SceneWorld(), entityA_);
        ASSERT_TRUE(Observe(observation).IsOk());
        EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).scale, preview.scale);
        observation.usingGizmo = false;
        observation.ended = true;
        ASSERT_TRUE(Observe(observation).IsOk());
    };
    drag(0.25F);
    ASSERT_FALSE(HasFatalFailure());
    auto grown = axes(ReadTransform(SceneWorld(), entityA_).scale);
    for (std::size_t axis = 0; axis < grown.size(); ++axis) {
        EXPECT_NEAR(grown[axis], axis == GetParam().axis ? kThinScale + 0.25F : 1.0F, 0.00001F);
    }
    ASSERT_TRUE(DrawAt(10, 10, false).IsOk());
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_FLOAT_EQ(axes(ReadTransform(SceneWorld(), entityA_).scale)[GetParam().axis], kThinScale);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
    ASSERT_TRUE(DrawAt(10, 10, false).IsOk());
    ASSERT_TRUE(editContext_.commandStack.Redo(Document().CommandContext()).IsOk());
    EXPECT_NEAR(axes(ReadTransform(SceneWorld(), entityA_).scale)[GetParam().axis],
                kThinScale + 0.25F, 0.00001F);

    drag(-0.5F);
    ASSERT_FALSE(HasFatalFailure());
    EXPECT_NEAR(axes(ReadTransform(SceneWorld(), entityA_).scale)[GetParam().axis], 0.001F,
                0.00001F);
    drag(0.25F);
    ASSERT_FALSE(HasFatalFailure());
    EXPECT_NEAR(axes(ReadTransform(SceneWorld(), entityA_).scale)[GetParam().axis], 0.251F,
                0.00001F);
    EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).position, initial.position);
    ASSERT_TRUE(DrawAt(10, 10, false).IsOk());
}

INSTANTIATE_TEST_SUITE_P(ThreeAxes, GizmoScaleRecovery,
                         ::testing::Values(ScaleRecoveryCase{0, CoordinateSpace::Local},
                                           ScaleRecoveryCase{1, CoordinateSpace::Local},
                                           ScaleRecoveryCase{2, CoordinateSpace::Local},
                                           ScaleRecoveryCase{0, CoordinateSpace::World},
                                           ScaleRecoveryCase{1, CoordinateSpace::World},
                                           ScaleRecoveryCase{2, CoordinateSpace::World}));

class MultiObjectPivotRotation : public GizmoInteractionFixture,
                                 public ::testing::WithParamInterface<PivotRotationCase> {};
TEST_P(MultiObjectPivotRotation, HandComputedQuarterTurnIsOneUndoStep) {
    ASSERT_TRUE(SceneWorld().SetTransform(entityA_, {.position = {1, 0, 0}}).IsOk());
    ASSERT_TRUE(SceneWorld().SetTransform(entityB_, {.position = {3, 0, 0}}).IsOk());
    ASSERT_TRUE(coordinator_.RequestSelection({.targets = {idB_, idA_}}).IsOk());
    auto settings = coordinator_.ToolSettings();
    settings.pivotPoint = GetParam().point;
    ASSERT_TRUE(coordinator_.SetToolSettings(settings).IsOk());
    auto pivot = coordinator_.GizmoTransform();
    ASSERT_TRUE(pivot.IsOk()) << pivot.GetError().Message();
    EXPECT_FLOAT_EQ(pivot.Unwrap().position.x,
                    GetParam().point == PivotPoint::Median ? 2.0F : 1.0F);
    const auto source = pivot.Unwrap();
    auto candidate = source;
    candidate.rotation = math::Quat::FromAxisAngle({0, 0, 1}, math::DegreesToRadians(90.0F));
    auto observation = MakeObservation(idA_, source, candidate, true, true);
    observation.operation = editor_widgets::GizmoOperation::Rotate;
    ASSERT_TRUE(Observe(observation).IsOk());
    // A second identical observation must not apply the same delta to the preview again.
    ASSERT_TRUE(Observe(observation).IsOk());
    observation.usingGizmo = false;
    observation.ended = true;
    ASSERT_TRUE(Observe(observation).IsOk());
    const auto first = ReadTransform(SceneWorld(), entityA_);
    const auto second = ReadTransform(SceneWorld(), entityB_);
    EXPECT_NEAR(first.position.x, GetParam().firstX, 0.00001F);
    EXPECT_NEAR(first.position.y, GetParam().firstY, 0.00001F);
    EXPECT_NEAR(second.position.x, GetParam().secondX, 0.00001F);
    EXPECT_NEAR(second.position.y, GetParam().secondY, 0.00001F);
    EXPECT_NEAR(first.rotation.z, std::sqrt(0.5F), 0.00001F);
    EXPECT_NEAR(first.rotation.w, std::sqrt(0.5F), 0.00001F);
    EXPECT_NEAR(second.rotation.z, std::sqrt(0.5F), 0.00001F);
    EXPECT_NEAR(second.rotation.w, std::sqrt(0.5F), 0.00001F);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).position, (math::float3{1, 0, 0}));
    EXPECT_EQ(ReadTransform(SceneWorld(), entityB_).position, (math::float3{3, 0, 0}));
    EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).rotation, math::Quat::Identity());
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
    ASSERT_TRUE(editContext_.commandStack.Redo(Document().CommandContext()).IsOk());
    EXPECT_NEAR(ReadTransform(SceneWorld(), entityB_).position.y, GetParam().secondY, 0.00001F);
}
INSTANTIATE_TEST_SUITE_P(PivotPoints, MultiObjectPivotRotation,
                         ::testing::Values(PivotRotationCase{PivotPoint::Median, 2, -1, 2, 1},
                                           PivotRotationCase{PivotPoint::Individual, 1, 0, 3, 0},
                                           PivotRotationCase{PivotPoint::Active, 1, 0, 1, 2}));

TEST_F(GizmoInteractionFixture, SelectedChildInheritsParentDeltaExactlyOnce) {
    ASSERT_TRUE(SceneWorld().SetTransform(entityA_, {.position = {1, 0, 0}}).IsOk());
    ASSERT_TRUE(SceneWorld().SetTransform(entityB_, {.position = {2, 0, 0}}).IsOk());
    ASSERT_TRUE(SceneWorld().SetParent(entityB_, entityA_).IsOk());
    ASSERT_TRUE(coordinator_.RequestSelection({.targets = {idA_, idB_}}).IsOk());
    const auto source = coordinator_.GizmoTransform().Unwrap();
    EXPECT_FLOAT_EQ(source.position.x, 1.0F);
    auto candidate = source;
    candidate.position.x += 5.0F;
    ASSERT_TRUE(Observe(MakeObservation(idB_, source, candidate, true, true)).IsOk());
    ASSERT_TRUE(Observe(MakeObservation(idB_, source, candidate, false, true)).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, 6.0F);
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, 2.0F);
    scene::ComputeWorldTransforms(World()).OnUpdate();
    EXPECT_FLOAT_EQ(
        World().TryGetComponent<scene::LocalToWorld>(entityB_)->matrix.GetTranslation().x, 8.0F);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, 1.0F);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

class IndividualGizmoDelta : public GizmoInteractionFixture,
                             public ::testing::WithParamInterface<bool> {};
TEST_P(IndividualGizmoDelta, TranslationIsSharedAndScalingKeepsEachOrigin) {
    ASSERT_TRUE(SceneWorld().SetTransform(entityA_, {.position = {1, 0, 0}}).IsOk());
    ASSERT_TRUE(SceneWorld().SetTransform(entityB_, {.position = {3, 0, 0}}).IsOk());
    ASSERT_TRUE(coordinator_.RequestSelection({.targets = {idA_, idB_}}).IsOk());
    auto settings = coordinator_.ToolSettings();
    settings.pivotPoint = PivotPoint::Individual;
    ASSERT_TRUE(coordinator_.SetToolSettings(settings).IsOk());
    const auto source = coordinator_.GizmoTransform().Unwrap();
    auto candidate = source;
    const bool scale = GetParam();
    if (scale)
        candidate.scale = {2, 2, 2};
    else
        candidate.position.x += 5;
    auto observation = MakeObservation(idB_, source, candidate, true, true);
    observation.operation =
        scale ? editor_widgets::GizmoOperation::Scale : editor_widgets::GizmoOperation::Translate;
    if (scale) {
        observation.scaleDelta = {1, 1, 1};
        observation.uniformScale = true;
    }
    ASSERT_TRUE(Observe(observation).IsOk());
    observation.usingGizmo = false;
    observation.ended = true;
    ASSERT_TRUE(Observe(observation).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, scale ? 1.0F : 6.0F);
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, scale ? 3.0F : 8.0F);
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).scale.x, scale ? 2.0F : 1.0F);
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).scale.x, scale ? 2.0F : 1.0F);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, 1.0F);
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, 3.0F);
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).scale.x, 1.0F);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}
INSTANTIATE_TEST_SUITE_P(TranslateAndScale, IndividualGizmoDelta, ::testing::Bool());

TEST_F(GizmoDragFixture, NativeAxisDragCanShrinkLargeScaleToTheMinimum) {
    ASSERT_TRUE(SceneWorld().SetTransform(entityA_, {.scale = {10, 1, 1}}).IsOk());
    ASSERT_TRUE(tools_.Register(std::make_unique<ScaleTool>()).IsOk());
    ASSERT_TRUE(coordinator_.RequestTool(ToolId::Scale).IsOk());
    Drag(420, 300, 190, 300);
    ASSERT_FALSE(HasFatalFailure());
    EXPECT_FALSE(tools_.LastGizmoObservation().uniformScale);
    EXPECT_LT(tools_.LastGizmoObservation().scaleDelta.x, -9.0F);
    EXPECT_NEAR(ReadTransform(SceneWorld(), entityA_).scale.x, 0.001F, 0.00001F);
    EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).scale.y, 1);
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).scale, (math::float3{10, 1, 1}));
    ASSERT_TRUE(editContext_.commandStack.Redo(Document().CommandContext()).IsOk());
    EXPECT_NEAR(ReadTransform(SceneWorld(), entityA_).scale.x, 0.001F, 0.00001F);
}

TEST_F(GizmoDragFixture, RotatedProbeAxisDragChangesOnlyItsWorldBoxWidthAndSupportsUndo) {
    scene::Transform initial;
    initial.rotation =
        math::Quat::FromEuler(math::DegreesToRadians(22.5F), math::DegreesToRadians(-20.0F),
                              math::DegreesToRadians(6.0F));
    initial.scale = {18.9F, 18.9F, 18.9F};
    ASSERT_TRUE(SceneWorld().SetTransform(entityA_, initial).IsOk());
    ASSERT_TRUE(World().AddComponent<scene::ReflectionProbe>(entityA_).IsOk());
    ASSERT_TRUE(tools_.Register(std::make_unique<ScaleTool>()).IsOk());
    ASSERT_TRUE(coordinator_.RequestTool(ToolId::Scale).IsOk());
    for (const auto space : {CoordinateSpace::World, CoordinateSpace::Local}) {
        SCOPED_TRACE(static_cast<int>(space));
        auto settings = coordinator_.ToolSettings();
        settings.space = space;
        ASSERT_TRUE(coordinator_.SetToolSettings(settings).IsOk());
        EXPECT_EQ(coordinator_.GizmoTransform().Unwrap().rotation, math::Quat::Identity());
        Drag(420, 300, 460, 300);
        ASSERT_FALSE(HasFatalFailure());
        const auto changed = ReadTransform(SceneWorld(), entityA_);
        EXPECT_GT(changed.scale.x, initial.scale.x);
        EXPECT_FLOAT_EQ(changed.scale.y, initial.scale.y);
        EXPECT_FLOAT_EQ(changed.scale.z, initial.scale.z);
        EXPECT_EQ(changed.rotation, initial.rotation);
        EXPECT_EQ(changed.position, initial.position);
        scene::ComputeWorldTransforms(World()).OnUpdate();
        const auto volume = scene::ComputeReflectionProbeVolume(
            *World().TryGetComponent<scene::ReflectionProbe>(entityA_),
            *World().TryGetComponent<scene::LocalToWorld>(entityA_));
        EXPECT_NEAR(volume.bounds.max.x - volume.bounds.min.x, changed.scale.x, 0.0001F);
        EXPECT_NEAR(volume.bounds.max.y - volume.bounds.min.y, 18.9F, 0.0001F);
        EXPECT_NEAR(volume.bounds.max.z - volume.bounds.min.z, 18.9F, 0.0001F);
        ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
        EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).scale, initial.scale);
        ASSERT_TRUE(editContext_.commandStack.Redo(Document().CommandContext()).IsOk());
        EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).scale, changed.scale);
        ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    }
}

TEST_F(GizmoDragFixture, NativeThinAxisDragRecoversAndCancelRestoresTheInitialScale) {
    const math::float3 initial{math::kEpsilon * 0.5F, 1, 1};
    ASSERT_TRUE(SceneWorld().SetTransform(entityA_, {.scale = initial}).IsOk());
    ASSERT_TRUE(tools_.Register(std::make_unique<ScaleTool>()).IsOk());
    ASSERT_TRUE(coordinator_.RequestTool(ToolId::Scale).IsOk());
    // Integer pixel positions: a 10 px drag from a 40 px axis grab is a 0.25 increment.
    ASSERT_TRUE(DrawAt(440, 300, false).IsOk());
    ASSERT_TRUE(DrawAt(440, 300, false).IsOk());
    ASSERT_TRUE(DrawAt(440, 300, true).IsOk());
    ASSERT_TRUE(tools_.LastGizmoObservation().usingGizmo);
    ASSERT_TRUE(DrawAt(450, 300, true).IsOk());
    EXPECT_NEAR(ReadTransform(SceneWorld(), entityA_).scale.x, initial.x + 0.25F, 0.00001F);
    EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).scale.y, 1);
    ASSERT_TRUE(DrawAt(440, 300, true).IsOk());
    EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).scale, initial);
    ASSERT_TRUE(DrawAt(450, 300, true).IsOk());
    EXPECT_NEAR(ReadTransform(SceneWorld(), entityA_).scale.x, initial.x + 0.25F, 0.00001F);
    ASSERT_TRUE(coordinator_.CancelActive(InteractionCancelReason::Escape).IsOk());
    EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).scale, initial);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
    ASSERT_TRUE(DrawAt(450, 300, false).IsOk());
}

TEST_F(GizmoDragFixture, NativeUniformDragPreservesNonUniformAndMultiSelectionProportions) {
    ASSERT_TRUE(SceneWorld().SetTransform(entityA_, {.scale = {10, 1, 1}}).IsOk());
    ASSERT_TRUE(SceneWorld().SetTransform(entityB_, {.scale = {4, 2, 1}}).IsOk());
    ASSERT_TRUE(coordinator_.RequestSelection({.targets = {idB_, idA_}}).IsOk());
    ASSERT_TRUE(tools_.Register(std::make_unique<ScaleTool>()).IsOk());
    ASSERT_TRUE(coordinator_.RequestTool(ToolId::Scale).IsOk());
    Drag(400, 300, 500, 300);
    ASSERT_FALSE(HasFatalFailure());
    EXPECT_TRUE(tools_.LastGizmoObservation().uniformScale);
    EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).scale, (math::float3{20, 2, 2}));
    EXPECT_EQ(ReadTransform(SceneWorld(), entityB_).scale, (math::float3{8, 4, 2}));
    ASSERT_TRUE(editContext_.commandStack.Undo(Document().CommandContext()).IsOk());
    EXPECT_EQ(ReadTransform(SceneWorld(), entityA_).scale, (math::float3{10, 1, 1}));
    EXPECT_EQ(ReadTransform(SceneWorld(), entityB_).scale, (math::float3{4, 2, 1}));
}

} // namespace
} // namespace duct::editor
