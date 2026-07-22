#include "d3d12_frame_executor.h"

#include "d3d12_debug.h"
#include "d3d12_device_lost.h"

#include "engine/core/log/log.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

constexpr DWORD kFenceDeviceHealthPollMilliseconds = 1000;

} // namespace

D3D12FrameExecutor::~D3D12FrameExecutor() {
    Shutdown();
}

D3D12FrameExecutor::D3D12FrameExecutor(D3D12FrameExecutor&& other) noexcept {
    *this = std::move(other);
}

auto D3D12FrameExecutor::operator=(D3D12FrameExecutor&& other) noexcept -> D3D12FrameExecutor& {
    if (this == &other) {
        return *this;
    }

    Shutdown();
    device_ = std::exchange(other.device_, nullptr);
    commandQueue_ = std::exchange(other.commandQueue_, nullptr);
    deviceLostTracker_ = std::exchange(other.deviceLostTracker_, nullptr);
    commandAllocators_ = std::move(other.commandAllocators_);
    commandList_ = std::move(other.commandList_);
    fence_ = std::move(other.fence_);
    frameFences_ = std::move(other.frameFences_);
    fenceEvent_ = std::exchange(other.fenceEvent_, nullptr);
    fenceValue_ = std::exchange(other.fenceValue_, 0);
    framesInFlight_ = std::exchange(other.framesInFlight_, 1);
    currentFrameSlot_ = std::exchange(other.currentFrameSlot_, 0);
    frameSerial_ = std::exchange(other.frameSerial_, 0);
    submittedFrameSerials_ = std::move(other.submittedFrameSerials_);
    lastSubmittedGpuProgress_ = std::exchange(other.lastSubmittedGpuProgress_, {});
    completedGpuProgress_ = std::exchange(other.completedGpuProgress_, {});
    enableDebugLabels_ = std::exchange(other.enableDebugLabels_, true);
    frameInProgress_ = std::exchange(other.frameInProgress_, false);
    return *this;
}

auto D3D12FrameExecutor::Init(const D3D12FrameExecutorInitInfo& info) -> Result<void> {
    Shutdown();
    device_ = &info.device;
    commandQueue_ = &info.commandQueue;
    deviceLostTracker_ = &info.deviceLostTracker;
    enableDebugLabels_ = info.enableDebugLabels;

    auto frameSlotCount = ResolveD3D12FrameSlotCount(info.framesInFlight);
    if (frameSlotCount.IsErr()) {
        Shutdown();
        return Result<void>::Err(std::move(frameSlotCount).TakeError());
    }
    framesInFlight_ = frameSlotCount.Unwrap();
    frameFences_.Reset(framesInFlight_);
    submittedFrameSerials_.assign(framesInFlight_, 0);

    commandAllocators_.resize(framesInFlight_);
    for (std::uint32_t index = 0; index < framesInFlight_; ++index) {
        HRESULT result = device_->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(commandAllocators_[index].GetAddressOf()));
        if (FAILED(result)) {
            Error error = MakeD3D12Error(*deviceLostTracker_,
                                         "ID3D12Device::CreateCommandAllocator", result, device_);
            Shutdown();
            return Result<void>::Err(std::move(error));
        }
        if (enableDebugLabels_) {
            std::array<char, 56> name{};
            std::snprintf(name.data(), name.size(), "Duct D3D12 command allocator %u", index);
            SetD3D12ObjectName(*commandAllocators_[index].Get(), name.data(), true);
        }
    }

    auto commandListResult = RecreateClosedCommandList(*commandAllocators_[0].Get());
    if (commandListResult.IsErr()) {
        Shutdown();
        return commandListResult;
    }

    HRESULT result =
        device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(fence_.GetAddressOf()));
    if (FAILED(result)) {
        Error error =
            MakeD3D12Error(*deviceLostTracker_, "ID3D12Device::CreateFence", result, device_);
        Shutdown();
        return Result<void>::Err(std::move(error));
    }

    fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (fenceEvent_ == nullptr) {
        const DWORD nativeError = GetLastError();
        Shutdown();
        return Result<void>::Err(MakeD3D12Win32Error("CreateEventW(frame fence)", nativeError));
    }

    return Result<void>::Ok();
}

