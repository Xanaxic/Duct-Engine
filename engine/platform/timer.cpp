#include "timer.h"

namespace duct {
namespace platform {

Timer::Timer() noexcept
    : lastTime_(std::chrono::steady_clock::now()) {}

void Timer::Reset() {
    lastTime_ = std::chrono::steady_clock::now();
    totalTime_ = 0.0;
    deltaTime_ = 0.0f;
    smoothDeltaTime_ = 0.0f;
    frameCount_ = 0;
    firstTick_ = true;
}

float Timer::Tick() {
    const auto now = std::chrono::steady_clock::now();
    const auto duration = now - lastTime_;
    lastTime_ = now;

    const double deltaSeconds =
        std::chrono::duration<double>(duration).count();

    if (firstTick_) {
        firstTick_ = false;
        deltaTime_ = 0.0f;
        smoothDeltaTime_ = 0.0f;
        totalTime_ = 0.0;
        frameCount_ = 0;
        return 0.0f;
    }

    // Clamp delta to prevent physics explosion after debug breakpoints
    float rawDelta = static_cast<float>(deltaSeconds);
    if (rawDelta > kMaxDeltaTime) {
        rawDelta = kMaxDeltaTime;
    }

    deltaTime_ = rawDelta;
    totalTime_ += static_cast<double>(rawDelta);
    ++frameCount_;

    // Exponential moving average for smooth delta
    if (frameCount_ == 1) {
        smoothDeltaTime_ = rawDelta;
    } else {
        smoothDeltaTime_ =
            (1.0f - kSmoothAlpha) * smoothDeltaTime_ + kSmoothAlpha * rawDelta;
    }

    return deltaTime_;
}

float Timer::GetDeltaTime() const noexcept {
    return deltaTime_;
}

float Timer::GetSmoothDeltaTime() const noexcept {
    return smoothDeltaTime_;
}

double Timer::GetTotalTime() const noexcept {
    return totalTime_;
}

std::uint64_t Timer::GetFrameCount() const noexcept {
    return frameCount_;
}

} // namespace platform
} // namespace duct
