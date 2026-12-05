#include "vk_frame_executor.h"

#include "engine/rendering/vulkan/vk_command_list.h"
#include "engine/rendering/vulkan/vk_common.h"
#include "engine/rendering/vulkan/vk_device.h"
#include "engine/rendering/vulkan/vk_frame.h"
#include "vk_sync.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace duct::rhi::vulkan {

FrameExecutor::~FrameExecutor() {
    Shutdown();
}

auto FrameExecutor::Init(FrameExecutorInitInfo info) -> Result<void> {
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
    VkSemaphoreTypeCreateInfo timelineType{};
    timelineType.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
    timelineType.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    VkSemaphoreCreateInfo timelineInfo{};
    timelineInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    timelineInfo.pNext = &timelineType;
    generation_ = info.ownerDevice.QueueDeviceGeneration();
    topology_ = info.topology;
    for (std::size_t ch = 0; ch < workQueues_.size(); ++ch) {
        auto& queue = workQueues_[ch];
        queue.queue = info.queues[ch];
        queue.family = info.queueFamilies[ch];
        if (queue.queue == VK_NULL_HANDLE)
            continue;
        const auto result = vkCreateSemaphore(device_, &timelineInfo, nullptr, &queue.timeline);
        if (result != VK_SUCCESS) {
            RecordVkFailure("vkCreateSemaphore(work queue timeline)", result);
            Shutdown();
            return Result<void>::Err(MakeVkError("vkCreateSemaphore(work queue timeline)", result));
        }
    }
    ResetFrameTracking(static_cast<std::uint32_t>(deviceFrames_.size()));

    return Result<void>::Ok();
}

void FrameExecutor::Shutdown() noexcept {
    currentCommandList_.reset();
    pendingReleases_.clear();
    frameInProgress_ = false;
    frameSlotPrepared_ = false;
    DestroyDeviceFrameData(device_, deviceFrames_);
    deviceFrames_.clear();
    for (auto& queue : workQueues_) {
        for (auto& recording : queue.recordings) {
            recording.list.reset();
            DestroyDeviceFrameData(device_, std::span(&recording.commands, 1));
        }
        if (queue.timeline != VK_NULL_HANDLE)
            vkDestroySemaphore(device_, queue.timeline, nullptr);
        queue = {};
    }
    topology_ = {};
    generation_ = 0;

    device_ = VK_NULL_HANDLE;
    graphicsQueue_ = VK_NULL_HANDLE;
    graphicsQueueFamily_ = 0;
    ownerDevice_ = nullptr;
    callbacks_ = {};
    maxFramesInFlight_ = 1;
    currentFrameSlot_ = 0;
    lastSubmittedFrameSlot_ = 0;
    frameBatchWork_.clear();
    submittedFrameSerials_.clear();
    submittedFrameProgress_.clear();
    lastSubmittedGpuProgress_ = {};
    completedGpuProgress_ = {};
    frameSerial_ = 0;
}

auto FrameExecutor::IsInitialized() const noexcept -> bool {
    return device_ != VK_NULL_HANDLE && ownerDevice_ != nullptr && !deviceFrames_.empty() &&
           deviceFrames_.size() == maxFramesInFlight_;
}

auto FrameExecutor::IsFrameInProgress() const noexcept -> bool {
    return frameInProgress_;
}

auto FrameExecutor::HasUnsubmittedCommands() const noexcept -> bool {
    if (frameInProgress_)
        return true;
    for (const auto& queue : workQueues_) {
        if (std::ranges::any_of(queue.recordings, [](const auto& recording) {
                return recording.list && recording.submitted == 0;
            }))
            return true;
    }
    return false;
}

auto FrameExecutor::GetFramesInFlight() const noexcept -> std::uint32_t {
    return maxFramesInFlight_;
}

auto FrameExecutor::GetLastSubmittedFrameSlot() const noexcept -> std::uint32_t {
    return lastSubmittedFrameSlot_;
}

auto FrameExecutor::GetCurrentFrameSlot() const noexcept -> std::uint32_t {
    return currentFrameSlot_;
}

auto FrameExecutor::IsCurrentCommandList(const rhi::CommandList& commandList) const noexcept
    -> bool {
    return currentCommandList_ != nullptr && currentCommandList_.get() == &commandList;
}

void FrameExecutor::RetainFrameBatch(std::uint32_t slot, QueuePoint point) noexcept {
    frameBatchWork_[slot] = Join(frameBatchWork_[slot], FrontierAt(point));
}

