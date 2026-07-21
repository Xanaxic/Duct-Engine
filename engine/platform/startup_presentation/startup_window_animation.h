#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/startup_presentation/startup_window.h"

#include <cstdint>

namespace duct::startup_presentation::detail {

inline constexpr std::uint32_t kStartupAnimationFrameIntervalMilliseconds = 33;
inline constexpr std::uint32_t kStartupProgressInterpolationMilliseconds = 120;
inline constexpr std::uint32_t kStartupEllipsisStepMilliseconds = 400;
inline constexpr std::uint32_t kStartupActivityPulsePeriodMilliseconds = 800;
inline constexpr float kStartupActivityMinimumOpacity = 0.12F;
inline constexpr float kStartupActivityMaximumOpacity = 0.32F;

struct StartupAnimationFrame final {
    std::uint8_t statusEllipsisCount = 0;
    double progressFillFraction = 0.0;
    bool activityVisible = false;
    double activityStartFraction = 0.0;
    double activityEndFraction = 0.0;
    float activityOpacity = 0.0F;
    std::uint32_t nextTickMilliseconds = kStartupEllipsisStepMilliseconds;
};

// Pure monotonic visual-state owner. It does not read a clock or draw; callers supply a monotonic
// millisecond timestamp, which keeps interpolation and scheduling deterministic in tests.
class StartupWindowAnimation final {
  public:
    [[nodiscard]] static auto Create(const StartupSplashSnapshot& snapshot,
                                     std::uint64_t monotonicMilliseconds)
        -> Result<StartupWindowAnimation>;

    [[nodiscard]] auto Update(const StartupSplashSnapshot& snapshot,
                              std::uint64_t monotonicMilliseconds) -> Result<void>;
    [[nodiscard]] auto Sample(std::uint64_t monotonicMilliseconds) const
        -> Result<StartupAnimationFrame>;

  private:
    StartupWindowAnimation(const StartupSplashSnapshot& snapshot,
                           std::uint64_t monotonicMilliseconds) noexcept;

    std::uint64_t epochMilliseconds_ = 0;
    std::uint64_t interpolationStartMilliseconds_ = 0;
    double interpolationStartProgress_ = 0.0;
    double targetProgress_ = 0.0;
    std::uint64_t targetNumerator_ = 0;
    std::uint64_t targetDenominator_ = 1;
    bool activityWithinCurrentGate_ = false;
};

} // namespace duct::startup_presentation::detail
