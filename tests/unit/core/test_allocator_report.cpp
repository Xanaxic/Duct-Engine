#include "engine/core/memory/default_allocator.h"
#include "engine/core/memory/linear_allocator.h"
#include "engine/core/memory/pool_allocator.h"

#include <algorithm>
#include <cstddef>
#include <gtest/gtest.h>
#include <string_view>

namespace {

[[nodiscard]] const duct::memory::AllocationRecord*
FindRecord(const duct::memory::AllocationReport& report, duct::memory::AllocationDomain domain,
           std::string_view debugName) {
    const auto found =
        std::find_if(report.liveAllocations.begin(), report.liveAllocations.end(),
                     [domain, debugName](const duct::memory::AllocationRecord& record) {
                         return record.domain == domain && record.debugName == debugName;
                     });
    return found != report.liveAllocations.end() ? &(*found) : nullptr;
}

} // namespace

TEST(AllocatorReport, DefaultAllocatorTracksDomainsAndLiveRecords) {
    duct::memory::DefaultAllocator allocator;

    constexpr char kResourceName[] = "resource-record";
    constexpr char kToolName[] = "tool-record";
    void* resource = allocator.Allocate(duct::memory::AllocationDesc{
        64U,
        alignof(std::max_align_t),
        duct::memory::AllocationDomain::Resource,
        kResourceName,
    });
    void* tool = allocator.Allocate(duct::memory::AllocationDesc{
        32U,
        alignof(std::max_align_t),
        duct::memory::AllocationDomain::Tool,
        kToolName,
    });

    auto reportResult = allocator.ReportLeaks();
    ASSERT_TRUE(reportResult.IsOk());
    duct::memory::AllocationReport report = reportResult.Unwrap();
    const auto resourceIndex =
        duct::memory::AllocationDomainIndex(duct::memory::AllocationDomain::Resource);
    const auto toolIndex =
        duct::memory::AllocationDomainIndex(duct::memory::AllocationDomain::Tool);
    EXPECT_TRUE(report.domains[resourceIndex].currentBytes == 64U);
    EXPECT_TRUE(report.domains[toolIndex].currentBytes == 32U);
    EXPECT_TRUE(report.totalCurrentBytes == 96U);
    EXPECT_TRUE(report.totalLiveAllocationCount == 2U);
    ASSERT_TRUE(FindRecord(report, duct::memory::AllocationDomain::Resource, kResourceName) !=
                nullptr);
    EXPECT_TRUE(FindRecord(report, duct::memory::AllocationDomain::Resource, kResourceName)
                    ->debugName.data() == kResourceName);

    allocator.Free(resource);
    reportResult = allocator.ReportLeaks();
    ASSERT_TRUE(reportResult.IsOk());
    report = reportResult.Unwrap();
    EXPECT_TRUE(report.domains[resourceIndex].currentBytes == 0U);
    EXPECT_TRUE(report.domains[resourceIndex].peakBytes >= 64U);
    EXPECT_TRUE(report.domains[toolIndex].currentBytes == 32U);
    EXPECT_TRUE(report.totalPeakBytes >= 96U);
    EXPECT_TRUE(report.totalLiveAllocationCount == 1U);

    allocator.Free(tool);
    reportResult = allocator.ReportLeaks();
    ASSERT_TRUE(reportResult.IsOk());
    report = reportResult.Unwrap();
    EXPECT_TRUE(report.liveAllocations.empty());
    EXPECT_TRUE(report.totalCurrentBytes == 0U);
    EXPECT_TRUE(report.totalLiveAllocationCount == 0U);
    EXPECT_TRUE(report.domains[toolIndex].peakBytes >= 32U);
}

TEST(AllocatorReport, LinearAllocatorReportsFrameLiveAllocationsAndResetClearsCurrent) {
    duct::memory::LinearAllocator allocator(1024U);

    constexpr char kFrameName[] = "frame-record";
    void* frame = allocator.Allocate(duct::memory::AllocationDesc{
        128U,
        16U,
        duct::memory::AllocationDomain::Frame,
        kFrameName,
    });
    ASSERT_TRUE(frame != nullptr);

    auto reportResult = allocator.ReportLeaks();
    ASSERT_TRUE(reportResult.IsOk());
    duct::memory::AllocationReport report = reportResult.Unwrap();
    const auto frameIndex =
        duct::memory::AllocationDomainIndex(duct::memory::AllocationDomain::Frame);
    EXPECT_TRUE(report.domains[frameIndex].currentBytes == 128U);
    EXPECT_TRUE(report.domains[frameIndex].liveAllocationCount == 1U);
    EXPECT_TRUE(report.totalCurrentBytes == 128U);
    ASSERT_TRUE(report.liveAllocations.size() == 1U);
    EXPECT_TRUE(report.liveAllocations[0].debugName.data() == kFrameName);

    allocator.Reset();
    reportResult = allocator.ReportLeaks();
    ASSERT_TRUE(reportResult.IsOk());
    report = reportResult.Unwrap();
    EXPECT_TRUE(report.liveAllocations.empty());
    EXPECT_TRUE(report.domains[frameIndex].currentBytes == 0U);
    EXPECT_TRUE(report.domains[frameIndex].liveAllocationCount == 0U);
    EXPECT_TRUE(report.domains[frameIndex].peakBytes >= 128U);
    EXPECT_TRUE(report.totalCurrentBytes == 0U);
    EXPECT_TRUE(report.totalPeakBytes >= 128U);
}

TEST(AllocatorReport, PoolAllocatorTracksAllocatedBlocksByDomain) {
    duct::memory::PoolAllocator allocator(64U, 4U);

    constexpr char kGpuAdjacentName[] = "gpu-adjacent-record";
    void* block = allocator.Allocate(duct::memory::AllocationDesc{
        48U,
        alignof(std::max_align_t),
        duct::memory::AllocationDomain::GpuAdjacent,
        kGpuAdjacentName,
    });
    ASSERT_TRUE(block != nullptr);
    EXPECT_TRUE(allocator.GetAllocatedSize(block) == 48U);

    auto reportResult = allocator.ReportLeaks();
    ASSERT_TRUE(reportResult.IsOk());
    duct::memory::AllocationReport report = reportResult.Unwrap();
    const auto gpuIndex =
        duct::memory::AllocationDomainIndex(duct::memory::AllocationDomain::GpuAdjacent);
    EXPECT_TRUE(report.domains[gpuIndex].currentBytes == 48U);
    EXPECT_TRUE(report.domains[gpuIndex].liveAllocationCount == 1U);
    ASSERT_TRUE(report.liveAllocations.size() == 1U);
    EXPECT_TRUE(report.liveAllocations[0].pointer == block);
    EXPECT_TRUE(report.liveAllocations[0].debugName.data() == kGpuAdjacentName);

    allocator.Free(block);
    reportResult = allocator.ReportLeaks();
    ASSERT_TRUE(reportResult.IsOk());
    report = reportResult.Unwrap();
    EXPECT_TRUE(report.liveAllocations.empty());
    EXPECT_TRUE(report.domains[gpuIndex].currentBytes == 0U);
    EXPECT_TRUE(report.domains[gpuIndex].peakBytes >= 48U);
    EXPECT_TRUE(report.totalCurrentBytes == 0U);
}
