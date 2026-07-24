#pragma once

#include "rhi_config.h"
#include "rhi_resource_desc.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace duct::rhi {

inline constexpr std::size_t kDefaultRhiValidationMessageCapacity = 256;

enum class RhiValidationFacility : std::uint8_t {
    VulkanValidationLayer,
    VulkanDebugUtils,
    VulkanDebugMessenger,
    D3D12DebugLayer,
    D3D12InfoQueue,
    D3D12GpuBasedValidation,
    DxgiDebug,
};

enum class RhiValidationMessageSeverity : std::uint8_t {
    Warning,
    Error,
    Corruption,
};

struct RhiValidationMessage {
    RhiValidationMessageSeverity severity = RhiValidationMessageSeverity::Warning;
    std::string message{};
    bool truncated = false;
};

struct RhiValidationDiagnosticsReport {
    Backend backend = Backend::Vulkan;
    RHIValidationPolicy requestedPolicy = RHIValidationPolicy::Disabled;
    std::vector<RhiValidationFacility> activeFacilities{};
    std::uint64_t warningCount = 0;
    std::uint64_t errorCount = 0;
    std::uint64_t corruptionCount = 0;
    std::uint64_t droppedMessageCount = 0;
    std::vector<RhiValidationMessage> messages{};
    bool overflowed = false;
    bool finalized = false;

    [[nodiscard]] auto HasFacility(RhiValidationFacility facility) const noexcept -> bool {
        return std::find(activeFacilities.begin(), activeFacilities.end(), facility) !=
               activeFacilities.end();
    }

    [[nodiscard]] auto SatisfiesRequestedPolicy() const noexcept -> bool {
        switch (requestedPolicy) {
        case RHIValidationPolicy::Disabled:
            if (backend == Backend::Vulkan) {
                return !HasFacility(RhiValidationFacility::VulkanValidationLayer) &&
                       !HasFacility(RhiValidationFacility::VulkanDebugMessenger);
            }
            return !HasFacility(RhiValidationFacility::D3D12DebugLayer) &&
                   !HasFacility(RhiValidationFacility::D3D12InfoQueue);
        case RHIValidationPolicy::Optional:
            return true;
        case RHIValidationPolicy::Required:
            if (backend == Backend::Vulkan) {
                return HasFacility(RhiValidationFacility::VulkanValidationLayer) &&
                       HasFacility(RhiValidationFacility::VulkanDebugUtils) &&
                       HasFacility(RhiValidationFacility::VulkanDebugMessenger);
            }
            return HasFacility(RhiValidationFacility::D3D12DebugLayer) &&
                   HasFacility(RhiValidationFacility::D3D12InfoQueue) &&
                   HasFacility(RhiValidationFacility::DxgiDebug);
        }
        return false;
    }

    [[nodiscard]] auto IsClean() const noexcept -> bool {
        return finalized && SatisfiesRequestedPolicy() && warningCount == 0 && errorCount == 0 &&
               corruptionCount == 0 && droppedMessageCount == 0 && !overflowed;
    }
};

// Read-only, lifetime-stable diagnostics view. A caller may retain this handle, destroy the
// RHIDevice, and then capture the finalized report that includes backend teardown.
class RhiValidationDiagnostics {
  public:
    virtual ~RhiValidationDiagnostics() = default;
    [[nodiscard]] virtual auto CaptureReport() const -> RhiValidationDiagnosticsReport = 0;
};

using RhiValidationDiagnosticsHandle = std::shared_ptr<const RhiValidationDiagnostics>;

enum class GpuMemoryPressureLevel : std::uint8_t {
    Normal,
    Warning,
    Critical,
    OutOfBudget,
};

enum class GpuDiagnosticSeverity : std::uint8_t {
    Info,
    Warning,
    Error,
};

enum class GpuPressureDiagnosticKind : std::uint8_t {
    Budget,
    Descriptor,
    Upload,
    NonPreferredHeapPlacement,
    Leak,
    LateDestroy,
    EvictionRequest,
    UnsupportedFeature,
    DefragRelocation,
};

struct GpuPressureDiagnostic {
    GpuPressureDiagnosticKind kind = GpuPressureDiagnosticKind::Budget;
    GpuDiagnosticSeverity severity = GpuDiagnosticSeverity::Info;
    GpuMemoryPressureLevel pressureLevel = GpuMemoryPressureLevel::Normal;
    std::string owner{};
    std::string handleKind{};
    std::string debugName{};
    std::string message{};
    std::uint64_t bytes = 0;
    std::uint32_t handleIndex = 0;
    std::uint32_t handleGeneration = 0;
};

struct GpuMemoryBudgetThresholds {
    double warningRatio = 0.80;
    double criticalRatio = 0.90;
};

