#include "d3d12_frame_executor.h"

#include "engine/rendering/d3d12/d3d12_debug.h"
#include "engine/rendering/d3d12/d3d12_device_lost.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <string>
#include <utility>

namespace duct::rhi::d3d12 {

namespace {

constexpr DWORD kFenceDeviceHealthPollMilliseconds = 1000;
constexpr std::array kCommandTypes{D3D12_COMMAND_LIST_TYPE_DIRECT, D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                   D3D12_COMMAND_LIST_TYPE_COPY};

} // namespace

FrameExecutor::~FrameExecutor() {
    Shutdown();
}

FrameExecutor::FrameExecutor(FrameExecutor&& other) noexcept {
    *this = std::move(other);
}

auto FrameExecutor::operator=(FrameExecutor&& other) noexcept -> FrameExecutor& {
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
    workQueues_ = std::exchange(other.workQueues_, {});
    topology_ = std::exchange(other.topology_, {});
    frameFences_ = std::move(other.frameFences_);
    fenceEvent_ = std::exchange(other.fenceEvent_, nullptr);
    fenceValue_ = std::exchange(other.fenceValue_, 0);
    frameBatchWork_ = std::move(other.frameBatchWork_);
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

auto FrameExecutor::Init(const FrameExecutorInitInfo& info) -> Result<void> {
    Shutdown();
    device_ = &info.device;
    commandQueue_ = &info.commandQueue;
    deviceLostTracker_ = &info.deviceLostTracker;
    enableDebugLabels_ = info.enableDebugLabels;

    auto frameSlotCount = ResolveFrameSlotCount(info.framesInFlight);
    if (frameSlotCount.IsErr()) {
        Shutdown();
        return Result<void>::Err(std::move(frameSlotCount).TakeError());
    }
    framesInFlight_ = frameSlotCount.Unwrap();
    frameFences_.Reset(framesInFlight_);
    frameBatchWork_.assign(framesInFlight_, {});
    submittedFrameSerials_.assign(framesInFlight_, 0);

    commandAllocators_.resize(framesInFlight_);
    for (std::uint32_t index = 0; index < framesInFlight_; ++index) {
        HRESULT result = device_->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(commandAllocators_[index].GetAddressOf()));
        if (FAILED(result)) {
            Error error = MakeError(*deviceLostTracker_, "ID3D12Device::CreateCommandAllocator",
                                    result, device_);
            Shutdown();
            return Result<void>::Err(std::move(error));
        }
        if (enableDebugLabels_) {
            std::array<char, 56> name{};
            std::snprintf(name.data(), name.size(), "Duct D3D12 command allocator %u", index);
            SetObjectName(*commandAllocators_[index].Get(), name.data(), true);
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
        Error error = MakeError(*deviceLostTracker_, "ID3D12Device::CreateFence", result, device_);
        Shutdown();
        return Result<void>::Err(std::move(error));
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS3 options{};
    const bool copyTimestamps = SUCCEEDED(device_->CheckFeatureSupport(
                                    D3D12_FEATURE_D3D12_OPTIONS3, &options, sizeof(options))) &&
                                options.CopyQueueTimestampQueriesSupported;
    topology_.channels[0] = {
        .graphics = true, .compute = true, .copy = true, .imageTransferGranularity = {1, 1, 1}};
    std::uint64_t frequency = 0;
    if (SUCCEEDED(commandQueue_->GetTimestampFrequency(&frequency)) && frequency != 0)
        topology_.channels[0].timestampValidBits = 64;
    if (!info.forceSingleQueue) {
        for (std::size_t ch = 1; ch < kGpuQueueCount; ++ch) {
            auto& work = workQueues_[ch];
            D3D12_COMMAND_QUEUE_DESC desc{};
            desc.Type = kCommandTypes[ch];
            result = device_->CreateCommandQueue(&desc, IID_PPV_ARGS(work.queue.GetAddressOf()));
            if (SUCCEEDED(result))
                result = device_->CreateFence(0, D3D12_FENCE_FLAG_NONE,
                                              IID_PPV_ARGS(work.fence.GetAddressOf()));
            if (FAILED(result)) {
                auto error = MakeError(*deviceLostTracker_, "Creating a D3D12 work queue/fence",
                                       result, device_);
                Shutdown();
                return Result<void>::Err(std::move(error));
            }
            topology_.actual[ch] = static_cast<GpuQueueClass>(ch);
            auto& caps = topology_.channels[ch];
            caps.compute = ch == QueueIndex(GpuQueueClass::Compute);
            caps.copy = true;
            caps.imageTransferGranularity = {1, 1, 1};
            if ((caps.compute || copyTimestamps) &&
                SUCCEEDED(work.queue->GetTimestampFrequency(&frequency)) && frequency != 0)
                caps.timestampValidBits = 64;
        }
    }

    fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (fenceEvent_ == nullptr) {
        const DWORD nativeError = GetLastError();
        Shutdown();
        return Result<void>::Err(MakeWin32Error("CreateEventW(frame fence)", nativeError));
    }

    return Result<void>::Ok();
}

void FrameExecutor::Shutdown() noexcept {
    commandList_.Reset();
    commandAllocators_.clear();
    fence_.Reset();
    workQueues_ = {};
    topology_ = {};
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

auto FrameExecutor::FramesInFlight() const noexcept -> std::uint32_t {
    return framesInFlight_;
}

auto FrameExecutor::CurrentFrameSlot() const noexcept -> std::uint32_t {
    return currentFrameSlot_;
}

auto FrameExecutor::FrameSerial() const noexcept -> std::uint64_t {
    return frameSerial_;
}

auto FrameExecutor::IsFrameInProgress() const noexcept -> bool {
    return frameInProgress_;
}

auto FrameExecutor::GetFrameResourceContext() const -> Result<FrameResourceContext> {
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

auto FrameExecutor::BeginFrame() -> Result<void> {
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

void FrameExecutor::EndFrameAfterFailure() noexcept {
    frameInProgress_ = false;
}

void FrameExecutor::AbortFrame() noexcept {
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

void FrameExecutor::CompleteFrame() noexcept {
    frameInProgress_ = false;
    currentFrameSlot_ = (currentFrameSlot_ + 1) % framesInFlight_;
}

auto FrameExecutor::NativeCommandList() const noexcept -> ID3D12GraphicsCommandList7* {
    return commandList_.Get();
}

auto FrameExecutor::ResetCurrentCommandList() -> Result<ID3D12GraphicsCommandList7*> {
    DUCT_TRY(RequireInitialized("D3D12 ResetCurrentCommandListForRecording"));
    if (!frameInProgress_) {
        return Result<ID3D12GraphicsCommandList7*>::Err(
            ErrorCode::InvalidState,
            "D3D12 ResetCurrentCommandListForRecording requires an active frame",
            duct::ErrorSubsystem::Rendering);
    }
    if (currentFrameSlot_ >= commandAllocators_.size() ||
        commandAllocators_[currentFrameSlot_] == nullptr || commandList_ == nullptr) {
        return Result<ID3D12GraphicsCommandList7*>::Err(ErrorCode::InvalidState,
                                                        "D3D12 frame command resources are missing",
                                                        duct::ErrorSubsystem::Rendering);
    }

    ID3D12CommandAllocator* commandAllocator = commandAllocators_[currentFrameSlot_].Get();
    HRESULT result = commandAllocator->Reset();
    if (FAILED(result)) {
        frameInProgress_ = false;
        return Result<ID3D12GraphicsCommandList7*>::Err(
            MakeError(*deviceLostTracker_, "ID3D12CommandAllocator::Reset", result, device_));
    }

    result = commandList_->Reset(commandAllocator, nullptr);
    if (FAILED(result)) {
        frameInProgress_ = false;
        return Result<ID3D12GraphicsCommandList7*>::Err(
            MakeError(*deviceLostTracker_, "ID3D12GraphicsCommandList::Reset", result, device_));
    }

    return Result<ID3D12GraphicsCommandList7*>::Ok(commandList_.Get());
}

auto FrameExecutor::CloseCurrentCommandList() -> Result<void> {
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
        return HandleCommandListCloseFailure(
            *deviceLostTracker_, result, device_,
            [this, commandAllocator]() { return RecreateClosedCommandList(*commandAllocator); });
    }
    return Result<void>::Ok();
}

auto FrameExecutor::ExecuteCurrentCommandList() -> Result<void> {
    auto init = RequireInitialized("D3D12 ExecuteCurrentCommandList");
    if (init.IsErr()) {
        return init;
    }
    ID3D12CommandList* commandLists[] = {commandList_.Get()};
    commandQueue_->ExecuteCommandLists(1, commandLists);
    return Result<void>::Ok();
}

auto FrameExecutor::SignalFence(const char* operation) -> Result<std::uint64_t> {
    auto init = RequireInitialized(operation != nullptr ? operation : "D3D12 SignalFence");
    if (init.IsErr()) {
        return Result<std::uint64_t>::Err(std::move(init).TakeError());
    }

    const std::uint64_t value = ++fenceValue_;
    const HRESULT result = commandQueue_->Signal(fence_.Get(), value);
    if (FAILED(result)) {
        return Result<std::uint64_t>::Err(
            MakeError(*deviceLostTracker_, operation, result, device_));
    }
    return Result<std::uint64_t>::Ok(value);
}

auto FrameExecutor::WaitForFenceValue(std::uint64_t value, const char* operation,
                                      std::uint64_t* waitNanoseconds) -> Result<void> {
    if (value == 0) {
        return Result<void>::Ok();
    }
    auto init = RequireInitialized(operation != nullptr ? operation : "D3D12 WaitForFenceValue");
    if (init.IsErr()) {
        return init;
    }
    return WaitForFenceValue(*fence_.Get(), value, operation, waitNanoseconds);
}

auto FrameExecutor::WaitForFenceValue(ID3D12Fence& fence, std::uint64_t value,
                                      const char* operation, std::uint64_t* waitNanoseconds)
    -> Result<void> {
    if (value == 0)
        return Result<void>::Ok();
    const auto classifyCompletion = [&fence](std::uint64_t requestedValue) {
        return ClassifyFenceCompletion(fence.GetCompletedValue(), requestedValue);
    };
    const auto makeDeviceRemovedError = [this, operation]() -> Error {
        HRESULT removedReason = device_->GetDeviceRemovedReason();
        if (SUCCEEDED(removedReason)) {
            removedReason = DXGI_ERROR_DEVICE_REMOVED;
        }
        return MakeError(*deviceLostTracker_, operation, removedReason, device_);
    };

    auto completion = classifyCompletion(value);
    if (completion == FenceCompletionState::DeviceRemoved) {
        return Result<void>::Err(makeDeviceRemovedError());
    }
    if (completion == FenceCompletionState::Completed) {
        return Result<void>::Ok();
    }

    const HRESULT result = fence.SetEventOnCompletion(value, fenceEvent_);
    if (FAILED(result)) {
        return Result<void>::Err(MakeError(*deviceLostTracker_, operation, result, device_));
    }

    for (;;) {
        using Clock = std::chrono::steady_clock;
        const auto waitStart = waitNanoseconds != nullptr ? Clock::now() : Clock::time_point{};
        const DWORD waitResult =
            WaitForSingleObject(fenceEvent_, kFenceDeviceHealthPollMilliseconds);
        const DWORD nativeError = waitResult == WAIT_FAILED ? GetLastError() : ERROR_SUCCESS;
        if (waitNanoseconds != nullptr) {
            *waitNanoseconds += static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - waitStart)
                    .count());
        }
        if (waitResult == WAIT_OBJECT_0) {
            break;
        }
        if (waitResult == WAIT_TIMEOUT) {
            completion = classifyCompletion(value);
            if (completion == FenceCompletionState::DeviceRemoved ||
                FAILED(device_->GetDeviceRemovedReason())) {
                return Result<void>::Err(makeDeviceRemovedError());
            }
            if (completion == FenceCompletionState::Completed) {
                return Result<void>::Ok();
            }
            continue;
        }

        return Result<void>::Err(MakeWin32Error("WaitForSingleObject(D3D12 fence)", nativeError));
    }

    completion = classifyCompletion(value);
    if (completion == FenceCompletionState::DeviceRemoved) {
        return Result<void>::Err(makeDeviceRemovedError());
    }
    if (completion != FenceCompletionState::Completed) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "D3D12 fence event signaled before the requested fence value completed",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

void FrameExecutor::RetainFrameBatch(std::uint32_t slot, QueuePoint point) noexcept {
    frameBatchWork_[slot] = Join(frameBatchWork_[slot], FrontierAt(point));
}

auto FrameExecutor::WaitForFrameSlot(std::uint32_t frameSlot) -> Result<void> {
    const std::uint64_t pendingFence = frameFences_.PendingFenceValue(frameSlot);
    auto waitResult =
        WaitForFenceValue(pendingFence, "ID3D12Fence::SetEventOnCompletion(frame slot)");
    if (waitResult.IsErr()) {
        return waitResult;
    }
    if (frameSlot < frameBatchWork_.size()) {
        auto& extra = frameBatchWork_[frameSlot];
        for (std::size_t lane = 0; lane < kGpuQueueCount; ++lane) {
            if (!extra.values[lane])
                continue;
            auto& fence = lane == 0 ? fence_ : workQueues_[lane].fence;
            DUCT_TRY(WaitForFenceValue(*fence.Get(), extra.values[lane],
                                       "D3D12 frame batch waited before slot reuse"));
        }
        if (!extra.IsEmpty()) {
            DUCT_TRY_ASSIGN([[maybe_unused]] const auto completed,
                            PollCompletedFrontier(extra.deviceGeneration));
            extra = {};
        }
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

auto FrameExecutor::WaitForGpu() -> Result<void> {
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
    for (auto& work : workQueues_) {
        if (!work.fence)
            continue;
        DUCT_TRY(WaitForFenceValue(*work.fence.Get(), work.submitted,
                                   "ID3D12Fence::SetEventOnCompletion(work queue)"));
        work.completed = work.submitted;
    }
    lastSubmittedGpuProgress_ = GpuProgressValue{signalResult.Unwrap()};
    completedGpuProgress_ = lastSubmittedGpuProgress_;
    frameFences_.Clear();
    std::fill(submittedFrameSerials_.begin(), submittedFrameSerials_.end(), 0);
    return Result<void>::Ok();
}

auto FrameExecutor::WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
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

auto FrameExecutor::MarkCurrentFrameSubmitted(std::uint64_t fenceValue) -> Result<void> {
    auto markResult = frameFences_.MarkSubmitted(currentFrameSlot_, fenceValue);
    if (markResult.IsErr()) {
        return markResult;
    }
    if (currentFrameSlot_ < submittedFrameSerials_.size()) {
        submittedFrameSerials_[currentFrameSlot_] = frameSerial_;
    }
    return Result<void>::Ok();
}

auto FrameExecutor::GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue {
    return lastSubmittedGpuProgress_;
}

auto FrameExecutor::GetLastSubmittedFrontier(std::uint64_t generation) const noexcept
    -> GpuFrontier {
    return {{lastSubmittedGpuProgress_.value, workQueues_[1].submitted, workQueues_[2].submitted},
            generation};
}

auto FrameExecutor::GetCompletedFrontier(std::uint64_t generation) const noexcept -> GpuFrontier {
    return {{GetCompletedGpuProgress().value, workQueues_[1].completed, workQueues_[2].completed},
            generation};
}

auto FrameExecutor::PollCompletedFrontier(std::uint64_t generation) -> Result<GpuFrontier> {
    DUCT_TRY(RequireInitialized("D3D12 PollCompletedFrontier"));
    GpuFrontier frontier{.deviceGeneration = generation};
    for (std::size_t ch = 0; ch < workQueues_.size(); ++ch) {
        auto* active = ch == 0 ? fence_.Get() : workQueues_[ch].fence.Get();
        if (!active)
            continue;
        const auto value = active->GetCompletedValue();
        if (value == UINT64_MAX) {
            auto removed = device_->GetDeviceRemovedReason();
            if (SUCCEEDED(removed))
                removed = DXGI_ERROR_DEVICE_REMOVED;
            return Result<GpuFrontier>::Err(MakeError(*deviceLostTracker_,
                                                      "ID3D12Fence::GetCompletedValue(work queue)",
                                                      removed, device_));
        }
        frontier.values[ch] = value;
    }
    completedGpuProgress_.value = frontier.values[0];
    for (std::size_t ch = 1; ch < workQueues_.size(); ++ch)
        workQueues_[ch].completed = frontier.values[ch];
    return Result<GpuFrontier>::Ok(frontier);
}

auto FrameExecutor::CreateQueueRecording(GpuQueueClass channel) -> Result<InternalCopyCommandList> {
    DUCT_TRY(RequireInitialized("D3D12 CreateQueueRecording"));
    using R = Result<InternalCopyCommandList>;
    const auto ch = QueueIndex(channel);
    if (ch >= kGpuQueueCount || QueueIndex(topology_.actual[ch]) != ch)
        return R::Err(ErrorCode::InvalidState, "Acquire requires an actual D3D12 queue",
                      ErrorSubsystem::Rendering);
    InternalCopyCommandList recording{};
    const auto type = kCommandTypes[ch];
    auto hr =
        device_->CreateCommandAllocator(type, IID_PPV_ARGS(recording.allocator.GetAddressOf()));
    if (SUCCEEDED(hr))
        hr = device_->CreateCommandList(0, type, recording.allocator.Get(), nullptr,
                                        IID_PPV_ARGS(recording.commandList.GetAddressOf()));
    if (FAILED(hr))
        return R::Err(
            MakeError(*deviceLostTracker_, "Creating a D3D12 work queue recording", hr, device_));
    return R::Ok(std::move(recording));
}

auto FrameExecutor::WaitForQueuePoints(GpuQueueClass channel, std::span<const QueuePoint> waits,
                                       std::uint64_t generation) -> Result<void> {
    const auto ch = QueueIndex(channel);
    auto* queue = ch == 0 ? commandQueue_ : workQueues_[ch].queue.Get();
    const auto submitted = GetLastSubmittedFrontier(generation);
    GpuFrontier dependencies{.deviceGeneration = generation};
    for (const auto point : waits) {
        const auto index = QueueIndex(point.queue);
        if (index >= kGpuQueueCount || point.deviceGeneration != generation || point.value == 0 ||
            point.value > submitted.values[index])
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Wait is not a submitted point on this device",
                                     ErrorSubsystem::Rendering);
        if (index != ch)
            dependencies.values[index] = (std::max)(dependencies.values[index], point.value);
    }
    for (std::size_t i = 0; i < kGpuQueueCount; ++i) {
        if (dependencies.values[i] == 0)
            continue;
        auto* dependency = i == 0 ? fence_.Get() : workQueues_[i].fence.Get();
        const auto hr = queue->Wait(dependency, dependencies.values[i]);
        if (FAILED(hr))
            return Result<void>::Err(
                MakeError(*deviceLostTracker_, "ID3D12CommandQueue::Wait", hr, device_));
    }
    return Result<void>::Ok();
}

auto FrameExecutor::SubmitQueueBatch(GpuQueueClass channel,
                                     std::span<ID3D12CommandList* const> lists,
                                     std::span<const QueuePoint> waits, std::uint64_t generation)
    -> Result<SubmitQueueBatchOutcome> {
    DUCT_TRY(RequireInitialized("D3D12 SubmitQueueBatch"));
    using R = Result<SubmitQueueBatchOutcome>;
    const auto ch = QueueIndex(channel);
    if (ch >= kGpuQueueCount || QueueIndex(topology_.actual[ch]) != ch || lists.empty())
        return R::Err(ErrorCode::InvalidState,
                      "Submit requires a non-empty batch on an actual queue",
                      ErrorSubsystem::Rendering);
    auto* queue = ch == 0 ? commandQueue_ : workQueues_[ch].queue.Get();
    auto* fence = ch == 0 ? fence_.Get() : workQueues_[ch].fence.Get();
    if (!waits.empty())
        DUCT_TRY(WaitForQueuePoints(channel, waits, generation));
    queue->ExecuteCommandLists(static_cast<UINT>(lists.size()), lists.data());
    const auto value = ch == 0 ? ++fenceValue_ : workQueues_[ch].submitted + 1;
    const auto hr = queue->Signal(fence, value);
    if (FAILED(hr)) {
        auto cause = MakeError(*deviceLostTracker_, "ID3D12CommandQueue::Signal", hr, device_);
        auto failure = MakeUntrackableSubmissionError(
            *deviceLostTracker_, "D3D12 execution could not be tracked", std::move(cause),
            [this, queue, fence, value]() -> Result<void> {
                const auto drain = queue->Signal(fence, value);
                if (FAILED(drain))
                    return Result<void>::Err(MakeError(*deviceLostTracker_,
                                                       "ID3D12CommandQueue::Signal(terminal drain)",
                                                       drain, device_));
                return WaitForFenceValue(*fence, value, "D3D12 terminal queue drain");
            });
        return R::Ok(UntrackableSubmission(std::move(failure)));
    }
    if (ch == 0)
        lastSubmittedGpuProgress_.value = value;
    else
        workQueues_[ch].submitted = value;
    return R::Ok(QueuePoint{channel, value, generation});
}

auto FrameExecutor::GetCompletedGpuProgress() const noexcept -> GpuProgressValue {
    GpuProgressValue completed = completedGpuProgress_;
    if (fence_ != nullptr) {
        const std::uint64_t fenceCompleted = fence_->GetCompletedValue();
        if (fenceCompleted != UINT64_MAX && fenceCompleted > completed.value) {
            completed = GpuProgressValue{fenceCompleted};
        }
    }
    return completed;
}

auto FrameExecutor::RefreshCompletedGpuProgress() noexcept -> GpuProgressValue {
    const GpuProgressValue completed = GetCompletedGpuProgress();
    if (completed > completedGpuProgress_) {
        completedGpuProgress_ = completed;
    }
    return completedGpuProgress_;
}

auto FrameExecutor::IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool {
    return (!deviceLostTracker_ || !deviceLostTracker_->IsDeviceLost()) &&
           (fence_ == nullptr || fence_->GetCompletedValue() != UINT64_MAX) &&
           value.value <= GetCompletedGpuProgress().value;
}

auto FrameExecutor::WaitForLastSubmittedGpuProgress(const char* operation) -> Result<void> {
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

void FrameExecutor::MarkSubmittedProgress(GpuProgressValue progress) noexcept {
    lastSubmittedGpuProgress_ = progress;
}

auto FrameExecutor::IssueCompletedRetirementToken(std::uint64_t generation, const char* debugName)
    -> Result<GpuRetirementToken> {
    auto init = RequireInitialized("D3D12 IssueCompletedRetirementToken");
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
    if (!GetLastSubmittedFrontier(generation).IsEmpty())
        return Result<GpuRetirementToken>::Ok({GetLastSubmittedFrontier(generation), frameSerial_});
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
        .frontier = GetLastSubmittedFrontier(generation),
        .frameSerial = frameSerial_,
    });
}

auto FrameExecutor::BeginInternalCopyCommandList(const char* operation)
    -> Result<InternalCopyCommandList> {
    DUCT_TRY(RequireInitialized("D3D12 BeginInternalCopyCommandList"));

    InternalCopyCommandList command{};
    HRESULT result = device_->CreateCommandAllocator(
        D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(command.allocator.GetAddressOf()));
    if (FAILED(result)) {
        return Result<InternalCopyCommandList>::Err(MakeError(
            *deviceLostTracker_, "ID3D12Device::CreateCommandAllocator(copy)", result, device_));
    }

    result = device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, command.allocator.Get(),
                                        nullptr, IID_PPV_ARGS(command.commandList.GetAddressOf()));
    if (FAILED(result)) {
        return Result<InternalCopyCommandList>::Err(MakeError(
            *deviceLostTracker_, "ID3D12Device::CreateCommandList(copy)", result, device_));
    }

    if (enableDebugLabels_) {
        std::string debugName = "Duct D3D12 internal copy command list: ";
        debugName += operation != nullptr ? operation : "unknown";
        SetObjectName(*command.commandList.Get(), debugName.c_str(), true);
    }
    return Result<InternalCopyCommandList>::Ok(std::move(command));
}

auto FrameExecutor::SubmitAndWaitInternalCopy(InternalCopyCommandList& command,
                                              const char* operation, std::uint64_t* waitNanoseconds)
    -> Result<void> {
    auto init = RequireInitialized("D3D12 SubmitAndWaitInternalCopy");
    if (init.IsErr()) {
        return init;
    }

    HRESULT result = command.commandList->Close();
    if (FAILED(result)) {
        return Result<void>::Err(MakeError(
            *deviceLostTracker_, "ID3D12GraphicsCommandList::Close(copy)", result, device_));
    }

    ID3D12CommandList* commandLists[] = {command.commandList.Get()};
    commandQueue_->ExecuteCommandLists(1, commandLists);

    auto signalResult = SignalFence("ID3D12CommandQueue::Signal(copy)");
    if (signalResult.IsErr()) {
        return Result<void>::Err(RecordSubmittedFenceSignalFailure(
            *deviceLostTracker_, std::move(signalResult).TakeError(),
            [this]() { return WaitForGpu(); }));
    }
    const std::uint64_t submittedFence = signalResult.Unwrap();
    lastSubmittedGpuProgress_ = GpuProgressValue{submittedFence};

    std::string waitOperation = "ID3D12Fence::SetEventOnCompletion(";
    waitOperation += operation != nullptr ? operation : "copy";
    waitOperation += ")";
    auto waitResult = WaitForFenceValue(submittedFence, waitOperation.c_str(), waitNanoseconds);
    if (waitResult.IsErr()) {
        if (waitNanoseconds != nullptr && !deviceLostTracker_->IsDeviceLost()) {
            return Result<void>::Err(MakeUntrackableSubmissionError(
                *deviceLostTracker_, "D3D12 could not prove blocking upload retirement",
                std::move(waitResult).TakeError(), [this]() { return WaitForGpu(); }));
        }
        return waitResult;
    }
    completedGpuProgress_ = GpuProgressValue{submittedFence};
    return Result<void>::Ok();
}

auto FrameExecutor::RecreateClosedCommandList(ID3D12CommandAllocator& commandAllocator)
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
        return Result<void>::Err(MakeError(*deviceLostTracker_, "ID3D12Device::CreateCommandList",
                                           result, device_, ErrorCode::BackendFailure));
    }

    SetObjectName(*commandList_.Get(), "Duct D3D12 graphics command list", enableDebugLabels_);

    result = commandList_->Close();
    if (FAILED(result)) {
        commandList_.Reset();
        return Result<void>::Err(MakeError(*deviceLostTracker_,
                                           "ID3D12GraphicsCommandList::Close(recreate)", result,
                                           device_, ErrorCode::BackendFailure));
    }

    return Result<void>::Ok();
}

auto FrameExecutor::RequireInitialized(const char* operation) const -> Result<void> {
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