void D3D12FrameExecutor::Shutdown() noexcept {
    commandList_.Reset();
    commandAllocators_.clear();
    fence_.Reset();
    frameFences_.Clear();
    submittedFrameSerials_.clear();
    if (fenceEvent_ != nullptr) {
        CloseHandle(fenceEvent_);
        fenceEvent_ = nullptr;
    }
    device_ = nullptr;
    commandQueue_ = nullptr;
    deviceLostTracker_ = nullptr;
    fenceValue_ = 0;
    framesInFlight_ = 1;
    currentFrameSlot_ = 0;
    frameSerial_ = 0;
    lastSubmittedGpuProgress_ = {};
    completedGpuProgress_ = {};
    frameInProgress_ = false;
}

auto D3D12FrameExecutor::FramesInFlight() const noexcept -> std::uint32_t {
    return framesInFlight_;
}

auto D3D12FrameExecutor::CurrentFrameSlot() const noexcept -> std::uint32_t {
    return currentFrameSlot_;
}

auto D3D12FrameExecutor::FrameSerial() const noexcept -> std::uint64_t {
    return frameSerial_;
}

auto D3D12FrameExecutor::IsFrameInProgress() const noexcept -> bool {
    return frameInProgress_;
}

auto D3D12FrameExecutor::GetFrameResourceContext() const -> Result<FrameResourceContext> {
    if (!frameInProgress_) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::InvalidState,
            "GetFrameResourceContext: no frame in progress. Call BeginFrame() first.",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<FrameResourceContext>::Ok(FrameResourceContext{
        .frameSlot = currentFrameSlot_,
        .framesInFlight = framesInFlight_,
        .frameSerial = frameSerial_,
    });
}

auto D3D12FrameExecutor::BeginFrame() -> Result<void> {
    auto init = RequireInitialized("D3D12 BeginFrame");
    if (init.IsErr()) {
        return init;
    }
    if (frameInProgress_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "D3D12 BeginFrame called while a frame is already active",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto waitResult = WaitForFrameSlot(currentFrameSlot_);
    if (waitResult.IsErr()) {
        return waitResult;
    }

    frameInProgress_ = true;
    ++frameSerial_;
    return Result<void>::Ok();
}

void D3D12FrameExecutor::EndFrameAfterFailure() noexcept {
    frameInProgress_ = false;
}

void D3D12FrameExecutor::AbortFrame() noexcept {
    frameInProgress_ = false;
    commandList_.Reset();
    if (deviceLostTracker_ != nullptr && deviceLostTracker_->IsDeviceLost()) {
        // A removed device cannot recreate a command list. The device owner will perform the
        // terminal teardown after the frame failure reaches it.
        return;
    }
    if (device_ == nullptr || currentFrameSlot_ >= commandAllocators_.size() ||
        commandAllocators_[currentFrameSlot_] == nullptr) {
        return;
    }
    auto recreate = RecreateClosedCommandList(*commandAllocators_[currentFrameSlot_].Get());
    if (recreate.IsErr()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"}, "D3D12 command list discard recovery failed: %.*s",
                       static_cast<int>(recreate.GetError().Message().size()),
                       recreate.GetError().Message().data());
    }
}

void D3D12FrameExecutor::CompleteSubmittedFrame() noexcept {
    frameInProgress_ = false;
    currentFrameSlot_ = (currentFrameSlot_ + 1) % framesInFlight_;
}

auto D3D12FrameExecutor::NativeCommandList() const noexcept -> ID3D12GraphicsCommandList* {
    return commandList_.Get();
}

