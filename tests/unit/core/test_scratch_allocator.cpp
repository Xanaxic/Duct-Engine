#include "engine/core/memory/scratch_allocator.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>

namespace {

[[nodiscard]] bool IsAligned(void* pointer, std::size_t alignment) {
    const auto value = reinterpret_cast<std::uintptr_t>(pointer);
    return (value % alignment) == 0;
}

} // namespace

TEST(ScratchAllocator, ScopeResetClearsLiveAllocationsAndUsedBytes) {
    duct::memory::ScratchAllocator allocator(1024U);

    {
        duct::memory::ScratchScope scope(allocator);
        void* allocation = allocator.Allocate(duct::memory::AllocationDesc{
            128U,
            16U,
            duct::memory::AllocationDomain::Resource,
            "scratch-test",
        });
        ASSERT_TRUE(allocation != nullptr);
        EXPECT_TRUE(allocator.GetAllocatedSize(allocation) == 128U);
        EXPECT_TRUE(allocator.GetUsedBytes() > 0U);

        auto reportResult = allocator.ReportLeaks();
        ASSERT_TRUE(reportResult.IsOk());
        const duct::memory::AllocationReport report = reportResult.Unwrap();
        const auto frameIndex =
            duct::memory::AllocationDomainIndex(duct::memory::AllocationDomain::Frame);
        EXPECT_TRUE(report.domains[frameIndex].currentBytes == 128U);
        EXPECT_TRUE(report.totalLiveAllocationCount == 1U);
    }

    auto reportResult = allocator.ReportLeaks();
    ASSERT_TRUE(reportResult.IsOk());
    const duct::memory::AllocationReport report = reportResult.Unwrap();
    EXPECT_TRUE(report.totalLiveAllocationCount == 0U);
    EXPECT_TRUE(report.totalCurrentBytes == 0U);
    EXPECT_TRUE(allocator.GetUsedBytes() == 0U);
    EXPECT_TRUE(allocator.GetHighWaterBytes() >= 128U);
}

TEST(ScratchAllocator, NestedScopesRestoreTheirMarks) {
    duct::memory::ScratchAllocator allocator(2048U);

    duct::memory::ScratchScope outer(allocator);
    void* outerAllocation = allocator.Allocate(64U, 16U, "outer-scratch");
    ASSERT_TRUE(outerAllocation != nullptr);
    const std::size_t outerUsed = allocator.GetUsedBytes();

    {
        duct::memory::ScratchScope inner(allocator);
        void* innerAllocation = allocator.Allocate(256U, 32U, "inner-scratch");
        ASSERT_TRUE(innerAllocation != nullptr);
        EXPECT_TRUE(allocator.GetUsedBytes() > outerUsed);
    }

    EXPECT_TRUE(allocator.GetUsedBytes() == outerUsed);
    EXPECT_TRUE(allocator.GetAllocatedSize(outerAllocation) == 64U);
}

TEST(ScratchAllocator, ResetToMarkRequiresLifoScopeOrder) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            duct::memory::ScratchAllocator allocator(1024U);
            const auto outerMark = allocator.MarkScope();
            (void)allocator.MarkScope();
            allocator.ResetToMark(outerMark);
        },
        "invalid scratch reset mark");
}

TEST(ScratchAllocator, AlignmentIsHonored) {
    duct::memory::ScratchAllocator allocator(2048U);
    duct::memory::ScratchScope scope(allocator);

    void* allocation = allocator.Allocate(duct::memory::AllocationDesc{
        96U,
        64U,
        duct::memory::AllocationDomain::Frame,
        "aligned-scratch",
    });
    ASSERT_TRUE(allocation != nullptr);
    EXPECT_TRUE(IsAligned(allocation, 64U));
}

TEST(ScratchAllocator, ZeroSizeAllocationPreservesRecordedSizeAndGuard) {
    duct::memory::ScratchAllocator allocator(1024U);

    {
        duct::memory::ScratchScope scope(allocator);
        void* allocation = allocator.Allocate(duct::memory::AllocationDesc{
            0U,
            16U,
            duct::memory::AllocationDomain::Frame,
            "zero-size-scratch",
        });
        ASSERT_TRUE(allocation != nullptr);
        EXPECT_TRUE(allocator.GetAllocatedSize(allocation) == 0U);
        EXPECT_TRUE(allocator.GetUsedBytes() >= sizeof(std::uint32_t) + 1U);
    }

    EXPECT_TRUE(allocator.GetUsedBytes() == 0U);
}

TEST(ScratchAllocator, ResetClearsAllScopesAndPreservesHighWater) {
    duct::memory::ScratchAllocator allocator(2048U);

    {
        duct::memory::ScratchScope scope(allocator);
        ASSERT_TRUE(allocator.Allocate(512U, 16U, "reset-scratch") != nullptr);
        EXPECT_TRUE(allocator.GetUsedBytes() > 0U);
    }
    allocator.Reset();
    EXPECT_TRUE(allocator.GetUsedBytes() == 0U);

    auto reportResult = allocator.ReportLeaks();
    ASSERT_TRUE(reportResult.IsOk());
    const duct::memory::AllocationReport report = reportResult.Unwrap();
    EXPECT_TRUE(report.totalLiveAllocationCount == 0U);
    EXPECT_TRUE(report.totalPeakBytes >= 512U);
    EXPECT_TRUE(allocator.GetHighWaterBytes() >= 512U);
}

TEST(ScratchAllocator, ResetDuringActiveScopeIsFatal) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            duct::memory::ScratchAllocator allocator(1024U);
            duct::memory::ScratchScope scope(allocator);
            allocator.Reset();
        },
        "cannot reset active scratch scope");
}

TEST(ScratchAllocator, OverflowIsFatal) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            duct::memory::ScratchAllocator allocator(128U);
            duct::memory::ScratchScope scope(allocator);
            (void)allocator.Allocate(duct::memory::AllocationDesc{
                1024U,
                16U,
                duct::memory::AllocationDomain::Frame,
                "overflow-scratch",
            });
        },
        "Scratch allocator exhausted");
}
