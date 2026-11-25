#pragma once

#include "rhi_config.h"

#include "engine/core/error/result.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::rhi {

enum class AdapterType : std::uint8_t {
    Unknown,
    Other,
    IntegratedGpu,
    DiscreteGpu,
    VirtualGpu,
    Software,
};

struct AdapterInfo {
    std::string name;
    std::array<std::byte, 16> deviceUuid{};
    std::array<std::byte, 8> adapterLuid{};
    std::uint64_t dedicatedMemoryBytes = 0;
    std::uint32_t runtimeOrdinal = 0;
    std::uint32_t maxTexture2DDimension = 0;
    std::uint32_t maxTexture3DDimension = 0;
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    Backend backend = Backend::Vulkan;
    AdapterType type = AdapterType::Unknown;
    bool supportsRequiredFeatures = false;
    bool hasDeviceUuid = false;
    bool hasAdapterLuid = false;
};

[[nodiscard]] auto AdapterTypeName(AdapterType type) noexcept -> const char*;

// Backend-neutral default ordering. The score intentionally mirrors the old Vulkan
// ScorePhysicalDevice() formula so the compatibility factory preserves current behavior.
[[nodiscard]] auto AdapterSelectionScore(const AdapterInfo& adapter) noexcept -> int;
[[nodiscard]] auto SelectDefaultAdapter(std::span<const AdapterInfo> adapters)
    -> Result<AdapterInfo>;

// Enumeration consumes the same config used for device creation so a backend can establish any
// process-global pre-device diagnostics before its first capability probe.
[[nodiscard]] auto EnumerateAdapters(const Config& config) -> Result<std::vector<AdapterInfo>>;
[[nodiscard]] auto AdapterSupportsPresentation(const AdapterInfo& adapter,
                                               const platform::Window& window) -> Result<bool>;

} // namespace duct::rhi
