#include "vk_frame_executor.h"

#include "vk_command_list.h"
#include "vk_common.h"
#include "vk_device.h"
#include "vk_frame.h"
#include "vk_swapchain.h"
#include "vk_sync.h"

#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <utility>

namespace duct::rhi::vulkan {

VulkanFrameExecutor::~VulkanFrameExecutor() {
    Shutdown();
}

auto VulkanFrameExecutor::Init(VulkanFrameExecutorInitInfo info) -> Result<void> {
    Shutdown();

    device_ = info.device;
    graphicsQueue_ = info.graphicsQueue;
    presentQueue_ = info.presentQueue;
    graphicsQueueFamily_ = info.graphicsQueueFamily;
    ownerDevice_ = &info.ownerDevice;
    swapchain_ = &info.swapchain;
    callbacks_ = std::move(info.callbacks);

    if (device_ == VK_NULL_HANDLE || graphicsQueue_ == VK_NULL_HANDLE ||
        presentQueue_ == VK_NULL_HANDLE || ownerDevice_ == nullptr || swapchain_ == nullptr) {
        Shutdown();
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanFrameExecutor::Init: invalid device, queue, or swapchain",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto callbackResult = ValidateCallbacks();
    if (callbackResult.IsErr()) {
        Shutdown();
        return callbackResult;
    }

    auto deviceFramesResult =
        CreateDeviceFrameData(device_, graphicsQueueFamily_, swapchain_->GetFrameSyncSlotCount());
    if (deviceFramesResult.IsErr()) {
        Error error = std::move(deviceFramesResult)
                          .TakeError()
                          .WithContext("while creating the Vulkan device-global frame ring");
        Shutdown();
        return Result<void>::Err(std::move(error));
    }
    deviceFrames_ = std::move(deviceFramesResult).Unwrap();
    ResetFrameTracking(static_cast<std::uint32_t>(deviceFrames_.size()));
    callbacks_.resizeRetirementBuckets(maxFramesInFlight_);

    auto abortPoolResult = EnsureAbortCommandPool();
    if (abortPoolResult.IsErr()) {
        Shutdown();
        return abortPoolResult;
    }

    return Result<void>::Ok();
}

void VulkanFrameExecutor::Shutdown() noexcept {
    currentCommandList_.reset();
    frameInProgress_ = false;
    DestroyDeviceFrameData(device_, deviceFrames_);
    deviceFrames_.clear();
    DestroyAbortResources();

    device_ = VK_NULL_HANDLE;
    graphicsQueue_ = VK_NULL_HANDLE;
    presentQueue_ = VK_NULL_HANDLE;
    graphicsQueueFamily_ = 0;
    ownerDevice_ = nullptr;
    swapchain_ = nullptr;
    callbacks_ = {};
    framebufferResized_ = false;
    pendingWidth_ = 0;
    pendingHeight_ = 0;
    maxFramesInFlight_ = 1;
    currentFrameSlot_ = 0;
    lastSubmittedFrameSlot_ = 0;
    submittedFrameSerials_.clear();
    submittedFrameProgress_.clear();
    lastSubmittedGpuProgress_ = {};
    completedGpuProgress_ = {};
    gpuProgressCounter_ = 0;
    frameSerial_ = 0;
    gpuIdle_ = true;
}

auto VulkanFrameExecutor::IsInitialized() const noexcept -> bool {
    return device_ != VK_NULL_HANDLE && swapchain_ != nullptr && !deviceFrames_.empty() &&
           deviceFrames_.size() == maxFramesInFlight_;
}

auto VulkanFrameExecutor::IsFrameInProgress() const noexcept -> bool {
    return frameInProgress_;
}

auto VulkanFrameExecutor::CanDestroyImmediately() const noexcept -> bool {
    return gpuIdle_ && !frameInProgress_;
}

auto VulkanFrameExecutor::GetRetirementSlot(std::uint32_t retirementBucketCount) const noexcept
    -> std::uint32_t {
    if (retirementBucketCount == 0) {
        return 0;
    }
    const std::uint32_t slot = frameInProgress_ ? currentFrameSlot_ : lastSubmittedFrameSlot_;
    return slot % retirementBucketCount;
}

auto VulkanFrameExecutor::GetFramesInFlight() const noexcept -> std::uint32_t {
    return maxFramesInFlight_;
}

auto VulkanFrameExecutor::GetLastSubmittedFrameSlot() const noexcept -> std::uint32_t {
    return lastSubmittedFrameSlot_;
}

auto VulkanFrameExecutor::BeginFrame() -> Result<void> {
    if (!IsInitialized()) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, DeviceLostMessage("BeginFrame"),
                                 duct::ErrorSubsystem::Rendering);
    }

