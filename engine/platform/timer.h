#pragma once

#include <chrono>
#include <cstdint>

namespace duct {
namespace platform {

class Timer {
public:
    Timer() noexcept;
    ~Timer() = default;

    Timer(const Timer&) = delete;
    auto operator=(const Timer&) -> Timer& = delete;
    Timer(Timer&&) = delete;
    auto operator=(Timer&&) -> Timer& = delete;

    void Reset();
    float Tick();
    float GetDeltaTime() const noexcept;
    float GetSmoothDeltaTime() const noexcept;
    double GetTotalTime() const noexcept;
    std::uint64_t GetFrameCount() const noexcept;

private:
    static constexpr float kMaxDeltaTime = 0.25f;
    static constexpr float kSmoothAlpha = 0.05f;

    std::uint64_t frameCount_ = 0;
    float deltaTime_ = 0.0f;
    float smoothDeltaTime_ = 0.0f;
    double totalTime_ = 0.0;
    bool firstTick_ = true;
    std::chrono::steady_clock::time_point lastTime_;
};

} // namespace platform
} // namespace duct
