#include <directx/d3d12.h>

#include <cstdint>

// The DirectX 12 Agility loader reads these exports from the final executable before the first
// D3D12 entry point is used. D3D12_SDK_VERSION comes from the directx-headers version pulled by the
// directx12-agility vcpkg dependency, so an SDK upgrade cannot silently leave this export stale.
// Runtime DLLs are deployed by DuctRuntimeDlls.cmake under this executable-relative directory.
extern "C" {

__declspec(dllexport) extern const std::uint32_t D3D12SDKVersion = D3D12_SDK_VERSION;
__declspec(dllexport) extern const char* D3D12SDKPath = ".\\D3D12\\";
}
