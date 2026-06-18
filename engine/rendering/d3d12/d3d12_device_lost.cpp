#include "d3d12_device_lost.h"

#include "engine/core/log/log.h"

#include <cstdio>
#include <utility>

namespace duct::rhi::d3d12 {

auto D3D12HResultMessage(const char* operation, HRESULT result) -> std::string {
    char buffer[176]{};
    std::snprintf(buffer, sizeof(buffer), "%s failed (HRESULT=0x%08X)", operation,
                  static_cast<unsigned int>(static_cast<unsigned long>(result)));
    return std::string(buffer);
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

auto D3D12DeviceLostTracker::RecordIfDeviceRemoved(const char* operation,
                                                   HRESULT operationResult,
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

} // namespace duct::rhi::d3d12