auto D3D12FrameExecutor::ResetCurrentCommandListForRecording()
    -> Result<ID3D12GraphicsCommandList*> {
    auto init = RequireInitialized("D3D12 ResetCurrentCommandListForRecording");
    if (init.IsErr()) {
        return Result<ID3D12GraphicsCommandList*>::Err(std::move(init).TakeError());
    }
    if (!frameInProgress_) {
        return Result<ID3D12GraphicsCommandList*>::Err(
            ErrorCode::InvalidState,
            "D3D12 ResetCurrentCommandListForRecording requires an active frame",
            duct::ErrorSubsystem::Rendering);
    }
    if (currentFrameSlot_ >= commandAllocators_.size() ||
        commandAllocators_[currentFrameSlot_] == nullptr || commandList_ == nullptr) {
        return Result<ID3D12GraphicsCommandList*>::Err(ErrorCode::InvalidState,
                                                       "D3D12 frame command resources are missing",
                                                       duct::ErrorSubsystem::Rendering);
    }

    ID3D12CommandAllocator* commandAllocator = commandAllocators_[currentFrameSlot_].Get();
    HRESULT result = commandAllocator->Reset();
    if (FAILED(result)) {
        frameInProgress_ = false;
        return Result<ID3D12GraphicsCommandList*>::Err(
            MakeD3D12Error(*deviceLostTracker_, "ID3D12CommandAllocator::Reset", result, device_));
    }

    result = commandList_->Reset(commandAllocator, nullptr);
    if (FAILED(result)) {
        frameInProgress_ = false;
        return Result<ID3D12GraphicsCommandList*>::Err(MakeD3D12Error(
            *deviceLostTracker_, "ID3D12GraphicsCommandList::Reset", result, device_));
    }

    return Result<ID3D12GraphicsCommandList*>::Ok(commandList_.Get());
}

auto D3D12FrameExecutor::CloseCurrentCommandList() -> Result<void> {
    auto init = RequireInitialized("D3D12 CloseCurrentCommandList");
    if (init.IsErr()) {
        return init;
    }
    if (currentFrameSlot_ >= commandAllocators_.size() ||
        commandAllocators_[currentFrameSlot_] == nullptr || commandList_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "D3D12 CloseCurrentCommandList frame resources are missing",
                                 duct::ErrorSubsystem::Rendering);
    }

    ID3D12CommandAllocator* commandAllocator = commandAllocators_[currentFrameSlot_].Get();
    const HRESULT result = commandList_->Close();
    if (FAILED(result)) {
        return HandleD3D12CommandListCloseFailure(
            *deviceLostTracker_, result, device_,
            [this, commandAllocator]() { return RecreateClosedCommandList(*commandAllocator); });
    }
    return Result<void>::Ok();
}

auto D3D12FrameExecutor::ExecuteCurrentCommandList() -> Result<void> {
    auto init = RequireInitialized("D3D12 ExecuteCurrentCommandList");
    if (init.IsErr()) {
        return init;
    }
    ID3D12CommandList* commandLists[] = {commandList_.Get()};
    commandQueue_->ExecuteCommandLists(1, commandLists);
    return Result<void>::Ok();
}

auto D3D12FrameExecutor::SignalFence(const char* operation) -> Result<std::uint64_t> {
    auto init = RequireInitialized(operation != nullptr ? operation : "D3D12 SignalFence");
    if (init.IsErr()) {
        return Result<std::uint64_t>::Err(std::move(init).TakeError());
    }

    const std::uint64_t value = ++fenceValue_;
    const HRESULT result = commandQueue_->Signal(fence_.Get(), value);
    if (FAILED(result)) {
        return Result<std::uint64_t>::Err(
            MakeD3D12Error(*deviceLostTracker_, operation, result, device_));
    }
    return Result<std::uint64_t>::Ok(value);
}

