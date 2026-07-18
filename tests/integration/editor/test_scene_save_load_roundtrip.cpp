// Integration test for Batch B: reflected edit -> scene save -> reload persists.

#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/serialization/reflection_registry.h"

#include <gtest/gtest.h>

TEST(SceneSaveLoadRoundtrip, EditedTransformPersistsAcrossSaveLoad) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(duct::scene::Transform::RegisterReflection(reflection).IsOk());

    duct::ecs::World world1;
    duct::scene::SceneWorld scene1{world1};
    duct::scene::SceneSerializer serializer{typeRegistry};

    auto entity = scene1.CreateEntity().Unwrap();
    ASSERT_TRUE(scene1
                    .SetTransform(entity,
                                  duct::scene::Transform{
                                      .position = {3.0F, 4.0F, 5.0F},
                                      .rotation = {},
                                      .scale = {1.0F, 1.0F, 1.0F},
                                  })
                    .IsOk());

    auto bytes = serializer.Save(scene1);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    ASSERT_FALSE(bytes.Unwrap().empty());

    duct::ecs::World world2;
    duct::scene::SceneWorld scene2{world2};
    auto loadResult = serializer.Load(scene2, bytes.Unwrap());
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();

    ASSERT_EQ(scene2.GetSceneEntityCount(), 1u);
    auto sceneId = scene1.GetSceneId(entity);
    ASSERT_TRUE(sceneId.has_value());
    auto loadedEntity = scene2.FindBySceneId(*sceneId);
    ASSERT_TRUE(loadedEntity.has_value());

    auto loadedResult = world2.GetComponent<duct::scene::Transform>(*loadedEntity);
    ASSERT_TRUE(loadedResult.IsOk());
    const auto& loaded = loadedResult.Unwrap().get();
    EXPECT_FLOAT_EQ(loaded.position.x, 3.0F);
    EXPECT_FLOAT_EQ(loaded.position.y, 4.0F);
    EXPECT_FLOAT_EQ(loaded.position.z, 5.0F);
}
