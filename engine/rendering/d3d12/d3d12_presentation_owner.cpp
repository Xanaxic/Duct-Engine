#include "d3d12_presentation_owner.h"

#include "d3d12_presentation_target.h"
#include "d3d12_window.h"

#include "engine/core/error/assert.h"

#include <dwmapi.h>

#include <algorithm>
#include <new>
#include <string>
#include <unordered_set>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

inline constexpr std::uint32_t kMaxOutstandingPresentationRetirements = 64;

[[nodiscard]] constexpr auto ToBackendTarget(PresentationTargetHandle handle) noexcept
    -> ::duct::rhi::detail::BackendPresentationTargetHandle {
    return {.index = handle.index, .generation = handle.generation};
}

[[nodiscard]] auto
ToPublicTarget(::duct::rhi::detail::BackendPresentationTargetHandle handle) noexcept
    -> PresentationTargetHandle {
    return {handle.index, handle.generation};
}

[[nodiscard]] constexpr auto ToBackendPacingRole(PresentationPacingRole role) noexcept
    -> ::duct::rhi::detail::BackendPresentationTargetPacingRole {
    return role == PresentationPacingRole::PrimaryFramePacer
               ? ::duct::rhi::detail::BackendPresentationTargetPacingRole::PrimaryFramePacer
               : ::duct::rhi::detail::BackendPresentationTargetPacingRole::Follower;
}

[[nodiscard]] constexpr auto
ToPublicPacingRole(::duct::rhi::detail::BackendPresentationTargetPacingRole role) noexcept
    -> PresentationPacingRole {
    return role == ::duct::rhi::detail::BackendPresentationTargetPacingRole::PrimaryFramePacer
               ? PresentationPacingRole::PrimaryFramePacer
               : PresentationPacingRole::Follower;
}

struct PresentationTargetHandleHasher {
    [[nodiscard]] auto operator()(PresentationTargetHandle handle) const noexcept -> std::size_t {
        return Hash(handle);
    }
};

} // namespace

struct D3D12PresentationOwner::Record {
    std::unique_ptr<D3D12PresentationTarget> target;
    GpuProgressValue lastGpuProgress{};
    detail::D3D12PresentationRetirementState retirementState;
    bool transferSource = false;
};

struct D3D12PresentationOwner::RetirementRecord {
    ::duct::rhi::detail::BackendPresentationTargetRetirementKey key{};
    ::duct::rhi::detail::BackendPresentationRetirementId retirementId{};
    bool retired = false;
};

struct D3D12PresentationOwner::Initialization {
    IDXGIFactory6* factory = nullptr;
    ID3D12Device* device = nullptr;
    ID3D12CommandQueue* commandQueue = nullptr;
    D3D12DeviceLostTracker* deviceLostTracker = nullptr;
    ::duct::rhi::detail::BackendPresentationResourceRetirementTracker retirementTracker;
    std::uint32_t bufferCount = 0;
    bool enableDebugLabels = true;
};

D3D12PresentationOwner::D3D12PresentationOwner(Initialization initialization)
    : factory_(initialization.factory), device_(initialization.device),
      commandQueue_(initialization.commandQueue),
      deviceLostTracker_(initialization.deviceLostTracker),
      bufferCount_(initialization.bufferCount),
      enableDebugLabels_(initialization.enableDebugLabels),
      retirementTracker_(std::move(initialization.retirementTracker)) {}

D3D12PresentationOwner::~D3D12PresentationOwner() = default;

