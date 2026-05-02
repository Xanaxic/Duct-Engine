#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"

#include <cassert>
#include <string>

using namespace duct;

static void TestCreateEntityAddsSceneComponents() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto entity = sceneWorld.CreateEntity();
    assert(world.IsEntityValid(entity));
    assert(world.HasComponent<scene::Transform>(entity));
    assert(world.HasComponent<scene::LocalToWorld>(entity));
    assert(world.HasComponent<scene::TransformDirty>(entity));
}

static void TestSetParentAndGetParent() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();

    auto result = sceneWorld.SetParent(child, parent);
    assert(result.IsOk());

    auto gotParent = sceneWorld.GetParent(child);
    assert(gotParent.has_value());
    assert(gotParent.value() == parent);

    auto children = sceneWorld.GetChildren(parent);
    assert(children.size() == 1);
    assert(children[0] == child);
}

static void TestClearParent() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();

    assert(sceneWorld.SetParent(child, parent).IsOk());
    assert(sceneWorld.ClearParent(child).IsOk());

    auto gotParent = sceneWorld.GetParent(child);
    assert(!gotParent.has_value());

    auto children = sceneWorld.GetChildren(parent);
    assert(children.empty());
}

static void TestClearParentMarksChildDirty() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();

    assert(sceneWorld.SetParent(child, parent).IsOk());
    assert(world.RemoveComponent<scene::TransformDirty>(child).IsOk());
    assert(!world.HasComponent<scene::TransformDirty>(child));

    assert(sceneWorld.ClearParent(child).IsOk());
    assert(world.HasComponent<scene::TransformDirty>(child));
}

static void TestSelfParentRejected() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity();
    auto result = sceneWorld.SetParent(e, e);
    assert(result.IsErr());
}

static void TestAncestorCycleRejected() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto grandparent = sceneWorld.CreateEntity();
    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();

    assert(sceneWorld.SetParent(parent, grandparent).IsOk());
    assert(sceneWorld.SetParent(child, parent).IsOk());

    // grandparent as child of child should fail
    auto result = sceneWorld.SetParent(grandparent, child);
    assert(result.IsErr());
}

static void TestDestroyCascadesChildren() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();
    assert(sceneWorld.SetParent(child, parent).IsOk());

    assert(sceneWorld.DestroyEntity(parent).IsOk());
    assert(!world.IsEntityValid(parent));
    assert(!world.IsEntityValid(child));
}

static void TestDestroyRemovesChildFromParent() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();
    assert(sceneWorld.SetParent(child, parent).IsOk());

    assert(sceneWorld.DestroyEntity(child).IsOk());
    assert(world.IsEntityValid(parent));
    assert(!world.IsEntityValid(child));

    auto children = sceneWorld.GetChildren(parent);
    assert(children.empty());
}

static void TestSetNameAndGetName() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity();
    assert(sceneWorld.SetName(e, "TestEntity").IsOk());
    assert(sceneWorld.GetName(e) == "TestEntity");

    // Update name
    assert(sceneWorld.SetName(e, "Renamed").IsOk());
    assert(sceneWorld.GetName(e) == "Renamed");
}

static void TestFindByName() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e1 = sceneWorld.CreateEntity();
    auto e2 = sceneWorld.CreateEntity();
    auto e3 = sceneWorld.CreateEntity();

    assert(sceneWorld.SetName(e1, "SharedName").IsOk());
    assert(sceneWorld.SetName(e2, "SharedName").IsOk());
    assert(sceneWorld.SetName(e3, "UniqueName").IsOk());

    auto matches = sceneWorld.FindByName("SharedName");
    assert(matches.size() == 2);

    auto unique = sceneWorld.FindByName("UniqueName");
    assert(unique.size() == 1);
    assert(unique[0] == e3);

    auto none = sceneWorld.FindByName("NonExistent");
    assert(none.empty());
}

