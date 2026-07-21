#include "vk_frame_executor.h"

#include "vk_command_list.h"
#include "vk_common.h"
#include "vk_device.h"
#include "vk_frame.h"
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
    graphicsQueueFamily_ = info.graphicsQueueFamily;
    ownerDevice_ = &info.ownerDevice;
    callbacks_ = std::move(info.callbacks);

    if (device_ == VK_NULL_HANDLE || graphicsQueue_ == VK_NULL_HANDLE || ownerDevice_ == nullptr ||
        info.maxFramesInFlight == 0) {
        Shutdown();
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanFrameExecutor::Init: invalid device, queue, or frame count",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto callbackResult = ValidateCallbacks();
    if (callbackResult.IsErr()) {
        Shutdown();
        return callbackResult;
    }

    auto deviceFramesResult =
        CreateDeviceFrameData(device_, graphicsQueueFamily_, info.maxFramesInFlight);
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

    return Result<void>::Ok();
}

void VulkanFrameExecutor::Shutdown() noexcept {
    currentCommandList_.reset();
    frameInProgress_ = false;
    frameSlotPrepared_ = false;
    DestroyDeviceFrameData(device_, deviceFrames_);
    deviceFrames_.clear();

    device_ = VK_NULL_HANDLE;
    graphicsQueue_ = VK_NULL_HANDLE;
    graphicsQueueFamily_ = 0;
    ownerDevice_ = nullptr;
    callbacks_ = {};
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
    return device_ != VK_NULL_HANDLE && ownerDevice_ != nullptr && !deviceFrames_.empty() &&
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

auto VulkanFrameExecutor::GetCurrentFrameSlot() const noexcept -> std::uint32_t {
    return currentFrameSlot_;
}

auto VulkanFrameExecutor::IsCurrentCommandList(const RHICommandList& commandList) const noexcept
    -> bool {
    return currentCommandList_ != nullptr && currentCommandList_.get() == &commandList;
}

auto VulkanFrameExecutor::PrepareFrameSlot() -> Result<void> {
    if (!IsInitialized()) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, DeviceLostMessage("PrepareFrameSlot"),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (frameInProgress_ || frameSlotPrepared_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "PrepareFrameSlot requires no active or prepared frame",
                                 duct::ErrorSubsystem::Rendering);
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

    frameSlotPrepared_ = true;
    return Result<void>::Ok();
}

void VulkanFrameExecutor::CancelFrameSlotPreparation() noexcept {
    frameSlotPrepared_ = false;
}

auto VulkanFrameExecutor::ActivatePreparedFrame() -> Result<FrameResourceContext> {
    if (!IsInitialized() || !frameSlotPrepared_ || frameInProgress_) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::InvalidState, "ActivatePreparedFrame requires one prepared frame slot",
            duct::ErrorSubsystem::Rendering);
    }
    auto& frameData = GetCurrentDeviceFrame();
    const VkResult resetResult = vkResetFences(device_, 1, &frameData.inFlightFence);
    if (resetResult != VK_SUCCESS) {
        RecordVkFailure("vkResetFences", resetResult);
        frameSlotPrepared_ = false;
        return Result<FrameResourceContext>::Err(MakeVkError("vkResetFences", resetResult));
    }
    frameSlotPrepared_ = false;
    frameInProgress_ = true;
    ++frameSerial_;
    return Result<FrameResourceContext>::Ok(FrameResourceContext{
        .frameSlot = currentFrameSlot_,
        .framesInFlight = maxFramesInFlight_,
        .frameSerial = frameSerial_,
    });
}

