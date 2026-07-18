#pragma once

#include <chrono>
#include <cstdint>

namespace duct::platform::detail {

enum class SdlResizeUserEventCode : std::int32_t {
    InteractiveBegin = 1,
    InteractiveEnd = 2,
    NonInteractiveTransition = 3,
};

enum class SdlResizeSignal : std::uint8_t {
    SizeChanged,
    NonInteractiveTransition,
};

enum class SdlResizeAction : std::uint8_t {
    None,
    BeginInteractive,
    EndInteractive,
};

class SdlResizeEventPolicy final {
  public:
    using Clock = std::chrono::steady_clock;

    void SuppressInitialConfigure(Clock::time_point now) noexcept;
    [[nodiscard]] auto Observe(SdlResizeSignal signal, Clock::time_point now,
                               bool primaryPointerButtonPressed = false) noexcept
        -> SdlResizeAction;
    [[nodiscard]] auto ObservePrimaryPointerButton(bool pressed) noexcept -> SdlResizeAction;
    [[nodiscard]] auto ObserveQuietPeriod(Clock::time_point now,
                                          Clock::duration quietPeriod) noexcept -> SdlResizeAction;

    [[nodiscard]] bool IsInteractive() const noexcept { return interactive_; }
    [[nodiscard]] bool IsSuppressed() const noexcept { return suppressed_; }

  private:
    Clock::time_point lastChange_{};
    bool hasChange_ = false;
    bool interactive_ = false;
    bool suppressed_ = false;
};

} // namespace duct::platform::detail
