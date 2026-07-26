#include "engine/rendering/render_core/frame_context.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_registry.h"
#include "engine/rendering/render_core/render_setup.h"

#include <gtest/gtest.h>

#include <optional>
#include <vector>

namespace {

using namespace duct;
using namespace duct::render;

[[nodiscard]] auto MakeOutput(RenderOutputKind kind = RenderOutputKind::Swapchain)
    -> RenderOutputDesc {
    RenderOutputDesc output;
    output.outputId = RenderOutputId{"main"};
    output.surfaceId = RenderSurfaceId{"surface"};
    output.kind = kind;
    output.format = rhi::Format::R8G8B8A8_UNorm;
    output.extent = RenderExtent2D{1280, 720};
    output.extentPolicy = RenderViewportExtentPolicy::SameFrameLayoutResolved;
    return output;
}

[[nodiscard]] auto MakeOutputSet(RenderOutputKind kind = RenderOutputKind::Swapchain)
    -> RenderOutputSetDesc {
    RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(MakeOutput(kind));
    return outputSet;
}

[[nodiscard]] auto MakeSetupDesc() -> RenderSetupDesc {
    RenderSetupDesc desc;
    desc.pipelineId = RenderPipelineId{"scene.forward"};
    desc.outputSet = MakeOutputSet();
    desc.capabilityRequest.required = {RenderCapability::SwapchainOutput};
    desc.capabilityRequest.optional = {RenderCapability::Multiview};
    desc.framesInFlight = FramesInFlightConfig{2, 1};
    return desc;
}

[[nodiscard]] auto MakeLifecycle(std::uint32_t maxFrames = 2, std::uint32_t cpuLead = 1)
    -> RenderFrameLifecycle {
    RenderFrameLifecycleDesc desc;
    desc.framesInFlight = FramesInFlightConfig{maxFrames, cpuLead};
    desc.ownerToken = OwnerThreadToken{42};
    auto lifecycle = RenderFrameLifecycle::Create(desc);
    EXPECT_TRUE(lifecycle.IsOk()) << lifecycle.GetError().Message();
    return std::move(lifecycle).Unwrap();
}

[[nodiscard]] auto MakeBeginDesc(OwnerThreadToken ownerToken = OwnerThreadToken{42})
    -> RenderFrameBeginDesc {
    RenderFrameBeginDesc desc;
    desc.kind = RenderFrameKind::Scene;
    desc.ownerToken = ownerToken;
    desc.outputSet = MakeOutputSet();
    return desc;
}

class RecordingRetirementWaiter final : public IFrameRetirementWaiter {
  public:
    [[nodiscard]] auto WaitForFrameRetirement(RenderFrameSerial serial) -> Result<void> override {
        waitedSerials.push_back(serial.value);
        if (failSerial.has_value() && failSerial->value == serial.value) {
            return Result<void>::Err(ErrorCode::BackendFailure,
                                     "RecordingRetirementWaiter configured failure",
                                     duct::ErrorSubsystem::Rendering);
        }
        return Result<void>::Ok();
    }

    std::vector<std::uint64_t> waitedSerials;
    std::optional<RenderFrameSerial> failSerial;
};

class FrontierRecordingSubscriber final : public IFrameRetirementSubscriber {
  public:
    explicit FrontierRecordingSubscriber(const RenderFrameLifecycle& lifecycle)
        : lifecycle_(lifecycle) {}

    void OnFrameSlotRetired(RenderFrameSlot, RenderFrameSerial serial) override {
        observedSerials.push_back(serial.value);
        observedFrontiers.push_back(lifecycle_.LastRetiredSerial().value);
        observedInFlightCounts.push_back(lifecycle_.InFlightCount());
    }

    void OnFrameSlotCanceled(RenderFrameSlot slot, RenderFrameSerial serial) override {
        canceledSlots.push_back(slot.value);
        canceledSerials.push_back(serial.value);
        cancellationFrontiers.push_back(lifecycle_.LastRetiredSerial().value);
        cancellationInFlightCounts.push_back(lifecycle_.InFlightCount());
    }

    std::vector<std::uint64_t> observedSerials;
    std::vector<std::uint64_t> observedFrontiers;
    std::vector<std::uint32_t> observedInFlightCounts;
    std::vector<std::uint32_t> canceledSlots;
    std::vector<std::uint64_t> canceledSerials;
    std::vector<std::uint64_t> cancellationFrontiers;
    std::vector<std::uint32_t> cancellationInFlightCounts;

  private:
    const RenderFrameLifecycle& lifecycle_;
};

void SubmitIdleFrame(RenderFrameLifecycle& lifecycle) {
    auto begin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto token = begin.Unwrap();
    auto serial = token.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << serial.GetError().Message();
    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(serial.Unwrap()).IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(serial.Unwrap()).IsOk());
}

} // namespace

