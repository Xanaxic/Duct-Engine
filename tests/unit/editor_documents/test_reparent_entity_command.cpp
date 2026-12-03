#include "engine/ui/editor_documents/reparent_entity_command.h"

#include "engine/ecs/world.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"

#include <gtest/gtest.h>

#include <array>
#include <initializer_list>
#include <memory>
#include <optional>
#include <vector>

namespace {

using duct::ecs::EntityHandle;
using duct::editor_documents::ReparentEntityCommand;
using duct::editor_documents::SceneCommandContext;
using duct::editor_framework::CommandStack;

void ExpectChildren(const duct::scene::World& world, EntityHandle parent,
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
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;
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
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;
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
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;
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

TEST(ReparentEntityCommand, IndexedMoveUsesForestOrderAndRestoresBothSiblingLists) {
    duct::ecs::World world;
    duct::scene::World scene{world};
    SceneCommandContext context{scene};
    CommandStack stack;
    const auto first = scene.CreateEntity().Unwrap();
    const auto parent = scene.CreateEntity().Unwrap();
    const auto retained = scene.CreateEntity().Unwrap();
    const auto last = scene.CreateEntity().Unwrap();
    const auto child = scene.CreateEntity().Unwrap();
    const auto peer = scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.SetParent(child, parent).IsOk());
    ASSERT_TRUE(scene.SetParent(peer, parent).IsOk());
    const std::array selection{*scene.GetSceneId(last), *scene.GetSceneId(child),
                               *scene.GetSceneId(first)};
    auto command =
        duct::editor_documents::CreateReparentEntitiesCommand(scene, selection, std::nullopt, 1);
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();
    ASSERT_TRUE(stack.Execute(std::move(command).Unwrap(), context).IsOk());
    EXPECT_EQ(scene.GetRootEntities(), (std::vector{parent, first, child, last, retained}));
    ExpectChildren(scene, parent, {peer});

    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_EQ(scene.GetRootEntities(), (std::vector{first, parent, retained, last}));
    ExpectChildren(scene, parent, {child, peer});
    ASSERT_TRUE(stack.Redo(context).IsOk());
    EXPECT_EQ(scene.GetRootEntities(), (std::vector{parent, first, child, last, retained}));
}

TEST(ReparentEntityCommand, StaleDestinationFailsBeforeMutation) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;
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
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;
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
    duct::scene::World sceneWorld{world};
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());

    auto result = ReparentEntityCommand::Create(sceneWorld, sceneWorld.GetSceneId(child).value(),
                                                sceneWorld.GetSceneId(parent).value());

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(ReparentEntityCommand, LostTransformFailsBeforeHierarchyAndHistoryMutation) {
    duct::ecs::World ecs;
    duct::scene::World world{ecs};
    SceneCommandContext context{world};
    CommandStack stack;
    const auto beforeParent = world.CreateEntity().Unwrap();
    const auto afterParent = world.CreateEntity().Unwrap();
    const auto child = world.CreateEntity().Unwrap();
    ASSERT_TRUE(world.SetParent(child, beforeParent).IsOk());
    auto command = ReparentEntityCommand::Create(world, *world.GetSceneId(child),
                                                 world.GetSceneId(afterParent));
    ASSERT_TRUE(command.IsOk());
    ASSERT_TRUE(ecs.RemoveComponent<duct::scene::Transform>(child).IsOk());
    auto applied = stack.Execute(std::move(command).Unwrap(), context);
    ASSERT_TRUE(applied.IsErr());
    EXPECT_EQ(applied.GetError().Code(), duct::ErrorCode::ComponentRequired);
    EXPECT_EQ(world.GetParent(child), beforeParent);
    ExpectChildren(world, beforeParent, {child});
    ExpectChildren(world, afterParent, {});
    EXPECT_FALSE(stack.CanUndo());
}

class PreserveReparentWorld : public ::testing::TestWithParam<bool> {};
TEST_P(PreserveReparentWorld, KeepsWorldMatrixAndUndoRestoresLocal) {
    duct::ecs::World ecs;
    duct::scene::World world{ecs};
    SceneCommandContext context{world};
    CommandStack stack;
    const auto parent = world.CreateEntity().Unwrap();
    const auto child = world.CreateEntity().Unwrap();
    ASSERT_TRUE(world.SetTransform(parent, {.position = {10, 0, 0}, .scale = {2, 2, 2}}).IsOk());
    const bool clear = GetParam();
    const duct::scene::Transform before =
        clear ? duct::scene::Transform{.position = {-3, 0, 0}, .scale = {0.5F, 0.5F, 0.5F}}
              : duct::scene::Transform{.position = {4, 0, 0}};
    ASSERT_TRUE(world.SetTransform(child, before).IsOk());
    if (clear)
        ASSERT_TRUE(world.SetParent(child, parent).IsOk());
    duct::scene::ComputeWorldTransforms(ecs).OnUpdate();
    const auto beforeWorld = ecs.TryGetComponent<duct::scene::LocalToWorld>(child)->matrix;
    auto command = ReparentEntityCommand::Create(world, *world.GetSceneId(child),
                                                 clear ? std::nullopt : world.GetSceneId(parent));
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();
    ASSERT_TRUE(stack.Execute(std::move(command).Unwrap(), context).IsOk());
    const auto* after = ecs.TryGetComponent<duct::scene::Transform>(child);
    EXPECT_FLOAT_EQ(after->position.x, clear ? 4.0F : -3.0F);
    EXPECT_FLOAT_EQ(after->scale.x, clear ? 1.0F : 0.5F);
    duct::scene::ComputeWorldTransforms(ecs).OnUpdate();
    const auto afterWorld = ecs.TryGetComponent<duct::scene::LocalToWorld>(child)->matrix;
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
            EXPECT_NEAR(afterWorld.m[col][row], beforeWorld.m[col][row], 0.00001F);
    ASSERT_TRUE(stack.Undo(context).IsOk());
    after = ecs.TryGetComponent<duct::scene::Transform>(child);
    EXPECT_EQ(after->position, before.position);
    EXPECT_EQ(after->scale, before.scale);
    ASSERT_TRUE(stack.Redo(context).IsOk());
    EXPECT_FLOAT_EQ(ecs.TryGetComponent<duct::scene::Transform>(child)->position.x,
                    clear ? 4.0F : -3.0F);
}
INSTANTIATE_TEST_SUITE_P(SetAndClear, PreserveReparentWorld, ::testing::Bool());

TEST(ReparentEntityCommand, ShearedDestinationRejectsCreationBeforeAuthoredMutation) {
    duct::ecs::World ecs;
    duct::scene::World world{ecs};
    const auto parent = world.CreateEntity().Unwrap();
    const auto child = world.CreateEntity().Unwrap();
    const auto rotated = duct::math::Quat::FromAxisAngle({0, 0, 1}, 0.785398163F);
    ASSERT_TRUE(world.SetTransform(parent, {.rotation = rotated, .scale = {2, 1, 1}}).IsOk());
    auto command =
        ReparentEntityCommand::Create(world, *world.GetSceneId(child), world.GetSceneId(parent));
    ASSERT_TRUE(command.IsErr());
    EXPECT_EQ(command.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_FALSE(world.GetParent(child).has_value());
    EXPECT_TRUE(world.GetChildren(parent).empty());
    const auto* local = ecs.TryGetComponent<duct::scene::Transform>(child);
    EXPECT_EQ(local->position, duct::math::float3{});
    EXPECT_EQ(local->rotation, duct::math::Quat::Identity());
    EXPECT_EQ(local->scale, (duct::math::float3{1, 1, 1}));
}

} // namespace
