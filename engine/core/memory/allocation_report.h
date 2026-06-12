#pragma once

#include "allocation_desc.h"

#include <array>
#include <cstddef>
#include <string_view>
#include <vector>

namespace duct::memory {

struct AllocationDomainStats {
    std::size_t currentBytes = 0;
    std::size_t peakBytes = 0;
    std::size_t liveAllocationCount = 0;
};

struct AllocationRecord {
    void* pointer = nullptr;
    std::size_t size = 0;
    std::size_t alignment = 0;
    AllocationDomain domain = AllocationDomain::General;
    std::string_view debugName{};
};

struct AllocationReport {
    std::array<AllocationDomainStats, kAllocationDomainCount> domains{};
    std::vector<AllocationRecord> liveAllocations;
    std::size_t totalCurrentBytes = 0;
    std::size_t totalPeakBytes = 0;
    std::size_t totalLiveAllocationCount = 0;
};

} // namespace duct::memory
