#include "engine/rendering/gpu_runtime/gpu_runtime.h"

#include "engine/core/error/error_code.h"

namespace duct::gpu_runtime {

GpuRuntime::GpuRuntime(const GpuRuntimeCreateDesc& desc) noexcept
    : device_(desc.device), debugName_(desc.debugName) {}

auto GpuRuntime::Create(const GpuRuntimeCreateDesc& desc) -> Result<GpuRuntime> {
    if (desc.device == nullptr) {
        return Result<GpuRuntime>::Err(ErrorCode::InvalidData,
                                      "GpuRuntimeCreateDesc: device must not be null");
    }
    return Result<GpuRuntime>::Ok(GpuRuntime(desc));
}

auto GpuRuntime::GetDevice() const noexcept -> rhi::RHIDevice& {
    return *device_;
}

auto GpuRuntime::DebugName() const noexcept -> const char* {
    return debugName_;
}

} // namespace duct::gpu_runtime
