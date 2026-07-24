#pragma once

#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <exception>
#include <sstream>
#include <string>
#include <utility>

namespace duct::tests::rendering {

inline constexpr auto kRequiredGpuValidationPolicy = rhi::RHIValidationPolicy::Required;

[[nodiscard]] inline auto
FormatValidationDiagnosticsReport(const rhi::RhiValidationDiagnosticsReport& report)
    -> std::string {
    std::ostringstream output;
    output << "backend=" << rhi::BackendName(report.backend) << " finalized=" << report.finalized
           << " policy=" << static_cast<unsigned>(report.requestedPolicy)
           << " warnings=" << report.warningCount << " errors=" << report.errorCount
           << " corruption=" << report.corruptionCount << " dropped=" << report.droppedMessageCount
           << " overflow=" << report.overflowed;
    const std::size_t messageCount = std::min<std::size_t>(report.messages.size(), 8);
    for (std::size_t index = 0; index < messageCount; ++index) {
        output << "\n[" << index << "] " << report.messages[index].message;
    }
    if (report.messages.size() > messageCount) {
        output << "\n... " << (report.messages.size() - messageCount)
               << " additional retained messages";
    }
    return output.str();
}

[[nodiscard]] inline auto
HasRequiredValidationFacilities(const rhi::RhiValidationDiagnosticsReport& report,
                                rhi::Backend backend) noexcept -> bool {
    if (backend == rhi::Backend::Vulkan) {
        return report.HasFacility(rhi::RhiValidationFacility::VulkanValidationLayer) &&
               report.HasFacility(rhi::RhiValidationFacility::VulkanDebugUtils) &&
               report.HasFacility(rhi::RhiValidationFacility::VulkanDebugMessenger);
    }
    return report.HasFacility(rhi::RhiValidationFacility::D3D12DebugLayer) &&
           report.HasFacility(rhi::RhiValidationFacility::D3D12InfoQueue) &&
           report.HasFacility(rhi::RhiValidationFacility::DxgiDebug);
}

// GTest-only RAII evidence gate. Declare the guard before the owning device/context so C++
// destroys the device first; the guard then verifies the lifetime-stable finalized report.
class RequiredValidationDiagnosticsGuard final {
  public:
    RequiredValidationDiagnosticsGuard() noexcept = default;

    RequiredValidationDiagnosticsGuard(RequiredValidationDiagnosticsGuard&& other) noexcept
        : diagnostics_(std::move(other.diagnostics_)), backend_(other.backend_),
          armed_(std::exchange(other.armed_, false)) {}

    auto operator=(RequiredValidationDiagnosticsGuard&& other) noexcept
        -> RequiredValidationDiagnosticsGuard& {
        if (this == &other) {
            return *this;
        }
        VerifyFinalized();
        diagnostics_ = std::move(other.diagnostics_);
        backend_ = other.backend_;
        armed_ = std::exchange(other.armed_, false);
        return *this;
    }

    RequiredValidationDiagnosticsGuard(const RequiredValidationDiagnosticsGuard&) = delete;
    auto operator=(const RequiredValidationDiagnosticsGuard&)
        -> RequiredValidationDiagnosticsGuard& = delete;

    ~RequiredValidationDiagnosticsGuard() { VerifyFinalized(); }

    void Arm(rhi::RHIDevice& device, rhi::Backend backend) {
        Arm(device.GetValidationDiagnostics(), backend);
    }

    void Arm(rhi::RhiValidationDiagnosticsHandle diagnostics, rhi::Backend backend) {
        if (armed_) {
            ADD_FAILURE() << "Required validation diagnostics guard was armed twice";
            return;
        }
        diagnostics_ = std::move(diagnostics);
        backend_ = backend;
        armed_ = true;
        if (diagnostics_ == nullptr) {
            ADD_FAILURE() << "Required " << rhi::BackendName(backend)
                          << " validation diagnostics handle is missing";
            return;
        }

        const auto report = diagnostics_->CaptureReport();
        if (report.backend != backend || report.finalized ||
            report.requestedPolicy != rhi::RHIValidationPolicy::Required ||
            !HasRequiredValidationFacilities(report, backend)) {
            ADD_FAILURE() << "Required validation facilities were not active before the workload:\n"
                          << FormatValidationDiagnosticsReport(report);
        }
    }

    void VerifyFinalized() noexcept {
        if (!armed_) {
            return;
        }
        armed_ = false;
        if (diagnostics_ == nullptr) {
            return;
        }

        try {
            const auto report = diagnostics_->CaptureReport();
            auto evidence = WriteCurrentGpuGateEvidenceText(
                "metadata/validation.txt", FormatValidationDiagnosticsReport(report) + "\n");
            if (evidence.IsErr()) {
                ADD_FAILURE() << "Failed to write required validation diagnostics evidence: "
                              << evidence.GetError().Message();
            }
            if (report.backend != backend_ || !report.finalized ||
                report.requestedPolicy != rhi::RHIValidationPolicy::Required ||
                !HasRequiredValidationFacilities(report, backend_) || !report.IsClean()) {
                ADD_FAILURE() << "Required validation diagnostics did not finalize cleanly:\n"
                              << FormatValidationDiagnosticsReport(report);
            }
        } catch (const std::exception& error) {
            ADD_FAILURE() << "Required validation diagnostics report capture threw: "
                          << error.what();
        } catch (...) {
            ADD_FAILURE() << "Required validation diagnostics report capture threw";
        }
        diagnostics_.reset();
    }

  private:
    rhi::RhiValidationDiagnosticsHandle diagnostics_{};
    rhi::Backend backend_ = rhi::Backend::Vulkan;
    bool armed_ = false;
};

} // namespace duct::tests::rendering
