#include "engine/ui/editor_framework/reflected_property_writeback.h"

#include "engine/camera/camera_component.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include <gtest/gtest.h>

#include <utility>

namespace {

TEST(ReflectedPropertyWriteback, WritesValueAndMarksTransformDirty) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto ctxResult = duct::editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(ctxResult.IsOk()) << ctxResult.GetError().Message();
    auto context = std::move(ctxResult).Unwrap();

    auto entity = sceneWorld.CreateEntity().Unwrap();
    auto view =
        context.Editors().GetInstance(world, entity, duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(view.IsOk() && view.Unwrap().IsPresent());

    auto transformDesc = context.Types().GetComponentType(duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(transformDesc.IsOk());
    const duct::core::PropertyInfo* positionProp = nullptr;
    for (const auto& prop : transformDesc.Unwrap().get().properties) {
        if (prop.name == "position") {
            positionProp = &prop;
        }
    }
    ASSERT_NE(positionProp, nullptr);

    duct::math::float3 newPosition{7.0F, 8.0F, 9.0F};
    auto wrote = duct::editor::WriteReflectedProperty(*positionProp, view.Unwrap().instance,
                                                      &newPosition, sceneWorld, entity,
                                                      duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(wrote.IsOk()) << wrote.GetError().Message();

    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    7.0F);
    EXPECT_TRUE(world.GetComponent<duct::scene::TransformDirty>(entity).Unwrap().get().value);
}

TEST(ReflectedPropertyWriteback, TransformScaleWriteAlsoMarksDirty) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto ctxResult = duct::editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(ctxResult.IsOk()) << ctxResult.GetError().Message();
    auto context = std::move(ctxResult).Unwrap();

    auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.MarkTransformDirty(entity).IsOk());
    world.GetComponent<duct::scene::TransformDirty>(entity).Unwrap().get().value = false;

    auto view =
        context.Editors().GetInstance(world, entity, duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(view.IsOk() && view.Unwrap().IsPresent());
    auto desc = context.Types().GetComponentType(duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(desc.IsOk());
    const duct::core::PropertyInfo* scaleProp = nullptr;
    for (const auto& prop : desc.Unwrap().get().properties) {
        if (prop.name == "scale") {
            scaleProp = &prop;
        }
    }
    ASSERT_NE(scaleProp, nullptr);

    duct::math::float3 newScale{2.0F, 2.0F, 2.0F};
    auto wrote = duct::editor::WriteReflectedProperty(*scaleProp, view.Unwrap().instance, &newScale,
                                                      sceneWorld, entity,
                                                      duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(wrote.IsOk()) << wrote.GetError().Message();
    EXPECT_TRUE(world.GetComponent<duct::scene::TransformDirty>(entity).Unwrap().get().value);
}

TEST(ReflectedPropertyWriteback, TransformWritePreflightFailureDoesNotMutateValue) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto ctxResult = duct::editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(ctxResult.IsOk()) << ctxResult.GetError().Message();
    auto context = std::move(ctxResult).Unwrap();

    auto entity = sceneWorld.CreateEntity().Unwrap();
    auto view =
        context.Editors().GetInstance(world, entity, duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(view.IsOk() && view.Unwrap().IsPresent());

    auto transformDesc = context.Types().GetComponentType(duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(transformDesc.IsOk());
    const duct::core::PropertyInfo* positionProp = nullptr;
    for (const auto& prop : transformDesc.Unwrap().get().properties) {
        if (prop.name == "position") {
            positionProp = &prop;
        }
    }
    ASSERT_NE(positionProp, nullptr);
    ASSERT_TRUE(world.RemoveComponent<duct::scene::TransformDirty>(entity).IsOk());

    const duct::math::float3 newPosition{7.0F, 8.0F, 9.0F};
    auto wrote = duct::editor::WriteReflectedProperty(*positionProp, view.Unwrap().instance,
                                                      &newPosition, sceneWorld, entity,
                                                      duct::scene::Transform::StaticTypeHash());

    ASSERT_TRUE(wrote.IsErr());
    EXPECT_EQ(wrote.GetError().Code(), duct::ErrorCode::ComponentRequired);
    EXPECT_FLOAT_EQ(world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x,
                    0.0F);
}

TEST(ReflectedPropertyWriteback, NonTransformWriteDoesNotMarkTransformDirty) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto ctxResult = duct::editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(ctxResult.IsOk()) << ctxResult.GetError().Message();
    auto context = std::move(ctxResult).Unwrap();

    auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.MarkTransformDirty(entity).IsOk());
    world.GetComponent<duct::scene::TransformDirty>(entity).Unwrap().get().value = false;

    auto camDesc =
        context.Types().GetComponentType(duct::camera::CameraComponent::StaticTypeHash());
    ASSERT_TRUE(camDesc.IsOk());
    const duct::core::PropertyInfo* fovProp = nullptr;
    for (const auto& prop : camDesc.Unwrap().get().properties) {
        if (prop.name == "fovY") {
            fovProp = &prop;
        }
    }
    ASSERT_NE(fovProp, nullptr);

    duct::camera::CameraComponent camera{};
    const float newFov = 1.2F;
    auto wrote =
        duct::editor::WriteReflectedProperty(*fovProp, &camera, &newFov, sceneWorld, entity,
                                             duct::camera::CameraComponent::StaticTypeHash());
    ASSERT_TRUE(wrote.IsOk()) << wrote.GetError().Message();
    EXPECT_FLOAT_EQ(camera.fovY, 1.2F);
    EXPECT_FALSE(world.GetComponent<duct::scene::TransformDirty>(entity).Unwrap().get().value);
}

} // namespace
