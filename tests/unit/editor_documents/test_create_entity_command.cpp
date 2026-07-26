#include "engine/ui/editor_documents/create_entity_command.h"

#include "engine/ecs/world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_document.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace {

using duct::editor_documents::CreateEntityCommand;
using duct::editor_documents::SceneCommandContext;
using duct::editor_documents::SceneDocument;
using duct::editor_documents::SetTransformCommand;
using duct::editor_framework::EditorCommandStack;

TEST(CreateEntityCommand, ExecuteUndoRedoPreservesPersistentIdentity) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    EditorCommandStack stack;

    auto command = std::make_unique<CreateEntityCommand>(std::nullopt, "Created");
    const auto entityId = command->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(command), context).IsOk());

    const auto firstHandle = sceneWorld.FindBySceneId(entityId);
    ASSERT_TRUE(firstHandle.has_value());
    EXPECT_EQ(sceneWorld.GetName(*firstHandle), "Created");

    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(entityId).has_value());

    ASSERT_TRUE(stack.Redo(context).IsOk());
    const auto redoHandle = sceneWorld.FindBySceneId(entityId);
    ASSERT_TRUE(redoHandle.has_value());
    EXPECT_EQ(sceneWorld.GetSceneId(*redoHandle), entityId);
    EXPECT_EQ(sceneWorld.GetName(*redoHandle), "Created");
}

TEST(CreateEntityCommand, UndoRedoComposesWithSetTransformCommand) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    EditorCommandStack stack;

    auto create = std::make_unique<CreateEntityCommand>();
    const auto entityId = create->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(create), context).IsOk());

    duct::scene::Transform before;
    duct::scene::Transform after;
    after.position = duct::math::float3{3.0F, 4.0F, 5.0F};
    ASSERT_TRUE(
        stack.Execute(std::make_unique<SetTransformCommand>(entityId, before, after), context)
            .IsOk());

    ASSERT_TRUE(stack.Undo(context).IsOk());
    auto entity = sceneWorld.FindBySceneId(entityId);
    ASSERT_TRUE(entity.has_value());
    auto undoneResult = world.GetComponent<duct::scene::Transform>(*entity);
    ASSERT_TRUE(undoneResult.IsOk());
    const auto& undone = undoneResult.Unwrap().get();
    EXPECT_FLOAT_EQ(undone.position.x, 0.0F);

    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(entityId).has_value());

    ASSERT_TRUE(stack.Redo(context).IsOk());
    ASSERT_TRUE(stack.Redo(context).IsOk());
    entity = sceneWorld.FindBySceneId(entityId);
    ASSERT_TRUE(entity.has_value());
    auto redoneResult = world.GetComponent<duct::scene::Transform>(*entity);
    ASSERT_TRUE(redoneResult.IsOk());
    const auto& redone = redoneResult.Unwrap().get();
    EXPECT_FLOAT_EQ(redone.position.x, 3.0F);
    EXPECT_FLOAT_EQ(redone.position.y, 4.0F);
    EXPECT_FLOAT_EQ(redone.position.z, 5.0F);
}

TEST(CreateEntityCommand, ParentAndNameSurviveUndoRedo) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    EditorCommandStack stack;
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto parentId = sceneWorld.GetSceneId(parent).value();

    auto command = std::make_unique<CreateEntityCommand>(parentId, "Child");
    const auto childId = command->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(command), context).IsOk());
    auto child = sceneWorld.FindBySceneId(childId);
    ASSERT_TRUE(child.has_value());
    EXPECT_EQ(sceneWorld.GetParent(*child), parent);
    EXPECT_EQ(sceneWorld.GetName(*child), "Child");

    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(childId).has_value());
    EXPECT_TRUE(sceneWorld.GetChildren(parent).empty());

    ASSERT_TRUE(stack.Redo(context).IsOk());
    child = sceneWorld.FindBySceneId(childId);
    ASSERT_TRUE(child.has_value());
    EXPECT_EQ(sceneWorld.GetParent(*child), parent);
    EXPECT_EQ(sceneWorld.GetName(*child), "Child");
}

TEST(CreateEntityCommand, MissingParentFailsWithoutLeakingEntityOrHistory) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    EditorCommandStack stack;

    const auto missingParent = duct::core::GenerateSceneEntityIdV4();
    auto command = std::make_unique<CreateEntityCommand>(missingParent, "Orphan");
    const auto entityId = command->EntityId();
    auto result = stack.Execute(std::move(command), context);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_EQ(sceneWorld.GetSceneEntityCount(), 0U);
    EXPECT_FALSE(sceneWorld.FindBySceneId(entityId).has_value());
    EXPECT_FALSE(stack.CanUndo());
    EXPECT_FALSE(stack.IsDirty());
}

TEST(CreateEntityCommand, MissingCreatedEntityMakesUndoFailWithoutAdvancingHistory) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    EditorCommandStack stack;

    auto command = std::make_unique<CreateEntityCommand>();
    const auto entityId = command->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(command), context).IsOk());
    const auto entity = sceneWorld.FindBySceneId(entityId);
    ASSERT_TRUE(entity.has_value());
    ASSERT_TRUE(sceneWorld.DestroyEntity(*entity).IsOk());

    auto result = stack.Undo(context);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_TRUE(stack.CanUndo());
    EXPECT_TRUE(stack.IsDirty());
}

TEST(CreateEntityCommand, IdentityCollisionFailsWithoutMutatingCommandHistory) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    EditorCommandStack stack;

    auto command = std::make_unique<CreateEntityCommand>();
    const auto entityId = command->EntityId();
    ASSERT_TRUE(sceneWorld.CreateEntityWithId(entityId).IsOk());

    auto result = stack.Execute(std::move(command), context);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(sceneWorld.GetSceneEntityCount(), 1U);
    EXPECT_FALSE(stack.CanUndo());
    EXPECT_FALSE(stack.IsDirty());
}

TEST(CreateEntityCommand, SceneDocumentDirtyAndPersistenceFollowCommandHistory) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto reflection = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    duct::scene::SceneSerializer serializer{reflection.Types()};
    EditorCommandStack stack;
    const auto savePath =
        std::filesystem::temp_directory_path() / "duct_test_create_entity_command.ductscene";
    auto document =
        SceneDocument::Create("Scenes/Command.ductscene", savePath, sceneWorld, serializer, stack)
            .Unwrap();

    auto command = std::make_unique<CreateEntityCommand>(std::nullopt, "Persistent");
    const auto entityId = command->EntityId();
    ASSERT_TRUE(
        document->CommandStack().Execute(std::move(command), document->CommandContext()).IsOk());
    EXPECT_TRUE(document->IsDirty());

    ASSERT_TRUE(document->Save().IsOk());
    EXPECT_FALSE(document->IsDirty());

    duct::ecs::World loadedWorld;
    duct::scene::SceneWorld loadedScene{loadedWorld};
    const auto bytes = serializer.Save(sceneWorld);
    ASSERT_TRUE(bytes.IsOk());
    ASSERT_TRUE(serializer.Load(loadedScene, bytes.Unwrap()).IsOk());
    const auto loaded = loadedScene.FindBySceneId(entityId);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loadedScene.GetName(*loaded), "Persistent");

    std::error_code removeError;
    std::filesystem::remove(savePath, removeError);
    EXPECT_FALSE(removeError);
}

} // namespace
