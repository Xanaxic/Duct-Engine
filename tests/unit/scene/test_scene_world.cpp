#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"

#include <gtest/gtest.h>
#include <string>

using namespace duct;

TEST(SceneWorld, CreateEntityAddsSceneComponents) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto entity = sceneWorld.CreateEntity();
    ASSERT_TRUE(world.IsEntityValid(entity));
    ASSERT_TRUE(world.HasComponent<scene::Transform>(entity));
    ASSERT_TRUE(world.HasComponent<scene::LocalToWorld>(entity));
    ASSERT_TRUE(world.HasComponent<scene::TransformDirty>(entity));
    ASSERT_TRUE(world.GetComponent<scene::TransformDirty>(entity).Unwrap().get().value);
    ASSERT_TRUE(world.HasComponent<scene::SceneId>(entity));

    // A persistent identity is minted and resolvable through the remap.
    auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());
    ASSERT_FALSE(id.value().IsNull());
    ASSERT_TRUE(sceneWorld.FindBySceneId(id.value()) == entity);

    auto queueResult = world.GetSingleton<scene::TransformDirtyQueue>();
    ASSERT_TRUE(queueResult.IsOk());
    auto& queue = queueResult.Unwrap().get();
    ASSERT_EQ(queue.entities.size(), 1u);
    ASSERT_TRUE(queue.entities[0] == entity);
}

TEST(SceneWorld, CreateEntityMintsUniqueIds) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto a = sceneWorld.CreateEntity();
    auto b = sceneWorld.CreateEntity();
    ASSERT_TRUE(sceneWorld.GetSceneId(a).value() != sceneWorld.GetSceneId(b).value());
}

TEST(SceneWorld, CreateEntityWithIdRejectsNullAndDuplicate) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto nullRes = sceneWorld.CreateEntityWithId(core::SceneEntityId::Null());
    ASSERT_TRUE(nullRes.IsErr());

    core::SceneEntityId id{42, 99};
    auto first = sceneWorld.CreateEntityWithId(id);
    ASSERT_TRUE(first.IsOk());
    ASSERT_TRUE(sceneWorld.FindBySceneId(id) == first.Unwrap());

    auto dup = sceneWorld.CreateEntityWithId(id);
    ASSERT_TRUE(dup.IsErr());
}

TEST(SceneWorld, DestroyEntityRemovesFromIdIndex) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto entity = sceneWorld.CreateEntity();
    auto id = sceneWorld.GetSceneId(entity).value();
    ASSERT_TRUE(sceneWorld.DestroyEntity(entity).IsOk());
    ASSERT_FALSE(sceneWorld.FindBySceneId(id).has_value());
}

TEST(SceneWorld, StaleSceneIdIndexAfterDirectRemove) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto entity = sceneWorld.CreateEntity();
    auto id = sceneWorld.GetSceneId(entity).value();
    ASSERT_TRUE(world.RemoveComponent<scene::SceneId>(entity).IsOk());

    ASSERT_FALSE(sceneWorld.FindBySceneId(id).has_value());
    auto recreate = sceneWorld.CreateEntityWithId(id);
    ASSERT_TRUE(recreate.IsOk());
    ASSERT_TRUE(sceneWorld.FindBySceneId(id) == recreate.Unwrap());
}

TEST(SceneWorld, StaleSceneIdIndexAfterDirectMutation) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto entity = sceneWorld.CreateEntity();
    auto oldId = sceneWorld.GetSceneId(entity).value();
    auto& sceneId = world.GetComponent<scene::SceneId>(entity).Unwrap().get();
    sceneId.value = core::SceneEntityId{42, 99};

    ASSERT_FALSE(sceneWorld.FindBySceneId(oldId).has_value());
    auto recreate = sceneWorld.CreateEntityWithId(oldId);
    ASSERT_TRUE(recreate.IsOk());
    ASSERT_TRUE(sceneWorld.FindBySceneId(oldId) == recreate.Unwrap());
}

