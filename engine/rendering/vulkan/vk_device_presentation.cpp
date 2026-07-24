#include "vk_command_list.h"
#include "vk_device_internal.h"
#include "vk_swapchain_status.h"

#include "engine/platform/vulkan_surface.h"

#include <algorithm>
#include <cassert>
#include <limits>
#include <new>
#include <set>
#include <unordered_set>

namespace duct::rhi::vulkan {

using namespace device_detail;

auto VulkanDevice::Impl::CreatePresentFences(VulkanPresentationGeneration& generation)
    -> Result<void> {
    if (!presentFenceEnabled_) {
        return Result<void>::Ok();
    }
    if (!generation.swapchain.has_value() || generation.swapchain->GetImageCount() == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "CreatePresentFences requires a live Vulkan swapchain",
                                 ErrorSubsystem::Rendering);
    }
    const std::uint32_t initialFenceCount = generation.swapchain->GetImageCount();
    if (initialFenceCount > kMaxPresentFencesPerTarget) {
        return Result<void>::Err(
            ErrorCode::PoolExhausted,
            "Vulkan presentation image count exceeds the target-local presentation fence budget",
            ErrorSubsystem::Rendering);
    }
    generation.presentFences.reserve(kMaxPresentFencesPerTarget);
    generation.presentFencePending.reserve(kMaxPresentFencesPerTarget);
    generation.presentFences.assign(initialFenceCount, VK_NULL_HANDLE);
    generation.presentFencePending.assign(initialFenceCount, false);
    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    for (VkFence& fence : generation.presentFences) {
        const VkResult result = vkCreateFence(device_, &fenceInfo, nullptr, &fence);
        if (result != VK_SUCCESS) {
            DestroyPresentFences(generation);
            RecordVkFailure("vkCreateFence(presentation)", result);
            return Result<void>::Err(MakeVkError("vkCreateFence(presentation)", result));
        }
    }
    return Result<void>::Ok();
}

void VulkanDevice::Impl::DestroyPresentFences(VulkanPresentationGeneration& generation) noexcept {
    if (device_ != VK_NULL_HANDLE) {
        for (VkFence fence : generation.presentFences) {
            if (fence != VK_NULL_HANDLE) {
                vkDestroyFence(device_, fence, nullptr);
            }
        }
    }
    generation.presentFences.clear();
    generation.presentFencePending.clear();
}

auto VulkanDevice::Impl::CreatePresentationTargetRecord(const platform::Window& window,
                                                        const PresentationTargetDesc& desc,
                                                        bool allowPrimary,
                                                        VkSurfaceKHR existingSurface)
    -> Result<PresentationTargetHandle> {
    if (desc.pacingRole == PresentationPacingRole::PrimaryFramePacer && !allowPrimary) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::InvalidData,
            "CreatePresentationTarget accepts only Follower; the primary is factory-owned",
            ErrorSubsystem::Rendering);
    }
    auto reserved = presentationTargetRegistry_.ReserveCreation(
        window.Id(), ToBackendPacingRole(desc.pacingRole), desc.debugName);
    if (reserved.IsErr()) {
        return Result<PresentationTargetHandle>::Err(std::move(reserved).TakeError());
    }
    const auto backendHandle = reserved.Unwrap();
    const PresentationTargetHandle publicHandle = ToPublicTarget(backendHandle);
    VulkanPresentationRecord nativeRecord{};
    nativeRecord.surface = existingSurface;

    auto rollback = [&](Error root) -> Result<PresentationTargetHandle> {
        if (nativeRecord.activeGeneration != nullptr) {
            DestroyPresentFences(*nativeRecord.activeGeneration);
            nativeRecord.activeGeneration.reset();
        }
        if (nativeRecord.surface != VK_NULL_HANDLE && instance_.Get() != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_.Get(), nativeRecord.surface, nullptr);
            nativeRecord.surface = VK_NULL_HANDLE;
        }
        auto identityRollback = presentationTargetRegistry_.RollbackCreation(backendHandle);
        if (identityRollback.IsErr()) {
            root = std::move(root).WithRelated(std::move(identityRollback)
                                                   .TakeError()
                                                   .WithContext("rolling back target identity"));
        }
        return Result<PresentationTargetHandle>::Err(std::move(root));
    };

    if (nativeRecord.surface == VK_NULL_HANDLE) {
        auto surfaceResult = platform::CreateVulkanSurface(instance_.Get(), window);
        if (surfaceResult.IsErr()) {
            return rollback(std::move(surfaceResult).TakeError());
        }
        nativeRecord.surface = surfaceResult.Unwrap();
    }

    VkBool32 supportsPresent = VK_FALSE;
    const VkResult supportResult = vkGetPhysicalDeviceSurfaceSupportKHR(
        physicalDevice_, presentQueueFamily_, nativeRecord.surface, &supportsPresent);
    if (supportResult != VK_SUCCESS) {
        return rollback(MakeVkError("vkGetPhysicalDeviceSurfaceSupportKHR", supportResult));
    }
    if (supportsPresent != VK_TRUE) {
        return rollback(Error(ErrorCode::BackendFailure,
                              "Selected Vulkan present queue cannot present to this window",
                              ErrorSubsystem::Rendering));
    }

    auto framebufferSize = window.GetFramebufferSize();
    if (framebufferSize.IsErr()) {
        return rollback(std::move(framebufferSize).TakeError());
    }
    const auto [width, height] = framebufferSize.Unwrap();
    if (width == 0 || height == 0) {
        return rollback(Error(ErrorCode::SwapchainCreationFailed,
                              "Cannot create a Vulkan presentation target at zero extent",
                              ErrorSubsystem::Rendering));
    }
    auto swapchainResult = VulkanSwapchain::Create(
        physicalDevice_, device_, nativeRecord.surface, graphicsQueueFamily_, presentQueueFamily_,
        maxFramesInFlight_, desc.preferredPresentMode, width, height, desc.transferSource,
        maxFramesInFlight_);
    if (swapchainResult.IsErr()) {
        return rollback(std::move(swapchainResult).TakeError());
    }
    nativeRecord.activeGeneration = std::make_unique<VulkanPresentationGeneration>();
    nativeRecord.activeGeneration->swapchain.emplace(std::move(swapchainResult).Unwrap());
    nativeRecord.transferSource = desc.transferSource;
    auto fences = CreatePresentFences(*nativeRecord.activeGeneration);
    if (fences.IsErr()) {
        return rollback(std::move(fences).TakeError());
    }

    if (presentationTargets_.size() <= publicHandle.index) {
        presentationTargets_.resize(static_cast<std::size_t>(publicHandle.index) + 1U);
    }
    presentationTargets_[publicHandle.index] = std::move(nativeRecord);
    auto committed = presentationTargetRegistry_.CommitCreation(backendHandle);
    if (committed.IsErr()) {
        auto& stored = presentationTargets_[publicHandle.index];
        if (stored.activeGeneration != nullptr) {
            DestroyPresentFences(*stored.activeGeneration);
            stored.activeGeneration.reset();
        }
        if (stored.surface != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance_.Get(), stored.surface, nullptr);
        }
        stored = {};
        auto rolledBack = presentationTargetRegistry_.RollbackCreation(backendHandle);
        Error failure = std::move(committed).TakeError();
        if (rolledBack.IsErr()) {
            failure = std::move(failure).WithRelated(std::move(rolledBack).TakeError());
        }
        return Result<PresentationTargetHandle>::Err(std::move(failure));
    }
    if (desc.pacingRole == PresentationPacingRole::PrimaryFramePacer) {
        primaryPresentationTarget_ = publicHandle;
    }
    return Result<PresentationTargetHandle>::Ok(publicHandle);
}

auto VulkanDevice::Impl::ResolvePresentationRecord(PresentationTargetHandle handle,
                                                   const char* operation)
    -> Result<std::reference_wrapper<VulkanPresentationRecord>> {
    auto owner = ResolvePresentationOwnerRecord(handle, operation);
    if (owner.IsErr()) {
        return owner;
    }
    if (owner.Unwrap().get().activeGeneration == nullptr ||
        !owner.Unwrap().get().activeGeneration->swapchain.has_value()) {
        return Result<std::reference_wrapper<VulkanPresentationRecord>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation target has no active Vulkan generation",
            ErrorSubsystem::Rendering);
    }
    return owner;
}