    auto& swapchain = *swapchain_;

    if (framebufferResized_ || swapchain.NeedsRecreation()) {
        const bool explicitResize = framebufferResized_;
        const std::uint32_t newWidth = explicitResize ? pendingWidth_ : swapchain.GetExtent().width;
        const std::uint32_t newHeight =
            explicitResize ? pendingHeight_ : swapchain.GetExtent().height;

        if (newWidth == 0 || newHeight == 0) {
            return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
                                     "Cannot recreate swapchain with zero-sized framebuffer",
                                     duct::ErrorSubsystem::Rendering);
        }

        DUCT_LOG_INFO(log::Category{"Vulkan"}, "Recreating swapchain: %ux%u", newWidth, newHeight);

        const VkResult waitIdleResult = vkDeviceWaitIdle(device_);
        if (waitIdleResult != VK_SUCCESS) {
            RecordVkFailure("vkDeviceWaitIdle", waitIdleResult);
            return Result<void>::Err(MakeVkError("vkDeviceWaitIdle", waitIdleResult));
        }
        MarkDeviceIdleAfterExternalWait();
        currentCommandList_.reset();

        auto recreateResult = swapchain.Recreate(newWidth, newHeight);
        if (recreateResult.IsErr()) {
            return recreateResult;
        }
        if (swapchain.GetFrameSyncSlotCount() != maxFramesInFlight_) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Vulkan swapchain recreation changed the frozen device frame-slot count",
                duct::ErrorSubsystem::Rendering);
        }
        framebufferResized_ = false;
        pendingWidth_ = 0;
        pendingHeight_ = 0;
    }

    auto& frameData = GetCurrentDeviceFrame();
    const VkResult waitResult =
        vkWaitForFences(device_, 1, &frameData.inFlightFence, VK_TRUE, UINT64_MAX);
    if (waitResult != VK_SUCCESS) {
        RecordVkFailure("vkWaitForFences", waitResult);
        return Result<void>::Err(MakeVkError("vkWaitForFences", waitResult));
    }
    callbacks_.flushRetirementBucket(currentFrameSlot_);
    if (currentFrameSlot_ < submittedFrameProgress_.size()) {
        const auto submittedProgress = submittedFrameProgress_[currentFrameSlot_];
        if (submittedProgress.value > completedGpuProgress_.value) {
            completedGpuProgress_ = submittedProgress;
        }
        submittedFrameProgress_[currentFrameSlot_] = {};
    }
    if (currentFrameSlot_ < submittedFrameSerials_.size()) {
        submittedFrameSerials_[currentFrameSlot_] = 0;
    }
    UpdateGpuIdleFromSubmittedFrames();

    const VkSemaphore imageAvailableSemaphore =
        swapchain.GetImageAvailableSemaphore(currentFrameSlot_);
    if (imageAvailableSemaphore == VK_NULL_HANDLE) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Vulkan presentation target has no acquire semaphore for the current device frame slot",
            duct::ErrorSubsystem::Rendering);
    }
    auto acquireResult = swapchain.AcquireNextImage(imageAvailableSemaphore, VK_NULL_HANDLE);
    if (acquireResult.IsErr()) {
        if (acquireResult.GetError().Code() == ErrorCode::DeviceLost) {
            RecordDeviceLost("VulkanDevice::BeginFrame: swapchain image acquire reported "
                             "device lost");
        }
        if (swapchain.NeedsRecreation()) {
            RequestSwapchainRecreationFromCurrentExtent();
        }
        return Result<void>::Err(std::move(acquireResult).TakeError());
    }

    const VkResult resetResult = vkResetFences(device_, 1, &frameData.inFlightFence);
    if (resetResult != VK_SUCCESS) {
        RecordVkFailure("vkResetFences", resetResult);
        return Result<void>::Err(MakeVkError("vkResetFences", resetResult));
    }
    frameInProgress_ = true;
    ++frameSerial_;

    return Result<void>::Ok();
}

