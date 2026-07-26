#include "engine/platform/startup_presentation/startup_window_animation.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/startup_presentation/startup_window_internal.h"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace duct::startup_presentation::detail {
namespace {

[[nodiscard]] auto AnimationError(ErrorCode code, const char* message)
    -> Result<StartupAnimationFrame> {
    return Result<StartupAnimationFrame>::Err(code, message, ErrorSubsystem::Platform);
}

[[nodiscard]] auto ProgressFraction(const StartupSplashSnapshot& snapshot) noexcept -> double {
    return static_cast<double>(snapshot.progressNumerator) /
           static_cast<double>(snapshot.progressDenominator);
}

} // namespace

StartupWindowAnimation::StartupWindowAnimation(const StartupSplashSnapshot& snapshot,
                                               std::uint64_t monotonicMilliseconds) noexcept
    : epochMilliseconds_(monotonicMilliseconds),
      interpolationStartMilliseconds_(monotonicMilliseconds),
      interpolationStartProgress_(ProgressFraction(snapshot)),
      targetProgress_(ProgressFraction(snapshot)), targetNumerator_(snapshot.progressNumerator),
      targetDenominator_(snapshot.progressDenominator),
      activityWithinCurrentGate_(snapshot.activityWithinCurrentGate) {}

auto StartupWindowAnimation::Create(const StartupSplashSnapshot& snapshot,
                                    std::uint64_t monotonicMilliseconds)
    -> Result<StartupWindowAnimation> {
    auto validation = ValidateStartupSplashSnapshot(snapshot);
    if (validation.IsErr()) {
        return Result<StartupWindowAnimation>::Err(std::move(validation).TakeError());
    }
    return Result<StartupWindowAnimation>::Ok(
        StartupWindowAnimation(snapshot, monotonicMilliseconds));
}

auto StartupWindowAnimation::Update(const StartupSplashSnapshot& snapshot,
                                    std::uint64_t monotonicMilliseconds) -> Result<void> {
    auto validation = ValidateStartupSplashSnapshot(snapshot);
    if (validation.IsErr()) {
        return validation;
    }
    if (monotonicMilliseconds < epochMilliseconds_ ||
        monotonicMilliseconds < interpolationStartMilliseconds_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Startup animation time must not move backward",
                                 ErrorSubsystem::Platform);
    }

    const int comparison =
        CompareStartupProgress(snapshot.progressNumerator, snapshot.progressDenominator,
                               targetNumerator_, targetDenominator_);
    if (comparison < 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Startup animation progress must not regress",
                                 ErrorSubsystem::Platform);
    }

    auto current = Sample(monotonicMilliseconds);
    if (current.IsErr()) {
        return Result<void>::Err(std::move(current).TakeError());
    }
    const double nextTarget = ProgressFraction(snapshot);
    if (comparison > 0) {
        interpolationStartProgress_ = current.Unwrap().progressFillFraction;
        interpolationStartMilliseconds_ = monotonicMilliseconds;
        targetProgress_ = nextTarget;
    } else {
        // Equivalent rational representations must not create a one-ULP visual regression.
        targetProgress_ = std::max(targetProgress_, nextTarget);
    }
    targetNumerator_ = snapshot.progressNumerator;
    targetDenominator_ = snapshot.progressDenominator;
    activityWithinCurrentGate_ = snapshot.activityWithinCurrentGate;
    return Result<void>::Ok();
}