auto VulkanDevice::Impl::ResolvePresentationOwnerRecord(PresentationTargetHandle handle,
                                                        const char* operation)
    -> Result<std::reference_wrapper<VulkanPresentationRecord>> {
    auto identity = presentationTargetRegistry_.ResolveLive(ToBackendTarget(handle), operation);
    if (identity.IsErr()) {
        return Result<std::reference_wrapper<VulkanPresentationRecord>>::Err(
            std::move(identity).TakeError());
    }
    if (handle.index >= presentationTargets_.size() ||
        presentationTargets_[handle.index].surface == VK_NULL_HANDLE) {
        return Result<std::reference_wrapper<VulkanPresentationRecord>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation identity has no native Vulkan target",
            ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<VulkanPresentationRecord>>::Ok(
        std::ref(presentationTargets_[handle.index]));
}

auto VulkanDevice::Impl::ResolveActivePresentationRecord(PresentationTargetHandle handle,
                                                         const char* operation)
    -> Result<std::reference_wrapper<VulkanPresentationRecord>> {
    if (!IsAcquiredInActiveBatch(handle)) {
        return Result<std::reference_wrapper<VulkanPresentationRecord>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": target was not acquired by the active batch",
            ErrorSubsystem::Rendering);
    }
    return ResolvePresentationRecord(handle, operation);
}

auto VulkanDevice::Impl::IsAcquiredInActiveBatch(PresentationTargetHandle handle) const noexcept
    -> bool {
    return activePresentationBatchSerial_ != 0 &&
           std::find(activePresentationTargets_.begin(), activePresentationTargets_.end(),
                     handle) != activePresentationTargets_.end();
}

void VulkanDevice::Impl::ClearActivePresentationBatch() noexcept {
    activePresentationTargets_.clear();
    activePresentFenceIndices_.clear();
    activePresentationBatchSerial_ = 0;
}

auto VulkanDevice::Impl::SelectPresentFence(VulkanPresentationGeneration& generation)
    -> Result<std::optional<std::uint32_t>> {
    if (!presentFenceEnabled_) {
        return Result<std::optional<std::uint32_t>>::Ok(std::nullopt);
    }
    if (generation.presentFences.empty() ||
        generation.presentFences.size() != generation.presentFencePending.size()) {
        return Result<std::optional<std::uint32_t>>::Err(
            ErrorCode::InvalidState, "Vulkan presentation fence pool storage is inconsistent",
            ErrorSubsystem::Rendering);
    }

    std::vector<VkResult> statuses(generation.presentFences.size(), VK_NOT_READY);
    for (std::size_t index = 0; index < generation.presentFences.size(); ++index) {
        const VkFence fence = generation.presentFences[index];
        if (fence == VK_NULL_HANDLE) {
            return Result<std::optional<std::uint32_t>>::Err(
                ErrorCode::InvalidState, "Vulkan presentation fence pool contains a null fence",
                ErrorSubsystem::Rendering);
        }
        if (!generation.presentFencePending[index]) {
            continue;
        }
        statuses[index] = vkGetFenceStatus(device_, fence);
        if (statuses[index] != VK_SUCCESS && statuses[index] != VK_NOT_READY) {
            RecordVkFailure("vkGetFenceStatus(presentation pool)", statuses[index]);
            return Result<std::optional<std::uint32_t>>::Err(
                MakeVkError("vkGetFenceStatus(presentation pool)", statuses[index]));
        }
    }

    const std::uint32_t fenceBudget = std::max(
        kMaxPresentFencesPerTarget, static_cast<std::uint32_t>(generation.presentFences.size()));
    const auto selection =
        detail::SelectVulkanPresentFence(generation.presentFencePending, statuses, fenceBudget);
    switch (selection.disposition) {
    case detail::VulkanPresentFenceSelectionDisposition::Ready:
        break;
    case detail::VulkanPresentFenceSelectionDisposition::Grow: {
        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        VkFence fence = VK_NULL_HANDLE;
        const VkResult createResult = vkCreateFence(device_, &fenceInfo, nullptr, &fence);
        if (createResult != VK_SUCCESS) {
            RecordVkFailure("vkCreateFence(presentation pool growth)", createResult);
            return Result<std::optional<std::uint32_t>>::Err(
                MakeVkError("vkCreateFence(presentation pool growth)", createResult));
        }
        generation.presentFences.push_back(fence);
        generation.presentFencePending.push_back(false);
        DUCT_LOG_INFO(log::Category{"Vulkan"},
                      "Grew target-local presentation fence pool to %zu (budget=%u)",
                      generation.presentFences.size(), fenceBudget);
        break;
    }
    case detail::VulkanPresentFenceSelectionDisposition::Busy:
        return Result<std::optional<std::uint32_t>>::Ok(std::nullopt);
    case detail::VulkanPresentFenceSelectionDisposition::Failed:
        RecordVkFailure("vkGetFenceStatus(presentation pool)", selection.nativeResult);
        return Result<std::optional<std::uint32_t>>::Err(
            MakeVkError("vkGetFenceStatus(presentation pool)", selection.nativeResult));
    case detail::VulkanPresentFenceSelectionDisposition::Invalid:
        return Result<std::optional<std::uint32_t>>::Err(
            ErrorCode::InvalidState, "Vulkan presentation fence pool selection is invalid",
            ErrorSubsystem::Rendering);
    }

    if (selection.index >= generation.presentFences.size()) {
        return Result<std::optional<std::uint32_t>>::Err(
            ErrorCode::InvalidState, "Vulkan presentation fence selection is outside the pool",
            ErrorSubsystem::Rendering);
    }
    if (selection.requiresReset) {
        const VkFence fence = generation.presentFences[selection.index];
        const VkResult reset = vkResetFences(device_, 1, &fence);
        if (reset != VK_SUCCESS) {
            RecordVkFailure("vkResetFences(presentation pool)", reset);
            return Result<std::optional<std::uint32_t>>::Err(
                MakeVkError("vkResetFences(presentation pool)", reset));
        }
        generation.presentFencePending[selection.index] = false;
    }
    return Result<std::optional<std::uint32_t>>::Ok(selection.index);
}

