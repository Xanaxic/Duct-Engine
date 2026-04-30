#include "engine/ecs/ecb.h"
#include "engine/ecs/world.h"

#include <cassert>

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
static void TestEcbCreateEntity() {
    World w;
    ECB ecb(w);

    assert(ecb.IsEmpty());
    ecb.CreateEntity();
    assert(!ecb.IsEmpty());

    assert(w.GetEntityCount() == 0);
    ecb.Playback();
    assert(w.GetEntityCount() == 1);
    assert(ecb.IsEmpty());
}

// Test 2: DestroyEntity via ECB
static void TestEcbDestroyEntity() {
    World w;
    auto e = w.CreateEntity();
    assert(w.IsEntityValid(e));

    ECB ecb(w);
    ecb.DestroyEntity(e);
    ecb.Playback();

    assert(!w.IsEntityValid(e));
    assert(w.GetEntityCount() == 0);
}

// Test 3: AddComponent via ECB
static void TestEcbAddComponent() {
    World w;
    auto e = w.CreateEntity();

    ECB ecb(w);
    ecb.AddComponent<Position>(e, Position{1.0f, 2.0f, 3.0f});
    ecb.Playback();

    assert(w.HasComponent<Position>(e));
    auto pos = w.GetComponent<Position>(e).Unwrap().get();
    assert(pos.x == 1.0f);
    assert(pos.y == 2.0f);
    assert(pos.z == 3.0f);
}

// Test 4: RemoveComponent via ECB
static void TestEcbRemoveComponent() {
    World w;
    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e);

    assert(w.HasComponent<Position>(e));

    ECB ecb(w);
    ecb.RemoveComponent<Position>(e);
    ecb.Playback();

    assert(!w.HasComponent<Position>(e));
}

// Test 5: Multiple commands in one ECB
static void TestEcbMultipleCommands() {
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

    assert(w.HasComponent<Health>(e1));
    assert(!w.HasComponent<Position>(e2));
    assert(w.GetEntityCount() == 3); // 2 original + 1 created via ECB
}

// Test 6: Clear discards all commands
static void TestEcbClear() {
    World w;
    ECB ecb(w);

    ecb.CreateEntity();
    ecb.CreateEntity();
    assert(!ecb.IsEmpty());

    ecb.Clear();
    assert(ecb.IsEmpty());

    ecb.Playback();
    assert(w.GetEntityCount() == 0);
}

// Test 7: Playback clears the queue
static void TestEcbPlaybackClearsQueue() {
    World w;
    ECB ecb(w);

    ecb.CreateEntity();
    ecb.Playback();
    assert(ecb.IsEmpty());
    assert(w.GetEntityCount() == 1);

    // Second playback should be a no-op
    ecb.Playback();
    assert(w.GetEntityCount() == 1);
}

// Test 8: AddComponent captures data by value (rvalue)
static void TestEcbAddComponentCapturesByValue() {
    World w;
    auto e = w.CreateEntity();

    ECB ecb(w);
    ecb.AddComponent<Position>(e, Position{10.0f, 20.0f, 30.0f});

    // Local variable goes out of scope, but ECB should have a copy
    ecb.Playback();

    auto pos = w.GetComponent<Position>(e).Unwrap().get();
    assert(pos.x == 10.0f);
    assert(pos.y == 20.0f);
    assert(pos.z == 30.0f);
}

// Test 9: DestroyEntity during playback handles already-destroyed entity
static void TestEcbDestroyAlreadyDestroyed() {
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
static void TestEcbIsEmpty() {
    World w;
    ECB ecb(w);
    assert(ecb.IsEmpty());

    ecb.CreateEntity();
    assert(!ecb.IsEmpty());

    ecb.Playback();
    assert(ecb.IsEmpty());
}

int main() {
    TestEcbCreateEntity();
    TestEcbDestroyEntity();
    TestEcbAddComponent();
    TestEcbRemoveComponent();
    TestEcbMultipleCommands();
    TestEcbClear();
    TestEcbPlaybackClearsQueue();
    TestEcbAddComponentCapturesByValue();
    TestEcbDestroyAlreadyDestroyed();
    TestEcbIsEmpty();

    return 0;
}
