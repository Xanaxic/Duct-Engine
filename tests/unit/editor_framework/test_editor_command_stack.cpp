#include "engine/ui/editor_framework/editor_command.h"
#include "engine/ui/editor_framework/editor_command_stack.h"

#include "engine/core/error/error_code.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_world.h"

#include <gtest/gtest.h>

#include <memory>
#include <string_view>

namespace {

class AddValueCommand final : public duct::editor_framework::IEditorCommand {
  public:
    AddValueCommand(int& value, int delta, bool shouldFail = false)
        : value_(value), delta_(delta), shouldFail_(shouldFail) {}

    auto Apply(duct::scene::SceneWorld&) -> duct::Result<void> override {
        if (shouldFail_) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "apply failed");
        }
        value_ += delta_;
        applied_ = true;
        return duct::Result<void>::Ok();
    }

    auto Revert(duct::scene::SceneWorld&) -> duct::Result<void> override {
        if (!applied_) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "not applied");
        }
        value_ -= delta_;
        applied_ = false;
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto Label() const -> std::string_view override { return "AddValue"; }

  private:
    int& value_;
    int delta_ = 0;
    bool shouldFail_ = false;
    bool applied_ = false;
};

class MergeSetValueCommand final : public duct::editor_framework::IEditorCommand {
  public:
    MergeSetValueCommand(int& value, int key, int newValue)
        : value_(value), key_(key), oldValue_(value), newValue_(newValue) {}

    auto Apply(duct::scene::SceneWorld&) -> duct::Result<void> override {
        value_ = newValue_;
        return duct::Result<void>::Ok();
    }

    auto Revert(duct::scene::SceneWorld&) -> duct::Result<void> override {
        value_ = oldValue_;
        return duct::Result<void>::Ok();
    }

    auto MergeWith(const IEditorCommand& other) -> bool override {
        const auto* rhs = dynamic_cast<const MergeSetValueCommand*>(&other);
        if (rhs == nullptr || rhs->key_ != key_) {
            return false;
        }
        newValue_ = rhs->newValue_;
        return true;
    }

    [[nodiscard]] auto Label() const -> std::string_view override { return "MergeSetValue"; }

  private:
    int& value_;
    int key_ = 0;
    int oldValue_ = 0;
    int newValue_ = 0;
};

TEST(EditorCommandStack, ExecuteUndoRedoAndSavePointDirtyState) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::editor_framework::EditorCommandStack stack;
    int value = 0;

    EXPECT_FALSE(stack.IsDirty());

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), sceneWorld).IsOk());
    EXPECT_EQ(value, 1);
    EXPECT_TRUE(stack.CanUndo());
    EXPECT_FALSE(stack.CanRedo());
    EXPECT_TRUE(stack.IsDirty());

    stack.MarkSavePoint();
    EXPECT_FALSE(stack.IsDirty());

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 2), sceneWorld).IsOk());
    EXPECT_EQ(value, 3);
    EXPECT_TRUE(stack.IsDirty());

    ASSERT_TRUE(stack.Undo(sceneWorld).IsOk());
    EXPECT_EQ(value, 1);
    EXPECT_FALSE(stack.IsDirty());

    ASSERT_TRUE(stack.Redo(sceneWorld).IsOk());
    EXPECT_EQ(value, 3);
    EXPECT_TRUE(stack.IsDirty());
}

TEST(EditorCommandStack, ExecuteFailureDoesNotMutateStack) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::editor_framework::EditorCommandStack stack;
    int value = 0;

    auto result = stack.Execute(std::make_unique<AddValueCommand>(value, 1, true), sceneWorld);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(value, 0);
    EXPECT_FALSE(stack.CanUndo());
    EXPECT_FALSE(stack.IsDirty());
}

TEST(EditorCommandStack, ExecuteAfterUndoClearsRedo) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::editor_framework::EditorCommandStack stack;
    int value = 0;

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 1), sceneWorld).IsOk());
    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 2), sceneWorld).IsOk());
    ASSERT_TRUE(stack.Undo(sceneWorld).IsOk());
    ASSERT_EQ(value, 1);
    ASSERT_TRUE(stack.CanRedo());

    ASSERT_TRUE(stack.Execute(std::make_unique<AddValueCommand>(value, 4), sceneWorld).IsOk());
    EXPECT_EQ(value, 5);
    EXPECT_FALSE(stack.CanRedo());
}

TEST(EditorCommandStack, MergedCommandKeepsSingleUndoStep) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::editor_framework::EditorCommandStack stack;
    const duct::editor_framework::EditorCommandMergeKey dragGesture{.gestureId = 42};
    int value = 0;

    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 7, 1), sceneWorld, dragGesture)
            .IsOk());
    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 7, 2), sceneWorld, dragGesture)
            .IsOk());
    EXPECT_EQ(value, 2);

    ASSERT_TRUE(stack.Undo(sceneWorld).IsOk());
    EXPECT_EQ(value, 0);
    EXPECT_FALSE(stack.CanUndo());
}

TEST(EditorCommandStack, SamePropertyDifferentGesturesDoNotMerge) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::editor_framework::EditorCommandStack stack;
    int value = 0;

    ASSERT_TRUE(stack
                    .Execute(std::make_unique<MergeSetValueCommand>(value, 7, 1), sceneWorld,
                             duct::editor_framework::EditorCommandMergeKey{.gestureId = 101})
                    .IsOk());
    ASSERT_TRUE(stack
                    .Execute(std::make_unique<MergeSetValueCommand>(value, 7, 2), sceneWorld,
                             duct::editor_framework::EditorCommandMergeKey{.gestureId = 102})
                    .IsOk());
    EXPECT_EQ(value, 2);

    ASSERT_TRUE(stack.Undo(sceneWorld).IsOk());
    EXPECT_EQ(value, 1);
    ASSERT_TRUE(stack.Undo(sceneWorld).IsOk());
    EXPECT_EQ(value, 0);
}

TEST(EditorCommandStack, DiscreteCheckboxStyleEditsDoNotMergeWithoutGestureKey) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::editor_framework::EditorCommandStack stack;
    int checked = 0;

    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(checked, 1, 1), sceneWorld).IsOk());
    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(checked, 1, 0), sceneWorld).IsOk());
    EXPECT_EQ(checked, 0);

    ASSERT_TRUE(stack.Undo(sceneWorld).IsOk());
    EXPECT_EQ(checked, 1);
    ASSERT_TRUE(stack.Undo(sceneWorld).IsOk());
    EXPECT_EQ(checked, 0);
}

TEST(EditorCommandStack, UndoBackToSavePointAfterGestureMergeClearsDirty) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    duct::editor_framework::EditorCommandStack stack;
    const duct::editor_framework::EditorCommandMergeKey dragGesture{.gestureId = 9001};
    int value = 0;

    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 1, 1), sceneWorld).IsOk());
    stack.MarkSavePoint();
    ASSERT_FALSE(stack.IsDirty());

    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 1, 2), sceneWorld, dragGesture)
            .IsOk());
    ASSERT_TRUE(
        stack.Execute(std::make_unique<MergeSetValueCommand>(value, 1, 3), sceneWorld, dragGesture)
            .IsOk());
    EXPECT_TRUE(stack.IsDirty());

    ASSERT_TRUE(stack.Undo(sceneWorld).IsOk());
    EXPECT_EQ(value, 1);
    EXPECT_FALSE(stack.IsDirty());
}

} // namespace