TEST(RenderCoreSetup, RejectsInvalidSetupDescriptorStates) {
    const std::vector<RenderCapability> available = {RenderCapability::SwapchainOutput};

    RenderSetupDesc missingPipeline = MakeSetupDesc();
    missingPipeline.pipelineId = RenderPipelineId{};
    EXPECT_TRUE(ValidateRenderSetupDesc(missingPipeline, available).IsErr());

    RenderSetupDesc missingOutput = MakeSetupDesc();
    missingOutput.outputSet.outputs.clear();
    EXPECT_TRUE(ValidateRenderSetupDesc(missingOutput, available).IsErr());

    RenderSetupDesc invalidExtent = MakeSetupDesc();
    invalidExtent.outputSet.outputs[0].extent.width = 0;
    EXPECT_TRUE(ValidateRenderSetupDesc(invalidExtent, available).IsErr());

    RenderSetupDesc invalidFormat = MakeSetupDesc();
    invalidFormat.outputSet.outputs[0].format = rhi::Format::Undefined;
    EXPECT_TRUE(ValidateRenderSetupDesc(invalidFormat, available).IsErr());

    RenderSetupDesc impossibleResizePolicy = MakeSetupDesc();
    impossibleResizePolicy.outputSet.outputs[0].extentPolicy =
        RenderViewportExtentPolicy::OneFrameLatencyViewport;
    EXPECT_TRUE(ValidateRenderSetupDesc(impossibleResizePolicy, available).IsErr());
}

TEST(RenderCoreSetup, CapabilityNegotiationRecordsRequiredMissAndOptionalDowngrade) {
    RenderCapabilityRequest request;
    request.required = {RenderCapability::SwapchainOutput};
    request.optional = {RenderCapability::Multiview};

    auto report = NegotiateCapabilities(request, {RenderCapability::SwapchainOutput});
    ASSERT_TRUE(report.IsOk()) << report.GetError().Message();
    EXPECT_TRUE(report.Unwrap().Supports(RenderCapability::SwapchainOutput));
    EXPECT_EQ(report.Unwrap().downgradedOptional.size(), 1U);
    EXPECT_EQ(report.Unwrap().diagnostics.entries.size(), 1U);

    request.required = {RenderCapability::XRViewArrayOutput};
    auto missingRequired = NegotiateCapabilities(request, {RenderCapability::SwapchainOutput});
    EXPECT_TRUE(missingRequired.IsErr());
}

TEST(RenderCoreOutput, ViewportPolicyAndXRViewArrayAreValidated) {
    RenderOutputDesc sameFrameViewport = MakeOutput(RenderOutputKind::ViewportTexture);
    sameFrameViewport.surfaceId = RenderSurfaceId{};
    sameFrameViewport.extentPolicy = RenderViewportExtentPolicy::SameFrameLayoutResolved;
    EXPECT_TRUE(ValidateRenderOutput(sameFrameViewport, nullptr).IsOk());

    RenderOutputDesc oneFrameViewport = sameFrameViewport;
    oneFrameViewport.extentPolicy = RenderViewportExtentPolicy::OneFrameLatencyViewport;
    EXPECT_TRUE(ValidateRenderOutput(oneFrameViewport, nullptr).IsOk());

    RenderOutputDesc invalidSwapchain = MakeOutput(RenderOutputKind::Swapchain);
    invalidSwapchain.extentPolicy = RenderViewportExtentPolicy::OneFrameLatencyViewport;
    EXPECT_TRUE(ValidateRenderOutput(invalidSwapchain, nullptr).IsErr());

    RenderCapabilityReport xrCapabilities;
    xrCapabilities.enabled = {RenderCapability::XRViewArrayOutput, RenderCapability::Multiview};

    RenderOutputDesc xr = MakeOutput(RenderOutputKind::XRViewArray);
    xr.surfaceId = RenderSurfaceId{};
    xr.viewArray.requiresMultiview = true;
    xr.viewArray.views = {RenderViewDesc{RenderViewportId{"left"}},
                          RenderViewDesc{RenderViewportId{"right"}}};
    EXPECT_TRUE(ValidateRenderOutput(xr, &xrCapabilities).IsOk());

    xr.viewArray.views.resize(1);
    EXPECT_TRUE(ValidateRenderOutput(xr, &xrCapabilities).IsErr());

    RenderOutputDesc nonXr = MakeOutput(RenderOutputKind::ViewportTexture);
    nonXr.surfaceId = RenderSurfaceId{};
    nonXr.viewArray.views = {RenderViewDesc{RenderViewportId{"left"}},
                             RenderViewDesc{RenderViewportId{"right"}}};
    EXPECT_TRUE(ValidateRenderOutput(nonXr, nullptr).IsErr());
}

