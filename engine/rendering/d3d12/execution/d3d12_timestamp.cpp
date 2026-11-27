#include "engine/rendering/d3d12/d3d12_debug.h"
#include "engine/rendering/d3d12/d3d12_device_internal.h"

#include "engine/core/error/result_macros.h"

#include <algorithm>

namespace duct::rhi::d3d12 {

auto Device::ReadTimestampClock() -> Result<TimestampClock> {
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
    UINT64 gpu = 0;
    UINT64 cpu = 0;
    const auto result = impl_->commandQueue_->GetClockCalibration(&gpu, &cpu);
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
    return Result<TimestampClock>::Ok(
        {.gpuTicks = gpu,
         .cpuNs = static_cast<std::uint64_t>(static_cast<double>(cpu) * 1.0e9 /
                                             static_cast<double>(frequency.QuadPart))});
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
    if (!impl_->featureProfile_.limits.timestampQueries || desc.count == 0) {
        return Result<TimestampQueryPoolHandle>::Err(
            ErrorCode::InvalidData, "Timestamp queries are unsupported or pool count is zero",
            ErrorSubsystem::Rendering);
    }
    Impl::TimestampPool record;
    record.count = desc.count;
    record.recordedSerials.resize(desc.count);
    record.progress.resize(desc.count);
    D3D12_QUERY_HEAP_DESC heapDesc{};
    heapDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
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
    record.recordedSerials.clear();
    ++record.generation;
}

auto Device::ReadTimestamps(TimestampQueryPoolHandle handle, std::uint32_t first,
                            std::uint32_t count, std::span<std::uint64_t> out) -> Result<bool> {
    if (!impl_) {
        return Result<bool>::Err(ErrorCode::NotInitialized, "D3D12 device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto reference, impl_->GetTimestampPool(handle, first, count));
    if (out.size() < count) {
        return Result<bool>::Err(ErrorCode::InvalidData, "Timestamp output span is too small",
                                 ErrorSubsystem::Rendering);
    }
    const auto& record = reference.get();
    for (std::uint32_t index = first; index < first + count; ++index) {
        if (!record.progress[index].IsValid() || !IsGpuProgressRetired(record.progress[index])) {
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
    DUCT_TRY_ASSIGN(auto reference, owner_.GetTimestampPool(pool, first, count));
    auto& record = reference.get();
    for (std::uint32_t index = first; index < first + count; ++index) {
        record.recordedSerials[index] = 0;
        record.progress[index] = {};
    }
    // D3D12 timestamp queries have no reset command; EndQuery overwrites each slot.
    return Result<void>::Ok();
}

auto Device::Impl::CommandList::WriteTimestamp(TimestampQueryPoolHandle pool, std::uint32_t index)
    -> Result<void> {
    DUCT_TRY(RequireRecording("WriteTimestamp"));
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
    DUCT_TRY_ASSIGN(auto reference, owner_.GetTimestampPool(pool, first, count));
    auto& record = reference.get();
    commandList_.ResolveQueryData(record.heap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, first, count,
                                  record.readback.Get(),
                                  static_cast<std::uint64_t>(first) * sizeof(std::uint64_t));
    for (std::uint32_t index = first; index < first + count; ++index) {
        record.recordedSerials[index] = frameSerial_;
    }
    return Result<void>::Ok();
}

} // namespace duct::rhi::d3d12
