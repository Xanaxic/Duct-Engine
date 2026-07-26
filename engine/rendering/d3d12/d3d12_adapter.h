#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_adapter.h"
#include "engine/rendering/rhi/rhi_config.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <dxgi1_6.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <vector>

namespace duct::rhi::d3d12 {

struct ResolvedD3D12Adapter {
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    AdapterInfo info;
};

[[nodiscard]] auto EnumerateAdapterInfos(const RHIConfig& config)
    -> Result<std::vector<AdapterInfo>>;
[[nodiscard]] auto AdapterSupportsPresentation(const AdapterInfo& adapter) -> Result<bool>;
[[nodiscard]] auto ValidateSelectedAdapter(const AdapterInfo& adapter) -> Result<void>;
[[nodiscard]] auto FindAdapterWithInfo(const AdapterInfo& adapter) -> Result<ResolvedD3D12Adapter>;
[[nodiscard]] auto FindAdapter(const AdapterInfo& adapter)
    -> Result<Microsoft::WRL::ComPtr<IDXGIAdapter1>>;

} // namespace duct::rhi::d3d12
