#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_document.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_id.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_tools/editor_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/select_tool.h"
#include "engine/ui/editor_tools/translate_tool.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>

namespace duct::editor {
namespace {

class FakeCommandContext final : public editor_framework::IEditorCommandContext {
  public:
    [[nodiscard]] auto DocumentType() const noexcept
        -> editor_framework::EditorDocumentType override {
        return editor_framework::EditorDocumentType::Scene;
    }
};

class FakeDocument final : public editor_framework::IEditorDocument {
  public:
    [[nodiscard]] auto Id() const noexcept -> editor_framework::EditorDocumentId override {
        return editor_framework::EditorDocumentId::FromTransient(
            editor_framework::EditorDocumentType::Scene, 1);
    }

    [[nodiscard]] auto Type() const noexcept -> editor_framework::EditorDocumentType override {
        return editor_framework::EditorDocumentType::Scene;
    }

    [[nodiscard]] auto DisplayName() const noexcept -> std::string_view override { return "Fake"; }

    [[nodiscard]] auto SourcePath() const noexcept
        -> std::optional<std::filesystem::path> override {
        return std::nullopt;
    }

    [[nodiscard]] auto Save() -> Result<void> override { return Result<void>::Ok(); }

    [[nodiscard]] auto IsDirty() const noexcept -> bool override { return false; }

    [[nodiscard]] auto CommandStack() noexcept -> editor_framework::EditorCommandStack& override {
        return commandStack_;
    }

    [[nodiscard]] auto CommandContext() noexcept
        -> editor_framework::IEditorCommandContext& override {
        return context_;
    }

  private:
    editor_framework::EditorCommandStack commandStack_{};
    FakeCommandContext context_{};
};

[[nodiscard]] auto ReadTransform(scene::SceneWorld& world, ecs::EntityHandle entity)
    -> scene::Transform {
    const auto* transform = world.GetWorld().TryGetComponent<scene::Transform>(entity);
    EXPECT_NE(transform, nullptr);
    return transform != nullptr ? *transform : scene::Transform{};
}

[[nodiscard]] auto MakeObservation(core::SceneEntityId entityId, const scene::Transform& source,
                                   const scene::Transform& candidate, bool usingGizmo, bool changed)
    -> EditorGizmoObservation {
    EditorGizmoObservation observation;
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
        sceneWorld_ = std::make_unique<scene::SceneWorld>(*world_);
        auto reflResult = editor_framework::EditorReflectionContext::Create();
        ASSERT_TRUE(reflResult.IsOk()) << reflResult.GetError().Message();
        reflection_ = std::make_unique<editor_framework::EditorReflectionContext>(
            std::move(reflResult).Unwrap());
        serializer_ = std::make_unique<scene::SceneSerializer>(reflection_->Types());

        editContext_.sceneWorld = sceneWorld_.get();
        coordinator_.SetToolManager(&tools_);
        ASSERT_TRUE(tools_.Register(std::make_unique<SelectTool>()).IsOk());
        ASSERT_TRUE(tools_.Register(std::make_unique<TranslateTool>()).IsOk());
        ASSERT_TRUE(tools_.Activate("translate").IsOk());

        auto docResult = editor_documents::SceneDocument::Create(
            "Scenes/Gizmo.ductscene", {}, *sceneWorld_, *serializer_, editContext_.commandStack);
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
    }

    auto Observe(const EditorGizmoObservation& observation) -> Result<void> {
        return coordinator_.ObserveGizmo(observation);
    }

    ecs::World& World() { return *world_; }
    scene::SceneWorld& SceneWorld() { return *sceneWorld_; }
    editor_framework::IEditorDocument& Document() { return *document_; }

    editor_framework::EditContext editContext_{};
    EditorSceneInteractionSession interaction_{};
    EditorSelectionController selection_{};
    EditorSceneEditCoordinator coordinator_{editContext_, interaction_, selection_};
    EditorToolManager tools_{};

    std::unique_ptr<ecs::World> world_;
    std::unique_ptr<scene::SceneWorld> sceneWorld_;
    std::unique_ptr<editor_framework::EditorReflectionContext> reflection_;
    std::unique_ptr<scene::SceneSerializer> serializer_;
    std::unique_ptr<editor_framework::IEditorDocument> document_;
    ecs::EntityHandle entityA_{};
    ecs::EntityHandle entityB_{};
    core::SceneEntityId idA_{};
    core::SceneEntityId idB_{};
    scene::Transform beforeA_{};
    scene::Transform beforeB_{};
};

TEST_F(GizmoInteractionFixture, TwentyPreviewsCommitOneUndoableCommand) {
    scene::Transform candidate = beforeA_;
    ASSERT_TRUE(coordinator_.BeginFrame().IsOk());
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
                    .RequestSelection(EditorSelectionRequest{
                        .source = EditorSelectionSource::Hierarchy, .target = idB_})
                    .IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, beforeB_.position.x);

    EXPECT_TRUE(interaction_.AwaitingPointerRelease());

    scene::Transform bPreview = beforeB_;
    bPreview.position.x = 5.0F;
    EditorGizmoObservation held = MakeObservation(idB_, beforeB_, bPreview, true, true);
    held.started = false;
    held.ended = false;
    ASSERT_TRUE(Observe(held).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, beforeB_.position.x);

    EditorGizmoObservation falseStart = MakeObservation(idB_, beforeB_, bPreview, true, true);
    ASSERT_TRUE(Observe(falseStart).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, beforeB_.position.x);
}

