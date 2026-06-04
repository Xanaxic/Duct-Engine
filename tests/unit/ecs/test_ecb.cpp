#include "engine/ecs/ecb.h"
#include "engine/ecs/world.h"

#include <gtest/gtest.h>

using namespace duct::ecs;

struct Position {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Health {
    int hp = 100;
};

// Test 1: CreateEntity via ECB
TEST(Ecb, EcbCreateEntity) {
    World w;
    ECB ecb(w);

    ASSERT_TRUE(ecb.IsEmpty());
    ecb.CreateEntity();
    ASSERT_TRUE(!ecb.IsEmpty());

    ASSERT_TRUE(w.GetEntityCount() == 0);
    ecb.Playback();
    ASSERT_TRUE(w.GetEntityCount() == 1);
    ASSERT_TRUE(ecb.IsEmpty());
}

// Test 2: DestroyEntity via ECB
TEST(Ecb, EcbDestroyEntity) {
    World w;
    auto e = w.CreateEntity();
    ASSERT_TRUE(w.IsEntityValid(e));

    ECB ecb(w);
    ecb.DestroyEntity(e);
    ecb.Playback();

    ASSERT_TRUE(!w.IsEntityValid(e));
    ASSERT_TRUE(w.GetEntityCount() == 0);
}

// Test 3: AddComponent via ECB
TEST(Ecb, EcbAddComponent) {
    World w;
    auto e = w.CreateEntity();

    ECB ecb(w);
    ecb.AddComponent<Position>(e, Position{1.0f, 2.0f, 3.0f});
    ecb.Playback();

    ASSERT_TRUE(w.HasComponent<Position>(e));
    auto pos = w.GetComponent<Position>(e).Unwrap().get();
    ASSERT_TRUE(pos.x == 1.0f);
    ASSERT_TRUE(pos.y == 2.0f);
    ASSERT_TRUE(pos.z == 3.0f);
}

// Test 4: RemoveComponent via ECB
TEST(Ecb, EcbRemoveComponent) {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e);

    ASSERT_TRUE(w.HasComponent<Position>(e));

    ECB ecb(w);
    ecb.RemoveComponent<Position>(e);
    ecb.Playback();

    ASSERT_TRUE(!w.HasComponent<Position>(e));
}

// Test 5: Multiple commands in one ECB
TEST(Ecb, EcbMultipleCommands) {
    World w;
    auto e1 = w.CreateEntity();
    auto e2 = w.CreateEntity();
    (void)w.AddComponent<Position>(e1);
    (void)w.AddComponent<Position>(e2);

    ECB ecb(w);
    ecb.AddComponent<Health>(e1, Health{200});
    ecb.RemoveComponent<Position>(e2);
    ecb.CreateEntity();
    ecb.Playback();

    ASSERT_TRUE(w.HasComponent<Health>(e1));
    ASSERT_TRUE(!w.HasComponent<Position>(e2));
    ASSERT_TRUE(w.GetEntityCount() == 3); // 2 original + 1 created via ECB
}

// Test 6: Clear discards all commands
TEST(Ecb, EcbClear) {
    World w;
    ECB ecb(w);

    ecb.CreateEntity();
    ecb.CreateEntity();
    ASSERT_TRUE(!ecb.IsEmpty());

    ecb.Clear();
    ASSERT_TRUE(ecb.IsEmpty());

    ecb.Playback();
    ASSERT_TRUE(w.GetEntityCount() == 0);
}

// Test 7: Playback clears the queue
TEST(Ecb, EcbPlaybackClearsQueue) {
    World w;
    ECB ecb(w);

    ecb.CreateEntity();
    ecb.Playback();
    ASSERT_TRUE(ecb.IsEmpty());
    ASSERT_TRUE(w.GetEntityCount() == 1);

    // Second playback should be a no-op
    ecb.Playback();
    ASSERT_TRUE(w.GetEntityCount() == 1);
}

// Test 8: AddComponent captures data by value (rvalue)
TEST(Ecb, EcbAddComponentCapturesByValue) {
    World w;
    auto e = w.CreateEntity();

    ECB ecb(w);
    ecb.AddComponent<Position>(e, Position{10.0f, 20.0f, 30.0f});

    // Local variable goes out of scope, but ECB should have a copy
    ecb.Playback();

    auto pos = w.GetComponent<Position>(e).Unwrap().get();
    ASSERT_TRUE(pos.x == 10.0f);
    ASSERT_TRUE(pos.y == 20.0f);
    ASSERT_TRUE(pos.z == 30.0f);
}

// Test 9: DestroyEntity during playback handles already-destroyed entity
TEST(Ecb, EcbDestroyAlreadyDestroyed) {
    World w;
    auto e = w.CreateEntity();
    (void)w.DestroyEntity(e);

    ECB ecb(w);
    ecb.DestroyEntity(e);
    // Playback should not crash — World::DestroyEntity returns error
    ecb.Playback();
    // Entity was already destroyed, Playback should complete without crashing
}

// Test 10: IsEmpty reflects queue state
TEST(Ecb, EcbIsEmpty) {
    World w;
    ECB ecb(w);
    ASSERT_TRUE(ecb.IsEmpty());

    ecb.CreateEntity();
    ASSERT_TRUE(!ecb.IsEmpty());

    ecb.Playback();
    ASSERT_TRUE(ecb.IsEmpty());
}
