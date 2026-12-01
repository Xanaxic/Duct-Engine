#include "engine/core/error/result_macros.h"
#include "engine/rendering/vulkan/vk_command_list.h"
#include "engine/rendering/vulkan/vk_device_internal.h"

#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::vulkan {

auto Device::CreatePresentationTarget(const platform::Window& window,
                                      const PresentationTargetDesc& desc)
    -> Result<PresentationTargetHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE || impl_->presentationOwner_ == nullptr) {
        return Result<PresentationTargetHandle>::Err(ErrorCode::NotInitialized,
                                                     "Vulkan device is not initialized",
                                                     ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("CreatePresentationTarget"),
            ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->presentationOwner_->HasActiveBatch()) {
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
                                                   "Vulkan device is not initialized",
                                                   ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->GetTargetInfo(target);
}

auto Device::NotifyPresentationTargetExtentChanged(PresentationTargetHandle target,
                                                   std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Vulkan device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->presentationOwner_->HasActiveBatch()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "NotifyPresentationTargetExtentChanged requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->NotifyTargetExtentChanged(target, width, height);
}

auto Device::BeginPresentationBatch(std::span<const PresentationTargetRequest> requests)
    -> Result<BeginPresentationBatchOutcome> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE || impl_->presentationOwner_ == nullptr) {
        return Result<BeginPresentationBatchOutcome>::Err(ErrorCode::NotInitialized,
                                                          "Vulkan device is not initialized",
                                                          ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("BeginPresentationBatch"),
            ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->presentationOwner_->HasActiveBatch()) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "A Vulkan presentation batch is already active",
            ErrorSubsystem::Rendering);
    }

    DUCT_TRY(impl_->presentationOwner_->PreflightBatch(requests));
    DUCT_TRY(impl_->frameExecutor_.PrepareFrameSlot());

    auto acquired = impl_->presentationOwner_->AcquirePreparedBatch(
        requests, impl_->frameExecutor_.GetCurrentFrameSlot());
    if (acquired.IsErr()) {
        impl_->frameExecutor_.CancelFrameSlotPreparation();
        return Result<BeginPresentationBatchOutcome>::Err(std::move(acquired).TakeError());
    }
    auto acquisition = std::move(acquired).Unwrap();
    if (acquisition.acquired.empty()) {
        impl_->frameExecutor_.CancelFrameSlotPreparation();
        return Result<BeginPresentationBatchOutcome>::Ok(PresentationBatchInactive{
            .unavailable = std::move(acquisition.unavailable),
            .failed = std::move(acquisition.failed),
        });
    }

    auto frame = impl_->frameExecutor_.ActivatePreparedFrame();
    if (frame.IsErr()) {
        impl_->RecordTrackingFailure(
            "Vulkan acquired presentation images but failed to activate the device frame");
        return Result<BeginPresentationBatchOutcome>::Err(std::move(frame).TakeError());
    }
    auto batchSerial = impl_->presentationOwner_->ActivatePreparedBatch(
        std::move(acquisition.acquiredTargets), std::move(acquisition.acquiredPresentFenceIndices));
    if (batchSerial.IsErr()) {
        impl_->RecordTrackingFailure(
            "Vulkan activated a frame but failed to retain presentation batch ownership");
        return Result<BeginPresentationBatchOutcome>::Err(std::move(batchSerial).TakeError());
    }
    return Result<BeginPresentationBatchOutcome>::Ok(PresentationBatchActive{
        .batch = CreatePresentationBatchToken(batchSerial.Unwrap()),
        .frame = frame.Unwrap(),
        .acquired = std::move(acquisition.acquired),
        .unavailable = std::move(acquisition.unavailable),
        .failed = std::move(acquisition.failed),
    });
}

auto Device::Impl::AbortActivePresentationBatch() -> Result<void> {
    auto aborted = [&]() -> Result<void> {
        // Abort normally submits work to return acquired images. A lost device instead keeps
        // native ownership until teardown; it cannot produce a completion proof.
        if (deviceLostObservers_.HasDeviceLost()) {
            return Result<void>::Err(ErrorCode::DeviceLost,
                                     DeviceLostMessage("AbortPresentationBatch"),
                                     ErrorSubsystem::Rendering);
        }
        DUCT_TRY_ASSIGN(auto sync, presentationOwner_->BuildAbortSynchronization(
                                       frameExecutor_.GetCurrentFrameSlot()));
        DUCT_TRY_ASSIGN(auto submitted, frameExecutor_.AbortFrame(sync.images, sync.waitSemaphores,
                                                                  sync.signalSemaphores));
        DUCT_TRY(presentationOwner_->SetAllActiveLayouts(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR));
        DUCT_TRY_ASSIGN(auto outcomes, presentationOwner_->PresentActiveTargets(submitted));
        std::optional<Error> failure;
        for (auto& outcome : outcomes) {
            if (auto* failed = std::get_if<FailedPresentationTarget>(&outcome)) {
                if (failure.has_value()) {
                    failure = std::move(*failure).WithRelated(std::move(failed->failure));
                } else {
                    failure = std::move(failed->failure);
                }
            }
        }
        if (failure.has_value()) {
            return Result<void>::Err(std::move(*failure));
        }
        return Result<void>::Ok();
    }();
    presentationOwner_->ClearActiveBatch();
    return aborted;
}

