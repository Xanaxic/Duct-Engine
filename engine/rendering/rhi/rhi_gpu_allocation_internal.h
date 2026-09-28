#pragma once

#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <cstddef>
#include <cstdint>

namespace duct::rhi {

enum class GpuAllocationDomain : std::uint8_t {
    DeviceLocal,
    DeviceLocalHostVisible,
    Upload,
    Readback,
    TransientFrame,
    BackendPrivate,
    Count,
};

enum class GpuAllocationResourceKind : std::uint8_t {
    Buffer,
    Texture,
    BackendPrivate,
};

constexpr auto kGpuAllocationDomainCount = static_cast<std::size_t>(GpuAllocationDomain::Count);

[[nodiscard]] auto ToString(GpuAllocationDomain domain) noexcept -> const char*;
[[nodiscard]] auto ToString(GpuAllocationResourceKind kind) noexcept -> const char*;
[[nodiscard]] auto DomainForMemoryUsage(MemoryUsage usage) noexcept -> GpuAllocationDomain;
[[nodiscard]] auto DomainForGpuMemoryDomain(GpuMemoryDomain domain) noexcept -> GpuAllocationDomain;

} // namespace duct::rhi