auto VulkanDevice::Impl::RecreatePresentationTarget(PresentationTargetHandle owner,
                                                    VulkanPresentationRecord& record,
                                                    const char* operation) -> Result<void> {
    if (record.activeGeneration == nullptr || !record.activeGeneration->swapchain.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(operation) +
                                     ": Vulkan target has no active generation to replace",
                                 ErrorSubsystem::Rendering);
    }
    auto& active = *record.activeGeneration;
    if (!record.extentChanged && !active.swapchain->NeedsRecreation()) {
        return Result<void>::Ok();
    }
    const std::uint32_t width =
        record.extentChanged ? record.pendingWidth : active.swapchain->GetExtent().width;
    const std::uint32_t height =
        record.extentChanged ? record.pendingHeight : active.swapchain->GetExtent().height;
    if (width == 0 || height == 0) {
        record.extentChanged = true;
        record.pendingWidth = width;
        record.pendingHeight = height;
        return Result<void>::Ok();
    }

    auto wsiMode = ::duct::rhi::detail::BackendPresentationWsiRetirementMode::AlreadyComplete;
    std::uint64_t wsiCompletionIdentity = 0;
    if (active.hasQueuedPresent) {
        if (presentFenceEnabled_) {
            if (active.presentFences.empty() ||
                active.presentFences.size() != active.presentFencePending.size()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         std::string(operation) +
                                             ": Vulkan presentation fence pool is inconsistent",
                                         ErrorSubsystem::Rendering);
            }
            if (std::any_of(active.presentFencePending.begin(), active.presentFencePending.end(),
                            [](std::uint8_t pending) { return pending != 0; })) {
                if (active.lastPresentSerial == 0) {
                    return Result<void>::Err(
                        ErrorCode::InvalidState,
                        std::string(operation) +
                            ": pollable Vulkan generation has no completion identity",
                        ErrorSubsystem::Rendering);
                }
                wsiMode =
                    ::duct::rhi::detail::BackendPresentationWsiRetirementMode::PollableCompletion;
                wsiCompletionIdentity = active.lastPresentSerial;
            }
        } else {
            wsiMode =
                ::duct::rhi::detail::BackendPresentationWsiRetirementMode::SharedPresentQueueDrain;
        }
    }

    std::unique_ptr<VulkanPresentationGeneration> nextGeneration;
    try {
        nextGeneration = std::make_unique<VulkanPresentationGeneration>();
        nextGeneration->presentFences.reserve(kMaxPresentFencesPerTarget);
        nextGeneration->presentFencePending.reserve(kMaxPresentFencesPerTarget);
    } catch (const std::bad_alloc&) {
        return Result<void>::Err(
            ErrorCode::PoolExhausted,
            "Vulkan replacement generation storage allocation failed before native creation",
            ErrorSubsystem::Rendering);
    }

    auto reservation = presentationRetirementTracker_->Reserve(
        ::duct::rhi::detail::BackendPresentationResourceRetirementRequest{
            .lastGpuProgress = active.lastGpuProgress,
            .wsiMode = wsiMode,
            .wsiCompletionIdentity = wsiCompletionIdentity,
        });
    if (reservation.IsErr()) {
        return Result<void>::Err(std::move(reservation).TakeError());
    }
    const auto retirementId = reservation.Unwrap();
    auto cancelReservation = [&](Error error) -> Result<void> {
        auto cancelled = presentationRetirementTracker_->CancelReservation(retirementId);
        if (cancelled.IsErr()) {
            error = std::move(error).WithRelated(std::move(cancelled).TakeError().WithContext(
                "while cancelling Vulkan generation retirement"));
        }
        return Result<void>::Err(std::move(error));
    };

    auto replacement = active.swapchain->CreateReplacement(width, height);
    const VulkanSwapchainReplacementDisposition disposition = replacement.GetDisposition();
    if (disposition == VulkanSwapchainReplacementDisposition::DeferredZeroExtent) {
        auto cancelled = presentationRetirementTracker_->CancelReservation(retirementId);
        if (cancelled.IsErr()) {
            return cancelled;
        }
        record.extentChanged = true;
        record.pendingWidth = 0;
        record.pendingHeight = 0;
        record.acquireWasSuboptimal = false;
        return Result<void>::Ok();
    }
    if (disposition == VulkanSwapchainReplacementDisposition::FailedBeforeOldRetirement) {
        return cancelReservation(std::move(replacement).TakeError());
    }

    std::optional<Error> replacementFailure;
    if (disposition == VulkanSwapchainReplacementDisposition::Created) {
        nextGeneration->swapchain.emplace(std::move(replacement).TakeReplacement());
        if (nextGeneration->swapchain->GetFrameSyncSlotCount() != maxFramesInFlight_) {
            replacementFailure =
                Error(ErrorCode::InvalidState,
                      "Vulkan target recreation changed the frozen device frame-slot count",
                      ErrorSubsystem::Rendering);
            nextGeneration.reset();
        } else {
            auto fences = CreatePresentFences(*nextGeneration);
            if (fences.IsErr()) {
                replacementFailure = std::move(fences).TakeError();
                nextGeneration.reset();
            }
        }
    } else {
        replacementFailure = std::move(replacement).TakeError();
    }

    auto committed = presentationRetirementTracker_->CommitReservation(retirementId);
    if (committed.IsErr()) {
        return Result<void>::Err(std::move(committed).TakeError().WithContext(
            "after vkCreateSwapchainKHR retired the previous generation"));
    }
    retiredGenerationRecords_.push_back(VulkanRetiredGenerationRecord{
        .retirementId = retirementId,
        .owner = owner,
        .generation = std::move(record.activeGeneration),
        .wsiMode = wsiMode,
        .wsiCompletionIdentity = wsiCompletionIdentity,
    });
    ++record.retiredGenerationCount;
    record.activeGeneration = std::move(nextGeneration);
    record.acquireWasSuboptimal = false;

    if (replacementFailure.has_value()) {
        return Result<void>::Err(std::move(*replacementFailure));
    }
    record.extentChanged = false;
    record.pendingWidth = 0;
    record.pendingHeight = 0;
    return Result<void>::Ok();
}

auto VulkanDevice::Impl::PresentActiveTargets(GpuProgressValue submittedProgress)
    -> Result<std::vector<PresentationTargetSubmitOutcome>> {
    if (!submittedProgress.IsValid() || activePresentationTargets_.empty()) {
        return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
            ErrorCode::InvalidState,
            "PresentActiveTargets requires submitted progress and acquired targets",
            ErrorSubsystem::Rendering);
    }

    std::vector<VkSemaphore> waitSemaphores;
    std::vector<VkSwapchainKHR> swapchains;
    std::vector<std::uint32_t> imageIndices;
    std::vector<VkResult> targetResults(activePresentationTargets_.size(), VK_SUCCESS);
#if defined(VK_EXT_swapchain_maintenance1)
    std::vector<VkFence> presentFences;
#endif
    waitSemaphores.reserve(activePresentationTargets_.size());
    swapchains.reserve(activePresentationTargets_.size());
    imageIndices.reserve(activePresentationTargets_.size());

    for (PresentationTargetHandle handle : activePresentationTargets_) {
        auto recordResult = ResolveActivePresentationRecord(handle, "PresentActiveTargets");
        if (recordResult.IsErr()) {
            return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                std::move(recordResult).TakeError());
        }
        auto& record = recordResult.Unwrap().get();
        auto& generation = *record.activeGeneration;
        const std::uint32_t imageIndex = generation.swapchain->GetCurrentImageIndex();
        const VkSemaphore renderFinished =
            generation.swapchain->GetCurrentRenderFinishedSemaphore();
        if (renderFinished == VK_NULL_HANDLE) {
            return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                ErrorCode::InvalidState,
                "Vulkan presentation target has no render-finished semaphore",
                ErrorSubsystem::Rendering);
        }
        waitSemaphores.push_back(renderFinished);
        swapchains.push_back(generation.swapchain->Get());
        imageIndices.push_back(imageIndex);
#if defined(VK_EXT_swapchain_maintenance1)
        if (presentFenceEnabled_) {
            const auto selected = activePresentFenceIndices_.find(handle);
            if (selected == activePresentFenceIndices_.end() ||
                selected->second >= generation.presentFences.size() ||
                selected->second >= generation.presentFencePending.size()) {
                return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan active presentation target has no pre-submission fence reservation",
                    ErrorSubsystem::Rendering);
            }
            const std::uint32_t fenceIndex = selected->second;
            if (generation.presentFencePending[fenceIndex] ||
                generation.presentFences[fenceIndex] == VK_NULL_HANDLE) {
                return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan active presentation fence reservation is not submit-ready",
                    ErrorSubsystem::Rendering);
            }
            presentFences.push_back(generation.presentFences[fenceIndex]);
        }
#endif
    }

#if defined(VK_EXT_swapchain_maintenance1)
    VkSwapchainPresentFenceInfoEXT fenceInfo{};
    if (presentFenceEnabled_) {
        fenceInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT;
        fenceInfo.swapchainCount = static_cast<std::uint32_t>(presentFences.size());
        fenceInfo.pFences = presentFences.data();
    }
#endif
    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
#if defined(VK_EXT_swapchain_maintenance1)
    presentInfo.pNext = presentFenceEnabled_ ? &fenceInfo : nullptr;
