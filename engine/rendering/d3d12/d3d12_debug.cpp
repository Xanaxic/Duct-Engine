#include "d3d12_debug.h"

#include "d3d12_device_lost.h"
#include "engine/core/log/log.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <mutex>
#include <optional>
#include <string>

namespace duct::rhi::d3d12 {

namespace {

using Microsoft::WRL::ComPtr;

constexpr UINT64 kD3D12InfoQueueMessageLimit = 1024;

struct D3D12PreDeviceDiagnosticsState {
    std::mutex mutex{};
    std::optional<RHIValidationPolicy> validationPolicy{};
};

[[nodiscard]] auto PreDeviceDiagnosticsState() -> D3D12PreDeviceDiagnosticsState& {
    static D3D12PreDeviceDiagnosticsState state;
    return state;
}

[[nodiscard]] auto ValidationEnabled(const RHIConfig& config) noexcept -> bool {
    return config.validationPolicy != RHIValidationPolicy::Disabled;
}

[[nodiscard]] auto ToWideDebugName(const char* name) -> std::wstring {
    std::wstring wide;
    for (const char* cursor = name; cursor != nullptr && *cursor != '\0'; ++cursor) {
        const unsigned char value = static_cast<unsigned char>(*cursor);
        wide.push_back(value < 0x80 ? static_cast<wchar_t>(value) : L'?');
    }
    return wide;
}

} // namespace

auto EnableD3D12DebugLayer(const RHIConfig& config) -> Result<void> {
    if (!ValidationEnabled(config)) {
        return Result<void>::Ok();
    }

    ComPtr<ID3D12Debug> debug;
    HRESULT result = D3D12GetDebugInterface(IID_PPV_ARGS(debug.GetAddressOf()));
    if (FAILED(result)) {
        return Result<void>::Err(
            MakeD3D12Error("D3D12GetDebugInterface(ID3D12Debug)", result, ErrorCode::InvalidData));
    }

    debug->EnableDebugLayer();

    ComPtr<ID3D12Debug1> debug1;
    result = debug.As(&debug1);
    if (SUCCEEDED(result)) {
        debug1->SetEnableGPUBasedValidation(TRUE);
        DUCT_LOG_INFO(log::Category{"D3D12"}, "D3D12 GPU-based validation enabled");
    } else {
        const std::string error =
            D3D12HResultMessage("ID3D12Debug::QueryInterface(ID3D12Debug1)", result);
        DUCT_LOG_WARN(log::Category{"D3D12"},
                      "D3D12 GPU-based validation unavailable; retaining CPU validation and "
                      "InfoQueue diagnostics: %s",
                      error.c_str());
    }

    DUCT_LOG_INFO(log::Category{"D3D12"},
                  "D3D12 debug layer enabled; validation errors are retained for diagnostics");
    return Result<void>::Ok();
}

auto ConfigureD3D12PreDeviceDiagnostics(const RHIConfig& config) -> Result<void> {
    auto& state = PreDeviceDiagnosticsState();
    std::scoped_lock lock(state.mutex);
    if (state.validationPolicy.has_value()) {
        if (*state.validationPolicy != config.validationPolicy) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "D3D12 process diagnostics policy cannot change after the first device probe",
                ErrorSubsystem::Rendering);
        }
        return Result<void>::Ok();
    }

    auto dred = ConfigureD3D12DredDiagnostics(config);
    if (dred.IsErr()) {
        return dred;
    }
    auto debug = EnableD3D12DebugLayer(config);
    if (debug.IsErr()) {
        return debug;
    }
    state.validationPolicy = config.validationPolicy;
    return Result<void>::Ok();
}

auto ConfigureD3D12DredDiagnostics(const RHIConfig& config) -> Result<void> {
    if (!ValidationEnabled(config)) {
        return Result<void>::Ok();
    }

    ComPtr<ID3D12DeviceRemovedExtendedDataSettings> settings;
    const HRESULT result = D3D12GetDebugInterface(IID_PPV_ARGS(settings.GetAddressOf()));
    if (FAILED(result)) {
        const std::string error = D3D12HResultMessage(
            "D3D12GetDebugInterface(ID3D12DeviceRemovedExtendedDataSettings)", result);
        DUCT_LOG_WARN(log::Category{"D3D12"},
                      "DRED diagnostics unavailable; device-loss reports will omit breadcrumbs "
                      "and page-fault allocations: %s",
                      error.c_str());
        return Result<void>::Ok();
    }

    settings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
    settings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
    DUCT_LOG_INFO(log::Category{"D3D12"},
                  "D3D12 DRED auto-breadcrumbs and page-fault reporting enabled");
    return Result<void>::Ok();
}

auto ConfigureD3D12InfoQueue(ID3D12Device& device, const RHIConfig& config) -> Result<void> {
    if (!ValidationEnabled(config)) {
        return Result<void>::Ok();
    }

    ComPtr<ID3D12InfoQueue> infoQueue;
    HRESULT result = device.QueryInterface(IID_PPV_ARGS(infoQueue.GetAddressOf()));
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error("ID3D12Device::QueryInterface(ID3D12InfoQueue)",
                                                result, ErrorCode::InvalidData));
    }

    result = infoQueue->SetMessageCountLimit(kD3D12InfoQueueMessageLimit);
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error("ID3D12InfoQueue::SetMessageCountLimit", result,
                                                ErrorCode::InvalidData));
    }

    // The queue remains observable, but the engine must not turn a validation message into an
    // unconditional process break. Backend code owns recovery/failure propagation through Result
    // and captures the retained queue on device loss; an attached debugger can still break by its
    // own policy.
    return Result<void>::Ok();
}

void SetD3D12ObjectName(ID3D12Object& object, const char* name, bool enableDebugLabels) noexcept {
    if (!enableDebugLabels || name == nullptr || name[0] == '\0') {
        return;
    }

    const std::wstring wideName = ToWideDebugName(name);
    (void)object.SetName(wideName.c_str());
}

} // namespace duct::rhi::d3d12