auto Device::AbortPresentationBatch(PresentationBatch&& batch) -> Result<void> {
    if (!impl_ || impl_->presentationOwner_ == nullptr ||
        !impl_->presentationOwner_->HasActiveBatch()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "AbortPresentationBatch requires an active batch",
                                 ErrorSubsystem::Rendering);
    }
    auto consumed = ConsumePresentationBatchToken(std::move(batch),
                                                  impl_->presentationOwner_->ActiveBatchSerial());
    if (consumed.IsErr()) {
        return consumed;
    }

    return impl_->AbortActivePresentationBatch();
}

auto Device::SubmitAndPresent(PresentationBatch&& batch, rhi::CommandList& cmdList)
    -> Result<SubmitPresentationBatchOutcome> {
    return SubmitAndPresentAfter(std::move(batch), cmdList, {});
}

auto Device::SubmitAndPresentAfter(PresentationBatch&& batch, rhi::CommandList& cmdList,
                                   std::span<const QueuePoint> waits)
    -> Result<SubmitPresentationBatchOutcome> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE || impl_->presentationOwner_ == nullptr) {
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::NotInitialized, "Vulkan SubmitAndPresent requires an initialized device",
            ErrorSubsystem::Rendering);
    }
    if (!impl_->frameExecutor_.IsFrameInProgress() ||
        !impl_->presentationOwner_->HasActiveBatch()) {
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "Vulkan SubmitAndPresent requires an active batch",
            ErrorSubsystem::Rendering);
    }
    auto consumed = ConsumePresentationBatchToken(std::move(batch),
                                                  impl_->presentationOwner_->ActiveBatchSerial());
    if (consumed.IsErr()) {
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(consumed).TakeError());
    }

    auto failBeforeSubmission = [this](Error failure) -> Result<SubmitPresentationBatchOutcome> {
        auto cleanup = impl_->AbortActivePresentationBatch();
        if (cleanup.IsErr()) {
            failure = std::move(failure).WithRelated(
                std::move(cleanup).TakeError().WithContext("cleaning up acquired Vulkan images"));
        }
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(failure));
    };

    if (IsDeviceLost()) {
        return failBeforeSubmission(Error(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("SubmitAndPresent"),
                                          ErrorSubsystem::Rendering));
    }
    if (!impl_->frameExecutor_.IsCurrentCommandList(cmdList)) {
        return failBeforeSubmission(
            Error(ErrorCode::InvalidState,
                  "SubmitAndPresent: command list not from the active Vulkan frame",
                  ErrorSubsystem::Rendering));
    }
    auto& vulkanCommandList = static_cast<CommandList&>(cmdList);
    if (!vulkanCommandList.IsExecutable()) {
        return failBeforeSubmission(Error(ErrorCode::InvalidState,
                                          "SubmitAndPresent: command list is not executable",
                                          ErrorSubsystem::Rendering));
    }

    // Successful submission destroys the command list before these layouts are committed.
    const auto pendingPresentationLayouts = vulkanCommandList.GetPendingPresentationLayouts();
    auto layoutValidation =
        impl_->presentationOwner_->ValidateActiveFinalLayouts(pendingPresentationLayouts);
    if (layoutValidation.IsErr()) {
        return failBeforeSubmission(std::move(layoutValidation).TakeError());
    }
    auto synchronization = impl_->presentationOwner_->BuildSubmitSynchronization(
        impl_->frameExecutor_.GetCurrentFrameSlot());
    if (synchronization.IsErr()) {
        return failBeforeSubmission(std::move(synchronization).TakeError());
    }
    auto sync = std::move(synchronization).Unwrap();

    const auto submittedFrame =
        impl_->frameExecutor_.GetFrameResourceContext().Unwrap().frameSerial;
    auto submitted =
        impl_->frameExecutor_.Submit(cmdList, sync.waitSemaphores, sync.signalSemaphores, waits);
    if (submitted.IsErr()) {
        Error failure = std::move(submitted).TakeError();
        if (impl_->frameExecutor_.IsFrameInProgress())
            return failBeforeSubmission(std::move(failure));
        const bool executionUncertain = failure.Code() == ErrorCode::DeviceLost;
        impl_->RecordTrackingFailure(
            "Vulkan queue submission failed after presentation images were acquired");
        impl_->presentationOwner_->ClearActiveBatch();
        if (executionUncertain)
            return Result<SubmitPresentationBatchOutcome>::Ok(
                UntrackableSubmission(std::move(failure)));
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(failure));
    }
    const GpuProgressValue submittedProgress = submitted.Unwrap();
    for (auto& pool : impl_->timestampPools_) {
        for (std::uint32_t index = 0; index < pool.count && pool.pool != VK_NULL_HANDLE; ++index) {
            if (pool.recordedSerials[index] == submittedFrame) {
                pool.progress[index] = submittedProgress;
            }
        }
    }
    auto finishUntrackable = [this](std::string message,
                                    Error cause) -> Result<SubmitPresentationBatchOutcome> {
        impl_->RecordTrackingFailure(message);
        impl_->presentationOwner_->ClearActiveBatch();
        return Result<SubmitPresentationBatchOutcome>::Ok(UntrackableSubmission(
            Error(ErrorCode::DeviceLost, std::move(message), ErrorSubsystem::Rendering)
                .WithRelated(std::move(cause))));
    };

    auto layouts = impl_->presentationOwner_->CommitActiveLayouts(pendingPresentationLayouts);
    if (layouts.IsErr()) {
        return finishUntrackable("Vulkan submitted work lost presentation layout ownership",
                                 std::move(layouts).TakeError());
    }
    auto targetOutcomes = impl_->presentationOwner_->PresentActiveTargets(submittedProgress);
    if (targetOutcomes.IsErr()) {
        return finishUntrackable("Vulkan GPU submission became untrackable during presentation",
                                 std::move(targetOutcomes).TakeError());
    }
    impl_->presentationOwner_->ClearActiveBatch();
    auto validated = SubmittedPresentationBatch::Create(submittedProgress, sync.acquiredTargets,
                                                        std::move(targetOutcomes).Unwrap());
    if (validated.IsErr()) {
        return finishUntrackable("Vulkan submitted batch produced an invalid target outcome set",
                                 std::move(validated).TakeError());
    }
    return Result<SubmitPresentationBatchOutcome>::Ok(std::move(validated).Unwrap());
}