#endif
    presentInfo.waitSemaphoreCount = static_cast<std::uint32_t>(waitSemaphores.size());
    presentInfo.pWaitSemaphores = waitSemaphores.data();
    presentInfo.swapchainCount = static_cast<std::uint32_t>(swapchains.size());
    presentInfo.pSwapchains = swapchains.data();
    presentInfo.pImageIndices = imageIndices.data();
    presentInfo.pResults = targetResults.data();
    const VkResult overallResult = vkQueuePresentKHR(presentQueue_, &presentInfo);
    if (overallResult == VK_ERROR_DEVICE_LOST) {
        RecordDeviceLost("vkQueuePresentKHR reported VK_ERROR_DEVICE_LOST");
        return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
            MakeVkError("vkQueuePresentKHR", overallResult));
    }
    const bool queuedPresentOperations = detail::VulkanPresentCallQueuedOperations(overallResult);

    std::vector<PresentationTargetSubmitOutcome> outcomes;
    outcomes.reserve(activePresentationTargets_.size());
    for (std::size_t index = 0; index < activePresentationTargets_.size(); ++index) {
        const PresentationTargetHandle handle = activePresentationTargets_[index];
        auto& record = presentationTargets_[handle.index];
        auto& generation = *record.activeGeneration;
        const VkResult effectiveResult =
            detail::ResolveVulkanTargetPresentResult(overallResult, targetResults[index]);
        const auto status = detail::ClassifyVulkanPresentResult(effectiveResult);
        if (status.RequestsRecreation()) {
            generation.swapchain->RequestRecreation();
        }
        generation.lastGpuProgress = submittedProgress;
        if (queuedPresentOperations) {
            generation.hasQueuedPresent = true;
            generation.presentCompletionObserved = false;
            generation.lastPresentSerial = nextPresentSerial_++;
#if defined(VK_EXT_swapchain_maintenance1)
            if (presentFenceEnabled_) {
                const auto selected = activePresentFenceIndices_.find(handle);
                if (selected == activePresentFenceIndices_.end() ||
                    selected->second >= generation.presentFencePending.size()) {
                    return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                        ErrorCode::InvalidState,
                        "Vulkan queued presentation lost its reserved fence identity",
                        ErrorSubsystem::Rendering);
                }
                generation.presentFencePending[selected->second] = true;
            }
#endif
        }
        switch (status.disposition) {
        case detail::VulkanPresentDisposition::Presented:
        case detail::VulkanPresentDisposition::PresentedSuboptimal: {
            const VkExtent2D extent = generation.swapchain->GetExtent();
            outcomes.emplace_back(PresentedTarget{
                .target = handle,
                .width = extent.width,
                .height = extent.height,
                .suboptimal =
                    record.acquireWasSuboptimal ||
                    status.disposition == detail::VulkanPresentDisposition::PresentedSuboptimal,
            });
            record.acquireWasSuboptimal = false;
            break;
        }
        case detail::VulkanPresentDisposition::OutOfDate:
            outcomes.emplace_back(NotPresentedTarget{
                .target = handle,
                .reason = NotPresentedReason::OutOfDate,
            });
            break;
        case detail::VulkanPresentDisposition::SurfaceLost:
            outcomes.emplace_back(NotPresentedTarget{
                .target = handle,
                .reason = NotPresentedReason::SurfaceLost,
            });
            break;
        case detail::VulkanPresentDisposition::DeviceLost:
            RecordDeviceLost("Vulkan target present reported device lost");
            return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                MakeVkError("vkQueuePresentKHR(target)", effectiveResult));
        case detail::VulkanPresentDisposition::Failed:
            outcomes.emplace_back(FailedPresentationTarget{
                .target = handle,
                .failure = MakeVkError("vkQueuePresentKHR(target)", effectiveResult),
            });
            break;
        }
    }
    return Result<std::vector<PresentationTargetSubmitOutcome>>::Ok(std::move(outcomes));
}

auto VulkanDevice::CreatePresentationTarget(const platform::Window& window,
                                            const PresentationTargetDesc& desc)
    -> Result<PresentationTargetHandle> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<PresentationTargetHandle>::Err(ErrorCode::NotInitialized,
                                                     "Vulkan device is not initialized",
                                                     ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("CreatePresentationTarget"),
            ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::InvalidState,
            "CreatePresentationTarget requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    return impl_->CreatePresentationTargetRecord(window, desc, false);
}

auto VulkanDevice::GetPresentationTargetInfo(PresentationTargetHandle target) const
    -> Result<PresentationTargetInfo> {
    if (!impl_) {
        return Result<PresentationTargetInfo>::Err(ErrorCode::NotInitialized,
                                                   "Vulkan device is not initialized",
                                                   ErrorSubsystem::Rendering);
    }
    auto identity = impl_->presentationTargetRegistry_.ResolveLive(ToBackendTarget(target),
                                                                   "GetPresentationTargetInfo");
    if (identity.IsErr()) {
        return Result<PresentationTargetInfo>::Err(std::move(identity).TakeError());
    }
    auto record = impl_->ResolvePresentationRecord(target, "GetPresentationTargetInfo");
    if (record.IsErr()) {
        return Result<PresentationTargetInfo>::Err(std::move(record).TakeError());
    }
    const auto& native = record.Unwrap().get();
    const auto& swapchain = *native.activeGeneration->swapchain;
    const VkExtent2D extent = swapchain.GetExtent();
    return Result<PresentationTargetInfo>::Ok(PresentationTargetInfo{
        .windowId = identity.Unwrap().get().windowId,
        .colorFormat = FromVkSwapchainFormat(swapchain.GetFormat()),
        .width = extent.width,
        .height = extent.height,
        .actualPresentMode = FromVkPresentMode(swapchain.GetPresentMode()),
        .pacingRole = ToPublicPacingRole(identity.Unwrap().get().pacingRole),
    });
}

auto VulkanDevice::NotifyPresentationTargetExtentChanged(PresentationTargetHandle target,
                                                         std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Vulkan device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "NotifyPresentationTargetExtentChanged requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    auto record = impl_->ResolvePresentationRecord(target, "NotifyPresentationTargetExtentChanged");
    if (record.IsErr()) {
        return Result<void>::Err(std::move(record).TakeError());
    }
    record.Unwrap().get().pendingWidth = width;
    record.Unwrap().get().pendingHeight = height;
    record.Unwrap().get().extentChanged = true;
    return Result<void>::Ok();
}

