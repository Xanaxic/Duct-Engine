#include "timer.h"

#include "engine/core/error/assert.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <ctime>
#endif

namespace duct::platform {

auto ReadMonotonicTimeNs() noexcept -> std::uint64_t {
#ifdef _WIN32
    LARGE_INTEGER counter{};
    LARGE_INTEGER frequency{};
    [[maybe_unused]] const bool sampled =
        QueryPerformanceCounter(&counter) && QueryPerformanceFrequency(&frequency);
    DUCT_ASSERT(sampled, "Native monotonic clock must be available");
    return static_cast<std::uint64_t>(static_cast<double>(counter.QuadPart) * 1.0e9 /
                                      static_cast<double>(frequency.QuadPart));
#else
    timespec value{};
    [[maybe_unused]] const auto sampled = clock_gettime(CLOCK_MONOTONIC, &value);
    DUCT_ASSERT(sampled == 0, "Native monotonic clock must be available");
    return static_cast<std::uint64_t>(value.tv_sec) * 1'000'000'000ULL +
           static_cast<std::uint64_t>(value.tv_nsec);
#endif
}

Timer::Timer() noexcept : lastTime_(std::chrono::steady_clock::now()) {}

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

    const double deltaSeconds = std::chrono::duration<double>(duration).count();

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
        smoothDeltaTime_ = (1.0f - kSmoothAlpha) * smoothDeltaTime_ + kSmoothAlpha * rawDelta;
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

} // namespace duct::platform
