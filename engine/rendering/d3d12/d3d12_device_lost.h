#pragma once

#include "engine/rendering/rhi/rhi_device_lost.h"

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

#include <string>
#include <string_view>

namespace duct::rhi::d3d12 {

[[nodiscard]] auto D3D12HResultMessage(const char* operation, HRESULT result) -> std::string;
[[nodiscard]] auto IsD3D12DeviceRemovedResult(HRESULT result) noexcept -> bool;

// Backend-private helper that mirrors the public RHIDevice device-lost observer seam.
// Future present/fence paths call RecordIfDeviceRemoved after any terminal D3D12/DXGI failure.
class D3D12DeviceLostTracker {
  public:
    [[nodiscard]] auto IsDeviceLost() const noexcept -> bool;
    [[nodiscard]] auto LostInfo() const noexcept -> const DeviceLostInfo&;

    [[nodiscard]] auto Register(DeviceLostObserverCallback callback)
        -> Result<DeviceLostObserverId>;
    void Unregister(DeviceLostObserverId id) noexcept;

    void RecordDeviceLost(std::string message);
    [[nodiscard]] auto RecordIfDeviceRemoved(const char* operation, HRESULT operationResult,
                                             ID3D12Device* device) -> bool;

  private:
    DeviceLostObserverRegistry observers_;
};

[[nodiscard]] auto RecordSubmittedFrameFenceSignalFailure(D3D12DeviceLostTracker& tracker,
                                                          std::string_view signalFailureMessage)
    -> Result<void>;

} // namespace duct::rhi::d3d12
