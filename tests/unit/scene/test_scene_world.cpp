#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"

#include <array>
#include <gtest/gtest.h>
#include <string>

using namespace duct;

TEST(SceneWorld, GroupsValidateMembershipAndRemoveStaleReferences) {
    ecs::World storage;
    scene::World world(storage);
    const auto a = world.CreateEntity().Unwrap();
    const auto b = world.CreateEntity().Unwrap();
    const auto aId = *world.GetSceneId(a);
    const auto bId = *world.GetSceneId(b);
    const auto defaultId = scene::kDefaultSceneLayerId;
    ASSERT_EQ(world.GetLayers().size(), 1U);
    EXPECT_EQ(world.GetLayers().front().name, "Default");
    EXPECT_EQ(world.GetLayers().front().id, defaultId);
    EXPECT_EQ(world.GetEntityLayer(aId), defaultId);
    EXPECT_TRUE(world.RemoveLayer(defaultId).IsErr());
    EXPECT_TRUE(world.RenameLayer(defaultId, "Root").IsErr());
    EXPECT_TRUE(world.CreateLayer(" \t", {}).IsErr());

    const auto stage = world.CreateLayer("Stage", {4, 5, 6}).Unwrap();
    ASSERT_TRUE(world.RenameLayer(stage, "Lighting").IsOk());
    ASSERT_TRUE(world.SetLayerColor(stage, {13, 14, 15}).IsOk());
    ASSERT_TRUE(world.SetLayerFlags(stage, true, false).IsOk());
    ASSERT_TRUE(world.SetEntityLayer(aId, stage).IsOk());
    ASSERT_TRUE(world.SetEntityLayer(bId, stage).IsOk());
    EXPECT_TRUE(world.SetEntityLayer(aId, scene::GenerateSceneLayerIdV4()).IsErr());
    EXPECT_EQ(world.GetEntityLayer(aId), stage);

    const std::array initial{bId, aId, bId};
    const auto set = world.CreateSelectionSet("Actors", initial).Unwrap();
    ASSERT_TRUE(world.RenameSelectionSet(set, "All Actors").IsOk());
    EXPECT_EQ(world.FindSelectionSet(set)->members, (std::vector{bId, aId}));
    const std::array remove{bId};
    ASSERT_TRUE(world.RemoveSelectionSetMembers(set, remove).IsOk());
    ASSERT_TRUE(world.AddSelectionSetMembers(set, initial).IsOk());
    EXPECT_EQ(world.FindSelectionSet(set)->members, (std::vector{aId, bId}));
    const std::array bad{aId, core::SceneEntityId{99, 99}};
    EXPECT_TRUE(world.SetSelectionSetMembers(set, bad).IsErr());
    EXPECT_EQ(world.FindSelectionSet(set)->members, (std::vector{aId, bId}));

    ASSERT_TRUE(world.DestroyEntity(a).IsOk());
    EXPECT_EQ(world.GetEntityLayer(aId), defaultId);
    EXPECT_EQ(world.FindSelectionSet(set)->members, (std::vector{bId}));
    ASSERT_TRUE(world.RemoveLayer(stage).IsOk());
    EXPECT_EQ(world.GetEntityLayer(bId), defaultId);
    ASSERT_TRUE(world.RemoveSelectionSet(set).IsOk());
    EXPECT_TRUE(world.FindBySceneId(bId));
}