TEST(RenderCoreLifecycle, RejectsInvalidTransitionsAndDeviceLost) {
    auto lifecycle = MakeLifecycle();
    auto invalidToken = lifecycle.PrepareSubmission(FrameToken{});
    ASSERT_TRUE(invalidToken.IsErr());
    EXPECT_EQ(invalidToken.GetError().Code(), ErrorCode::InvalidData);
    auto invalidPresent = lifecycle.Present();
    ASSERT_TRUE(invalidPresent.IsErr());
    EXPECT_EQ(invalidPresent.GetError().Code(), ErrorCode::InvalidState);

    auto begin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    FrameToken token = begin.Unwrap();
    auto invalidGraphBuild = lifecycle.BeginGraphBuild(token);
    ASSERT_TRUE(invalidGraphBuild.IsErr());
    EXPECT_EQ(invalidGraphBuild.GetError().Code(), ErrorCode::InvalidState);
    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(RenderFrameSerial{1}).IsOk());
    auto repeatedConfirm = lifecycle.ConfirmGpuSubmission(RenderFrameSerial{1});
    ASSERT_TRUE(repeatedConfirm.IsErr());
    EXPECT_EQ(repeatedConfirm.GetError().Code(), ErrorCode::InvalidState);
    auto expiredAbort = lifecycle.Abort(token, RenderFrameAbortReason::ValidationFailed);
    ASSERT_TRUE(expiredAbort.IsErr());
    EXPECT_EQ(expiredAbort.GetError().Code(), ErrorCode::InvalidState);
    ASSERT_TRUE(lifecycle.Present().IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(RenderFrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{1}).IsOk());

    ASSERT_TRUE(lifecycle.NotifyDeviceLost("unit-test device lost").IsOk());
    EXPECT_TRUE(lifecycle.BeginFrame(MakeBeginDesc()).IsErr());
    EXPECT_FALSE(lifecycle.Diagnostics().entries.empty());
}

TEST(RenderCoreLifecycle, FrameTokenExpiresAfterPrepareAbortAndRetire) {
    auto lifecycle = MakeLifecycle();
    auto begin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    FrameToken token = begin.Unwrap();
    EXPECT_TRUE(token.GetFrameSlot().IsOk());
    EXPECT_TRUE(token.GetFrameSerial().IsOk());
    EXPECT_TRUE(token.GetResourceIdentity(RenderOutputId{"main"}).IsOk());
    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(RenderFrameSerial{1}).IsOk());
    auto expiredSlot = token.GetFrameSlot();
    ASSERT_TRUE(expiredSlot.IsErr());
    EXPECT_EQ(expiredSlot.GetError().Code(), ErrorCode::InvalidState);
    ASSERT_TRUE(lifecycle.RetireFrame(RenderFrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{1}).IsOk());

    auto abortBegin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(abortBegin.IsOk()) << abortBegin.GetError().Message();
    FrameToken abortToken = abortBegin.Unwrap();
    ASSERT_TRUE(lifecycle.Abort(abortToken, RenderFrameAbortReason::Shutdown).IsOk());
    auto expiredSerial = abortToken.GetFrameSerial();
    ASSERT_TRUE(expiredSerial.IsErr());
    EXPECT_EQ(expiredSerial.GetError().Code(), ErrorCode::InvalidState);
}

TEST(RenderCoreLifecycle, TaxonomySeparatesStateViolationsFromForeignInputs) {
    auto lifecycle = MakeLifecycle();
    auto foreignLifecycle = MakeLifecycle();
    auto foreignBegin = foreignLifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(foreignBegin.IsOk()) << foreignBegin.GetError().Message();

    auto foreignToken = lifecycle.AcquireOutputs(foreignBegin.Unwrap());
    ASSERT_TRUE(foreignToken.IsErr());
    EXPECT_EQ(foreignToken.GetError().Code(), ErrorCode::InvalidData);

    auto begin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto token = begin.Unwrap();

    auto cancelWrongPhase = lifecycle.CancelUnsubmittedFrame(RenderFrameSerial{1});
    ASSERT_TRUE(cancelWrongPhase.IsErr());
    EXPECT_EQ(cancelWrongPhase.GetError().Code(), ErrorCode::InvalidState);

    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    auto repeatedAcquire = lifecycle.AcquireOutputs(token);
    ASSERT_TRUE(repeatedAcquire.IsErr());
    EXPECT_EQ(repeatedAcquire.GetError().Code(), ErrorCode::InvalidState);

    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());
    auto mismatchedSerial = lifecycle.ConfirmGpuSubmission(RenderFrameSerial{2});
    ASSERT_TRUE(mismatchedSerial.IsErr());
    EXPECT_EQ(mismatchedSerial.GetError().Code(), ErrorCode::InvalidData);
}

TEST(RenderCoreLifecycle, BackPressureAndOwnerThreadPolicyAreContracts) {
    auto lifecycle = MakeLifecycle(1, 1);
    EXPECT_TRUE(lifecycle.BeginFrame(MakeBeginDesc(OwnerThreadToken{7})).IsErr());

    auto begin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    FrameToken token = begin.Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(RenderFrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(RenderFrameSerial{1}).IsOk());

    EXPECT_TRUE(lifecycle.BeginFrame(MakeBeginDesc()).IsErr());
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{1}).IsOk());
    EXPECT_TRUE(lifecycle.BeginFrame(MakeBeginDesc()).IsOk());
}