auto StartupWindowAnimation::Sample(std::uint64_t monotonicMilliseconds) const
    -> Result<StartupAnimationFrame> {
    if (monotonicMilliseconds < epochMilliseconds_ ||
        monotonicMilliseconds < interpolationStartMilliseconds_) {
        return AnimationError(ErrorCode::InvalidState,
                              "Startup animation time must not move backward");
    }

    const std::uint64_t epochElapsed = monotonicMilliseconds - epochMilliseconds_;
    const std::uint64_t interpolationElapsed =
        monotonicMilliseconds - interpolationStartMilliseconds_;
    double progress = targetProgress_;
    if (interpolationStartProgress_ < targetProgress_ &&
        interpolationElapsed < kStartupProgressInterpolationMilliseconds) {
        const double interpolation = static_cast<double>(interpolationElapsed) /
                                     static_cast<double>(kStartupProgressInterpolationMilliseconds);
        progress = interpolationStartProgress_ +
                   ((targetProgress_ - interpolationStartProgress_) * interpolation);
    }
    progress = std::clamp(progress, interpolationStartProgress_, targetProgress_);

    bool activityVisible = false;
    double activityStart = 0.0;
    double activityEnd = 0.0;
    float activityOpacity = 0.0F;
    if (activityWithinCurrentGate_ && targetNumerator_ < targetDenominator_) {
        activityStart = targetProgress_;
        activityEnd =
            static_cast<double>(targetNumerator_ + 1U) / static_cast<double>(targetDenominator_);
        // Legal uint64_t fractions can be closer than double can represent. Do not schedule and
        // draw a zero-width pulse when the exact next gate collapses in presentation precision.
        activityVisible = activityStart < activityEnd;
        if (activityVisible) {
            const std::uint64_t pulsePhase = epochElapsed % kStartupActivityPulsePeriodMilliseconds;
            const std::uint64_t halfPeriod = kStartupActivityPulsePeriodMilliseconds / 2U;
            const double triangle =
                pulsePhase <= halfPeriod
                    ? static_cast<double>(pulsePhase) / static_cast<double>(halfPeriod)
                    : static_cast<double>(kStartupActivityPulsePeriodMilliseconds - pulsePhase) /
                          static_cast<double>(halfPeriod);
            activityOpacity =
                kStartupActivityMinimumOpacity +
                static_cast<float>(
                    (kStartupActivityMaximumOpacity - kStartupActivityMinimumOpacity) * triangle);
        }
    }

    const bool interpolationActive = progress < targetProgress_;
    const std::uint64_t ellipsisRemainder = epochElapsed % kStartupEllipsisStepMilliseconds;
    // Derive the next absolute phase boundary rather than adding a fixed delay to the last draw.
    // A late native wait therefore skips missed samples without accumulating drift or catch-up
    // bursts.
    std::uint32_t nextTick =
        static_cast<std::uint32_t>(kStartupEllipsisStepMilliseconds - ellipsisRemainder);
    if (interpolationActive) {
        const std::uint32_t remaining = static_cast<std::uint32_t>(
            kStartupProgressInterpolationMilliseconds - interpolationElapsed);
        const auto interpolationPhase = static_cast<std::uint32_t>(
            interpolationElapsed % kStartupAnimationFrameIntervalMilliseconds);
        const std::uint32_t nextInterpolationFrame =
            kStartupAnimationFrameIntervalMilliseconds - interpolationPhase;
        nextTick = std::min(nextTick, std::min(remaining, nextInterpolationFrame));
    }
    if (activityVisible) {
        const auto activityFramePhase =
            static_cast<std::uint32_t>(epochElapsed % kStartupAnimationFrameIntervalMilliseconds);
        nextTick =
            std::min(nextTick, kStartupAnimationFrameIntervalMilliseconds - activityFramePhase);
    }
    return Result<StartupAnimationFrame>::Ok(StartupAnimationFrame{
        .statusEllipsisCount =
            static_cast<std::uint8_t>((epochElapsed / kStartupEllipsisStepMilliseconds) % 4U),
        .progressFillFraction = progress,
        .activityVisible = activityVisible,
        .activityStartFraction = activityStart,
        .activityEndFraction = activityEnd,
        .activityOpacity = activityOpacity,
        .nextTickMilliseconds = nextTick,
    });
}

} // namespace duct::startup_presentation::detail
