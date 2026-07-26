#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/vulkan/vk_frame.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace duct::rhi::vulkan {

class VulkanCommandList;
class VulkanDevice;

struct VulkanAbortPresentationImage {
    VkImage image = VK_NULL_HANDLE;
    VkImageLayout currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
};

struct VulkanFrameExecutorCallbacks {
    std::function<bool()> isDeviceLost;
    std::function<std::string(const char*)> deviceLostMessage;
    std::function<void(std::string)> recordDeviceLost;
    std::function<void(const char*, VkResult)> recordVkFailure;
    std::function<void(std::uint32_t)> flushRetirementBucket;
    std::function<void()> flushAllRetiredObjects;
    std::function<void(std::uint32_t)> resizeRetirementBuckets;
    std::function<void(TextureHandle, VkImageLayout)> commitTextureLayout;
};

struct VulkanFrameExecutorInitInfo {
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily = 0;
    std::uint32_t maxFramesInFlight = 1;
    VulkanDevice& ownerDevice;
    VulkanFrameExecutorCallbacks callbacks;
};

class VulkanFrameExecutor {
  public:
    VulkanFrameExecutor() noexcept = default;
    ~VulkanFrameExecutor();

    VulkanFrameExecutor(const VulkanFrameExecutor&) = delete;
    auto operator=(const VulkanFrameExecutor&) -> VulkanFrameExecutor& = delete;
    VulkanFrameExecutor(VulkanFrameExecutor&& other) = delete;
    auto operator=(VulkanFrameExecutor&& other) -> VulkanFrameExecutor& = delete;

    [[nodiscard]] auto Init(VulkanFrameExecutorInitInfo info) -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto IsInitialized() const noexcept -> bool;
    [[nodiscard]] auto IsFrameInProgress() const noexcept -> bool;
    [[nodiscard]] auto CanDestroyImmediately() const noexcept -> bool;
    [[nodiscard]] auto GetRetirementSlot(std::uint32_t retirementBucketCount) const noexcept
        -> std::uint32_t;
    [[nodiscard]] auto GetFramesInFlight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetLastSubmittedFrameSlot() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetCurrentFrameSlot() const noexcept -> std::uint32_t;
    [[nodiscard]] auto IsCurrentCommandList(const RHICommandList& commandList) const noexcept
        -> bool;

    // Waits for the next device-global frame slot without advancing or resetting its fence. Target
    // acquire semaphores are indexed with GetCurrentFrameSlot() only after this succeeds.
    [[nodiscard]] auto PrepareFrameSlot() -> Result<void>;
    void CancelFrameSlotPreparation() noexcept;
    [[nodiscard]] auto ActivatePreparedFrame() -> Result<FrameResourceContext>;
    [[nodiscard]] auto AbortFrame(std::span<const VulkanAbortPresentationImage> images,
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
    [[nodiscard]] auto IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        GpuQueueClass queue, const char* debugName) -> Result<GpuRetirementToken>;

    [[nodiscard]] auto GetFrameResourceContext() const -> Result<FrameResourceContext>;
    [[nodiscard]] auto BeginCommandList() -> Result<RHICommandList*>;
    [[nodiscard]] auto Submit(RHICommandList& cmdList, std::span<const VkSemaphore> waitSemaphores,
                              std::span<const VkSemaphore> signalSemaphores)
        -> Result<GpuProgressValue>;

  private:
    [[nodiscard]] auto ValidateCallbacks() const -> Result<void>;
    void ResetFrameTracking(std::uint32_t framesInFlight);
    [[nodiscard]] auto GetDeviceFrame(std::uint32_t frameSlot) noexcept -> VulkanDeviceFrameData*;
    [[nodiscard]] auto GetDeviceFrame(std::uint32_t frameSlot) const noexcept
        -> const VulkanDeviceFrameData*;
    [[nodiscard]] auto GetCurrentDeviceFrame() noexcept -> VulkanDeviceFrameData&;
    [[nodiscard]] auto GetCurrentDeviceFrame() const noexcept -> const VulkanDeviceFrameData&;
    [[nodiscard]] auto SubmitCommandBuffer(VkCommandBuffer commandBuffer,
                                           std::span<const VkSemaphore> waitSemaphores,
                                           std::span<const VkSemaphore> signalSemaphores)
        -> Result<GpuProgressValue>;
    [[nodiscard]] auto RecoverFrameAfterFailedSubmission(Error failure) -> Result<GpuProgressValue>;
    void FinishSubmittedFrame() noexcept;
    void UpdateGpuIdleFromSubmittedFrames() noexcept;
    void AdvanceFrameSlot() noexcept;
    void RecordVkFailure(const char* operation, VkResult result);
    void RecordDeviceLost(std::string message);
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;
    [[nodiscard]] auto IsDeviceLost() const noexcept -> bool;

    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily_ = 0;
    VulkanDevice* ownerDevice_ = nullptr;
    VulkanFrameExecutorCallbacks callbacks_{};

    std::uint32_t maxFramesInFlight_ = 1;
    std::uint32_t currentFrameSlot_ = 0;
    std::uint32_t lastSubmittedFrameSlot_ = 0;
    bool frameInProgress_ = false;
    std::vector<VulkanDeviceFrameData> deviceFrames_;
    std::vector<std::uint64_t> submittedFrameSerials_;
    std::vector<GpuProgressValue> submittedFrameProgress_;
    GpuProgressValue lastSubmittedGpuProgress_{};
    GpuProgressValue completedGpuProgress_{};
    std::uint64_t gpuProgressCounter_ = 0;
    std::uint64_t frameSerial_ = 0;
    bool gpuIdle_ = true;
    bool frameSlotPrepared_ = false;

    std::unique_ptr<VulkanCommandList> currentCommandList_;
};

} // namespace duct::rhi::vulkan