TEST(RenderCoreLifecycle, WaitBackPressurePolicyRequiresAndUsesExplicitRetirementWaiter) {
    RenderFrameLifecycleDesc invalidDesc;
    invalidDesc.framesInFlight = FramesInFlightConfig{1, 1};
    invalidDesc.ownerToken = OwnerThreadToken{42};
    invalidDesc.backPressurePolicy = FrameBackPressurePolicy::WaitForRetirement;
    EXPECT_TRUE(RenderFrameLifecycle::Create(invalidDesc).IsErr());

    RecordingRetirementWaiter waiter;
    RenderFrameLifecycleDesc desc = invalidDesc;
    desc.retirementWaiter = &waiter;
    auto lifecycleResult = RenderFrameLifecycle::Create(desc);
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    RenderFrameLifecycle lifecycle = std::move(lifecycleResult).Unwrap();

    auto begin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    FrameToken token = begin.Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(RenderFrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(RenderFrameSerial{1}).IsOk());

    auto secondBegin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(secondBegin.IsOk()) << secondBegin.GetError().Message();
    ASSERT_EQ(waiter.waitedSerials.size(), 1U);
    EXPECT_EQ(waiter.waitedSerials[0], 1U);
    EXPECT_EQ(secondBegin.Unwrap().GetFrameSerial().Unwrap().value, 2U);
}

TEST(RenderCoreLifecycle, ExplicitDrainWaitsForEveryInFlightFrameInOrder) {
    RecordingRetirementWaiter waiter;
    RenderFrameLifecycleDesc desc{};
    desc.framesInFlight = FramesInFlightConfig{2, 2};
    desc.backPressurePolicy = FrameBackPressurePolicy::WaitForRetirement;
    desc.ownerToken = OwnerThreadToken{42};
    desc.retirementWaiter = &waiter;
    auto lifecycleResult = RenderFrameLifecycle::Create(desc);
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    SubmitIdleFrame(lifecycle);
    SubmitIdleFrame(lifecycle);
    ASSERT_EQ(lifecycle.InFlightCount(), 2U);
    ASSERT_EQ(lifecycle.LastRetiredSerial().value, 0U);

    auto drained = lifecycle.DrainInFlightFrames();
    ASSERT_TRUE(drained.IsOk()) << drained.GetError().Message();
    EXPECT_EQ(waiter.waitedSerials, (std::vector<std::uint64_t>{1U, 2U}));
    EXPECT_EQ(lifecycle.InFlightCount(), 0U);
    EXPECT_EQ(lifecycle.LastRetiredSerial().value, 2U);
}

TEST(RenderCoreLifecycle, ExplicitDrainRejectsNonIdleState) {
    auto lifecycle = MakeLifecycle();
    auto begin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();

    auto drained = lifecycle.DrainInFlightFrames();
    EXPECT_TRUE(drained.IsErr());
    EXPECT_EQ(drained.GetError().Code(), ErrorCode::InvalidState);
}

TEST(RenderCoreLifecycle, DeviceLostTeardownAbandonsWithoutFabricatingRetirement) {
    auto lifecycle = MakeLifecycle();
    FrontierRecordingSubscriber subscriber(lifecycle);
    ASSERT_TRUE(lifecycle.RegisterRetirementSubscriber(&subscriber).IsOk());
    SubmitIdleFrame(lifecycle);
    ASSERT_EQ(lifecycle.InFlightCount(), 1U);

    ASSERT_TRUE(lifecycle.NotifyDeviceLost("unit-test untrackable submission").IsOk());
    auto abandoned = lifecycle.AbandonDeviceLostFrames();

    ASSERT_TRUE(abandoned.IsOk()) << abandoned.GetError().Message();
    EXPECT_EQ(lifecycle.State(), RenderFrameLifecycleState::Destroyed);
    EXPECT_EQ(lifecycle.InFlightCount(), 0U);
    EXPECT_EQ(lifecycle.LastRetiredSerial().value, 0U);
    EXPECT_TRUE(subscriber.observedSerials.empty());
    EXPECT_TRUE(subscriber.canceledSerials.empty());
    EXPECT_TRUE(lifecycle.DrainInFlightFrames().IsErr());
    EXPECT_TRUE(lifecycle.AbandonDeviceLostFrames().IsErr());
    ASSERT_GE(lifecycle.Diagnostics().entries.size(), 2U);
}

TEST(RenderCoreLifecycle, DeviceLostAbandonRejectsHealthyLifecycle) {
    auto lifecycle = MakeLifecycle();

    auto abandoned = lifecycle.AbandonDeviceLostFrames();

    EXPECT_TRUE(abandoned.IsErr());
    EXPECT_EQ(abandoned.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_EQ(lifecycle.State(), RenderFrameLifecycleState::Idle);
}

TEST(RenderCoreLifecycle, DrainWaitFailureLeavesRemainingFramesAndFrontierUntouched) {
    RecordingRetirementWaiter waiter;
    waiter.failSerial = RenderFrameSerial{1};
    RenderFrameLifecycleDesc desc{};
    desc.framesInFlight = FramesInFlightConfig{2, 2};
    desc.backPressurePolicy = FrameBackPressurePolicy::WaitForRetirement;
    desc.ownerToken = OwnerThreadToken{42};
    desc.retirementWaiter = &waiter;
    auto lifecycleResult = RenderFrameLifecycle::Create(desc);
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto lifecycle = std::move(lifecycleResult).Unwrap();

    SubmitIdleFrame(lifecycle);
    SubmitIdleFrame(lifecycle);
    auto drained = lifecycle.DrainInFlightFrames();

    EXPECT_TRUE(drained.IsErr());
    EXPECT_EQ(waiter.waitedSerials, (std::vector<std::uint64_t>{1U}));
    EXPECT_EQ(lifecycle.InFlightCount(), 2U);
    EXPECT_EQ(lifecycle.LastRetiredSerial().value, 0U);
}

TEST(RenderCoreLifecycle, OutOfOrderFenceRetirementDoesNotAdvanceFrontier) {
    auto lifecycle = MakeLifecycle(2, 2);
    SubmitIdleFrame(lifecycle);
    SubmitIdleFrame(lifecycle);

    auto outOfOrder = lifecycle.MarkGpuFenceRetired(RenderFrameSerial{2});
    EXPECT_TRUE(outOfOrder.IsErr());
    EXPECT_EQ(outOfOrder.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(lifecycle.InFlightCount(), 2U);
    EXPECT_EQ(lifecycle.LastRetiredSerial().value, 0U);

    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{1}).IsOk());
    EXPECT_EQ(lifecycle.InFlightCount(), 1U);
    EXPECT_EQ(lifecycle.LastRetiredSerial().value, 1U);
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{2}).IsOk());
    EXPECT_EQ(lifecycle.InFlightCount(), 0U);
    EXPECT_EQ(lifecycle.LastRetiredSerial().value, 2U);
}

