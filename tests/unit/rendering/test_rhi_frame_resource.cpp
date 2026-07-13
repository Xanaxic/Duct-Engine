#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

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

// After a successful BeginFrame(), GetFrameResourceContext() must return Ok.
TEST(RhiFrameResource, ValidDuringFrame) {
    MockDevice device;
    const auto beginResult = device.BeginFrame();
    ASSERT_TRUE(beginResult.IsOk());

    const auto ctxResult = device.GetFrameResourceContext();
    EXPECT_TRUE(ctxResult.IsOk());
}

// After BeginFrame(), the returned context values must be consistent.
TEST(RhiFrameResource, ContextValuesConsistentAfterBeginFrame) {
    MockDevice device;
    device.SetFrameConfig(/*framesInFlight=*/3, /*currentFrameSlot=*/1);

    const auto beginResult = device.BeginFrame();
    ASSERT_TRUE(beginResult.IsOk());

    const auto ctxResult = device.GetFrameResourceContext();
    ASSERT_TRUE(ctxResult.IsOk());

    const FrameResourceContext ctx = ctxResult.Unwrap();
    EXPECT_EQ(ctx.frameSlot, 1u);
    EXPECT_EQ(ctx.framesInFlight, 3u);
    // frameSerial starts at 0 and is incremented to 1 by the first BeginFrame().
    EXPECT_EQ(ctx.frameSerial, 1u);
}

// frameSerial must increase monotonically across frames.
TEST(RhiFrameResource, FrameSerialIncrementsEachFrame) {
    MockDevice device;

    const auto begin1 = device.BeginFrame();
    ASSERT_TRUE(begin1.IsOk());
    const auto ctx1 = device.GetFrameResourceContext();
    ASSERT_TRUE(ctx1.IsOk());
    const std::uint64_t serial1 = ctx1.Unwrap().frameSerial;
    device.AbortFrame();

    const auto begin2 = device.BeginFrame();
    ASSERT_TRUE(begin2.IsOk());
    const auto ctx2 = device.GetFrameResourceContext();
    ASSERT_TRUE(ctx2.IsOk());
    const std::uint64_t serial2 = ctx2.Unwrap().frameSerial;
    device.AbortFrame();

    EXPECT_GT(serial2, serial1);
}

// GetFrameResourceContext() must return Err when no frame is in progress.
TEST(RhiFrameResource, InvalidBeforeAnyBeginFrame) {
    MockDevice device;
    const auto ctxResult = device.GetFrameResourceContext();
    EXPECT_TRUE(ctxResult.IsErr());
}

// After AbortFrame(), the context must be invalidated.
TEST(RhiFrameResource, InvalidAfterAbortFrame) {
    MockDevice device;
    const auto beginResult = device.BeginFrame();
    ASSERT_TRUE(beginResult.IsOk());

    device.AbortFrame();

    const auto ctxResult = device.GetFrameResourceContext();
    EXPECT_TRUE(ctxResult.IsErr());
}

// After SubmitAndPresent(), the context must be invalidated.
// The explicit submission outcome is not relevant here; what matters is that the
// frame-in-progress flag is cleared.
TEST(RhiFrameResource, InvalidAfterSubmitAndPresent) {
    MockDevice device;
    const auto beginResult = device.BeginFrame();
    ASSERT_TRUE(beginResult.IsOk());

    NullCommandList cmdList;
    (void)device.SubmitAndPresent(cmdList);

    const auto ctxResult = device.GetFrameResourceContext();
    EXPECT_TRUE(ctxResult.IsErr());
}

TEST(RhiSubmitAndPresentOutcome, TrackedAlternativesRequireAndExposeValidProgress) {
    constexpr duct::rhi::GpuProgressValue progress{7};

    const duct::rhi::RhiPresentedSubmission presented(progress);
    const duct::rhi::RhiSwapchainOutOfDateSubmission outOfDate(progress);
    const duct::rhi::RhiPresentFailedSubmission presentFailed(
        progress, duct::Error(duct::ErrorCode::BackendFailure, "test present failure",
                              duct::ErrorSubsystem::Rendering));

    EXPECT_EQ(presented.Progress(), progress);
    EXPECT_EQ(outOfDate.Progress(), progress);
    EXPECT_EQ(presentFailed.Progress(), progress);
    EXPECT_TRUE(presented.Progress().IsValid());
    EXPECT_TRUE(outOfDate.Progress().IsValid());
    EXPECT_TRUE(presentFailed.Progress().IsValid());
}

TEST(RhiSubmitAndPresentOutcome, InvalidTrackedProgressIsFatal) {
    EXPECT_DEATH_IF_SUPPORTED((void)duct::rhi::RhiPresentedSubmission({}),
                              "requires valid GPU progress");
    EXPECT_DEATH_IF_SUPPORTED((void)duct::rhi::RhiSwapchainOutOfDateSubmission({}),
                              "requires valid GPU progress");
    EXPECT_DEATH_IF_SUPPORTED(
        (void)duct::rhi::RhiPresentFailedSubmission(
            {}, duct::Error(duct::ErrorCode::BackendFailure, "test present failure",
                            duct::ErrorSubsystem::Rendering)),
        "requires valid GPU progress");
}

TEST(RhiSubmitAndPresentOutcome, UntrackableSubmissionRequiresTerminalDeviceLostError) {
    duct::rhi::RhiUntrackableSubmission untrackable(duct::Error(
        duct::ErrorCode::DeviceLost, "test terminal submission", duct::ErrorSubsystem::Rendering));
    EXPECT_EQ(untrackable.GetError().Code(), duct::ErrorCode::DeviceLost);

    EXPECT_DEATH_IF_SUPPORTED(
        (void)duct::rhi::RhiUntrackableSubmission(duct::Error(
            duct::ErrorCode::BackendFailure, "not terminal", duct::ErrorSubsystem::Rendering)),
        "requires a terminal DeviceLost error");
}

} // namespace
