#include "engine/platform/sdl3/resize_event_policy_sdl3_internal.h"

#include <gtest/gtest.h>

#include <chrono>

namespace {

using duct::platform::detail::SdlResizeAction;
using duct::platform::detail::SdlResizeEventPolicy;
using duct::platform::detail::SdlResizeSignal;

constexpr auto kQuietPeriod = std::chrono::milliseconds(120);

TEST(SdlResizeEventPolicy, InitialConfigureDoesNotBecomeInteractiveResize) {
    SdlResizeEventPolicy policy;
    const auto start = SdlResizeEventPolicy::Clock::time_point{};

    policy.SuppressInitialConfigure(start);
    EXPECT_EQ(
        policy.Observe(SdlResizeSignal::SizeChanged, start + std::chrono::milliseconds(1), true),
        SdlResizeAction::None);
    EXPECT_TRUE(policy.IsSuppressed());
    EXPECT_EQ(policy.ObserveQuietPeriod(start + std::chrono::milliseconds(122), kQuietPeriod),
              SdlResizeAction::None);
    EXPECT_FALSE(policy.IsSuppressed());

    EXPECT_EQ(
        policy.Observe(SdlResizeSignal::SizeChanged, start + std::chrono::milliseconds(123), true),
        SdlResizeAction::BeginInteractive);
    EXPECT_EQ(policy.ObserveQuietPeriod(start + std::chrono::milliseconds(244), kQuietPeriod),
              SdlResizeAction::None);
    EXPECT_TRUE(policy.IsInteractive());
    EXPECT_EQ(policy.ObservePrimaryPointerButton(false), SdlResizeAction::EndInteractive);
}

TEST(SdlResizeEventPolicy, NonInteractiveTransitionSuppressesItsResizeBurst) {
    SdlResizeEventPolicy policy;
    const auto start = SdlResizeEventPolicy::Clock::time_point{};

    EXPECT_EQ(policy.Observe(SdlResizeSignal::NonInteractiveTransition, start),
              SdlResizeAction::None);
    EXPECT_EQ(policy.Observe(SdlResizeSignal::SizeChanged, start + std::chrono::milliseconds(10)),
              SdlResizeAction::None);
    EXPECT_EQ(policy.Observe(SdlResizeSignal::SizeChanged, start + std::chrono::milliseconds(20)),
              SdlResizeAction::None);
    EXPECT_EQ(policy.ObserveQuietPeriod(start + std::chrono::milliseconds(141), kQuietPeriod),
              SdlResizeAction::None);
    EXPECT_FALSE(policy.IsInteractive());
    EXPECT_FALSE(policy.IsSuppressed());
}

TEST(SdlResizeEventPolicy, NonInteractiveTransitionClosesActiveInteractiveResize) {
    SdlResizeEventPolicy policy;
    const auto start = SdlResizeEventPolicy::Clock::time_point{};

    EXPECT_EQ(policy.Observe(SdlResizeSignal::SizeChanged, start, true),
              SdlResizeAction::BeginInteractive);
    EXPECT_EQ(policy.Observe(SdlResizeSignal::NonInteractiveTransition,
                             start + std::chrono::milliseconds(10)),
              SdlResizeAction::EndInteractive);
    EXPECT_FALSE(policy.IsInteractive());
    EXPECT_TRUE(policy.IsSuppressed());
}

TEST(SdlResizeEventPolicy, SizeChangeWithoutPressedPrimaryPointerDoesNotBeginInteraction) {
    SdlResizeEventPolicy policy;
    const auto start = SdlResizeEventPolicy::Clock::time_point{};

    EXPECT_EQ(policy.Observe(SdlResizeSignal::SizeChanged, start, false), SdlResizeAction::None);
    EXPECT_FALSE(policy.IsInteractive());
}

TEST(SdlResizeEventPolicy, QuietPeriodCannotEndInteractionWhilePrimaryPointerRemainsPressed) {
    SdlResizeEventPolicy policy;
    const auto start = SdlResizeEventPolicy::Clock::time_point{};

    EXPECT_EQ(policy.Observe(SdlResizeSignal::SizeChanged, start, true),
              SdlResizeAction::BeginInteractive);
    EXPECT_EQ(policy.ObserveQuietPeriod(start + std::chrono::seconds(5), kQuietPeriod),
              SdlResizeAction::None);
    EXPECT_TRUE(policy.IsInteractive());
    EXPECT_EQ(policy.ObservePrimaryPointerButton(true), SdlResizeAction::None);
    EXPECT_TRUE(policy.IsInteractive());
}

TEST(SdlResizeEventPolicy, PrimaryPointerReleaseEndsInteractionExactlyOnce) {
    SdlResizeEventPolicy policy;
    const auto start = SdlResizeEventPolicy::Clock::time_point{};

    ASSERT_EQ(policy.Observe(SdlResizeSignal::SizeChanged, start, true),
              SdlResizeAction::BeginInteractive);
    EXPECT_EQ(policy.ObservePrimaryPointerButton(false), SdlResizeAction::EndInteractive);
    EXPECT_EQ(policy.ObservePrimaryPointerButton(false), SdlResizeAction::None);
    EXPECT_FALSE(policy.IsInteractive());
}

} // namespace