auto D3D12PresentationOwner::Create(D3D12PresentationOwnerCreateInfo info)
    -> Result<std::unique_ptr<D3D12PresentationOwner>> {
    if (info.bufferCount == 0) {
        return Result<std::unique_ptr<D3D12PresentationOwner>>::Err(
            ErrorCode::InvalidData, "D3D12 presentation owner requires a non-zero buffer count",
            ErrorSubsystem::Rendering);
    }
    auto retirementTracker =
        ::duct::rhi::detail::BackendPresentationResourceRetirementTracker::Create(
            kMaxOutstandingPresentationRetirements);
    if (retirementTracker.IsErr()) {
        return Result<std::unique_ptr<D3D12PresentationOwner>>::Err(
            std::move(retirementTracker).TakeError());
    }

    std::unique_ptr<D3D12PresentationOwner> owner;
    try {
        owner.reset(new D3D12PresentationOwner(Initialization{
            .factory = &info.factory,
            .device = &info.device,
            .commandQueue = &info.commandQueue,
            .deviceLostTracker = &info.deviceLostTracker,
            .retirementTracker = std::move(retirementTracker).Unwrap(),
            .bufferCount = info.bufferCount,
            .enableDebugLabels = info.enableDebugLabels,
        }));
        owner->retirementRecords_.reserve(kMaxOutstandingPresentationRetirements);
    } catch (const std::bad_alloc&) {
        return Result<std::unique_ptr<D3D12PresentationOwner>>::Err(
            ErrorCode::PoolExhausted, "D3D12 retirement payload storage allocation failed",
            ErrorSubsystem::Rendering);
    }
    return Result<std::unique_ptr<D3D12PresentationOwner>>::Ok(std::move(owner));
}

auto D3D12PresentationOwner::CreatePrimaryTarget(const platform::Window& window,
                                                 const PresentationTargetDesc& desc)
    -> Result<PresentationTargetHandle> {
    if (desc.pacingRole != PresentationPacingRole::PrimaryFramePacer) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::InvalidData, "D3D12 primary target requires PrimaryFramePacer",
            ErrorSubsystem::Rendering);
    }
    return CreateTargetRecord(window, desc, true);
}

auto D3D12PresentationOwner::CreateFollowerTarget(const platform::Window& window,
                                                  const PresentationTargetDesc& desc)
    -> Result<PresentationTargetHandle> {
    return CreateTargetRecord(window, desc, false);
}

auto D3D12PresentationOwner::CreateTargetRecord(const platform::Window& window,
                                                const PresentationTargetDesc& desc,
                                                bool allowPrimary)
    -> Result<PresentationTargetHandle> {
    if (desc.pacingRole == PresentationPacingRole::PrimaryFramePacer && !allowPrimary) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::InvalidData,
            "CreatePresentationTarget accepts only Follower; the primary is factory-owned",
            ErrorSubsystem::Rendering);
    }

    auto reserved = targetRegistry_.ReserveCreation(
        window.Id(), ToBackendPacingRole(desc.pacingRole), desc.debugName);
    if (reserved.IsErr()) {
        return Result<PresentationTargetHandle>::Err(std::move(reserved).TakeError());
    }
    const auto backendHandle = reserved.Unwrap();
    const auto publicHandle = ToPublicTarget(backendHandle);

    auto rollback = [&](Error root) -> Result<PresentationTargetHandle> {
        auto rolledBack = targetRegistry_.RollbackCreation(backendHandle);
        if (rolledBack.IsErr()) {
            root = std::move(root).WithRelated(
                std::move(rolledBack).TakeError().WithContext("rolling back target identity"));
        }
        return Result<PresentationTargetHandle>::Err(std::move(root));
    };

    auto hwnd = GetWin32Hwnd(window);
    if (hwnd.IsErr()) {
        return rollback(std::move(hwnd).TakeError());
    }
    auto framebufferSize = window.GetFramebufferSize();
    if (framebufferSize.IsErr()) {
        return rollback(std::move(framebufferSize).TakeError());
    }
    const auto [width, height] = framebufferSize.Unwrap();
    if (width == 0 || height == 0) {
        return rollback(Error(ErrorCode::SwapchainCreationFailed,
                              "Cannot create a D3D12 presentation target at zero extent",
                              ErrorSubsystem::Rendering));
    }

    auto transparent = window.HasTransparentFramebuffer();
    if (transparent.IsErr()) {
        return rollback(std::move(transparent).TakeError());
    }
    auto nativeTarget = D3D12PresentationTarget::Create({
        .factory = factory_,
        .device = device_,
        .commandQueue = commandQueue_,
        .deviceLostTracker = deviceLostTracker_,
        .hwnd = hwnd.Unwrap(),
        .width = width,
        .height = height,
        .bufferCount = bufferCount_,
        .preferredPresentMode = desc.preferredPresentMode,
        .enableDebugLabels = enableDebugLabels_,
        .transparentFramebuffer = transparent.Unwrap(),
    });
    if (nativeTarget.IsErr()) {
        return rollback(std::move(nativeTarget).TakeError());
    }

    if (targets_.size() <= publicHandle.index) {
        targets_.resize(static_cast<std::size_t>(publicHandle.index) + 1U);
    }
    targets_[publicHandle.index] = Record{
        .target = std::move(nativeTarget).Unwrap(),
        .transferSource = desc.transferSource,
    };

    auto committed = targetRegistry_.CommitCreation(backendHandle);
    if (committed.IsErr()) {
        targets_[publicHandle.index] = {};
        return rollback(std::move(committed).TakeError());
    }
    if (desc.pacingRole == PresentationPacingRole::PrimaryFramePacer) {
        primaryTarget_ = publicHandle;
    }
    return Result<PresentationTargetHandle>::Ok(publicHandle);
}

