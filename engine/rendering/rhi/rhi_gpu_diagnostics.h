#pragma once

#include "rhi_config.h"
#include "rhi_resource_desc.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::rhi {

inline constexpr std::size_t kDefaultValidationMessageCapacity = 256;

enum class ValidationFacility : std::uint8_t {
    VulkanValidationLayer,
    VulkanDebugUtils,
    VulkanDebugMessenger,
    D3D12DebugLayer,
    D3D12InfoQueue,
    D3D12GpuBasedValidation,
    DxgiDebug,
};

enum class ValidationMessageSeverity : std::uint8_t {
    Warning,
    Error,
    Corruption,
};

struct ValidationMessage {
    ValidationMessageSeverity severity = ValidationMessageSeverity::Warning;
    std::string message{};
    bool truncated = false;
};

struct ValidationDiagnosticsReport {
    Backend backend = Backend::Vulkan;
    ValidationPolicy requestedPolicy = ValidationPolicy::Disabled;
    std::vector<ValidationFacility> activeFacilities{};
    std::uint64_t warningCount = 0;
    std::uint64_t errorCount = 0;
    std::uint64_t corruptionCount = 0;
    std::uint64_t droppedMessageCount = 0;
    std::vector<ValidationMessage> messages{};
    bool overflowed = false;
    bool finalized = false;

    [[nodiscard]] auto HasFacility(ValidationFacility facility) const noexcept -> bool {
        return std::find(activeFacilities.begin(), activeFacilities.end(), facility) !=
               activeFacilities.end();
    }

    [[nodiscard]] auto SatisfiesRequestedPolicy() const noexcept -> bool {
        switch (requestedPolicy) {
        case ValidationPolicy::Disabled:
            if (backend == Backend::Vulkan) {
                return !HasFacility(ValidationFacility::VulkanValidationLayer) &&
                       !HasFacility(ValidationFacility::VulkanDebugMessenger);
            }
            return !HasFacility(ValidationFacility::D3D12DebugLayer) &&
                   !HasFacility(ValidationFacility::D3D12InfoQueue);
        case ValidationPolicy::Optional:
            return true;
        case ValidationPolicy::Required:
            if (backend == Backend::Vulkan) {
                return HasFacility(ValidationFacility::VulkanValidationLayer) &&
                       HasFacility(ValidationFacility::VulkanDebugUtils) &&
                       HasFacility(ValidationFacility::VulkanDebugMessenger);
            }
            return HasFacility(ValidationFacility::D3D12DebugLayer) &&
                   HasFacility(ValidationFacility::D3D12InfoQueue) &&
                   HasFacility(ValidationFacility::DxgiDebug);
        }
        return false;
    }

    [[nodiscard]] auto IsClean() const noexcept -> bool {
        return finalized && SatisfiesRequestedPolicy() && warningCount == 0 && errorCount == 0 &&
               corruptionCount == 0 && droppedMessageCount == 0 && !overflowed;
    }
};

// Read-only, lifetime-stable diagnostics view. A caller may retain this handle, destroy the
// Device, and then capture the finalized report that includes backend teardown.
class ValidationDiagnostics {
  public:
    virtual ~ValidationDiagnostics() = default;
    [[nodiscard]] virtual auto CaptureReport() const -> ValidationDiagnosticsReport = 0;
};

using ValidationDiagnosticsHandle = std::shared_ptr<const ValidationDiagnostics>;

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

struct LiveResourceRecord {
    std::string owner{};
    std::string handleKind{};
    std::string debugName{};
    std::uint64_t bytes = 0;
    std::uint32_t handleIndex = 0;
    std::uint32_t handleGeneration = 0;
    bool lateDestroy = false;
    // Equality is meaningful only within one device snapshot. Zero means unavailable.
    std::uintptr_t nativeBackingIdentity = 0;
    // Allocator heap capacity, not this RHI block or OS usage. Deduplicate by identity.
    std::uint64_t nativeBackingCapacityBytes = 0;
};

struct ResourceLeakReport {
    std::vector<LiveResourceRecord> committedResources{};
    std::vector<LiveResourceRecord> backingResources{};

    [[nodiscard]] auto HasLeaks() const noexcept -> bool {
        return !committedResources.empty() || !backingResources.empty();
    }
};

struct DescriptorHeapUsage {
    std::uint32_t capacity = 0;
    std::uint32_t liveCount = 0;
    std::uint32_t highWaterMark = 0;
    std::uint32_t freeCount = 0;
};

struct DescriptorHeapDiagnostics {
    bool supported = false;
    DescriptorHeapUsage viewDescriptors{};
    DescriptorHeapUsage samplerDescriptors{};
    std::string diagnostic{};
    std::uint32_t indexedViewReservation = 0;
    std::uint32_t indexedSamplerReservation = 0;
    std::uint32_t nativeViewCapacity = 0;
    std::uint32_t nativeSamplerCapacity = 0;
};

struct GpuDefragRelocationRecord {
    BackingBlockHandle oldBackingBlock{};
    BackingBlockHandle newBackingBlock{};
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

// Explicit unsupported result for Device::CaptureMemoryBudget() implementations. Unsupported
// budget queries must not fabricate zero heap data, so the snapshot carries only an
// UnsupportedFeature diagnostic and keeps pressure Normal.
[[nodiscard]] inline auto MakeUnsupportedMemoryBudgetSnapshot(std::string_view owner,
                                                              std::string message)
    -> GpuMemoryBudgetSnapshot {
    GpuMemoryBudgetSnapshot snapshot;
    snapshot.diagnostics.push_back(GpuPressureDiagnostic{
        .kind = GpuPressureDiagnosticKind::UnsupportedFeature,
        .severity = GpuDiagnosticSeverity::Warning,
        .pressureLevel = GpuMemoryPressureLevel::Normal,
        .owner = std::string(owner),
        .handleKind = "GpuMemoryBudget",
        .message = std::move(message),
    });
    return snapshot;
}

} // namespace duct::rhi