static void TestTagSetAndFind() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity();
    assert(sceneWorld.SetTag(e, "Player").IsOk());

    auto found = sceneWorld.FindByTag("Player");
    assert(found.has_value());
    assert(found.value() == e);
}

static void TestTagDuplicateRejected() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e1 = sceneWorld.CreateEntity();
    auto e2 = sceneWorld.CreateEntity();

    assert(sceneWorld.SetTag(e1, "UniqueTag").IsOk());
    auto result = sceneWorld.SetTag(e2, "UniqueTag");
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::AlreadyExists);
}

static void TestStaleTagIndexAfterDirectRemove() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto oldEntity = sceneWorld.CreateEntity();
    auto newEntity = sceneWorld.CreateEntity();

    assert(sceneWorld.SetTag(oldEntity, "ReusableTag").IsOk());
    assert(world.RemoveComponent<scene::Tag>(oldEntity).IsOk());

    assert(!sceneWorld.FindByTag("ReusableTag").has_value());
    assert(sceneWorld.SetTag(newEntity, "ReusableTag").IsOk());

    auto found = sceneWorld.FindByTag("ReusableTag");
    assert(found.has_value());
    assert(found.value() == newEntity);
}

static void TestStaleTagIndexAfterDirectMutation() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto oldEntity = sceneWorld.CreateEntity();
    auto newEntity = sceneWorld.CreateEntity();

    assert(sceneWorld.SetTag(oldEntity, "OriginalTag").IsOk());
    auto& tag = world.GetComponent<scene::Tag>(oldEntity).Unwrap().get();
    tag.value = "MutatedTag";

    assert(!sceneWorld.FindByTag("OriginalTag").has_value());
    assert(sceneWorld.SetTag(newEntity, "OriginalTag").IsOk());
}

static void TestTagEmptyStringRemovesTag() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity();
    assert(sceneWorld.SetTag(e, "TempTag").IsOk());
    assert(sceneWorld.FindByTag("TempTag").has_value());

    assert(sceneWorld.SetTag(e, "").IsOk());
    assert(!sceneWorld.FindByTag("TempTag").has_value());
}

static void TestRebuildIndicesDetectsDuplicates() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto e1 = sceneWorld.CreateEntity();
    auto e2 = sceneWorld.CreateEntity();

    // Set tags through facade
    assert(sceneWorld.SetTag(e1, "TagA").IsOk());
    assert(sceneWorld.SetTag(e2, "TagB").IsOk());

    // Manually mutate Tag component to create duplicate
    auto& tagComp = world.GetComponent<scene::Tag>(e2).Unwrap().get();
    tagComp.value = "TagA";

    // RebuildIndices should detect the duplicate
    auto result = sceneWorld.RebuildIndices();
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::AlreadyExists);
}

static void TestInvalidHandleReturnsError() {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto nullH = ecs::EntityHandle::Null();
    assert(sceneWorld.DestroyEntity(nullH).IsErr());
    assert(sceneWorld.SetParent(nullH, nullH).IsErr());
    assert(sceneWorld.SetName(nullH, "test").IsErr());
    assert(sceneWorld.SetTag(nullH, "test").IsErr());
}

int main() {
    TestCreateEntityAddsSceneComponents();
    TestSetParentAndGetParent();
    TestClearParent();
    TestClearParentMarksChildDirty();
    TestSelfParentRejected();
    TestAncestorCycleRejected();
    TestDestroyCascadesChildren();
    TestDestroyRemovesChildFromParent();
    TestSetNameAndGetName();
    TestFindByName();
    TestTagSetAndFind();
    TestTagDuplicateRejected();
    TestStaleTagIndexAfterDirectRemove();
    TestStaleTagIndexAfterDirectMutation();
    TestTagEmptyStringRemovesTag();
    TestRebuildIndicesDetectsDuplicates();
    TestInvalidHandleReturnsError();

    return 0;
}
