#pragma once

#include "engine/rendering/d3d12/d3d12_device_lost.h"
#include "engine/rendering/d3d12/d3d12_present_status.h"

#include "engine/rendering/rhi/presentation_target_registry_internal.h"
#include "engine/rendering/rhi/presentation_target_retirement_internal.h"
#include "engine/rendering/rhi/rhi_presentation.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <vector>

struct ID3D12CommandQueue;
struct ID3D12Device;
struct IDXGIFactory6;

namespace duct::platform {
class Window;
}

namespace duct::rhi::d3d12 {

class PresentationTarget;

struct PresentationOwnerCreateInfo {
    IDXGIFactory6& factory;
    ID3D12Device& device;
    ID3D12CommandQueue& commandQueue;
    DeviceLostTracker& deviceLostTracker;
    std::uint32_t bufferCount = 0;
    bool enableDebugLabels = true;
};

struct PreparedPresentationBatch {
    std::vector<AcquiredPresentationTarget> acquired;
    std::vector<UnavailablePresentationTarget> unavailable;
    std::vector<FailedPresentationTargetAcquire> failed;
    std::vector<PresentationTargetHandle> acquiredTargets;
};

struct ActivePresentationTargetView {
    PresentationTarget* target = nullptr;
    bool transferSource = false;
};

// Backend-private owner for all DXGI target identity, native payload, active-batch presentation
// state, and GPU + WSI retirement. Device remains the public RHI facade and owns frame
// execution, command submission, queue signaling, and submitted resource tracking.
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
                                           const PresentationTargetDesc& desc)
        -> Result<PresentationTargetHandle>;
    [[nodiscard]] auto CreateFollowerTarget(const platform::Window& window,
                                            const PresentationTargetDesc& desc)
        -> Result<PresentationTargetHandle>;
    [[nodiscard]] auto GetTargetInfo(PresentationTargetHandle target) const
        -> Result<PresentationTargetInfo>;
    [[nodiscard]] auto NotifyTargetExtentChanged(PresentationTargetHandle target,
                                                 std::uint32_t width, std::uint32_t height)
        -> Result<void>;

    [[nodiscard]] auto PrepareBatch(std::span<const PresentationTargetRequest> requests,
                                    GpuProgressValue completedGpuProgress)
        -> Result<PreparedPresentationBatch>;
    [[nodiscard]] auto ActivatePreparedBatch(std::vector<PresentationTargetHandle> acquiredTargets)
        -> Result<std::uint64_t>;
    [[nodiscard]] auto ActiveBatchSerial() const noexcept -> std::uint64_t;
    [[nodiscard]] auto HasActiveBatch() const noexcept -> bool;
    [[nodiscard]] auto ActiveTargets() const noexcept -> std::span<const PresentationTargetHandle>;
    void ClearActiveBatch() noexcept;

    [[nodiscard]] auto ResolveActiveTarget(PresentationTargetHandle target, const char* operation)
        -> Result<ActivePresentationTargetView>;
    [[nodiscard]] auto PresentActiveTargets()
        -> Result<std::vector<PresentationTargetSubmitOutcome>>;
    [[nodiscard]] auto MarkActiveTargetsSubmitted(GpuProgressValue progress) -> Result<void>;

    [[nodiscard]] auto ReleaseTarget(PresentationTargetHandle target)
        -> Result<PresentationTargetRetirementTicket>;
    [[nodiscard]] auto PollRetirements(GpuProgressValue completedGpuProgress)
        -> Result<PresentationRetirementServiceResult>;
    [[nodiscard]] auto ObserveSharedPresentQueueDrainReadiness() -> Result<bool>;
    [[nodiscard]] auto CompleteSharedPresentQueueDrain(GpuProgressValue completedGpuProgress)
        -> Result<PresentationRetirementServiceResult>;
    [[nodiscard]] auto IsTargetRetired(PresentationTargetRetirementTicket ticket) const
        -> Result<bool>;

  private:
    struct Record;
    struct RetirementRecord;

    explicit PresentationOwner(Initialization initialization);

    [[nodiscard]] auto CreateTargetRecord(const platform::Window& window,
                                          const PresentationTargetDesc& desc, bool allowPrimary)
        -> Result<PresentationTargetHandle>;
    [[nodiscard]] auto ResolveRecord(PresentationTargetHandle handle, const char* operation)
        -> Result<std::reference_wrapper<Record>>;
    [[nodiscard]] auto ResolveRecord(PresentationTargetHandle handle, const char* operation) const
        -> Result<std::reference_wrapper<const Record>>;
    [[nodiscard]] auto IsAcquiredInActiveBatch(PresentationTargetHandle handle) const noexcept
        -> bool;
    [[nodiscard]] auto
    FinalizeRetirementService(::duct::rhi::detail::PresentationRetirementStatus backendResult)
        -> Result<PresentationRetirementServiceResult>;

    IDXGIFactory6* factory_ = nullptr;
    ID3D12Device* device_ = nullptr;
    ID3D12CommandQueue* commandQueue_ = nullptr;
    DeviceLostTracker* deviceLostTracker_ = nullptr;
    std::uint32_t bufferCount_ = 0;
    bool enableDebugLabels_ = true;

    std::vector<Record> targets_;
    ::duct::rhi::detail::PresentationTargetRegistry targetRegistry_;
    ::duct::rhi::detail::PresentationRetirementTracker retirementTracker_;
    std::vector<RetirementRecord> retirementRecords_;
    PresentationTargetHandle primaryTarget_{};
    std::vector<PresentationTargetHandle> activeTargets_;
    std::uint64_t activeBatchSerial_ = 0;
    std::uint64_t nextBatchSerial_ = 1;
};

} // namespace duct::rhi::d3d12
