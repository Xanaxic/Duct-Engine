#pragma once

#include <cstdint>

namespace duct::time {

/// Supported simulation tick-rate range in Hz. The persisted config validation
/// boundary and this accumulator's sanitizer share this range; each keeps its
/// own invalid-value handling (Err at the config boundary, clamp here).
inline constexpr float kMinTickRateHz = 1.0F;
inline constexpr float kMaxTickRateHz = 1000.0F;

/// Pure fixed-timestep accumulator.
///
/// Decouples simulation rate from variable frame rate using the standard
/// accumulator pattern. This type owns no clock; callers feed it game-time
/// deltas via Advance().
///
/// Spiral-of-death protection: Advance() runs at most maxStepsPerFrame steps
/// and discards any leftover accumulated time beyond that budget.
class FixedStepAccumulator {
  public:
    /// \param tickRateHz Fixed simulation frequency in Hz. Non-finite values and
    /// values outside [kMinTickRateHz, kMaxTickRateHz] are clamped to the
    /// nearest bound.
    /// \param maxStepsPerFrame Upper bound on fixed steps run in one frame.
    /// Zero is clamped to one step.
    FixedStepAccumulator(float tickRateHz, std::uint32_t maxStepsPerFrame) noexcept;

    /// Feed one frame's elapsed game time. Negative or non-finite deltas are
    /// treated as zero by explicit policy.
    [[nodiscard]] auto Advance(float frameDeltaSeconds) noexcept -> std::uint32_t;

    /// Fixed step duration in seconds (1 / tickRate).
    [[nodiscard]] auto FixedDeltaSeconds() const noexcept -> float { return fixedDelta_; }

    /// Fraction in [0, 1) of a fixed step that has accumulated but not yet been
    /// consumed.
    [[nodiscard]] auto InterpolationAlpha() const noexcept -> float;

    /// Reset accumulated time to zero.
    void Reset() noexcept { accumulator_ = 0.0F; }

  private:
    float fixedDelta_;
    std::uint32_t maxStepsPerFrame_;
    float accumulator_ = 0.0F;
};

} // namespace duct::time
