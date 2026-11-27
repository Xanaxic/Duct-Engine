#include "engine/rendering/vulkan/vk_command_list.h"
#include "engine/rendering/vulkan/vk_device_internal.h"

#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <array>
#include <limits>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace duct::rhi::vulkan {

auto Device::Impl::InitializeTimestampClock() -> Result<void> {
    if (!timestampClockCalibration_)
        return Result<void>::Ok();
    const auto domainsFunction =
        reinterpret_cast<PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsEXT>(vkGetInstanceProcAddr(
            instance_.Get(), "vkGetPhysicalDeviceCalibrateableTimeDomainsEXT"));
    calibratedTimestamps_ = reinterpret_cast<PFN_vkGetCalibratedTimestampsEXT>(
        vkGetDeviceProcAddr(device_, "vkGetCalibratedTimestampsEXT"));
    if (domainsFunction == nullptr || calibratedTimestamps_ == nullptr) {
        return Result<void>::Err(ErrorCode::BackendFailure,
                                 "Enabled calibrated timestamp entry points are missing",
                                 ErrorSubsystem::Rendering);
    }
    std::uint32_t count = 0;
    auto result = domainsFunction(physicalDevice_, &count, nullptr);
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkGetPhysicalDeviceCalibrateableTimeDomainsEXT", result);
        return Result<void>::Err(
            MakeVkError("vkGetPhysicalDeviceCalibrateableTimeDomainsEXT", result));
    }
    std::vector<VkTimeDomainEXT> domains(count);
    result = domainsFunction(physicalDevice_, &count, domains.data());
    if (result != VK_SUCCESS) {
        RecordVkFailure("vkGetPhysicalDeviceCalibrateableTimeDomainsEXT", result);
        return Result<void>::Err(
            MakeVkError("vkGetPhysicalDeviceCalibrateableTimeDomainsEXT", result));
    }
#ifdef _WIN32
    constexpr auto kCpuDomain = VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_EXT;
#else
    constexpr auto kCpuDomain = VK_TIME_DOMAIN_CLOCK_MONOTONIC_EXT;
#endif
    if (std::find(domains.begin(), domains.end(), kCpuDomain) != domains.end())
        timestampHostDomain_ = kCpuDomain;
    return Result<void>::Ok();
}

auto Device::ReadTimestampClock() -> Result<TimestampClock> {
    if (!impl_ || impl_->device_ == VK_NULL_HANDLE) {
        return Result<TimestampClock>::Err(ErrorCode::NotInitialized,
                                           "Vulkan device is not initialized",
                                           ErrorSubsystem::Rendering);
    }
    if (IsDeviceLost()) {
        return Result<TimestampClock>::Err(ErrorCode::DeviceLost,
                                           impl_->DeviceLostMessage("ReadTimestampClock"),
                                           ErrorSubsystem::Rendering);
    }
    if (!impl_->timestampClockCalibration_) {
        return Result<TimestampClock>::Err(ErrorCode::InvalidData,
                                           "Native calibrated timestamps are unavailable",
                                           ErrorSubsystem::Rendering);
    }
    if (!impl_->timestampHostDomain_) {
        return Result<TimestampClock>::Err(ErrorCode::InvalidData,
                                           "Calibrated timestamps have no supported host clock",
                                           ErrorSubsystem::Rendering);
    }
    std::array<VkCalibratedTimestampInfoEXT, 2> info{};
    for (auto& item : info) {
        item.sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_EXT;
    }
    info[0].timeDomain = VK_TIME_DOMAIN_DEVICE_EXT;
    info[1].timeDomain = *impl_->timestampHostDomain_;
    std::array<std::uint64_t, 2> values;
    std::uint64_t deviation = 0;
    const auto result =
        impl_->calibratedTimestamps_(impl_->device_, 2, info.data(), values.data(), &deviation);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkGetCalibratedTimestampsEXT", result);
        return Result<TimestampClock>::Err(MakeVkError("vkGetCalibratedTimestampsEXT", result));
    }
    std::uint64_t cpuNs = values[1];
#ifdef _WIN32
    LARGE_INTEGER frequency;
    if (!QueryPerformanceFrequency(&frequency)) {
        return Result<TimestampClock>::Err(Error(
            ErrorCode::PlatformFailure, "QueryPerformanceFrequency failed",
            ErrorSubsystem::Platform,
            NativeErrorCode{NativeErrorDomain::Win32, static_cast<std::int64_t>(GetLastError())}));
    }
    cpuNs = static_cast<std::uint64_t>(static_cast<double>(values[1]) * 1.0e9 /
                                       static_cast<double>(frequency.QuadPart));
#endif
    return Result<TimestampClock>::Ok(
        {.gpuTicks =
             TimestampDeltaTicks(0, values[0], impl_->featureProfile_.limits.timestampValidBits),
         .cpuNs = cpuNs});
}

