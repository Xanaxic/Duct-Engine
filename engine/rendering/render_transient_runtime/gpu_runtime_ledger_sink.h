#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <cstdint>

namespace duct::render_transient_runtime {

// Backend-neutral sink that the physicalize step uses to record and release transient placed
// allocations in the GPU runtime ledger. Keeping this behind an interface in render_transient_runtime
// means duct_frame_graph never has to include gpu_runtime.h or know the concrete GpuRuntime type.
//
// Lifetime: the implementing adapter must outlive every TransientResourcePool that holds a
// reference to it. Callers must not call Release after the underlying GpuRuntime has been
// destroyed.
class ITransientLedgerSink {
  public:
    virtual ~ITransientLedgerSink() = default;

    // Record a placed transient allocation in the ledger. Returns the ledger handle the pool
    // stores for later release. Reusing a pool slot re-issues Track on the same underlying
    // backing/placed resources — the pool guarantees the prior frame's Release for that slot
    // has already been called before re-tracking.
    [[nodiscard]] virtual auto Track(const gpu_runtime::GpuAllocationDesc& desc)
        -> Result<gpu_runtime::GpuAllocationHandle> = 0;

    // Release a previously tracked allocation. The retirement token is supplied by the physicalize
    // caller from the submit path; when the token retires, the ledger may purge the record.
    [[nodiscard]] virtual auto Release(gpu_runtime::GpuAllocationHandle handle,
                                       rhi::GpuRetirementToken token) -> Result<void> = 0;
};

// Concrete adapter that forwards to a real gpu_runtime::GpuRuntime. The GpuRuntime reference must
// outlive this adapter. Constructed by the product layer (ForwardRenderPipelineInstance) and
// handed to the TransientResourcePool / Physicalize step.
class GpuRuntimeLedgerSink final : public ITransientLedgerSink {
  public:
    explicit GpuRuntimeLedgerSink(gpu_runtime::GpuRuntime& runtime) noexcept;

    [[nodiscard]] auto Track(const gpu_runtime::GpuAllocationDesc& desc)
        -> Result<gpu_runtime::GpuAllocationHandle> override;
    [[nodiscard]] auto Release(gpu_runtime::GpuAllocationHandle handle,
                               rhi::GpuRetirementToken token) -> Result<void> override;

  private:
    gpu_runtime::GpuRuntime& runtime_;
};

} // namespace duct::render_transient_runtime
