#include "engine/rendering/d3d12/d3d12_debug.h"
#include "engine/rendering/d3d12/d3d12_device_internal.h"

#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>

namespace duct::rhi::d3d12 {

auto Device::GetTimestampCapabilities(GpuQueueClass queue) const noexcept -> TimestampCapabilities {
    const auto index = QueueIndex(queue);
    return impl_ && index < kGpuQueueCount ? impl_->timestampCaps_[index] : TimestampCapabilities{};
}

auto Device::ReadTimestampClock(GpuQueueClass queue) -> Result<TimestampClock> {
    if (!impl_ || impl_->commandQueue_ == nullptr) {
        return Result<TimestampClock>::Err(ErrorCode::NotInitialized,
                                           "D3D12 device is not initialized",
                                           ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<TimestampClock>::Err(ErrorCode::DeviceLost,
                                           impl_->DeviceLostMessage("ReadTimestampClock"),
                                           ErrorSubsystem::Rendering);
    }
    if (!GetTimestampCapabilities(queue).calibrationAvailable) {
        return Result<TimestampClock>::Err(ErrorCode::InvalidData,
                                           "No D3D12 timestamp calibration for this queue",
                                           ErrorSubsystem::Rendering);
    }
    auto* native = impl_->frameExecutor_.GetActualQueue(queue);
    UINT64 gpu = 0;
    UINT64 cpu = 0;
    LARGE_INTEGER before;
    LARGE_INTEGER after;
    QueryPerformanceCounter(&before);
    const auto result = native->GetClockCalibration(&gpu, &cpu);
    QueryPerformanceCounter(&after);
    if (result == E_NOTIMPL || result == DXGI_ERROR_UNSUPPORTED) {
        return Result<TimestampClock>::Err(ErrorCode::InvalidData,
                                           "D3D12 queue clock calibration is unavailable",
                                           ErrorSubsystem::Rendering);
    }
    if (FAILED(result)) {
        return Result<TimestampClock>::Err(MakeError(
            impl_->deviceLostTracker_, "GetClockCalibration", result, impl_->device_.Get()));
    }
    LARGE_INTEGER frequency;
    if (!QueryPerformanceFrequency(&frequency)) {
        return Result<TimestampClock>::Err(Error(
            ErrorCode::PlatformFailure, "QueryPerformanceFrequency failed",
            ErrorSubsystem::Platform,
            NativeErrorCode{NativeErrorDomain::Win32, static_cast<std::int64_t>(GetLastError())}));
    }
    const auto period = 1.0e9 / static_cast<double>(frequency.QuadPart);
    const auto distance = [cpu](LARGE_INTEGER counter) {
        const auto tick = static_cast<std::uint64_t>(counter.QuadPart);
        return cpu > tick ? cpu - tick : tick - cpu;
    };
    // D3D12 supplies a correlation, but no error bound. Bracket it in the same QPC domain.
    const auto deviation = (std::max)(distance(before), distance(after));
    return Result<TimestampClock>::Ok(
        {.gpuTicks = gpu,
         .cpuNs = static_cast<std::uint64_t>(static_cast<double>(cpu) * period),
         .deviationNs = static_cast<std::uint64_t>(
             std::ceil((static_cast<double>(deviation) + 1.0) * period))});
}

auto Device::Impl::GetTimestampPool(TimestampQueryPoolHandle handle, std::uint32_t first,
                                    std::uint32_t count)
    -> Result<std::reference_wrapper<TimestampPool>> {
    if (deviceLostTracker_.IsDeviceLost()) {
        return Result<std::reference_wrapper<TimestampPool>>::Err(
            ErrorCode::DeviceLost, DeviceLostMessage("timestamp query"), ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid() || handle.index >= timestampPools_.size()) {
        return Result<std::reference_wrapper<TimestampPool>>::Err(
            ErrorCode::InvalidData, "Invalid timestamp pool handle", ErrorSubsystem::Rendering);
    }
    auto& record = timestampPools_[handle.index];
    if (record.heap == nullptr || record.generation != handle.generation || count == 0 ||
        first > record.count || count > record.count - first) {
        return Result<std::reference_wrapper<TimestampPool>>::Err(
            ErrorCode::InvalidData, "Invalid timestamp pool generation or query range",
            ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<TimestampPool>>::Ok(std::ref(record));
}

auto Device::CreateTimestampQueryPool(const TimestampQueryPoolDesc& desc)
    -> Result<TimestampQueryPoolHandle> {
    if (!impl_) {
        return Result<TimestampQueryPoolHandle>::Err(ErrorCode::NotInitialized,
                                                     "D3D12 device is not initialized",
                                                     ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<TimestampQueryPoolHandle>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("CreateTimestampQueryPool"),
            ErrorSubsystem::Rendering);
    }
    if (!GetTimestampCapabilities(desc.queue).supported || desc.count == 0) {
        return Result<TimestampQueryPoolHandle>::Err(
            ErrorCode::InvalidData, "Timestamp queries are unsupported or pool count is zero",
            ErrorSubsystem::Rendering);
    }
    Impl::TimestampPool record;
    record.count = desc.count;
    record.queue = desc.queue;
    record.resolved.resize(desc.count);
    record.progress.resize(desc.count);
    D3D12_QUERY_HEAP_DESC heapDesc{};
    heapDesc.Type = desc.queue == GpuQueueClass::Copy ? D3D12_QUERY_HEAP_TYPE_COPY_QUEUE_TIMESTAMP
                                                      : D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    heapDesc.Count = desc.count;
    auto result =
        impl_->device_->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(record.heap.GetAddressOf()));
    if (FAILED(result)) {
        return Result<TimestampQueryPoolHandle>::Err(MakeError(
            impl_->deviceLostTracker_, "CreateQueryHeap(timestamp)", result, impl_->device_.Get()));
    }
    D3D12_HEAP_PROPERTIES properties{};
    properties.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buffer{};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width = static_cast<std::uint64_t>(desc.count) * sizeof(std::uint64_t);
    buffer.Height = 1;
    buffer.DepthOrArraySize = 1;
    buffer.MipLevels = 1;
    buffer.SampleDesc.Count = 1;
    buffer.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    result = impl_->device_->CreateCommittedResource(&properties, D3D12_HEAP_FLAG_NONE, &buffer,
                                                     D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                     IID_PPV_ARGS(record.readback.GetAddressOf()));
    if (FAILED(result)) {
        return Result<TimestampQueryPoolHandle>::Err(
            MakeError(impl_->deviceLostTracker_, "CreateCommittedResource(timestamp readback)",
                      result, impl_->device_.Get()));
    }
    D3D12_RANGE readRange{0, static_cast<SIZE_T>(buffer.Width)};
    void* mapped = nullptr;
    result = record.readback->Map(0, &readRange, &mapped);
    if (FAILED(result)) {
        return Result<TimestampQueryPoolHandle>::Err(MakeError(
            impl_->deviceLostTracker_, "Map(timestamp readback)", result, impl_->device_.Get()));
    }
    record.mapped = static_cast<std::uint64_t*>(mapped);
    SetObjectName(*record.heap.Get(), desc.debugName, impl_->enableDebugLabels_);
    SetObjectName(*record.readback.Get(), desc.debugName, impl_->enableDebugLabels_);
    for (std::uint32_t index = 0; index < impl_->timestampPools_.size(); ++index) {
        auto& old = impl_->timestampPools_[index];
        if (old.heap == nullptr) {
            record.generation = old.generation;
            old = std::move(record);
            return Result<TimestampQueryPoolHandle>::Ok({index, old.generation});
        }
    }
    const auto index = static_cast<std::uint32_t>(impl_->timestampPools_.size());
    impl_->timestampPools_.push_back(std::move(record));
    return Result<TimestampQueryPoolHandle>::Ok({index, 1});
}

void Device::DestroyTimestampQueryPool(TimestampQueryPoolHandle handle) noexcept {
    if (!impl_ || !handle.IsValid() || handle.index >= impl_->timestampPools_.size()) {
        return;
    }
    auto& record = impl_->timestampPools_[handle.index];
    if (record.generation != handle.generation || record.heap == nullptr) {
        return;
    }
    const D3D12_RANGE writtenRange{0, 0};
    record.readback->Unmap(0, &writtenRange);
    record.readback.Reset();
    record.heap.Reset();
    record.mapped = nullptr;
    record.progress.clear();
    record.resolved.clear();
    ++record.generation;
}

auto Device::ReadTimestamps(TimestampQueryPoolHandle handle, std::uint32_t first,
                            std::uint32_t count, std::span<std::uint64_t> out) -> Result<bool> {
    if (!impl_) {
        return Result<bool>::Err(ErrorCode::NotInitialized, "D3D12 device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost())
        return Result<bool>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("ReadTimestamps"),
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto reference, impl_->GetTimestampPool(handle, first, count));
    if (out.size() < count) {
        return Result<bool>::Err(ErrorCode::InvalidData, "Timestamp output span is too small",
                                 ErrorSubsystem::Rendering);
    }
    const auto& record = reference.get();
    const auto done = GetCompletedFrontier();
    for (std::uint32_t index = first; index < first + count; ++index) {
        if (!record.resolved[index] || !Completed(done, FrontierAt(record.progress[index]))) {
            return Result<bool>::Ok(false);
        }
    }
    std::copy_n(record.mapped + first, count, out.begin());
    return Result<bool>::Ok(true);
}

auto Device::Impl::CommandList::ResetTimestamps(TimestampQueryPoolHandle pool, std::uint32_t first,
                                                std::uint32_t count) -> Result<void> {
    DUCT_TRY(RequireRecording("ResetTimestamps"));
    if (state_ == State::InRendering) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Timestamp reset requires recording outside rendering",
                                 ErrorSubsystem::Rendering);
    }
    auto& owner = owner_;
    DUCT_TRY_ASSIGN(auto reference, owner.GetTimestampPool(pool, first, count));
    const auto& record = reference.get();
    const auto type = commandList_.GetType();
    const auto channel = type == D3D12_COMMAND_LIST_TYPE_COPY      ? GpuQueueClass::Copy
                         : type == D3D12_COMMAND_LIST_TYPE_COMPUTE ? GpuQueueClass::Compute
                                                                   : GpuQueueClass::Graphics;
    const TimestampQueryRange range{pool, first, count};
    if (record.queue != channel || std::ranges::any_of(timestampRanges_, [&](const auto& existing) {
            return range.Overlaps(existing);
        }))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Timestamp reset needs a fresh range on its owning queue",
                                 ErrorSubsystem::Rendering);
    const auto done = owner_.frameExecutor_.GetCompletedFrontier(owner_.queueDeviceGeneration_);
    for (std::uint32_t index = first; index < first + count; ++index)
        if (!Completed(done, FrontierAt(record.progress[index])))
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "Previous timestamp queue point has not retired",
                                     ErrorSubsystem::Rendering);
    timestampRanges_.push_back(range);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::WriteTimestamp(TimestampQueryPoolHandle pool, std::uint32_t index)
    -> Result<void> {
    DUCT_TRY(RequireRecording("WriteTimestamp"));

    if (std::ranges::none_of(timestampRanges_,
                             [&](const auto& reset) { return reset.Contains(pool, index, 1); }))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Timestamp write requires a reset on the recording list",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto reference, owner_.GetTimestampPool(pool, index, 1));
    commandList_.EndQuery(reference.get().heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, index);
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::ResolveTimestamps(TimestampQueryPoolHandle pool,
                                                  std::uint32_t first, std::uint32_t count)
    -> Result<void> {
    DUCT_TRY(RequireRecording("ResolveTimestamps"));
    if (state_ == State::InRendering) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Timestamp resolve requires recording outside rendering",
                                 ErrorSubsystem::Rendering);
    }
    if (count == 0 || std::ranges::none_of(timestampRanges_, [&](const auto& reset) {
            return !reset.resolved && reset.Contains(pool, first, count);
        }))
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Timestamp resolve requires a reset on the recording list",
                                 ErrorSubsystem::Rendering);
    DUCT_TRY_ASSIGN(auto reference, owner_.GetTimestampPool(pool, first, count));
    const auto& record = reference.get();
    commandList_.ResolveQueryData(record.heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, first, count,
                                  record.readback.Get(),
                                  static_cast<std::uint64_t>(first) * sizeof(std::uint64_t));
    timestampRanges_.push_back({pool, first, count, true});
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::ValidateTimestampSubmission() const -> Result<void> {
    if (timestampRanges_.empty())
        return Result<void>::Ok();
    const auto done = owner_.frameExecutor_.GetCompletedFrontier(owner_.queueDeviceGeneration_);
    for (const auto& range : timestampRanges_) {
        DUCT_TRY_ASSIGN(auto reference,
                        owner_.GetTimestampPool(range.pool, range.first, range.count));
        const auto& record = reference.get();

        for (auto index = range.first; index < range.first + range.count; ++index)
            if (!Completed(done, FrontierAt(record.progress[index])))
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Timestamp range is still in flight at submission",
                                         ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

void Device::Impl::CommandList::CommitTimestampSubmission(QueuePoint point) noexcept {
    for (const auto& range : timestampRanges_) {
        auto& record = owner_.timestampPools_[range.pool.index];
        std::fill_n(record.progress.begin() + range.first, range.count, point);
        std::fill_n(record.resolved.begin() + range.first, range.count, range.resolved ? 1 : 0);
    }
}

} // namespace duct::rhi::d3d12