TEST(RenderCoreLifecycle, SubscriberObservesCommittedRetirementFrontier) {
    auto lifecycle = MakeLifecycle(2, 2);
    FrontierRecordingSubscriber subscriber(lifecycle);
    ASSERT_TRUE(lifecycle.RegisterRetirementSubscriber(&subscriber).IsOk());

    SubmitIdleFrame(lifecycle);
    SubmitIdleFrame(lifecycle);
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{2}).IsOk());

    EXPECT_EQ(subscriber.observedSerials, (std::vector<std::uint64_t>{1U, 2U}));
    EXPECT_EQ(subscriber.observedFrontiers, (std::vector<std::uint64_t>{1U, 2U}));
    EXPECT_EQ(subscriber.observedInFlightCounts, (std::vector<std::uint32_t>{1U, 0U}));
    EXPECT_TRUE(lifecycle.UnregisterRetirementSubscriber(&subscriber).IsOk());
}

TEST(RenderCoreLifecycle, CancelUnsubmittedFrameReleasesExactSlotWithoutAdvancingGpuFrontier) {
    auto lifecycle = MakeLifecycle(2, 2);
    FrontierRecordingSubscriber subscriber(lifecycle);
    ASSERT_TRUE(lifecycle.RegisterRetirementSubscriber(&subscriber).IsOk());

    SubmitIdleFrame(lifecycle);
    auto secondBegin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(secondBegin.IsOk()) << secondBegin.GetError().Message();
    auto secondToken = secondBegin.Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(secondToken).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(secondToken).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(secondToken).IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(RenderFrameSerial{2}).IsOk());
    ASSERT_EQ(lifecycle.InFlightCount(), 2U);

    auto canceled = lifecycle.CancelUnsubmittedFrame(RenderFrameSerial{2});
    ASSERT_TRUE(canceled.IsOk()) << canceled.GetError().Message();
    EXPECT_EQ(lifecycle.InFlightCount(), 1U);
    EXPECT_EQ(lifecycle.LastRetiredSerial().value, 0U);
    EXPECT_EQ(subscriber.canceledSlots, (std::vector<std::uint32_t>{1U}));
    EXPECT_EQ(subscriber.canceledSerials, (std::vector<std::uint64_t>{2U}));
    EXPECT_EQ(subscriber.cancellationFrontiers, (std::vector<std::uint64_t>{0U}));
    EXPECT_EQ(subscriber.cancellationInFlightCounts, (std::vector<std::uint32_t>{1U}));
    EXPECT_TRUE(subscriber.observedSerials.empty());

    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{1}).IsOk());
    EXPECT_EQ(lifecycle.InFlightCount(), 0U);
    EXPECT_EQ(lifecycle.LastRetiredSerial().value, 1U);
    EXPECT_EQ(subscriber.observedSerials, (std::vector<std::uint64_t>{1U}));
}

TEST(RenderCoreLifecycle, InactiveAttemptKeepsResourceSlotWhileSerialRemainsMonotonic) {
    auto lifecycle = MakeLifecycle(2, 2);
    auto inactiveBegin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(inactiveBegin.IsOk()) << inactiveBegin.GetError().Message();
    auto inactiveToken = inactiveBegin.Unwrap();
    ASSERT_EQ(inactiveToken.GetFrameSlot().Unwrap().value, 0U);
    ASSERT_EQ(inactiveToken.GetFrameSerial().Unwrap().value, 1U);
    ASSERT_TRUE(lifecycle.Abort(inactiveToken, RenderFrameAbortReason::ResizeRequired).IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(RenderFrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.CancelUnsubmittedFrame(RenderFrameSerial{1}).IsOk());

    auto restoredBegin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(restoredBegin.IsOk()) << restoredBegin.GetError().Message();
    auto restoredToken = restoredBegin.Unwrap();
    EXPECT_EQ(restoredToken.GetFrameSlot().Unwrap().value, 0U);
    EXPECT_EQ(restoredToken.GetFrameSerial().Unwrap().value, 2U);
}

TEST(RenderCoreLifecycle, CancelRejectsConfirmedFrameAfterGlobalRetirement) {
    auto lifecycle = MakeLifecycle();
    SubmitIdleFrame(lifecycle);

    auto canceled = lifecycle.CancelUnsubmittedFrame(RenderFrameSerial{1});
    EXPECT_TRUE(canceled.IsErr());
    EXPECT_EQ(lifecycle.InFlightCount(), 1U);
    EXPECT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{1}).IsOk());
}