auto Device::Impl::GetTimestampPool(TimestampQueryPoolHandle handle, std::uint32_t first,
                                    std::uint32_t count) -> Result<VkQueryPool> {
    if (deviceLostObservers_.HasDeviceLost()) {
        return Result<VkQueryPool>::Err(ErrorCode::DeviceLost, DeviceLostMessage("timestamp query"),
                                        ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid() || handle.index >= timestampPools_.size()) {
        return Result<VkQueryPool>::Err(ErrorCode::InvalidData, "Invalid timestamp pool handle",
                                        ErrorSubsystem::Rendering);
    }
    const auto& record = timestampPools_[handle.index];
    if (record.pool == VK_NULL_HANDLE || record.generation != handle.generation || count == 0 ||
        first > record.count || count > record.count - first) {
        return Result<VkQueryPool>::Err(ErrorCode::InvalidData,
                                        "Invalid timestamp pool generation or query range",
                                        ErrorSubsystem::Rendering);
    }
    return Result<VkQueryPool>::Ok(record.pool);
}

auto Device::CreateTimestampQueryPool(const TimestampQueryPoolDesc& desc)
    -> Result<TimestampQueryPoolHandle> {
    if (!impl_) {
        return Result<TimestampQueryPoolHandle>::Err(ErrorCode::NotInitialized,
                                                     "Vulkan device is not initialized",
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
    VkQueryPoolCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = desc.count;
    const auto result = vkCreateQueryPool(impl_->device_, &info, nullptr, &record.pool);
    if (result != VK_SUCCESS) {
        impl_->RecordVkFailure("vkCreateQueryPool", result);
        return Result<TimestampQueryPoolHandle>::Err(MakeVkError("vkCreateQueryPool", result));
    }
    for (std::uint32_t index = 0; index < impl_->timestampPools_.size(); ++index) {
        auto& old = impl_->timestampPools_[index];
        if (old.pool == VK_NULL_HANDLE) {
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
    if (record.generation != handle.generation || record.pool == VK_NULL_HANDLE) {
        return;
    }
    vkDestroyQueryPool(impl_->device_, record.pool, nullptr);
    record.pool = VK_NULL_HANDLE;
    record.recordedSerials.clear();
    record.progress.clear();
    ++record.generation;
}

auto Device::ReadTimestamps(TimestampQueryPoolHandle handle, std::uint32_t first,
                            std::uint32_t count, std::span<std::uint64_t> out) -> Result<bool> {
    if (!impl_) {
        return Result<bool>::Err(ErrorCode::NotInitialized, "Vulkan device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto native, impl_->GetTimestampPool(handle, first, count));
    if (out.size() < count) {
        return Result<bool>::Err(ErrorCode::InvalidData, "Timestamp output span is too small",
                                 ErrorSubsystem::Rendering);
    }
    const auto& record = impl_->timestampPools_[handle.index];
    for (std::uint32_t index = first; index < first + count; ++index) {
        if (!record.progress[index].IsValid() || !IsGpuProgressRetired(record.progress[index])) {
            return Result<bool>::Ok(false);
        }
    }
    // Availability travels beside every 64-bit counter; never request WAIT_BIT.
    std::vector<std::array<std::uint64_t, 2>> values(count);
    const auto result = vkGetQueryPoolResults(
        impl_->device_, native, first, count, values.size() * sizeof(values.front()), values.data(),
        sizeof(values.front()), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    if (result != VK_SUCCESS && result != VK_NOT_READY) {
        impl_->RecordVkFailure("vkGetQueryPoolResults", result);
        return Result<bool>::Err(MakeVkError("vkGetQueryPoolResults", result));
    }
    for (const auto& value : values) {
        if (value[1] == 0) {
            return Result<bool>::Ok(false);
        }
    }
    const auto bits = impl_->featureProfile_.limits.timestampValidBits;
    const auto mask =
        bits == 64 ? std::numeric_limits<std::uint64_t>::max() : (std::uint64_t{1} << bits) - 1;
    for (std::uint32_t index = 0; index < count; ++index) {
        out[index] = values[index][0] & mask;
    }
    return Result<bool>::Ok(true);
}

auto CommandList::ResetTimestamps(TimestampQueryPoolHandle pool, std::uint32_t first,
                                  std::uint32_t count) -> Result<void> {
    if (!isRecording_ || isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Timestamp reset requires recording outside rendering",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto native, device_.impl_->GetTimestampPool(pool, first, count));
    auto& record = device_.impl_->timestampPools_[pool.index];
    for (std::uint32_t index = first; index < first + count; ++index) {
        record.recordedSerials[index] = 0;
        record.progress[index] = {};
    }
    vkCmdResetQueryPool(commandBuffer_, native, first, count);
    return Result<void>::Ok();
}

auto CommandList::WriteTimestamp(TimestampQueryPoolHandle pool, std::uint32_t index)
    -> Result<void> {
    if (!isRecording_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Timestamp write requires recording",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto native, device_.impl_->GetTimestampPool(pool, index, 1));
    DUCT_TRY_ASSIGN(auto frame, device_.impl_->frameExecutor_.GetFrameResourceContext());
    device_.impl_->timestampPools_[pool.index].recordedSerials[index] = frame.frameSerial;
    vkCmdWriteTimestamp2(commandBuffer_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, native, index);
    return Result<void>::Ok();
}

auto CommandList::ResolveTimestamps(TimestampQueryPoolHandle pool, std::uint32_t first,
                                    std::uint32_t count) -> Result<void> {
    if (!isRecording_ || isInRendering_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Timestamp resolve requires recording outside rendering",
                                 ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto native, device_.impl_->GetTimestampPool(pool, first, count));
    (void)native;
    // Vulkan host reads retrieve the query pool directly; no resolve command is needed.
    return Result<void>::Ok();
}

} // namespace duct::rhi::vulkan