void VulkanFrameExecutor::AbortFrame() noexcept {
    if (!IsInitialized()) {
        return;
    }

    auto& frameData = GetCurrentDeviceFrame();
    const VkSemaphore imageAvailableSemaphore =
        swapchain_->GetImageAvailableSemaphore(currentFrameSlot_);
    VkSemaphore renderFinishedSem = swapchain_->GetCurrentRenderFinishedSemaphore();
    DUCT_ASSERT(imageAvailableSemaphore != VK_NULL_HANDLE && renderFinishedSem != VK_NULL_HANDLE,
                "AbortFrame requires target-local acquire and present synchronization");

    VkCommandBuffer cmdBuf = VK_NULL_HANDLE;
    VkResult result = VK_SUCCESS;
    const char* recordFailureOperation = nullptr;

    auto abortPoolResult = EnsureAbortCommandPool();
    if (abortPoolResult.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(log::Category{"Vulkan"}, abortPoolResult.GetError());
        result = VK_ERROR_INITIALIZATION_FAILED;
    } else {
        VkCommandBufferAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocInfo.commandPool = abortCommandPool_;
        allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocInfo.commandBufferCount = 1;

        recordFailureOperation = "vkAllocateCommandBuffers (AbortFrame)";
        result = vkAllocateCommandBuffers(device_, &allocInfo, &cmdBuf);
    }

    if (result == VK_SUCCESS) {
        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

        recordFailureOperation = "vkBeginCommandBuffer (AbortFrame)";
        result = vkBeginCommandBuffer(cmdBuf, &beginInfo);
        if (result == VK_SUCCESS) {
            const VkImageMemoryBarrier2 barrier = MakeImageBarrier2(
                swapchain_->GetCurrentImage(), swapchain_->GetCurrentImageLayout(),
                VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                PipelineStageForLayout2(swapchain_->GetCurrentImageLayout()),
                AccessMaskForLayout2(swapchain_->GetCurrentImageLayout()), VK_PIPELINE_STAGE_2_NONE,
                VK_ACCESS_2_NONE, ImageSubresourceRange(VK_IMAGE_ASPECT_COLOR_BIT));
            CmdImageBarrier2(cmdBuf, barrier);

            recordFailureOperation = "vkEndCommandBuffer (AbortFrame)";
            result = vkEndCommandBuffer(cmdBuf);
        }
    }

    if (result != VK_SUCCESS && recordFailureOperation != nullptr) {
        const Error recordError = MakeVkError(recordFailureOperation, result);
        DUCT_LOG_ERROR_OBJECT(log::Category{"Vulkan"}, recordError);
    }

    VkSemaphoreSubmitInfo waitSemInfo{};
    waitSemInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    waitSemInfo.semaphore = imageAvailableSemaphore;
    waitSemInfo.stageMask = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;

    VkSemaphoreSubmitInfo signalSemInfo{};
    signalSemInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signalSemInfo.semaphore = renderFinishedSem;
    signalSemInfo.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

    VkCommandBufferSubmitInfo cmdBufInfo{};
    cmdBufInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmdBufInfo.commandBuffer = result == VK_SUCCESS ? cmdBuf : VK_NULL_HANDLE;

    VkSubmitInfo2 submitInfo2{};
    submitInfo2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo2.waitSemaphoreInfoCount = 1;
    submitInfo2.pWaitSemaphoreInfos = &waitSemInfo;
    submitInfo2.commandBufferInfoCount = result == VK_SUCCESS ? 1u : 0u;
    submitInfo2.pCommandBufferInfos = result == VK_SUCCESS ? &cmdBufInfo : nullptr;
    submitInfo2.signalSemaphoreInfoCount = 1;
    submitInfo2.pSignalSemaphoreInfos = &signalSemInfo;

    const VkResult submitResult =
        vkQueueSubmit2(graphicsQueue_, 1, &submitInfo2, frameData.inFlightFence);
    if (submitResult != VK_SUCCESS) {
        RecordVkFailure("vkQueueSubmit2", submitResult);
        frameInProgress_ = false;
        currentCommandList_.reset();
        const Error submitError = MakeVkError("vkQueueSubmit2 (AbortFrame)", submitResult);
        DUCT_LOG_ERROR_OBJECT(log::Category{"Vulkan"}, submitError);
        auto fenceRecoveryResult = RecreateDeviceFrameFenceSignaled(device_, frameData);
        if (fenceRecoveryResult.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"Vulkan"}, fenceRecoveryResult.GetError());
        }
        if (cmdBuf != VK_NULL_HANDLE) {
            vkFreeCommandBuffers(device_, abortCommandPool_, 1, &cmdBuf);
        }
        return;
    }
    gpuIdle_ = false;
    if (result == VK_SUCCESS) {
        swapchain_->SetCurrentImageLayout(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    const auto submittedProgress = GpuProgressValue{++gpuProgressCounter_};
    lastSubmittedGpuProgress_ = submittedProgress;
    if (currentFrameSlot_ < submittedFrameProgress_.size()) {
        submittedFrameProgress_[currentFrameSlot_] = submittedProgress;
    }
    if (currentFrameSlot_ < submittedFrameSerials_.size()) {
        submittedFrameSerials_[currentFrameSlot_] = frameSerial_;
    }
    frameInProgress_ = false;
    lastSubmittedFrameSlot_ = currentFrameSlot_;

    auto presentResult = swapchain_->Present(presentQueue_, renderFinishedSem);
    if (presentResult.IsErr()) {
        if (presentResult.GetError().Code() == ErrorCode::DeviceLost) {
            RecordDeviceLost("VulkanDevice::AbortFrame: present reported device lost");
        }
        if (swapchain_->NeedsRecreation()) {
            RequestSwapchainRecreationFromCurrentExtent();
        }
        const std::string formattedError = FormatError(presentResult.GetError());
        DUCT_LOG_WARN(log::Category{"Vulkan"}, "AbortFrame present failed: %s",
                      formattedError.c_str());
    }

    const VkResult waitResult =
        vkWaitForFences(device_, 1, &frameData.inFlightFence, VK_TRUE, UINT64_MAX);
    if (waitResult != VK_SUCCESS) {
        RecordVkFailure("vkWaitForFences", waitResult);
        const Error waitError = MakeVkError("vkWaitForFences (AbortFrame)", waitResult);
        DUCT_LOG_ERROR_OBJECT(log::Category{"Vulkan"}, waitError);
    }

    if (cmdBuf != VK_NULL_HANDLE) {
        vkFreeCommandBuffers(device_, abortCommandPool_, 1, &cmdBuf);
    }

    currentCommandList_.reset();
    if (currentFrameSlot_ < submittedFrameSerials_.size()) {
        submittedFrameSerials_[currentFrameSlot_] = 0;
    }
    if (currentFrameSlot_ < submittedFrameProgress_.size()) {
        const auto progress = submittedFrameProgress_[currentFrameSlot_];
        if (progress.value > completedGpuProgress_.value) {
            completedGpuProgress_ = progress;
        }
        submittedFrameProgress_[currentFrameSlot_] = {};
    }
    callbacks_.flushRetirementBucket(currentFrameSlot_);
    UpdateGpuIdleFromSubmittedFrames();
    AdvanceFrameSlot();
}

void VulkanFrameExecutor::WaitIdle() noexcept {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    const VkResult waitResult = vkDeviceWaitIdle(device_);
    RecordVkFailure("vkDeviceWaitIdle", waitResult);
    if (waitResult != VK_SUCCESS) {
        const Error waitError = MakeVkError("vkDeviceWaitIdle", waitResult);
        DUCT_LOG_ERROR_OBJECT(log::Category{"Vulkan"}, waitError);
        return;
    }
    MarkDeviceIdleAfterExternalWait();
}

void VulkanFrameExecutor::MarkDeviceIdleAfterExternalWait() noexcept {
    gpuIdle_ = true;
    completedGpuProgress_ = lastSubmittedGpuProgress_;
    std::fill(submittedFrameSerials_.begin(), submittedFrameSerials_.end(), 0);
    std::fill(submittedFrameProgress_.begin(), submittedFrameProgress_.end(), GpuProgressValue{});
    callbacks_.flushAllRetiredObjects();
}

auto VulkanFrameExecutor::WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
    if (!IsInitialized()) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, DeviceLostMessage("WaitForFrameCompletion"),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (context.framesInFlight != maxFramesInFlight_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "WaitForFrameCompletion: frame-resource context framesInFlight does not match device",
            duct::ErrorSubsystem::Rendering);
    }
    if (context.frameSlot >= maxFramesInFlight_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WaitForFrameCompletion: frame slot is out of range",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (context.frameSerial == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WaitForFrameCompletion: frame serial must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (context.frameSlot >= submittedFrameSerials_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WaitForFrameCompletion: frame slot is not tracked",
                                 duct::ErrorSubsystem::Rendering);
    }

    const auto submittedSerial = submittedFrameSerials_[context.frameSlot];
    if (submittedSerial == 0 || submittedSerial > context.frameSerial) {
        return Result<void>::Ok();
    }
    if (submittedSerial < context.frameSerial) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "WaitForFrameCompletion: requested frame serial was never submitted for this slot",
            duct::ErrorSubsystem::Rendering);
    }

    auto* frameData = GetDeviceFrame(context.frameSlot);
    if (frameData == nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "WaitForFrameCompletion: frame slot is not owned by the device ring",
            duct::ErrorSubsystem::Rendering);
    }

    const VkResult waitResult =
        vkWaitForFences(device_, 1, &frameData->inFlightFence, VK_TRUE, UINT64_MAX);
    if (waitResult != VK_SUCCESS) {
        RecordVkFailure("vkWaitForFences", waitResult);
        return Result<void>::Err(MakeVkError("vkWaitForFences", waitResult));
    }

    callbacks_.flushRetirementBucket(context.frameSlot);
    if (context.frameSlot < submittedFrameProgress_.size()) {
        const auto progress = submittedFrameProgress_[context.frameSlot];
        if (progress.value > completedGpuProgress_.value) {
            completedGpuProgress_ = progress;
        }
        submittedFrameProgress_[context.frameSlot] = {};
    }
    submittedFrameSerials_[context.frameSlot] = 0;
    UpdateGpuIdleFromSubmittedFrames();
    return Result<void>::Ok();
}

