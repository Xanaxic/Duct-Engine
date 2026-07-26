#include "rhi_validation_diagnostics_internal.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace duct::rhi::detail {

namespace {

constexpr std::size_t kMaxValidationMessageBytes = 4096;

} // namespace

RhiValidationDiagnosticsCollector::RhiValidationDiagnosticsCollector(Backend backend,
                                                                     RHIValidationPolicy policy,
                                                                     std::size_t messageCapacity)
    : messageCapacity_(messageCapacity) {
    report_.backend = backend;
    report_.requestedPolicy = policy;
    report_.messages.reserve(messageCapacity_);
}

auto RhiValidationDiagnosticsCollector::CaptureReport() const -> RhiValidationDiagnosticsReport {
    std::scoped_lock lock(mutex_);
    return report_;
}

void RhiValidationDiagnosticsCollector::SetFacilityActive(RhiValidationFacility facility) {
    std::scoped_lock lock(mutex_);
    if (report_.finalized) {
        return;
    }
    const auto found =
        std::find(report_.activeFacilities.begin(), report_.activeFacilities.end(), facility);
    if (found == report_.activeFacilities.end()) {
        report_.activeFacilities.push_back(facility);
    }
}

void RhiValidationDiagnosticsCollector::RecordMessage(RhiValidationMessageSeverity severity,
                                                      std::string_view message) noexcept {
    try {
        std::scoped_lock lock(mutex_);
        if (report_.finalized) {
            ++report_.droppedMessageCount;
            report_.overflowed = true;
            return;
        }

        switch (severity) {
        case RhiValidationMessageSeverity::Warning:
            ++report_.warningCount;
            break;
        case RhiValidationMessageSeverity::Error:
            ++report_.errorCount;
            break;
        case RhiValidationMessageSeverity::Corruption:
            ++report_.corruptionCount;
            break;
        }

        if (report_.messages.size() >= messageCapacity_) {
            ++report_.droppedMessageCount;
            report_.overflowed = true;
            return;
        }

        const std::size_t storedSize = std::min(message.size(), kMaxValidationMessageBytes);
        report_.messages.push_back(RhiValidationMessage{
            .severity = severity,
            .message = std::string(message.substr(0, storedSize)),
            .truncated = storedSize != message.size(),
        });
    } catch (...) {
        // Vulkan callbacks must never propagate exceptions through the C ABI. If storage failed,
        // retain the evidence-loss fact so a strict consumer cannot report a clean workload.
        try {
            std::scoped_lock lock(mutex_);
            ++report_.droppedMessageCount;
            report_.overflowed = true;
        } catch (...) {
        }
    }
}

void RhiValidationDiagnosticsCollector::RecordDroppedMessages(std::uint64_t count) noexcept {
    if (count == 0) {
        return;
    }
    try {
        std::scoped_lock lock(mutex_);
        const std::uint64_t remaining =
            std::numeric_limits<std::uint64_t>::max() - report_.droppedMessageCount;
        report_.droppedMessageCount += std::min(count, remaining);
        report_.overflowed = true;
    } catch (...) {
        try {
            std::scoped_lock lock(mutex_);
            report_.droppedMessageCount = std::max<std::uint64_t>(report_.droppedMessageCount, 1);
            report_.overflowed = true;
        } catch (...) {
        }
    }
}

void RhiValidationDiagnosticsCollector::Finalize() noexcept {
    std::scoped_lock lock(mutex_);
    report_.finalized = true;
}

} // namespace duct::rhi::detail
