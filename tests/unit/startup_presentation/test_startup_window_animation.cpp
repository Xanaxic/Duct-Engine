#include "engine/platform/startup_presentation/startup_window_animation.h"

#include "startup_window_test_support.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::startup_presentation::detail::kStartupActivityMaximumOpacity;
using duct::startup_presentation::detail::kStartupActivityMinimumOpacity;
using duct::startup_presentation::detail::kStartupAnimationFrameIntervalMilliseconds;
using duct::startup_presentation::detail::kStartupEllipsisStepMilliseconds;
using duct::startup_presentation::detail::StartupWindowAnimation;
using duct::startup_presentation::test::MakeSnapshot;

TEST(StartupWindowAnimation, CyclesEllipsisAndUsesLowFrequencyIdleDeadline) {
    auto created = StartupWindowAnimation::Create(MakeSnapshot(), 1'000);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto animation = std::move(created).Unwrap();

    auto initial = animation.Sample(1'000);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    EXPECT_EQ(initial.Unwrap().statusEllipsisCount, 0U);
    EXPECT_EQ(initial.Unwrap().nextTickMilliseconds, kStartupEllipsisStepMilliseconds);

    auto beforeBoundary = animation.Sample(1'399);
    ASSERT_TRUE(beforeBoundary.IsOk()) << beforeBoundary.GetError().Message();
    EXPECT_EQ(beforeBoundary.Unwrap().statusEllipsisCount, 0U);
    EXPECT_EQ(beforeBoundary.Unwrap().nextTickMilliseconds, 1U);

    auto firstDot = animation.Sample(1'400);
    ASSERT_TRUE(firstDot.IsOk()) << firstDot.GetError().Message();
    EXPECT_EQ(firstDot.Unwrap().statusEllipsisCount, 1U);
    EXPECT_EQ(animation.Sample(2'200).Unwrap().statusEllipsisCount, 3U);
    EXPECT_EQ(animation.Sample(2'600).Unwrap().statusEllipsisCount, 0U);
}

TEST(StartupWindowAnimation, RetargetsProgressWithoutJumpingRegressingOrRunningAhead) {
    auto created = StartupWindowAnimation::Create(MakeSnapshot(), 0);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto animation = std::move(created).Unwrap();

    auto half = MakeSnapshot(1);
    half.progressNumerator = 1;
    half.progressDenominator = 2;
    ASSERT_TRUE(animation.Update(half, 0).IsOk());
    EXPECT_DOUBLE_EQ(animation.Sample(0).Unwrap().progressFillFraction, 0.0);
    EXPECT_DOUBLE_EQ(animation.Sample(60).Unwrap().progressFillFraction, 0.25);

    auto threeQuarters = MakeSnapshot(2);
    threeQuarters.progressNumerator = 3;
    threeQuarters.progressDenominator = 4;
    ASSERT_TRUE(animation.Update(threeQuarters, 60).IsOk());
    EXPECT_DOUBLE_EQ(animation.Sample(60).Unwrap().progressFillFraction, 0.25);
    EXPECT_DOUBLE_EQ(animation.Sample(120).Unwrap().progressFillFraction, 0.5);
    EXPECT_DOUBLE_EQ(animation.Sample(180).Unwrap().progressFillFraction, 0.75);
    EXPECT_EQ(animation.Sample(120).Unwrap().nextTickMilliseconds, 6U);
    EXPECT_EQ(animation.Sample(179).Unwrap().nextTickMilliseconds, 1U);
}

TEST(StartupWindowAnimation, PulsesOnlyInsideTheNextUnearnedGateInterval) {
    auto created = StartupWindowAnimation::Create(MakeSnapshot(), 0);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto animation = std::move(created).Unwrap();

    auto snapshot = MakeSnapshot(1);
    snapshot.progressNumerator = 3;
    snapshot.progressDenominator = 10;
    snapshot.activityWithinCurrentGate = true;
    ASSERT_TRUE(animation.Update(snapshot, 0).IsOk());

    auto dim = animation.Sample(0);
    ASSERT_TRUE(dim.IsOk()) << dim.GetError().Message();
    EXPECT_DOUBLE_EQ(dim.Unwrap().progressFillFraction, 0.0);
    EXPECT_DOUBLE_EQ(dim.Unwrap().activityStartFraction, 0.3);
    EXPECT_DOUBLE_EQ(dim.Unwrap().activityEndFraction, 0.4);
    EXPECT_FLOAT_EQ(dim.Unwrap().activityOpacity, kStartupActivityMinimumOpacity);
    EXPECT_EQ(dim.Unwrap().nextTickMilliseconds, kStartupAnimationFrameIntervalMilliseconds);

    EXPECT_DOUBLE_EQ(animation.Sample(120).Unwrap().progressFillFraction, 0.3);
    auto bright = animation.Sample(400);
    ASSERT_TRUE(bright.IsOk()) << bright.GetError().Message();
    EXPECT_FLOAT_EQ(bright.Unwrap().activityOpacity, kStartupActivityMaximumOpacity);
    EXPECT_DOUBLE_EQ(bright.Unwrap().progressFillFraction, 0.3);

    auto precisionLimit = MakeSnapshot(2);
    precisionLimit.progressNumerator = std::numeric_limits<std::uint64_t>::max() - 1U;
    precisionLimit.progressDenominator = std::numeric_limits<std::uint64_t>::max();
    precisionLimit.activityWithinCurrentGate = true;
    ASSERT_TRUE(animation.Update(precisionLimit, 400).IsOk());
    auto collapsedGate = animation.Sample(400);
    ASSERT_TRUE(collapsedGate.IsOk()) << collapsedGate.GetError().Message();
    EXPECT_FALSE(collapsedGate.Unwrap().activityVisible);
}

TEST(StartupWindowAnimation, RejectsRegressingProgressAndMonotonicTimeViolations) {
    auto created = StartupWindowAnimation::Create(MakeSnapshot(), 100);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto animation = std::move(created).Unwrap();

    auto advanced = MakeSnapshot(1);
    advanced.progressNumerator = 1;
    advanced.progressDenominator = 2;
    ASSERT_TRUE(animation.Update(advanced, 100).IsOk());

    auto regressed = MakeSnapshot(2);
    regressed.progressNumerator = 1;
    regressed.progressDenominator = 3;
    auto rejected = animation.Update(regressed, 101);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), ErrorCode::InvalidData);

    auto timeRegression = animation.Sample(99);
    ASSERT_TRUE(timeRegression.IsErr());
    EXPECT_EQ(timeRegression.GetError().Code(), ErrorCode::InvalidState);
}

} // namespace