auto VulkanFrameExecutor::GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue {
    return lastSubmittedGpuProgress_;
}

auto VulkanFrameExecutor::GetCompletedGpuProgress() const noexcept -> GpuProgressValue {
    return completedGpuProgress_;
}

auto VulkanFrameExecutor::IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool {
    return value.value <= completedGpuProgress_.value;
}

auto VulkanFrameExecutor::IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
    GpuQueueClass queue, const char* debugName) -> Result<GpuRetirementToken> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<GpuRetirementToken>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                               duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<GpuRetirementToken>::Err(ErrorCode::DeviceLost,
                                               DeviceLostMessage("GpuRetirementToken"),
                                               duct::ErrorSubsystem::Rendering);
    }
    if (frameInProgress_) {
        return Result<GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                ": cannot issue an already-completed retirement token while a frame is in "
                "progress",
            duct::ErrorSubsystem::Rendering);
    }
    for (std::uint32_t frameSlot = 0;
         frameSlot < submittedFrameSerials_.size() && frameSlot < submittedFrameProgress_.size();
         ++frameSlot) {
        if (submittedFrameSerials_[frameSlot] == 0) {
            continue;
        }
        auto* frameData = GetDeviceFrame(frameSlot);
        if (frameData == nullptr) {
            return Result<GpuRetirementToken>::Err(
                ErrorCode::InvalidData,
                std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                    ": cannot validate submitted frame progress for an invalid frame slot",
                duct::ErrorSubsystem::Rendering);
        }
        const VkResult fenceStatus = vkGetFenceStatus(device_, frameData->inFlightFence);
        if (fenceStatus == VK_NOT_READY) {
            return Result<GpuRetirementToken>::Err(
                ErrorCode::InvalidData,
                std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                    ": cannot issue an already-completed retirement token while submitted GPU "
                    "work is still in flight",
                duct::ErrorSubsystem::Rendering);
        }
        if (fenceStatus != VK_SUCCESS) {
            RecordVkFailure("vkGetFenceStatus", fenceStatus);
            return Result<GpuRetirementToken>::Err(MakeVkError("vkGetFenceStatus", fenceStatus));
        }
        const auto progress = submittedFrameProgress_[frameSlot];
        if (progress.value > completedGpuProgress_.value) {
            completedGpuProgress_ = progress;
        }
        submittedFrameSerials_[frameSlot] = 0;
        submittedFrameProgress_[frameSlot] = {};
        callbacks_.flushRetirementBucket(frameSlot);
    }
    UpdateGpuIdleFromSubmittedFrames();
    if (lastSubmittedGpuProgress_.value > completedGpuProgress_.value) {
        return Result<GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                ": cannot issue an already-completed retirement token while submitted GPU work "
                "is still in flight",
            duct::ErrorSubsystem::Rendering);
    }

    const auto progress = GpuProgressValue{++gpuProgressCounter_};
    lastSubmittedGpuProgress_ = progress;
    completedGpuProgress_ = progress;
    return Result<GpuRetirementToken>::Ok(GpuRetirementToken{
        .queue = queue,
        .progress = progress,
        .frameSerial = frameSerial_,
    });
}