auto D3D12FrameExecutor::WaitForFenceValue(std::uint64_t value, const char* operation)
    -> Result<void> {
    if (value == 0) {
        return Result<void>::Ok();
    }
    auto init = RequireInitialized(operation != nullptr ? operation : "D3D12 WaitForFenceValue");
    if (init.IsErr()) {
        return init;
    }
    const auto classifyCompletion = [this](std::uint64_t requestedValue) {
        return ClassifyD3D12FenceCompletion(fence_->GetCompletedValue(), requestedValue);
    };
    const auto makeDeviceRemovedError = [this, operation]() -> Error {
        HRESULT removedReason = device_->GetDeviceRemovedReason();
        if (SUCCEEDED(removedReason)) {
            removedReason = DXGI_ERROR_DEVICE_REMOVED;
        }
        return MakeD3D12Error(*deviceLostTracker_, operation, removedReason, device_);
    };

    auto completion = classifyCompletion(value);
    if (completion == D3D12FenceCompletionState::DeviceRemoved) {
        return Result<void>::Err(makeDeviceRemovedError());
    }
    if (completion == D3D12FenceCompletionState::Completed) {
        return Result<void>::Ok();
    }

    const HRESULT result = fence_->SetEventOnCompletion(value, fenceEvent_);
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error(*deviceLostTracker_, operation, result, device_));
    }

    for (;;) {
        const DWORD waitResult =
            WaitForSingleObject(fenceEvent_, kFenceDeviceHealthPollMilliseconds);
        if (waitResult == WAIT_OBJECT_0) {
            break;
        }
        if (waitResult == WAIT_TIMEOUT) {
            completion = classifyCompletion(value);
            if (completion == D3D12FenceCompletionState::DeviceRemoved ||
                FAILED(device_->GetDeviceRemovedReason())) {
                return Result<void>::Err(makeDeviceRemovedError());
            }
            if (completion == D3D12FenceCompletionState::Completed) {
                return Result<void>::Ok();
            }
            continue;
        }

        const DWORD nativeError = GetLastError();
        return Result<void>::Err(
            MakeD3D12Win32Error("WaitForSingleObject(D3D12 fence)", nativeError));
    }

    completion = classifyCompletion(value);
    if (completion == D3D12FenceCompletionState::DeviceRemoved) {
        return Result<void>::Err(makeDeviceRemovedError());
    }
    if (completion != D3D12FenceCompletionState::Completed) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "D3D12 fence event signaled before the requested fence value completed",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto D3D12FrameExecutor::WaitForFrameSlot(std::uint32_t frameSlot) -> Result<void> {
    const std::uint64_t pendingFence = frameFences_.PendingFenceValue(frameSlot);
    auto waitResult =
        WaitForFenceValue(pendingFence, "ID3D12Fence::SetEventOnCompletion(frame slot)");
    if (waitResult.IsErr()) {
        return waitResult;
    }
    auto markResult = frameFences_.MarkRetired(frameSlot);
    if (markResult.IsErr()) {
        return markResult;
    }
    if (pendingFence > completedGpuProgress_.value) {
        completedGpuProgress_ = GpuProgressValue{pendingFence};
    }
    if (frameSlot < submittedFrameSerials_.size()) {
        submittedFrameSerials_[frameSlot] = 0;
    }
    return Result<void>::Ok();
}

auto D3D12FrameExecutor::WaitForGpu() -> Result<void> {
    auto init = RequireInitialized("D3D12 WaitForGpu");
    if (init.IsErr()) {
        return init;
    }

    auto signalResult = SignalFence("ID3D12CommandQueue::Signal");
    if (signalResult.IsErr()) {
        return Result<void>::Err(std::move(signalResult).TakeError());
    }

    auto waitResult = WaitForFenceValue(signalResult.Unwrap(), "ID3D12Fence::SetEventOnCompletion");
    if (waitResult.IsErr()) {
        return waitResult;
    }
    lastSubmittedGpuProgress_ = GpuProgressValue{signalResult.Unwrap()};
    completedGpuProgress_ = lastSubmittedGpuProgress_;
    frameFences_.Clear();
    std::fill(submittedFrameSerials_.begin(), submittedFrameSerials_.end(), 0);
    return Result<void>::Ok();
}

auto D3D12FrameExecutor::WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
    auto init = RequireInitialized("D3D12 WaitForFrameCompletion");
    if (init.IsErr()) {
        return init;
    }
    if (context.framesInFlight != framesInFlight_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "WaitForFrameCompletion: frame-resource context framesInFlight does not match device",
            duct::ErrorSubsystem::Rendering);
    }
    if (context.frameSlot >= framesInFlight_) {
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

    const std::uint64_t submittedSerial = submittedFrameSerials_[context.frameSlot];
    if (submittedSerial == 0 || submittedSerial > context.frameSerial) {
        return Result<void>::Ok();
    }
    if (submittedSerial < context.frameSerial) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "WaitForFrameCompletion: requested frame serial was never submitted for this slot",
            duct::ErrorSubsystem::Rendering);
    }

    const std::uint64_t pendingFence = frameFences_.PendingFenceValue(context.frameSlot);
    auto waitResult =
        WaitForFenceValue(pendingFence, "ID3D12Fence::SetEventOnCompletion(frame completion)");
    if (waitResult.IsErr()) {
        return waitResult;
    }
    auto markResult = frameFences_.MarkRetired(context.frameSlot);
    if (markResult.IsErr()) {
        return markResult;
    }
    if (pendingFence > completedGpuProgress_.value) {
        completedGpuProgress_ = GpuProgressValue{pendingFence};
    }
    submittedFrameSerials_[context.frameSlot] = 0;
    return Result<void>::Ok();
}

