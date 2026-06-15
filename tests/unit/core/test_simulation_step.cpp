#include "engine/core/time/simulation_step.h"

#include <gtest/gtest.h>

using duct::time::SimulationStep;

TEST(SimulationStep, DefaultsAreZeroedAndInert) {
    SimulationStep step;
    ASSERT_FLOAT_EQ(step.fixedDeltaSeconds, 0.0F);
    ASSERT_EQ(step.tick, 0U);
    ASSERT_FLOAT_EQ(step.interpolationAlpha, 0.0F);
}

TEST(SimulationStep, HoldsAssignedFields) {
    SimulationStep step;
    step.fixedDeltaSeconds = 1.0F / 60.0F;
    step.tick = 42U;
    step.interpolationAlpha = 0.25F;

    ASSERT_FLOAT_EQ(step.fixedDeltaSeconds, 1.0F / 60.0F);
    ASSERT_EQ(step.tick, 42U);
    ASSERT_FLOAT_EQ(step.interpolationAlpha, 0.25F);
}