TEST(SceneWorld, SetParentAndGetParent) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();

    auto result = sceneWorld.SetParent(child, parent);
    ASSERT_TRUE(result.IsOk());

    auto gotParent = sceneWorld.GetParent(child);
    ASSERT_TRUE(gotParent.has_value());
    ASSERT_TRUE(gotParent.value() == parent);

    auto children = sceneWorld.GetChildren(parent);
    ASSERT_TRUE(children.size() == 1);
    ASSERT_TRUE(children[0] == child);
}

TEST(SceneWorld, ClearParent) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();

    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
    ASSERT_TRUE(sceneWorld.ClearParent(child).IsOk());

    auto gotParent = sceneWorld.GetParent(child);
    ASSERT_TRUE(!gotParent.has_value());

    auto children = sceneWorld.GetChildren(parent);
    ASSERT_TRUE(children.empty());
}

TEST(SceneWorld, ClearParentMarksChildDirty) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();

    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
    auto& dirty = world.GetComponent<scene::TransformDirty>(child).Unwrap().get();
    dirty.value = false;
    ASSERT_FALSE(dirty.value);

    ASSERT_TRUE(sceneWorld.ClearParent(child).IsOk());
    ASSERT_TRUE(world.HasComponent<scene::TransformDirty>(child));
    ASSERT_TRUE(world.GetComponent<scene::TransformDirty>(child).Unwrap().get().value);
}

TEST(SceneWorld, DirtyQueueDeduplicatesRepeatedMarks) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();

    auto& queue = world.GetSingleton<scene::TransformDirtyQueue>().Unwrap().get();
    queue.entities.clear();
    queue.queued.clear();

    auto& dirty = world.GetComponent<scene::TransformDirty>(child).Unwrap().get();
    dirty.value = false;

    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
    ASSERT_TRUE(sceneWorld.ClearParent(child).IsOk());

    ASSERT_EQ(queue.entities.size(), 1u);
    ASSERT_TRUE(queue.entities[0] == child);
    ASSERT_EQ(queue.queued.size(), 1u);
}

TEST(SceneWorld, SelfParentRejected) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity();
    auto result = sceneWorld.SetParent(e, e);
    ASSERT_TRUE(result.IsErr());
}

TEST(SceneWorld, AncestorCycleRejected) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto grandparent = sceneWorld.CreateEntity();
    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();

    ASSERT_TRUE(sceneWorld.SetParent(parent, grandparent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());

    // grandparent as child of child should fail
    auto result = sceneWorld.SetParent(grandparent, child);
    ASSERT_TRUE(result.IsErr());
}

TEST(SceneWorld, DestroyCascadesChildren) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());

    ASSERT_TRUE(sceneWorld.DestroyEntity(parent).IsOk());
    ASSERT_TRUE(!world.IsEntityValid(parent));
    ASSERT_TRUE(!world.IsEntityValid(child));
}

TEST(SceneWorld, DestroyRemovesChildFromParent) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());

    ASSERT_TRUE(sceneWorld.DestroyEntity(child).IsOk());
    ASSERT_TRUE(world.IsEntityValid(parent));
    ASSERT_TRUE(!world.IsEntityValid(child));

    auto children = sceneWorld.GetChildren(parent);
    ASSERT_TRUE(children.empty());
}

TEST(SceneWorld, SetNameAndGetName) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity();
    ASSERT_TRUE(sceneWorld.SetName(e, "TestEntity").IsOk());
    ASSERT_TRUE(sceneWorld.GetName(e) == "TestEntity");

    // Update name
    ASSERT_TRUE(sceneWorld.SetName(e, "Renamed").IsOk());
    ASSERT_TRUE(sceneWorld.GetName(e) == "Renamed");
}

TEST(SceneWorld, FindByName) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e1 = sceneWorld.CreateEntity();
    auto e2 = sceneWorld.CreateEntity();
    auto e3 = sceneWorld.CreateEntity();

    ASSERT_TRUE(sceneWorld.SetName(e1, "SharedName").IsOk());
    ASSERT_TRUE(sceneWorld.SetName(e2, "SharedName").IsOk());
    ASSERT_TRUE(sceneWorld.SetName(e3, "UniqueName").IsOk());

    auto matches = sceneWorld.FindByName("SharedName");
    ASSERT_TRUE(matches.size() == 2);

    auto unique = sceneWorld.FindByName("UniqueName");
    ASSERT_TRUE(unique.size() == 1);
    ASSERT_TRUE(unique[0] == e3);

    auto none = sceneWorld.FindByName("NonExistent");
    ASSERT_TRUE(none.empty());
}

