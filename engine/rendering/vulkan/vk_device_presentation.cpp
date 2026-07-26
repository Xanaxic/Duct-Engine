#include "vk_command_list.h"
#include "vk_device_internal.h"

#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::vulkan {

auto VulkanDevice::CreatePresentationTarget(const platform::Window& window,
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

auto VulkanDevice::GetPresentationTargetInfo(PresentationTargetHandle target) const
    -> Result<PresentationTargetInfo> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<PresentationTargetInfo>::Err(ErrorCode::NotInitialized,
                                                   "Vulkan device is not initialized",
                                                   ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->GetTargetInfo(target);
}

auto VulkanDevice::NotifyPresentationTargetExtentChanged(PresentationTargetHandle target,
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

auto VulkanDevice::BeginPresentationBatch(std::span<const PresentationTargetRequest> requests)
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

    auto preflight = impl_->presentationOwner_->PreflightBatch(requests);
    if (preflight.IsErr()) {
        return Result<BeginPresentationBatchOutcome>::Err(std::move(preflight).TakeError());
    }
    auto preparedFrame = impl_->frameExecutor_.PrepareFrameSlot();
    if (preparedFrame.IsErr()) {
        return Result<BeginPresentationBatchOutcome>::Err(std::move(preparedFrame).TakeError());
    }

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
        impl_->RecordDeviceLost(
            "Vulkan acquired presentation images but failed to activate the device frame");
        return Result<BeginPresentationBatchOutcome>::Err(std::move(frame).TakeError());
    }
    auto batchSerial = impl_->presentationOwner_->ActivatePreparedBatch(
        std::move(acquisition.acquiredTargets), std::move(acquisition.acquiredPresentFenceIndices));
    if (batchSerial.IsErr()) {
        impl_->RecordDeviceLost(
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

auto VulkanDevice::AbortPresentationBatch(PresentationBatch&& batch) -> Result<void> {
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

    auto synchronization = impl_->presentationOwner_->BuildAbortSynchronization(
        impl_->frameExecutor_.GetCurrentFrameSlot());
    if (synchronization.IsErr()) {
        impl_->presentationOwner_->ClearActiveBatch();
        return Result<void>::Err(std::move(synchronization).TakeError());
    }
    auto sync = std::move(synchronization).Unwrap();
    auto submitted =
        impl_->frameExecutor_.AbortFrame(sync.images, sync.waitSemaphores, sync.signalSemaphores);
    if (submitted.IsErr()) {
        impl_->presentationOwner_->ClearActiveBatch();
        return Result<void>::Err(std::move(submitted).TakeError());
    }
    auto layouts = impl_->presentationOwner_->SetAllActiveLayouts(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    if (layouts.IsErr()) {
        impl_->presentationOwner_->ClearActiveBatch();
        return Result<void>::Err(std::move(layouts).TakeError());
    }
    auto presented = impl_->presentationOwner_->PresentActiveTargets(submitted.Unwrap());
    impl_->presentationOwner_->ClearActiveBatch();
    if (presented.IsErr()) {
        return Result<void>::Err(std::move(presented).TakeError());
    }
    for (auto& outcome : presented.Unwrap()) {
        if (auto* failure = std::get_if<FailedPresentationTarget>(&outcome)) {
            return Result<void>::Err(std::move(failure->failure));
        }
    }
    return Result<void>::Ok();
}

auto VulkanDevice::SubmitAndPresent(PresentationBatch&& batch, RHICommandList& cmdList)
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

    auto abortActiveFrame = [this]() -> Result<void> {
        auto synchronization = impl_->presentationOwner_->BuildAbortSynchronization(
            impl_->frameExecutor_.GetCurrentFrameSlot());
        if (synchronization.IsErr()) {
            return Result<void>::Err(std::move(synchronization).TakeError());
        }
        auto sync = std::move(synchronization).Unwrap();
        auto submitted = impl_->frameExecutor_.AbortFrame(sync.images, sync.waitSemaphores,
                                                          sync.signalSemaphores);
        if (submitted.IsErr()) {
            return Result<void>::Err(std::move(submitted).TakeError());
        }
        auto layouts =
            impl_->presentationOwner_->SetAllActiveLayouts(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        if (layouts.IsErr()) {
            return layouts;
        }
        auto presented = impl_->presentationOwner_->PresentActiveTargets(submitted.Unwrap());
        if (presented.IsErr()) {
            return Result<void>::Err(std::move(presented).TakeError());
        }
        return Result<void>::Ok();
    };
    auto failBeforeSubmission =
        [this, &abortActiveFrame](Error failure) -> Result<SubmitPresentationBatchOutcome> {
        auto cleanup = abortActiveFrame();
        impl_->presentationOwner_->ClearActiveBatch();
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
    auto& vulkanCommandList = static_cast<VulkanCommandList&>(cmdList);
    if (!vulkanCommandList.IsExecutable()) {
        return failBeforeSubmission(Error(ErrorCode::InvalidState,
                                          "SubmitAndPresent: command list is not executable",
                                          ErrorSubsystem::Rendering));
    }

    const auto& pendingPresentationLayouts = vulkanCommandList.GetPendingPresentationLayouts();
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

    auto submitted =
        impl_->frameExecutor_.Submit(cmdList, sync.waitSemaphores, sync.signalSemaphores);
    if (submitted.IsErr()) {
        Error failure = std::move(submitted).TakeError();
        impl_->RecordDeviceLost(
            "Vulkan queue submission failed after presentation images were acquired");
        impl_->presentationOwner_->ClearActiveBatch();
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(failure));
    }
    const GpuProgressValue submittedProgress = submitted.Unwrap();
    auto finishUntrackable = [this](std::string message,
                                    Error cause) -> Result<SubmitPresentationBatchOutcome> {
        impl_->RecordDeviceLost(message);
        impl_->presentationOwner_->ClearActiveBatch();
        return Result<SubmitPresentationBatchOutcome>::Ok(RhiUntrackableSubmission(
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

auto VulkanDevice::ReleasePresentationTarget(PresentationTargetHandle target)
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

auto VulkanDevice::ServicePresentationTargetRetirements(PresentationRetirementServiceMode mode)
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
        auto drained = impl_->presentationOwner_->DrainPresentQueue();
        if (drained.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(std::move(drained).TakeError());
        }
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

auto VulkanDevice::IsPresentationTargetRetired(PresentationTargetRetirementTicket ticket) const
    -> Result<bool> {
    if (!impl_ || impl_->presentationOwner_ == nullptr || !ticket.IsValid()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired requires a valid ticket",
                                 ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->IsTargetRetired(ticket);
}

auto VulkanDevice::ResolveActivePresentationImage(PresentationTargetHandle target) const
    -> Result<VulkanPresentationImageBinding> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<VulkanPresentationImageBinding>::Err(ErrorCode::NotInitialized,
                                                           "Vulkan device is not initialized",
                                                           ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->ResolveActiveImage(target);
}

auto VulkanDevice::CommitActivePresentationImageLayout(PresentationTargetHandle target,
                                                       VkImageLayout layout) -> Result<void> {
    if (!impl_ || impl_->presentationOwner_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Vulkan device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    return impl_->presentationOwner_->CommitActiveImageLayout(target, layout);
}

} // namespace duct::rhi::vulkan