auto D3D12PresentationOwner::ResolveRecord(PresentationTargetHandle handle, const char* operation)
    -> Result<std::reference_wrapper<Record>> {
    auto identity = targetRegistry_.ResolveLive(ToBackendTarget(handle), operation);
    if (identity.IsErr()) {
        return Result<std::reference_wrapper<Record>>::Err(std::move(identity).TakeError());
    }
    if (handle.index >= targets_.size() || targets_[handle.index].target == nullptr) {
        return Result<std::reference_wrapper<Record>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation identity has no native D3D12 target",
            ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<Record>>::Ok(std::ref(targets_[handle.index]));
}

auto D3D12PresentationOwner::ResolveRecord(PresentationTargetHandle handle,
                                           const char* operation) const
    -> Result<std::reference_wrapper<const Record>> {
    auto identity = targetRegistry_.ResolveLive(ToBackendTarget(handle), operation);
    if (identity.IsErr()) {
        return Result<std::reference_wrapper<const Record>>::Err(std::move(identity).TakeError());
    }
    if (handle.index >= targets_.size() || targets_[handle.index].target == nullptr) {
        return Result<std::reference_wrapper<const Record>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation identity has no native D3D12 target",
            ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<const Record>>::Ok(std::cref(targets_[handle.index]));
}

auto D3D12PresentationOwner::GetTargetInfo(PresentationTargetHandle target) const
    -> Result<PresentationTargetInfo> {
    auto identity =
        targetRegistry_.ResolveLive(ToBackendTarget(target), "GetPresentationTargetInfo");
    if (identity.IsErr()) {
        return Result<PresentationTargetInfo>::Err(std::move(identity).TakeError());
    }
    auto record = ResolveRecord(target, "GetPresentationTargetInfo");
    if (record.IsErr()) {
        return Result<PresentationTargetInfo>::Err(std::move(record).TakeError());
    }
    const auto& native = *record.Unwrap().get().target;
    const auto& registry = identity.Unwrap().get();
    return Result<PresentationTargetInfo>::Ok(PresentationTargetInfo{
        .windowId = registry.windowId,
        .colorFormat = native.GetFormat(),
        .width = native.GetWidth(),
        .height = native.GetHeight(),
        .actualPresentMode = native.GetPresentMode(),
        .pacingRole = ToPublicPacingRole(registry.pacingRole),
    });
}

auto D3D12PresentationOwner::NotifyTargetExtentChanged(PresentationTargetHandle target,
                                                       std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    auto record = ResolveRecord(target, "NotifyPresentationTargetExtentChanged");
    if (record.IsErr()) {
        return Result<void>::Err(std::move(record).TakeError());
    }
    record.Unwrap().get().target->RequestResize(width, height);
    return Result<void>::Ok();
}

auto D3D12PresentationOwner::PrepareBatch(std::span<const PresentationTargetRequest> requests,
                                          GpuProgressValue completedGpuProgress)
    -> Result<D3D12PreparedPresentationBatch> {
    if (requests.empty()) {
        return Result<D3D12PreparedPresentationBatch>::Err(
            ErrorCode::InvalidData, "BeginPresentationBatch requires at least one target",
            ErrorSubsystem::Rendering);
    }
    if (HasActiveBatch()) {
        return Result<D3D12PreparedPresentationBatch>::Err(
            ErrorCode::InvalidState, "D3D12 presentation owner already owns an active batch",
            ErrorSubsystem::Rendering);
    }

    std::unordered_set<PresentationTargetHandle, PresentationTargetHandleHasher> uniqueTargets;
    uniqueTargets.reserve(requests.size());
    bool includesPrimary = false;
    for (const PresentationTargetRequest& request : requests) {
        if (!request.target.IsValid() || !uniqueTargets.insert(request.target).second) {
            return Result<D3D12PreparedPresentationBatch>::Err(
                ErrorCode::InvalidData,
                "BeginPresentationBatch target requests are invalid or duplicated",
                ErrorSubsystem::Rendering);
        }
        auto record = ResolveRecord(request.target, "BeginPresentationBatch prevalidation");
        if (record.IsErr()) {
            return Result<D3D12PreparedPresentationBatch>::Err(std::move(record).TakeError());
        }
        includesPrimary = includesPrimary || request.target == primaryTarget_;
    }
    if (!includesPrimary) {
        return Result<D3D12PreparedPresentationBatch>::Err(
            ErrorCode::InvalidData,
            "BeginPresentationBatch normal-running request set must include the primary target",
            ErrorSubsystem::Rendering);
    }

    D3D12PreparedPresentationBatch prepared;
    prepared.acquired.reserve(requests.size());
    prepared.unavailable.reserve(requests.size());
    prepared.failed.reserve(requests.size());
    prepared.acquiredTargets.reserve(requests.size());

    for (const PresentationTargetRequest& request : requests) {
        auto record = ResolveRecord(request.target, "BeginPresentationBatch acquire");
        DUCT_ASSERT(record.IsOk(), "Prevalidated D3D12 presentation target must remain live");
        auto& native = record.Unwrap().get();
        auto& target = *native.target;
        if (target.HasZeroPendingExtent()) {
            prepared.unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::ZeroExtent,
            });
            continue;
        }
        if (target.HasPendingResize()) {
            if (native.lastGpuProgress.IsValid() && native.lastGpuProgress > completedGpuProgress) {
                prepared.unavailable.push_back(UnavailablePresentationTarget{
                    .target = request.target,
                    .reason = PresentationUnavailableReason::NotReady,
                });
                continue;
            }
            auto resize = target.ApplyPendingResizeAfterGpuCompletion();
            if (resize.IsErr()) {
                if (resize.GetError().Code() == ErrorCode::DeviceLost) {
                    return Result<D3D12PreparedPresentationBatch>::Err(
                        std::move(resize).TakeError());
                }
                prepared.failed.push_back(FailedPresentationTargetAcquire{
                    .target = request.target,
                    .failure = std::move(resize).TakeError(),
                });
                continue;
            }
        }
        target.RefreshCurrentBackBufferIndex();
        auto info = GetTargetInfo(request.target);
        DUCT_ASSERT(info.IsOk(), "Acquired D3D12 target info must remain queryable");
        prepared.acquired.push_back(AcquiredPresentationTarget{
            .target = request.target,
            .info = info.Unwrap(),
        });
        prepared.acquiredTargets.push_back(request.target);
    }

    return Result<D3D12PreparedPresentationBatch>::Ok(std::move(prepared));
}