TEST(SceneWorld, TagSetAndFind) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity();
    ASSERT_TRUE(sceneWorld.SetTag(e, "Player").IsOk());

    auto found = sceneWorld.FindByTag("Player");
    ASSERT_TRUE(found.has_value());
    ASSERT_TRUE(found.value() == e);
}

TEST(SceneWorld, TagDuplicateRejected) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e1 = sceneWorld.CreateEntity();
    auto e2 = sceneWorld.CreateEntity();

    ASSERT_TRUE(sceneWorld.SetTag(e1, "UniqueTag").IsOk());
    auto result = sceneWorld.SetTag(e2, "UniqueTag");
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError() == ErrorCode::AlreadyExists);
}

TEST(SceneWorld, StaleTagIndexAfterDirectRemove) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto oldEntity = sceneWorld.CreateEntity();
    auto newEntity = sceneWorld.CreateEntity();

    ASSERT_TRUE(sceneWorld.SetTag(oldEntity, "ReusableTag").IsOk());
    ASSERT_TRUE(world.RemoveComponent<scene::Tag>(oldEntity).IsOk());

    ASSERT_TRUE(!sceneWorld.FindByTag("ReusableTag").has_value());
    ASSERT_TRUE(sceneWorld.SetTag(newEntity, "ReusableTag").IsOk());

    auto found = sceneWorld.FindByTag("ReusableTag");
    ASSERT_TRUE(found.has_value());
    ASSERT_TRUE(found.value() == newEntity);
}

TEST(SceneWorld, StaleTagIndexAfterDirectMutation) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto oldEntity = sceneWorld.CreateEntity();
    auto newEntity = sceneWorld.CreateEntity();

    ASSERT_TRUE(sceneWorld.SetTag(oldEntity, "OriginalTag").IsOk());
    auto& tag = world.GetComponent<scene::Tag>(oldEntity).Unwrap().get();
    tag.value = "MutatedTag";

    ASSERT_TRUE(!sceneWorld.FindByTag("OriginalTag").has_value());
    ASSERT_TRUE(sceneWorld.SetTag(newEntity, "OriginalTag").IsOk());
}

TEST(SceneWorld, TagEmptyStringRemovesTag) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity();
    ASSERT_TRUE(sceneWorld.SetTag(e, "TempTag").IsOk());
    ASSERT_TRUE(sceneWorld.FindByTag("TempTag").has_value());

    ASSERT_TRUE(sceneWorld.SetTag(e, "").IsOk());
    ASSERT_TRUE(!sceneWorld.FindByTag("TempTag").has_value());
}

TEST(SceneWorld, RebuildIndicesDetectsDuplicates) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e1 = sceneWorld.CreateEntity();
    auto e2 = sceneWorld.CreateEntity();

    // Set tags through facade
    ASSERT_TRUE(sceneWorld.SetTag(e1, "TagA").IsOk());
    ASSERT_TRUE(sceneWorld.SetTag(e2, "TagB").IsOk());

    // Manually mutate Tag component to create duplicate
    auto& tagComp = world.GetComponent<scene::Tag>(e2).Unwrap().get();
    tagComp.value = "TagA";

    // RebuildIndices should detect the duplicate
    auto result = sceneWorld.RebuildIndices();
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError() == ErrorCode::AlreadyExists);
}

TEST(SceneWorld, InvalidHandleReturnsError) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto nullH = ecs::EntityHandle::Null();
    ASSERT_TRUE(sceneWorld.DestroyEntity(nullH).IsErr());
    ASSERT_TRUE(sceneWorld.SetParent(nullH, nullH).IsErr());
    ASSERT_TRUE(sceneWorld.SetName(nullH, "test").IsErr());
    ASSERT_TRUE(sceneWorld.SetTag(nullH, "test").IsErr());
}
