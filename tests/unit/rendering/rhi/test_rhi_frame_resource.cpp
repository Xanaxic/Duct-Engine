#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <utility>

namespace {

using duct::rhi::FrameResourceContext;
using duct::tests::rendering::MockCommandList;
using duct::tests::rendering::MockDevice;

// ── FrameResourceContext validity contract ──────────────────────────

// After a successful presentation batch begin, GetFrameResourceContext() must return Ok.
TEST(RhiFrameResource, ValidDuringFrame) {
    MockDevice device;
    auto beginResult = device.BeginPrimaryPresentationBatchForTest();
    ASSERT_TRUE(beginResult.IsOk());
    auto active = std::move(beginResult).Unwrap();

    const auto ctxResult = device.GetFrameResourceContext();
    EXPECT_TRUE(ctxResult.IsOk());
    EXPECT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());
}

// After a presentation batch begins, the returned context values must be consistent.
TEST(RhiFrameResource, ContextValuesConsistentAfterBatchBegin) {
    MockDevice device;
    device.SetFrameConfig(/*framesInFlight=*/3, /*currentFrameSlot=*/1);

    auto beginResult = device.BeginPrimaryPresentationBatchForTest();
    ASSERT_TRUE(beginResult.IsOk());
    auto active = std::move(beginResult).Unwrap();

    const auto ctxResult = device.GetFrameResourceContext();
    ASSERT_TRUE(ctxResult.IsOk());

    const FrameResourceContext ctx = ctxResult.Unwrap();
    EXPECT_EQ(ctx.frameSlot, 1u);
    EXPECT_EQ(ctx.framesInFlight, 3u);
    // frameSerial starts at 0 and is incremented to 1 by the first active batch.
    EXPECT_EQ(ctx.frameSerial, 1u);
    EXPECT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());
}

// frameSerial must increase monotonically across frames.
TEST(RhiFrameResource, FrameSerialIncrementsEachFrame) {
    MockDevice device;

    auto begin1 = device.BeginPrimaryPresentationBatchForTest();
    ASSERT_TRUE(begin1.IsOk());
    auto active1 = std::move(begin1).Unwrap();
    const auto ctx1 = device.GetFrameResourceContext();
    ASSERT_TRUE(ctx1.IsOk());
    const std::uint64_t serial1 = ctx1.Unwrap().frameSerial;
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active1.batch)).IsOk());

    auto begin2 = device.BeginPrimaryPresentationBatchForTest();
    ASSERT_TRUE(begin2.IsOk());
    auto active2 = std::move(begin2).Unwrap();
    const auto ctx2 = device.GetFrameResourceContext();
    ASSERT_TRUE(ctx2.IsOk());
    const std::uint64_t serial2 = ctx2.Unwrap().frameSerial;
    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active2.batch)).IsOk());

    EXPECT_GT(serial2, serial1);
}

// GetFrameResourceContext() must return Err when no frame is in progress.
TEST(RhiFrameResource, InvalidBeforeAnyBeginFrame) {
    MockDevice device;
    const auto ctxResult = device.GetFrameResourceContext();
    EXPECT_TRUE(ctxResult.IsErr());
}

// After AbortPresentationBatch(), the context must be invalidated.
TEST(RhiFrameResource, InvalidAfterAbortPresentationBatch) {
    MockDevice device;
    auto beginResult = device.BeginPrimaryPresentationBatchForTest();
    ASSERT_TRUE(beginResult.IsOk());
    auto active = std::move(beginResult).Unwrap();

    ASSERT_TRUE(device.AbortPresentationBatch(std::move(active.batch)).IsOk());

    const auto ctxResult = device.GetFrameResourceContext();
    EXPECT_TRUE(ctxResult.IsErr());
}

// After SubmitAndPresent(), the context must be invalidated.
// The explicit submission outcome is not relevant here; what matters is that the
// frame-in-progress flag is cleared.
TEST(RhiFrameResource, InvalidAfterSubmitAndPresent) {
    MockDevice device;
    auto beginResult = device.BeginPrimaryPresentationBatchForTest();
    ASSERT_TRUE(beginResult.IsOk());
    auto active = std::move(beginResult).Unwrap();

    MockCommandList cmdList;
    (void)device.SubmitAndPresent(std::move(active.batch), cmdList);

    const auto ctxResult = device.GetFrameResourceContext();
    EXPECT_TRUE(ctxResult.IsErr());
}

TEST(SubmitPresentationBatchOutcome, UntrackableSubmissionRequiresTerminalDeviceLostError) {
    duct::rhi::UntrackableSubmission untrackable(duct::Error(
        duct::ErrorCode::DeviceLost, "test terminal submission", duct::ErrorSubsystem::Rendering));
    EXPECT_EQ(untrackable.GetError().Code(), duct::ErrorCode::DeviceLost);

    EXPECT_DEATH_IF_SUPPORTED(
        (void)duct::rhi::UntrackableSubmission(duct::Error(
            duct::ErrorCode::BackendFailure, "not terminal", duct::ErrorSubsystem::Rendering)),
        "requires a terminal DeviceLost error");
}

} // namespace
