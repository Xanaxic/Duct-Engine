#include "engine/rendering/d3d12/d3d12_present_status.h"

#include <gtest/gtest.h>

namespace {

using duct::rhi::d3d12::detail::ClassifyD3D12PresentResult;
using duct::rhi::d3d12::detail::D3D12PresentDisposition;

TEST(D3D12PresentStatus, OnlySOkProvesPresentedAndAdvancesBackBufferIndex) {
    const auto status = ClassifyD3D12PresentResult(S_OK);

    EXPECT_EQ(status.disposition, D3D12PresentDisposition::Presented);
    EXPECT_EQ(status.nativeResult, S_OK);
    EXPECT_TRUE(status.IsPresented());
    EXPECT_TRUE(status.ShouldRefreshBackBufferIndex());
}

TEST(D3D12PresentStatus, OccludedIsNotPresentedDespiteSuccessfulHresult) {
    static_assert(SUCCEEDED(DXGI_STATUS_OCCLUDED));

    const auto status = ClassifyD3D12PresentResult(DXGI_STATUS_OCCLUDED);

    EXPECT_EQ(status.disposition, D3D12PresentDisposition::Occluded);
    EXPECT_EQ(status.nativeResult, DXGI_STATUS_OCCLUDED);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.ShouldRefreshBackBufferIndex());
}

TEST(D3D12PresentStatus, StillDrawingIsTargetLocalNotPresented) {
    const auto status = ClassifyD3D12PresentResult(DXGI_ERROR_WAS_STILL_DRAWING);

    EXPECT_EQ(status.disposition, D3D12PresentDisposition::StillDrawing);
    EXPECT_EQ(status.nativeResult, DXGI_ERROR_WAS_STILL_DRAWING);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.ShouldRefreshBackBufferIndex());
}

TEST(D3D12PresentStatus, UnknownSuccessfulHresultFailsClosedWithoutAdvancingIndex) {
    static_assert(SUCCEEDED(S_FALSE));

    const auto status = ClassifyD3D12PresentResult(S_FALSE);

    EXPECT_EQ(status.disposition, D3D12PresentDisposition::UnknownSuccess);
    EXPECT_EQ(status.nativeResult, S_FALSE);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.ShouldRefreshBackBufferIndex());
}

TEST(D3D12PresentStatus, FailurePreservesNativeResultForErrorClassification) {
    const auto status = ClassifyD3D12PresentResult(DXGI_ERROR_DEVICE_REMOVED);

    EXPECT_EQ(status.disposition, D3D12PresentDisposition::Failed);
    EXPECT_EQ(status.nativeResult, DXGI_ERROR_DEVICE_REMOVED);
    EXPECT_FALSE(status.IsPresented());
    EXPECT_FALSE(status.ShouldRefreshBackBufferIndex());
}

} // namespace
