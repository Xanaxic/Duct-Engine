#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <utility>

namespace {

using duct::rhi::FrameResourceContext;
using duct::tests::rendering::MockDevice;

// Minimal stub so we can pass an RHICommandList& to SubmitAndPresent.
// The mock never dereferences the argument, but a reference must be bindable.
class NullCommandList final : public duct::rhi::RHICommandList {
  public:
    auto Begin() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto End() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto BeginRendering(const duct::rhi::RenderingInfo&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto EndRendering() -> duct::Result<void> override { return duct::Result<void>::Ok(); }
    auto TransitionResources(std::span<const duct::rhi::ResourceBarrierDesc>)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto CopyTextureRegion(const duct::rhi::RenderingAttachmentTarget& source,
                           duct::rhi::TextureHandle destination,
                           const duct::rhi::TextureCopyRegion& region)
        -> duct::Result<void> override {
        return duct::rhi::ValidateTextureCopyRegion(source, destination, region);
    }
    auto SetPipeline(duct::rhi::PipelineHandle) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetViewport(const duct::rhi::Viewport&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetScissor(const duct::rhi::ScissorRect&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetVertexBuffer(duct::rhi::BufferHandle, std::uint64_t) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetIndexBuffer(duct::rhi::BufferHandle, std::uint64_t) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetBindGroup(std::uint32_t, duct::rhi::PipelineHandle, duct::rhi::BindGroupHandle)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto Draw(std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto DrawIndexed(std::uint32_t, std::uint32_t, std::uint32_t, std::int32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto PushConstants(duct::rhi::PipelineHandle, duct::rhi::ShaderStageMask, std::uint32_t,
                       std::span<const std::byte>) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
};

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

    NullCommandList cmdList;
    (void)device.SubmitAndPresent(std::move(active.batch), cmdList);

    const auto ctxResult = device.GetFrameResourceContext();
    EXPECT_TRUE(ctxResult.IsErr());
}

TEST(SubmitPresentationBatchOutcome, UntrackableSubmissionRequiresTerminalDeviceLostError) {
    duct::rhi::RhiUntrackableSubmission untrackable(duct::Error(
        duct::ErrorCode::DeviceLost, "test terminal submission", duct::ErrorSubsystem::Rendering));
    EXPECT_EQ(untrackable.GetError().Code(), duct::ErrorCode::DeviceLost);

    EXPECT_DEATH_IF_SUPPORTED(
        (void)duct::rhi::RhiUntrackableSubmission(duct::Error(
            duct::ErrorCode::BackendFailure, "not terminal", duct::ErrorSubsystem::Rendering)),
        "requires a terminal DeviceLost error");
}

} // namespace
