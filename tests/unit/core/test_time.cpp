#include "engine/core/time/fixed_step_accumulator.h"
#include "engine/core/time/game_clock.h"

#include <cmath>
#include <cstdint>
#include <limits>

#include <gtest/gtest.h>

using duct::time::FixedStepAccumulator;
using duct::time::GameClock;

namespace {

constexpr float kTick60 = 60.0F;
constexpr float kDt60 = 1.0F / 60.0F;
constexpr std::uint32_t kMaxSteps = 5;

} // namespace

TEST(FixedStepAccumulator, FixedDeltaMatchesTickRate) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    EXPECT_FLOAT_EQ(acc.FixedDeltaSeconds(), kDt60);
}

TEST(FixedStepAccumulator, SubStepFrameRunsZeroSteps) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    EXPECT_EQ(acc.Advance(kDt60 * 0.4F), 0U);
    EXPECT_EQ(acc.Advance(kDt60 * 0.7F), 1U);
}

TEST(FixedStepAccumulator, ExactStepRunsOnce) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    EXPECT_EQ(acc.Advance(kDt60), 1U);
}

TEST(FixedStepAccumulator, MultipleStepsCatchUp) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    EXPECT_EQ(acc.Advance(kDt60 * 3.0F), 3U);
}

TEST(FixedStepAccumulator, ZeroDeltaRunsNoSteps) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    EXPECT_EQ(acc.Advance(0.0F), 0U);
}

TEST(FixedStepAccumulator, NonFiniteAndNegativeDeltaIgnored) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(acc.Advance(-1.0F), 0U);
    EXPECT_EQ(acc.Advance(inf), 0U);
    EXPECT_EQ(acc.Advance(nan), 0U);
    EXPECT_EQ(acc.Advance(kDt60), 1U);
}

TEST(FixedStepAccumulator, SpiralOfDeathCapsStepsAndDropsBacklog) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    EXPECT_EQ(acc.Advance(kDt60 * 100.0F), kMaxSteps);
    EXPECT_EQ(acc.Advance(kDt60), 1U);
}

TEST(FixedStepAccumulator, InterpolationAlphaTracksRemainder) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    (void)acc.Advance(kDt60 * 1.5F);
    EXPECT_NEAR(acc.InterpolationAlpha(), 0.5F, 1e-4F);
}

TEST(FixedStepAccumulator, ResetClearsAccumulator) {
    FixedStepAccumulator acc{kTick60, kMaxSteps};
    (void)acc.Advance(kDt60 * 0.9F);
    acc.Reset();
    EXPECT_FLOAT_EQ(acc.InterpolationAlpha(), 0.0F);
}

TEST(FixedStepAccumulator, InvalidTickRateSanitized) {
    FixedStepAccumulator zero{0.0F, kMaxSteps};
    EXPECT_GT(zero.FixedDeltaSeconds(), 0.0F);
    EXPECT_TRUE(std::isfinite(zero.FixedDeltaSeconds()));

    FixedStepAccumulator negative{-30.0F, kMaxSteps};
    EXPECT_GT(negative.FixedDeltaSeconds(), 0.0F);

    FixedStepAccumulator tooHigh{1001.0F, kMaxSteps};
    EXPECT_FLOAT_EQ(tooHigh.FixedDeltaSeconds(), 1.0F / 1000.0F);
}

TEST(FixedStepAccumulator, ZeroMaxStepsClampedToOne) {
    FixedStepAccumulator acc{kTick60, 0U};
    EXPECT_EQ(acc.Advance(kDt60 * 10.0F), 1U);
}

TEST(GameClock, DefaultClockIsUnpausedScaleOne) {
    GameClock clock;
    EXPECT_FALSE(clock.IsPaused());
    EXPECT_FLOAT_EQ(clock.TimeScale(), 1.0F);

    const auto frame = clock.Advance(0.25F);
    EXPECT_FLOAT_EQ(frame.rawSeconds, 0.25F);
    EXPECT_FLOAT_EQ(frame.scaledSeconds, 0.25F);
    EXPECT_DOUBLE_EQ(frame.gameSeconds, 0.25);
    EXPECT_EQ(frame.frameIndex, 1U);
    EXPECT_DOUBLE_EQ(clock.TotalGameSeconds(), 0.25);
}

