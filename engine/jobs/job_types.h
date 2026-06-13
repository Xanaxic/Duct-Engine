#pragma once

#include "engine/core/error/result.h"
#include "engine/core/memory/allocator.h"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace duct::jobs {

namespace detail {
class JobCounterAccess;
}

struct JobContext {
    std::uint32_t workerIndex = 0;
    memory::Allocator* scratchAllocator = nullptr;
};

struct JobSystemDesc {
    static constexpr std::size_t kDefaultScratchArenaBytes = 1024U * 1024U;

    std::uint32_t workerCount = 0;
    bool singleThread = false;
    std::size_t scratchArenaBytes = kDefaultScratchArenaBytes;
};

struct JobDesc {
    std::function<void(JobContext&)> body;
    const char* debugName = nullptr;
    bool mainThreadOnly = false;
};

struct ParallelForDesc {
    std::uint32_t count = 0;
    std::function<void(JobContext&, std::uint32_t, std::uint32_t)> body;
    std::uint32_t grainSize = 0;
    const char* debugName = nullptr;
};

// JobCounter is intentionally just {index, generation}. It never stores a third-party task
// pointer or self-queries completion; the owning JobSystem resolves it against its slot table.
class JobCounter {
  public:
    JobCounter() noexcept = default;

    [[nodiscard]] bool IsNull() const noexcept { return index_ == 0; }

  private:
    friend class detail::JobCounterAccess;
    friend class JobSystem;

    std::uint32_t index_ = 0;
    std::uint32_t generation_ = 0;
};

static_assert(sizeof(JobCounter) == 8, "JobCounter must stay an 8-byte pure value handle");

} // namespace duct::jobs
