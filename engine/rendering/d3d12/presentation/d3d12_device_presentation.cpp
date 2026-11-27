#include "engine/core/error/result_macros.h"
#include "engine/rendering/d3d12/d3d12_device_internal.h"

#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12 {

auto Device::Impl::ResolveActivePresentationTarget(PresentationTargetHandle handle,
                                                   const char* operation)
    -> Result<ActivePresentationTargetView> {
    if (presentationOwner_ == nullptr) {
        return Result<ActivePresentationTargetView>::Err(
            ErrorCode::NotInitialized, "D3D12 presentation owner is not initialized",
            ErrorSubsystem::Rendering);
    }
    return presentationOwner_->ResolveActiveTarget(handle, operation);
}

auto Device::CreatePresentationTarget(const platform::Window& window,
                                      const PresentationTargetDesc& desc)
    -> Result<PresentationTargetHandle> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<PresentationTargetHandle>::Err(ErrorCode::NotInitialized,
                                                     "D3D12 device is not initialized",
                                                     ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("CreatePresentationTarget"),
            ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->presentationOwner_->HasActiveBatch()) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::InvalidState,
            "CreatePresentationTarget requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->CreateFollowerTarget(window, desc);
}

auto Device::GetPresentationTargetInfo(PresentationTargetHandle target) const
    -> Result<PresentationTargetInfo> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<PresentationTargetInfo>::Err(ErrorCode::NotInitialized,
                                                   "D3D12 device is not initialized",
                                                   ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->GetTargetInfo(target);
}

auto Device::NotifyPresentationTargetExtentChanged(PresentationTargetHandle target,
                                                   std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized, "D3D12 device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->presentationOwner_->HasActiveBatch()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "NotifyPresentationTargetExtentChanged requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->NotifyTargetExtentChanged(target, width, height);
}

auto Device::BeginPresentationBatch(std::span<const PresentationTargetRequest> requests)
    -> Result<BeginPresentationBatchOutcome> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<BeginPresentationBatchOutcome>::Err(ErrorCode::NotInitialized,
                                                          "D3D12 device is not initialized",
                                                          ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("BeginPresentationBatch"),
            ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->presentationOwner_->HasActiveBatch()) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "D3D12 device already owns an active presentation batch",
            ErrorSubsystem::Rendering);
    }

    auto prepared =
        impl_->presentationOwner_->PrepareBatch(requests, impl_->RefreshCompletedGpuProgress());
    if (prepared.IsErr()) {
        return Result<BeginPresentationBatchOutcome>::Err(std::move(prepared).TakeError());
    }
    auto preparation = std::move(prepared).Unwrap();
    if (preparation.acquired.empty()) {
        return Result<BeginPresentationBatchOutcome>::Ok(PresentationBatchInactive{
            .unavailable = std::move(preparation.unavailable),
            .failed = std::move(preparation.failed),
        });
    }

    DUCT_TRY(impl_->BeginFrameExecution());
    auto frame = impl_->frameExecutor_.GetFrameResourceContext();
    if (frame.IsErr()) {
        impl_->AbortCurrentFrame();
        return Result<BeginPresentationBatchOutcome>::Err(std::move(frame).TakeError());
    }
    auto batchSerial =
        impl_->presentationOwner_->ActivatePreparedBatch(std::move(preparation.acquiredTargets));
    if (batchSerial.IsErr()) {
        impl_->AbortCurrentFrame();
        return Result<BeginPresentationBatchOutcome>::Err(std::move(batchSerial).TakeError());
    }
    return Result<BeginPresentationBatchOutcome>::Ok(PresentationBatchActive{
        .batch = CreatePresentationBatchToken(batchSerial.Unwrap()),
        .frame = frame.Unwrap(),
        .acquired = std::move(preparation.acquired),
        .unavailable = std::move(preparation.unavailable),
        .failed = std::move(preparation.failed),
    });
}

