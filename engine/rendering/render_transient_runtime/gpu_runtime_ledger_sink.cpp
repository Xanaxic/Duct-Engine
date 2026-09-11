#include "gpu_runtime_ledger_sink.h"

namespace duct::render_transient_runtime {

GpuRuntimeLedgerSink::GpuRuntimeLedgerSink(gpu_runtime::Runtime& runtime) noexcept
    : runtime_(runtime) {}

auto GpuRuntimeLedgerSink::Track(const gpu_runtime::AllocationDesc& desc)
    -> Result<gpu_runtime::AllocationHandle> {
    return runtime_.TrackAllocation(desc);
}

auto GpuRuntimeLedgerSink::Release(gpu_runtime::AllocationHandle handle,
                                   rhi::GpuRetirementToken token) -> Result<void> {
    return runtime_.ReleaseAllocation(handle, token);
}

} // namespace duct::render_transient_runtime
