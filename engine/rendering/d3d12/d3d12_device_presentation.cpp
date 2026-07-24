#include "d3d12_device_internal.h"
#include "d3d12_present_status.h"
#include "d3d12_window.h"

#include <dwmapi.h>

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12 {

namespace {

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

using namespace device_detail;

auto D3D12Device::Impl::CreatePresentationTargetRecord(const platform::Window& window,
                                                       const PresentationTargetDesc& desc,
                                                       bool allowPrimary)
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
    const auto publicHandle = ToPublicTarget(backendHandle);

    auto rollback = [&](Error root) -> Result<PresentationTargetHandle> {
        auto rolledBack = presentationTargetRegistry_.RollbackCreation(backendHandle);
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

    auto nativeTarget = D3D12PresentationTarget::Create({
        .factory = factory_.Get(),
        .device = device_.Get(),
        .commandQueue = commandQueue_.Get(),
        .deviceLostTracker = &deviceLostTracker_,
        .hwnd = hwnd.Unwrap(),
        .width = width,
        .height = height,
        .bufferCount = presentationBufferCount_,
        .preferredPresentMode = desc.preferredPresentMode,
        .enableDebugLabels = enableDebugLabels_,
    });
    if (nativeTarget.IsErr()) {
        return rollback(std::move(nativeTarget).TakeError());
    }

    if (presentationTargets_.size() <= publicHandle.index) {
        presentationTargets_.resize(static_cast<std::size_t>(publicHandle.index) + 1U);
    }
    presentationTargets_[publicHandle.index] = D3D12PresentationRecord{
        .target = std::move(nativeTarget).Unwrap(),
        .transferSource = desc.transferSource,
    };

    auto committed = presentationTargetRegistry_.CommitCreation(backendHandle);
    if (committed.IsErr()) {
        presentationTargets_[publicHandle.index] = {};
        return rollback(std::move(committed).TakeError());
    }
    if (desc.pacingRole == PresentationPacingRole::PrimaryFramePacer) {
        primaryPresentationTarget_ = publicHandle;
    }
    return Result<PresentationTargetHandle>::Ok(publicHandle);
}

auto D3D12Device::Impl::ResolvePresentationRecord(PresentationTargetHandle handle,
                                                  const char* operation)
    -> Result<std::reference_wrapper<D3D12PresentationRecord>> {
    auto identity = presentationTargetRegistry_.ResolveLive(ToBackendTarget(handle), operation);
    if (identity.IsErr()) {
        return Result<std::reference_wrapper<D3D12PresentationRecord>>::Err(
            std::move(identity).TakeError());
    }
    if (handle.index >= presentationTargets_.size() ||
        presentationTargets_[handle.index].target == nullptr) {
        return Result<std::reference_wrapper<D3D12PresentationRecord>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation identity has no native D3D12 target",
            ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<D3D12PresentationRecord>>::Ok(
        std::ref(presentationTargets_[handle.index]));
}

auto D3D12Device::Impl::ResolvePresentationRecord(PresentationTargetHandle handle,
                                                  const char* operation) const
    -> Result<std::reference_wrapper<const D3D12PresentationRecord>> {
    auto identity = presentationTargetRegistry_.ResolveLive(ToBackendTarget(handle), operation);
    if (identity.IsErr()) {
        return Result<std::reference_wrapper<const D3D12PresentationRecord>>::Err(
            std::move(identity).TakeError());
    }
    if (handle.index >= presentationTargets_.size() ||
        presentationTargets_[handle.index].target == nullptr) {
        return Result<std::reference_wrapper<const D3D12PresentationRecord>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation identity has no native D3D12 target",
            ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<const D3D12PresentationRecord>>::Ok(
        std::cref(presentationTargets_[handle.index]));
}

auto D3D12Device::Impl::ResolveActivePresentationRecord(PresentationTargetHandle handle,
                                                        const char* operation)
    -> Result<std::reference_wrapper<D3D12PresentationRecord>> {
    if (!IsAcquiredInActiveBatch(handle)) {
        return Result<std::reference_wrapper<D3D12PresentationRecord>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": target was not acquired by the active batch",
            ErrorSubsystem::Rendering);
    }
    return ResolvePresentationRecord(handle, operation);
}

auto D3D12Device::Impl::IsAcquiredInActiveBatch(PresentationTargetHandle handle) const noexcept
    -> bool {
    return activePresentationBatchSerial_ != 0 &&
           std::find(activePresentationTargets_.begin(), activePresentationTargets_.end(),
                     handle) != activePresentationTargets_.end();
}

void D3D12Device::Impl::ClearActivePresentationBatch() noexcept {
    activePresentationTargets_.clear();
    activePresentationBatchSerial_ = 0;
}

auto D3D12Device::CreatePresentationTarget(const platform::Window& window,
                                           const PresentationTargetDesc& desc)
    -> Result<PresentationTargetHandle> {
    if (!impl_) {
        return Result<PresentationTargetHandle>::Err(ErrorCode::NotInitialized,
                                                     "D3D12 device is not initialized",
                                                     ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("CreatePresentationTarget"),
            ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::InvalidState,
            "CreatePresentationTarget requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    return impl_->CreatePresentationTargetRecord(window, desc, false);
}

auto D3D12Device::GetPresentationTargetInfo(PresentationTargetHandle target) const
    -> Result<PresentationTargetInfo> {
    if (!impl_) {
        return Result<PresentationTargetInfo>::Err(ErrorCode::NotInitialized,
                                                   "D3D12 device is not initialized",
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

auto D3D12Device::NotifyPresentationTargetExtentChanged(PresentationTargetHandle target,
                                                        std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "D3D12 device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "NotifyPresentationTargetExtentChanged requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    auto record = impl_->ResolvePresentationRecord(target, "NotifyPresentationTargetExtentChanged");
    if (record.IsErr()) {
        return Result<void>::Err(std::move(record).TakeError());
    }
    record.Unwrap().get().target->RequestResize(width, height);
    return Result<void>::Ok();
}

auto D3D12Device::BeginPresentationBatch(std::span<const PresentationTargetRequest> requests)
    -> Result<BeginPresentationBatchOutcome> {
    if (!impl_ || !impl_->presentationRetirementTracker_.has_value()) {
        return Result<BeginPresentationBatchOutcome>::Err(ErrorCode::NotInitialized,
                                                          "D3D12 device is not initialized",
                                                          ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("BeginPresentationBatch"),
            ErrorSubsystem::Rendering);
    }
    if (requests.empty()) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidData, "BeginPresentationBatch requires at least one target",
            ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "D3D12 device already owns an active presentation batch",
            ErrorSubsystem::Rendering);
    }

    std::unordered_set<PresentationTargetHandle, PresentationTargetHandleHasher> uniqueTargets;
    uniqueTargets.reserve(requests.size());
    bool includesPrimary = false;
    for (const PresentationTargetRequest& request : requests) {
        if (!request.target.IsValid() || !uniqueTargets.insert(request.target).second) {
            return Result<BeginPresentationBatchOutcome>::Err(
                ErrorCode::InvalidData,
                "BeginPresentationBatch target requests are invalid or duplicated",
                ErrorSubsystem::Rendering);
        }
        auto record = impl_->ResolvePresentationRecord(request.target,
                                                       "BeginPresentationBatch prevalidation");
        if (record.IsErr()) {
            return Result<BeginPresentationBatchOutcome>::Err(std::move(record).TakeError());
        }
        includesPrimary = includesPrimary || request.target == impl_->primaryPresentationTarget_;
    }
    if (!includesPrimary) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidData,
            "BeginPresentationBatch normal-running request set must include the primary target",
            ErrorSubsystem::Rendering);
    }

    const GpuProgressValue completedGpuProgress = impl_->RefreshCompletedGpuProgress();

    std::vector<AcquiredPresentationTarget> acquired;
    std::vector<UnavailablePresentationTarget> unavailable;
    std::vector<FailedPresentationTargetAcquire> failed;
    std::vector<PresentationTargetHandle> acquiredHandles;
    acquired.reserve(requests.size());
    unavailable.reserve(requests.size());
    failed.reserve(requests.size());
    acquiredHandles.reserve(requests.size());

    for (const PresentationTargetRequest& request : requests) {
        auto record =
            impl_->ResolvePresentationRecord(request.target, "BeginPresentationBatch acquire");
        DUCT_ASSERT(record.IsOk(), "Prevalidated D3D12 presentation target must remain live");
        auto& native = record.Unwrap().get();
        auto& target = *native.target;
        if (target.HasZeroPendingExtent()) {
            unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::ZeroExtent,
            });
            continue;
        }
        if (target.HasPendingResize()) {
            if (native.lastGpuProgress.IsValid() && native.lastGpuProgress > completedGpuProgress) {
                unavailable.push_back(UnavailablePresentationTarget{
                    .target = request.target,
                    .reason = PresentationUnavailableReason::NotReady,
                });
                continue;
            }
            auto resize = target.ApplyPendingResizeAfterGpuCompletion();
            if (resize.IsErr()) {
                if (resize.GetError().Code() == ErrorCode::DeviceLost) {
                    return Result<BeginPresentationBatchOutcome>::Err(
                        std::move(resize).TakeError());
                }
                failed.push_back(FailedPresentationTargetAcquire{
                    .target = request.target,
                    .failure = std::move(resize).TakeError(),
                });
                continue;
            }
        }
        target.RefreshCurrentBackBufferIndex();
        auto info = GetPresentationTargetInfo(request.target);
        DUCT_ASSERT(info.IsOk(), "Acquired D3D12 target info must remain queryable");
        acquired.push_back(AcquiredPresentationTarget{
            .target = request.target,
            .info = info.Unwrap(),
        });
        acquiredHandles.push_back(request.target);
    }

    if (acquired.empty()) {
        return Result<BeginPresentationBatchOutcome>::Ok(PresentationBatchInactive{
            .unavailable = std::move(unavailable),
            .failed = std::move(failed),
        });
    }

    auto beginFrame = impl_->BeginFrameExecution();
    if (beginFrame.IsErr()) {
        return Result<BeginPresentationBatchOutcome>::Err(std::move(beginFrame).TakeError());
    }
    auto frame = impl_->frameExecutor_.GetFrameResourceContext();
    if (frame.IsErr()) {
        impl_->AbortCurrentFrame();
        return Result<BeginPresentationBatchOutcome>::Err(std::move(frame).TakeError());
    }
    if (impl_->nextPresentationBatchSerial_ == 0) {
        impl_->AbortCurrentFrame();
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::PoolExhausted, "D3D12 presentation batch serial space exhausted",
            ErrorSubsystem::Rendering);
    }
    const std::uint64_t batchSerial = impl_->nextPresentationBatchSerial_++;
    impl_->activePresentationBatchSerial_ = batchSerial;
    impl_->activePresentationTargets_ = std::move(acquiredHandles);
    return Result<BeginPresentationBatchOutcome>::Ok(PresentationBatchActive{
        .batch = CreatePresentationBatchToken(batchSerial),
        .frame = frame.Unwrap(),
        .acquired = std::move(acquired),
        .unavailable = std::move(unavailable),
        .failed = std::move(failed),
    });
}

auto D3D12Device::AbortPresentationBatch(PresentationBatch&& batch) -> Result<void> {
    if (!impl_ || impl_->activePresentationBatchSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "D3D12 device has no active presentation batch",
                                 ErrorSubsystem::Rendering);
    }
    auto consumed =
        ConsumePresentationBatchToken(std::move(batch), impl_->activePresentationBatchSerial_);
    if (consumed.IsErr()) {
        return consumed;
    }
    impl_->AbortCurrentFrame();
    impl_->ClearActivePresentationBatch();
    return Result<void>::Ok();
}

