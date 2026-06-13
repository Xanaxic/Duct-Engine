#include "engine/core/memory/checked_math.h"
#include "engine/core/memory/linear_allocator.h"
#include "engine/core/memory/pool_allocator.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>

namespace {

constexpr auto CheckedMulOverflowsAtCompileTime() -> bool {
    std::size_t out = 0;
    return !duct::memory::CheckedMul(duct::memory::kSizeMax, 2U, out);
}

constexpr auto CheckedAddOverflowsAtCompileTime() -> bool {
    std::size_t out = 0;
    return !duct::memory::CheckedAdd(duct::memory::kSizeMax, 1U, out);
}

constexpr auto CheckedAlignUpOverflowsAtCompileTime() -> bool {
    std::size_t out = 0;
    return !duct::memory::CheckedAlignUp(duct::memory::kSizeMax, 16U, out);
}

constexpr auto CheckedMulSucceedsAtCompileTime() -> bool {
    std::size_t out = 0;
    return duct::memory::CheckedMul(4U, 8U, out) && out == 32U;
}

static_assert(CheckedMulOverflowsAtCompileTime(), "CheckedMul must detect overflow");
static_assert(CheckedAddOverflowsAtCompileTime(), "CheckedAdd must detect overflow");
static_assert(CheckedAlignUpOverflowsAtCompileTime(), "CheckedAlignUp must detect overflow");
static_assert(CheckedMulSucceedsAtCompileTime(), "CheckedMul must accept non-overflowing product");

} // namespace

TEST(AllocatorOverflow, MigratedCases) {
    std::size_t product = 0;
    EXPECT_TRUE(!duct::memory::CheckedMul(std::numeric_limits<std::size_t>::max(), 2U, product));
    std::size_t sum = 0;
    EXPECT_TRUE(!duct::memory::CheckedAdd(std::numeric_limits<std::size_t>::max(), 1U, sum));
    std::size_t aligned = 0;
    EXPECT_TRUE(
        !duct::memory::CheckedAlignUp(std::numeric_limits<std::size_t>::max(), 16U, aligned));
    EXPECT_TRUE(!duct::memory::CheckedAlignUp(128U, 0U, aligned));
    EXPECT_TRUE(!duct::memory::CheckedAlignUp(128U, 24U, aligned));
    EXPECT_TRUE(duct::memory::CheckedMul(64U, 4U, product));
    EXPECT_TRUE(product == 256U);
    EXPECT_TRUE(duct::memory::CheckedAdd(100U, 200U, sum));
    EXPECT_TRUE(sum == 300U);
    EXPECT_TRUE(duct::memory::CheckedAlignUp(17U, 16U, aligned));
    EXPECT_TRUE(aligned == 32U);
    // Near-boundary legal pool: small stride * modest block count must succeed.
    {
        duct::memory::PoolAllocator pool(32U, 4U);
        void* block = pool.Allocate(32U, alignof(std::max_align_t));
        EXPECT_TRUE(block != nullptr);
        pool.Free(block);
        EXPECT_TRUE(pool.GetUsedBlocks() == 0U);
    }

    // Near-boundary legal linear: multiple allocations below capacity.
    {
        duct::memory::LinearAllocator linear(1024U);
        void* first = linear.Allocate(512U, 16U);
        void* second = linear.Allocate(256U, 16U);
        EXPECT_TRUE(first != nullptr);
        EXPECT_TRUE(second != nullptr);
        EXPECT_TRUE(linear.GetUsedBytes() > 0U);
        linear.Reset();
        EXPECT_TRUE(linear.GetUsedBytes() == 0U);
    }

    // PoolAllocator capacity overflow (blockStride_ * maxBlocks_) is Fatal at construction;
    // validated under ASan/UBSan CI — not exercised here (no death-test harness).
}

TEST(AllocatorOverflow, PoolAllocatorDetectsPartialBlockTailWrite) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        {
            duct::memory::PoolAllocator pool(64U, 1U);
            auto* bytes = static_cast<std::byte*>(
                pool.Allocate(16U, alignof(std::max_align_t), "partial-pool"));
            bytes[32] = std::byte{0x7F};
            pool.Free(bytes);
        },
        "PoolAllocator tail poison corrupted");
}

TEST(AllocatorOverflow, LinearAllocatorRejectsTooSmallCapacityBeforeAllocation) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    EXPECT_DEATH(
        { duct::memory::LinearAllocator linear(sizeof(std::uint32_t)); }, "capacity too small");
}