auto D3D12PresentationOwner::ActivatePreparedBatch(
    std::vector<PresentationTargetHandle> acquiredTargets) -> Result<std::uint64_t> {
    if (HasActiveBatch()) {
        return Result<std::uint64_t>::Err(ErrorCode::InvalidState,
                                          "D3D12 presentation owner already owns an active batch",
                                          ErrorSubsystem::Rendering);
    }
    if (acquiredTargets.empty()) {
        return Result<std::uint64_t>::Err(
            ErrorCode::InvalidData, "D3D12 active presentation batch requires acquired targets",
            ErrorSubsystem::Rendering);
    }
    if (nextBatchSerial_ == 0) {
        return Result<std::uint64_t>::Err(ErrorCode::PoolExhausted,
                                          "D3D12 presentation batch serial space exhausted",
                                          ErrorSubsystem::Rendering);
    }
    const std::uint64_t serial = nextBatchSerial_++;
    activeTargets_ = std::move(acquiredTargets);
    activeBatchSerial_ = serial;
    return Result<std::uint64_t>::Ok(serial);
}

auto D3D12PresentationOwner::ActiveBatchSerial() const noexcept -> std::uint64_t {
    return activeBatchSerial_;
}

bool D3D12PresentationOwner::HasActiveBatch() const noexcept {
    return activeBatchSerial_ != 0;
}

