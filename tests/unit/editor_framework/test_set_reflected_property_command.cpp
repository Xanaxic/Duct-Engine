#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_framework/set_reflected_property_command.h"

#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"

#include <gtest/gtest.h>

#include <memory>
#include <string_view>
#include <utility>

namespace {

[[nodiscard]] auto FindTransformProperty(
    const duct::editor_framework::EditorReflectionContext& context, std::string_view name)
    -> const duct::core::PropertyInfo* {
    auto desc = context.Types().GetComponentType(duct::scene::Transform::StaticTypeHash());
    if (desc.IsErr()) {
        return nullptr;
    }
    for (const auto& prop : desc.Unwrap().get().properties) {
        if (prop.name == name) {
            return &prop;
        }
    }
    return nullptr;
}

TEST(SetReflectedPropertyCommand, ExecuteUndoRedoRoundTripsTransformBytes) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto context = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());

    const auto* positionProp = FindTransformProperty(context, "position");
    ASSERT_NE(positionProp, nullptr);

    duct::editor_framework::EditorCommandStack stack;
    const duct::math::float3 newPosition{3.0F, 4.0F, 5.0F};
    auto command = duct::editor_framework::SetReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &newPosition);
    ASSERT_TRUE(command.IsOk()) << command.GetMessage();

    ASSERT_TRUE(stack.Execute(std::move(command).Unwrap(), sceneWorld).IsOk());
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    3.0F);
    EXPECT_TRUE(world.GetComponent<duct::scene::TransformDirty>(entity).Unwrap().get().value);

    ASSERT_TRUE(stack.Undo(sceneWorld).IsOk());
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    0.0F);

    ASSERT_TRUE(stack.Redo(sceneWorld).IsOk());
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    3.0F);
}

TEST(SetReflectedPropertyCommand, MergePreservesInitialOldValueForUndo) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto context = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());

    const auto* positionProp = FindTransformProperty(context, "position");
    ASSERT_NE(positionProp, nullptr);

    duct::editor_framework::EditorCommandStack stack;
    const duct::math::float3 firstPosition{1.0F, 0.0F, 0.0F};
    auto first = duct::editor_framework::SetReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &firstPosition);
    ASSERT_TRUE(first.IsOk()) << first.GetMessage();
    ASSERT_TRUE(stack.Execute(std::move(first).Unwrap(), sceneWorld).IsOk());

    const duct::math::float3 secondPosition{2.0F, 0.0F, 0.0F};
    auto second = duct::editor_framework::SetReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &secondPosition);
    ASSERT_TRUE(second.IsOk()) << second.GetMessage();
    ASSERT_TRUE(stack.Execute(std::move(second).Unwrap(), sceneWorld).IsOk());
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    2.0F);

    ASSERT_TRUE(stack.Undo(sceneWorld).IsOk());
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    0.0F);
    EXPECT_FALSE(stack.CanUndo());
}

TEST(SetReflectedPropertyCommand, ApplyReturnsErrWhenSceneEntityIdCannotResolve) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto context = duct::editor_framework::EditorReflectionContext::Create().Unwrap();
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto sceneId = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());

    const auto* positionProp = FindTransformProperty(context, "position");
    ASSERT_NE(positionProp, nullptr);

    const duct::math::float3 newPosition{6.0F, 0.0F, 0.0F};
    auto command = duct::editor_framework::SetReflectedPropertyCommand::Create(
        sceneWorld, context.Editors(), sceneId.value(), duct::scene::Transform::StaticTypeHash(),
        *positionProp, &newPosition);
    ASSERT_TRUE(command.IsOk()) << command.GetMessage();
    ASSERT_TRUE(sceneWorld.DestroyEntity(entity).IsOk());

    auto applied = command.Unwrap()->Apply(sceneWorld);
    ASSERT_TRUE(applied.IsErr());
    EXPECT_EQ(applied.GetError(), duct::ErrorCode::EntityNotFound);
}

} // namespace