auto FrameExecutor::PrepareFrameSlot() -> Result<void> {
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

    auto waited = WaitForGraphicsPoint(submittedFrameProgress_[currentFrameSlot_]);
    if (waited.IsErr())
        return waited;
    auto& extra = frameBatchWork_[currentFrameSlot_];
    if (!extra.IsEmpty()) {
        for (std::size_t lane = 0; lane < kGpuQueueCount; ++lane) {
            if (!extra.values[lane])
                continue;
            VkSemaphoreWaitInfo wait{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
                                     .semaphoreCount = 1,
                                     .pSemaphores = &workQueues_[lane].timeline,
                                     .pValues = &extra.values[lane]};
            const auto result = vkWaitSemaphores(device_, &wait, UINT64_MAX);
            if (result != VK_SUCCESS) {
                RecordVkFailure("vkWaitSemaphores(frame batch)", result);
                return Result<void>::Err(MakeVkError("vkWaitSemaphores(frame batch)", result));
            }
        }
        extra = {};
    }
    auto polled = PollCompletedFrontier();
    if (polled.IsErr())
        return Result<void>::Err(std::move(polled).TakeError());

    frameSlotPrepared_ = true;
    return Result<void>::Ok();
}

void FrameExecutor::CancelFrameSlotPreparation() noexcept {
    frameSlotPrepared_ = false;
}

auto FrameExecutor::ActivatePreparedFrame() -> Result<FrameResourceContext> {
    if (!IsInitialized() || !frameSlotPrepared_ || frameInProgress_) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::InvalidState, "ActivatePreparedFrame requires one prepared frame slot",
            duct::ErrorSubsystem::Rendering);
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

auto FrameExecutor::AbortFrame(std::span<const AbortPresentationImage> images,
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
    for (const AbortPresentationImage& image : images) {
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

void FrameExecutor::WaitIdle() noexcept {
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

void FrameExecutor::MarkDeviceIdleAfterExternalWait() noexcept {
    completedGpuProgress_ = lastSubmittedGpuProgress_;
    for (auto& queue : workQueues_)
        queue.completed = queue.submitted;
    std::fill(submittedFrameSerials_.begin(), submittedFrameSerials_.end(), 0);
    std::fill(submittedFrameProgress_.begin(), submittedFrameProgress_.end(), GpuProgressValue{});
    callbacks_.collectRetired();
}

auto FrameExecutor::WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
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

    auto waited = WaitForGraphicsPoint(submittedFrameProgress_[context.frameSlot]);
    if (waited.IsErr())
        return waited;
    CollectCompletedFrameSlots();
    return Result<void>::Ok();
}

auto FrameExecutor::WaitForGraphicsPoint(GpuProgressValue progress) -> Result<void> {
    if (progress <= completedGpuProgress_)
        return Result<void>::Ok();
    VkSemaphoreWaitInfo wait{};
    wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
    wait.semaphoreCount = 1;
    wait.pSemaphores = &workQueues_[0].timeline;
    wait.pValues = &progress.value;
    const auto result = vkWaitSemaphores(device_, &wait, UINT64_MAX);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkWaitSemaphores(graphics timeline)", result);
        return Result<void>::Err(MakeVkError("vkWaitSemaphores(graphics timeline)", result));
    }
    completedGpuProgress_ = progress;
    return Result<void>::Ok();
}

void FrameExecutor::CollectCompletedFrameSlots() noexcept {
    for (std::uint32_t slot = 0; slot < maxFramesInFlight_; ++slot) {
        if (submittedFrameSerials_[slot] == 0 ||
            submittedFrameProgress_[slot] > completedGpuProgress_)
            continue;
        submittedFrameSerials_[slot] = 0;
        submittedFrameProgress_[slot] = {};
    }
    callbacks_.collectRetired();
}

auto FrameExecutor::GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue {
    return lastSubmittedGpuProgress_;
}

auto FrameExecutor::GetCompletedGpuProgress() const noexcept -> GpuProgressValue {
    return completedGpuProgress_;
}

auto FrameExecutor::PollCompletedGpuProgress() -> Result<GpuProgressValue> {
    if (!IsInitialized()) {
        return Result<GpuProgressValue>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                             duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<GpuProgressValue>::Err(ErrorCode::DeviceLost,
                                             DeviceLostMessage("PollCompletedGpuProgress"),
                                             duct::ErrorSubsystem::Rendering);
    }

    auto result = PollCompletedFrontier();
    if (result.IsErr())
        return Result<GpuProgressValue>::Err(std::move(result).TakeError());
    return Result<GpuProgressValue>::Ok(completedGpuProgress_);
}

auto FrameExecutor::WorkQueueFamily(GpuQueueClass channel) const noexcept -> std::uint32_t {
    return workQueues_[QueueIndex(channel)].family;
}

auto FrameExecutor::GetLastSubmittedFrontier() const noexcept -> GpuFrontier {
    return {{lastSubmittedGpuProgress_.value, workQueues_[1].submitted, workQueues_[2].submitted},
            generation_};
}

auto FrameExecutor::GetCompletedFrontier() const noexcept -> GpuFrontier {
    return {{completedGpuProgress_.value, workQueues_[1].completed, workQueues_[2].completed},
            generation_};
}

auto FrameExecutor::PollCompletedFrontier() -> Result<GpuFrontier> {
    if (!IsInitialized())
        return Result<GpuFrontier>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                        ErrorSubsystem::Rendering);
    if (IsDeviceLost())
        return Result<GpuFrontier>::Err(ErrorCode::DeviceLost,
                                        DeviceLostMessage("PollCompletedFrontier"),
                                        ErrorSubsystem::Rendering);
    auto done = GetCompletedFrontier();
    for (std::size_t ch = 0; ch < workQueues_.size(); ++ch) {
        const auto& queue = workQueues_[ch];
        if (queue.timeline == VK_NULL_HANDLE ||
            done.values[ch] == GetLastSubmittedFrontier().values[ch])
            continue;
        const auto result = vkGetSemaphoreCounterValue(device_, queue.timeline, &done.values[ch]);
        if (result != VK_SUCCESS) {
            RecordVkFailure("vkGetSemaphoreCounterValue", result);
            return Result<GpuFrontier>::Err(MakeVkError("vkGetSemaphoreCounterValue", result));
        }
    }
    completedGpuProgress_.value = done.values[0];
    for (std::size_t ch = 1; ch < workQueues_.size(); ++ch)
        workQueues_[ch].completed = done.values[ch];
    CollectCompletedFrameSlots();
    return Result<GpuFrontier>::Ok(done);
}

