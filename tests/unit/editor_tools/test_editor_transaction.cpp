// Tests for Transaction.
//
// Coverage:
//   - Begin -> Preview (multiple) -> Commit(SetTransformCommand) -> undo restores before
//   - Begin -> Preview -> Cancel -> before restored, no command pushed
//   - Document close: active transaction must be cancelled before destroying document
//   - Begin when already active → Err

#include "engine/ui/editor_framework/editor_transaction.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"

#include <gtest/gtest.h>

#include "tests/shared/editor/scene_document_test_support.h"

#include <memory>
#include <type_traits>

namespace {

using namespace duct;
using namespace duct::editor_documents;
using namespace duct::editor_framework;

static_assert(!std::is_copy_constructible_v<duct::tests::StubSceneDocument>);
static_assert(!std::is_copy_assignable_v<duct::tests::StubSceneDocument>);
static_assert(!std::is_move_constructible_v<duct::tests::StubSceneDocument>);
static_assert(!std::is_move_assignable_v<duct::tests::StubSceneDocument>);

// ---- Helpers ---------------------------------------------------------------

class TransactionFixture : public ::testing::Test {
  protected:
    void SetUp() override {
        world_ = std::make_unique<ecs::World>();
        sceneWorld_ = std::make_unique<scene::World>(*world_);

        commandContext_ = std::make_unique<SceneCommandContext>(*sceneWorld_);
        document_ =
            std::make_unique<duct::tests::StubSceneDocument>(*commandContext_, commandStack_);

        // Create a test entity.
        auto entityResult = sceneWorld_->CreateEntity();
        ASSERT_TRUE(entityResult.IsOk());
        entity_ = entityResult.Unwrap();
        auto sceneIdOpt = sceneWorld_->GetSceneId(entity_);
        ASSERT_TRUE(sceneIdOpt.has_value());
        sceneId_ = *sceneIdOpt;
    }

    IDocument& Document() { return *document_; }
    ::duct::editor_framework::CommandStack& CommandStack() { return commandStack_; }
    scene::World& SceneWorld() { return *sceneWorld_; }
    ecs::World& World() { return *world_; }
    ecs::EntityHandle Entity() { return entity_; }
    core::SceneEntityId SceneId() { return sceneId_; }

    // Read the current Transform from the ECS world.
    scene::Transform CurrentTransform() {
        const auto* t = world_->TryGetComponent<scene::Transform>(entity_);
        if (t == nullptr) {
            return {};
        }
        return *t;
    }

  private:
    std::unique_ptr<ecs::World> world_;
    std::unique_ptr<scene::World> sceneWorld_;
    std::unique_ptr<SceneCommandContext> commandContext_;
    ::duct::editor_framework::CommandStack commandStack_{};
    std::unique_ptr<IDocument> document_;
    ecs::EntityHandle entity_{};
    core::SceneEntityId sceneId_{};
};

// ---- A trivial preview mutation that writes a transform directly -----------

class DirectTransformMutation final : public IPreviewMutation {
  public:
    DirectTransformMutation(scene::World& world, ecs::EntityHandle entity, scene::Transform before,
                            scene::Transform preview)
        : world_(&world), entity_(entity), before_(before), preview_(preview) {}

    [[nodiscard]] auto Apply() -> Result<void> override {
        return world_->SetTransform(entity_, preview_);
    }
    [[nodiscard]] auto Revert() -> Result<void> override {
        return world_->SetTransform(entity_, before_);
    }