auto VulkanDevice::BeginPresentationBatch(std::span<const PresentationTargetRequest> requests)
    -> Result<BeginPresentationBatchOutcome> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<BeginPresentationBatchOutcome>::Err(ErrorCode::NotInitialized,
                                                          "Vulkan device is not initialized",
                                                          ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("BeginPresentationBatch"),
            ErrorSubsystem::Rendering);
    }
    if (requests.empty()) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidData, "BeginPresentationBatch requires at least one target",
            ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "A Vulkan presentation batch is already active",
            ErrorSubsystem::Rendering);
    }
    if (impl_->nextPresentationBatchSerial_ == 0 || impl_->nextPresentSerial_ == 0 ||
        requests.size() >
            std::numeric_limits<std::uint64_t>::max() - impl_->nextPresentSerial_ + 1U) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::PoolExhausted, "Vulkan presentation identity serial space is exhausted",
            ErrorSubsystem::Rendering);
    }

    std::unordered_set<PresentationTargetHandle, PresentationTargetHandleHasher> uniqueTargets;
    uniqueTargets.reserve(requests.size());
    bool includesPrimary = false;
    for (const PresentationTargetRequest& request : requests) {
        if (!uniqueTargets.insert(request.target).second) {
            return Result<BeginPresentationBatchOutcome>::Err(
                ErrorCode::InvalidData, "BeginPresentationBatch contains a duplicate target",
                ErrorSubsystem::Rendering);
        }
        auto record = impl_->ResolvePresentationRecord(request.target, "BeginPresentationBatch");
        if (record.IsErr()) {
            return Result<BeginPresentationBatchOutcome>::Err(std::move(record).TakeError());
        }
        includesPrimary = includesPrimary || request.target == impl_->primaryPresentationTarget_;
    }
    if (!includesPrimary) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidData,
            "BeginPresentationBatch normal-running requests must include the primary target",
            ErrorSubsystem::Rendering);
    }

    for (const PresentationTargetRequest& request : requests) {
        auto& record = impl_->ResolvePresentationRecord(request.target, "BeginPresentationBatch")
                           .Unwrap()
                           .get();
        if (record.extentChanged && (record.pendingWidth == 0 || record.pendingHeight == 0)) {
            continue;
        }
        auto recreate =
            impl_->RecreatePresentationTarget(request.target, record, "BeginPresentationBatch");
        if (recreate.IsErr()) {
            return Result<BeginPresentationBatchOutcome>::Err(std::move(recreate).TakeError());
        }
    }
    auto prepared = impl_->frameExecutor_.PrepareFrameSlot();
    if (prepared.IsErr()) {
        return Result<BeginPresentationBatchOutcome>::Err(std::move(prepared).TakeError());
    }

    std::vector<AcquiredPresentationTarget> acquired;
    std::vector<UnavailablePresentationTarget> unavailable;
    std::vector<FailedPresentationTargetAcquire> failed;
    std::vector<PresentationTargetHandle> acquiredHandles;
    acquired.reserve(requests.size());
    unavailable.reserve(requests.size());
    failed.reserve(requests.size());
    acquiredHandles.reserve(requests.size());
    const std::uint32_t frameSlot = impl_->frameExecutor_.GetCurrentFrameSlot();

    std::unordered_map<PresentationTargetHandle, std::uint32_t, PresentationTargetHandleHasher>
        preselectedPresentFences;
    std::unordered_map<PresentationTargetHandle, std::uint32_t, PresentationTargetHandleHasher>
        acquiredPresentFences;
    std::unordered_set<PresentationTargetHandle, PresentationTargetHandleHasher>
        presentFenceBackPressure;
    if (impl_->presentFenceEnabled_) {
        preselectedPresentFences.reserve(requests.size());
        acquiredPresentFences.reserve(requests.size());
        presentFenceBackPressure.reserve(requests.size());
        for (const PresentationTargetRequest& request : requests) {
            auto& record =
                impl_->ResolvePresentationRecord(request.target, "BeginPresentationBatch fence")
                    .Unwrap()
                    .get();
            if (record.extentChanged && (record.pendingWidth == 0 || record.pendingHeight == 0)) {
                continue;
            }
            auto selected = impl_->SelectPresentFence(*record.activeGeneration);
            if (selected.IsErr()) {
                impl_->frameExecutor_.CancelFrameSlotPreparation();
                return Result<BeginPresentationBatchOutcome>::Err(std::move(selected).TakeError());
            }
            const std::optional<std::uint32_t> selectedIndex = selected.Unwrap();
            if (!selectedIndex.has_value()) {
                presentFenceBackPressure.insert(request.target);
                continue;
            }
            preselectedPresentFences.emplace(request.target, *selectedIndex);
        }
    }

    for (const PresentationTargetRequest& request : requests) {
        auto& record = impl_->ResolvePresentationRecord(request.target, "BeginPresentationBatch")
                           .Unwrap()
                           .get();
        if (record.extentChanged && (record.pendingWidth == 0 || record.pendingHeight == 0)) {
            unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::ZeroExtent,
            });
            continue;
        }
        if (presentFenceBackPressure.contains(request.target)) {
            unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::NotReady,
            });
            continue;
        }
        auto identity = impl_->presentationTargetRegistry_.ResolveLive(
            ToBackendTarget(request.target), "BeginPresentationBatch pacing role");
        if (identity.IsErr()) {
            impl_->frameExecutor_.CancelFrameSlotPreparation();
            return Result<BeginPresentationBatchOutcome>::Err(std::move(identity).TakeError());
        }
        const auto pacingRole = ToPublicPacingRole(identity.Unwrap().get().pacingRole);
        const std::uint64_t timeout =
            pacingRole == PresentationPacingRole::PrimaryFramePacer ? UINT64_MAX : 0;
        const VkSemaphore acquireSemaphore =
            record.activeGeneration->swapchain->GetImageAvailableSemaphore(frameSlot);
        if (acquireSemaphore == VK_NULL_HANDLE) {
            impl_->frameExecutor_.CancelFrameSlotPreparation();
            return Result<BeginPresentationBatchOutcome>::Err(
                ErrorCode::InvalidState,
                "Vulkan target has no acquire semaphore for the device frame slot",
                ErrorSubsystem::Rendering);
        }
        const VkResult nativeResult = record.activeGeneration->swapchain->AcquireNextImage(
            acquireSemaphore, VK_NULL_HANDLE, timeout);
        const auto status = detail::ClassifyVulkanAcquireResult(nativeResult);
        switch (status.disposition) {
        case detail::VulkanAcquireDisposition::Acquired:
        case detail::VulkanAcquireDisposition::AcquiredSuboptimal: {
            record.acquireWasSuboptimal =
                status.disposition == detail::VulkanAcquireDisposition::AcquiredSuboptimal;
            auto info = GetPresentationTargetInfo(request.target);
            if (info.IsErr()) {
                impl_->frameExecutor_.CancelFrameSlotPreparation();
                impl_->RecordDeviceLost(
                    "Vulkan acquired an image but could not resolve target information");
                return Result<BeginPresentationBatchOutcome>::Err(std::move(info).TakeError());
            }
            acquired.push_back(AcquiredPresentationTarget{
                .target = request.target,
                .info = info.Unwrap(),
            });
            acquiredHandles.push_back(request.target);
            if (impl_->presentFenceEnabled_) {
                const auto selected = preselectedPresentFences.find(request.target);
                if (selected == preselectedPresentFences.end()) {
                    impl_->frameExecutor_.CancelFrameSlotPreparation();
                    impl_->RecordDeviceLost(
                        "Vulkan acquired an image without a presentation fence reservation");
                    return Result<BeginPresentationBatchOutcome>::Err(
                        ErrorCode::InvalidState,
                        "Vulkan acquired target lost its presentation fence reservation",
                        ErrorSubsystem::Rendering);
                }
                acquiredPresentFences.emplace(request.target, selected->second);
            }
            break;
        }
        case detail::VulkanAcquireDisposition::NotReady:
        case detail::VulkanAcquireDisposition::TimedOut:
            unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::NotReady,
            });
            break;
        case detail::VulkanAcquireDisposition::OutOfDate:
            unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::OutOfDate,
            });
            break;
        case detail::VulkanAcquireDisposition::SurfaceLost:
            unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::SurfaceLost,
            });
            break;
        case detail::VulkanAcquireDisposition::DeviceLost:
            impl_->frameExecutor_.CancelFrameSlotPreparation();
            impl_->RecordDeviceLost("vkAcquireNextImageKHR reported VK_ERROR_DEVICE_LOST");
            return Result<BeginPresentationBatchOutcome>::Err(
                MakeVkError("vkAcquireNextImageKHR", nativeResult));
        case detail::VulkanAcquireDisposition::Failed:
            failed.push_back(FailedPresentationTargetAcquire{
                .target = request.target,
                .failure = MakeVkError("vkAcquireNextImageKHR", nativeResult),
            });
            break;
        }
    }

    if (acquired.empty()) {
        impl_->frameExecutor_.CancelFrameSlotPreparation();
        return Result<BeginPresentationBatchOutcome>::Ok(PresentationBatchInactive{
            .unavailable = std::move(unavailable),
            .failed = std::move(failed),
        });
    }
    auto frame = impl_->frameExecutor_.ActivatePreparedFrame();
    if (frame.IsErr()) {
        impl_->RecordDeviceLost(
            "Vulkan acquired presentation images but failed to activate the device frame");
        return Result<BeginPresentationBatchOutcome>::Err(std::move(frame).TakeError());
    }
    const std::uint64_t batchSerial = impl_->nextPresentationBatchSerial_++;
    impl_->activePresentationBatchSerial_ = batchSerial;
    impl_->activePresentationTargets_ = std::move(acquiredHandles);
    impl_->activePresentFenceIndices_ = std::move(acquiredPresentFences);
    return Result<BeginPresentationBatchOutcome>::Ok(PresentationBatchActive{
        .batch = CreatePresentationBatchToken(batchSerial),
        .frame = frame.Unwrap(),
        .acquired = std::move(acquired),
        .unavailable = std::move(unavailable),
        .failed = std::move(failed),
    });
}

