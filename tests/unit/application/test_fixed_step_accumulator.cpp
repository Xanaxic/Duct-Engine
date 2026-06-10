#include "engine/application/fixed_step_accumulator.h"

#include <cmath>
#include <limits>

#include <gtest/gtest.h>

using duct::app::FixedStepAccumulator;

namespace {

constexpr float kTick60 = 60.0F;
constexpr float kDt60 = 1.0F / 60.0F;
constexpr std::uint32_t kMaxSteps = 5;

} // namespace

// Fixed delta is the reciprocal of the tick rate.
TEST(FixedStepAccumulator, FixedDeltaMatchesTickRate) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    EXPECT_FLOAT_EQ(acc.FixedDeltaSeconds(), kDt60);
}

// A frame shorter than one fixed step runs zero steps but banks the time.
TEST(FixedStepAccumulator, SubStepFrameRunsZeroSteps) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    EXPECT_EQ(acc.Advance(kDt60 * 0.4F), 0U);
    // Banked 0.4 of a step; another 0.7 crosses the threshold once.
    EXPECT_EQ(acc.Advance(kDt60 * 0.7F), 1U);
}

// Exactly one fixed step of time runs exactly one step.
TEST(FixedStepAccumulator, ExactStepRunsOnce) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    EXPECT_EQ(acc.Advance(kDt60), 1U);
}

// A frame worth several fixed steps runs that many steps (catch-up).
TEST(FixedStepAccumulator, MultipleStepsCatchUp) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    EXPECT_EQ(acc.Advance(kDt60 * 3.0F), 3U);
}

// A zero delta (e.g. the platform Timer's first tick) runs no steps.
TEST(FixedStepAccumulator, ZeroDeltaRunsNoSteps) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    EXPECT_EQ(acc.Advance(0.0F), 0U);
}

// Negative or non-finite deltas are ignored, not accumulated.
TEST(FixedStepAccumulator, NonFiniteAndNegativeDeltaIgnored) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(acc.Advance(-1.0F), 0U);
    EXPECT_EQ(acc.Advance(inf), 0U);
    EXPECT_EQ(acc.Advance(nan), 0U);
    // None of the bad deltas were banked.
    EXPECT_EQ(acc.Advance(kDt60), 1U);
}

// Spiral-of-death guard: a huge delta is capped at the per-frame budget and
// leftover time is discarded so the next frame starts clean.
TEST(FixedStepAccumulator, SpiralOfDeathCapsStepsAndDropsBacklog) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    // 100 steps' worth of time in one frame.
    EXPECT_EQ(acc.Advance(kDt60 * 100.0F), kMaxSteps);
    // Backlog was dropped: a normal frame now runs exactly one step.
    EXPECT_EQ(acc.Advance(kDt60), 1U);
}

// Interpolation alpha reflects the unconsumed fraction of a fixed step.
TEST(FixedStepAccumulator, InterpolationAlphaTracksRemainder) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    (void)acc.Advance(kDt60 * 1.5F); // one step consumed, 0.5 step banked
    EXPECT_NEAR(acc.InterpolationAlpha(), 0.5F, 1e-4F);
}

// Reset clears banked time.
TEST(FixedStepAccumulator, ResetClearsAccumulator) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    (void)acc.Advance(kDt60 * 0.9F);
    acc.Reset();
    EXPECT_FLOAT_EQ(acc.InterpolationAlpha(), 0.0F);
}

// Invalid tick rates are sanitized to a usable fixed delta (no div-by-zero).
TEST(FixedStepAccumulator, InvalidTickRateSanitized) {
    FixedStepAccumulator zero{0.0F, kMaxSteps};
    EXPECT_GT(zero.FixedDeltaSeconds(), 0.0F);
    EXPECT_TRUE(std::isfinite(zero.FixedDeltaSeconds()));

    FixedStepAccumulator negative{-30.0F, kMaxSteps};
    EXPECT_GT(negative.FixedDeltaSeconds(), 0.0F);
}

// A zero max-steps budget is clamped to at least one step.
TEST(FixedStepAccumulator, ZeroMaxStepsClampedToOne) {
    FixedStepAccumulator acc{kTick60, 0U};
    EXPECT_EQ(acc.Advance(kDt60 * 10.0F), 1U);
}