TEST(SceneWorld, SwappingLoadedSceneTransfersGroupsAndRootOrderTogether) {
    ecs::World activeStorage;
    ecs::World loadedStorage;
    scene::World active(activeStorage);
    scene::World loaded(loadedStorage);
    const auto previous = active.CreateEntity().Unwrap();
    const auto previousId = *active.GetSceneId(previous);
    const auto priorLayer = active.CreateLayer("Previous", {}).Unwrap();
    ASSERT_TRUE(active.SetEntityLayer(previousId, priorLayer).IsOk());

    const auto first = loaded.CreateEntity().Unwrap();
    const auto second = loaded.CreateEntity().Unwrap();
    ASSERT_TRUE(loaded.ClearParentAt(second, 0).IsOk());
    const auto firstId = *loaded.GetSceneId(first);
    const auto secondId = *loaded.GetSceneId(second);
    const auto newLayer = loaded.CreateLayer("Lighting", {}).Unwrap();
    ASSERT_TRUE(loaded.SetEntityLayer(firstId, newLayer).IsOk());
    const std::array members{secondId, firstId};
    const auto set = loaded.CreateSelectionSet("Rig", members).Unwrap();

    active.SwapAuthoredSceneState(loaded);
    EXPECT_FALSE(active.FindBySceneId(previousId));
    ASSERT_TRUE(active.FindBySceneId(firstId));
    ASSERT_TRUE(active.FindBySceneId(secondId));
    EXPECT_EQ(active.GetRootEntities(), (std::vector{second, first}));
    EXPECT_EQ(active.GetEntityLayer(firstId), newLayer);
    ASSERT_NE(active.FindSelectionSet(set), nullptr);
    EXPECT_EQ(active.FindSelectionSet(set)->members, (std::vector{secondId, firstId}));

    active.SwapAuthoredSceneState(loaded);
    EXPECT_TRUE(active.FindBySceneId(previousId));
    EXPECT_FALSE(active.FindLayer(newLayer));
    EXPECT_EQ(active.GetEntityLayer(previousId), priorLayer);
    EXPECT_TRUE(active.GetSelectionSets().empty());
}

TEST(SceneWorld, ConstructorCreatesDirtyQueue) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto queueResult = world.GetSingleton<scene::TransformDirtyQueue>();
    ASSERT_TRUE(queueResult.IsOk());
    ASSERT_TRUE(queueResult.Unwrap().get().entities.empty());
    ASSERT_TRUE(queueResult.Unwrap().get().queued.empty());
}

TEST(SceneWorld, ConstructorPreservesExistingDirtyQueue) {
    ecs::World world;
    auto sentinel = ecs::EntityHandle{42, 7};
    auto& queue = world.SetSingleton<scene::TransformDirtyQueue>();
    queue.entities.push_back(sentinel);
    queue.queued.insert(sentinel);

    scene::World sceneWorld(world);

    auto& preserved = world.GetSingleton<scene::TransformDirtyQueue>().Unwrap().get();
    ASSERT_EQ(preserved.entities.size(), 1u);
    ASSERT_TRUE(preserved.entities[0] == sentinel);
    ASSERT_EQ(preserved.queued.size(), 1u);
}

TEST(SceneWorld, CreateEntityAddsSceneComponents) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto entity = sceneWorld.CreateEntity().Unwrap();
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
    scene::World sceneWorld(world);

    auto a = sceneWorld.CreateEntity().Unwrap();
    auto b = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.GetSceneId(a).value() != sceneWorld.GetSceneId(b).value());
}

TEST(SceneWorld, CreateEntityWithIdRejectsNullAndDuplicate) {
    ecs::World world;
    scene::World sceneWorld(world);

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
    scene::World sceneWorld(world);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    auto id = sceneWorld.GetSceneId(entity).value();
    ASSERT_TRUE(sceneWorld.DestroyEntity(entity).IsOk());
    ASSERT_FALSE(sceneWorld.FindBySceneId(id).has_value());
}

TEST(SceneWorld, StaleSceneIdIndexAfterDirectRemove) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    auto id = sceneWorld.GetSceneId(entity).value();
    ASSERT_TRUE(world.RemoveComponent<scene::SceneId>(entity).IsOk());

    ASSERT_FALSE(sceneWorld.FindBySceneId(id).has_value());
    auto recreate = sceneWorld.CreateEntityWithId(id);
    ASSERT_TRUE(recreate.IsOk());
    ASSERT_TRUE(sceneWorld.FindBySceneId(id) == recreate.Unwrap());
}

