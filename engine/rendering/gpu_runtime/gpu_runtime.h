#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_device.h"

namespace duct::gpu_runtime {

struct GpuRuntimeCreateDesc {
    rhi::RHIDevice* device = nullptr;
    const char* debugName = nullptr;
};

class GpuRuntime {
  public:
    [[nodiscard]] static auto Create(const GpuRuntimeCreateDesc& desc) -> Result<GpuRuntime>;

    [[nodiscard]] auto GetDevice() const noexcept -> rhi::RHIDevice&;
    [[nodiscard]] auto DebugName() const noexcept -> const char*;

  private:
    explicit GpuRuntime(const GpuRuntimeCreateDesc& desc) noexcept;

    rhi::RHIDevice* device_ = nullptr;
    const char* debugName_ = nullptr;
};

} // namespace duct::gpu_runtime
