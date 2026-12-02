#pragma once

#include "engine/rendering/rhi/rhi_device.h"

namespace duct::gpu_runtime {

// For resources with no unsettled recording references and no outstanding use of their own.
[[nodiscard]] auto UnusedResourceRetirementToken(rhi::Device& device, const char* debugName)
    -> Result<rhi::GpuRetirementToken>;

} // namespace duct::gpu_runtime
