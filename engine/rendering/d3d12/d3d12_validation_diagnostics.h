#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"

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
#include <dxgi1_6.h>
#include <dxgidebug.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <memory>
#include <optional>
#include <string_view>

namespace duct::rhi::d3d12 {

// D3D12 debug-layer, DRED, and DXGI diagnostics are process-global and must be fixed before the
// first native adapter/device probe. Repeating the same policy is idempotent; changing it after
// bootstrap fails closed.
[[nodiscard]] constexpr auto RequestsGpuBasedValidation(ValidationPolicy policy,
                                                        bool requested) noexcept -> bool {
    return policy != ValidationPolicy::Disabled && requested;
}

[[nodiscard]] auto ConfigurePreDeviceDiagnostics(const Config& config) -> Result<void>;
[[nodiscard]] auto CreateDxgiFactory() -> Result<Microsoft::WRL::ComPtr<IDXGIFactory6>>;

[[nodiscard]] auto ToRhiValidationSeverity(D3D12_MESSAGE_SEVERITY severity) noexcept
    -> std::optional<ValidationMessageSeverity>;
[[nodiscard]] auto ToRhiValidationSeverity(DXGI_INFO_QUEUE_MESSAGE_SEVERITY severity) noexcept
    -> std::optional<ValidationMessageSeverity>;

// Per-device evidence owner. The process-global bootstrap activates facilities before native
// probes; this session attributes one device workload and serializes DXGI queue ownership so a
// strict report cannot consume another device's messages.
class ValidationDiagnosticsSession final {
  public:
    [[nodiscard]] static auto Create(const Config& config) -> Result<ValidationDiagnosticsSession>;

    ValidationDiagnosticsSession(ValidationDiagnosticsSession&& other) noexcept;
    auto operator=(ValidationDiagnosticsSession&& other) noexcept -> ValidationDiagnosticsSession&;

    ValidationDiagnosticsSession(const ValidationDiagnosticsSession&) = delete;
    auto operator=(const ValidationDiagnosticsSession&) -> ValidationDiagnosticsSession& = delete;

    ~ValidationDiagnosticsSession();

    [[nodiscard]] auto GetHandle() const noexcept -> ValidationDiagnosticsHandle;

    [[nodiscard]] auto ActivateDxgiMessageCollection() -> Result<void>;
    [[nodiscard]] auto AttachDevice(ID3D12Device& device) -> Result<void>;
    void RecordInfrastructureFailure(std::string_view message) noexcept;
    void DrainAndReleaseDeviceMessages() noexcept;
    void FinalizeAfterDeviceTeardown() noexcept;

  private:
    struct Impl;
    explicit ValidationDiagnosticsSession(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace duct::rhi::d3d12