auto D3D12Device::SubmitAndPresent(PresentationBatch&& batch, RHICommandList& cmdList)
    -> Result<SubmitPresentationBatchOutcome> {
    if (!impl_ || !impl_->device_) {
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::NotInitialized, "D3D12 SubmitAndPresent requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (!impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ == 0) {
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "D3D12 SubmitAndPresent requires an active batch",
            duct::ErrorSubsystem::Rendering);
    }

    auto consumed =
        ConsumePresentationBatchToken(std::move(batch), impl_->activePresentationBatchSerial_);
    if (consumed.IsErr()) {
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(consumed).TakeError());
    }
    auto failBeforeSubmission = [this](Error error) -> Result<SubmitPresentationBatchOutcome> {
        impl_->AbortCurrentFrame();
        impl_->ClearActivePresentationBatch();
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(error));
    };

    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return failBeforeSubmission(Error(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("SubmitAndPresent"),
                                          ErrorSubsystem::Rendering));
    }
    if (impl_->currentCommandList_ == nullptr) {
        return failBeforeSubmission(Error(ErrorCode::InvalidState,
                                          "SubmitAndPresent requires the current command list",
                                          ErrorSubsystem::Rendering));
    }
    if (&cmdList != impl_->currentCommandList_.get()) {
        return failBeforeSubmission(Error(
            ErrorCode::InvalidState, "SubmitAndPresent: command list not from the active frame",
            ErrorSubsystem::Rendering));
    }

    auto* d3d12CommandList = impl_->currentCommandList_.get();
    if (!d3d12CommandList->IsExecutable()) {
        return failBeforeSubmission(Error(ErrorCode::InvalidState,
                                          "SubmitAndPresent: command list is not executable",
                                          ErrorSubsystem::Rendering));
    }
    if (d3d12CommandList->FrameSerial() != impl_->FrameSerial()) {
        return failBeforeSubmission(Error(ErrorCode::InvalidState,
                                          "SubmitAndPresent: command list frame serial is stale",
                                          ErrorSubsystem::Rendering));
    }

    auto finishUntrackable = [this](std::string message,
                                    Error&& cause) -> Result<SubmitPresentationBatchOutcome> {
        impl_->EndFrameAfterFailure();
        impl_->ClearActivePresentationBatch();
        return Result<SubmitPresentationBatchOutcome>::Ok(
            RhiUntrackableSubmission(MakeSubmittedFrameUntrackableError(
                impl_->deviceLostTracker_, std::move(message), std::move(cause))));
    };

    auto closeResult = impl_->frameExecutor_.CloseCurrentCommandList();
    if (closeResult.IsErr()) {
        return failBeforeSubmission(std::move(closeResult).TakeError());
    }

    auto executeResult = impl_->frameExecutor_.ExecuteCurrentCommandList();
    if (executeResult.IsErr()) {
        return failBeforeSubmission(std::move(executeResult).TakeError());
    }

    const std::vector<PresentationTargetHandle> acquiredTargets = impl_->activePresentationTargets_;
    std::vector<PresentationTargetSubmitOutcome> targetOutcomes;
    targetOutcomes.reserve(acquiredTargets.size());
    for (PresentationTargetHandle handle : acquiredTargets) {
        auto recordResult = impl_->ResolveActivePresentationRecord(handle, "SubmitAndPresent");
        if (recordResult.IsErr()) {
            return finishUntrackable("D3D12 submitted batch lost an acquired presentation target",
                                     std::move(recordResult).TakeError());
        }
        auto& record = recordResult.Unwrap().get();
        auto identity = impl_->presentationTargetRegistry_.ResolveLive(
            ToBackendTarget(handle), "SubmitAndPresent pacing role");
        if (identity.IsErr()) {
            return finishUntrackable("D3D12 submitted batch lost target identity",
                                     std::move(identity).TakeError());
        }
        const auto pacingRole = ToPublicPacingRole(identity.Unwrap().get().pacingRole);
        const HRESULT nativeResult = record.target->Present(pacingRole);
        const auto status = detail::ClassifyD3D12PresentResult(nativeResult);
        if (status.RequiresWsiRetirement()) {
            record.retirementState.RequireWsiRetirement();
        }
        switch (status.disposition) {
        case detail::D3D12PresentDisposition::Presented:
            record.target->RefreshCurrentBackBufferIndex();
            targetOutcomes.emplace_back(PresentedTarget{
                .target = handle,
                .width = record.target->GetWidth(),
                .height = record.target->GetHeight(),
                .suboptimal = false,
            });
            break;
        case detail::D3D12PresentDisposition::Occluded:
            targetOutcomes.emplace_back(NotPresentedTarget{
                .target = handle,
                .reason = NotPresentedReason::Occluded,
            });
            break;
        case detail::D3D12PresentDisposition::StillDrawing:
            targetOutcomes.emplace_back(NotPresentedTarget{
                .target = handle,
                .reason = NotPresentedReason::StillDrawing,
            });
            break;
        case detail::D3D12PresentDisposition::UnknownSuccess:
            targetOutcomes.emplace_back(FailedPresentationTarget{
                .target = handle,
                .failure = Error(ErrorCode::BackendFailure,
                                 "IDXGISwapChain::Present returned an unrecognized success status",
                                 ErrorSubsystem::Rendering,
                                 NativeErrorCode{NativeErrorDomain::HResult, nativeResult}),
            });
            break;
        case detail::D3D12PresentDisposition::Failed: {
            auto presentError = MakeD3D12Error(impl_->deviceLostTracker_, "IDXGISwapChain::Present",
                                               nativeResult, impl_->device_.Get());
            if (presentError.Code() == ErrorCode::DeviceLost) {
                return finishUntrackable("D3D12 present failed after command submission",
                                         std::move(presentError));
            }
            targetOutcomes.emplace_back(FailedPresentationTarget{
                .target = handle,
                .failure = std::move(presentError),
            });
            break;
        }
        }
    }

    auto signalResult =
        impl_->SignalFence("ID3D12CommandQueue::Signal(frame and presentation completion)");
    if (signalResult.IsErr()) {
        impl_->EndFrameAfterFailure();
        impl_->ClearActivePresentationBatch();
        return Result<SubmitPresentationBatchOutcome>::Ok(
            RhiUntrackableSubmission(RecordSubmittedFrameFenceSignalFailure(
                impl_->deviceLostTracker_, std::move(signalResult).TakeError())));
    }
    const std::uint64_t submittedFence = signalResult.Unwrap();
    const GpuProgressValue submittedProgress{submittedFence};
    impl_->frameExecutor_.MarkSubmittedProgress(submittedProgress);

    for (BufferHandle buffer : d3d12CommandList->UsedBuffers()) {
        auto recordResult = impl_->registries_.buffers.Lookup(buffer, "SubmitAndPresent buffer");
        if (recordResult.IsErr()) {
            return finishUntrackable("D3D12 submitted command list buffer lifetime tracking failed",
                                     std::move(recordResult)
                                         .TakeError()
                                         .WithContext("tracking submitted D3D12 buffer lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (TextureHandle texture : d3d12CommandList->UsedTextures()) {
        auto recordResult = impl_->registries_.textures.Lookup(texture, "SubmitAndPresent texture");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list texture lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 texture lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (PipelineHandle pipelineLayout : d3d12CommandList->UsedPipelineLayouts()) {
        auto recordResult = impl_->registries_.pipelineLayouts.Lookup(
            pipelineLayout, "SubmitAndPresent pipeline layout");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list pipeline layout lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 pipeline layout lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (PipelineHandle pipeline : d3d12CommandList->UsedGraphicsPipelines()) {
        auto recordResult =
            impl_->registries_.graphicsPipelines.Lookup(pipeline, "SubmitAndPresent pipeline");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list graphics pipeline lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 graphics pipeline lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (BindGroupHandle bindGroup : d3d12CommandList->UsedBindGroups()) {
        auto recordResult = impl_->registries_.bindGroups.Lookup(bindGroup, "SubmitAndPresent");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list bind group lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 bind group lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (PresentationTargetHandle handle : acquiredTargets) {
        auto recordResult =
            impl_->ResolveActivePresentationRecord(handle, "SubmitAndPresent completion tracking");
        if (recordResult.IsErr()) {
            return finishUntrackable("D3D12 submitted batch lost a presentation completion owner",
                                     std::move(recordResult).TakeError());
        }
        recordResult.Unwrap().get().lastGpuProgress = submittedProgress;
    }

    auto markResult = impl_->frameExecutor_.MarkCurrentFrameSubmitted(submittedFence);
    if (markResult.IsErr()) {
        auto error = std::move(markResult)
                         .TakeError()
                         .WithContext("tracking the submitted D3D12 frame slot");
        auto waitResult = impl_->WaitForFenceValue(
            submittedFence, "ID3D12Fence::SetEventOnCompletion(untracked submitted frame)");
        if (waitResult.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(waitResult)
                    .TakeError()
                    .WithContext("waiting for the untracked submitted D3D12 frame"));
        } else {
            impl_->frameExecutor_.MarkCompletedProgress(submittedProgress);
            impl_->ReleaseCompletedRetirements();
        }
        return finishUntrackable("D3D12 submitted frame slot tracking failed", std::move(error));
    }
    d3d12CommandList->MarkSubmitted();

    impl_->CompleteSubmittedFrame();
    auto submitted = SubmittedPresentationBatch::Create(submittedProgress, acquiredTargets,
                                                        std::move(targetOutcomes));
    if (submitted.IsErr()) {
        return Result<SubmitPresentationBatchOutcome>::Ok(
            RhiUntrackableSubmission(MakeSubmittedFrameUntrackableError(
                impl_->deviceLostTracker_,
                "D3D12 submitted batch produced an invalid target outcome set",
                std::move(submitted).TakeError())));
    }
    return Result<SubmitPresentationBatchOutcome>::Ok(std::move(submitted).Unwrap());
}

auto D3D12Device::ReleasePresentationTarget(PresentationTargetHandle target)
    -> Result<PresentationTargetRetirementTicket> {
    if (!impl_ || !impl_->presentationRetirementTracker_.has_value()) {
        return Result<PresentationTargetRetirementTicket>::Err(ErrorCode::NotInitialized,
                                                               "D3D12 device is not initialized",
                                                               ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<PresentationTargetRetirementTicket>::Err(
            ErrorCode::InvalidState,
            "ReleasePresentationTarget requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    if (impl_->presentationRetirementTracker_->OutstandingRetirementCount() >=
        kMaxOutstandingPresentationRetirements) {
        return Result<PresentationTargetRetirementTicket>::Err(
            ErrorCode::PoolExhausted, "D3D12 presentation retirement queue budget is exhausted",
            ErrorSubsystem::Rendering);
    }
    auto record = impl_->ResolvePresentationRecord(target, "ReleasePresentationTarget");
    if (record.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(std::move(record).TakeError());
    }
    const auto lastGpuProgress = record.Unwrap().get().lastGpuProgress;
    const bool requiresWsiRetirement =
        record.Unwrap().get().retirementState.RequiresSharedPresentQueueDrain();
    auto reservation = impl_->presentationRetirementTracker_->Reserve(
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
    auto retirement = impl_->presentationTargetRegistry_.BeginRetirement(ToBackendTarget(target));
    if (retirement.IsErr()) {
        Error error = std::move(retirement).TakeError();
        auto cancel = impl_->presentationRetirementTracker_->CancelReservation(retirementId);
        if (cancel.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(cancel).TakeError().WithContext("while cancelling D3D12 retirement"));
        }
        return Result<PresentationTargetRetirementTicket>::Err(std::move(error));
    }
    const auto key = retirement.Unwrap();
    auto commit = impl_->presentationRetirementTracker_->CommitReservation(retirementId);
    if (commit.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(
            std::move(commit).TakeError().WithContext(
                "after D3D12 presentation registry entered Retiring"));
    }
    impl_->presentationRetirementRecords_.push_back(
        D3D12PresentationRetirementRecord{.key = key, .retirementId = retirementId});
    return Result<PresentationTargetRetirementTicket>::Ok(
        PresentationTargetRetirementTicket{.serial = key.serial});
}

auto D3D12Device::ServicePresentationTargetRetirements(PresentationRetirementServiceMode mode)
    -> Result<PresentationRetirementServiceResult> {
    if (!impl_ || !impl_->presentationRetirementTracker_.has_value()) {
        return Result<PresentationRetirementServiceResult>::Err(ErrorCode::NotInitialized,
                                                                "D3D12 device is not initialized",
                                                                ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<PresentationRetirementServiceResult>::Err(
            ErrorCode::InvalidState,
            "ServicePresentationTargetRetirements requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }

    auto service = impl_->presentationRetirementTracker_->Service(
        ::duct::rhi::detail::BackendPresentationRetirementServiceMode::PollOnly,
        ::duct::rhi::detail::BackendPresentationRetirementServiceEvidence{
            .completedGpuProgress = impl_->RefreshCompletedGpuProgress(),
        });
    if (service.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(std::move(service).TakeError());
    }
    auto backendResult = std::move(service).Unwrap();
    if (backendResult.presentQueueDrainRequired &&
        mode == PresentationRetirementServiceMode::AllowPresentQueueDrain) {
        bool frameLatencyCompletionsObserved = true;
        for (auto& retirement : impl_->presentationRetirementRecords_) {
            if (retirement.retired) {
                continue;
            }
            if (retirement.key.index >= impl_->presentationTargets_.size()) {
                return Result<PresentationRetirementServiceResult>::Err(
                    ErrorCode::InvalidState,
                    "D3D12 retirement readiness references a target slot outside native storage",
                    ErrorSubsystem::Rendering);
            }
            auto& record = impl_->presentationTargets_[retirement.key.index];
            if (!record.retirementState.RequiresSharedPresentQueueDrain()) {
                continue;
            }
            if (record.target == nullptr) {
                return Result<PresentationRetirementServiceResult>::Err(
                    ErrorCode::InvalidState,
                    "D3D12 retirement readiness requires a live native presentation target",
                    ErrorSubsystem::Rendering);
            }
            record.retirementState.ObserveFrameLatencyCompletion(
                record.target->IsFrameLatencyCompletionReady());
            frameLatencyCompletionsObserved = frameLatencyCompletionsObserved &&
                                              record.retirementState.CanDrainSharedPresentQueue();
        }
        if (frameLatencyCompletionsObserved) {
            auto wait = impl_->WaitForGpu();
            if (wait.IsErr()) {
                return Result<PresentationRetirementServiceResult>::Err(
                    std::move(wait).TakeError());
            }
            const HRESULT flushResult = DwmFlush();
            if (FAILED(flushResult)) {
                return Result<PresentationRetirementServiceResult>::Err(Error(
                    ErrorCode::BackendFailure, "DwmFlush presentation retirement drain failed",
                    ErrorSubsystem::Rendering,
                    NativeErrorCode{NativeErrorDomain::HResult, flushResult}));
            }
            auto drained = impl_->presentationRetirementTracker_->Service(
                ::duct::rhi::detail::BackendPresentationRetirementServiceMode::
                    AllowPresentQueueDrain,
                ::duct::rhi::detail::BackendPresentationRetirementServiceEvidence{
                    .completedGpuProgress = impl_->RefreshCompletedGpuProgress(),
                    .sharedPresentQueueDrainCompleted = true,
                });
            if (drained.IsErr()) {
                return Result<PresentationRetirementServiceResult>::Err(
                    std::move(drained).TakeError());
            }
            backendResult = std::move(drained).Unwrap();
        }
    }

    std::uint32_t retiredCount = 0;
    for (const auto retirementId : backendResult.readyForDestruction) {
        const auto ticket = std::find_if(
            impl_->presentationRetirementRecords_.begin(),
            impl_->presentationRetirementRecords_.end(), [retirementId](const auto& entry) {
                return !entry.retired && entry.retirementId == retirementId;
            });
        if (ticket == impl_->presentationRetirementRecords_.end()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "D3D12 retirement readiness has no matching native payload",
                ErrorSubsystem::Rendering);
        }
        const auto key = ticket->key;
        if (key.index >= impl_->presentationTargets_.size()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "D3D12 retirement references a target slot outside native storage",
                ErrorSubsystem::Rendering);
        }
        impl_->presentationTargets_[key.index] = {};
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

auto D3D12Device::IsPresentationTargetRetired(PresentationTargetRetirementTicket ticket) const
    -> Result<bool> {
    if (!impl_ || !ticket.IsValid()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired requires a valid ticket",
                                 ErrorSubsystem::Rendering);
    }
    const auto found = std::find_if(impl_->presentationRetirementRecords_.begin(),
                                    impl_->presentationRetirementRecords_.end(),
                                    [ticket](const D3D12PresentationRetirementRecord& entry) {
                                        return entry.key.serial == ticket.serial;
                                    });
    if (found == impl_->presentationRetirementRecords_.end()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired received a stale ticket",
                                 ErrorSubsystem::Rendering);
    }
    return Result<bool>::Ok(found->retired);
}

} // namespace duct::rhi::d3d12
