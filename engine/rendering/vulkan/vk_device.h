#pragma once

#include "../rhi/rhi_device.h"

namespace duct {
namespace rhi {
namespace vulkan {

class VulkanDevice final : public RHIDevice {
public:
    [[nodiscard]] Backend GetBackend() const noexcept override { return Backend::Vulkan; }
};

} // namespace vulkan
} // namespace rhi
} // namespace duct
