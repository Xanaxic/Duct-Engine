#pragma once

#include "engine/rendering/rhi/rhi_device.h"

namespace duct::rhi {

[[nodiscard]] auto CreateVulkanDevice(const RHIConfig& config, const AdapterInfo& adapter,
                                      const platform::Window& window)
    -> Result<RHIDeviceCreateResult>;

[[nodiscard]] auto EnumerateVulkanAdapters() -> Result<std::vector<AdapterInfo>>;

[[nodiscard]] auto VulkanAdapterSupportsPresentation(const AdapterInfo& adapter,
                                                     const platform::Window& window)
    -> Result<bool>;

} // namespace duct::rhi