TEST(SceneWorld, StaleSceneIdIndexAfterDirectMutation) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto entity = sceneWorld.CreateEntity().Unwrap();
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
    scene::World sceneWorld(world);

    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = sceneWorld.CreateEntity().Unwrap();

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
    scene::World sceneWorld(world);

    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = sceneWorld.CreateEntity().Unwrap();

    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
    ASSERT_TRUE(sceneWorld.ClearParent(child).IsOk());

    auto gotParent = sceneWorld.GetParent(child);
    ASSERT_TRUE(!gotParent.has_value());

    auto children = sceneWorld.GetChildren(parent);
    ASSERT_TRUE(children.empty());
}

TEST(SceneWorld, ClearParentMarksChildDirty) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = sceneWorld.CreateEntity().Unwrap();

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
    scene::World sceneWorld(world);

    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = sceneWorld.CreateEntity().Unwrap();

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

TEST(SceneWorld, MarkTransformDirtyQueuesAndDeduplicates) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    auto& queue = world.GetSingleton<scene::TransformDirtyQueue>().Unwrap().get();
    queue.entities.clear();
    queue.queued.clear();

    auto& dirty = world.GetComponent<scene::TransformDirty>(entity).Unwrap().get();
    dirty.value = false;

    ASSERT_TRUE(sceneWorld.MarkTransformDirty(entity).IsOk());
    ASSERT_TRUE(sceneWorld.MarkTransformDirty(entity).IsOk());

    ASSERT_TRUE(dirty.value);
    ASSERT_EQ(queue.entities.size(), 1u);
    ASSERT_TRUE(queue.entities[0] == entity);
    ASSERT_EQ(queue.queued.size(), 1u);
}

TEST(SceneWorld, SetTransformWritesValueAndMarksDirty) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    auto& queue = world.GetSingleton<scene::TransformDirtyQueue>().Unwrap().get();
    queue.entities.clear();
    queue.queued.clear();
    world.GetComponent<scene::TransformDirty>(entity).Unwrap().get().value = false;

    scene::Transform transform;
    transform.position = duct::math::float3{3.0F, 4.0F, 5.0F};
    transform.scale = duct::math::float3{2.0F, 2.0F, 2.0F};

    ASSERT_TRUE(sceneWorld.SetTransform(entity, transform).IsOk());

    auto& stored = world.GetComponent<scene::Transform>(entity).Unwrap().get();
    ASSERT_TRUE(stored.position == transform.position);
    ASSERT_TRUE(stored.scale == transform.scale);
    ASSERT_TRUE(world.GetComponent<scene::TransformDirty>(entity).Unwrap().get().value);
    ASSERT_EQ(queue.entities.size(), 1u);
    ASSERT_TRUE(queue.entities[0] == entity);
}

TEST(SceneWorld, SetTransformWithoutDirtyQueueFailsWithoutWriting) {
    ecs::World world;
    scene::World sceneWorld(world);

    // Replace the ECS world behind the facade with a fresh one that never had
    // the TransformDirtyQueue singleton established.
    world = ecs::World{};

    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::Transform>(entity).IsOk());
    ASSERT_TRUE(world.AddComponent<scene::TransformDirty>(entity, scene::TransformDirty{}).IsOk());

    scene::Transform requested;
    requested.position = duct::math::float3{3.0F, 4.0F, 5.0F};

    auto result = sceneWorld.SetTransform(entity, requested);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::ComponentRequired);
    EXPECT_EQ(result.GetError().Message(), "TransformDirtyQueue singleton required");

    const auto* stored = world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(stored, nullptr);
    EXPECT_FLOAT_EQ(stored->position.x, 0.0F);
    EXPECT_FLOAT_EQ(stored->position.y, 0.0F);
    EXPECT_FLOAT_EQ(stored->position.z, 0.0F);
}