auto FrameExecutor::IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool {
    return value.value <= completedGpuProgress_.value;
}

auto FrameExecutor::IssueCompletedRetirementToken(GpuQueueClass, const char* debugName)
    -> Result<GpuRetirementToken> {
    if (device_ == VK_NULL_HANDLE) {
        return Result<GpuRetirementToken>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                               duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<GpuRetirementToken>::Err(ErrorCode::DeviceLost,
                                               DeviceLostMessage("GpuRetirementToken"),
                                               duct::ErrorSubsystem::Rendering);
    }
    if (HasUnsubmittedCommands()) {
        return Result<GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                ": cannot issue an already-completed retirement token while a frame is in "
                "progress",
            duct::ErrorSubsystem::Rendering);
    }
    auto polled = PollCompletedGpuProgress();
    if (polled.IsErr())
        return Result<GpuRetirementToken>::Err(std::move(polled).TakeError());
    if (!Completed(GetCompletedFrontier(), GetLastSubmittedFrontier())) {
        return Result<GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                ": cannot issue an already-completed retirement token while submitted GPU work "
                "is still in flight",
            duct::ErrorSubsystem::Rendering);
    }

    // A device with no submitted work still needs a nonzero completed proof. Signal on the
    // owner thread only after polling the queue idle, using the same monotonic sequence.
    auto progress = lastSubmittedGpuProgress_;
    if (!progress.IsValid()) {
        VkSemaphoreSignalInfo signal{};
        signal.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO;
        signal.semaphore = workQueues_[0].timeline;
        signal.value = 1;
        const auto result = vkSignalSemaphore(device_, &signal);
        if (result != VK_SUCCESS) {
            RecordVkFailure("vkSignalSemaphore(completed retirement)", result);
            return Result<GpuRetirementToken>::Err(
                MakeVkError("vkSignalSemaphore(completed retirement)", result));
        }
        progress.value = signal.value;
        lastSubmittedGpuProgress_ = completedGpuProgress_ = progress;
    }
    return Result<GpuRetirementToken>::Ok(GpuRetirementToken{
        .frontier = GetLastSubmittedFrontier(),
        .frameSerial = frameSerial_,
    });
}

