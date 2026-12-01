#pragma once

#include "rhi_types.h"

#include <cstdint>
#include <optional>

namespace duct::rhi {

enum class Backend : std::uint8_t {
    Vulkan,
    D3D12,
};

[[nodiscard]] const char* BackendName(Backend backend) noexcept;

// Validation is a runtime diagnostics policy, not a physical GPU capability.
//
// Optional preserves normal product startup when host diagnostics are unavailable while still
// activating every supported facility. Required is intended for validation-certified workloads
// and fails device creation when the backend cannot establish its complete baseline diagnostics.
enum class ValidationPolicy : std::uint8_t {
    Disabled,
    Optional,
    Required,
};

struct DescriptorHeapBudget {
    // Fixed shader-visible descriptor heap budgets for backends that expose this model.
    // Backends without fixed descriptor heaps must report unsupported diagnostics instead of
    // fabricating heap usage numbers.
    std::uint32_t viewDescriptors = 4096;
    std::uint32_t samplerDescriptors = 1024;
};

struct IndexedTableReservation {
    static constexpr std::uint32_t kRecordStride = 272;
    static constexpr std::uint32_t kRecordCount = 16384;
    std::uint32_t sampledTextures = 4096;
    std::uint32_t samplers = 256;
    std::uint64_t storageBufferBytes = std::uint64_t{kRecordStride} * kRecordCount;
};

struct Config {
    // D3D12 validation is process-global and must remain identical across adapter enumeration and
    // device creation because both paths can perform native device probes.
    ValidationPolicy validationPolicy = ValidationPolicy::Optional;
    // Applies only while validation is Optional or Required. Disabled validation never enables
    // GPU-based validation. Default matches the previous behavior: validation turns it on.
    bool enableGpuBasedValidation = true;
    bool enableDebugLabels = true;
    std::uint32_t maxFramesInFlight = 2;
    PresentMode preferredPresentMode = PresentMode::Mailbox;
    Backend preferredBackend = Backend::Vulkan;
    bool requireSwapchainTransferSrc = false;
    DescriptorHeapBudget descriptorHeapBudget{};
    // One reservation per frame slot; not part of the ordinary descriptor budget.
    std::optional<IndexedTableReservation> indexedTable;
    bool forceSingleQueue = false;
    // Disables Copy instrumentation without changing queue topology or upload routing.
    bool disableCopyQueueTimestamps = false;
};

} // namespace duct::rhi