TEST(SceneWorld, TransformDirtyApiRejectsInvalidAndIncompleteEntities) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto invalid = ecs::EntityHandle::Null();
    auto markInvalid = sceneWorld.MarkTransformDirty(invalid);
    ASSERT_TRUE(markInvalid.IsErr());
    ASSERT_EQ(markInvalid.GetError().Code(), ErrorCode::EntityNotFound);

    auto setInvalid = sceneWorld.SetTransform(invalid, scene::Transform{});
    ASSERT_TRUE(setInvalid.IsErr());
    ASSERT_EQ(setInvalid.GetError().Code(), ErrorCode::EntityNotFound);

    auto raw = world.CreateEntity();
    auto markRaw = sceneWorld.MarkTransformDirty(raw);
    ASSERT_TRUE(markRaw.IsErr());
    ASSERT_EQ(markRaw.GetError().Code(), ErrorCode::ComponentRequired);

    auto setMissingTransform = sceneWorld.SetTransform(raw, scene::Transform{});
    ASSERT_TRUE(setMissingTransform.IsErr());
    ASSERT_EQ(setMissingTransform.GetError().Code(), ErrorCode::ComponentRequired);

    (void)world.AddComponent<scene::Transform>(raw);
    auto setMissingDirty = sceneWorld.SetTransform(raw, scene::Transform{});
    ASSERT_TRUE(setMissingDirty.IsErr());
    ASSERT_EQ(setMissingDirty.GetError().Code(), ErrorCode::ComponentRequired);
}

TEST(SceneWorld, SetParentRejectsMissingTransformDirtyWithoutMutation) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = world.CreateEntity();
    (void)world.AddComponent<scene::Transform>(child);

    auto result = sceneWorld.SetParent(child, parent);
    ASSERT_TRUE(result.IsErr());
    ASSERT_EQ(result.GetError().Code(), ErrorCode::ComponentRequired);
    ASSERT_FALSE(world.HasComponent<scene::Parent>(child));
    ASSERT_TRUE(sceneWorld.GetChildren(parent).empty());
}

TEST(SceneWorld, SelfParentRejected) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto result = sceneWorld.SetParent(e, e);
    ASSERT_TRUE(result.IsErr());
}

TEST(SceneWorld, AncestorCycleRejected) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto grandparent = sceneWorld.CreateEntity().Unwrap();
    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = sceneWorld.CreateEntity().Unwrap();

    ASSERT_TRUE(sceneWorld.SetParent(parent, grandparent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());

    // grandparent as child of child should fail
    auto result = sceneWorld.SetParent(grandparent, child);
    ASSERT_TRUE(result.IsErr());
}

TEST(SceneWorld, DestroyCascadesChildren) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());

    ASSERT_TRUE(sceneWorld.DestroyEntity(parent).IsOk());
    ASSERT_TRUE(!world.IsEntityValid(parent));
    ASSERT_TRUE(!world.IsEntityValid(child));
}

TEST(SceneWorld, DestroyRemovesChildFromParent) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());

    ASSERT_TRUE(sceneWorld.DestroyEntity(child).IsOk());
    ASSERT_TRUE(world.IsEntityValid(parent));
    ASSERT_TRUE(!world.IsEntityValid(child));

    auto children = sceneWorld.GetChildren(parent);
    ASSERT_TRUE(children.empty());
}

TEST(SceneWorld, SetNameAndGetName) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto e = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(e, "TestEntity").IsOk());
    ASSERT_TRUE(sceneWorld.GetName(e) == "TestEntity");

    // Update name
    ASSERT_TRUE(sceneWorld.SetName(e, "Renamed").IsOk());
    ASSERT_TRUE(sceneWorld.GetName(e) == "Renamed");
}

TEST(SceneWorld, FindByName) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto e1 = sceneWorld.CreateEntity().Unwrap();
    auto e2 = sceneWorld.CreateEntity().Unwrap();
    auto e3 = sceneWorld.CreateEntity().Unwrap();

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
    scene::World sceneWorld(world);

    auto e = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTag(e, "Player").IsOk());

    auto found = sceneWorld.FindByTag("Player");
    ASSERT_TRUE(found.has_value());
    ASSERT_TRUE(found.value() == e);
}

