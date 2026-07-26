#pragma once

#include "rhi_gpu_diagnostics.h"

#include <cstddef>
#include <mutex>

namespace duct::rhi::detail {

// Mutable backend-side owner for the public read-only diagnostics contract. Backends retain the
// mutable pointer while RHIDevice consumers receive only RhiValidationDiagnosticsHandle.
class RhiValidationDiagnosticsCollector final : public RhiValidationDiagnostics {
  public:
    explicit RhiValidationDiagnosticsCollector(
        Backend backend, RHIValidationPolicy policy,
        std::size_t messageCapacity = kDefaultRhiValidationMessageCapacity);

    [[nodiscard]] auto CaptureReport() const -> RhiValidationDiagnosticsReport override;

    void SetFacilityActive(RhiValidationFacility facility);
    void RecordMessage(RhiValidationMessageSeverity severity, std::string_view message) noexcept;
    void RecordDroppedMessages(std::uint64_t count) noexcept;
    void Finalize() noexcept;

  private:
    mutable std::mutex mutex_{};
    RhiValidationDiagnosticsReport report_{};
    std::size_t messageCapacity_ = 0;
};

} // namespace duct::rhi::detail
