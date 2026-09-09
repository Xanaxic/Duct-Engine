#pragma once

#include "rhi_gpu_diagnostics.h"

#include <cstddef>
#include <mutex>

namespace duct::rhi::detail {

// Mutable backend-side owner for the public read-only diagnostics contract. Backends retain the
// mutable pointer while Device consumers receive only ValidationDiagnosticsHandle.
class ValidationDiagnosticsCollector final : public ValidationDiagnostics {
  public:
    explicit ValidationDiagnosticsCollector(
        Backend backend, ValidationPolicy policy,
        std::size_t messageCapacity = kDefaultValidationMessageCapacity);

    [[nodiscard]] auto CaptureReport() const -> ValidationDiagnosticsReport override;

    void SetFacilityActive(ValidationFacility facility);
    void RecordMessage(ValidationMessageSeverity severity, std::string_view message) noexcept;
    void RecordDroppedMessages(std::uint64_t count) noexcept;
    void Finalize() noexcept;

  private:
    mutable std::mutex mutex_{};
    ValidationDiagnosticsReport report_{};
    std::size_t messageCapacity_ = 0;
};

} // namespace duct::rhi::detail