auto D3D12FrameExecutor::MarkCurrentFrameSubmitted(std::uint64_t fenceValue) -> Result<void> {
    auto markResult = frameFences_.MarkSubmitted(currentFrameSlot_, fenceValue);
    if (markResult.IsErr()) {
        return markResult;
    }
    if (currentFrameSlot_ < submittedFrameSerials_.size()) {
        submittedFrameSerials_[currentFrameSlot_] = frameSerial_;
    }
    return Result<void>::Ok();
}

auto D3D12FrameExecutor::GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue {
    return lastSubmittedGpuProgress_;
}

auto D3D12FrameExecutor::GetCompletedGpuProgress() const noexcept -> GpuProgressValue {
    GpuProgressValue completed = completedGpuProgress_;
    if (fence_ != nullptr) {
        const std::uint64_t fenceCompleted = fence_->GetCompletedValue();
        if (fenceCompleted > completed.value) {
            completed = GpuProgressValue{fenceCompleted};
        }
    }
    return completed;
}

auto D3D12FrameExecutor::RefreshCompletedGpuProgress() noexcept -> GpuProgressValue {
    const GpuProgressValue completed = GetCompletedGpuProgress();
    if (completed > completedGpuProgress_) {
        completedGpuProgress_ = completed;
    }
    return completedGpuProgress_;
}

auto D3D12FrameExecutor::IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool {
    return value.value <= GetCompletedGpuProgress().value;
}

auto D3D12FrameExecutor::WaitForLastSubmittedGpuProgress(const char* operation) -> Result<void> {
    if (!lastSubmittedGpuProgress_.IsValid() ||
        completedGpuProgress_ >= lastSubmittedGpuProgress_) {
        return Result<void>::Ok();
    }
    auto waitResult = WaitForFenceValue(lastSubmittedGpuProgress_.value, operation);
    if (waitResult.IsErr()) {
        return waitResult;
    }
    completedGpuProgress_ = lastSubmittedGpuProgress_;
    return Result<void>::Ok();
}

void D3D12FrameExecutor::MarkSubmittedProgress(GpuProgressValue progress) noexcept {
    lastSubmittedGpuProgress_ = progress;
}

void D3D12FrameExecutor::MarkCompletedProgress(GpuProgressValue progress) noexcept {
    if (progress.value > completedGpuProgress_.value) {
        completedGpuProgress_ = progress;
    }
}

auto D3D12FrameExecutor::IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
    GpuQueueClass queue, const char* debugName) -> Result<GpuRetirementToken> {
    auto init =
        RequireInitialized("D3D12 IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork");
    if (init.IsErr()) {
        return Result<GpuRetirementToken>::Err(std::move(init).TakeError());
    }
    if (frameInProgress_) {
        return Result<GpuRetirementToken>::Err(
            ErrorCode::InvalidState,
            std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                ": cannot issue an already-completed retirement token while a frame is in "
                "progress",
            duct::ErrorSubsystem::Rendering);
    }
    auto signalResult =
        SignalFence(debugName != nullptr ? debugName : "ID3D12CommandQueue::Signal");
    if (signalResult.IsErr()) {
        return Result<GpuRetirementToken>::Err(std::move(signalResult).TakeError());
    }
    const auto progress = GpuProgressValue{signalResult.Unwrap()};
    auto waitResult = WaitForFenceValue(
        progress.value, debugName != nullptr ? debugName : "ID3D12Fence::SetEventOnCompletion");
    if (waitResult.IsErr()) {
        return Result<GpuRetirementToken>::Err(std::move(waitResult).TakeError());
    }
    lastSubmittedGpuProgress_ = progress;
    completedGpuProgress_ = progress;
    return Result<GpuRetirementToken>::Ok(GpuRetirementToken{
        .queue = queue,
        .progress = progress,
        .frameSerial = frameSerial_,
    });
}

