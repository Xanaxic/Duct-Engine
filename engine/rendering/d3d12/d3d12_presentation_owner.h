#pragma once

#include "d3d12_device_lost.h"
#include "d3d12_present_status.h"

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

class D3D12PresentationTarget;

struct D3D12PresentationOwnerCreateInfo {
    IDXGIFactory6& factory;
    ID3D12Device& device;
    ID3D12CommandQueue& commandQueue;
    D3D12DeviceLostTracker& deviceLostTracker;
    std::uint32_t bufferCount = 0;
    bool enableDebugLabels = true;
};

struct D3D12PreparedPresentationBatch {
    std::vector<AcquiredPresentationTarget> acquired;
    std::vector<UnavailablePresentationTarget> unavailable;
    std::vector<FailedPresentationTargetAcquire> failed;
    std::vector<PresentationTargetHandle> acquiredTargets;
};

struct D3D12ActivePresentationTargetView {
    D3D12PresentationTarget* target = nullptr;
    bool transferSource = false;
};

// Backend-private owner for all DXGI target identity, native payload, active-batch presentation
// state, and GPU + WSI retirement. D3D12Device remains the public RHIDevice facade and owns frame
// execution, command submission, queue signaling, and submitted resource tracking.
class D3D12PresentationOwner final {
    struct Initialization;

  public:
    [[nodiscard]] static auto Create(D3D12PresentationOwnerCreateInfo info)
        -> Result<std::unique_ptr<D3D12PresentationOwner>>;

    ~D3D12PresentationOwner();

    D3D12PresentationOwner(const D3D12PresentationOwner&) = delete;
    auto operator=(const D3D12PresentationOwner&) -> D3D12PresentationOwner& = delete;
    D3D12PresentationOwner(D3D12PresentationOwner&&) = delete;
    auto operator=(D3D12PresentationOwner&&) -> D3D12PresentationOwner& = delete;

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
        -> Result<D3D12PreparedPresentationBatch>;
    [[nodiscard]] auto ActivatePreparedBatch(std::vector<PresentationTargetHandle> acquiredTargets)
        -> Result<std::uint64_t>;
    [[nodiscard]] auto ActiveBatchSerial() const noexcept -> std::uint64_t;
    [[nodiscard]] auto HasActiveBatch() const noexcept -> bool;
    [[nodiscard]] auto ActiveTargets() const noexcept -> std::span<const PresentationTargetHandle>;
    void ClearActiveBatch() noexcept;

    [[nodiscard]] auto ResolveActiveTarget(PresentationTargetHandle target, const char* operation)
        -> Result<D3D12ActivePresentationTargetView>;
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

    explicit D3D12PresentationOwner(Initialization initialization);

    [[nodiscard]] auto CreateTargetRecord(const platform::Window& window,
                                          const PresentationTargetDesc& desc, bool allowPrimary)
        -> Result<PresentationTargetHandle>;
    [[nodiscard]] auto ResolveRecord(PresentationTargetHandle handle, const char* operation)
        -> Result<std::reference_wrapper<Record>>;
    [[nodiscard]] auto ResolveRecord(PresentationTargetHandle handle, const char* operation) const
        -> Result<std::reference_wrapper<const Record>>;
    [[nodiscard]] auto IsAcquiredInActiveBatch(PresentationTargetHandle handle) const noexcept
        -> bool;
    [[nodiscard]] auto FinalizeRetirementService(
        ::duct::rhi::detail::BackendPresentationRetirementServiceResult backendResult)
        -> Result<PresentationRetirementServiceResult>;

    IDXGIFactory6* factory_ = nullptr;
    ID3D12Device* device_ = nullptr;
    ID3D12CommandQueue* commandQueue_ = nullptr;
    D3D12DeviceLostTracker* deviceLostTracker_ = nullptr;
    std::uint32_t bufferCount_ = 0;
    bool enableDebugLabels_ = true;

    std::vector<Record> targets_;
    ::duct::rhi::detail::BackendPresentationTargetRegistry targetRegistry_;
    ::duct::rhi::detail::BackendPresentationResourceRetirementTracker retirementTracker_;
    std::vector<RetirementRecord> retirementRecords_;
    PresentationTargetHandle primaryTarget_{};
    std::vector<PresentationTargetHandle> activeTargets_;
    std::uint64_t activeBatchSerial_ = 0;
    std::uint64_t nextBatchSerial_ = 1;
};

} // namespace duct::rhi::d3d12
