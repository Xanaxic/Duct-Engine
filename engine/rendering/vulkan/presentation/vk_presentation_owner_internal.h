#pragma once

#include "engine/rendering/vulkan/execution/vk_frame_executor.h"
#include "engine/rendering/vulkan/vk_device.h"

#include "engine/rendering/rhi/presentation_target_registry_internal.h"
#include "engine/rendering/rhi/presentation_target_retirement_internal.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::platform {
class Window;
}

namespace duct::rhi::vulkan {

struct PresentationOwnerCallbacks {
    std::function<void(std::string)> recordTrackingFailure;
    std::function<void(const char*, VkResult)> recordVkFailure;
};

struct PresentationOwnerCreateInfo {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue presentQueue = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily = 0;
    std::uint32_t presentQueueFamily = 0;
    std::uint32_t maxFramesInFlight = 0;
    bool presentFenceEnabled = false;
    PresentationOwnerCallbacks callbacks;
};

struct AcquiredPresentationBatch {
    std::vector<AcquiredPresentationTarget> acquired;
    std::vector<UnavailablePresentationTarget> unavailable;
    std::vector<FailedPresentationTargetAcquire> failed;
    std::vector<PresentationTargetHandle> acquiredTargets;
    std::vector<std::pair<PresentationTargetHandle, std::uint32_t>> acquiredPresentFenceIndices;
};

struct PresentationSubmitSynchronization {
    std::vector<VkSemaphore> waitSemaphores;
    std::vector<VkSemaphore> signalSemaphores;
    std::vector<PresentationTargetHandle> acquiredTargets;
};

struct PresentationAbortSynchronization {
    std::vector<AbortPresentationImage> images;
    std::vector<VkSemaphore> waitSemaphores;
    std::vector<VkSemaphore> signalSemaphores;
};

class PresentationRetirementPoll final {
  public:
    PresentationRetirementPoll(PresentationRetirementPoll&&) noexcept = default;
    auto operator=(PresentationRetirementPoll&&) noexcept -> PresentationRetirementPoll& = default;

    PresentationRetirementPoll(const PresentationRetirementPoll&) = delete;
    auto operator=(const PresentationRetirementPoll&) -> PresentationRetirementPoll& = delete;

    [[nodiscard]] auto PresentQueueDrainRequired() const noexcept -> bool;

  private:
    friend class PresentationOwner;

    explicit PresentationRetirementPoll(::duct::rhi::detail::PresentationRetirementStatus result)
        : result_(std::move(result)) {}

    ::duct::rhi::detail::PresentationRetirementStatus result_;
};

// Backend-private owner for Vulkan surfaces, swapchain generations, acquire/present
// synchronization, active presentation-batch state, and GPU + WSI retirement. Device remains
// the Device facade and owns frame-slot preparation, queue submission, resource tracking, and
// public tokens.
class PresentationOwner final {
    struct Initialization;

  public:
    [[nodiscard]] static auto Create(PresentationOwnerCreateInfo info)
        -> Result<std::unique_ptr<PresentationOwner>>;

    ~PresentationOwner();

    PresentationOwner(const PresentationOwner&) = delete;
    auto operator=(const PresentationOwner&) -> PresentationOwner& = delete;
    PresentationOwner(PresentationOwner&&) = delete;
    auto operator=(PresentationOwner&&) -> PresentationOwner& = delete;

    [[nodiscard]] auto CreatePrimaryTarget(const platform::Window& window,
                                           const PresentationTargetDesc& desc,
                                           VkSurfaceKHR existingSurface)
        -> Result<PresentationTargetHandle>;
    [[nodiscard]] auto CreateFollowerTarget(const platform::Window& window,
                                            const PresentationTargetDesc& desc)
        -> Result<PresentationTargetHandle>;
    [[nodiscard]] auto GetTargetInfo(PresentationTargetHandle target) const
        -> Result<PresentationTargetInfo>;
    [[nodiscard]] auto NotifyTargetExtentChanged(PresentationTargetHandle target,
                                                 std::uint32_t width, std::uint32_t height)
        -> Result<void>;

    [[nodiscard]] auto PreflightBatch(std::span<const PresentationTargetRequest> requests)
        -> Result<void>;
    [[nodiscard]] auto AcquirePreparedBatch(std::span<const PresentationTargetRequest> requests,
                                            std::uint32_t frameSlot)
        -> Result<AcquiredPresentationBatch>;
    [[nodiscard]] auto ActivatePreparedBatch(
        std::vector<PresentationTargetHandle> acquiredTargets,
        std::vector<std::pair<PresentationTargetHandle, std::uint32_t>> acquiredPresentFenceIndices)
        -> Result<std::uint64_t>;
    [[nodiscard]] auto ActiveBatchSerial() const noexcept -> std::uint64_t;
    [[nodiscard]] auto HasActiveBatch() const noexcept -> bool;
    [[nodiscard]] auto ActiveTargets() const noexcept -> std::span<const PresentationTargetHandle>;
    void ClearActiveBatch() noexcept;