auto VulkanDevice::AbortPresentationBatch(PresentationBatch&& batch) -> Result<void> {
    if (!impl_ || impl_->activePresentationBatchSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "AbortPresentationBatch requires an active batch",
                                 ErrorSubsystem::Rendering);
    }
    auto consumed =
        ConsumePresentationBatchToken(std::move(batch), impl_->activePresentationBatchSerial_);
    if (consumed.IsErr()) {
        return consumed;
    }

    std::vector<VulkanAbortPresentationImage> images;
    std::vector<VkSemaphore> waitSemaphores;
    std::vector<VkSemaphore> signalSemaphores;
    images.reserve(impl_->activePresentationTargets_.size());
    waitSemaphores.reserve(impl_->activePresentationTargets_.size());
    signalSemaphores.reserve(impl_->activePresentationTargets_.size());
    const std::uint32_t frameSlot = impl_->frameExecutor_.GetCurrentFrameSlot();
    for (PresentationTargetHandle handle : impl_->activePresentationTargets_) {
        auto recordResult =
            impl_->ResolveActivePresentationRecord(handle, "AbortPresentationBatch");
        if (recordResult.IsErr()) {
            impl_->ClearActivePresentationBatch();
            return Result<void>::Err(std::move(recordResult).TakeError());
        }
        auto& record = recordResult.Unwrap().get();
        images.push_back(VulkanAbortPresentationImage{
            .image = record.activeGeneration->swapchain->GetCurrentImage(),
            .currentLayout = record.activeGeneration->swapchain->GetCurrentImageLayout(),
        });
        waitSemaphores.push_back(
            record.activeGeneration->swapchain->GetImageAvailableSemaphore(frameSlot));
        signalSemaphores.push_back(
            record.activeGeneration->swapchain->GetCurrentRenderFinishedSemaphore());
    }
    auto submitted = impl_->frameExecutor_.AbortFrame(images, waitSemaphores, signalSemaphores);
    if (submitted.IsErr()) {
        impl_->ClearActivePresentationBatch();
        return Result<void>::Err(std::move(submitted).TakeError());
    }
    for (PresentationTargetHandle handle : impl_->activePresentationTargets_) {
        impl_->presentationTargets_[handle.index]
            .activeGeneration->swapchain->SetCurrentImageLayout(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    auto presented = impl_->PresentActiveTargets(submitted.Unwrap());
    impl_->ClearActivePresentationBatch();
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
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::NotInitialized, "Vulkan SubmitAndPresent requires an initialized device",
            ErrorSubsystem::Rendering);
    }
    if (!impl_->frameExecutor_.IsFrameInProgress() || impl_->activePresentationBatchSerial_ == 0) {
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "Vulkan SubmitAndPresent requires an active batch",
            ErrorSubsystem::Rendering);
    }
    auto consumed =
        ConsumePresentationBatchToken(std::move(batch), impl_->activePresentationBatchSerial_);
    if (consumed.IsErr()) {
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(consumed).TakeError());
    }

    auto abortActiveFrame = [this]() -> Result<void> {
        std::vector<VulkanAbortPresentationImage> images;
        std::vector<VkSemaphore> waits;
        std::vector<VkSemaphore> signals;
        const std::uint32_t frameSlot = impl_->frameExecutor_.GetCurrentFrameSlot();
        for (PresentationTargetHandle handle : impl_->activePresentationTargets_) {
            auto recordResult =
                impl_->ResolveActivePresentationRecord(handle, "SubmitAndPresent abort cleanup");
            if (recordResult.IsErr()) {
                return Result<void>::Err(std::move(recordResult).TakeError());
            }
            auto& record = recordResult.Unwrap().get();
            images.push_back(VulkanAbortPresentationImage{
                .image = record.activeGeneration->swapchain->GetCurrentImage(),
                .currentLayout = record.activeGeneration->swapchain->GetCurrentImageLayout(),
            });
            waits.push_back(
                record.activeGeneration->swapchain->GetImageAvailableSemaphore(frameSlot));
            signals.push_back(
                record.activeGeneration->swapchain->GetCurrentRenderFinishedSemaphore());
        }
        auto submitted = impl_->frameExecutor_.AbortFrame(images, waits, signals);
        if (submitted.IsErr()) {
            return Result<void>::Err(std::move(submitted).TakeError());
        }
        for (PresentationTargetHandle handle : impl_->activePresentationTargets_) {
            impl_->presentationTargets_[handle.index]
                .activeGeneration->swapchain->SetCurrentImageLayout(
                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        }
        auto presented = impl_->PresentActiveTargets(submitted.Unwrap());
        if (presented.IsErr()) {
            return Result<void>::Err(std::move(presented).TakeError());
        }
        return Result<void>::Ok();
    };
    auto failBeforeSubmission =
        [this, &abortActiveFrame](Error failure) -> Result<SubmitPresentationBatchOutcome> {
        auto cleanup = abortActiveFrame();
        impl_->ClearActivePresentationBatch();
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

    const auto pendingPresentationLayouts = vulkanCommandList.GetPendingPresentationLayouts();
    for (PresentationTargetHandle handle : impl_->activePresentationTargets_) {
        VkImageLayout finalLayout = impl_->presentationTargets_[handle.index]
                                        .activeGeneration->swapchain->GetCurrentImageLayout();
        for (auto it = pendingPresentationLayouts.rbegin(); it != pendingPresentationLayouts.rend();
             ++it) {
            if (it->first == handle) {
                finalLayout = it->second;
                break;
            }
        }
        if (finalLayout != VK_IMAGE_LAYOUT_PRESENT_SRC_KHR) {
            return failBeforeSubmission(
                Error(ErrorCode::InvalidState,
                      "SubmitAndPresent: every acquired target must finish in Present state",
                      ErrorSubsystem::Rendering));
        }
    }

    std::vector<VkSemaphore> waitSemaphores;
    std::vector<VkSemaphore> signalSemaphores;
    waitSemaphores.reserve(impl_->activePresentationTargets_.size());
    signalSemaphores.reserve(impl_->activePresentationTargets_.size());
    const std::uint32_t frameSlot = impl_->frameExecutor_.GetCurrentFrameSlot();
    for (PresentationTargetHandle handle : impl_->activePresentationTargets_) {
        auto& record = impl_->presentationTargets_[handle.index];
        waitSemaphores.push_back(
            record.activeGeneration->swapchain->GetImageAvailableSemaphore(frameSlot));
        signalSemaphores.push_back(
            record.activeGeneration->swapchain->GetCurrentRenderFinishedSemaphore());
    }

    const std::vector<PresentationTargetHandle> acquiredTargets = impl_->activePresentationTargets_;
    auto submitted = impl_->frameExecutor_.Submit(cmdList, waitSemaphores, signalSemaphores);
    if (submitted.IsErr()) {
        Error failure = std::move(submitted).TakeError();
        impl_->RecordDeviceLost(
            "Vulkan queue submission failed after presentation images were acquired");
        impl_->ClearActivePresentationBatch();
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(failure));
    }
    const GpuProgressValue submittedProgress = submitted.Unwrap();
    auto finishUntrackable = [this](std::string message,
                                    Error cause) -> Result<SubmitPresentationBatchOutcome> {
        impl_->RecordDeviceLost(message);
        impl_->ClearActivePresentationBatch();
        return Result<SubmitPresentationBatchOutcome>::Ok(RhiUntrackableSubmission(
            Error(ErrorCode::DeviceLost, std::move(message), ErrorSubsystem::Rendering)
                .WithRelated(std::move(cause))));
    };
    for (const auto& pending : pendingPresentationLayouts) {
        auto record = impl_->ResolveActivePresentationRecord(
            pending.first, "SubmitAndPresent presentation layout commit");
        if (record.IsErr()) {
            return finishUntrackable("Vulkan submitted work lost presentation layout ownership",
                                     std::move(record).TakeError());
        }
        record.Unwrap().get().activeGeneration->swapchain->SetCurrentImageLayout(pending.second);
    }

    auto targetOutcomes = impl_->PresentActiveTargets(submittedProgress);
    if (targetOutcomes.IsErr()) {
        return finishUntrackable("Vulkan GPU submission became untrackable during presentation",
                                 std::move(targetOutcomes).TakeError());
    }
    impl_->ClearActivePresentationBatch();
    auto validated = SubmittedPresentationBatch::Create(submittedProgress, acquiredTargets,
                                                        std::move(targetOutcomes).Unwrap());
    if (validated.IsErr()) {
        return finishUntrackable("Vulkan submitted batch produced an invalid target outcome set",
                                 std::move(validated).TakeError());
    }
    return Result<SubmitPresentationBatchOutcome>::Ok(std::move(validated).Unwrap());
}