auto VulkanFrameExecutor::AbortFrame(std::span<const VulkanAbortPresentationImage> images,
                                     std::span<const VkSemaphore> waitSemaphores,
                                     std::span<const VkSemaphore> signalSemaphores)
    -> Result<GpuProgressValue> {
    if (!IsInitialized() || !frameInProgress_) {
        return Result<GpuProgressValue>::Err(ErrorCode::InvalidState,
                                             "AbortFrame requires an active device frame",
                                             duct::ErrorSubsystem::Rendering);
    }
    if (images.empty() || images.size() != waitSemaphores.size() ||
        images.size() != signalSemaphores.size()) {
        return Result<GpuProgressValue>::Err(
            ErrorCode::InvalidData,
            "AbortFrame requires one wait and signal semaphore per acquired image",
            duct::ErrorSubsystem::Rendering);
    }

    auto& frameData = GetCurrentDeviceFrame();
    currentCommandList_.reset();
    VkResult result = vkResetCommandPool(device_, frameData.commandPool, 0);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkResetCommandPool (AbortFrame)", result);
        return RecoverFrameAfterFailedSubmission(
            MakeVkError("vkResetCommandPool (AbortFrame)", result));
    }

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    result = vkBeginCommandBuffer(frameData.commandBuffer, &beginInfo);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkBeginCommandBuffer (AbortFrame)", result);
        return RecoverFrameAfterFailedSubmission(
            MakeVkError("vkBeginCommandBuffer (AbortFrame)", result));
    }
    for (const VulkanAbortPresentationImage& image : images) {
        if (image.image == VK_NULL_HANDLE) {
            return RecoverFrameAfterFailedSubmission(
                Error(ErrorCode::InvalidData, "AbortFrame received a null acquired image",
                      duct::ErrorSubsystem::Rendering));
        }
        const VkImageMemoryBarrier2 barrier =
            MakeImageBarrier2(image.image, image.currentLayout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                              PipelineStageForLayout2(image.currentLayout),
                              AccessMaskForLayout2(image.currentLayout), VK_PIPELINE_STAGE_2_NONE,
                              VK_ACCESS_2_NONE, ImageSubresourceRange(VK_IMAGE_ASPECT_COLOR_BIT));
        CmdImageBarrier2(frameData.commandBuffer, barrier);
    }
    result = vkEndCommandBuffer(frameData.commandBuffer);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkEndCommandBuffer (AbortFrame)", result);
        return RecoverFrameAfterFailedSubmission(
            MakeVkError("vkEndCommandBuffer (AbortFrame)", result));
    }

    return SubmitCommandBuffer(frameData.commandBuffer, waitSemaphores, signalSemaphores);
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

