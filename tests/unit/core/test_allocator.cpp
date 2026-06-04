#include "engine/core/memory/default_allocator.h"
#include "engine/core/memory/linear_allocator.h"
#include "engine/core/memory/pool_allocator.h"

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
