#include "engine/ui/editor_documents/reparent_entity_command.h"

#include "engine/ecs/world.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_document.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <initializer_list>
#include <memory>
#include <optional>

namespace {

using duct::ecs::EntityHandle;
using duct::editor_documents::ReparentEntityCommand;
using duct::editor_documents::SceneCommandContext;
using duct::editor_documents::SceneDocument;
using duct::editor_framework::EditorCommandStack;

void ExpectChildren(const duct::scene::SceneWorld& world, EntityHandle parent,
                    std::initializer_list<EntityHandle> expected) {
    const auto children = world.GetChildren(parent);
    ASSERT_EQ(children.size(), expected.size());
    std::size_t index = 0;
    for (const auto child : expected) {
        EXPECT_EQ(children[index], child);
        ++index;
    }
}

TEST(ReparentEntityCommand, UndoRedoRestoresParentAndSiblingOrder) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    EditorCommandStack stack;
    const auto oldParent = sceneWorld.CreateEntity().Unwrap();
    const auto newParent = sceneWorld.CreateEntity().Unwrap();
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto moved = sceneWorld.CreateEntity().Unwrap();
    const auto third = sceneWorld.CreateEntity().Unwrap();
    const auto destinationFirst = sceneWorld.CreateEntity().Unwrap();

    ASSERT_TRUE(sceneWorld.SetParent(first, oldParent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(moved, oldParent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(third, oldParent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(destinationFirst, newParent).IsOk());
    const auto movedId = sceneWorld.GetSceneId(moved).value();
    const auto newParentId = sceneWorld.GetSceneId(newParent).value();

    auto command = ReparentEntityCommand::Create(sceneWorld, movedId, newParentId);
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();
    ASSERT_TRUE(stack.Execute(std::move(command).Unwrap(), context).IsOk());
    ExpectChildren(sceneWorld, oldParent, {first, third});
    ExpectChildren(sceneWorld, newParent, {destinationFirst, moved});

    ASSERT_TRUE(stack.Undo(context).IsOk());
    ExpectChildren(sceneWorld, oldParent, {first, moved, third});
    ExpectChildren(sceneWorld, newParent, {destinationFirst});

    ASSERT_TRUE(stack.Redo(context).IsOk());
    ExpectChildren(sceneWorld, oldParent, {first, third});
    ExpectChildren(sceneWorld, newParent, {destinationFirst, moved});
}

TEST(ReparentEntityCommand, ClearParentUndoRestoresOriginalSiblingIndex) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    EditorCommandStack stack;
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto moved = sceneWorld.CreateEntity().Unwrap();
    const auto third = sceneWorld.CreateEntity().Unwrap();

    ASSERT_TRUE(sceneWorld.SetParent(first, parent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(moved, parent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(third, parent).IsOk());
    auto command = ReparentEntityCommand::Create(sceneWorld, sceneWorld.GetSceneId(moved).value(),
                                                 std::nullopt);
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();

    ASSERT_TRUE(stack.Execute(std::move(command).Unwrap(), context).IsOk());
    EXPECT_FALSE(sceneWorld.GetParent(moved).has_value());
    ExpectChildren(sceneWorld, parent, {first, third});

    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_EQ(sceneWorld.GetParent(moved), parent);
    ExpectChildren(sceneWorld, parent, {first, moved, third});

    ASSERT_TRUE(stack.Redo(context).IsOk());
    EXPECT_FALSE(sceneWorld.GetParent(moved).has_value());
    ExpectChildren(sceneWorld, parent, {first, third});
}

TEST(ReparentEntityCommand, CycleFailureLeavesWorldAndHistoryUnchanged) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    EditorCommandStack stack;
    const auto grandparent = sceneWorld.CreateEntity().Unwrap();
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(parent, grandparent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());

    auto command =
        ReparentEntityCommand::Create(sceneWorld, sceneWorld.GetSceneId(grandparent).value(),
                                      sceneWorld.GetSceneId(child).value());
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();
    auto result = stack.Execute(std::move(command).Unwrap(), context);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_FALSE(sceneWorld.GetParent(grandparent).has_value());
    EXPECT_EQ(sceneWorld.GetParent(parent), grandparent);
    EXPECT_EQ(sceneWorld.GetParent(child), parent);
    ExpectChildren(sceneWorld, grandparent, {parent});
    ExpectChildren(sceneWorld, parent, {child});
    EXPECT_FALSE(stack.CanUndo());
    EXPECT_FALSE(stack.IsDirty());
}

TEST(ReparentEntityCommand, StaleDestinationFailsBeforeMutation) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    EditorCommandStack stack;
    const auto oldParent = sceneWorld.CreateEntity().Unwrap();
    const auto destination = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, oldParent).IsOk());

