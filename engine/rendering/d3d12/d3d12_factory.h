#pragma once

#include "engine/rendering/rhi/rhi_device.h"

namespace duct::rhi {

[[nodiscard]] auto CreateD3D12Device(const RHIConfig& config, const AdapterInfo& adapter,
                                     const platform::Window& window)
    -> Result<RHIDeviceCreateResult>;

[[nodiscard]] auto EnumerateD3D12Adapters(const RHIConfig& config)
    -> Result<std::vector<AdapterInfo>>;

[[nodiscard]] auto D3D12AdapterSupportsPresentation(const AdapterInfo& adapter,
                                                    const platform::Window& window) -> Result<bool>;

} // namespace duct::rhi
