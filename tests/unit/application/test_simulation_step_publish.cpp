#include "engine/application/game_loop.h"

#include "engine/core/time/simulation_step.h"
#include "engine/ecs/world.h"

#include <gtest/gtest.h>

using duct::app::game_loop::AcquireSimulationStep;
using duct::ecs::World;
using duct::time::SimulationStep;

// Regression guard for the SimulationStep publish lifecycle in the game loop.
// World::SetSingleton<T>() assigns a default-constructed T, so publishing dt/tick
// and the per-frame alpha through separate SetSingleton calls would zero each
// other. AcquireSimulationStep must get-or-create and let callers mutate fields
// independently. These tests lock the frame-level contract that the heavy
// scheduler/integrator wiring in game_loop::Run depends on.

TEST(SimulationStepPublish, FirstAcquireCreatesZeroedSingleton) {
    World world;
    auto& step = AcquireSimulationStep(world);
    EXPECT_FLOAT_EQ(step.fixedDeltaSeconds, 0.0F);
    EXPECT_EQ(step.tick, 0U);
    EXPECT_FLOAT_EQ(step.interpolationAlpha, 0.0F);
}

TEST(SimulationStepPublish, SecondAcquireReturnsSameInstanceNotReset) {
    World world;
    {
        auto& step = AcquireSimulationStep(world);
        step.fixedDeltaSeconds = 1.0F / 60.0F;
        step.tick = 7U;
    }
    // Re-acquire (as the alpha publish does) must NOT wipe dt/tick.
    auto& step = AcquireSimulationStep(world);
    EXPECT_FLOAT_EQ(step.fixedDeltaSeconds, 1.0F / 60.0F);
    EXPECT_EQ(step.tick, 7U);
}

// Frame with fixed steps: dt + tick written in the loop, alpha published after —
// alpha update must preserve dt/tick (the exact bug GPT review caught).
TEST(SimulationStepPublish, FrameWithStepsPreservesDtTickWhenAlphaPublished) {
    World world;
    constexpr float kDt = 1.0F / 120.0F;
    {
        auto& step = AcquireSimulationStep(world);
        step.fixedDeltaSeconds = kDt;
        step.tick = 41U; // last executed tick this frame
    }
    {
        auto& step = AcquireSimulationStep(world);
        step.interpolationAlpha = 0.25F;
    }
    auto& step = AcquireSimulationStep(world);
    EXPECT_FLOAT_EQ(step.fixedDeltaSeconds, kDt);
    EXPECT_EQ(step.tick, 41U);
    EXPECT_FLOAT_EQ(step.interpolationAlpha, 0.25F);
}

// Frame with ZERO fixed steps: alpha still refreshes every frame, but the dt/tick
// carried over from the previous frame must remain untouched.
TEST(SimulationStepPublish, ZeroStepFrameUpdatesAlphaButKeepsPriorDtTick) {
    World world;
    {
        auto& step = AcquireSimulationStep(world);
        step.fixedDeltaSeconds = 1.0F / 60.0F;
        step.tick = 100U;
        step.interpolationAlpha = 0.1F;
    }
    // Simulate a render-only frame: only alpha is republished.
    {
        auto& step = AcquireSimulationStep(world);
        step.interpolationAlpha = 0.9F;
    }
    auto& step = AcquireSimulationStep(world);
    EXPECT_FLOAT_EQ(step.fixedDeltaSeconds, 1.0F / 60.0F);
    EXPECT_EQ(step.tick, 100U);
    EXPECT_FLOAT_EQ(step.interpolationAlpha, 0.9F);
}