    auto command = ReparentEntityCommand::Create(sceneWorld, sceneWorld.GetSceneId(child).value(),
                                                 sceneWorld.GetSceneId(destination).value());
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();
    ASSERT_TRUE(sceneWorld.DestroyEntity(destination).IsOk());
    auto result = stack.Execute(std::move(command).Unwrap(), context);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_EQ(sceneWorld.GetParent(child), oldParent);
    ExpectChildren(sceneWorld, oldParent, {child});
    EXPECT_FALSE(stack.CanUndo());
}

TEST(ReparentEntityCommand, StaleChildFailsWithoutMutatingDestinationOrHistory) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    EditorCommandStack stack;
    const auto oldParent = sceneWorld.CreateEntity().Unwrap();
    const auto destination = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, oldParent).IsOk());

    auto command = ReparentEntityCommand::Create(sceneWorld, sceneWorld.GetSceneId(child).value(),
                                                 sceneWorld.GetSceneId(destination).value());
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();
    ASSERT_TRUE(sceneWorld.DestroyEntity(child).IsOk());
    auto result = stack.Execute(std::move(command).Unwrap(), context);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    ExpectChildren(sceneWorld, oldParent, {});
    ExpectChildren(sceneWorld, destination, {});
    EXPECT_FALSE(stack.CanUndo());
}

TEST(ReparentEntityCommand, CreatingNoOpCommandReturnsExplicitError) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());

    auto result = ReparentEntityCommand::Create(sceneWorld, sceneWorld.GetSceneId(child).value(),
                                                sceneWorld.GetSceneId(parent).value());

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ReparentEntityCommand, SceneDocumentDirtyAndPersistenceFollowCommandHistory) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto reflection = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    duct::scene::SceneSerializer serializer{reflection.Types()};
    EditorCommandStack stack;
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    const auto savePath =
        std::filesystem::temp_directory_path() / "duct_test_reparent_command.ductscene";
    auto document =
        SceneDocument::Create("Scenes/Reparent.ductscene", savePath, sceneWorld, serializer, stack)
            .Unwrap();

    auto command = ReparentEntityCommand::Create(sceneWorld, sceneWorld.GetSceneId(child).value(),
                                                 sceneWorld.GetSceneId(parent).value());
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();
    ASSERT_TRUE(document->CommandStack()
                    .Execute(std::move(command).Unwrap(), document->CommandContext())
                    .IsOk());
    EXPECT_TRUE(document->IsDirty());
    ASSERT_TRUE(document->Save().IsOk());
    EXPECT_FALSE(document->IsDirty());

    const auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    duct::ecs::World loadedWorld;
    duct::scene::SceneWorld loadedScene{loadedWorld};
    ASSERT_TRUE(serializer.Load(loadedScene, bytes.Unwrap()).IsOk());
    const auto loadedChild = loadedScene.FindBySceneId(sceneWorld.GetSceneId(child).value());
    const auto loadedParent = loadedScene.FindBySceneId(sceneWorld.GetSceneId(parent).value());
    ASSERT_TRUE(loadedChild.has_value());
    ASSERT_TRUE(loadedParent.has_value());
    EXPECT_EQ(loadedScene.GetParent(*loadedChild), *loadedParent);

    std::error_code removeError;
    std::filesystem::remove(savePath, removeError);
    EXPECT_FALSE(removeError);
}

} // namespace
