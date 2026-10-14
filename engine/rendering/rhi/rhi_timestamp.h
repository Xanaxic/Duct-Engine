#pragma once

#include "rhi_handles.h"

#include <cstdint>
#include <limits>

namespace duct::rhi {

struct TimestampQueryPoolDesc {
    std::uint32_t count = 0;
    const char* debugName = nullptr;
};

// One native, non-blocking CPU/GPU clock correlation. cpuNs belongs to the backend's monotonic
// host clock (QPC on Windows, CLOCK_MONOTONIC on Linux), not wall-clock time or a GPU measurement.
struct TimestampClock {
    std::uint64_t gpuTicks = 0;
    std::uint64_t cpuNs = 0;
};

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
