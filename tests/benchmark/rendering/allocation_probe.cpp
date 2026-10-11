#if defined(_MSC_VER)
#include "allocation_probe.h"
#include <atomic>
#include <crtdbg.h>
#include <cstddef>
#include <cstdint>
#include <malloc.h>

namespace {
std::atomic<std::uint64_t> allocationCount{0}, allocationBytes{0};
std::atomic<std::int64_t> liveDelta{0}, peakDelta{0};
_CRT_ALLOC_HOOK previousHook = nullptr;
std::uint64_t baselineBytes = 0;
int Observe(int type, void* data, std::size_t size, int blockType, long request,
            const unsigned char* file, int line) {
    if (previousHook && !previousHook(type, data, size, blockType, request, file, line)) {
        return false;
    }
    if (_BLOCK_TYPE(blockType) == _CRT_BLOCK) {
        return true;
    }
    std::int64_t delta = 0;
    if (type == _HOOK_ALLOC || type == _HOOK_REALLOC) {
        ++allocationCount;
        allocationBytes.fetch_add(size);
        delta += static_cast<std::int64_t>(size);
    }
    if (data && (type == _HOOK_FREE || type == _HOOK_REALLOC)) {
        delta -= static_cast<std::int64_t>(_msize_dbg(data, blockType));
    }
    const auto live = liveDelta.fetch_add(delta) + delta;
    auto peak = peakDelta.load();
    while (peak < live && !peakDelta.compare_exchange_weak(peak, live)) {
    }
    return true;
}
} // namespace
namespace duct::tests::allocation_probe {
auto IsAvailable() noexcept -> bool {
#ifdef _DEBUG
    return true;
#else
    return false;
#endif
}
void Begin() noexcept {
    _CrtMemState state{};
    _CrtMemCheckpoint(&state);
    baselineBytes = state.lSizes[_NORMAL_BLOCK] + state.lSizes[_CLIENT_BLOCK];
    allocationCount = 0;
    allocationBytes = 0;
    liveDelta = 0;
    peakDelta = 0;
    previousHook = _CrtSetAllocHook(&Observe);
}
auto Read() noexcept -> Sample {
    return {
        allocationCount.load(), allocationBytes.load(),
        baselineBytes + static_cast<std::uint64_t>(peakDelta.load()),
        static_cast<std::uint64_t>(static_cast<std::int64_t>(baselineBytes) + liveDelta.load())};
}
auto End() noexcept -> Sample {
    _CrtSetAllocHook(previousHook);
    previousHook = nullptr;
    return Read();
}
} // namespace duct::tests::allocation_probe
#else
#include "allocation_probe.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <new>

namespace {
struct AllocationHeader {
    void* base;
    std::uint64_t epoch;
    std::size_t bytes;
};
std::atomic<std::uint64_t> activeEpoch{0};
std::uint64_t nextEpoch = 0;
std::atomic<std::uint64_t> allocationCount{0}, allocationBytes{0}, liveBytes{0}, peakBytes{0};

void* Allocate(std::size_t size, std::size_t alignment) {
    if (size > std::numeric_limits<std::size_t>::max() - alignment - sizeof(AllocationHeader)) {
        throw std::bad_alloc{};
    }
    void* base = std::malloc(size + alignment + sizeof(AllocationHeader));
    if (!base) {
        throw std::bad_alloc{};
    }
    const auto address =
        (reinterpret_cast<std::uintptr_t>(base) + sizeof(AllocationHeader) + alignment - 1) &
        ~(alignment - 1);
    auto* header = reinterpret_cast<AllocationHeader*>(address) - 1;
    const auto epoch = activeEpoch.load();
    *header = {base, epoch, size};
    if (epoch != 0) {
        ++allocationCount;
        allocationBytes.fetch_add(size);
        const auto live = liveBytes.fetch_add(size) + size;
        auto peak = peakBytes.load();
        while (peak < live && !peakBytes.compare_exchange_weak(peak, live)) {
        }
    }
    return reinterpret_cast<void*>(address);
}
void Release(void* pointer) noexcept {
    if (!pointer) {
        return;
    }
    auto* header = static_cast<AllocationHeader*>(pointer) - 1;
    if (header->epoch != 0 && header->epoch == activeEpoch.load()) {
        liveBytes.fetch_sub(header->bytes);
    }
    std::free(header->base);
}
} // namespace

// This executable measures C++ allocation traffic only; malloc and driver heaps are excluded.
void* operator new(std::size_t size) {
    return Allocate(size, alignof(std::max_align_t));
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void* operator new(std::size_t size, std::align_val_t alignment) {
    return Allocate(size, static_cast<std::size_t>(alignment));
}
void* operator new[](std::size_t size, std::align_val_t alignment) {
    return ::operator new(size, alignment);
}
void operator delete(void* pointer) noexcept {
    Release(pointer);
}
void operator delete[](void* pointer) noexcept {
    Release(pointer);
}
void operator delete(void* pointer, std::size_t) noexcept {
    Release(pointer);
}
void operator delete[](void* pointer, std::size_t) noexcept {
    Release(pointer);
}
void operator delete(void* pointer, std::align_val_t) noexcept {
    Release(pointer);
}
void operator delete[](void* pointer, std::align_val_t) noexcept {
    Release(pointer);
}
void operator delete(void* pointer, std::size_t, std::align_val_t) noexcept {
    Release(pointer);
}
void operator delete[](void* pointer, std::size_t, std::align_val_t) noexcept {
    Release(pointer);
}

namespace duct::tests::allocation_probe {
auto IsAvailable() noexcept -> bool {
    return true;
}
void Begin() noexcept {
    allocationCount = 0;
    allocationBytes = 0;
    liveBytes = 0;
    peakBytes = 0;
    activeEpoch = ++nextEpoch;
}
auto Read() noexcept -> Sample {
    return {allocationCount.load(), allocationBytes.load(), peakBytes.load(), liveBytes.load()};
}
auto End() noexcept -> Sample {
    const auto sample = Read();
    activeEpoch = 0;
    return sample;
}
} // namespace duct::tests::allocation_probe

#endif
