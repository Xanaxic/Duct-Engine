#pragma once

#include <cstdint>

namespace duct::app {

/// Pure fixed-timestep accumulator for the game loop.
///
/// Decouples the simulation rate from the variable render/display rate using
/// the standard accumulator pattern (Gaffer-on-Games "Fix Your Timestep").
/// Rendering stays variable-rate; this only governs how many fixed simulation
/// steps a given frame should run.
///
/// This type is intentionally pure (no engine dependencies, no time source) so
/// the stepping math can be unit-tested in isolation. The game loop owns the
/// real Timer and feeds it frame deltas via Advance().
///
/// Spiral-of-death protection: Advance() runs at most maxStepsPerFrame steps
/// and discards any leftover accumulated time beyond that budget, so a frame
/// that is slower than the budget can never make the next frame request even
/// more steps. The platform Timer additionally clamps raw frame deltas, giving
/// a second independent guard.
class FixedStepAccumulator {
  public:
    /// \param tickRateHz   Fixed simulation frequency in Hz (must be > 0).
    /// \param maxStepsPerFrame Upper bound on fixed steps run in one frame
    ///                     (must be > 0). Leftover time beyond this budget is
    ///                     dropped to bound the spiral of death.
    FixedStepAccumulator(float tickRateHz, std::uint32_t maxStepsPerFrame) noexcept;

    /// Feed one frame's elapsed wall-clock time. Accumulates it and returns how
    /// many fixed steps the caller should run this frame (clamped to the
    /// per-frame budget). Negative or non-finite deltas are treated as zero.
    [[nodiscard]] auto Advance(float frameDeltaSeconds) noexcept -> std::uint32_t;

    /// Fixed step duration in seconds (1 / tickRate). This is the dt that each
    /// fixed step represents and should be passed to dt-consuming systems.
    [[nodiscard]] auto FixedDeltaSeconds() const noexcept -> float { return fixedDelta_; }

    /// Fraction in [0, 1) of a fixed step that has accumulated but not yet been
    /// consumed. Render interpolation between the previous and current
    /// simulation state should use this alpha. (No interpolation consumers
    /// exist yet; exposed now so the loop need not change when they arrive.)
    [[nodiscard]] auto InterpolationAlpha() const noexcept -> float;

    /// Reset accumulated time to zero (e.g. after a long stall or scene load).
    void Reset() noexcept { accumulator_ = 0.0F; }

  private:
    float fixedDelta_;
    std::uint32_t maxStepsPerFrame_;
    float accumulator_ = 0.0F;
};

} // namespace duct::app
