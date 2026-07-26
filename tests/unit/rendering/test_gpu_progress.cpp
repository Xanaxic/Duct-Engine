#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <utility>

namespace {

using duct::rhi::GpuProgressValue;
using duct::rhi::GpuQueueClass;
using duct::rhi::GpuRetirementToken;
using duct::tests::rendering::MockDevice;

TEST(GpuProgress, ProgressValuesAreMonotonicComparable) {
    constexpr GpuProgressValue first{7};
    constexpr GpuProgressValue second{8};

    static_assert(first < second);
    static_assert(second > first);
    static_assert(first.IsValid());
}

TEST(GpuProgress, RetirementTokenCarriesProgressQueueAndFrameSerial) {
    const GpuRetirementToken token{
        .queue = GpuQueueClass::Graphics,
        .progress = GpuProgressValue{42},
        .frameSerial = 11,
    };

    EXPECT_TRUE(token.IsValid());
    EXPECT_EQ(token.queue, GpuQueueClass::Graphics);
    EXPECT_EQ(token.progress.value, 42u);
    EXPECT_EQ(token.frameSerial, 11u);
}

TEST(GpuProgress, DeviceReportsSubmittedAndCompletedProgressSeparately) {
    MockDevice device;
    EXPECT_EQ(device.GetLastSubmittedGpuProgress().value, 0u);
    EXPECT_EQ(device.GetCompletedGpuProgress().value, 0u);

    device.MarkSubmittedGpuProgressForTest(GpuProgressValue{5});

    EXPECT_EQ(device.GetLastSubmittedGpuProgress().value, 5u);
    EXPECT_EQ(device.GetCompletedGpuProgress().value, 0u);
    EXPECT_FALSE(device.IsGpuProgressRetired(GpuProgressValue{5}));

    device.MarkCompletedGpuProgressForTest(GpuProgressValue{5});

    EXPECT_TRUE(device.IsGpuProgressRetired(GpuProgressValue{5}));
    EXPECT_FALSE(device.IsGpuProgressRetired(GpuProgressValue{6}));
}

TEST(GpuProgress, AlreadyCompletedTokenRequiresNoCurrentFrameInProgress) {
    MockDevice device;

    auto beforeFrame = device.IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        GpuQueueClass::Graphics, "before_frame");
    ASSERT_TRUE(beforeFrame.IsOk()) << beforeFrame.GetError().Message();

    auto begin = device.BeginPrimaryPresentationBatchForTest();
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto active = std::move(begin).Unwrap();
    auto duringFrame = device.IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        GpuQueueClass::Graphics, "during_frame");
    EXPECT_TRUE(duringFrame.IsErr());
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());

    auto afterAbort = device.IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        GpuQueueClass::Graphics, "after_abort");
    EXPECT_TRUE(afterAbort.IsOk()) << afterAbort.GetError().Message();
}

} // namespace