  private:
    scene::World* world_;
    ecs::EntityHandle entity_;
    scene::Transform before_;
    scene::Transform preview_;
};

// ---- Tests -----------------------------------------------------------------

// Begin -> Preview multiple -> Commit -> undo restores before.
TEST_F(TransactionFixture, CommitPushesCommandAndUndoRestoresBefore) {
    scene::Transform before = CurrentTransform(); // {0,0,0}

    Transaction tx;
    auto beginResult = tx.Begin(Document(), {"Transform Entity"});
    ASSERT_TRUE(beginResult.IsOk()) << beginResult.GetError().Message();
    EXPECT_TRUE(tx.IsActive());

    // Simulate multiple drag-frame previews.
    scene::Transform mid;
    mid.position = {3.0F, 0.0F, 0.0F};
    auto previewResult1 =
        tx.Preview(std::make_unique<DirectTransformMutation>(SceneWorld(), Entity(), before, mid));
    ASSERT_TRUE(previewResult1.IsOk());
    EXPECT_FLOAT_EQ(CurrentTransform().position.x, 3.0F);

    scene::Transform after;
    after.position = {7.0F, 0.0F, 0.0F};
    auto previewResult2 = tx.Preview(
        std::make_unique<DirectTransformMutation>(SceneWorld(), Entity(), before, after));
    ASSERT_TRUE(previewResult2.IsOk());
    // Second Preview auto-reverted the first, then applied after.
    EXPECT_FLOAT_EQ(CurrentTransform().position.x, 7.0F);

    // Commit: revert preview (back to before) then push SetTransformCommand (Apply → after).
    auto cmd = std::make_unique<SetTransformCommand>(SceneId(), before, after);
    auto commitResult = tx.Commit(std::move(cmd));
    ASSERT_TRUE(commitResult.IsOk()) << commitResult.GetError().Message();
    EXPECT_FALSE(tx.IsActive());

    // After commit, transform should be 'after'.
    EXPECT_FLOAT_EQ(CurrentTransform().position.x, 7.0F);

    // Undo should restore 'before'.
    auto undoResult = CommandStack().Undo(Document().CommandContext());
    ASSERT_TRUE(undoResult.IsOk()) << undoResult.GetError().Message();
    EXPECT_FLOAT_EQ(CurrentTransform().position.x, 0.0F);
}

// Begin -> Preview -> Cancel -> before restored, no command pushed.
TEST_F(TransactionFixture, CancelRestoresBeforeAndNoPush) {
    scene::Transform before = CurrentTransform();

    Transaction tx;
    (void)tx.Begin(Document(), {"Transform Entity"});

    scene::Transform preview;
    preview.position = {42.0F, 0.0F, 0.0F};

    (void)tx.Preview(
        std::make_unique<DirectTransformMutation>(SceneWorld(), Entity(), before, preview));
    EXPECT_FLOAT_EQ(CurrentTransform().position.x, 42.0F);

    auto cancelResult = tx.Cancel();
    ASSERT_TRUE(cancelResult.IsOk()) << cancelResult.GetError().Message();
    EXPECT_FALSE(tx.IsActive());

    // Preview reverted — back to before.
    EXPECT_FLOAT_EQ(CurrentTransform().position.x, 0.0F);

    // No command was pushed.
    EXPECT_FALSE(CommandStack().CanUndo());
}

// Begin when already active → Err.
TEST_F(TransactionFixture, BeginWhileActiveReturnsErr) {
    Transaction tx;
    (void)tx.Begin(Document(), {"T1"});
    ASSERT_TRUE(tx.IsActive());

    auto result = tx.Begin(Document(), {"T2"});
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);

    // Still in original transaction — cancel cleanly.
    (void)tx.Cancel();
}

// Document close: Cancel must be called before the document is destroyed.
// This test verifies Cancel works when called explicitly before document goes away.
TEST_F(TransactionFixture, DocumentCloseRequiresCancel) {
    scene::Transform before = CurrentTransform();

    Transaction tx;
    (void)tx.Begin(Document(), {"Pending"});

    scene::Transform preview;
    preview.position = {55.0F, 0.0F, 0.0F};
    (void)tx.Preview(
        std::make_unique<DirectTransformMutation>(SceneWorld(), Entity(), before, preview));

    EXPECT_FLOAT_EQ(CurrentTransform().position.x, 55.0F);
    EXPECT_TRUE(tx.IsActive());

    // Simulate document close: Cancel() before destroying.
    auto cancelResult = tx.Cancel();
    ASSERT_TRUE(cancelResult.IsOk()) << cancelResult.GetError().Message();
    EXPECT_FALSE(tx.IsActive());
    EXPECT_FLOAT_EQ(CurrentTransform().position.x, 0.0F);
}

