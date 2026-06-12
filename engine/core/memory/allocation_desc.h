#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace duct::memory {

enum class AllocationDomain : std::uint8_t {
    General,
    Frame,
    Resource,
    Tool,
    GpuAdjacent,
};

inline constexpr std::size_t kAllocationDomainCount = 5;

[[nodiscard]] constexpr std::size_t AllocationDomainIndex(AllocationDomain domain) noexcept {
    return static_cast<std::size_t>(domain);
}

[[nodiscard]] constexpr bool IsValidAllocationDomain(AllocationDomain domain) noexcept {
    return AllocationDomainIndex(domain) < kAllocationDomainCount;
}

struct AllocationDesc {
    std::size_t size = 0;
    std::size_t alignment = 16;
    AllocationDomain domain = AllocationDomain::General;
    // B1 stores this as a diagnostic view only. Call sites must pass static-lifetime text.
    std::string_view debugName{};
};

} // namespace duct::memory
