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

TEST(GpuProgress, RetirementTokenCarriesADeviceScopedFrontierAndFrameSerial) {
    const MockDevice device;
    const auto token = device.GraphicsRetirementToken({42}, 11);
    EXPECT_TRUE(token.IsValid());
    EXPECT_EQ(token.frontier.values[0], 42u);
    EXPECT_EQ(token.frontier.deviceGeneration, device.QueueDeviceGeneration());
    EXPECT_EQ(token.frameSerial, 11u);
    EXPECT_FALSE(device.GraphicsRetirementToken({}, 11).IsValid());
}

TEST(GpuProgress, FrontierRequiresEveryQueueAndRejectsForeignDevices) {
    using duct::rhi::Completed;
    using duct::rhi::FrontierAt;
    using duct::rhi::Join;
    const MockDevice device;
    const auto generation = device.QueueDeviceGeneration();
    const auto graphics = FrontierAt({GpuQueueClass::Graphics, 3, generation});
    const auto copy = FrontierAt({GpuQueueClass::Copy, 7, generation});
    const auto both = Join(graphics, copy);
    EXPECT_FALSE(Completed(graphics, both));
    EXPECT_FALSE(Completed(copy, both));
    EXPECT_EQ(Join(copy, graphics), both);
    EXPECT_TRUE(Completed(both, both));
    const MockDevice other;
    const auto foreign = FrontierAt({GpuQueueClass::Copy, 19, other.QueueDeviceGeneration()});
    EXPECT_FALSE(Completed(foreign, copy));
    EXPECT_FALSE((GpuRetirementToken{Join(foreign, copy)}).IsValid());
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

    auto beforeFrame =
        device.IssueCompletedRetirementToken(GpuQueueClass::Graphics, "before_frame");
    ASSERT_TRUE(beforeFrame.IsOk()) << beforeFrame.GetError().Message();

    auto begin = device.BeginPrimaryPresentationBatchForTest();
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto active = std::move(begin).Unwrap();
    auto duringFrame =
        device.IssueCompletedRetirementToken(GpuQueueClass::Graphics, "during_frame");
    EXPECT_TRUE(duringFrame.IsErr());
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());

    auto afterAbort = device.IssueCompletedRetirementToken(GpuQueueClass::Graphics, "after_abort");
    EXPECT_TRUE(afterAbort.IsOk()) << afterAbort.GetError().Message();
}

} // namespace
