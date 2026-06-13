#pragma once

#include "time_types.h"

namespace duct::time {

/// Game-time clock state derived from caller-supplied physical frame deltas.
///
/// The clock owns pause/time-scale policy but no physical clock source. Invalid
/// raw deltas become zero by explicit policy. A scale of 0.0F is the documented
/// pause-like state: raw time remains visible, scaled game time does not
/// advance. Negative or non-finite scales fail loudly.
class GameClock {
  public:
    void SetPaused(bool paused) noexcept;
    void SetTimeScale(float scale) noexcept;

    [[nodiscard]] auto IsPaused() const noexcept -> bool { return paused_; }
    [[nodiscard]] auto TimeScale() const noexcept -> float { return timeScale_; }
    [[nodiscard]] auto TotalGameSeconds() const noexcept -> double { return totalGameSeconds_; }

    [[nodiscard]] auto Advance(float rawDeltaSeconds) noexcept -> FrameDelta;
    void Reset() noexcept;

  private:
    bool paused_ = false;
    float timeScale_ = 1.0F;
    double totalGameSeconds_ = 0.0;
    std::uint64_t frameIndex_ = 0;
};

} // namespace duct::time
