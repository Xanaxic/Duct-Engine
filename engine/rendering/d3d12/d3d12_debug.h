#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_config.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>

#ifdef GetMessage
#undef GetMessage
#endif

namespace duct::rhi::d3d12 {

// D3D12 debug-layer and DRED policy is process-global and must be fixed before the first native
// device probe. Repeating the same policy is idempotent; changing it after bootstrap fails closed.
[[nodiscard]] auto ConfigureD3D12PreDeviceDiagnostics(const RHIConfig& config) -> Result<void>;
[[nodiscard]] auto EnableD3D12DebugLayer(const RHIConfig& config) -> Result<void>;
[[nodiscard]] auto ConfigureD3D12DredDiagnostics(const RHIConfig& config) -> Result<void>;
[[nodiscard]] auto ConfigureD3D12InfoQueue(ID3D12Device& device, const RHIConfig& config)
    -> Result<void>;

void SetD3D12ObjectName(ID3D12Object& object, const char* name, bool enableDebugLabels) noexcept;

} // namespace duct::rhi::d3d12
