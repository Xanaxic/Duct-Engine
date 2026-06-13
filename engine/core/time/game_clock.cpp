#include "game_clock.h"

#include "engine/core/error/assert.h"

#include <cmath>

namespace duct::time {

namespace {

[[nodiscard]] auto SanitizeDelta(float deltaSeconds) noexcept -> float {
    return std::isfinite(deltaSeconds) && deltaSeconds > 0.0F ? deltaSeconds : 0.0F;
}

[[nodiscard]] auto ValidateScale(float scale) noexcept -> float {
    if (!std::isfinite(scale) || scale < 0.0F) {
        Fatal("GameClock", "time scale must be finite and non-negative");
    }
    return scale;
}

} // namespace

void GameClock::SetPaused(bool paused) noexcept {
    paused_ = paused;
}

void GameClock::SetTimeScale(float scale) noexcept {
    timeScale_ = ValidateScale(scale);
}

auto GameClock::Advance(float rawDeltaSeconds) noexcept -> FrameDelta {
    const float rawSeconds = SanitizeDelta(rawDeltaSeconds);
    const float scaledSeconds = paused_ ? 0.0F : rawSeconds * timeScale_;
    totalGameSeconds_ += static_cast<double>(scaledSeconds);
    ++frameIndex_;

    return FrameDelta{
        .rawSeconds = rawSeconds,
        .scaledSeconds = scaledSeconds,
        .gameSeconds = totalGameSeconds_,
        .frameIndex = frameIndex_,
    };
}

void GameClock::Reset() noexcept {
    totalGameSeconds_ = 0.0;
    frameIndex_ = 0;
}

} // namespace duct::time