auto D3D12FrameExecutor::BeginInternalCopyCommandList(const char* operation)
    -> Result<D3D12InternalCopyCommandList> {
    auto init = RequireInitialized("D3D12 BeginInternalCopyCommandList");
    if (init.IsErr()) {
        return Result<D3D12InternalCopyCommandList>::Err(std::move(init).TakeError());
    }

    D3D12InternalCopyCommandList command{};
    HRESULT result = device_->CreateCommandAllocator(
        D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(command.allocator.GetAddressOf()));
    if (FAILED(result)) {
        return Result<D3D12InternalCopyCommandList>::Err(MakeD3D12Error(
            *deviceLostTracker_, "ID3D12Device::CreateCommandAllocator(copy)", result, device_));
    }

    result = device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, command.allocator.Get(),
                                        nullptr, IID_PPV_ARGS(command.commandList.GetAddressOf()));
    if (FAILED(result)) {
        return Result<D3D12InternalCopyCommandList>::Err(MakeD3D12Error(
            *deviceLostTracker_, "ID3D12Device::CreateCommandList(copy)", result, device_));
    }

    if (enableDebugLabels_) {
        std::string debugName = "Duct D3D12 internal copy command list: ";
        debugName += operation != nullptr ? operation : "unknown";
        SetD3D12ObjectName(*command.commandList.Get(), debugName.c_str(), true);
    }
    return Result<D3D12InternalCopyCommandList>::Ok(std::move(command));
}

auto D3D12FrameExecutor::SubmitAndWaitInternalCopy(D3D12InternalCopyCommandList& command,
                                                   const char* operation) -> Result<void> {
    auto init = RequireInitialized("D3D12 SubmitAndWaitInternalCopy");
    if (init.IsErr()) {
        return init;
    }

    HRESULT result = command.commandList->Close();
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error(
            *deviceLostTracker_, "ID3D12GraphicsCommandList::Close(copy)", result, device_));
    }

    ID3D12CommandList* commandLists[] = {command.commandList.Get()};
    commandQueue_->ExecuteCommandLists(1, commandLists);

    auto signalResult = SignalFence("ID3D12CommandQueue::Signal(copy)");
    if (signalResult.IsErr()) {
        return Result<void>::Err(RecordSubmittedFrameFenceSignalFailure(
            *deviceLostTracker_, std::move(signalResult).TakeError()));
    }
    const std::uint64_t submittedFence = signalResult.Unwrap();
    lastSubmittedGpuProgress_ = GpuProgressValue{submittedFence};

    std::string waitOperation = "ID3D12Fence::SetEventOnCompletion(";
    waitOperation += operation != nullptr ? operation : "copy";
    waitOperation += ")";
    auto waitResult = WaitForFenceValue(submittedFence, waitOperation.c_str());
    if (waitResult.IsErr()) {
        return waitResult;
    }
    completedGpuProgress_ = GpuProgressValue{submittedFence};
    return Result<void>::Ok();
}

auto D3D12FrameExecutor::RecreateClosedCommandList(ID3D12CommandAllocator& commandAllocator)
    -> Result<void> {
    if (device_ == nullptr || deviceLostTracker_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 RecreateClosedCommandList requires initialized executor",
                                 duct::ErrorSubsystem::Rendering);
    }

    commandList_.Reset();
    HRESULT result =
        device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, &commandAllocator, nullptr,
                                   IID_PPV_ARGS(commandList_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error(*deviceLostTracker_,
                                                "ID3D12Device::CreateCommandList", result, device_,
                                                ErrorCode::BackendFailure));
    }

    SetD3D12ObjectName(*commandList_.Get(), "Duct D3D12 graphics command list", enableDebugLabels_);

    result = commandList_->Close();
    if (FAILED(result)) {
        commandList_.Reset();
        return Result<void>::Err(MakeD3D12Error(*deviceLostTracker_,
                                                "ID3D12GraphicsCommandList::Close(recreate)",
                                                result, device_, ErrorCode::BackendFailure));
    }

    return Result<void>::Ok();
}

auto D3D12FrameExecutor::RequireInitialized(const char* operation) const -> Result<void> {
    if (device_ == nullptr || commandQueue_ == nullptr || deviceLostTracker_ == nullptr ||
        fence_ == nullptr || fenceEvent_ == nullptr) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            std::string(operation != nullptr ? operation : "D3D12 frame executor") +
                " requires an initialized D3D12 frame executor",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace duct::rhi::d3d12
