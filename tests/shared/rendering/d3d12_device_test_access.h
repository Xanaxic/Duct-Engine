#pragma once

#include "engine/core/error/result_macros.h"
#include "engine/rendering/d3d12/d3d12_device_internal.h"

namespace duct::rhi::d3d12 {
// Native test controls do not change the public RHI or the product submission path.
struct DeviceTestAccess {
    static auto Recording(const rhi::CommandList& list) noexcept -> const auto& {
        return static_cast<const Device::Impl::CommandList&>(list);
    }
    static auto& DescriptorSlots(Device& device, BindGroupHandle group) {
        return device.impl_->registries_.bindGroups.Lookup(group, "Inspect test descriptor slots")
            .Unwrap()
            .get()
            .descriptors;
    }
    static auto NativeDevice(Device& device) noexcept -> ID3D12Device& {
        return *device.impl_->device_.Get();
    }
    static auto GraphicsQueue(Device& device) noexcept -> ID3D12CommandQueue& {
        return *device.impl_->commandQueue_.Get();
    }
    static auto WorkQueue(Device& device, GpuQueueClass channel) noexcept -> ID3D12CommandQueue& {
        if (channel == GpuQueueClass::Graphics)
            return GraphicsQueue(device);
        return *device.impl_->frameExecutor_.workQueues_[QueueIndex(channel)].queue.Get();
    }
    static auto RootDwordCost(Device& device, PipelineHandle pipelineLayout)
        -> Result<std::uint32_t> {
        DUCT_TRY_ASSIGN(auto layout, device.impl_->registries_.pipelineLayouts.Lookup(
                                         pipelineLayout, "Inspect test pipeline root cost"));
        return Result<std::uint32_t>::Ok(layout.get().rootSignaturePlan.rootDwordCost);
    }
    static void LoseTracking(Device& device) {
        device.impl_->deviceLostTracker_.RecordTrackingFailure(
            "Controlled tracking failure", [&device] { return device.impl_->WaitForGpu(); });
    }
    static auto RemoveNativeDevice(Device& device) -> HRESULT {
        Microsoft::WRL::ComPtr<ID3D12Device5> native;
        const HRESULT query = device.impl_->device_.As(&native);
        if (FAILED(query)) {
            return query;
        }
        native->RemoveDevice();
        return device.impl_->device_->GetDeviceRemovedReason();
    }
};
} // namespace duct::rhi::d3d12
