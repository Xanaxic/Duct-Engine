#include "engine/core/memory/default_allocator.h"
#include "engine/core/memory/linear_allocator.h"
#include "engine/core/memory/pool_allocator.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>

TEST(Allocator, MigratedCases) {
    duct::memory::DefaultAllocator defaultAllocator;
    for (int i = 0; i < 1000; ++i) {
        void* allocation = defaultAllocator.Allocate(64, alignof(std::max_align_t), "default");
        EXPECT_TRUE(allocation != nullptr);
        EXPECT_TRUE(defaultAllocator.GetAllocatedSize(allocation) == 64U);
        defaultAllocator.Free(allocation);
    }
    EXPECT_TRUE(defaultAllocator.GetAllocationCount() == 0U);
    EXPECT_TRUE(defaultAllocator.GetTotalAllocated() == 0U);
    EXPECT_TRUE(defaultAllocator.GetPeakAllocated() >= 64U);
    duct::memory::PoolAllocator poolAllocator(32, 4);
    void* blocks[4] = {};
    for (void*& block : blocks) {
        block = poolAllocator.Allocate(32, alignof(std::max_align_t), "pool");
        EXPECT_TRUE(block != nullptr);
        EXPECT_TRUE(reinterpret_cast<std::uintptr_t>(block) % alignof(std::max_align_t) == 0U);
    }
    EXPECT_TRUE(poolAllocator.GetUsedBlocks() == 4U);
    poolAllocator.Free(blocks[1]);
    EXPECT_TRUE(poolAllocator.GetUsedBlocks() == 3U);
    void* reused = poolAllocator.Allocate(32, alignof(std::max_align_t), "pool-reuse");
    EXPECT_TRUE(reused == blocks[1]);
    for (void*& block : blocks) {
        if (block != blocks[1]) {
            poolAllocator.Free(block);
        }
    }
    poolAllocator.Free(reused);
    EXPECT_TRUE(poolAllocator.GetUsedBlocks() == 0U);
    duct::memory::LinearAllocator linearAllocator(1024);
    void* first = linearAllocator.Allocate(128, 16, "linear-1");
    void* second = linearAllocator.Allocate(128, 16, "linear-2");
    EXPECT_TRUE(first != nullptr);
    EXPECT_TRUE(second != nullptr);
    EXPECT_TRUE(second != first);
    EXPECT_TRUE(linearAllocator.GetAllocatedSize(first) == 128U);
    linearAllocator.Reset();
    void* afterReset = linearAllocator.Allocate(128, 16, "linear-reset");
    EXPECT_TRUE(afterReset == first);
}

TEST(Allocator, BaseClassDescAllocationWorks) {
    duct::memory::DefaultAllocator defaultAllocator;
    duct::memory::Allocator& allocator = defaultAllocator;

    constexpr char kDebugName[] = "base-desc-resource";
    duct::memory::AllocationDesc desc{
        96U,
        alignof(std::max_align_t),
        duct::memory::AllocationDomain::Resource,
        kDebugName,
    };

    void* allocation = allocator.Allocate(desc);
    ASSERT_TRUE(allocation != nullptr);
    EXPECT_TRUE(allocator.GetAllocatedSize(allocation) == 96U);

    auto reportResult = allocator.ReportLeaks();
    ASSERT_TRUE(reportResult.IsOk());
    const duct::memory::AllocationReport& report = reportResult.Unwrap();
    const auto domainIndex =
        duct::memory::AllocationDomainIndex(duct::memory::AllocationDomain::Resource);
    EXPECT_TRUE(report.domains[domainIndex].currentBytes == 96U);
    EXPECT_TRUE(report.domains[domainIndex].liveAllocationCount == 1U);
    ASSERT_TRUE(report.liveAllocations.size() == 1U);
    EXPECT_TRUE(report.liveAllocations[0].domain == duct::memory::AllocationDomain::Resource);
    EXPECT_TRUE(report.liveAllocations[0].debugName.data() == desc.debugName.data());

    allocator.Free(allocation);

    reportResult = allocator.ReportLeaks();
    ASSERT_TRUE(reportResult.IsOk());
    EXPECT_TRUE(reportResult.Unwrap().liveAllocations.empty());
}

TEST(Allocator, PoolAllocatorReportsRequestedSizeForPartialBlock) {
    duct::memory::PoolAllocator allocator(64U, 2U);

    void* allocation = allocator.Allocate(duct::memory::AllocationDesc{
        16U,
        alignof(std::max_align_t),
        duct::memory::AllocationDomain::General,
        "partial-pool",
    });
    ASSERT_TRUE(allocation != nullptr);
    EXPECT_TRUE(allocator.GetAllocatedSize(allocation) == 16U);

    auto reportResult = allocator.ReportLeaks();
    ASSERT_TRUE(reportResult.IsOk());
    const duct::memory::AllocationReport report = reportResult.Unwrap();
    EXPECT_TRUE(report.totalCurrentBytes == 16U);
    ASSERT_TRUE(report.liveAllocations.size() == 1U);
    EXPECT_TRUE(report.liveAllocations[0].size == 16U);

    allocator.Free(allocation);
}
