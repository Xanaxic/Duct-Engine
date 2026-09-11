#include "engine/rendering/d3d12/d3d12_present_status.h"
#include "engine/rendering/d3d12/d3d12_presentation_target.h"

#include <gtest/gtest.h>

namespace {

using duct::ErrorCode;
using duct::rhi::PresentMode;
using duct::rhi::d3d12::ResolvePresentationBufferCount;
using duct::rhi::d3d12::ResolvePresentationMode;
using duct::rhi::d3d12::detail::ClassifyPresentResult;
using duct::rhi::d3d12::detail::PresentDisposition;
using duct::rhi::d3d12::detail::PresentationRetirementState;

TEST(D3D12PresentationTargetPolicy, BufferCountStaysWithinFlipModelBounds) {
    EXPECT_EQ(ResolvePresentationBufferCount(1), 2U);
    EXPECT_EQ(ResolvePresentationBufferCount(2), 2U);
    EXPECT_EQ(ResolvePresentationBufferCount(4), 4U);
    EXPECT_EQ(ResolvePresentationBufferCount(8), 8U);
    EXPECT_EQ(ResolvePresentationBufferCount(9), 8U);
}

TEST(D3D12PresentationTargetPolicy, PresentModeFallbackIsExplicitAndUnknownFailsClosed) {
    auto immediate = ResolvePresentationMode(PresentMode::Immediate);
    ASSERT_TRUE(immediate.IsOk()) << immediate.GetError().Message();
    EXPECT_EQ(immediate.Unwrap(), PresentMode::Immediate);

    auto fifo = ResolvePresentationMode(PresentMode::Fifo);
    ASSERT_TRUE(fifo.IsOk()) << fifo.GetError().Message();
    EXPECT_EQ(fifo.Unwrap(), PresentMode::Fifo);

    auto mailbox = ResolvePresentationMode(PresentMode::Mailbox);
    ASSERT_TRUE(mailbox.IsOk()) << mailbox.GetError().Message();
    EXPECT_EQ(mailbox.Unwrap(), PresentMode::Fifo);

    auto unknown = ResolvePresentationMode(static_cast<PresentMode>(0xFF));
    ASSERT_TRUE(unknown.IsErr());
    EXPECT_EQ(unknown.GetError().Code(), ErrorCode::InvalidData);
}

TEST(D3D12PresentStatus, OnlySOkProvesPresentedAndAdvancesBackBufferIndex) {
    const auto status = ClassifyPresentResult(S_OK);

    EXPECT_EQ(status.disposition, PresentDisposition::Presented);
    EXPECT_EQ(status.nativeResult, S_OK);
    EXPECT_TRUE(status.IsPresented());
    EXPECT_TRUE(status.ShouldRefreshBackBufferIndex());
    EXPECT_TRUE(status.RequiresWsiRetirement());
}

TEST(D3D12PresentStatus, OccludedIsNotPresentedDespiteSuccessfulHresult) {
    static_assert(SUCCEEDED(DXGI_STATUS_OCCLUDED));

    const auto status = ClassifyPresentResult(DXGI_STATUS_OCCLUDED);

    EXPECT_EQ(status.disposition, PresentDisposition::Occluded);
    EXPECT_EQ(status.nativeResult, DXGI_STATUS_OCCLUDED);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.ShouldRefreshBackBufferIndex());
    EXPECT_FALSE(status.RequiresWsiRetirement());
}

TEST(D3D12PresentStatus, StillDrawingIsTargetLocalNotPresented) {
    const auto status = ClassifyPresentResult(DXGI_ERROR_WAS_STILL_DRAWING);

    EXPECT_EQ(status.disposition, PresentDisposition::StillDrawing);
    EXPECT_EQ(status.nativeResult, DXGI_ERROR_WAS_STILL_DRAWING);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.ShouldRefreshBackBufferIndex());
    EXPECT_FALSE(status.RequiresWsiRetirement());
}

TEST(D3D12PresentStatus, UnknownSuccessfulHresultFailsClosedWithoutAdvancingIndex) {
    static_assert(SUCCEEDED(S_FALSE));

    const auto status = ClassifyPresentResult(S_FALSE);

    EXPECT_EQ(status.disposition, PresentDisposition::UnknownSuccess);
    EXPECT_EQ(status.nativeResult, S_FALSE);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.ShouldRefreshBackBufferIndex());
    EXPECT_TRUE(status.RequiresWsiRetirement());
}

TEST(D3D12PresentStatus, FailurePreservesNativeResultForErrorClassification) {
    const auto status = ClassifyPresentResult(DXGI_ERROR_DEVICE_REMOVED);

    EXPECT_EQ(status.disposition, PresentDisposition::Failed);
    EXPECT_EQ(status.nativeResult, DXGI_ERROR_DEVICE_REMOVED);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.ShouldRefreshBackBufferIndex());
    EXPECT_FALSE(status.RequiresWsiRetirement());
}

TEST(D3D12PresentationRetirementState, SharedQueueDrainWaitsForLatchedFrameLatencyCompletion) {
    PresentationRetirementState state;

    EXPECT_TRUE(state.CanDrainSharedPresentQueue());

    state.RequireWsiRetirement();
    EXPECT_FALSE(state.CanDrainSharedPresentQueue());

    state.ObserveFrameLatencyCompletion(false);
    EXPECT_FALSE(state.CanDrainSharedPresentQueue());

    state.ObserveFrameLatencyCompletion(true);
    EXPECT_TRUE(state.CanDrainSharedPresentQueue());

    state.ObserveFrameLatencyCompletion(false);
    EXPECT_TRUE(state.CanDrainSharedPresentQueue());
}

} // namespace
