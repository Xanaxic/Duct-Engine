#include "engine/ecs/system.h"
#include "engine/ecs/world.h"

#include <cassert>
#include <memory>

using namespace duct::ecs;

struct Position {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Velocity {
    float vx = 0.0f;
    float vy = 0.0f;
    float vz = 0.0f;
};

// A simple test system that creates entities and adds components
class TestCreateSystem : public System {
  public:
    using System::System;

    void OnUpdate() override {
        auto e = world_.CreateEntity();
        (void)world_.AddComponent<Position>(e, 42.0f, 0.0f, 0.0f);
    }
};

// A system that modifies existing components
class TestMoveSystem : public System {
  public:
    using System::System;

    void OnUpdate() override {
        world_.ForEachEntityWith<Position, const Velocity>(
            [](EntityHandle /*e*/, Position& pos, const Velocity& vel) {
                pos.x += vel.vx;
                pos.y += vel.vy;
                pos.z += vel.vz;
            });
    }
};

// Test 1: System can be constructed with a World reference
static void TestSystemConstruction() {
    World w;
    TestCreateSystem sys(w);
    // Just verify construction doesn't crash
    (void)sys;
}

// Test 2: System can access World and create entities
static void TestSystemCreatesEntity() {
    World w;
    TestCreateSystem sys(w);

    assert(w.GetEntityCount() == 0);
    sys.OnUpdate();
    assert(w.GetEntityCount() == 1);
}

// Test 3: System can modify components through ForEach
static void TestSystemModifiesComponents() {
    World w;

    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e, 0.0f, 0.0f, 0.0f);
    (void)w.AddComponent<Velocity>(e, 1.0f, 2.0f, 3.0f);

    TestMoveSystem sys(w);
    sys.OnUpdate();

    auto pos = w.GetComponent<Position>(e).Unwrap().get();
    assert(pos.x == 1.0f);
    assert(pos.y == 2.0f);
    assert(pos.z == 3.0f);
}

// Test 4: Multiple OnUpdate calls
static void TestMultipleOnUpdateCalls() {
    World w;

    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e, 0.0f, 0.0f, 0.0f);
    (void)w.AddComponent<Velocity>(e, 1.0f, 0.0f, 0.0f);

    TestMoveSystem sys(w);
    sys.OnUpdate();
    sys.OnUpdate();
    sys.OnUpdate();

    auto pos = w.GetComponent<Position>(e).Unwrap().get();
    assert(pos.x == 3.0f);
}

// Test 5: Virtual destructor works through base pointer
static void TestVirtualDestructor() {
    World w;
    std::unique_ptr<System> sys = std::make_unique<TestCreateSystem>(w);
    sys->OnUpdate();
}

int main() {
    TestSystemConstruction();
    TestSystemCreatesEntity();
    TestSystemModifiesComponents();
    TestMultipleOnUpdateCalls();
    TestVirtualDestructor();

    return 0;
}
