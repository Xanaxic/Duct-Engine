#include "engine/rendering/d3d12/d3d12_frame_fence.h"

#include <gtest/gtest.h>

#include <limits>

namespace {

TEST(D3D12FenceCompletion, ClassifiesPendingAndCompletedMonotonicValues) {
    using duct::rhi::d3d12::ClassifyD3D12FenceCompletion;
    using duct::rhi::d3d12::D3D12FenceCompletionState;

    EXPECT_EQ(ClassifyD3D12FenceCompletion(10, 11), D3D12FenceCompletionState::Pending);
    EXPECT_EQ(ClassifyD3D12FenceCompletion(11, 11), D3D12FenceCompletionState::Completed);
    EXPECT_EQ(ClassifyD3D12FenceCompletion(12, 11), D3D12FenceCompletionState::Completed);
}

TEST(D3D12FenceCompletion, DeviceRemovalSentinelNeverMasqueradesAsCompletion) {
    const auto removed = (std::numeric_limits<std::uint64_t>::max)();

    EXPECT_EQ(duct::rhi::d3d12::ClassifyD3D12FenceCompletion(removed, 11),
              duct::rhi::d3d12::D3D12FenceCompletionState::DeviceRemoved);
}

TEST(D3D12FrameFenceTracker, RecordsFencePerFrameSlotWithoutImmediateWaitRequirement) {
    duct::rhi::d3d12::D3D12FrameFenceTracker tracker;
    tracker.Reset(2);

    EXPECT_EQ(tracker.PendingFenceValue(0), 0u);
    EXPECT_EQ(tracker.PendingFenceValue(1), 0u);

    auto first = tracker.MarkSubmitted(0, 11);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    EXPECT_EQ(tracker.PendingFenceValue(0), 11u);
    EXPECT_EQ(tracker.PendingFenceValue(1), 0u);

    auto second = tracker.MarkSubmitted(1, 12);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(tracker.PendingFenceValue(0), 11u);
    EXPECT_EQ(tracker.PendingFenceValue(1), 12u);
}

TEST(D3D12FrameFenceTracker, RetiresFrameSlotAfterWait) {
    duct::rhi::d3d12::D3D12FrameFenceTracker tracker;
    tracker.Reset(2);

    auto submitted = tracker.MarkSubmitted(0, 11);
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    auto retired = tracker.MarkRetired(0);
    ASSERT_TRUE(retired.IsOk()) << retired.GetError().Message();

    EXPECT_EQ(tracker.PendingFenceValue(0), 0u);
    EXPECT_EQ(tracker.PendingFenceValue(1), 0u);
}

TEST(D3D12FrameFenceTracker, RejectsZeroFenceValue) {
    duct::rhi::d3d12::D3D12FrameFenceTracker tracker;
    tracker.Reset(1);

    auto result = tracker.MarkSubmitted(0, 0);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(D3D12FrameFenceTracker, RejectsOutOfRangeFrameSlot) {
    duct::rhi::d3d12::D3D12FrameFenceTracker tracker;
    tracker.Reset(1);

    auto result = tracker.MarkSubmitted(1, 1);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(D3D12FrameSlotCount, NormalizesZeroAndAcceptsD3D12SwapchainLimit) {
    auto zero = duct::rhi::d3d12::ResolveD3D12FrameSlotCount(0);
    ASSERT_TRUE(zero.IsOk()) << zero.GetError().Message();
    EXPECT_EQ(zero.Unwrap(), 1u);

    auto max = duct::rhi::d3d12::ResolveD3D12FrameSlotCount(8);
    ASSERT_TRUE(max.IsOk()) << max.GetError().Message();
    EXPECT_EQ(max.Unwrap(), 8u);
}

TEST(D3D12FrameSlotCount, RejectsFrameSlotCountAboveD3D12SwapchainLimit) {
    auto result = duct::rhi::d3d12::ResolveD3D12FrameSlotCount(9);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