struct GpuMemoryHeapBudget {
    GpuMemoryDomain domain = GpuMemoryDomain::DeviceLocal;
    GpuMemoryBudgetClass budgetClass = GpuMemoryBudgetClass::Default;
    std::uint64_t usageBytes = 0;
    std::uint64_t budgetBytes = 0;
    GpuMemoryPressureLevel pressureLevel = GpuMemoryPressureLevel::Normal;
    bool budgetSupported = false;
    std::string debugName{};
    std::string diagnostic{};
};

struct GpuMemoryBudgetSnapshot {
    std::uint64_t sampleSerial = 0;
    std::uint64_t totalUsageBytes = 0;
    std::uint64_t totalBudgetBytes = 0;
    GpuMemoryPressureLevel pressureLevel = GpuMemoryPressureLevel::Normal;
    std::vector<GpuMemoryHeapBudget> heaps{};
    std::vector<GpuPressureDiagnostic> diagnostics{};
};

struct RhiLiveResourceRecord {
    std::string owner{};
    std::string handleKind{};
    std::string debugName{};
    std::uint64_t bytes = 0;
    std::uint32_t handleIndex = 0;
    std::uint32_t handleGeneration = 0;
    bool lateDestroy = false;
};

struct RhiResourceLeakReport {
    std::vector<RhiLiveResourceRecord> committedResources{};
    std::vector<RhiLiveResourceRecord> backingResources{};

    [[nodiscard]] auto HasLeaks() const noexcept -> bool {
        return !committedResources.empty() || !backingResources.empty();
    }
};

struct RhiDescriptorHeapUsage {
    std::uint32_t capacity = 0;
    std::uint32_t liveCount = 0;
    std::uint32_t highWaterMark = 0;
    std::uint32_t freeCount = 0;
};

struct RhiDescriptorHeapDiagnostics {
    bool supported = false;
    RhiDescriptorHeapUsage viewDescriptors{};
    RhiDescriptorHeapUsage samplerDescriptors{};
    std::string diagnostic{};
};

struct GpuDefragRelocationRecord {
    RhiBackingBlockHandle oldBackingBlock{};
    RhiBackingBlockHandle newBackingBlock{};
    std::uint64_t oldOffset = 0;
    std::uint64_t newOffset = 0;
    std::uint64_t bytes = 0;
    std::uint32_t oldGeneration = 0;
    std::uint32_t newGeneration = 0;
    bool descriptorRebindRequired = false;
    std::string debugName{};
};

[[nodiscard]] constexpr auto MaxPressure(GpuMemoryPressureLevel lhs,
                                         GpuMemoryPressureLevel rhs) noexcept
    -> GpuMemoryPressureLevel {
    return static_cast<std::uint8_t>(lhs) >= static_cast<std::uint8_t>(rhs) ? lhs : rhs;
}

[[nodiscard]] inline auto
EvaluateGpuMemoryPressure(std::uint64_t usageBytes, std::uint64_t budgetBytes,
                          GpuMemoryBudgetThresholds thresholds = {}) noexcept
    -> GpuMemoryPressureLevel {
    if (budgetBytes == 0) {
        return GpuMemoryPressureLevel::Normal;
    }
    if (usageBytes >= budgetBytes) {
        return GpuMemoryPressureLevel::OutOfBudget;
    }
    const double ratio = static_cast<double>(usageBytes) / static_cast<double>(budgetBytes);
    if (ratio >= thresholds.criticalRatio) {
        return GpuMemoryPressureLevel::Critical;
    }
    if (ratio >= thresholds.warningRatio) {
        return GpuMemoryPressureLevel::Warning;
    }
    return GpuMemoryPressureLevel::Normal;
}

inline void FinalizeBudgetSnapshot(GpuMemoryBudgetSnapshot& snapshot) {
    snapshot.totalUsageBytes = 0;
    snapshot.totalBudgetBytes = 0;
    snapshot.pressureLevel = GpuMemoryPressureLevel::Normal;
    for (auto& heap : snapshot.heaps) {
        if (heap.budgetSupported) {
            if (heap.pressureLevel == GpuMemoryPressureLevel::Normal) {
                heap.pressureLevel = EvaluateGpuMemoryPressure(heap.usageBytes, heap.budgetBytes);
            }
            snapshot.totalUsageBytes += heap.usageBytes;
            snapshot.totalBudgetBytes += heap.budgetBytes;
        }
        snapshot.pressureLevel = MaxPressure(snapshot.pressureLevel, heap.pressureLevel);
    }
    for (const auto& diagnostic : snapshot.diagnostics) {
        snapshot.pressureLevel = MaxPressure(snapshot.pressureLevel, diagnostic.pressureLevel);
    }
}

} // namespace duct::rhi
