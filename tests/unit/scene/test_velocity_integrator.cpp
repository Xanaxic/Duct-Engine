#include "engine/core/time/simulation_step.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/velocity.h"
#include "engine/scene/systems/velocity_integrator.h"

#include <gtest/gtest.h>

using duct::ecs::World;
using duct::scene::Transform;
using duct::scene::TransformDirty;
using duct::scene::TransformDirtyQueue;
using duct::scene::Velocity;
using duct::scene::VelocityIntegrator;
using duct::time::SimulationStep;

namespace {
auto MakeMovingEntity(World& world, duct::math::float3 vel) -> duct::ecs::EntityHandle {
    auto e = world.CreateEntity();
    (void)world.AddComponent<Transform>(e);
    (void)world.AddComponent<Velocity>(e, Velocity{vel});
    (void)world.AddComponent<TransformDirty>(e, TransformDirty{false});
    return e;
}
} // namespace

TEST(VelocityIntegrator, AdvancesPositionByVelocityTimesDt) {
    World world;
    world.SetSingleton<TransformDirtyQueue>();
    auto& step = world.SetSingleton<SimulationStep>();
    step.fixedDeltaSeconds = 0.5F;

    auto e = MakeMovingEntity(world, {2.0F, 0.0F, -4.0F});

    VelocityIntegrator integrator(world);
    integrator.OnUpdate();

    auto transformResult = world.GetComponent<Transform>(e);
    ASSERT_TRUE(transformResult.IsOk());
    const Transform& t = transformResult.Unwrap().get();
    ASSERT_FLOAT_EQ(t.position.x, 1.0F);  // 2.0 * 0.5
    ASSERT_FLOAT_EQ(t.position.y, 0.0F);
    ASSERT_FLOAT_EQ(t.position.z, -2.0F); // -4.0 * 0.5
}

TEST(VelocityIntegrator, MarksMovedEntityDirtyAndQueued) {
    World world;
    auto& queue = world.SetSingleton<TransformDirtyQueue>();
    auto& step = world.SetSingleton<SimulationStep>();
    step.fixedDeltaSeconds = 1.0F / 60.0F;

    auto e = MakeMovingEntity(world, {1.0F, 0.0F, 0.0F});

    VelocityIntegrator integrator(world);
    integrator.OnUpdate();

    ASSERT_TRUE(world.GetComponent<TransformDirty>(e).Unwrap().get().value);
    ASSERT_EQ(queue.entities.size(), 1U);
    ASSERT_EQ(queue.entities.front(), e);
}

TEST(VelocityIntegrator, ZeroVelocityDoesNotMoveOrDirty) {
    World world;
    auto& queue = world.SetSingleton<TransformDirtyQueue>();
    auto& step = world.SetSingleton<SimulationStep>();
    step.fixedDeltaSeconds = 1.0F / 60.0F;

    auto e = MakeMovingEntity(world, {0.0F, 0.0F, 0.0F});

    VelocityIntegrator integrator(world);
    integrator.OnUpdate();

    auto transformResult = world.GetComponent<Transform>(e);
    ASSERT_TRUE(transformResult.IsOk());
    const Transform& t = transformResult.Unwrap().get();
    ASSERT_FLOAT_EQ(t.position.x, 0.0F);
    ASSERT_FALSE(world.GetComponent<TransformDirty>(e).Unwrap().get().value);
    ASSERT_TRUE(queue.entities.empty());
}

TEST(VelocityIntegrator, NoSimulationStepSingletonIsNoOp) {
    World world;
    world.SetSingleton<TransformDirtyQueue>();
    auto e = MakeMovingEntity(world, {5.0F, 5.0F, 5.0F});
    // Intentionally NO SimulationStep singleton.

    VelocityIntegrator integrator(world);
    integrator.OnUpdate();  // must not crash

    auto transformResult = world.GetComponent<Transform>(e);
    ASSERT_TRUE(transformResult.IsOk());
    const Transform& t = transformResult.Unwrap().get();
    ASSERT_FLOAT_EQ(t.position.x, 0.0F);  // unchanged
}
