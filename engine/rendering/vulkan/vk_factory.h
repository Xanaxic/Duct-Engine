#pragma once

#include "engine/rendering/rhi/rhi_device.h"

namespace duct::rhi {

[[nodiscard]] auto CreateVulkanDevice(const Config& config, const AdapterInfo& adapter,
                                      const platform::Window& window)
    -> Result<DeviceCreateResult>;

[[nodiscard]] auto EnumerateVulkanAdapters() -> Result<std::vector<AdapterInfo>>;

[[nodiscard]] auto VulkanAdapterSupportsPresentation(const AdapterInfo& adapter,
                                                     const platform::Window& window)
    -> Result<bool>;

} // namespace duct::rhi
