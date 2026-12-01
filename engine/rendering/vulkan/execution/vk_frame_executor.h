#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/vulkan/vk_command_list.h"
#include "engine/rendering/vulkan/vk_frame.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace duct::rhi::vulkan {

class CommandList;
class Device;

struct AbortPresentationImage {
    VkImage image = VK_NULL_HANDLE;
    VkImageLayout currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
};

struct FrameExecutorCallbacks {
    std::function<bool()> isDeviceLost;
    std::function<std::string(const char*)> deviceLostMessage;
    std::function<void(const char*, VkResult)> recordVkFailure;
    std::function<void()> collectRetired;
    std::function<void(TextureHandle, VkImageLayout)> commitTextureLayout;
};

struct FrameExecutorInitInfo {
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily = 0;
    std::array<std::uint32_t, kGpuQueueCount> queueFamilies{};
    std::array<VkQueue, kGpuQueueCount> queues{};
    QueueTopology topology;
    std::uint32_t maxFramesInFlight = 1;
    Device& ownerDevice;
    FrameExecutorCallbacks callbacks;
};

class FrameExecutor {
  public:
    FrameExecutor() noexcept = default;
    ~FrameExecutor();

    FrameExecutor(const FrameExecutor&) = delete;
    auto operator=(const FrameExecutor&) -> FrameExecutor& = delete;
    FrameExecutor(FrameExecutor&& other) = delete;
    auto operator=(FrameExecutor&& other) -> FrameExecutor& = delete;

    [[nodiscard]] auto Init(FrameExecutorInitInfo info) -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto IsInitialized() const noexcept -> bool;
    [[nodiscard]] auto IsFrameInProgress() const noexcept -> bool;
    [[nodiscard]] auto HasUnsubmittedCommands() const noexcept -> bool;
    [[nodiscard]] auto GetFramesInFlight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetLastSubmittedFrameSlot() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetCurrentFrameSlot() const noexcept -> std::uint32_t;
    [[nodiscard]] auto IsCurrentCommandList(const rhi::CommandList& commandList) const noexcept
        -> bool;

    // Waits for the next device-global frame slot without advancing it. Target
    // acquire semaphores are indexed with GetCurrentFrameSlot() only after this succeeds.
    [[nodiscard]] auto PrepareFrameSlot() -> Result<void>;
    void CancelFrameSlotPreparation() noexcept;
    [[nodiscard]] auto ActivatePreparedFrame() -> Result<FrameResourceContext>;
    [[nodiscard]] auto AbortFrame(std::span<const AbortPresentationImage> images,
                                  std::span<const VkSemaphore> waitSemaphores,
                                  std::span<const VkSemaphore> signalSemaphores)
        -> Result<GpuProgressValue>;
    void WaitIdle() noexcept;
    void MarkDeviceIdleAfterExternalWait() noexcept;
    [[nodiscard]] auto WaitForFrameCompletion(FrameResourceContext context) -> Result<void>;

    [[nodiscard]] auto GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue;
    [[nodiscard]] auto GetCompletedGpuProgress() const noexcept -> GpuProgressValue;
    [[nodiscard]] auto PollCompletedGpuProgress() -> Result<GpuProgressValue>;
    [[nodiscard]] auto IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool;
    [[nodiscard]] auto IssueCompletedRetirementToken(GpuQueueClass queue, const char* debugName)
        -> Result<GpuRetirementToken>;

    [[nodiscard]] auto GetFrameResourceContext() const -> Result<FrameResourceContext>;
    [[nodiscard]] auto BeginCommandList() -> Result<rhi::CommandList*>;
    void RetainFrameBatch(std::uint32_t slot, QueuePoint point) noexcept;
    [[nodiscard]] auto GetQueueTopology() const noexcept -> QueueTopology { return topology_; }
    [[nodiscard]] auto WorkQueueFamily(GpuQueueClass channel) const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetLastSubmittedFrontier() const noexcept -> GpuFrontier;
    [[nodiscard]] auto GetCompletedFrontier() const noexcept -> GpuFrontier;
    [[nodiscard]] auto PollCompletedFrontier() -> Result<GpuFrontier>;
    [[nodiscard]] auto AcquireQueueCommandList(GpuQueueClass channel) -> Result<rhi::CommandList*>;
    [[nodiscard]] auto DiscardQueueCommandList(rhi::CommandList& list) -> Result<void>;
    void ForgetPendingRelease(BufferHandle handle) noexcept;
    void ForgetPendingRelease(TextureHandle handle) noexcept;
    [[nodiscard]] auto SubmitQueueBatch(GpuQueueClass channel,
                                        std::span<rhi::CommandList* const> lists,
                                        std::span<const QueuePoint> waits)
        -> Result<SubmitQueueBatchOutcome>;
    [[nodiscard]] auto Submit(rhi::CommandList& cmdList,
                              std::span<const VkSemaphore> waitSemaphores,
                              std::span<const VkSemaphore> signalSemaphores,
                              std::span<const QueuePoint> waits) -> Result<GpuProgressValue>;

