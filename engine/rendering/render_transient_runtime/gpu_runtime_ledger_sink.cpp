#include "gpu_runtime_ledger_sink.h"

namespace duct::render_transient_runtime {

GpuRuntimeLedgerSink::GpuRuntimeLedgerSink(gpu_runtime::GpuRuntime& runtime) noexcept
    : runtime_(runtime) {}

auto GpuRuntimeLedgerSink::Track(const gpu_runtime::GpuAllocationDesc& desc)
    -> Result<gpu_runtime::GpuAllocationHandle> {
    return runtime_.TrackAllocation(desc);
}

auto GpuRuntimeLedgerSink::Release(gpu_runtime::GpuAllocationHandle handle,
                                   rhi::GpuRetirementToken token) -> Result<void> {
    return runtime_.ReleaseAllocation(handle, token);
}

} // namespace duct::render_transient_runtime