TEST(GameClock, RawDeltaVisibleWhilePausedScaledDeltaZero) {
    GameClock clock;
    clock.SetPaused(true);

    const auto frame = clock.Advance(0.5F);
    EXPECT_FLOAT_EQ(frame.rawSeconds, 0.5F);
    EXPECT_FLOAT_EQ(frame.scaledSeconds, 0.0F);
    EXPECT_DOUBLE_EQ(frame.gameSeconds, 0.0);
    EXPECT_EQ(frame.frameIndex, 1U);
    EXPECT_DOUBLE_EQ(clock.TotalGameSeconds(), 0.0);
}

TEST(GameClock, TimeScaleAppliesToScaledDeltaAndTotalGameTime) {
    GameClock clock;
    clock.SetTimeScale(0.5F);

    const auto first = clock.Advance(0.2F);
    const auto second = clock.Advance(0.4F);
    EXPECT_FLOAT_EQ(first.scaledSeconds, 0.1F);
    EXPECT_FLOAT_EQ(second.scaledSeconds, 0.2F);
    EXPECT_DOUBLE_EQ(clock.TotalGameSeconds(), 0.30000000447034836);
}

TEST(GameClock, ResetClearsTotalAndFrameIndex) {
    GameClock clock;
    (void)clock.Advance(0.2F);
    clock.Reset();

    EXPECT_DOUBLE_EQ(clock.TotalGameSeconds(), 0.0);
    const auto frame = clock.Advance(0.1F);
    EXPECT_EQ(frame.frameIndex, 1U);
    EXPECT_DOUBLE_EQ(frame.gameSeconds, 0.10000000149011612);
}

TEST(GameClock, NegativeAndNonFiniteDeltaDoesNotAdvance) {
    GameClock clock;
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();

    EXPECT_FLOAT_EQ(clock.Advance(-1.0F).scaledSeconds, 0.0F);
    EXPECT_FLOAT_EQ(clock.Advance(inf).scaledSeconds, 0.0F);
    EXPECT_FLOAT_EQ(clock.Advance(nan).scaledSeconds, 0.0F);
    EXPECT_DOUBLE_EQ(clock.TotalGameSeconds(), 0.0);
}

TEST(GameClock, ZeroScaleIsPauseLikeButDoesNotSetPaused) {
    GameClock clock;
    clock.SetTimeScale(0.0F);

    const auto frame = clock.Advance(0.5F);
    EXPECT_FALSE(clock.IsPaused());
    EXPECT_FLOAT_EQ(frame.rawSeconds, 0.5F);
    EXPECT_FLOAT_EQ(frame.scaledSeconds, 0.0F);
}

TEST(GameClock, InvalidScaleFailsLoudly) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            GameClock clock;
            clock.SetTimeScale(-1.0F);
        },
        "time scale must be finite and non-negative");

    EXPECT_DEATH(
        {
            GameClock clock;
            clock.SetTimeScale(std::numeric_limits<float>::quiet_NaN());
        },
        "time scale must be finite and non-negative");
}

TEST(TimeIntegration, ScaledGameDeltaDrivesFixedStepAccumulator) {
    GameClock clock;
    FixedStepAccumulator accumulator{kTick60, kMaxSteps};

    clock.SetTimeScale(0.5F);
    EXPECT_EQ(accumulator.Advance(clock.Advance(kDt60).scaledSeconds), 0U);
    EXPECT_EQ(accumulator.Advance(clock.Advance(kDt60).scaledSeconds), 1U);

    clock.SetPaused(true);
    EXPECT_EQ(accumulator.Advance(clock.Advance(kDt60 * 4.0F).scaledSeconds), 0U);
}