TEST(RenderCoreLifecycle, PreparedFrameCanRetireAndCancelWithoutGpuWork) {
    auto lifecycle = MakeLifecycle();
    auto begin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto token = begin.Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());
    EXPECT_EQ(lifecycle.State(), RenderFrameLifecycleState::SubmissionPrepared);
    EXPECT_TRUE(token.GetFrameSerial().IsErr());
    ASSERT_TRUE(lifecycle.RetireFrame(RenderFrameSerial{1}).IsOk());
    ASSERT_TRUE(lifecycle.CancelUnsubmittedFrame(RenderFrameSerial{1}).IsOk());
    EXPECT_EQ(lifecycle.InFlightCount(), 0U);
    EXPECT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{1}).IsErr());
}

TEST(RenderCoreLifecycle, ConfirmRequiresExactActiveSerialAndCannotRepeat) {
    auto lifecycle = MakeLifecycle();
    auto begin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto token = begin.Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());

    auto mismatched = lifecycle.ConfirmGpuSubmission(RenderFrameSerial{2});
    ASSERT_TRUE(mismatched.IsErr());
    EXPECT_EQ(mismatched.GetError().Code(), ErrorCode::InvalidData);
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(RenderFrameSerial{1}).IsOk());
    auto repeated = lifecycle.ConfirmGpuSubmission(RenderFrameSerial{1});
    ASSERT_TRUE(repeated.IsErr());
    EXPECT_EQ(repeated.GetError().Code(), ErrorCode::InvalidState);
}

TEST(RenderCoreLifecycle, PreparedFrameCannotPresentOrFenceRetire) {
    auto lifecycle = MakeLifecycle();
    auto begin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    auto token = begin.Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(token).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(token).IsOk());

    EXPECT_TRUE(lifecycle.Present().IsErr());
    EXPECT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{1}).IsErr());
}

TEST(RenderCoreLifecycle, CancelingPreparedSecondSlotPreservesConfirmedFirstSlot) {
    auto lifecycle = MakeLifecycle(2, 2);
    SubmitIdleFrame(lifecycle);

    auto secondBegin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(secondBegin.IsOk()) << secondBegin.GetError().Message();
    auto secondToken = secondBegin.Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(secondToken).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(secondToken).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(secondToken).IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(RenderFrameSerial{2}).IsOk());
    ASSERT_TRUE(lifecycle.CancelUnsubmittedFrame(RenderFrameSerial{2}).IsOk());

    EXPECT_EQ(lifecycle.InFlightCount(), 1U);
    EXPECT_TRUE(lifecycle.CancelUnsubmittedFrame(RenderFrameSerial{1}).IsErr());
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{1}).IsOk());
    EXPECT_EQ(lifecycle.InFlightCount(), 0U);
}

TEST(RenderCoreLifecycle, OlderPreparedSlotCanCancelAfterNewerSubmittedFrameRetires) {
    auto lifecycle = MakeLifecycle(2, 2);

    auto olderBegin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(olderBegin.IsOk()) << olderBegin.GetError().Message();
    auto olderToken = olderBegin.Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(olderToken).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(olderToken).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(olderToken).IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(RenderFrameSerial{1}).IsOk());

    auto newerBegin = lifecycle.BeginFrame(MakeBeginDesc());
    ASSERT_TRUE(newerBegin.IsOk()) << newerBegin.GetError().Message();
    auto newerToken = newerBegin.Unwrap();
    ASSERT_TRUE(lifecycle.AcquireOutputs(newerToken).IsOk());
    ASSERT_TRUE(lifecycle.BeginGraphBuild(newerToken).IsOk());
    ASSERT_TRUE(lifecycle.PrepareSubmission(newerToken).IsOk());
    ASSERT_TRUE(lifecycle.ConfirmGpuSubmission(RenderFrameSerial{2}).IsOk());
    ASSERT_TRUE(lifecycle.RetireFrame(RenderFrameSerial{2}).IsOk());

    auto canceled = lifecycle.CancelUnsubmittedFrame(RenderFrameSerial{1});
    ASSERT_TRUE(canceled.IsOk()) << canceled.GetError().Message();
    EXPECT_EQ(lifecycle.InFlightCount(), 1U);
    ASSERT_TRUE(lifecycle.MarkGpuFenceRetired(RenderFrameSerial{2}).IsOk());
    EXPECT_EQ(lifecycle.InFlightCount(), 0U);
}

