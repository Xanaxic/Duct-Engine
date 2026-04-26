#include "engine/core/memory/default_allocator.h"
#include "engine/core/memory/linear_allocator.h"
#include "engine/core/memory/pool_allocator.h"

#include <cassert>
#include <cstdint>

int main() {
    duct::memory::DefaultAllocator defaultAllocator;
    for (int i = 0; i < 1000; ++i) {
        void* allocation = defaultAllocator.Allocate(64, alignof(std::max_align_t), "default");
        assert(allocation != nullptr);
        assert(defaultAllocator.GetAllocatedSize(allocation) == 64U);
        defaultAllocator.Free(allocation);
    }
    assert(defaultAllocator.GetAllocationCount() == 0U);
    assert(defaultAllocator.GetTotalAllocated() == 0U);
    assert(defaultAllocator.GetPeakAllocated() >= 64U);

    duct::memory::PoolAllocator poolAllocator(32, 4);
    void* blocks[4] = {};
    for (void*& block : blocks) {
        block = poolAllocator.Allocate(32, alignof(std::max_align_t), "pool");
        assert(block != nullptr);
        assert(reinterpret_cast<std::uintptr_t>(block) % alignof(std::max_align_t) == 0U);
    }
    assert(poolAllocator.GetUsedBlocks() == 4U);

    poolAllocator.Free(blocks[1]);
    assert(poolAllocator.GetUsedBlocks() == 3U);
    void* reused = poolAllocator.Allocate(32, alignof(std::max_align_t), "pool-reuse");
    assert(reused == blocks[1]);

    for (void*& block : blocks) {
        if (block != blocks[1]) {
            poolAllocator.Free(block);
        }
    }
    poolAllocator.Free(reused);
    assert(poolAllocator.GetUsedBlocks() == 0U);

    duct::memory::LinearAllocator linearAllocator(1024);
    void* first = linearAllocator.Allocate(128, 16, "linear-1");
    void* second = linearAllocator.Allocate(128, 16, "linear-2");
    assert(first != nullptr);
    assert(second != nullptr);
    assert(second != first);
    assert(linearAllocator.GetAllocatedSize(first) == 128U);

    linearAllocator.Reset();
    void* afterReset = linearAllocator.Allocate(128, 16, "linear-reset");
    assert(afterReset == first);

    return 0;
}
