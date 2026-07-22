#include "d3d12_factory.h"

#include "d3d12_adapter.h"
#include "d3d12_device.h"
#include "d3d12_window.h"

#include <memory>
#include <string>
#include <vector>

namespace duct::rhi {

auto CreateD3D12Device(const RHIConfig& config, const AdapterInfo& adapter,
                       const platform::Window& window) -> Result<RHIDeviceCreateResult> {
    // Reject an invalid platform target before allocating a native device, descriptor heaps, or
    // frame resources. The canonical factory owns this public input boundary even when the caller
    // has already selected an adapter.
    auto hwndResult = d3d12::GetWin32Hwnd(window);
    if (hwndResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(hwndResult).TakeError());
    }

    auto deviceResult = d3d12::D3D12Device::Create(config, adapter, window);
    if (deviceResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(deviceResult).TakeError());
    }
    return Result<RHIDeviceCreateResult>::Ok(std::move(deviceResult).Unwrap());
}

auto EnumerateD3D12Adapters(const RHIConfig& config) -> Result<std::vector<AdapterInfo>> {
    return d3d12::EnumerateAdapterInfos(config);
}

auto D3D12AdapterSupportsPresentation(const AdapterInfo& adapter, const platform::Window& window)
    -> Result<bool> {
    auto hwndResult = d3d12::GetWin32Hwnd(window);
    if (hwndResult.IsErr()) {
        return Result<bool>::Err(std::move(hwndResult).TakeError());
    }
    return d3d12::AdapterSupportsPresentation(adapter);
}

} // namespace duct::rhi
