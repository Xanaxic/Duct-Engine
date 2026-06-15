#include "engine/core/math/mat4.h"
#include "engine/core/time/simulation_step.h"
#include "engine/ecs/scheduler.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/velocity.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/scene/systems/velocity_integrator.h"

#include <gtest/gtest.h>

using duct::ecs::Scheduler;
using duct::ecs::Stage;
using duct::ecs::World;
using duct::scene::ComputeWorldTransforms;
using duct::scene::LocalToWorld;
using duct::scene::Transform;
using duct::scene::TransformDirty;
using duct::scene::TransformDirtyQueue;
using duct::scene::Velocity;
using duct::scene::VelocityIntegrator;
using duct::time::SimulationStep;

// Two schedulers, one World: simulation writes Transform; render flushes
// Transform -> LocalToWorld. Proves the dual-domain handoff end to end.
TEST(DualDomainHandoff, SimulationMovementReachesRenderWorldMatrix) {
    World world;
    world.SetSingleton<TransformDirtyQueue>();
    auto& step = world.SetSingleton<SimulationStep>();
    step.fixedDeltaSeconds = 0.5F;

    // Entity moving at +2 units/s on X, starting at origin, dirty so the first
    // render flush establishes its baseline LocalToWorld.
    auto e = world.CreateEntity();
    (void)world.AddComponent<Transform>(e);
    (void)world.AddComponent<LocalToWorld>(e);
    (void)world.AddComponent<Velocity>(e, Velocity{{2.0F, 0.0F, 0.0F}});
    (void)world.AddComponent<TransformDirty>(e, TransformDirty{true});
    world.GetSingleton<TransformDirtyQueue>().Unwrap().get().entities.push_back(e);
    world.GetSingleton<TransformDirtyQueue>().Unwrap().get().queued.insert(e);

    // Simulation domain.
    VelocityIntegrator integrator(world);
    Scheduler simScheduler(world);
    simScheduler.RegisterSystem(Stage::Update, integrator);
    ASSERT_TRUE(simScheduler.Build().IsOk());

    // Render domain.
    ComputeWorldTransforms compute(world);
    Scheduler renderScheduler(world);
    renderScheduler.RegisterSystem(Stage::PostUpdate, compute);
    ASSERT_TRUE(renderScheduler.Build().IsOk());

    // Three fixed steps (0.5s each) then one render flush.
    for (int i = 0; i < 3; ++i) {
        ASSERT_TRUE(simScheduler.Execute().IsOk());
        // Scheduler::Execute() returning Ok is NOT sufficient: the integrator's
        // dirty-protocol side effect (scene::MarkTransformDirty) is fallible and
        // its failure surfaces only via LastError() (OnUpdate is nullary). Lock
        // that hidden path here so a green Execute() can't hide a broken handoff.
        ASSERT_TRUE(integrator.LastError().IsOk()) << integrator.LastError().GetMessage();
    }
    ASSERT_TRUE(renderScheduler.Execute().IsOk());

    // Authoritative Transform advanced 2.0 * 0.5 * 3 = 3.0 on X.
    const Transform& t = world.GetComponent<Transform>(e).Unwrap().get();
    ASSERT_FLOAT_EQ(t.position.x, 3.0F);

    // And the render world matrix reflects it (translation column).
    const LocalToWorld& ltw = world.GetComponent<LocalToWorld>(e).Unwrap().get();
    ASSERT_FLOAT_EQ(ltw.matrix.GetTranslation().x, 3.0F);
    ASSERT_FLOAT_EQ(ltw.matrix.GetTranslation().y, 0.0F);
    ASSERT_FLOAT_EQ(ltw.matrix.GetTranslation().z, 0.0F);
}