void VulkanFrameExecutor::OnFramebufferResize(std::uint32_t width, std::uint32_t height) noexcept {
    framebufferResized_ = true;
    pendingWidth_ = width;
    pendingHeight_ = height;
}

auto VulkanFrameExecutor::GetFrameResourceContext() const -> Result<FrameResourceContext> {
    if (!IsInitialized()) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<FrameResourceContext>::Err(ErrorCode::DeviceLost,
                                                 DeviceLostMessage("GetFrameResourceContext"),
                                                 duct::ErrorSubsystem::Rendering);
    }
    if (!frameInProgress_) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::InvalidData,
            "GetFrameResourceContext: no frame in progress. "
            "Call BeginFrame() before querying the frame-resource context.",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<FrameResourceContext>::Ok(FrameResourceContext{
        .frameSlot = currentFrameSlot_,
        .framesInFlight = maxFramesInFlight_,
        .frameSerial = frameSerial_,
    });
}

auto VulkanFrameExecutor::BeginCommandList() -> Result<RHICommandList*> {
    if (!IsInitialized()) {
        return Result<RHICommandList*>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                            duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<RHICommandList*>::Err(ErrorCode::DeviceLost,
                                            DeviceLostMessage("BeginCommandList"),
                                            duct::ErrorSubsystem::Rendering);
    }

    auto& frameData = GetCurrentDeviceFrame();

    VkResult result = vkResetCommandPool(device_, frameData.commandPool, 0);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkResetCommandPool", result);
        return Result<RHICommandList*>::Err(MakeVkError("vkResetCommandPool", result));
    }

    currentCommandList_ = std::make_unique<VulkanCommandList>(
        *ownerDevice_, frameData.commandBuffer, swapchain_->GetCurrentImage(),
        swapchain_->GetCurrentImageView(), swapchain_->GetCurrentImageLayout(),
        swapchain_->GetExtent());

    return Result<RHICommandList*>::Ok(currentCommandList_.get());
}

