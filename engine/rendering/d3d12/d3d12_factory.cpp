#include "d3d12_factory.h"

#include "d3d12_adapter.h"

#include <memory>
#include <string>
#include <vector>

namespace duct::rhi {

auto CreateD3D12Device(const RHIConfig& config, const AdapterInfo& adapter,
                       const platform::Window& window) -> Result<std::unique_ptr<RHIDevice>> {
    (void)config;
    (void)window;

    auto adapterResult = d3d12::ValidateSelectedAdapter(adapter);
    if (adapterResult.IsErr()) {
        return Result<std::unique_ptr<RHIDevice>>::Err(
            adapterResult.GetError(), std::string(adapterResult.GetMessage()));
    }

    return Result<std::unique_ptr<RHIDevice>>::Err(
        ErrorCode::InvalidData,
        "D3D12 backend is not present-ready in this build; clear-present gate B8 is not "
        "implemented");
}

auto EnumerateD3D12Adapters() -> Result<std::vector<AdapterInfo>> {
    return d3d12::EnumerateAdapterInfos();
}

auto D3D12AdapterSupportsPresentation(const AdapterInfo& adapter,
                                      const platform::Window& window) -> Result<bool> {
    (void)window;
    return d3d12::AdapterSupportsPresentation(adapter);
}

} // namespace duct::rhi
