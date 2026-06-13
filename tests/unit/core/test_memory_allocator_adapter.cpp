#include "engine/core/memory/allocator_adapter.h"
#include "engine/core/memory/default_allocator.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

[[nodiscard]] duct::memory::AllocationReport ReportFor(duct::memory::DefaultAllocator& allocator) {
    auto reportResult = allocator.ReportLeaks();
    EXPECT_TRUE(reportResult.IsOk());
    return reportResult.Unwrap();
}

[[nodiscard]] const duct::memory::AllocationRecord*
FindRecord(const duct::memory::AllocationReport& report, duct::memory::AllocationDomain domain,
           std::string_view debugName) {
    for (const duct::memory::AllocationRecord& record : report.liveAllocations) {
        if (record.domain == domain && record.debugName == debugName) {
            return &record;
        }
    }
    return nullptr;
}

} // namespace

TEST(MemoryAllocatorAdapter, VectorAllocationsUseExplicitDomainAndDebugName) {
    duct::memory::DefaultAllocator allocator;
    constexpr char kDebugName[] = "adapter-vector-resource";

    {
        auto values = duct::memory::MakeDomainVector<int>(
            allocator, duct::memory::AllocationDomain::Resource, kDebugName);
        values.reserve(8U);
        values.push_back(1);
        values.push_back(2);

        const duct::memory::AllocationReport report = ReportFor(allocator);
        const auto resourceIndex =
            duct::memory::AllocationDomainIndex(duct::memory::AllocationDomain::Resource);
        EXPECT_TRUE(report.domains[resourceIndex].currentBytes >= 8U * sizeof(int));
        EXPECT_TRUE(report.domains[resourceIndex].liveAllocationCount >= 1U);

        const duct::memory::AllocationRecord* record =
            FindRecord(report, duct::memory::AllocationDomain::Resource, kDebugName);
        ASSERT_TRUE(record != nullptr);
        bool foundVectorBuffer = false;
        for (const duct::memory::AllocationRecord& liveRecord : report.liveAllocations) {
            if (liveRecord.domain == duct::memory::AllocationDomain::Resource &&
                liveRecord.debugName == kDebugName && liveRecord.alignment == alignof(int) &&
                liveRecord.size >= 8U * sizeof(int)) {
                foundVectorBuffer = true;
            }
        }
        EXPECT_TRUE(foundVectorBuffer);
        EXPECT_TRUE(record->debugName.data() == kDebugName);
    }

    const duct::memory::AllocationReport report = ReportFor(allocator);
    EXPECT_TRUE(report.totalCurrentBytes == 0U);
    EXPECT_TRUE(report.totalLiveAllocationCount == 0U);
}

TEST(MemoryAllocatorAdapter, UnorderedMapRebindUsesSameDomain) {
    duct::memory::DefaultAllocator allocator;
    constexpr char kDebugName[] = "adapter-map-tool";

    {
        auto values = duct::memory::MakeDomainUnorderedMap<int, int>(
            allocator, duct::memory::AllocationDomain::Tool, kDebugName);
        values.reserve(16U);
        for (int i = 0; i < 16; ++i) {
            values.emplace(i, i * 2);
        }

        const duct::memory::AllocationReport report = ReportFor(allocator);
        const auto toolIndex =
            duct::memory::AllocationDomainIndex(duct::memory::AllocationDomain::Tool);
        EXPECT_TRUE(report.domains[toolIndex].currentBytes > 0U);
        EXPECT_TRUE(report.domains[toolIndex].liveAllocationCount > 1U);
        EXPECT_TRUE(FindRecord(report, duct::memory::AllocationDomain::Tool, kDebugName) !=
                    nullptr);
        for (const duct::memory::AllocationRecord& record : report.liveAllocations) {
            EXPECT_TRUE(record.domain == duct::memory::AllocationDomain::Tool);
            EXPECT_TRUE(record.debugName == kDebugName);
        }
    }

    const duct::memory::AllocationReport report = ReportFor(allocator);
    EXPECT_TRUE(report.totalCurrentBytes == 0U);
    EXPECT_TRUE(report.totalLiveAllocationCount == 0U);
}

