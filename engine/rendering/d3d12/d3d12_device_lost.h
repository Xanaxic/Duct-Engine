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

#include <directx/d3d12.h>

#include <functional>
#include <source_location>
#include <string>
#include <string_view>

namespace duct::rhi::d3d12 {

[[nodiscard]] auto HResultMessage(const char* operation, HRESULT result) -> std::string;
[[nodiscard]] auto IsDeviceRemovedResult(HRESULT result) noexcept -> bool;
[[nodiscard]] auto FormatDredAutoBreadcrumbs(const D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT& output)
    -> std::string;
[[nodiscard]] auto FormatDredPageFault(const D3D12_DRED_PAGE_FAULT_OUTPUT& output) -> std::string;
[[nodiscard]] auto CaptureDredDiagnostics(ID3D12Device& device) -> std::string;

[[nodiscard]] auto MakeError(const char* operation, HRESULT operationResult,
                             ErrorCode fallbackCode = ErrorCode::BackendFailure,
                             std::source_location location = std::source_location::current())
    -> Error;

[[nodiscard]] auto MakeWin32Error(const char* operation, DWORD nativeError,
                                  ErrorCode fallbackCode = ErrorCode::PlatformFailure,
                                  std::source_location location = std::source_location::current())
    -> Error;

// Backend-private helper that mirrors the public Device device-lost observer seam.
// Future present/fence paths call RecordIfDeviceRemoved after any terminal D3D12/DXGI failure.
class DeviceLostTracker {
  public:
    [[nodiscard]] auto IsDeviceLost() const noexcept -> bool;
    [[nodiscard]] auto LostInfo() const noexcept -> const DeviceLostInfo&;

    [[nodiscard]] auto Register(DeviceLostObserverCallback callback)
        -> Result<DeviceLostObserverId>;
    void Unregister(DeviceLostObserverId id) noexcept;

    void RecordTrackingFailure(std::string message,
                               const std::function<Result<void>()>& drainSubmittedWork);
    [[nodiscard]] auto RecordIfDeviceRemoved(const char* operation, HRESULT operationResult,
                                             ID3D12Device* device) -> bool;

  private:
    void RecordNativeDeviceLoss(std::string message);
    DeviceLostObserverRegistry observers_;
};

[[nodiscard]] auto ClassifyFailure(DeviceLostTracker& tracker, const char* operation,
                                   HRESULT operationResult, ID3D12Device* device) -> ErrorCode;

[[nodiscard]] auto MakeError(DeviceLostTracker& tracker, const char* operation,
                             HRESULT operationResult, ID3D12Device* device,
                             ErrorCode fallbackCode = ErrorCode::BackendFailure,
                             std::source_location location = std::source_location::current())
    -> Error;

[[nodiscard]] auto
HandleCommandListCloseFailure(DeviceLostTracker& tracker, HRESULT closeResult, ID3D12Device* device,
                              const std::function<Result<void>()>& recreateClosedCommandList)
    -> Result<void>;

[[nodiscard]] auto
MakeUntrackableSubmissionError(DeviceLostTracker& tracker, std::string message, Error&& cause,
                               const std::function<Result<void>()>& drainSubmittedWork) -> Error;

[[nodiscard]] auto
RecordSubmittedFenceSignalFailure(DeviceLostTracker& tracker, Error&& signalFailure,
                                  const std::function<Result<void>()>& drainSubmittedWork) -> Error;

} // namespace duct::rhi::d3d12