auto D3D12PresentationOwner::ActiveTargets() const noexcept
    -> std::span<const PresentationTargetHandle> {
    return activeTargets_;
}

void D3D12PresentationOwner::ClearActiveBatch() noexcept {
    activeTargets_.clear();
    activeBatchSerial_ = 0;
}

bool D3D12PresentationOwner::IsAcquiredInActiveBatch(
    PresentationTargetHandle handle) const noexcept {
    return HasActiveBatch() &&
           std::find(activeTargets_.begin(), activeTargets_.end(), handle) != activeTargets_.end();
}

auto D3D12PresentationOwner::ResolveActiveTarget(PresentationTargetHandle target,
                                                 const char* operation)
    -> Result<D3D12ActivePresentationTargetView> {
    if (!IsAcquiredInActiveBatch(target)) {
        return Result<D3D12ActivePresentationTargetView>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": target was not acquired by the active batch",
            ErrorSubsystem::Rendering);
    }
    auto record = ResolveRecord(target, operation);
    if (record.IsErr()) {
        return Result<D3D12ActivePresentationTargetView>::Err(std::move(record).TakeError());
    }
    auto& native = record.Unwrap().get();
    return Result<D3D12ActivePresentationTargetView>::Ok({
        .target = native.target.get(),
        .transferSource = native.transferSource,
    });
}

auto D3D12PresentationOwner::PresentActiveTargets()
    -> Result<std::vector<PresentationTargetSubmitOutcome>> {
    if (!HasActiveBatch()) {
        return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
            ErrorCode::InvalidState, "D3D12 present requires an active presentation batch",
            ErrorSubsystem::Rendering);
    }

    std::vector<PresentationTargetSubmitOutcome> outcomes;
    outcomes.reserve(activeTargets_.size());
    for (PresentationTargetHandle handle : activeTargets_) {
        auto recordResult = ResolveRecord(handle, "SubmitAndPresent");
        if (recordResult.IsErr()) {
            return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                std::move(recordResult).TakeError());
        }
        auto identity =
            targetRegistry_.ResolveLive(ToBackendTarget(handle), "SubmitAndPresent pacing role");
        if (identity.IsErr()) {
            return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                std::move(identity).TakeError());
        }

        auto& record = recordResult.Unwrap().get();
        const auto pacingRole = ToPublicPacingRole(identity.Unwrap().get().pacingRole);
        const HRESULT nativeResult = record.target->Present(pacingRole);
        const auto status = detail::ClassifyD3D12PresentResult(nativeResult);
        if (status.RequiresWsiRetirement()) {
            record.retirementState.RequireWsiRetirement();
        }
        switch (status.disposition) {
        case detail::D3D12PresentDisposition::Presented:
            record.target->RefreshCurrentBackBufferIndex();
            outcomes.emplace_back(PresentedTarget{
                .target = handle,
                .width = record.target->GetWidth(),
                .height = record.target->GetHeight(),
                .suboptimal = false,
            });
            break;
        case detail::D3D12PresentDisposition::Occluded:
            outcomes.emplace_back(NotPresentedTarget{
                .target = handle,
                .reason = NotPresentedReason::Occluded,
            });
            break;
        case detail::D3D12PresentDisposition::StillDrawing:
            outcomes.emplace_back(NotPresentedTarget{
                .target = handle,
                .reason = NotPresentedReason::StillDrawing,
            });
            break;
        case detail::D3D12PresentDisposition::UnknownSuccess:
            outcomes.emplace_back(FailedPresentationTarget{
                .target = handle,
                .failure = Error(ErrorCode::BackendFailure,
                                 "IDXGISwapChain::Present returned an unrecognized success status",
                                 ErrorSubsystem::Rendering,
                                 NativeErrorCode{NativeErrorDomain::HResult, nativeResult}),
            });
            break;
        case detail::D3D12PresentDisposition::Failed: {
            auto presentError = MakeD3D12Error(*deviceLostTracker_, "IDXGISwapChain::Present",
                                               nativeResult, device_);
            if (presentError.Code() == ErrorCode::DeviceLost) {
                return Result<std::vector<PresentationTargetSubmitOutcome>>::Err(
                    std::move(presentError));
            }
            outcomes.emplace_back(FailedPresentationTarget{
                .target = handle,
                .failure = std::move(presentError),
            });
            break;
        }
        }
    }
    return Result<std::vector<PresentationTargetSubmitOutcome>>::Ok(std::move(outcomes));
}

