#pragma once

#include "engine/rendering/rhi/rhi_device.h"

namespace duct::rhi {

[[nodiscard]] auto CreateD3D12Device(const RHIConfig& config, const AdapterInfo& adapter,
                                     const platform::Window& window)
    -> Result<std::unique_ptr<RHIDevice>>;

[[nodiscard]] auto EnumerateD3D12Adapters() -> Result<std::vector<AdapterInfo>>;

[[nodiscard]] auto D3D12AdapterSupportsPresentation(const AdapterInfo& adapter,
                                                    const platform::Window& window)
    -> Result<bool>;

} // namespace duct::rhi