// Preview without Begin → Err.
TEST_F(TransactionFixture, PreviewWithoutBeginReturnsErr) {
    Transaction tx;
    ASSERT_FALSE(tx.IsActive());

    scene::Transform dummy;
    auto result =
        tx.Preview(std::make_unique<DirectTransformMutation>(SceneWorld(), Entity(), dummy, dummy));
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

// Cancel without Begin → Err.
TEST_F(TransactionFixture, CancelWithoutBeginReturnsErr) {
    Transaction tx;
    auto result = tx.Cancel();
    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST_F(TransactionFixture, PreviewAndRollbackAdvanceEditSequenceWithoutUndoEntries) {
    Transaction tx;
    const auto before = CurrentTransform();
    auto after = before;
    after.position.x = 5;
    ASSERT_TRUE(tx.Begin(Document(), {"Transform Entity"}).IsOk());
    EXPECT_EQ(CommandStack().EditSequence(), 0U);
    ASSERT_TRUE(
        tx.Preview(std::make_unique<DirectTransformMutation>(SceneWorld(), Entity(), before, after))
            .IsOk());
    EXPECT_EQ(CommandStack().EditSequence(), 1U);
    after.position.x = 9;
    ASSERT_TRUE(
        tx.Preview(std::make_unique<DirectTransformMutation>(SceneWorld(), Entity(), before, after))
            .IsOk());
    EXPECT_EQ(CommandStack().EditSequence(), 3U);
    EXPECT_FALSE(CommandStack().CanUndo());
    ASSERT_TRUE(tx.Cancel().IsOk());
    EXPECT_FLOAT_EQ(CurrentTransform().position.x, before.position.x);
    EXPECT_EQ(CommandStack().EditSequence(), 4U);
    ASSERT_TRUE(tx.Begin(Document(), {"Transform Entity"}).IsOk());
    ASSERT_TRUE(
        tx.Preview(std::make_unique<DirectTransformMutation>(SceneWorld(), Entity(), before, after))
            .IsOk());
    ASSERT_TRUE(tx.Commit(std::make_unique<SetTransformCommand>(SceneId(), before, after)).IsOk());
    EXPECT_EQ(CommandStack().EditSequence(), 7U);
    EXPECT_FLOAT_EQ(CurrentTransform().position.x, 9);
}

class PartialTransformMutation final : public IPreviewMutation {
  public:
    PartialTransformMutation(scene::World& world, ecs::EntityHandle entity, bool failApply)
        : world_(world), entity_(entity), failApply_(failApply) {}
    auto Apply() -> Result<void> override {
        scene::Transform transform;
        transform.position.x = 17;
        auto written = world_.SetTransform(entity_, transform);
        if (written.IsErr())
            return written;
        if (failApply_)
            return Result<void>::Err(ErrorCode::InvalidData, "preview failed after write",
                                     ErrorSubsystem::Editor);
        return Result<void>::Ok();
    }
    auto Revert() -> Result<void> override {
        scene::Transform transform;
        transform.position.x = 3;
        auto written = world_.SetTransform(entity_, transform);
        if (written.IsErr())
            return written;
        return Result<void>::Err(ErrorCode::InvalidData, "rollback left changes",
                                 ErrorSubsystem::Editor);
    }

  private:
    scene::World& world_;
    ecs::EntityHandle entity_;
    bool failApply_;
};

TEST_F(TransactionFixture, FailedPreviewWithResidualChangeAdvancesEditSequence) {
    Transaction tx;
    ASSERT_TRUE(tx.Begin(Document(), {"Transform Entity"}).IsOk());
    EXPECT_TRUE(tx.Preview(std::make_unique<PartialTransformMutation>(SceneWorld(), Entity(), true))
                    .IsErr());
    EXPECT_FLOAT_EQ(CurrentTransform().position.x, 17);
    EXPECT_EQ(CommandStack().EditSequence(), 1U);
    ASSERT_TRUE(tx.Cancel().IsOk());
    EXPECT_EQ(CommandStack().EditSequence(), 1U);
}

TEST_F(TransactionFixture, FailedPreviewRollbackWithResidualChangeAdvancesEditSequence) {
    Transaction tx;
    ASSERT_TRUE(tx.Begin(Document(), {"Transform Entity"}).IsOk());
    ASSERT_TRUE(
        tx.Preview(std::make_unique<PartialTransformMutation>(SceneWorld(), Entity(), false))
            .IsOk());
    EXPECT_TRUE(tx.Cancel().IsErr());
    EXPECT_FLOAT_EQ(CurrentTransform().position.x, 3);
    EXPECT_EQ(CommandStack().EditSequence(), 2U);
    EXPECT_FALSE(tx.IsActive());
}

} // namespace