TEST(RenderCoreRegistry, RejectsDuplicatesVersionMismatchAndMissingPluginIdentity) {
    RenderRegistryDescriptor descriptor;
    descriptor.entryId = RenderRegistryEntryId{"pipeline.scene"};
    descriptor.extensionDomain = "render.pipeline";
    descriptor.declaringModuleId = "duct_render_core_test";
    descriptor.declaringPluginId = "builtin";

    RenderRegistry registry;
    ASSERT_TRUE(registry.Register(descriptor).IsOk());
    EXPECT_TRUE(registry.Register(descriptor).IsErr());
    ASSERT_TRUE(registry.Find(RenderRegistryEntryId{"pipeline.scene"}).IsOk());
    EXPECT_EQ(
        registry.Find(RenderRegistryEntryId{"pipeline.scene"}).Unwrap().get().declaringPluginId,
        "builtin");

    RenderRegistryDescriptor badVersion = descriptor;
    badVersion.entryId = RenderRegistryEntryId{"pipeline.bad_version"};
    badVersion.descriptorVersion = 99;
    EXPECT_TRUE(ValidateRenderRegistryDescriptor(badVersion).IsErr());

    RenderRegistryDescriptor missingPlugin = descriptor;
    missingPlugin.entryId = RenderRegistryEntryId{"pipeline.missing_plugin"};
    missingPlugin.declaringPluginId.clear();
    EXPECT_TRUE(ValidateRenderRegistryDescriptor(missingPlugin).IsErr());
}

TEST(RenderCoreFrameContext, RejectsUndeclaredOrUndeclaredWriteResourceAccess) {
    FrameContext context;
    EXPECT_TRUE(context.AccessResource(1, FrameResourceAccess::Read).IsErr());

    FrameResourceDeclaration declaration;
    declaration.name = "SceneColor";
    declaration.handle = 1;
    declaration.state = rhi::ResourceState::UniformBuffer;
    declaration.access = FrameResourceAccess::Read;
    declaration.buffer = rhi::BufferHandle{1, 1};
    declaration.sizeBytes = 64;
    declaration.bufferUsage = rhi::BufferUsage::Uniform;
    ASSERT_TRUE(context.DeclareResource(declaration).IsOk());
    EXPECT_TRUE(context.AccessResource(1, FrameResourceAccess::Read).IsOk());
    EXPECT_TRUE(context.AccessResource(1, FrameResourceAccess::Write).IsErr());
}

TEST(RenderCoreFrameContext, ResolvesOnlyDeclaredScopedTextureViews) {
    FrameContext context;
    FrameResourceDeclaration declaration;
    declaration.name = "ViewportColor";
    declaration.handle = 7;
    declaration.state = rhi::ResourceState::ShaderRead;
    declaration.access = FrameResourceAccess::Read;
    declaration.texture = rhi::TextureHandle{42, 3};
    declaration.width = 1920;
    declaration.height = 1080;
    declaration.format = rhi::Format::R8G8B8A8_UNorm;
    ASSERT_TRUE(context.DeclareResource(declaration).IsOk());

    auto view = context.ResolveTexture(7, FrameResourceAccess::Read);

    ASSERT_TRUE(view.IsOk()) << view.GetError().Message();
    EXPECT_EQ(view.Unwrap().texture, rhi::TextureHandle(42, 3));
    EXPECT_EQ(view.Unwrap().width, 1920U);
    EXPECT_EQ(view.Unwrap().height, 1080U);
    EXPECT_TRUE(context.ResolveTexture(7, FrameResourceAccess::Write).IsErr());
    EXPECT_TRUE(context.ResolveTexture(8, FrameResourceAccess::Read).IsErr());
}

TEST(RenderCoreFrameContext, ResolvesOnlyDeclaredScopedBufferViews) {
    FrameContext context;
    FrameResourceDeclaration declaration;
    declaration.name = "FrameConstants";
    declaration.handle = 11;
    declaration.state = rhi::ResourceState::UniformBuffer;
    declaration.access = FrameResourceAccess::Read;
    declaration.buffer = rhi::BufferHandle{31, 2};
    declaration.sizeBytes = 256;
    declaration.bufferUsage = rhi::BufferUsage::Uniform;
    declaration.memoryUsage = rhi::MemoryUsage::GpuOnly;
    ASSERT_TRUE(context.DeclareResource(declaration).IsOk());

    auto view = context.ResolveBuffer(11, FrameResourceAccess::Read);

    ASSERT_TRUE(view.IsOk()) << view.GetError().Message();
    EXPECT_EQ(view.Unwrap().buffer, rhi::BufferHandle(31, 2));
    EXPECT_EQ(view.Unwrap().sizeBytes, 256U);
    EXPECT_EQ(view.Unwrap().usage, rhi::BufferUsage::Uniform);
    EXPECT_TRUE(context.ResolveBuffer(11, FrameResourceAccess::Write).IsErr());
    EXPECT_TRUE(context.ResolveBuffer(12, FrameResourceAccess::Read).IsErr());
    EXPECT_TRUE(context.ResolveTexture(11, FrameResourceAccess::Read).IsErr());
}