auto FrameExecutor::GetFrameResourceContext() const -> Result<FrameResourceContext> {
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

auto FrameExecutor::BeginCommandList() -> Result<rhi::CommandList*> {
    if (!IsInitialized()) {
        return Result<rhi::CommandList*>::Err(ErrorCode::NotInitialized, "Device not initialized",
                                              duct::ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<rhi::CommandList*>::Err(ErrorCode::DeviceLost,
                                              DeviceLostMessage("BeginCommandList"),
                                              duct::ErrorSubsystem::Rendering);
    }

    auto& frameData = GetCurrentDeviceFrame();

    VkResult result = vkResetCommandPool(device_, frameData.commandPool, 0);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkResetCommandPool", result);
        return Result<rhi::CommandList*>::Err(MakeVkError("vkResetCommandPool", result));
    }

    currentCommandList_ = std::make_unique<CommandList>(*ownerDevice_, frameData.commandBuffer,
                                                        GpuQueueClass::Graphics, true);

    return Result<rhi::CommandList*>::Ok(currentCommandList_.get());
}

auto FrameExecutor::AcquireQueueCommandList(GpuQueueClass channel) -> Result<rhi::CommandList*> {
    using R = Result<rhi::CommandList*>;
    const auto ch = QueueIndex(channel);
    if (ch >= workQueues_.size() || !IsInitialized() || workQueues_[ch].queue == VK_NULL_HANDLE)
        return R::Err(ErrorCode::InvalidState, "Acquire requires an actual work queue",
                      ErrorSubsystem::Rendering);
    auto done = PollCompletedFrontier();
    if (done.IsErr())
        return R::Err(std::move(done).TakeError());
    auto& queue = workQueues_[ch];
    for (auto& recording : queue.recordings) {
        if (recording.list &&
            (recording.submitted == 0 || recording.submitted > done.Unwrap().values[ch]))
            continue;
        recording.list.reset();
        const auto reset = vkResetCommandPool(device_, recording.commands.commandPool, 0);
        if (reset != VK_SUCCESS) {
            RecordVkFailure("vkResetCommandPool(queue recording)", reset);
            return R::Err(MakeVkError("vkResetCommandPool(queue recording)", reset));
        }
        recording.list =
            std::make_unique<CommandList>(*ownerDevice_, recording.commands.commandBuffer, channel);
        recording.submitted = 0;
        return R::Ok(recording.list.get());
    }

    auto commands = CreateDeviceFrameData(device_, queue.family, 1);
    if (commands.IsErr())
        return R::Err(std::move(commands).TakeError());
    auto native = commands.Unwrap()[0];
    queue.recordings.push_back(
        {native, std::make_unique<CommandList>(*ownerDevice_, native.commandBuffer, channel), 0});
    return R::Ok(queue.recordings.back().list.get());
}

auto FrameExecutor::DiscardQueueCommandList(rhi::CommandList& list) -> Result<void> {
    for (auto& queue : workQueues_) {
        for (auto& recording : queue.recordings) {
            if (recording.list.get() == &list && recording.submitted == 0) {
                recording.list.reset();
                callbacks_.collectRetired();
                return Result<void>::Ok();
            }
        }
    }
    return Result<void>::Err(ErrorCode::InvalidState, "List is not an unsubmitted Vulkan recording",
                             ErrorSubsystem::Rendering);
}

void FrameExecutor::ForgetPendingRelease(BufferHandle handle) noexcept {
    std::erase_if(pendingReleases_,
                  [&](const auto& entry) { return entry.handoff.buffer == handle; });
}

void FrameExecutor::ForgetPendingRelease(TextureHandle handle) noexcept {
    std::erase_if(pendingReleases_,
                  [&](const auto& entry) { return entry.handoff.texture == handle; });
}

auto FrameExecutor::ResolveWaits(GpuQueueClass channel, std::span<const QueuePoint> waits) const
    -> Result<GpuFrontier> {
    const auto ch = QueueIndex(channel);
    const auto submitted = GetLastSubmittedFrontier();
    GpuFrontier dependencies{.deviceGeneration = generation_};
    for (const auto point : waits) {
        const auto index = QueueIndex(point.queue);
        if (index >= workQueues_.size() || point.deviceGeneration != generation_ ||
            point.value == 0 || point.value > submitted.values[index])
            return Result<GpuFrontier>::Err(ErrorCode::InvalidData,
                                            "Wait is not a submitted point on this device",
                                            ErrorSubsystem::Rendering);
        if (index != ch)
            dependencies.values[index] = (std::max)(dependencies.values[index], point.value);
    }
    return Result<GpuFrontier>::Ok(dependencies);
}

auto FrameExecutor::ApplyHandoffs(std::vector<PendingRelease>& releases,
                                  std::span<const QueueHandoff> handoffs, QueuePoint point,
                                  GpuFrontier dependencies) -> Result<void> {
    // Validate and stage the change before native submit. Cancel never modifies a receipt,
    // and a submitted acquire consumes exactly one matching release.
    for (const auto& handoff : handoffs) {
        auto found = std::ranges::find_if(releases, [&](const auto& release) {
            return handoff.texture == release.handoff.texture &&
                   handoff.buffer == release.handoff.buffer;
        });
        if (handoff.release == point.queue) {
            if (found != releases.end())
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan release would replace an unacquired ownership receipt",
                    ErrorSubsystem::Rendering);
            releases.push_back({handoff, point});
        } else {
            if (found == releases.end() || found->handoff != handoff ||
                !Completed(dependencies, FrontierAt(found->point)))
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Vulkan acquire must match and wait for its submitted release",
                    ErrorSubsystem::Rendering);
            releases.erase(found);
        }
    }
    return Result<void>::Ok();
}