TEST(MemoryAllocatorAdapter, ByteAllocationUsesByteAlignmentAndFrees) {
    duct::memory::DefaultAllocator allocator;
    constexpr char kDebugName[] = "adapter-byte";

    duct::memory::StlAllocatorAdapter<std::byte> adapter(
        allocator, duct::memory::AllocationDomain::General, kDebugName);
    std::byte* allocation = adapter.allocate(64U);

    const duct::memory::AllocationReport report = ReportFor(allocator);
    const duct::memory::AllocationRecord* record =
        FindRecord(report, duct::memory::AllocationDomain::General, kDebugName);
    ASSERT_TRUE(record != nullptr);
    EXPECT_TRUE(record->alignment == alignof(std::byte));
    EXPECT_TRUE(record->size == 64U);

    adapter.deallocate(allocation, 64U);
    EXPECT_TRUE(ReportFor(allocator).totalCurrentBytes == 0U);
}

TEST(MemoryAllocatorAdapter, CopyConstructionPreservesAllocatorDomainAndDebugName) {
    duct::memory::DefaultAllocator allocator;
    constexpr char kDebugName[] = "adapter-copy";

    auto values = duct::memory::MakeDomainVector<int>(
        allocator, duct::memory::AllocationDomain::GpuAdjacent, kDebugName);
    values.push_back(7);
    values.push_back(11);

    duct::memory::DomainVector<int> copy(values);
    EXPECT_TRUE(copy.get_allocator() == values.get_allocator());
    EXPECT_TRUE(copy.get_allocator().GetAllocator() == &allocator);
    EXPECT_TRUE(copy.get_allocator().GetDomain() == duct::memory::AllocationDomain::GpuAdjacent);
    EXPECT_TRUE(copy.get_allocator().GetDebugName() == kDebugName);
    EXPECT_TRUE(copy.size() == values.size());
}

TEST(MemoryAllocatorAdapter, MoveConstructionAndAssignmentContractsAreExplicit) {
    duct::memory::DefaultAllocator allocator;

    auto source = duct::memory::MakeDomainVector<int>(
        allocator, duct::memory::AllocationDomain::Resource, "adapter-move-source");
    source.push_back(3);
    source.push_back(5);

    duct::memory::DomainVector<int> moved(std::move(source));
    EXPECT_TRUE(moved.get_allocator().GetAllocator() == &allocator);
    EXPECT_TRUE(moved.get_allocator().GetDomain() == duct::memory::AllocationDomain::Resource);
    EXPECT_TRUE(moved.get_allocator().GetDebugName() == "adapter-move-source");
    EXPECT_TRUE(moved.size() == 2U);

    auto destination = duct::memory::MakeDomainVector<int>(
        allocator, duct::memory::AllocationDomain::Tool, "adapter-move-destination");
    destination.push_back(13);
    destination = std::move(moved);
    EXPECT_TRUE(destination.get_allocator().GetDomain() ==
                duct::memory::AllocationDomain::Resource);
    EXPECT_TRUE(destination.get_allocator().GetDebugName() == "adapter-move-source");
    EXPECT_TRUE(destination.size() == 2U);
}

TEST(MemoryAllocatorAdapter, EqualAllocatorSwapUsesProjectHelper) {
    duct::memory::DefaultAllocator allocator;

    auto lhs = duct::memory::MakeDomainVector<int>(
        allocator, duct::memory::AllocationDomain::Resource, "adapter-swap");
    auto rhs = duct::memory::MakeDomainVector<int>(
        allocator, duct::memory::AllocationDomain::Resource, "adapter-swap");
    lhs.push_back(1);
    rhs.push_back(2);
    rhs.push_back(3);

    duct::memory::SwapDomainContainers(lhs, rhs);
    ASSERT_TRUE(lhs.size() == 2U);
    ASSERT_TRUE(rhs.size() == 1U);
    EXPECT_TRUE(lhs[0] == 2);
    EXPECT_TRUE(rhs[0] == 1);
}