TEST(RenderCoreFrameContext, RejectsAmbiguousOrUndefinedResourceDeclarations) {
    FrameContext context;

    FrameResourceDeclaration missingKind;
    missingKind.name = "MissingKind";
    missingKind.handle = 101;
    missingKind.state = rhi::ResourceState::ShaderRead;
    missingKind.access = FrameResourceAccess::Read;
    EXPECT_TRUE(context.DeclareResource(missingKind).IsErr());

    FrameResourceDeclaration bothKinds;
    bothKinds.name = "BothKinds";
    bothKinds.handle = 102;
    bothKinds.state = rhi::ResourceState::ShaderRead;
    bothKinds.access = FrameResourceAccess::Read;
    bothKinds.texture = rhi::TextureHandle{1, 1};
    bothKinds.width = 16;
    bothKinds.height = 16;
    bothKinds.format = rhi::Format::R8G8B8A8_UNorm;
    bothKinds.buffer = rhi::BufferHandle{1, 1};
    bothKinds.sizeBytes = 64;
    bothKinds.bufferUsage = rhi::BufferUsage::Uniform;
    EXPECT_TRUE(context.DeclareResource(bothKinds).IsErr());

    FrameResourceDeclaration undefinedState = bothKinds;
    undefinedState.name = "UndefinedState";
    undefinedState.handle = 103;
    undefinedState.state = rhi::ResourceState::Undefined;
    undefinedState.buffer = {};
    EXPECT_TRUE(context.DeclareResource(undefinedState).IsErr());
}

TEST(RenderCoreFrameContext, RejectsAccessStateMismatch) {
    FrameContext context;

    FrameResourceDeclaration readFromWriteOnlyState;
    readFromWriteOnlyState.name = "ColorTargetAsRead";
    readFromWriteOnlyState.handle = 201;
    readFromWriteOnlyState.state = rhi::ResourceState::ColorAttachment;
    readFromWriteOnlyState.access = FrameResourceAccess::Read;
    readFromWriteOnlyState.texture = rhi::TextureHandle{2, 1};
    readFromWriteOnlyState.width = 128;
    readFromWriteOnlyState.height = 128;
    readFromWriteOnlyState.format = rhi::Format::R8G8B8A8_UNorm;
    EXPECT_TRUE(context.DeclareResource(readFromWriteOnlyState).IsErr());

    FrameResourceDeclaration writeToReadOnlyState = readFromWriteOnlyState;
    writeToReadOnlyState.name = "ShaderReadAsWrite";
    writeToReadOnlyState.handle = 202;
    writeToReadOnlyState.state = rhi::ResourceState::ShaderRead;
    writeToReadOnlyState.access = FrameResourceAccess::Write;
    EXPECT_TRUE(context.DeclareResource(writeToReadOnlyState).IsErr());

    FrameResourceDeclaration validWrite = readFromWriteOnlyState;
    validWrite.name = "ColorTarget";
    validWrite.handle = 203;
    validWrite.access = FrameResourceAccess::Write;
    ASSERT_TRUE(context.DeclareResource(validWrite).IsOk());
}

TEST(RenderCoreFrameContext, RejectsInvalidBufferDeclarations) {
    FrameContext context;
    FrameResourceDeclaration zeroSize;
    zeroSize.name = "InvalidBuffer";
    zeroSize.handle = 12;
    zeroSize.state = rhi::ResourceState::ShaderRead;
    zeroSize.access = FrameResourceAccess::Read;
    zeroSize.buffer = rhi::BufferHandle{32, 1};
    zeroSize.bufferUsage = rhi::BufferUsage::Storage;

    EXPECT_TRUE(context.DeclareResource(zeroSize).IsErr());

    FrameResourceDeclaration missingUsage = zeroSize;
    missingUsage.handle = 13;
    missingUsage.sizeBytes = 128;
    missingUsage.bufferUsage = rhi::BufferUsage::None;

    EXPECT_TRUE(context.DeclareResource(missingUsage).IsErr());
}

TEST(RenderCoreSnapshot, EditorCompositeOrderAndSnapshotImmutabilityAreExplicit) {
    auto order = BuildFrameParticipantOrder(RenderFrameKind::SceneWithUiComposite);
    ASSERT_TRUE(order.IsOk()) << order.GetError().Message();
    ASSERT_EQ(order.Unwrap().size(), 3U);
    EXPECT_EQ(order.Unwrap()[0], RenderFrameParticipant::UiLayoutPhase);
    EXPECT_EQ(order.Unwrap()[1], RenderFrameParticipant::SceneViewportPhase);
    EXPECT_EQ(order.Unwrap()[2], RenderFrameParticipant::UiDrawPhase);

    RenderOutputSetDesc outputSet = MakeOutputSet(RenderOutputKind::ViewportTexture);
    outputSet.outputs[0].surfaceId = RenderSurfaceId{};
    auto snapshot = CreateRenderFrameSnapshot(RenderFrameKind::SceneWithUiComposite,
                                              RenderFrameSerial{77}, outputSet, 0.016, 0.5);
    ASSERT_TRUE(snapshot.IsOk()) << snapshot.GetError().Message();

    outputSet.outputs[0].extent.width = 64;
    EXPECT_EQ(snapshot.Unwrap().outputSet.outputs[0].extent.width, 1280U);
    EXPECT_EQ(snapshot.Unwrap().participants[0], RenderFrameParticipant::UiLayoutPhase);
}