auto VulkanFrameExecutor::SubmitAndPresent(RHICommandList& cmdList)
    -> Result<RhiSubmitAndPresentOutcome> {
    if (!IsInitialized()) {
        return Result<RhiSubmitAndPresentOutcome>::Err(
            ErrorCode::NotInitialized, "Device not initialized", duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<RhiSubmitAndPresentOutcome>::Err(ErrorCode::DeviceLost,
                                                       DeviceLostMessage("SubmitAndPresent"),
                                                       duct::ErrorSubsystem::Rendering);
    }

    if (!currentCommandList_ || &cmdList != currentCommandList_.get()) {
        return Result<RhiSubmitAndPresentOutcome>::Err(
            ErrorCode::InvalidData, "SubmitAndPresent: command list not from this device/frame",
            duct::ErrorSubsystem::Rendering);
    }

    auto* vkCmdList = currentCommandList_.get();
    auto& frameData = GetCurrentDeviceFrame();

    const VkSemaphore imageAvailableSemaphore =
        swapchain_->GetImageAvailableSemaphore(currentFrameSlot_);
    VkSemaphore renderFinishedSem = swapchain_->GetCurrentRenderFinishedSemaphore();
    if (imageAvailableSemaphore == VK_NULL_HANDLE || renderFinishedSem == VK_NULL_HANDLE) {
        return Result<RhiSubmitAndPresentOutcome>::Err(
            ErrorCode::InvalidState,
            "SubmitAndPresent: presentation target synchronization is incomplete",
            duct::ErrorSubsystem::Rendering);
    }
    VkCommandBuffer cmdBuf = vkCmdList->GetVkCommandBuffer();

    VkSemaphoreSubmitInfo waitSemInfo{};
    waitSemInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    waitSemInfo.semaphore = imageAvailableSemaphore;
    waitSemInfo.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

    VkSemaphoreSubmitInfo signalSemInfo{};
    signalSemInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    signalSemInfo.semaphore = renderFinishedSem;
    signalSemInfo.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

    VkCommandBufferSubmitInfo cmdBufInfo{};
    cmdBufInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    cmdBufInfo.commandBuffer = cmdBuf;

    VkSubmitInfo2 submitInfo2{};
    submitInfo2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo2.waitSemaphoreInfoCount = 1;
    submitInfo2.pWaitSemaphoreInfos = &waitSemInfo;
    submitInfo2.commandBufferInfoCount = 1;
    submitInfo2.pCommandBufferInfos = &cmdBufInfo;
    submitInfo2.signalSemaphoreInfoCount = 1;
    submitInfo2.pSignalSemaphoreInfos = &signalSemInfo;

    const VkResult submitResult =
        vkQueueSubmit2(graphicsQueue_, 1, &submitInfo2, frameData.inFlightFence);
    if (submitResult != VK_SUCCESS) {
        RecordVkFailure("vkQueueSubmit2", submitResult);
        frameInProgress_ = false;
        currentCommandList_.reset();
        auto fenceRecoveryResult = RecreateDeviceFrameFenceSignaled(device_, frameData);
        if (fenceRecoveryResult.IsErr()) {
            return duct::PropagateError(std::move(fenceRecoveryResult).TakeError(),
                                        BuildVkErrorMessage("vkQueueSubmit2", submitResult) +
                                            "; frame fence recovery failed");
        }
        return Result<RhiSubmitAndPresentOutcome>::Err(MakeVkError("vkQueueSubmit2", submitResult));
    }
    gpuIdle_ = false;
    swapchain_->SetCurrentImageLayout(vkCmdList->GetCurrentSwapchainImageLayout());
    const auto submittedProgress = GpuProgressValue{++gpuProgressCounter_};
    lastSubmittedGpuProgress_ = submittedProgress;
    if (currentFrameSlot_ < submittedFrameProgress_.size()) {
        submittedFrameProgress_[currentFrameSlot_] = submittedProgress;
    }
    if (currentFrameSlot_ < submittedFrameSerials_.size()) {
        submittedFrameSerials_[currentFrameSlot_] = frameSerial_;
    }
    frameInProgress_ = false;
    lastSubmittedFrameSlot_ = currentFrameSlot_;
    for (const auto& pending : vkCmdList->GetPendingTextureLayouts()) {
        callbacks_.commitTextureLayout(pending.first, pending.second);
    }

    auto presentResult = swapchain_->Present(presentQueue_, renderFinishedSem);
    if (presentResult.IsErr()) {
        const ErrorCode presentErrorCode = presentResult.GetError().Code();
        if (presentErrorCode == ErrorCode::DeviceLost) {
            RecordDeviceLost("VulkanDevice::SubmitAndPresent: present reported device lost");
        }
        if (swapchain_->NeedsRecreation()) {
            RequestSwapchainRecreationFromCurrentExtent();
        }
        FinishSubmittedFrame();
        if (presentErrorCode == ErrorCode::SwapchainOutOfDate) {
            return Result<RhiSubmitAndPresentOutcome>::Ok(
                RhiSwapchainOutOfDateSubmission(submittedProgress));
        }
        return Result<RhiSubmitAndPresentOutcome>::Ok(
            RhiPresentFailedSubmission(submittedProgress, std::move(presentResult).TakeError()));
    }

    FinishSubmittedFrame();
    return Result<RhiSubmitAndPresentOutcome>::Ok(RhiPresentedSubmission(submittedProgress));
}

auto VulkanFrameExecutor::ValidateCallbacks() const -> Result<void> {
    if (!callbacks_.isDeviceLost || !callbacks_.deviceLostMessage || !callbacks_.recordDeviceLost ||
        !callbacks_.recordVkFailure || !callbacks_.flushRetirementBucket ||
        !callbacks_.flushAllRetiredObjects || !callbacks_.resizeRetirementBuckets ||
        !callbacks_.commitTextureLayout) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanFrameExecutor::Init: missing required callback",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto VulkanFrameExecutor::EnsureAbortCommandPool() -> Result<void> {
    if (abortCommandPool_ != VK_NULL_HANDLE) {
        return Result<void>::Ok();
    }

    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = graphicsQueueFamily_;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    const VkResult result = vkCreateCommandPool(device_, &poolInfo, nullptr, &abortCommandPool_);
    if (result != VK_SUCCESS) {
        abortCommandPool_ = VK_NULL_HANDLE;
        RecordVkFailure("vkCreateCommandPool", result);
        return Result<void>::Err(MakeVkError("vkCreateCommandPool", result));
    }
    return Result<void>::Ok();
}

void VulkanFrameExecutor::DestroyAbortResources() noexcept {
    if (abortCommandPool_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE) {
        vkDestroyCommandPool(device_, abortCommandPool_, nullptr);
    }
    abortCommandPool_ = VK_NULL_HANDLE;
}

void VulkanFrameExecutor::ResetFrameTracking(std::uint32_t framesInFlight) {
    DUCT_ASSERT(framesInFlight != 0, "Vulkan device frame ring must contain at least one slot");
    maxFramesInFlight_ = framesInFlight == 0 ? 1 : framesInFlight;
    submittedFrameSerials_.assign(maxFramesInFlight_, 0);
    submittedFrameProgress_.assign(maxFramesInFlight_, {});
    currentFrameSlot_ = 0;
    lastSubmittedFrameSlot_ = 0;
}

auto VulkanFrameExecutor::GetDeviceFrame(std::uint32_t frameSlot) noexcept
    -> VulkanDeviceFrameData* {
    return frameSlot < deviceFrames_.size() ? &deviceFrames_[frameSlot] : nullptr;
}

auto VulkanFrameExecutor::GetDeviceFrame(std::uint32_t frameSlot) const noexcept
    -> const VulkanDeviceFrameData* {
    return frameSlot < deviceFrames_.size() ? &deviceFrames_[frameSlot] : nullptr;
}

auto VulkanFrameExecutor::GetCurrentDeviceFrame() noexcept -> VulkanDeviceFrameData& {
    VulkanDeviceFrameData* frame = GetDeviceFrame(currentFrameSlot_);
    DUCT_ASSERT(frame != nullptr, "Current Vulkan device frame slot must be valid");
    return *frame;
}

auto VulkanFrameExecutor::GetCurrentDeviceFrame() const noexcept -> const VulkanDeviceFrameData& {
    const VulkanDeviceFrameData* frame = GetDeviceFrame(currentFrameSlot_);
    DUCT_ASSERT(frame != nullptr, "Current Vulkan device frame slot must be valid");
    return *frame;
}

void VulkanFrameExecutor::RequestSwapchainRecreationFromCurrentExtent() noexcept {
    if (swapchain_ == nullptr) {
        return;
    }
    framebufferResized_ = true;
    pendingWidth_ = swapchain_->GetExtent().width;
    pendingHeight_ = swapchain_->GetExtent().height;
}

void VulkanFrameExecutor::FinishSubmittedFrame() noexcept {
    currentCommandList_.reset();
    AdvanceFrameSlot();
}

void VulkanFrameExecutor::UpdateGpuIdleFromSubmittedFrames() noexcept {
    gpuIdle_ = !frameInProgress_ &&
               std::all_of(submittedFrameSerials_.begin(), submittedFrameSerials_.end(),
                           [](std::uint64_t serial) { return serial == 0; });
}

void VulkanFrameExecutor::AdvanceFrameSlot() noexcept {
    if (maxFramesInFlight_ == 0) {
        currentFrameSlot_ = 0;
        return;
    }
    currentFrameSlot_ = (currentFrameSlot_ + 1U) % maxFramesInFlight_;
}

void VulkanFrameExecutor::RecordVkFailure(const char* operation, VkResult result) {
    callbacks_.recordVkFailure(operation, result);
}

void VulkanFrameExecutor::RecordDeviceLost(std::string message) {
    callbacks_.recordDeviceLost(std::move(message));
}

auto VulkanFrameExecutor::DeviceLostMessage(const char* operation) const -> std::string {
    return callbacks_.deviceLostMessage(operation);
}

auto VulkanFrameExecutor::IsDeviceLost() const noexcept -> bool {
    return callbacks_.isDeviceLost();
}

} // namespace duct::rhi::vulkan
