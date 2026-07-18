#include "engine/core/math/mat4.h"
#include "engine/ecs/scheduler.h"
#include "engine/ecs/simulation_domain.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/velocity.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/scene/systems/velocity_integrator.h"

#include <gtest/gtest.h>

using duct::ecs::Scheduler;
using duct::ecs::SimulationDomain;
using duct::ecs::Stage;
using duct::ecs::World;
using duct::scene::ComputeWorldTransforms;
using duct::scene::LocalToWorld;
using duct::scene::SceneWorld;
using duct::scene::Transform;
using duct::scene::Velocity;
using duct::scene::VelocityIntegrator;

// Two schedulers, one World: simulation writes Transform; render flushes
// Transform -> LocalToWorld. Proves the dual-domain handoff end to end.
TEST(DualDomainHandoff, SimulationMovementReachesRenderWorldMatrix) {
    World world;
    SceneWorld sceneWorld(world);

    // Entity moving at +2 units/s on X, starting at origin, dirty so the first
    // render flush establishes its baseline LocalToWorld.
    auto entityResult = sceneWorld.CreateEntity();
    ASSERT_TRUE(entityResult.IsOk()) << entityResult.GetError().Message();
    auto e = entityResult.Unwrap();
    ASSERT_TRUE(world.AddComponent<Velocity>(e, Velocity{{2.0F, 0.0F, 0.0F}}).IsOk());

    // Simulation domain.
    VelocityIntegrator integrator(world);
    SimulationDomain simDomain(world);
    (void)simDomain.RegisterSystem(Stage::Update, integrator);
    ASSERT_TRUE(simDomain.Build().IsOk());

    // Render domain.
    ComputeWorldTransforms compute(world);
    Scheduler renderScheduler(world);
    renderScheduler.RegisterSystem(Stage::PostUpdate, compute);
    ASSERT_TRUE(renderScheduler.Build().IsOk());

    // Three fixed steps (0.5s each) then one render flush.
    for (int i = 0; i < 3; ++i) {
        ASSERT_TRUE(simDomain.Step(0.5F, static_cast<std::uint64_t>(i)).IsOk());
    }
    ASSERT_TRUE(renderScheduler.Execute().IsOk());

    // Authoritative Transform advanced 2.0 * 0.5 * 3 = 3.0 on X.
    auto transformResult = world.GetComponent<Transform>(e);
    ASSERT_TRUE(transformResult.IsOk());
    const Transform& t = transformResult.Unwrap().get();
    ASSERT_FLOAT_EQ(t.position.x, 3.0F);

    // And the render world matrix reflects it (translation column).
    auto localToWorldResult = world.GetComponent<LocalToWorld>(e);
    ASSERT_TRUE(localToWorldResult.IsOk());
    const LocalToWorld& ltw = localToWorldResult.Unwrap().get();
    ASSERT_FLOAT_EQ(ltw.matrix.GetTranslation().x, 3.0F);
    ASSERT_FLOAT_EQ(ltw.matrix.GetTranslation().y, 0.0F);
    ASSERT_FLOAT_EQ(ltw.matrix.GetTranslation().z, 0.0F);
}