auto FrameExecutor::SubmitQueueBatch(GpuQueueClass channel,
                                     std::span<rhi::CommandList* const> lists,
                                     std::span<const QueuePoint> waits)
    -> Result<SubmitQueueBatchOutcome> {
    using R = Result<SubmitQueueBatchOutcome>;
    const auto ch = QueueIndex(channel);
    if (ch >= workQueues_.size() || !IsInitialized() || workQueues_[ch].queue == VK_NULL_HANDLE ||
        lists.empty())
        return R::Err(ErrorCode::InvalidState,
                      "Submit requires a non-empty batch on an actual queue",
                      ErrorSubsystem::Rendering);
    if (IsDeviceLost())
        return R::Err(ErrorCode::DeviceLost, DeviceLostMessage("SubmitQueueBatch"),
                      ErrorSubsystem::Rendering);
    auto& queue = workQueues_[ch];
    std::vector<WorkQueue::Recording*> recordings;
    std::vector<VkCommandBufferSubmitInfo> commands;
    CommandList::BatchTextureLayouts priorLayouts;
    recordings.reserve(lists.size());
    commands.reserve(lists.size());
    for (const auto* list : lists) {
        auto record = std::ranges::find_if(queue.recordings, [list](const auto& recording) {
            return recording.list && recording.list.get() == list;
        });
        if (record == queue.recordings.end() || record->submitted != 0 ||
            !record->list->IsExecutable() ||
            !record->list->GetPendingPresentationLayouts().empty() ||
            std::ranges::find(recordings, &*record) != recordings.end())
            return R::Err(ErrorCode::InvalidState, "Batch contains an invalid Vulkan command list",
                          ErrorSubsystem::Rendering);
        DUCT_TRY(record->list->ValidateBatchEntryStates(priorLayouts));
        DUCT_TRY(record->list->ValidateTimestampSubmission());
        for (const auto* prior : recordings)
            if (TimestampRangesOverlap(prior->list->TimestampRanges(),
                                       record->list->TimestampRanges()))
                return R::Err(ErrorCode::InvalidState, "Batch reuses a timestamp query range",
                              ErrorSubsystem::Rendering);
        recordings.push_back(&*record);
        commands.push_back({.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                            .commandBuffer = record->commands.commandBuffer});
        if (recordings.size() < lists.size()) {
            for (const auto& [texture, layout] : record->list->GetPendingTextureLayouts())
                priorLayouts.insert_or_assign(texture, layout);
        }
    }

    DUCT_TRY_ASSIGN(const auto dependencies, ResolveWaits(channel, waits));
    std::array<VkSemaphoreSubmitInfo, kGpuQueueCount> nativeWaits{};
    std::uint32_t waitCount = 0;
    for (std::size_t i = 0; i < workQueues_.size(); ++i) {
        if (dependencies.values[i] != 0)
            nativeWaits[waitCount++] = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                                        .semaphore = workQueues_[i].timeline,
                                        .value = dependencies.values[i],
                                        .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
    }
    const auto value = GetLastSubmittedFrontier().values[ch] + 1;
    const QueuePoint point{channel, value, generation_};
    std::optional<std::vector<PendingRelease>> releases;
    for (const auto* recording : recordings) {
        const auto handoffs = recording->list->GetQueueHandoffs();
        if (handoffs.empty())
            continue;
        if (!releases)
            releases.emplace(pendingReleases_);
        DUCT_TRY(ApplyHandoffs(*releases, handoffs, point, dependencies));
    }
    const VkSemaphoreSubmitInfo signal{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                                       .semaphore = queue.timeline,
                                       .value = value,
                                       .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
    const VkSubmitInfo2 info{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                             .waitSemaphoreInfoCount = waitCount,
                             .pWaitSemaphoreInfos = nativeWaits.data(),
                             .commandBufferInfoCount = static_cast<std::uint32_t>(commands.size()),
                             .pCommandBufferInfos = commands.data(),
                             .signalSemaphoreInfoCount = 1,
                             .pSignalSemaphoreInfos = &signal};
    for (auto* recording : recordings)
        recording->list->ResetHostTimestamps();
    const auto result = vkQueueSubmit2(queue.queue, 1, &info, VK_NULL_HANDLE);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkQueueSubmit2(work queue)", result);
        auto error = MakeVkError("vkQueueSubmit2(work queue)", result);
        if (result == VK_ERROR_DEVICE_LOST)
            return R::Ok(UntrackableSubmission(std::move(error)));
        return R::Err(std::move(error));
    }

    if (channel == GpuQueueClass::Graphics)
        lastSubmittedGpuProgress_.value = value;
    else
        queue.submitted = value;
    if (releases)
        pendingReleases_.swap(*releases);
    for (auto* recording : recordings) {
        recording->submitted = value;
        recording->list->CommitTimestampSubmission(point);
        for (const auto& [texture, layout] : recording->list->GetPendingTextureLayouts())
            callbacks_.commitTextureLayout(texture, layout);
    }
    callbacks_.collectRetired();
    return R::Ok(point);
}