auto D3D12PresentationOwner::MarkActiveTargetsSubmitted(GpuProgressValue progress) -> Result<void> {
    if (!progress.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 presentation progress must be valid",
                                 ErrorSubsystem::Rendering);
    }
    for (PresentationTargetHandle handle : activeTargets_) {
        auto record = ResolveRecord(handle, "SubmitAndPresent completion tracking");
        if (record.IsErr()) {
            return Result<void>::Err(std::move(record).TakeError());
        }
        record.Unwrap().get().lastGpuProgress = progress;
    }
    return Result<void>::Ok();
}

auto D3D12PresentationOwner::ReleaseTarget(PresentationTargetHandle target)
    -> Result<PresentationTargetRetirementTicket> {
    if (retirementTracker_.OutstandingRetirementCount() >= kMaxOutstandingPresentationRetirements) {
        return Result<PresentationTargetRetirementTicket>::Err(
            ErrorCode::PoolExhausted, "D3D12 presentation retirement queue budget is exhausted",
            ErrorSubsystem::Rendering);
    }
    auto record = ResolveRecord(target, "ReleasePresentationTarget");
    if (record.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(std::move(record).TakeError());
    }
    const GpuProgressValue lastGpuProgress = record.Unwrap().get().lastGpuProgress;
    const bool requiresWsiRetirement =
        record.Unwrap().get().retirementState.RequiresSharedPresentQueueDrain();
    auto reservation = retirementTracker_.Reserve(
        ::duct::rhi::detail::BackendPresentationResourceRetirementRequest{
            .lastGpuProgress = lastGpuProgress,
            .wsiMode =
                requiresWsiRetirement
                    ? ::duct::rhi::detail::BackendPresentationWsiRetirementMode::
                          SharedPresentQueueDrain
                    : ::duct::rhi::detail::BackendPresentationWsiRetirementMode::AlreadyComplete,
        });
    if (reservation.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(std::move(reservation).TakeError());
    }
    const auto retirementId = reservation.Unwrap();
    auto retirement = targetRegistry_.BeginRetirement(ToBackendTarget(target));
    if (retirement.IsErr()) {
        Error error = std::move(retirement).TakeError();
        auto cancel = retirementTracker_.CancelReservation(retirementId);
        if (cancel.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(cancel).TakeError().WithContext("while cancelling D3D12 retirement"));
        }
        return Result<PresentationTargetRetirementTicket>::Err(std::move(error));
    }
    const auto key = retirement.Unwrap();
    auto commit = retirementTracker_.CommitReservation(retirementId);
    if (commit.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(
            std::move(commit).TakeError().WithContext(
                "after D3D12 presentation registry entered Retiring"));
    }
    retirementRecords_.push_back(RetirementRecord{.key = key, .retirementId = retirementId});
    return Result<PresentationTargetRetirementTicket>::Ok(
        PresentationTargetRetirementTicket{.serial = key.serial});
}

auto D3D12PresentationOwner::PollRetirements(GpuProgressValue completedGpuProgress)
    -> Result<PresentationRetirementServiceResult> {
    auto service = retirementTracker_.Service(
        ::duct::rhi::detail::BackendPresentationRetirementServiceMode::PollOnly,
        ::duct::rhi::detail::BackendPresentationRetirementServiceEvidence{
            .completedGpuProgress = completedGpuProgress,
        });
    if (service.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(std::move(service).TakeError());
    }
    return FinalizeRetirementService(std::move(service).Unwrap());
}