auto Device::AbortPresentationBatch(PresentationBatch&& batch) -> Result<void> {
    if (!impl_ || impl_->presentationOwner_ == nullptr ||
        !impl_->presentationOwner_->HasActiveBatch()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "D3D12 device has no active presentation batch",
                                 ErrorSubsystem::Rendering);
    }
    auto consumed = ConsumePresentationBatchToken(std::move(batch),
                                                  impl_->presentationOwner_->ActiveBatchSerial());
    if (consumed.IsErr()) {
        return consumed;
    }
    impl_->AbortCurrentFrame();
    impl_->frameExecutor_.CompleteFrame();
    impl_->presentationOwner_->ClearActiveBatch();
    return Result<void>::Ok();
}

auto Device::SubmitAndPresent(PresentationBatch&& batch, CommandList& cmdList)
    -> Result<SubmitPresentationBatchOutcome> {
    if (!impl_ || !impl_->device_ || impl_->presentationOwner_ == nullptr) {
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::NotInitialized, "D3D12 SubmitAndPresent requires an initialized device",
            ErrorSubsystem::Rendering);
    }
    if (!impl_->IsFrameInProgress() || !impl_->presentationOwner_->HasActiveBatch()) {
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "D3D12 SubmitAndPresent requires an active batch",
            ErrorSubsystem::Rendering);
    }

    auto consumed = ConsumePresentationBatchToken(std::move(batch),
                                                  impl_->presentationOwner_->ActiveBatchSerial());
    if (consumed.IsErr()) {
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(consumed).TakeError());
    }
    auto failBeforeSubmission = [this](Error error) -> Result<SubmitPresentationBatchOutcome> {
        impl_->AbortCurrentFrame();
        impl_->presentationOwner_->ClearActiveBatch();
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(error));
    };

    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return failBeforeSubmission(Error(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("SubmitAndPresent"),
                                          ErrorSubsystem::Rendering));
    }
    if (impl_->currentCommandList_ == nullptr) {
        return failBeforeSubmission(Error(ErrorCode::InvalidState,
                                          "SubmitAndPresent requires the current command list",
                                          ErrorSubsystem::Rendering));
    }
    if (&cmdList != impl_->currentCommandList_.get()) {
        return failBeforeSubmission(Error(
            ErrorCode::InvalidState, "SubmitAndPresent: command list not from the active frame",
            ErrorSubsystem::Rendering));
    }

    auto* d3d12CommandList = impl_->currentCommandList_.get();
    if (!d3d12CommandList->IsExecutable()) {
        return failBeforeSubmission(Error(ErrorCode::InvalidState,
                                          "SubmitAndPresent: command list is not executable",
                                          ErrorSubsystem::Rendering));
    }
    if (d3d12CommandList->FrameSerial() != impl_->FrameSerial()) {
        return failBeforeSubmission(Error(ErrorCode::InvalidState,
                                          "SubmitAndPresent: command list frame serial is stale",
                                          ErrorSubsystem::Rendering));
    }

    auto finishUntrackable = [this](std::string message,
                                    Error&& cause) -> Result<SubmitPresentationBatchOutcome> {
        auto failure = MakeUntrackableSubmissionError(
            impl_->deviceLostTracker_, std::move(message), std::move(cause),
            [this]() { return impl_->frameExecutor_.WaitForGpu(); });
        impl_->EndFrameAfterFailure();
        impl_->presentationOwner_->ClearActiveBatch();
        return Result<SubmitPresentationBatchOutcome>::Ok(
            UntrackableSubmission(std::move(failure)));
    };

    auto closeResult = impl_->frameExecutor_.CloseCurrentCommandList();
    if (closeResult.IsErr()) {
        return failBeforeSubmission(std::move(closeResult).TakeError());
    }
    auto executeResult = impl_->frameExecutor_.ExecuteCurrentCommandList();
    if (executeResult.IsErr()) {
        return failBeforeSubmission(std::move(executeResult).TakeError());
    }
    d3d12CommandList->MarkSubmitted();

    const auto activeTargets = impl_->presentationOwner_->ActiveTargets();
    const std::vector<PresentationTargetHandle> acquiredTargets(activeTargets.begin(),
                                                                activeTargets.end());
    auto presentResult = impl_->presentationOwner_->PresentActiveTargets();
    if (presentResult.IsErr()) {
        const bool deviceLost = presentResult.GetError().Code() == ErrorCode::DeviceLost;
        return finishUntrackable(deviceLost ? "D3D12 present failed after command submission"
                                            : "D3D12 submitted batch presentation tracking failed",
                                 std::move(presentResult).TakeError());
    }
    auto targetOutcomes = std::move(presentResult).Unwrap();

    auto signalResult =
        impl_->SignalFence("ID3D12CommandQueue::Signal(frame and presentation completion)");
    if (signalResult.IsErr()) {
        auto failure = RecordSubmittedFenceSignalFailure(
            impl_->deviceLostTracker_, std::move(signalResult).TakeError(),
            [this]() { return impl_->frameExecutor_.WaitForGpu(); });
        impl_->EndFrameAfterFailure();
        impl_->presentationOwner_->ClearActiveBatch();
        return Result<SubmitPresentationBatchOutcome>::Ok(
            UntrackableSubmission(std::move(failure)));
    }
    const std::uint64_t submittedFence = signalResult.Unwrap();
    const GpuProgressValue submittedProgress{submittedFence};
    impl_->frameExecutor_.MarkSubmittedProgress(submittedProgress);
    for (auto& pool : impl_->timestampPools_) {
        for (std::uint32_t index = 0; index < pool.count && pool.heap != nullptr; ++index) {
            if (pool.recordedSerials[index] == d3d12CommandList->FrameSerial()) {
                pool.progress[index] = submittedProgress;
            }
        }
    }

    for (AccelerationStructureHandle structure : d3d12CommandList->UsedAccelerationStructures()) {
        auto recordResult = impl_->registries_.accelerationStructures.Lookup(
            structure, "SubmitAndPresent acceleration structure");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list acceleration structure lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 acceleration structure lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (BufferHandle buffer : d3d12CommandList->UsedBuffers()) {
        auto recordResult = impl_->registries_.buffers.Lookup(buffer, "SubmitAndPresent buffer");
        if (recordResult.IsErr()) {
            return finishUntrackable("D3D12 submitted command list buffer lifetime tracking failed",
                                     std::move(recordResult)
                                         .TakeError()
                                         .WithContext("tracking submitted D3D12 buffer lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (TextureHandle texture : d3d12CommandList->UsedTextures()) {
        auto recordResult = impl_->registries_.textures.Lookup(texture, "SubmitAndPresent texture");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list texture lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 texture lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (PipelineHandle pipelineLayout : d3d12CommandList->UsedPipelineLayouts()) {
        auto recordResult = impl_->registries_.pipelineLayouts.Lookup(
            pipelineLayout, "SubmitAndPresent pipeline layout");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list pipeline layout lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 pipeline layout lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (PipelineHandle pipeline : d3d12CommandList->UsedGraphicsPipelines()) {
        auto recordResult =
            impl_->registries_.graphicsPipelines.Lookup(pipeline, "SubmitAndPresent pipeline");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list graphics pipeline lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 graphics pipeline lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (PipelineHandle pipeline : d3d12CommandList->UsedComputePipelines()) {
        auto recordResult =
            impl_->registries_.computePipelines.Lookup(pipeline, "SubmitAndPresent pipeline");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list compute pipeline lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 compute pipeline lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (BindGroupHandle bindGroup : d3d12CommandList->UsedBindGroups()) {
        auto recordResult = impl_->registries_.bindGroups.Lookup(bindGroup, "SubmitAndPresent");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list bind group lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 bind group lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    auto targetProgress = impl_->presentationOwner_->MarkActiveTargetsSubmitted(submittedProgress);
    if (targetProgress.IsErr()) {
        return finishUntrackable("D3D12 submitted batch lost a presentation completion owner",
                                 std::move(targetProgress).TakeError());
    }

    auto markResult = impl_->frameExecutor_.MarkCurrentFrameSubmitted(submittedFence);
    if (markResult.IsErr()) {
        return finishUntrackable("D3D12 submitted frame slot tracking failed",
                                 std::move(markResult)
                                     .TakeError()
                                     .WithContext("tracking the submitted D3D12 frame slot"));
    }
    impl_->CompleteSubmittedFrame();
    auto submitted = SubmittedPresentationBatch::Create(submittedProgress, acquiredTargets,
                                                        std::move(targetOutcomes));
    if (submitted.IsErr()) {
        return Result<SubmitPresentationBatchOutcome>::Ok(
            UntrackableSubmission(MakeUntrackableSubmissionError(
                impl_->deviceLostTracker_,
                "D3D12 submitted batch produced an invalid target outcome set",
                std::move(submitted).TakeError(),
                [this]() { return impl_->frameExecutor_.WaitForGpu(); })));
    }
    return Result<SubmitPresentationBatchOutcome>::Ok(std::move(submitted).Unwrap());
}

auto Device::ReleasePresentationTarget(PresentationTargetHandle target)
    -> Result<PresentationTargetRetirementTicket> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<PresentationTargetRetirementTicket>::Err(ErrorCode::NotInitialized,
                                                               "D3D12 device is not initialized",
                                                               ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->presentationOwner_->HasActiveBatch()) {
        return Result<PresentationTargetRetirementTicket>::Err(
            ErrorCode::InvalidState,
            "ReleasePresentationTarget requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->ReleaseTarget(target);
}

auto Device::ServicePresentationRetirements(PresentationRetirementServiceMode mode)
    -> Result<PresentationRetirementServiceResult> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<PresentationRetirementServiceResult>::Err(ErrorCode::NotInitialized,
                                                                "D3D12 device is not initialized",
                                                                ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->presentationOwner_->HasActiveBatch()) {
        return Result<PresentationRetirementServiceResult>::Err(
            ErrorCode::InvalidState,
            "ServicePresentationTargetRetirements requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }

    auto poll = impl_->presentationOwner_->PollRetirements(impl_->RefreshCompletedGpuProgress());
    if (poll.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(std::move(poll).TakeError());
    }
    auto result = poll.Unwrap();
    if (!result.presentQueueDrainRequired ||
        mode != PresentationRetirementServiceMode::AllowPresentQueueDrain) {
        return Result<PresentationRetirementServiceResult>::Ok(result);
    }

    auto drainReady = impl_->presentationOwner_->ObserveSharedPresentQueueDrainReadiness();
    if (drainReady.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(std::move(drainReady).TakeError());
    }
    if (!drainReady.Unwrap()) {
        return Result<PresentationRetirementServiceResult>::Ok(result);
    }

    DUCT_TRY(impl_->WaitForGpu());
    auto drained = impl_->presentationOwner_->CompleteSharedPresentQueueDrain(
        impl_->RefreshCompletedGpuProgress());
    if (drained.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(std::move(drained).TakeError());
    }
    const auto drainedResult = drained.Unwrap();
    result.retiredTicketCount += drainedResult.retiredTicketCount;
    result.presentQueueDrainRequired = drainedResult.presentQueueDrainRequired;
    return Result<PresentationRetirementServiceResult>::Ok(result);
}

auto Device::IsPresentationTargetRetired(PresentationTargetRetirementTicket ticket) const
    -> Result<bool> {
    if (!impl_ || impl_->presentationOwner_ == nullptr || !ticket.IsValid()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired requires a valid ticket",
                                 ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->IsTargetRetired(ticket);
}

} // namespace duct::rhi::d3d12