auto FrameExecutor::Submit(rhi::CommandList& cmdList, std::span<const VkSemaphore> waitSemaphores,
                           std::span<const VkSemaphore> signalSemaphores,
                           std::span<const QueuePoint> waits) -> Result<GpuProgressValue> {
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
    GpuFrontier dependencies;
    if (!waits.empty()) {
        DUCT_TRY_ASSIGN(dependencies, ResolveWaits(GpuQueueClass::Graphics, waits));
    }
    const auto handoffs = vkCmdList->GetQueueHandoffs();
    std::optional<std::vector<PendingRelease>> releases;
    if (!handoffs.empty()) {
        releases.emplace(pendingReleases_);
        DUCT_TRY(ApplyHandoffs(
            *releases, handoffs,
            {GpuQueueClass::Graphics, lastSubmittedGpuProgress_.value + 1, generation_},
            dependencies));
    }
    DUCT_TRY(vkCmdList->ValidateBatchEntryStates());
    DUCT_TRY(vkCmdList->ValidateTimestampSubmission());
    auto submitted = SubmitCommandBuffer(vkCmdList->GetVkCommandBuffer(), waitSemaphores,
                                         signalSemaphores, dependencies, vkCmdList);
    if (submitted.IsErr()) {
        return submitted;
    }
    if (releases)
        pendingReleases_.swap(*releases);
    for (const auto& pending : pendingTextureLayouts) {
        callbacks_.commitTextureLayout(pending.first, pending.second);
    }
    return submitted;
}

