#pragma once

#include <cstdint>

namespace duct::time {

/// Per-frame time values derived from a physical steady-clock delta.
///
/// rawSeconds is the sanitized physical delta supplied by the caller.
/// scaledSeconds is rawSeconds after pause/time-scale policy.
/// gameSeconds is the accumulated scaled game time after this frame.
struct FrameDelta {
    float rawSeconds = 0.0F;
    float scaledSeconds = 0.0F;
    double gameSeconds = 0.0;
    std::uint64_t frameIndex = 0;
};

} // namespace duct::time