    [[nodiscard]] auto BuildAbortSynchronization(std::uint32_t frameSlot)
        -> Result<PresentationAbortSynchronization>;
    [[nodiscard]] auto ValidateActiveFinalLayouts(
        std::span<const std::pair<PresentationTargetHandle, VkImageLayout>> pendingLayouts) const
        -> Result<void>;
    [[nodiscard]] auto BuildSubmitSynchronization(std::uint32_t frameSlot) const
        -> Result<PresentationSubmitSynchronization>;
    [[nodiscard]] auto CommitActiveLayouts(
        std::span<const std::pair<PresentationTargetHandle, VkImageLayout>> pendingLayouts)
        -> Result<void>;
    [[nodiscard]] auto SetAllActiveLayouts(VkImageLayout layout) -> Result<void>;
    [[nodiscard]] auto PresentActiveTargets(GpuProgressValue submittedProgress)
        -> Result<std::vector<PresentationTargetSubmitOutcome>>;

    [[nodiscard]] auto ResolveActiveImage(PresentationTargetHandle target) const
        -> Result<PresentationImageBinding>;
    [[nodiscard]] auto CommitActiveImageLayout(PresentationTargetHandle target,
                                               VkImageLayout layout) -> Result<void>;

    [[nodiscard]] auto ReleaseTarget(PresentationTargetHandle target)
        -> Result<PresentationTargetRetirementTicket>;
    [[nodiscard]] auto PollRetirements(GpuProgressValue completedGpuProgress)
        -> Result<PresentationRetirementPoll>;
    [[nodiscard]] auto DrainPresentQueue() -> Result<void>;
    [[nodiscard]] auto CompleteSharedPresentQueueDrain(GpuProgressValue completedGpuProgress)
        -> Result<PresentationRetirementPoll>;
    [[nodiscard]] auto FinalizeRetirements(PresentationRetirementPoll&& poll)
        -> Result<PresentationRetirementServiceResult>;
    [[nodiscard]] auto IsTargetRetired(PresentationTargetRetirementTicket ticket) const
        -> Result<bool>;

  private:
    struct Generation;
    struct Record;
    struct RetirementRecord;
    struct RetiredGenerationRecord;

    explicit PresentationOwner(Initialization initialization);

    [[nodiscard]] auto CreateTargetRecord(const platform::Window& window,
                                          const PresentationTargetDesc& desc, bool allowPrimary,
                                          VkSurfaceKHR existingSurface)
        -> Result<PresentationTargetHandle>;
    [[nodiscard]] auto ResolveRecord(PresentationTargetHandle handle, const char* operation)
        -> Result<std::reference_wrapper<Record>>;
    [[nodiscard]] auto ResolveRecord(PresentationTargetHandle handle, const char* operation) const
        -> Result<std::reference_wrapper<const Record>>;
    [[nodiscard]] auto ResolveOwnerRecord(PresentationTargetHandle handle, const char* operation)
        -> Result<std::reference_wrapper<Record>>;
    [[nodiscard]] auto ResolveOwnerRecord(PresentationTargetHandle handle,
                                          const char* operation) const
        -> Result<std::reference_wrapper<const Record>>;
    [[nodiscard]] auto ResolveActiveRecord(PresentationTargetHandle handle, const char* operation)
        -> Result<std::reference_wrapper<Record>>;
    [[nodiscard]] auto ResolveActiveRecord(PresentationTargetHandle handle,
                                           const char* operation) const
        -> Result<std::reference_wrapper<const Record>>;
    [[nodiscard]] auto IsAcquiredInActiveBatch(PresentationTargetHandle handle) const noexcept
        -> bool;

    [[nodiscard]] auto RecreateTarget(PresentationTargetHandle owner, Record& record,
                                      const char* operation) -> Result<void>;
    [[nodiscard]] auto SelectPresentFence(Generation& generation)
        -> Result<std::optional<std::uint32_t>>;
    [[nodiscard]] auto CreatePresentFences(Generation& generation) -> Result<void>;
    void DestroyPresentFences(Generation& generation) noexcept;
    void DestroyNativeResources() noexcept;
    [[nodiscard]] auto FindActivePresentFenceIndex(PresentationTargetHandle target) const noexcept
        -> const std::uint32_t*;
    VkInstance instance_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily_ = 0;
    std::uint32_t presentQueueFamily_ = 0;
    std::uint32_t maxFramesInFlight_ = 0;
    bool presentFenceEnabled_ = false;
    PresentationOwnerCallbacks callbacks_;

    ::duct::rhi::detail::PresentationTargetRegistry targetRegistry_;
    ::duct::rhi::detail::PresentationRetirementTracker retirementTracker_;
    std::vector<Record> targets_;
    std::vector<RetirementRecord> retirementRecords_;
    std::vector<RetiredGenerationRecord> retiredGenerationRecords_;
    PresentationTargetHandle primaryTarget_{};
    std::vector<PresentationTargetHandle> activeTargets_;
    std::vector<std::pair<PresentationTargetHandle, std::uint32_t>> activePresentFenceIndices_;
    std::uint64_t activeBatchSerial_ = 0;
    std::uint64_t nextBatchSerial_ = 1;
    std::uint64_t nextPresentSerial_ = 1;
};

} // namespace duct::rhi::vulkan