auto VulkanDevice::ReleasePresentationTarget(PresentationTargetHandle target)
    -> Result<PresentationTargetRetirementTicket> {
    if (!impl_ || !impl_->presentationRetirementTracker_.has_value()) {
        return Result<PresentationTargetRetirementTicket>::Err(ErrorCode::NotInitialized,
                                                               "Vulkan device is not initialized",
                                                               ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<PresentationTargetRetirementTicket>::Err(
            ErrorCode::InvalidState,
            "ReleasePresentationTarget requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    if (impl_->presentationRetirementTracker_->OutstandingRetirementCount() >=
        kMaxOutstandingPresentationRetirements) {
        return Result<PresentationTargetRetirementTicket>::Err(
            ErrorCode::PoolExhausted, "Vulkan presentation retirement queue budget is exhausted",
            ErrorSubsystem::Rendering);
    }

    auto record = impl_->ResolvePresentationOwnerRecord(target, "ReleasePresentationTarget");
    if (record.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(std::move(record).TakeError());
    }
    const auto& native = record.Unwrap().get();
    auto wsiMode = ::duct::rhi::detail::BackendPresentationWsiRetirementMode::AlreadyComplete;
    std::uint64_t wsiCompletionIdentity = 0;
    GpuProgressValue lastGpuProgress{};
    if (native.activeGeneration != nullptr) {
        const auto& active = *native.activeGeneration;
        lastGpuProgress = active.lastGpuProgress;
        if (!active.hasQueuedPresent) {
            // The active generation has no WSI work beyond its GPU frontier.
        } else if (impl_->presentFenceEnabled_) {
            if (active.presentFences.empty() ||
                active.presentFences.size() != active.presentFencePending.size()) {
                return Result<PresentationTargetRetirementTicket>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan presentation retirement fence pool storage is inconsistent",
                    ErrorSubsystem::Rendering);
            }
            if (std::any_of(active.presentFencePending.begin(), active.presentFencePending.end(),
                            [](std::uint8_t pending) { return pending != 0; })) {
                if (active.lastPresentSerial == 0) {
                    return Result<PresentationTargetRetirementTicket>::Err(
                        ErrorCode::InvalidState,
                        "Vulkan pollable presentation retirement has no completion identity",
                        ErrorSubsystem::Rendering);
                }
                wsiMode =
                    ::duct::rhi::detail::BackendPresentationWsiRetirementMode::PollableCompletion;
                wsiCompletionIdentity = active.lastPresentSerial;
            }
        } else {
            wsiMode =
                ::duct::rhi::detail::BackendPresentationWsiRetirementMode::SharedPresentQueueDrain;
        }
    }

    auto reservation = impl_->presentationRetirementTracker_->Reserve(
        ::duct::rhi::detail::BackendPresentationResourceRetirementRequest{
            .lastGpuProgress = lastGpuProgress,
            .wsiMode = wsiMode,
            .wsiCompletionIdentity = wsiCompletionIdentity,
        });
    if (reservation.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(std::move(reservation).TakeError());
    }
    const auto retirementId = reservation.Unwrap();
    auto retirement = impl_->presentationTargetRegistry_.BeginRetirement(ToBackendTarget(target));
    if (retirement.IsErr()) {
        Error error = std::move(retirement).TakeError();
        auto cancel = impl_->presentationRetirementTracker_->CancelReservation(retirementId);
        if (cancel.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(cancel).TakeError().WithContext("while cancelling Vulkan retirement"));
        }
        return Result<PresentationTargetRetirementTicket>::Err(std::move(error));
    }
    const auto key = retirement.Unwrap();
    auto commit = impl_->presentationRetirementTracker_->CommitReservation(retirementId);
    if (commit.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(
            std::move(commit).TakeError().WithContext(
                "after Vulkan presentation registry entered Retiring"));
    }
    impl_->presentationRetirementRecords_.push_back(VulkanPresentationRetirementRecord{
        .key = key,
        .retirementId = retirementId,
        .wsiMode = wsiMode,
        .wsiCompletionIdentity = wsiCompletionIdentity,
    });
    return Result<PresentationTargetRetirementTicket>::Ok(
        PresentationTargetRetirementTicket{.serial = key.serial});
}

auto VulkanDevice::ServicePresentationTargetRetirements(PresentationRetirementServiceMode mode)
    -> Result<PresentationRetirementServiceResult> {
    if (!impl_ || !impl_->presentationRetirementTracker_.has_value()) {
        return Result<PresentationRetirementServiceResult>::Err(ErrorCode::NotInitialized,
                                                                "Vulkan device is not initialized",
                                                                ErrorSubsystem::Rendering);
    }
    if (impl_->frameExecutor_.IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<PresentationRetirementServiceResult>::Err(
            ErrorCode::InvalidState,
            "ServicePresentationTargetRetirements requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }

    auto completedGpuProgressResult = impl_->frameExecutor_.PollCompletedGpuProgress();
    if (completedGpuProgressResult.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(
            std::move(completedGpuProgressResult).TakeError());
    }
    GpuProgressValue completedGpuProgress = completedGpuProgressResult.Unwrap();

    struct CompletedPresentFencePool {
        VulkanPresentationGeneration* generation = nullptr;
        std::vector<std::uint32_t> fenceIndices;
    };
    std::vector<::duct::rhi::detail::BackendPollablePresentCompletionEvidence>
        completedPresentations;
    std::vector<CompletedPresentFencePool> completedPresentFencePools;
    const std::size_t pollableCapacity =
        impl_->presentationRetirementRecords_.size() + impl_->retiredGenerationRecords_.size();
    completedPresentations.reserve(pollableCapacity);
    completedPresentFencePools.reserve(pollableCapacity);

    auto pollGeneration = [&](::duct::rhi::detail::BackendPresentationRetirementId retirementId,
                              std::uint64_t completionIdentity,
                              VulkanPresentationGeneration& generation) -> Result<void> {
        if (generation.presentFences.empty() ||
            generation.presentFences.size() != generation.presentFencePending.size()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Vulkan pollable retirement fence pool storage is inconsistent",
                ErrorSubsystem::Rendering);
        }
        if (generation.presentCompletionObserved) {
            if (std::any_of(generation.presentFencePending.begin(),
                            generation.presentFencePending.end(),
                            [](std::uint8_t pending) { return pending != 0; })) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan presentation completion was observed with pending fences",
                    ErrorSubsystem::Rendering);
            }
            return Result<void>::Ok();
        }

        std::vector<std::uint32_t> pendingFenceIndices;
        pendingFenceIndices.reserve(generation.presentFences.size());
        bool allPresentationsComplete = true;
        for (std::size_t index = 0; index < generation.presentFences.size(); ++index) {
            if (!generation.presentFencePending[index]) {
                continue;
            }
            const VkFence fence = generation.presentFences[index];
            if (fence == VK_NULL_HANDLE) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan pollable retirement fence pool contains a null pending fence",
                    ErrorSubsystem::Rendering);
            }
            pendingFenceIndices.push_back(static_cast<std::uint32_t>(index));
            const VkResult fenceStatus = vkGetFenceStatus(impl_->device_, fence);
            if (fenceStatus == VK_NOT_READY) {
                allPresentationsComplete = false;
                continue;
            }
            if (fenceStatus != VK_SUCCESS) {
                impl_->RecordVkFailure("Vulkan presentation retirement fence poll", fenceStatus);
                return Result<void>::Err(
                    MakeVkError("Vulkan presentation retirement fence poll", fenceStatus));
            }
        }
        if (pendingFenceIndices.empty()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Vulkan pollable retirement lost all pending presentation fences",
                ErrorSubsystem::Rendering);
        }
        if (!allPresentationsComplete) {
            return Result<void>::Ok();
        }
        completedPresentations.push_back(
            ::duct::rhi::detail::BackendPollablePresentCompletionEvidence{
                .id = retirementId,
                .completionIdentity = completionIdentity,
            });
        completedPresentFencePools.push_back(CompletedPresentFencePool{
            .generation = &generation,
            .fenceIndices = std::move(pendingFenceIndices),
        });
        return Result<void>::Ok();
    };

    for (const auto& ticket : impl_->presentationRetirementRecords_) {
        if (ticket.retired ||
            ticket.wsiMode !=
                ::duct::rhi::detail::BackendPresentationWsiRetirementMode::PollableCompletion) {
            continue;
        }
        auto registryRecord = impl_->presentationTargetRegistry_.ResolveRetiring(
            ticket.key, "ServicePresentationTargetRetirements");
        if (registryRecord.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(registryRecord).TakeError());
        }
        if (ticket.key.index >= impl_->presentationTargets_.size()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "Vulkan retirement references a target slot outside native storage",
                ErrorSubsystem::Rendering);
        }
        auto& native = impl_->presentationTargets_[ticket.key.index];
        if (native.activeGeneration == nullptr) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "Vulkan pollable target retirement has no active generation",
                ErrorSubsystem::Rendering);
        }
        auto polled = pollGeneration(ticket.retirementId, ticket.wsiCompletionIdentity,
                                     *native.activeGeneration);
        if (polled.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(std::move(polled).TakeError());
        }
    }
    for (auto& retired : impl_->retiredGenerationRecords_) {
        if (retired.wsiMode !=
            ::duct::rhi::detail::BackendPresentationWsiRetirementMode::PollableCompletion) {
            continue;
        }
        if (retired.generation == nullptr) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "Vulkan retired-generation record has no native generation",
                ErrorSubsystem::Rendering);
        }
        auto polled = pollGeneration(retired.retirementId, retired.wsiCompletionIdentity,
                                     *retired.generation);
        if (polled.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(std::move(polled).TakeError());
        }
    }

    auto service = impl_->presentationRetirementTracker_->Service(
        ::duct::rhi::detail::BackendPresentationRetirementServiceMode::PollOnly,
        ::duct::rhi::detail::BackendPresentationRetirementServiceEvidence{
            .completedGpuProgress = completedGpuProgress,
            .completedPollablePresentations = completedPresentations,
        });
    if (service.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(std::move(service).TakeError());
    }
    for (const CompletedPresentFencePool& completed : completedPresentFencePools) {
        DUCT_ASSERT(completed.generation != nullptr,
                    "Completed Vulkan presentation fence pool must retain its generation");
        for (std::uint32_t fenceIndex : completed.fenceIndices) {
            completed.generation->presentFencePending[fenceIndex] = false;
        }
        completed.generation->presentCompletionObserved = true;
    }

    auto backendResult = std::move(service).Unwrap();
    if (backendResult.presentQueueDrainRequired &&
        mode == PresentationRetirementServiceMode::AllowPresentQueueDrain) {
        const VkResult waitResult = vkQueueWaitIdle(impl_->presentQueue_);
        if (waitResult != VK_SUCCESS) {
            impl_->RecordVkFailure("vkQueueWaitIdle(presentation retirement)", waitResult);
            return Result<PresentationRetirementServiceResult>::Err(
                MakeVkError("vkQueueWaitIdle(presentation retirement)", waitResult));
        }
        auto refreshedGpuProgress = impl_->frameExecutor_.PollCompletedGpuProgress();
        if (refreshedGpuProgress.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(refreshedGpuProgress).TakeError());
        }
        auto drained = impl_->presentationRetirementTracker_->Service(
            ::duct::rhi::detail::BackendPresentationRetirementServiceMode::AllowPresentQueueDrain,
            ::duct::rhi::detail::BackendPresentationRetirementServiceEvidence{
                .completedGpuProgress = refreshedGpuProgress.Unwrap(),
                .sharedPresentQueueDrainCompleted = true,
            });
        if (drained.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(std::move(drained).TakeError());
        }
        backendResult = std::move(drained).Unwrap();
    }

    std::uint32_t retiredCount = 0;
    for (const auto retirementId : backendResult.readyForDestruction) {
        const auto retiredGeneration = std::find_if(
            impl_->retiredGenerationRecords_.begin(), impl_->retiredGenerationRecords_.end(),
            [retirementId](const VulkanRetiredGenerationRecord& record) {
                return record.retirementId == retirementId;
            });
        if (retiredGeneration != impl_->retiredGenerationRecords_.end()) {
            if (retiredGeneration->owner.index >= impl_->presentationTargets_.size() ||
                retiredGeneration->generation == nullptr) {
                return Result<PresentationRetirementServiceResult>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan retired generation has no matching target owner or native payload",
                    ErrorSubsystem::Rendering);
            }
            auto& owner = impl_->presentationTargets_[retiredGeneration->owner.index];
            if (owner.retiredGenerationCount == 0) {
                return Result<PresentationRetirementServiceResult>::Err(
                    ErrorCode::InvalidState, "Vulkan retired-generation owner count underflow",
                    ErrorSubsystem::Rendering);
            }
            impl_->DestroyPresentFences(*retiredGeneration->generation);
            retiredGeneration->generation.reset();
            --owner.retiredGenerationCount;
            auto acknowledged =
                impl_->presentationRetirementTracker_->AcknowledgeDestruction(retirementId);
            if (acknowledged.IsErr()) {
                return Result<PresentationRetirementServiceResult>::Err(
                    std::move(acknowledged).TakeError());
            }
            impl_->retiredGenerationRecords_.erase(retiredGeneration);
            continue;
        }

        const auto ticket = std::find_if(
            impl_->presentationRetirementRecords_.begin(),
            impl_->presentationRetirementRecords_.end(), [retirementId](const auto& entry) {
                return !entry.retired && entry.retirementId == retirementId;
            });
        if (ticket == impl_->presentationRetirementRecords_.end()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "Vulkan retirement readiness has no matching native payload",
                ErrorSubsystem::Rendering);
        }
        const auto key = ticket->key;
        auto retiring = impl_->presentationTargetRegistry_.ResolveRetiring(
            key, "ServicePresentationTargetRetirements destruction");
        if (retiring.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(retiring).TakeError());
        }
        if (key.index >= impl_->presentationTargets_.size()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "Vulkan retirement references a target slot outside native storage",
                ErrorSubsystem::Rendering);
        }
        auto& native = impl_->presentationTargets_[key.index];
        if (native.retiredGenerationCount != 0) {
            continue;
        }
        if (native.activeGeneration != nullptr) {
            impl_->DestroyPresentFences(*native.activeGeneration);
            native.activeGeneration.reset();
        }
        if (native.surface != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(impl_->instance_.Get(), native.surface, nullptr);
            native.surface = VK_NULL_HANDLE;
        }
        native = VulkanPresentationRecord{};
        if (impl_->primaryPresentationTarget_.index == key.index &&
            impl_->primaryPresentationTarget_.generation == key.generation) {
            impl_->primaryPresentationTarget_ = {};
        }

        auto registryCompletion = impl_->presentationTargetRegistry_.CompleteRetirement(key);
        if (registryCompletion.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(registryCompletion).TakeError());
        }
        auto acknowledged =
            impl_->presentationRetirementTracker_->AcknowledgeDestruction(retirementId);
        if (acknowledged.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(acknowledged).TakeError());
        }
        ticket->retired = true;
        ++retiredCount;
    }
    return Result<PresentationRetirementServiceResult>::Ok(PresentationRetirementServiceResult{
        .retiredTicketCount = retiredCount,
        .presentQueueDrainRequired = backendResult.presentQueueDrainRequired,
    });
}

