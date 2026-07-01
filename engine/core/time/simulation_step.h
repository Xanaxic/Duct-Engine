#pragma once

#include <cstdint>

namespace duct::time {

/// One fixed-timestep simulation step's parameters, published by the game loop
/// as an ECS singleton so simulation systems can read a stable dt without
/// taking it as a parameter (System::OnUpdate is nullary by contract).
///
/// `fixedDeltaSeconds` is the constant simulation step duration (1 / tickRate).
/// `tick` is the monotonic simulation step index since startup; it is the
/// authoritative tick a networking layer reads for server-authoritative
/// simulation.
/// `interpolationAlpha` is the [0,1) fraction of a step accumulated but not yet
/// consumed, for a future render-side interpolation consumer. No system reads
/// alpha today — the field defines its producer/owner ahead of that work.
struct SimulationStep {
    float fixedDeltaSeconds = 0.0F;
    std::uint64_t tick = 0;
    float interpolationAlpha = 0.0F;
};

} // namespace duct::time