auto Device::ReleasePresentationTarget(PresentationTargetHandle target)
    -> Result<PresentationTargetRetirementTicket> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<PresentationTargetRetirementTicket>::Err(ErrorCode::NotInitialized,
                                                               "Vulkan device is not initialized",
                                                               ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->presentationOwner_->HasActiveBatch()) {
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
                                                                "Vulkan device is not initialized",
                                                                ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->presentationOwner_->HasActiveBatch()) {
        return Result<PresentationRetirementServiceResult>::Err(
            ErrorCode::InvalidState,
            "ServicePresentationTargetRetirements requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }

    auto completedGpuProgress = impl_->frameExecutor_.PollCompletedGpuProgress();
    if (completedGpuProgress.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(
            std::move(completedGpuProgress).TakeError());
    }
    auto poll = impl_->presentationOwner_->PollRetirements(completedGpuProgress.Unwrap());
    if (poll.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(std::move(poll).TakeError());
    }
    auto retirementPoll = std::move(poll).Unwrap();
    if (retirementPoll.PresentQueueDrainRequired() &&
        mode == PresentationRetirementServiceMode::AllowPresentQueueDrain) {
        DUCT_TRY(impl_->presentationOwner_->DrainPresentQueue());
        auto refreshedGpuProgress = impl_->frameExecutor_.PollCompletedGpuProgress();
        if (refreshedGpuProgress.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(refreshedGpuProgress).TakeError());
        }
        auto completedDrain = impl_->presentationOwner_->CompleteSharedPresentQueueDrain(
            refreshedGpuProgress.Unwrap());
        if (completedDrain.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(completedDrain).TakeError());
        }
        retirementPoll = std::move(completedDrain).Unwrap();
    }
    return impl_->presentationOwner_->FinalizeRetirements(std::move(retirementPoll));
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

auto Device::ResolveActivePresentationImage(PresentationTargetHandle target) const
    -> Result<PresentationImageBinding> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<PresentationImageBinding>::Err(ErrorCode::NotInitialized,
                                                     "Vulkan device is not initialized",
                                                     ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->ResolveActiveImage(target);
}

auto Device::CommitActivePresentationImageLayout(PresentationTargetHandle target,
                                                 VkImageLayout layout) -> Result<void> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Vulkan device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->CommitActiveImageLayout(target, layout);
}

} // namespace duct::rhi::vulkan