TEST(MemoryAllocatorAdapter, DirectUnequalAllocatorSwapPropagatesAllocatorPolicy) {
    static_assert(std::allocator_traits<
                  duct::memory::StlAllocatorAdapter<int>>::propagate_on_container_swap::value);

    duct::memory::DefaultAllocator lhsAllocator;
    duct::memory::DefaultAllocator rhsAllocator;

    {
        auto lhs = duct::memory::MakeDomainVector<int>(
            lhsAllocator, duct::memory::AllocationDomain::Resource, "adapter-direct-swap-lhs");
        auto rhs = duct::memory::MakeDomainVector<int>(
            rhsAllocator, duct::memory::AllocationDomain::Tool, "adapter-direct-swap-rhs");
        lhs.push_back(1);
        rhs.push_back(2);
        rhs.push_back(3);

        using std::swap;
        swap(lhs, rhs);

        ASSERT_TRUE(lhs.size() == 2U);
        ASSERT_TRUE(rhs.size() == 1U);
        EXPECT_TRUE(lhs[0] == 2);
        EXPECT_TRUE(rhs[0] == 1);
        EXPECT_TRUE(lhs.get_allocator().GetAllocator() == &rhsAllocator);
        EXPECT_TRUE(lhs.get_allocator().GetDomain() == duct::memory::AllocationDomain::Tool);
        EXPECT_TRUE(lhs.get_allocator().GetDebugName() == "adapter-direct-swap-rhs");
        EXPECT_TRUE(rhs.get_allocator().GetAllocator() == &lhsAllocator);
        EXPECT_TRUE(rhs.get_allocator().GetDomain() == duct::memory::AllocationDomain::Resource);
        EXPECT_TRUE(rhs.get_allocator().GetDebugName() == "adapter-direct-swap-lhs");
    }

    EXPECT_TRUE(ReportFor(lhsAllocator).totalCurrentBytes == 0U);
    EXPECT_TRUE(ReportFor(rhsAllocator).totalCurrentBytes == 0U);
}

TEST(MemoryAllocatorAdapter, UnequalAllocatorSwapFailsThroughProjectHelper) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            duct::memory::DefaultAllocator allocator;
            auto lhs = duct::memory::MakeDomainVector<int>(
                allocator, duct::memory::AllocationDomain::Resource, "adapter-swap-resource");
            auto rhs = duct::memory::MakeDomainVector<int>(
                allocator, duct::memory::AllocationDomain::Tool, "adapter-swap-tool");
            lhs.push_back(1);
            rhs.push_back(2);
            duct::memory::SwapDomainContainers(lhs, rhs);
        },
        "cannot swap containers with unequal allocators");
}

TEST(MemoryAllocatorAdapter, DefaultConstructedAdapterIsInvalidSentinel) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            duct::memory::StlAllocatorAdapter<int> adapter;
            (void)adapter.allocate(1U);
        },
        "allocator adapter is not bound to an allocator");
}

TEST(MemoryAllocatorAdapter, OwnerDestroyedAdapterMisuseFailsBeforeRawPointerUse) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            std::optional<duct::memory::DomainVector<int>> values;
            {
                duct::memory::DefaultAllocator allocator;
                values.emplace(duct::memory::MakeDomainVector<int>(
                    allocator, duct::memory::AllocationDomain::Resource,
                    "adapter-owner-destroyed"));
                values->push_back(42);
            }
            values.reset();
        },
        "allocator owner is no longer alive");
}

TEST(MemoryAllocatorAdapter, OverflowAllocationFailsLoudly) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            duct::memory::DefaultAllocator allocator;
            duct::memory::StlAllocatorAdapter<std::uint64_t> adapter(
                allocator, duct::memory::AllocationDomain::General, "adapter-overflow");
            const std::size_t count =
                (std::numeric_limits<std::size_t>::max() / sizeof(std::uint64_t)) + 1U;
            (void)adapter.allocate(count);
        },
        "allocation size overflow");
}

TEST(MemoryAllocatorAdapter, RebindPreservesEqualityAcrossValueTypes) {
    duct::memory::DefaultAllocator allocator;
    using IntAdapter = duct::memory::StlAllocatorAdapter<int>;
    using CharAdapter = typename IntAdapter::template rebind<char>::other;
    static_assert(std::is_same_v<CharAdapter, duct::memory::StlAllocatorAdapter<char>>);

    IntAdapter ints(allocator, duct::memory::AllocationDomain::Frame, "adapter-rebind");
    CharAdapter chars(ints);

    EXPECT_TRUE(ints == chars);
    EXPECT_TRUE(chars.GetAllocator() == &allocator);
    EXPECT_TRUE(chars.GetDomain() == duct::memory::AllocationDomain::Frame);
    EXPECT_TRUE(chars.GetDebugName() == "adapter-rebind");
}