auto VulkanDevice::IsPresentationTargetRetired(PresentationTargetRetirementTicket ticket) const
    -> Result<bool> {
    if (!impl_ || !ticket.IsValid()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired requires a valid ticket",
                                 ErrorSubsystem::Rendering);
    }
    const auto found = std::find_if(impl_->presentationRetirementRecords_.begin(),
                                    impl_->presentationRetirementRecords_.end(),
                                    [ticket](const VulkanPresentationRetirementRecord& entry) {
                                        return entry.key.serial == ticket.serial;
                                    });
    if (found == impl_->presentationRetirementRecords_.end()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired received a stale ticket",
                                 ErrorSubsystem::Rendering);
    }
    return Result<bool>::Ok(found->retired);
}

// ── WaitIdle ────────────────────────────────────────────────────

auto VulkanDevice::ResolveActivePresentationImage(PresentationTargetHandle target) const
    -> Result<VulkanPresentationImageBinding> {
    if (!impl_) {
        return Result<VulkanPresentationImageBinding>::Err(ErrorCode::NotInitialized,
                                                           "Vulkan device is not initialized",
                                                           ErrorSubsystem::Rendering);
    }
    if (!impl_->IsAcquiredInActiveBatch(target)) {
        return Result<VulkanPresentationImageBinding>::Err(
            ErrorCode::InvalidState,
            "Presentation attachment target was not acquired by the active batch",
            ErrorSubsystem::Rendering);
    }
    auto record = impl_->ResolvePresentationRecord(target, "ResolveActivePresentationImage");
    if (record.IsErr()) {
        return Result<VulkanPresentationImageBinding>::Err(std::move(record).TakeError());
    }
    const auto& native = record.Unwrap().get();
    const auto& swapchain = *native.activeGeneration->swapchain;
    return Result<VulkanPresentationImageBinding>::Ok(VulkanPresentationImageBinding{
        .image = swapchain.GetCurrentImage(),
        .imageView = swapchain.GetCurrentImageView(),
        .layout = swapchain.GetCurrentImageLayout(),
        .extent = swapchain.GetExtent(),
        .format = swapchain.GetFormat(),
        .colorFormat = FromVkSwapchainFormat(swapchain.GetFormat()),
        .transferSource = native.transferSource,
    });
}

auto VulkanDevice::CommitActivePresentationImageLayout(PresentationTargetHandle target,
                                                       VkImageLayout layout) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Vulkan device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    auto record =
        impl_->ResolveActivePresentationRecord(target, "CommitActivePresentationImageLayout");
    if (record.IsErr()) {
        return Result<void>::Err(std::move(record).TakeError());
    }
    record.Unwrap().get().activeGeneration->swapchain->SetCurrentImageLayout(layout);
    return Result<void>::Ok();
}

// ── Resource creation ────────────────────────────────────────────

} // namespace duct::rhi::vulkan
