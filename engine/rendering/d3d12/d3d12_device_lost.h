#pragma once

#include "engine/rendering/rhi/rhi_device_lost.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <d3d12.h>

#include <functional>
#include <source_location>
#include <string>
#include <string_view>

namespace duct::rhi::d3d12 {

[[nodiscard]] auto D3D12HResultMessage(const char* operation, HRESULT result) -> std::string;
[[nodiscard]] auto IsD3D12DeviceRemovedResult(HRESULT result) noexcept -> bool;
[[nodiscard]] auto FormatD3D12DredAutoBreadcrumbs(const D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT& output)
    -> std::string;
[[nodiscard]] auto FormatD3D12DredPageFault(const D3D12_DRED_PAGE_FAULT_OUTPUT& output)
    -> std::string;
[[nodiscard]] auto CaptureD3D12DredDiagnostics(ID3D12Device& device) -> std::string;

[[nodiscard]] auto MakeD3D12Error(const char* operation, HRESULT operationResult,
                                  ErrorCode fallbackCode = ErrorCode::BackendFailure,
                                  std::source_location location = std::source_location::current())
    -> Error;

[[nodiscard]] auto
MakeD3D12Win32Error(const char* operation, DWORD nativeError,
                    ErrorCode fallbackCode = ErrorCode::PlatformFailure,
                    std::source_location location = std::source_location::current()) -> Error;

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

[[nodiscard]] auto ClassifyD3D12Failure(D3D12DeviceLostTracker& tracker, const char* operation,
                                        HRESULT operationResult, ID3D12Device* device) -> ErrorCode;

[[nodiscard]] auto MakeD3D12Error(D3D12DeviceLostTracker& tracker, const char* operation,
                                  HRESULT operationResult, ID3D12Device* device,
                                  ErrorCode fallbackCode = ErrorCode::BackendFailure,
                                  std::source_location location = std::source_location::current())
    -> Error;

[[nodiscard]] auto HandleD3D12CommandListCloseFailure(
    D3D12DeviceLostTracker& tracker, HRESULT closeResult, ID3D12Device* device,
    const std::function<Result<void>()>& recreateClosedCommandList) -> Result<void>;

[[nodiscard]] auto MakeSubmittedFrameUntrackableError(D3D12DeviceLostTracker& tracker,
                                                      std::string message, Error&& cause) -> Error;

[[nodiscard]] auto RecordSubmittedFrameFenceSignalFailure(D3D12DeviceLostTracker& tracker,
                                                          Error&& signalFailure) -> Error;

} // namespace duct::rhi::d3d12