TEST(SceneWorld, TagDuplicateRejected) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto e1 = sceneWorld.CreateEntity().Unwrap();
    auto e2 = sceneWorld.CreateEntity().Unwrap();

    ASSERT_TRUE(sceneWorld.SetTag(e1, "UniqueTag").IsOk());
    auto result = sceneWorld.SetTag(e2, "UniqueTag");
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::AlreadyExists);
}

TEST(SceneWorld, StaleTagIndexAfterDirectRemove) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto oldEntity = sceneWorld.CreateEntity().Unwrap();
    auto newEntity = sceneWorld.CreateEntity().Unwrap();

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
    scene::World sceneWorld(world);

    auto oldEntity = sceneWorld.CreateEntity().Unwrap();
    auto newEntity = sceneWorld.CreateEntity().Unwrap();

    ASSERT_TRUE(sceneWorld.SetTag(oldEntity, "OriginalTag").IsOk());
    auto& tag = world.GetComponent<scene::Tag>(oldEntity).Unwrap().get();
    tag.value = "MutatedTag";

    ASSERT_TRUE(!sceneWorld.FindByTag("OriginalTag").has_value());
    ASSERT_TRUE(sceneWorld.SetTag(newEntity, "OriginalTag").IsOk());
}

TEST(SceneWorld, TagEmptyStringRemovesTag) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto e = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTag(e, "TempTag").IsOk());
    ASSERT_TRUE(sceneWorld.FindByTag("TempTag").has_value());

    ASSERT_TRUE(sceneWorld.SetTag(e, "").IsOk());
    ASSERT_TRUE(!sceneWorld.FindByTag("TempTag").has_value());
}

TEST(SceneWorld, RebuildIndicesDetectsDuplicates) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto e1 = sceneWorld.CreateEntity().Unwrap();
    auto e2 = sceneWorld.CreateEntity().Unwrap();

    // Set tags through facade
    ASSERT_TRUE(sceneWorld.SetTag(e1, "TagA").IsOk());
    ASSERT_TRUE(sceneWorld.SetTag(e2, "TagB").IsOk());

    // Manually mutate Tag component to create duplicate
    auto& tagComp = world.GetComponent<scene::Tag>(e2).Unwrap().get();
    tagComp.value = "TagA";

    // RebuildIndices should detect the duplicate
    auto result = sceneWorld.RebuildIndices();
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::AlreadyExists);
}

TEST(SceneWorld, RebuildIndicesDetectsDuplicateSceneEntityIds) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto e1 = sceneWorld.CreateEntity().Unwrap();
    auto e2 = sceneWorld.CreateEntity().Unwrap();

    // Manually mutate SceneId to create a duplicate persistent identity.
    const auto firstId = sceneWorld.GetSceneId(e1).value();
    auto& sceneId = world.GetComponent<scene::SceneId>(e2).Unwrap().get();
    sceneId.value = firstId;

    auto result = sceneWorld.RebuildIndices();
    ASSERT_TRUE(result.IsErr());
    ASSERT_EQ(result.GetError().Code(), ErrorCode::AlreadyExists);
    EXPECT_EQ(result.GetError().Message(), "Duplicate SceneEntityId in scene");
}

TEST(SceneWorld, InvalidHandleReturnsError) {
    ecs::World world;
    scene::World sceneWorld(world);

    auto nullH = ecs::EntityHandle::Null();
    ASSERT_TRUE(sceneWorld.DestroyEntity(nullH).IsErr());
    ASSERT_TRUE(sceneWorld.MarkTransformDirty(nullH).IsErr());
    ASSERT_TRUE(sceneWorld.SetTransform(nullH, scene::Transform{}).IsErr());
    ASSERT_TRUE(sceneWorld.SetParent(nullH, nullH).IsErr());
    ASSERT_TRUE(sceneWorld.SetName(nullH, "test").IsErr());
    ASSERT_TRUE(sceneWorld.SetTag(nullH, "test").IsErr());
}
