#include "fixed_step_accumulator.h"

#include <cmath>

namespace duct::app {

namespace {

constexpr float kMinTickRateHz = 1.0F;
constexpr float kMaxTickRateHz = 1000.0F;

auto SanitizeTickRate(float tickRateHz) noexcept -> float {
    if (!std::isfinite(tickRateHz) || tickRateHz < kMinTickRateHz) {
        return kMinTickRateHz;
    }
    if (tickRateHz > kMaxTickRateHz) {
        return kMaxTickRateHz;
    }
    return tickRateHz;
}

} // namespace

FixedStepAccumulator::FixedStepAccumulator(float tickRateHz,
                                           std::uint32_t maxStepsPerFrame) noexcept
    : fixedDelta_(1.0F / SanitizeTickRate(tickRateHz)),
      maxStepsPerFrame_(maxStepsPerFrame == 0 ? 1U : maxStepsPerFrame) {}

auto FixedStepAccumulator::Advance(float frameDeltaSeconds) noexcept -> std::uint32_t {
    if (std::isfinite(frameDeltaSeconds) && frameDeltaSeconds > 0.0F) {
        accumulator_ += frameDeltaSeconds;
    }

    std::uint32_t steps = 0;
    while (accumulator_ >= fixedDelta_ && steps < maxStepsPerFrame_) {
        accumulator_ -= fixedDelta_;
        ++steps;
    }

    // Spiral-of-death guard: if we hit the step budget and time still remains,
    // discard it so the next frame does not inherit an ever-growing backlog.
    if (steps == maxStepsPerFrame_ && accumulator_ >= fixedDelta_) {
        accumulator_ = 0.0F;
    }

    return steps;
}

auto FixedStepAccumulator::InterpolationAlpha() const noexcept -> float {
    return accumulator_ / fixedDelta_;
}

} // namespace duct::app