auto D3D12PresentationOwner::ObserveSharedPresentQueueDrainReadiness() -> Result<bool> {
    bool completionsObserved = true;
    for (auto& retirement : retirementRecords_) {
        if (retirement.retired) {
            continue;
        }
        if (retirement.key.index >= targets_.size()) {
            return Result<bool>::Err(
                ErrorCode::InvalidState,
                "D3D12 retirement readiness references a target slot outside native storage",
                ErrorSubsystem::Rendering);
        }
        auto& record = targets_[retirement.key.index];
        if (!record.retirementState.RequiresSharedPresentQueueDrain()) {
            continue;
        }
        if (record.target == nullptr) {
            return Result<bool>::Err(
                ErrorCode::InvalidState,
                "D3D12 retirement readiness requires a live native presentation target",
                ErrorSubsystem::Rendering);
        }
        record.retirementState.ObserveFrameLatencyCompletion(
            record.target->IsFrameLatencyCompletionReady());
        completionsObserved =
            completionsObserved && record.retirementState.CanDrainSharedPresentQueue();
    }
    return Result<bool>::Ok(completionsObserved);
}

auto D3D12PresentationOwner::CompleteSharedPresentQueueDrain(GpuProgressValue completedGpuProgress)
    -> Result<PresentationRetirementServiceResult> {
    const HRESULT flushResult = DwmFlush();
    if (FAILED(flushResult)) {
        return Result<PresentationRetirementServiceResult>::Err(Error(
            ErrorCode::BackendFailure, "DwmFlush presentation retirement drain failed",
            ErrorSubsystem::Rendering, NativeErrorCode{NativeErrorDomain::HResult, flushResult}));
    }
    auto drained = retirementTracker_.Service(
        ::duct::rhi::detail::BackendPresentationRetirementServiceMode::AllowPresentQueueDrain,
        ::duct::rhi::detail::BackendPresentationRetirementServiceEvidence{
            .completedGpuProgress = completedGpuProgress,
            .sharedPresentQueueDrainCompleted = true,
        });
    if (drained.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(std::move(drained).TakeError());
    }
    return FinalizeRetirementService(std::move(drained).Unwrap());
}

auto D3D12PresentationOwner::FinalizeRetirementService(
    ::duct::rhi::detail::BackendPresentationRetirementServiceResult backendResult)
    -> Result<PresentationRetirementServiceResult> {
    std::uint32_t retiredCount = 0;
    for (const auto retirementId : backendResult.readyForDestruction) {
        const auto ticket =
            std::find_if(retirementRecords_.begin(), retirementRecords_.end(),
                         [retirementId](const RetirementRecord& entry) {
                             return !entry.retired && entry.retirementId == retirementId;
                         });
        if (ticket == retirementRecords_.end()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "D3D12 retirement readiness has no matching native payload",
                ErrorSubsystem::Rendering);
        }
        const auto key = ticket->key;
        if (key.index >= targets_.size()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "D3D12 retirement references a target slot outside native storage",
                ErrorSubsystem::Rendering);
        }
        targets_[key.index] = {};
        auto registryCompletion = targetRegistry_.CompleteRetirement(key);
        if (registryCompletion.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(registryCompletion).TakeError());
        }
        auto acknowledged = retirementTracker_.AcknowledgeDestruction(retirementId);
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

auto D3D12PresentationOwner::IsTargetRetired(PresentationTargetRetirementTicket ticket) const
    -> Result<bool> {
    if (!ticket.IsValid()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired requires a valid ticket",
                                 ErrorSubsystem::Rendering);
    }
    const auto found = std::find_if(
        retirementRecords_.begin(), retirementRecords_.end(),
        [ticket](const RetirementRecord& entry) { return entry.key.serial == ticket.serial; });
    if (found == retirementRecords_.end()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired received a stale ticket",
                                 ErrorSubsystem::Rendering);
    }
    return Result<bool>::Ok(found->retired);
}

} // namespace duct::rhi::d3d12