TEST_F(GizmoInteractionFixture, NewPressAfterCancelCanBeginOnB) {
    scene::Transform preview = beforeA_;
    preview.position.x = 9.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_
                    .RequestSelection(EditorSelectionRequest{
                        .source = EditorSelectionSource::Hierarchy, .target = idB_})
                    .IsOk());
    ASSERT_TRUE(Observe(MakeObservation(idB_, beforeB_, beforeB_, false, false)).IsOk());
    EXPECT_FALSE(interaction_.AwaitingPointerRelease());

    scene::Transform bPreview = beforeB_;
    bPreview.position.x = 5.0F;
    ASSERT_TRUE(Observe(MakeObservation(idB_, beforeB_, bPreview, true, true)).IsOk());
    EXPECT_TRUE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, 5.0F);
    ASSERT_TRUE(coordinator_.CancelActive(EditorInteractionCancelReason::Escape).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityB_).position.x, beforeB_.position.x);
}

TEST_F(GizmoInteractionFixture, UsingWithoutStartDoesNotBegin) {
    scene::Transform preview = beforeA_;
    preview.position.x = 3.0F;
    EditorGizmoObservation held = MakeObservation(idA_, beforeA_, preview, true, true);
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
    ASSERT_TRUE(coordinator_.CancelActive(EditorInteractionCancelReason::Escape).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, WindowFocusLostRestoresBefore) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_.CancelActive(EditorInteractionCancelReason::WindowFocusLost).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, PointerCaptureLostRestoresBefore) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(
        coordinator_.CancelActive(EditorInteractionCancelReason::PointerCaptureLost).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, FrameAbortRestoresBefore) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_.AbortFrame(EditorInteractionCancelReason::FrameAborted).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, ToolChangeRestoresBefore) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_.RequestTool(EditorToolId::Select).IsOk());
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
    ASSERT_TRUE(coordinator_.BeginFrame().IsOk());
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    ASSERT_TRUE(coordinator_.EndFrame().IsOk());
    EXPECT_TRUE(coordinator_.HasActiveInteraction());

    ASSERT_TRUE(coordinator_.BeginFrame().IsOk());
    ASSERT_TRUE(coordinator_.EndFrame().IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
}

TEST_F(GizmoInteractionFixture, UnavailableObservationCancelsActiveGizmo) {
    scene::Transform preview = beforeA_;
    preview.position.x = 2.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    EditorGizmoObservation lost;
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
                                  EditorGizmoOwnerFacts{.imageFocused = false});
    ASSERT_TRUE(cancelled.IsOk()) << cancelled.GetError().Message();
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST_F(GizmoInteractionFixture, ViewportFocusLostWhileHeldCancels) {
    scene::Transform preview = beforeA_;
    preview.position.x = 4.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    EditorGizmoObservation held = MakeObservation(idA_, beforeA_, preview, true, true);
    held.started = false;
    held.ended = false;
    ASSERT_TRUE(
        coordinator_.ObserveGizmo(held, EditorGizmoOwnerFacts{.imageFocused = false}).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST_F(GizmoInteractionFixture, NavigationCaptureCancelsActiveGizmo) {
    scene::Transform preview = beforeA_;
    preview.position.x = 4.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    EditorGizmoObservation held = MakeObservation(idA_, beforeA_, preview, true, true);
    held.started = false;
    held.ended = false;
    ASSERT_TRUE(
        coordinator_.ObserveGizmo(held, EditorGizmoOwnerFacts{.navigationCaptured = true}).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST_F(GizmoInteractionFixture, OperationMismatchCancelsActiveGizmo) {
    scene::Transform preview = beforeA_;
    preview.position.x = 4.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    EditorGizmoObservation rotated = MakeObservation(idA_, beforeA_, preview, true, true);
    rotated.started = false;
    rotated.ended = false;
    rotated.operation = editor_widgets::EditorGizmoOperation::Rotate;
    ASSERT_TRUE(Observe(rotated).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST_F(GizmoInteractionFixture, ReleaseWithoutEndEdgeCancels) {
    scene::Transform preview = beforeA_;
    preview.position.x = 4.0F;
    ASSERT_TRUE(Observe(MakeObservation(idA_, beforeA_, preview, true, true)).IsOk());
    EditorGizmoObservation dropped = MakeObservation(idA_, beforeA_, preview, false, true);
    dropped.ended = false;
    ASSERT_TRUE(Observe(dropped).IsOk());
    EXPECT_FALSE(coordinator_.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(SceneWorld(), entityA_).position.x, beforeA_.position.x);
    EXPECT_FALSE(editContext_.commandStack.CanUndo());
}

TEST(EditorGizmoInteraction, CommitExecuteFailureLeavesSessionIdle) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    auto created = sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entity = created.Unwrap();
    const auto id = *sceneWorld.GetSceneId(entity);
    const scene::Transform before = ReadTransform(sceneWorld, entity);
    scene::Transform after = before;
    after.position.x = 11.0F;

    editor_framework::EditContext editContext{.sceneWorld = &sceneWorld};
    EditorSceneInteractionSession interaction;
    EditorSelectionController selection;
    EditorSceneEditCoordinator coordinator{editContext, interaction, selection};
    FakeDocument document;
    coordinator.SetActiveDocument(&document);

    ASSERT_TRUE(coordinator.ObserveGizmo(MakeObservation(id, before, after, true, true)).IsOk());
    EXPECT_FLOAT_EQ(ReadTransform(sceneWorld, entity).position.x, 11.0F);
    const auto committed =
        coordinator.ObserveGizmo(MakeObservation(id, before, after, false, true));
    ASSERT_TRUE(committed.IsErr());
    EXPECT_FALSE(coordinator.HasActiveInteraction());
    EXPECT_FLOAT_EQ(ReadTransform(sceneWorld, entity).position.x, before.position.x);
}

} // namespace
} // namespace duct::editor
