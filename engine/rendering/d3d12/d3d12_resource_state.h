#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <directx/d3d12.h>

#ifdef GetMessage
#undef GetMessage
#endif

namespace duct::rhi::d3d12 {

[[nodiscard]] auto ResourceStateName(ResourceState state) noexcept -> const char*;

// D3D12 has one resource-state enum, but RHI states still have buffer/texture
// context. Keep the split explicit so texture-only and buffer-only states fail
// early instead of becoming silent COMMON-state fallbacks. Logical Undefined
// maps explicitly to native COMMON: D3D12 requires a concrete creation/before
// state while the RHI uses Undefined as a logical placed-resource creation state
// and as a barrier source for discarded contents.
[[nodiscard]] auto ToD3D12BufferState(ResourceState state) -> Result<D3D12_RESOURCE_STATES>;
[[nodiscard]] auto ToD3D12TextureState(ResourceState state) -> Result<D3D12_RESOURCE_STATES>;
[[nodiscard]] auto ToD3D12AccelerationStructureState(ResourceState state)
    -> Result<D3D12_RESOURCE_STATES>;

} // namespace duct::rhi::d3d12
