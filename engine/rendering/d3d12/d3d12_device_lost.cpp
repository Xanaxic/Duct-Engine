#include "d3d12_device_lost.h"

#include "engine/core/log/log.h"

#include <cstdio>
#include <string_view>
#include <utility>

namespace duct::rhi::d3d12 {

auto D3D12HResultMessage(const char* operation, HRESULT result) -> std::string {
    char buffer[176]{};
    std::snprintf(buffer, sizeof(buffer), "%s failed (HRESULT=0x%08X)", operation,
                  static_cast<unsigned int>(static_cast<unsigned long>(result)));
    return std::string(buffer);
}

auto MakeD3D12Error(const char* operation, HRESULT operationResult, ErrorCode fallbackCode,
                    std::source_location location) -> Error {
    return Error(fallbackCode, D3D12HResultMessage(operation, operationResult),
                 ErrorSubsystem::Rendering,
                 NativeErrorCode{.domain = NativeErrorDomain::HResult,
                                 .value = static_cast<std::int64_t>(operationResult)},
                 location);
}

auto MakeD3D12Win32Error(const char* operation, DWORD nativeError, ErrorCode fallbackCode,
                         std::source_location location) -> Error {
    std::string message = operation != nullptr ? operation : "D3D12 Win32 operation";
    message += " failed (Win32=";
    message += std::to_string(nativeError);
    message += ")";
    return Error(fallbackCode, std::move(message), ErrorSubsystem::Rendering,
                 NativeErrorCode{.domain = NativeErrorDomain::Win32,
                                 .value = static_cast<std::int64_t>(nativeError)},
                 location);
}

auto IsD3D12DeviceRemovedResult(HRESULT result) noexcept -> bool {
    switch (result) {
    case DXGI_ERROR_DEVICE_HUNG:
    case DXGI_ERROR_DEVICE_REMOVED:
    case DXGI_ERROR_DEVICE_RESET:
    case DXGI_ERROR_DRIVER_INTERNAL_ERROR:
        return true;
    default:
        return false;
    }
}

auto D3D12DeviceLostTracker::IsDeviceLost() const noexcept -> bool {
    return observers_.HasDeviceLost();
}

auto D3D12DeviceLostTracker::LostInfo() const noexcept -> const DeviceLostInfo& {
    return observers_.GetDeviceLostInfo();
}

auto D3D12DeviceLostTracker::Register(DeviceLostObserverCallback callback)
    -> Result<DeviceLostObserverId> {
    return observers_.Register(std::move(callback));
}

void D3D12DeviceLostTracker::Unregister(DeviceLostObserverId id) noexcept {
    observers_.Unregister(id);
}

void D3D12DeviceLostTracker::RecordDeviceLost(std::string message) {
    if (observers_.HasDeviceLost()) {
        return;
    }
    DUCT_LOG_ERROR(log::Category{"D3D12"}, "%s", message.c_str());
    observers_.NotifyOnce(DeviceLostInfo{
        .error = ErrorCode::DeviceLost,
        .message = std::move(message),
    });
}

auto D3D12DeviceLostTracker::RecordIfDeviceRemoved(const char* operation, HRESULT operationResult,
                                                   ID3D12Device* device) -> bool {
    if (observers_.HasDeviceLost()) {
        return true;
    }

    HRESULT removedReason = S_OK;
    if (device != nullptr) {
        removedReason = device->GetDeviceRemovedReason();
    }

    if (!IsD3D12DeviceRemovedResult(operationResult) && SUCCEEDED(removedReason)) {
        return false;
    }

    std::string message = D3D12HResultMessage(operation, operationResult);
    if (device != nullptr) {
        message += "; ";
        message += D3D12HResultMessage("ID3D12Device::GetDeviceRemovedReason", removedReason);
    }
    RecordDeviceLost(std::move(message));
    return true;
}

auto ClassifyD3D12Failure(D3D12DeviceLostTracker& tracker, const char* operation,
                          HRESULT operationResult, ID3D12Device* device) -> ErrorCode {
    const bool deviceRemoved = tracker.RecordIfDeviceRemoved(operation, operationResult, device);
    return deviceRemoved ? ErrorCode::DeviceLost : ErrorCode::BackendFailure;
}

auto MakeD3D12Error(D3D12DeviceLostTracker& tracker, const char* operation, HRESULT operationResult,
                    ID3D12Device* device, ErrorCode fallbackCode, std::source_location location)
    -> Error {
    const ErrorCode classified = ClassifyD3D12Failure(tracker, operation, operationResult, device);
    const ErrorCode code = classified == ErrorCode::DeviceLost ? classified : fallbackCode;
    return MakeD3D12Error(operation, operationResult, code, location);
}

auto HandleD3D12CommandListCloseFailure(
    D3D12DeviceLostTracker& tracker, HRESULT closeResult, ID3D12Device* device,
    const std::function<Result<void>()>& recreateClosedCommandList) -> Result<void> {
    Error closeError =
        MakeD3D12Error(tracker, "ID3D12GraphicsCommandList::Close", closeResult, device);
    if (closeError.Code() == ErrorCode::DeviceLost) {
        return Result<void>::Err(std::move(closeError));
    }

    auto recreateResult = recreateClosedCommandList();
    if (recreateResult.IsErr()) {
        return Result<void>::Err(
            std::move(closeError)
                .WithRelated(std::move(recreateResult)
                                 .TakeError()
                                 .WithContext("while recreating the closed D3D12 command list")));
    }

    return Result<void>::Err(std::move(closeError));
}

auto MakeSubmittedFrameUntrackableError(D3D12DeviceLostTracker& tracker, std::string message,
                                        Error&& cause) -> Error {
    tracker.RecordDeviceLost(message);
    return Error(ErrorCode::DeviceLost, std::move(message), duct::ErrorSubsystem::Rendering)
        .WithRelated(std::move(cause));
}

auto RecordSubmittedFrameFenceSignalFailure(D3D12DeviceLostTracker& tracker, Error&& signalFailure)
    -> Error {
    return MakeSubmittedFrameUntrackableError(
        tracker,
        "D3D12 submitted frame fence signal failed after ExecuteCommandLists; frame lifetime "
        "cannot be tracked safely",
        std::move(signalFailure).WithContext("signaling the submitted D3D12 frame fence"));
}

} // namespace duct::rhi::d3d12
