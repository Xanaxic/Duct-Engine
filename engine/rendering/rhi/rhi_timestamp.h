#pragma once

#include "rhi_handles.h"
#include "rhi_types.h"

#include <cstdint>
#include <limits>
#include <span>

namespace duct::rhi {

struct TimestampQueryPoolDesc {
    std::uint32_t count = 0;
    const char* debugName = nullptr;
    GpuQueueClass queue = GpuQueueClass::Graphics;
};

struct TimestampCapabilities {
    bool supported = false;
    std::uint32_t validBits = 0;
    double periodNs = 0.0;
    bool calibrationAvailable = false;
};

// One native, non-blocking CPU/GPU clock correlation. cpuNs belongs to the backend's monotonic
// host clock (QPC on Windows, CLOCK_MONOTONIC on Linux), not wall-clock time or a GPU measurement.
struct TimestampClock {
    std::uint64_t gpuTicks = 0;
    std::uint64_t cpuNs = 0;
    std::uint64_t deviationNs = 0;
};

// Ranges recorded in one native list. A reset consumes the entire range, even if only a
// prefix was written and resolved. Only resolved queries can be read back.
struct TimestampQueryRange {
    TimestampQueryPoolHandle pool;
    std::uint32_t first = 0;
    std::uint32_t count = 0;
    bool resolved = false;

    [[nodiscard]] auto Contains(TimestampQueryPoolHandle handle, std::uint32_t start,
                                std::uint32_t length) const noexcept -> bool {
        return pool == handle && start >= first && start - first <= count &&
               length <= count - (start - first);
    }
    [[nodiscard]] auto Overlaps(const TimestampQueryRange& other) const noexcept -> bool {
        return pool == other.pool && first < other.first + other.count &&
               other.first < first + count;
    }
};

[[nodiscard]] inline auto TimestampRangesOverlap(std::span<const TimestampQueryRange> a,
                                                 std::span<const TimestampQueryRange> b) noexcept
    -> bool {
    for (const auto& left : a)
        for (const auto& right : b)
            if (left.Overlaps(right))
                return true;
    return false;
}

// Unsigned subtraction followed by masking also handles a counter rollover. The caller must
// measure intervals shorter than one counter period; validBits is in [1, 64].
[[nodiscard]] constexpr auto TimestampDeltaTicks(std::uint64_t begin, std::uint64_t end,
                                                 std::uint32_t validBits) noexcept
    -> std::uint64_t {
    const auto mask = validBits == 64 ? std::numeric_limits<std::uint64_t>::max()
                                      : (std::uint64_t{1} << validBits) - 1;
    return (end - begin) & mask;
}

[[nodiscard]] inline auto TimestampDeltaNs(std::uint64_t begin, std::uint64_t end,
                                           std::uint32_t validBits, double periodNs) noexcept
    -> double {
    return static_cast<double>(TimestampDeltaTicks(begin, end, validBits)) * periodNs;
}

// Correlation samples and measured ticks are close enough to disambiguate half a wrap.
[[nodiscard]] inline auto TimestampOffsetNs(std::uint64_t anchor, std::uint64_t tick,
                                            TimestampCapabilities caps) noexcept -> double {
    const auto forward = TimestampDeltaTicks(anchor, tick, caps.validBits);
    const auto half = std::uint64_t{1} << (caps.validBits - 1);
    if (forward < half)
        return static_cast<double>(forward) * caps.periodNs;
    return -TimestampDeltaNs(tick, anchor, caps.validBits, caps.periodNs);
}

[[nodiscard]] constexpr auto TimestampSegmentLength(std::uint32_t passLimit) noexcept
    -> std::uint32_t {
    return 2 + 2 * passLimit;
}

[[nodiscard]] constexpr auto TimestampSegmentFirst(std::uint32_t slot,
                                                   std::uint32_t passLimit) noexcept
    -> std::uint32_t {
    return slot * TimestampSegmentLength(passLimit);
}

} // namespace duct::rhi
