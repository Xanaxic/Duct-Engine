#include "engine/rendering/d3d12/d3d12_present_status.h"
#include "engine/rendering/d3d12/d3d12_presentation_target.h"

#include <gtest/gtest.h>

namespace {

using duct::ErrorCode;
using duct::rhi::PresentMode;
using duct::rhi::d3d12::ResolveD3D12PresentationBufferCount;
using duct::rhi::d3d12::ResolveD3D12PresentationMode;
using duct::rhi::d3d12::detail::ClassifyD3D12PresentResult;
using duct::rhi::d3d12::detail::D3D12PresentDisposition;
using duct::rhi::d3d12::detail::D3D12PresentationRetirementState;

TEST(D3D12PresentationTargetPolicy, BufferCountStaysWithinFlipModelBounds) {
    EXPECT_EQ(ResolveD3D12PresentationBufferCount(1), 2U);
    EXPECT_EQ(ResolveD3D12PresentationBufferCount(2), 2U);
    EXPECT_EQ(ResolveD3D12PresentationBufferCount(4), 4U);
    EXPECT_EQ(ResolveD3D12PresentationBufferCount(8), 8U);
    EXPECT_EQ(ResolveD3D12PresentationBufferCount(9), 8U);
}

TEST(D3D12PresentationTargetPolicy, PresentModeFallbackIsExplicitAndUnknownFailsClosed) {
    auto immediate = ResolveD3D12PresentationMode(PresentMode::Immediate);
    ASSERT_TRUE(immediate.IsOk()) << immediate.GetError().Message();
    EXPECT_EQ(immediate.Unwrap(), PresentMode::Immediate);

    auto fifo = ResolveD3D12PresentationMode(PresentMode::Fifo);
    ASSERT_TRUE(fifo.IsOk()) << fifo.GetError().Message();
    EXPECT_EQ(fifo.Unwrap(), PresentMode::Fifo);

    auto mailbox = ResolveD3D12PresentationMode(PresentMode::Mailbox);
    ASSERT_TRUE(mailbox.IsOk()) << mailbox.GetError().Message();
    EXPECT_EQ(mailbox.Unwrap(), PresentMode::Fifo);

    auto unknown = ResolveD3D12PresentationMode(static_cast<PresentMode>(0xFF));
    ASSERT_TRUE(unknown.IsErr());
    EXPECT_EQ(unknown.GetError().Code(), ErrorCode::InvalidData);
}

TEST(D3D12PresentStatus, OnlySOkProvesPresentedAndAdvancesBackBufferIndex) {
    const auto status = ClassifyD3D12PresentResult(S_OK);

    EXPECT_EQ(status.disposition, D3D12PresentDisposition::Presented);
    EXPECT_EQ(status.nativeResult, S_OK);
    EXPECT_TRUE(status.IsPresented());
    EXPECT_TRUE(status.ShouldRefreshBackBufferIndex());
    EXPECT_TRUE(status.RequiresWsiRetirement());
}

TEST(D3D12PresentStatus, OccludedIsNotPresentedDespiteSuccessfulHresult) {
    static_assert(SUCCEEDED(DXGI_STATUS_OCCLUDED));

    const auto status = ClassifyD3D12PresentResult(DXGI_STATUS_OCCLUDED);

    EXPECT_EQ(status.disposition, D3D12PresentDisposition::Occluded);
    EXPECT_EQ(status.nativeResult, DXGI_STATUS_OCCLUDED);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.ShouldRefreshBackBufferIndex());
    EXPECT_FALSE(status.RequiresWsiRetirement());
}

TEST(D3D12PresentStatus, StillDrawingIsTargetLocalNotPresented) {
    const auto status = ClassifyD3D12PresentResult(DXGI_ERROR_WAS_STILL_DRAWING);

    EXPECT_EQ(status.disposition, D3D12PresentDisposition::StillDrawing);
    EXPECT_EQ(status.nativeResult, DXGI_ERROR_WAS_STILL_DRAWING);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.ShouldRefreshBackBufferIndex());
    EXPECT_FALSE(status.RequiresWsiRetirement());
}

TEST(D3D12PresentStatus, UnknownSuccessfulHresultFailsClosedWithoutAdvancingIndex) {
    static_assert(SUCCEEDED(S_FALSE));

    const auto status = ClassifyD3D12PresentResult(S_FALSE);

    EXPECT_EQ(status.disposition, D3D12PresentDisposition::UnknownSuccess);
    EXPECT_EQ(status.nativeResult, S_FALSE);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.ShouldRefreshBackBufferIndex());
    EXPECT_TRUE(status.RequiresWsiRetirement());
}

TEST(D3D12PresentStatus, FailurePreservesNativeResultForErrorClassification) {
    const auto status = ClassifyD3D12PresentResult(DXGI_ERROR_DEVICE_REMOVED);

    EXPECT_EQ(status.disposition, D3D12PresentDisposition::Failed);
    EXPECT_EQ(status.nativeResult, DXGI_ERROR_DEVICE_REMOVED);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.ShouldRefreshBackBufferIndex());
    EXPECT_FALSE(status.RequiresWsiRetirement());
}

TEST(D3D12PresentationRetirementState, SharedQueueDrainWaitsForLatchedFrameLatencyCompletion) {
    D3D12PresentationRetirementState state;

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
