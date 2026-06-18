#include "d3d12_factory.h"

#include "d3d12_adapter.h"
#include "d3d12_device.h"
#include "d3d12_window.h"

#include <memory>
#include <string>
#include <vector>

namespace duct::rhi {

auto CreateD3D12Device(const RHIConfig& config, const AdapterInfo& adapter,
                       const platform::Window& window) -> Result<std::unique_ptr<RHIDevice>> {
    auto deviceResult = d3d12::D3D12Device::Create(config, adapter, window);
    if (deviceResult.IsErr()) {
        return Result<std::unique_ptr<RHIDevice>>::Err(
            deviceResult.GetError(), std::string(deviceResult.GetMessage()));
    }

    std::unique_ptr<RHIDevice> device = std::move(deviceResult).Unwrap();
    return Result<std::unique_ptr<RHIDevice>>::Ok(std::move(device));
}

auto EnumerateD3D12Adapters() -> Result<std::vector<AdapterInfo>> {
    return d3d12::EnumerateAdapterInfos();
}

auto D3D12AdapterSupportsPresentation(const AdapterInfo& adapter,
                                      const platform::Window& window) -> Result<bool> {
    auto hwndResult = d3d12::GetWin32Hwnd(window);
    if (hwndResult.IsErr()) {
        return Result<bool>::Err(hwndResult.GetError(), std::string(hwndResult.GetMessage()));
    }
    return d3d12::AdapterSupportsPresentation(adapter);
}

} // namespace duct::rhi