  private:
    struct PendingRelease {
        QueueHandoff handoff;
        QueuePoint point;
    };
    [[nodiscard]] auto ResolveWaits(GpuQueueClass channel, std::span<const QueuePoint> waits) const
        -> Result<GpuFrontier>;
    [[nodiscard]] static auto ApplyHandoffs(std::vector<PendingRelease>& releases,
                                            std::span<const QueueHandoff> handoffs,
                                            QueuePoint point, GpuFrontier dependencies)
        -> Result<void>;
    [[nodiscard]] auto ValidateCallbacks() const -> Result<void>;
    void ResetFrameTracking(std::uint32_t framesInFlight);
    [[nodiscard]] auto GetDeviceFrame(std::uint32_t frameSlot) noexcept -> DeviceFrameData*;
    [[nodiscard]] auto GetDeviceFrame(std::uint32_t frameSlot) const noexcept
        -> const DeviceFrameData*;
    [[nodiscard]] auto GetCurrentDeviceFrame() noexcept -> DeviceFrameData&;
    [[nodiscard]] auto GetCurrentDeviceFrame() const noexcept -> const DeviceFrameData&;
    [[nodiscard]] auto SubmitCommandBuffer(VkCommandBuffer commandBuffer,
                                           std::span<const VkSemaphore> waitSemaphores,
                                           std::span<const VkSemaphore> signalSemaphores,
                                           GpuFrontier dependencies = {})
        -> Result<GpuProgressValue>;
    [[nodiscard]] auto RecoverFrameAfterFailedSubmission(Error failure) -> Result<GpuProgressValue>;
    [[nodiscard]] auto WaitForGraphicsPoint(GpuProgressValue progress) -> Result<void>;
    void CollectCompletedFrameSlots() noexcept;
    void FinishSubmittedFrame() noexcept;
    void AdvanceFrameSlot() noexcept;
    void RecordVkFailure(const char* operation, VkResult result);
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;
    [[nodiscard]] auto IsDeviceLost() const noexcept -> bool;

    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    struct WorkQueue {
        VkQueue queue = VK_NULL_HANDLE;
        VkSemaphore timeline = VK_NULL_HANDLE;
        std::uint32_t family = 0;
        std::uint64_t submitted = 0;
        std::uint64_t completed = 0;
        struct Recording {
            DeviceFrameData commands;
            std::unique_ptr<CommandList> list;
            std::uint64_t submitted = 0;
        };
        std::vector<Recording> recordings;
    };
    std::array<WorkQueue, kGpuQueueCount> workQueues_{};
    std::vector<PendingRelease> pendingReleases_;
    QueueTopology topology_{};
    std::uint64_t generation_ = 0;
    std::uint32_t graphicsQueueFamily_ = 0;
    Device* ownerDevice_ = nullptr;
    FrameExecutorCallbacks callbacks_{};

    std::uint32_t maxFramesInFlight_ = 1;
    std::uint32_t currentFrameSlot_ = 0;
    std::uint32_t lastSubmittedFrameSlot_ = 0;
    bool frameInProgress_ = false;
    std::vector<DeviceFrameData> deviceFrames_;
    std::vector<GpuFrontier> frameBatchWork_;
    std::vector<std::uint64_t> submittedFrameSerials_;
    std::vector<GpuProgressValue> submittedFrameProgress_;
    GpuProgressValue lastSubmittedGpuProgress_{};
    GpuProgressValue completedGpuProgress_{};
    std::uint64_t frameSerial_ = 0;
    bool frameSlotPrepared_ = false;

    std::unique_ptr<CommandList> currentCommandList_;
};

} // namespace duct::rhi::vulkan