auto VulkanFrameExecutor::PollCompletedGpuProgress() -> Result<GpuProgressValue> {
    if (!IsInitialized()) {
        return Result<GpuProgressValue>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                             duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<GpuProgressValue>::Err(ErrorCode::DeviceLost,
                                             DeviceLostMessage("PollCompletedGpuProgress"),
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
            return Result<GpuProgressValue>::Err(
                ErrorCode::InvalidData,
                "PollCompletedGpuProgress encountered an invalid submitted frame slot",
                duct::ErrorSubsystem::Rendering);
        }

        const VkResult fenceStatus = vkGetFenceStatus(device_, frameData->inFlightFence);
        if (fenceStatus == VK_NOT_READY) {
            continue;
        }
        if (fenceStatus != VK_SUCCESS) {
            RecordVkFailure("vkGetFenceStatus(PollCompletedGpuProgress)", fenceStatus);
            return Result<GpuProgressValue>::Err(
                MakeVkError("vkGetFenceStatus(PollCompletedGpuProgress)", fenceStatus));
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
    return Result<GpuProgressValue>::Ok(completedGpuProgress_);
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
            "Activate a prepared presentation frame before querying the frame-resource context.",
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

    currentCommandList_ =
        std::make_unique<VulkanCommandList>(*ownerDevice_, frameData.commandBuffer);

    return Result<RHICommandList*>::Ok(currentCommandList_.get());
}

auto VulkanFrameExecutor::Submit(RHICommandList& cmdList,
                                 std::span<const VkSemaphore> waitSemaphores,
                                 std::span<const VkSemaphore> signalSemaphores)
    -> Result<GpuProgressValue> {
    if (!IsInitialized()) {
        return Result<GpuProgressValue>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                             duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<GpuProgressValue>::Err(ErrorCode::DeviceLost, DeviceLostMessage("Submit"),
                                             duct::ErrorSubsystem::Rendering);
    }
    if (!frameInProgress_ || waitSemaphores.empty() ||
        waitSemaphores.size() != signalSemaphores.size()) {
        return Result<GpuProgressValue>::Err(
            ErrorCode::InvalidState,
            "Submit requires an active frame and balanced presentation synchronization",
            duct::ErrorSubsystem::Rendering);
    }

    if (!currentCommandList_ || &cmdList != currentCommandList_.get()) {
        return Result<GpuProgressValue>::Err(ErrorCode::InvalidData,
                                             "Submit: command list not from this device/frame",
                                             duct::ErrorSubsystem::Rendering);
    }

    auto* vkCmdList = currentCommandList_.get();
    const auto pendingTextureLayouts = vkCmdList->GetPendingTextureLayouts();
    auto submitted =
        SubmitCommandBuffer(vkCmdList->GetVkCommandBuffer(), waitSemaphores, signalSemaphores);
    if (submitted.IsErr()) {
        return submitted;
    }
    for (const auto& pending : pendingTextureLayouts) {
        callbacks_.commitTextureLayout(pending.first, pending.second);
    }
    return submitted;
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

auto VulkanFrameExecutor::SubmitCommandBuffer(VkCommandBuffer commandBuffer,
                                              std::span<const VkSemaphore> waitSemaphores,
                                              std::span<const VkSemaphore> signalSemaphores)
    -> Result<GpuProgressValue> {
    if (!frameInProgress_ || commandBuffer == VK_NULL_HANDLE || waitSemaphores.empty() ||
        waitSemaphores.size() != signalSemaphores.size()) {
        return Result<GpuProgressValue>::Err(
            ErrorCode::InvalidState,
            "SubmitCommandBuffer requires an active frame and balanced presentation sync",
            duct::ErrorSubsystem::Rendering);
    }

    std::vector<VkSemaphoreSubmitInfo> waitInfos;
    std::vector<VkSemaphoreSubmitInfo> signalInfos;
    waitInfos.reserve(waitSemaphores.size());
    signalInfos.reserve(signalSemaphores.size());
    for (VkSemaphore semaphore : waitSemaphores) {
        if (semaphore == VK_NULL_HANDLE) {
            return RecoverFrameAfterFailedSubmission(
                Error(ErrorCode::InvalidData, "SubmitCommandBuffer received a null wait semaphore",
                      duct::ErrorSubsystem::Rendering));
        }
        waitInfos.push_back(VkSemaphoreSubmitInfo{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .pNext = nullptr,
            .semaphore = semaphore,
            .value = 0,
            .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            .deviceIndex = 0,
        });
    }
    for (VkSemaphore semaphore : signalSemaphores) {
        if (semaphore == VK_NULL_HANDLE) {
            return RecoverFrameAfterFailedSubmission(Error(
                ErrorCode::InvalidData, "SubmitCommandBuffer received a null signal semaphore",
                duct::ErrorSubsystem::Rendering));
        }
        signalInfos.push_back(VkSemaphoreSubmitInfo{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .pNext = nullptr,
            .semaphore = semaphore,
            .value = 0,
            .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            .deviceIndex = 0,
        });
    }

    VkCommandBufferSubmitInfo commandInfo{};
    commandInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
    commandInfo.commandBuffer = commandBuffer;
    VkSubmitInfo2 submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
    submitInfo.waitSemaphoreInfoCount = static_cast<std::uint32_t>(waitInfos.size());
    submitInfo.pWaitSemaphoreInfos = waitInfos.data();
    submitInfo.commandBufferInfoCount = 1;
    submitInfo.pCommandBufferInfos = &commandInfo;
    submitInfo.signalSemaphoreInfoCount = static_cast<std::uint32_t>(signalInfos.size());
    submitInfo.pSignalSemaphoreInfos = signalInfos.data();

    auto& frameData = GetCurrentDeviceFrame();
    const VkResult submitResult =
        vkQueueSubmit2(graphicsQueue_, 1, &submitInfo, frameData.inFlightFence);
    if (submitResult != VK_SUCCESS) {
        RecordVkFailure("vkQueueSubmit2", submitResult);
        return RecoverFrameAfterFailedSubmission(MakeVkError("vkQueueSubmit2", submitResult));
    }

    gpuIdle_ = false;
    const GpuProgressValue submittedProgress{++gpuProgressCounter_};
    lastSubmittedGpuProgress_ = submittedProgress;
    submittedFrameProgress_[currentFrameSlot_] = submittedProgress;
    submittedFrameSerials_[currentFrameSlot_] = frameSerial_;
    frameInProgress_ = false;
    lastSubmittedFrameSlot_ = currentFrameSlot_;
    FinishSubmittedFrame();
    return Result<GpuProgressValue>::Ok(submittedProgress);
}

auto VulkanFrameExecutor::RecoverFrameAfterFailedSubmission(Error failure)
    -> Result<GpuProgressValue> {
    auto& frameData = GetCurrentDeviceFrame();
    frameInProgress_ = false;
    frameSlotPrepared_ = false;
    currentCommandList_.reset();
    auto fenceRecovery = RecreateDeviceFrameFenceSignaled(device_, frameData);
    if (fenceRecovery.IsErr()) {
        failure = std::move(failure).WithRelated(
            std::move(fenceRecovery).TakeError().WithContext("recovering the device frame fence"));
    }
    UpdateGpuIdleFromSubmittedFrames();
    return Result<GpuProgressValue>::Err(std::move(failure));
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
