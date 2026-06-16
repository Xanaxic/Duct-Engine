#include "engine/ecs/system.h"
#include "engine/ecs/world.h"

#include <gtest/gtest.h>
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

    [[nodiscard]] auto DeclareAccess() const -> SystemAccess override {
        return SystemAccess{}.Writes<Position>();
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

    [[nodiscard]] auto DeclareAccess() const -> SystemAccess override {
        return SystemAccess{}.Writes<Position>().Reads<Velocity>();
    }
};

// Test 1: System can be constructed with a World reference
TEST(System, SystemConstruction) {
    World w;
    TestCreateSystem sys(w);
    // Just verify construction doesn't crash
    (void)sys;
}

// Test 2: System can access World and create entities
TEST(System, SystemCreatesEntity) {
    World w;
    TestCreateSystem sys(w);

    ASSERT_TRUE(w.GetEntityCount() == 0);
    sys.OnUpdate();
    ASSERT_TRUE(w.GetEntityCount() == 1);
}

// Test 3: System can modify components through ForEach
TEST(System, SystemModifiesComponents) {
    World w;

    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e, 0.0f, 0.0f, 0.0f);
    (void)w.AddComponent<Velocity>(e, 1.0f, 2.0f, 3.0f);

    TestMoveSystem sys(w);
    sys.OnUpdate();

    auto pos = w.GetComponent<Position>(e).Unwrap().get();
    ASSERT_TRUE(pos.x == 1.0f);
    ASSERT_TRUE(pos.y == 2.0f);
    ASSERT_TRUE(pos.z == 3.0f);
}

// Test 4: Multiple OnUpdate calls
TEST(System, MultipleOnUpdateCalls) {
    World w;

    auto e = w.CreateEntity();
    (void)w.AddComponent<Position>(e, 0.0f, 0.0f, 0.0f);
    (void)w.AddComponent<Velocity>(e, 1.0f, 0.0f, 0.0f);

    TestMoveSystem sys(w);
    sys.OnUpdate();
    sys.OnUpdate();
    sys.OnUpdate();

    auto pos = w.GetComponent<Position>(e).Unwrap().get();
    ASSERT_TRUE(pos.x == 3.0f);
}

// Test 5: Virtual destructor works through base pointer
TEST(System, VirtualDestructor) {
    World w;
    std::unique_ptr<System> sys = std::make_unique<TestCreateSystem>(w);
    sys->OnUpdate();
}

TEST(System, DefaultLastErrorIsOk) {
    World w;
    TestCreateSystem sys(w);

    EXPECT_TRUE(sys.LastError().IsOk());
}
