#pragma once

#include "engine/core/error/result.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <cstddef>
#include <span>

namespace duct::rhi::d3d12 {

// Local declaration of the official DXC blob COM interface. Keeping it backend-private avoids a
// public dependency on dxcapi.h or dxcompiler.lib while preserving the real COM lifetime contract.
struct __declspec(uuid("8BA5FB08-5195-40e2-AC58-0D989C3A0102")) IDxcBlob : public IUnknown {
    virtual auto STDMETHODCALLTYPE GetBufferPointer() -> LPVOID = 0;
    virtual auto STDMETHODCALLTYPE GetBufferSize() -> SIZE_T = 0;
};

[[nodiscard]] auto CreateDxcOwnedBlob(std::span<const std::byte> bytecode)
    -> Result<Microsoft::WRL::ComPtr<IDxcBlob>>;

} // namespace duct::rhi::d3d12