auto FrameExecutor::ValidateCallbacks() const -> Result<void> {
    if (!callbacks_.isDeviceLost || !callbacks_.deviceLostMessage || !callbacks_.recordVkFailure ||
        !callbacks_.collectRetired || !callbacks_.commitTextureLayout) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "VulkanFrameExecutor::Init: missing required callback",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto FrameExecutor::SubmitCommandBuffer(VkCommandBuffer commandBuffer,
                                        std::span<const VkSemaphore> waitSemaphores,
                                        std::span<const VkSemaphore> signalSemaphores,
                                        GpuFrontier dependencies, CommandList* timestampList)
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
    signalInfos.reserve(signalSemaphores.size() + 1);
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
    for (std::size_t queue = 0; queue < kGpuQueueCount; ++queue) {
        if (dependencies.values[queue] == 0)
            continue;
        waitInfos.push_back({.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                             .semaphore = workQueues_[queue].timeline,
                             .value = dependencies.values[queue],
                             .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT});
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

    const GpuProgressValue submittedProgress{lastSubmittedGpuProgress_.value + 1};
    VkSemaphoreSubmitInfo timelineSignal{};
    timelineSignal.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
    timelineSignal.semaphore = workQueues_[0].timeline;
    timelineSignal.value = submittedProgress.value;
    timelineSignal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    signalInfos.push_back(timelineSignal);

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

    const VkResult submitResult = vkQueueSubmit2(graphicsQueue_, 1, &submitInfo, VK_NULL_HANDLE);
    if (submitResult != VK_SUCCESS) {
        RecordVkFailure("vkQueueSubmit2", submitResult);
        return RecoverFrameAfterFailedSubmission(MakeVkError("vkQueueSubmit2", submitResult));
    }

    lastSubmittedGpuProgress_ = submittedProgress;
    submittedFrameProgress_[currentFrameSlot_] = submittedProgress;
    submittedFrameSerials_[currentFrameSlot_] = frameSerial_;
    if (timestampList)
        timestampList->CommitTimestampSubmission(
            {GpuQueueClass::Graphics, submittedProgress.value, generation_});
    frameInProgress_ = false;
    lastSubmittedFrameSlot_ = currentFrameSlot_;
    FinishSubmittedFrame();
    callbacks_.collectRetired();
    return Result<GpuProgressValue>::Ok(submittedProgress);
}

auto FrameExecutor::RecoverFrameAfterFailedSubmission(Error failure) -> Result<GpuProgressValue> {
    frameInProgress_ = false;
    frameSlotPrepared_ = false;
    if (!IsDeviceLost())
        currentCommandList_.reset();
    return Result<GpuProgressValue>::Err(std::move(failure));
}

void FrameExecutor::ResetFrameTracking(std::uint32_t framesInFlight) {
    DUCT_ASSERT(framesInFlight != 0, "Vulkan device frame ring must contain at least one slot");
    maxFramesInFlight_ = framesInFlight == 0 ? 1 : framesInFlight;
    frameBatchWork_.assign(maxFramesInFlight_, {});
    submittedFrameSerials_.assign(maxFramesInFlight_, 0);
    submittedFrameProgress_.assign(maxFramesInFlight_, {});
    currentFrameSlot_ = 0;
    lastSubmittedFrameSlot_ = 0;
}

auto FrameExecutor::GetDeviceFrame(std::uint32_t frameSlot) noexcept -> DeviceFrameData* {
    return frameSlot < deviceFrames_.size() ? &deviceFrames_[frameSlot] : nullptr;
}

auto FrameExecutor::GetDeviceFrame(std::uint32_t frameSlot) const noexcept
    -> const DeviceFrameData* {
    return frameSlot < deviceFrames_.size() ? &deviceFrames_[frameSlot] : nullptr;
}

auto FrameExecutor::GetCurrentDeviceFrame() noexcept -> DeviceFrameData& {
    DeviceFrameData* frame = GetDeviceFrame(currentFrameSlot_);
    DUCT_ASSERT(frame != nullptr, "Current Vulkan device frame slot must be valid");
    return *frame;
}

auto FrameExecutor::GetCurrentDeviceFrame() const noexcept -> const DeviceFrameData& {
    const DeviceFrameData* frame = GetDeviceFrame(currentFrameSlot_);
    DUCT_ASSERT(frame != nullptr, "Current Vulkan device frame slot must be valid");
    return *frame;
}

void FrameExecutor::FinishSubmittedFrame() noexcept {
    currentCommandList_.reset();
    AdvanceFrameSlot();
}

void FrameExecutor::AdvanceFrameSlot() noexcept {
    if (maxFramesInFlight_ == 0) {
        currentFrameSlot_ = 0;
        return;
    }
    currentFrameSlot_ = (currentFrameSlot_ + 1U) % maxFramesInFlight_;
}

void FrameExecutor::RecordVkFailure(const char* operation, VkResult result) {
    callbacks_.recordVkFailure(operation, result);
}

auto FrameExecutor::DeviceLostMessage(const char* operation) const -> std::string {
    return callbacks_.deviceLostMessage(operation);
}

auto FrameExecutor::IsDeviceLost() const noexcept -> bool {
    return callbacks_.isDeviceLost();
}

} // namespace duct::rhi::vulkan
