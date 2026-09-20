#include "engine/application/window_resize_coalescer.h"

#include <chrono>
#include <gtest/gtest.h>

namespace {

using duct::app::WindowResizeCoalescer;
using duct::platform::Event;
using duct::platform::EventType;

[[nodiscard]] auto Resize(std::uint32_t width, std::uint32_t height) -> Event {
    Event event{};
    event.type = EventType::WindowFramebufferResize;
    event.data.windowFramebufferResize = {.width = width, .height = height};
    return event;
}

[[nodiscard]] auto SystemEvent(EventType type) -> Event {
    Event event{};
    event.type = type;
    return event;
}

TEST(WindowResizeCoalescer, CoalescesToLatestFramebufferExtent) {
    WindowResizeCoalescer coordinator;
    const auto now = WindowResizeCoalescer::Clock::time_point{};
    coordinator.Observe(Resize(800, 600));
    coordinator.Observe(Resize(900, 700));
    EXPECT_TRUE(coordinator.HasPendingExtent());

    const auto extent = coordinator.TakeReadyExtent(now);
    ASSERT_TRUE(extent.has_value());
    EXPECT_EQ(extent->width, 900u);
    EXPECT_EQ(extent->height, 700u);
    EXPECT_FALSE(coordinator.HasPendingExtent());
}

TEST(WindowResizeCoalescer, TracksCompletedEventPumpGeneration) {
    WindowResizeCoalescer coordinator;
    EXPECT_EQ(coordinator.EventPumpGeneration(), 0U);

    coordinator.CompleteEventPump();
    coordinator.CompleteEventPump();

    EXPECT_EQ(coordinator.EventPumpGeneration(), 2U);
}

TEST(WindowResizeCoalescer, InteractiveResizeIsIdempotentAndThrottlesRebuild) {
    WindowResizeCoalescer coordinator;
    const auto begin = SystemEvent(EventType::WindowInteractiveResizeBegin);
    coordinator.Observe(begin);
    coordinator.Observe(begin);
    EXPECT_TRUE(coordinator.IsInteractiveResize());

    const auto start = WindowResizeCoalescer::Clock::time_point{};
    coordinator.Observe(Resize(800, 600));
    EXPECT_TRUE(coordinator.TakeReadyExtent(start).has_value());
    coordinator.Observe(Resize(810, 610));
    EXPECT_FALSE(coordinator.TakeReadyExtent(start + std::chrono::milliseconds(10)).has_value());
    const auto throttled = coordinator.TakeReadyExtent(start + std::chrono::milliseconds(34));
    ASSERT_TRUE(throttled.has_value());
    EXPECT_EQ(throttled->width, 810u);
}

TEST(WindowResizeCoalescer, EndCommitsFinalExtentImmediately) {
    WindowResizeCoalescer coordinator;
    const auto start = WindowResizeCoalescer::Clock::time_point{};
    coordinator.Observe(SystemEvent(EventType::WindowInteractiveResizeBegin));
    coordinator.Observe(Resize(800, 600));
    ASSERT_TRUE(coordinator.TakeReadyExtent(start).has_value());
    coordinator.Observe(Resize(760, 624));
    coordinator.Observe(SystemEvent(EventType::WindowInteractiveResizeEnd));
    coordinator.Observe(SystemEvent(EventType::WindowInteractiveResizeEnd));

    EXPECT_FALSE(coordinator.IsInteractiveResize());
    const auto extent = coordinator.TakeReadyExtent(start + std::chrono::milliseconds(1));
    ASSERT_TRUE(extent.has_value());
    EXPECT_EQ(extent->width, 760u);
    EXPECT_EQ(extent->height, 624u);
}

TEST(WindowResizeCoalescer, IgnoresZeroExtent) {
    WindowResizeCoalescer coordinator;
    coordinator.Observe(Resize(0, 600));
    EXPECT_FALSE(
        coordinator.TakeReadyExtent(WindowResizeCoalescer::Clock::time_point{}).has_value());
}

TEST(WindowResizeCoalescer, MinimizePublishesZeroExtentAndIgnoresStaleResizeUntilRestore) {
    WindowResizeCoalescer coordinator;
    const auto start = WindowResizeCoalescer::Clock::time_point{};
    coordinator.Observe(SystemEvent(EventType::WindowInteractiveResizeBegin));
    coordinator.Observe(Resize(800, 600));
    ASSERT_TRUE(coordinator.TakeReadyExtent(start).has_value());
    coordinator.Observe(Resize(900, 700));
    coordinator.Observe(SystemEvent(EventType::WindowMinimized));
    coordinator.Observe(Resize(900, 700));
    coordinator.Observe(SystemEvent(EventType::WindowDisplayScaleChanged));

    const auto minimized = coordinator.TakeReadyExtent(start + std::chrono::milliseconds(1));
    ASSERT_TRUE(minimized.has_value());
    EXPECT_EQ(minimized->width, 0U);
    EXPECT_EQ(minimized->height, 0U);
    EXPECT_FALSE(coordinator.IsInteractiveResize());
    EXPECT_FALSE(coordinator.NeedsFramebufferExtentReconciliation());
    coordinator.Observe(Resize(900, 700));
    EXPECT_FALSE(coordinator.TakeReadyExtent(start).has_value());

    coordinator.Observe(SystemEvent(EventType::WindowRestored));
    EXPECT_TRUE(coordinator.NeedsFramebufferExtentReconciliation());
    coordinator.Observe(Resize(900, 700));
    const auto restored = coordinator.TakeReadyExtent(start);
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(restored->width, 900U);
    EXPECT_EQ(restored->height, 700U);
}

TEST(WindowResizeCoalescer, RestoreInSamePumpDiscardsPendingMinimizedExtent) {
    WindowResizeCoalescer coordinator;
    coordinator.Observe(SystemEvent(EventType::WindowMinimized));
    coordinator.Observe(SystemEvent(EventType::WindowRestored));
    EXPECT_TRUE(coordinator.NeedsFramebufferExtentReconciliation());
    EXPECT_FALSE(
        coordinator.TakeReadyExtent(WindowResizeCoalescer::Clock::time_point{}).has_value());
}

TEST(WindowResizeCoalescer, PrimaryRestoreRequestsLiveFramebufferReconciliation) {
    const duct::platform::WindowId primary{1, 4};
    WindowResizeCoalescer coordinator(primary);
    auto restored = SystemEvent(EventType::WindowRestored);
    restored.windowId = primary;

    coordinator.Observe(restored);

    EXPECT_TRUE(coordinator.NeedsFramebufferExtentReconciliation());
    EXPECT_TRUE(coordinator.NeedsFramebufferExtentReconciliation());
    coordinator.ConfirmFramebufferExtentReconciled();
    EXPECT_FALSE(coordinator.NeedsFramebufferExtentReconciliation());
}

TEST(WindowResizeCoalescer, SupplementalRestoreDoesNotRequestPrimaryReconciliation) {
    const duct::platform::WindowId primary{1, 4};
    const duct::platform::WindowId supplemental{2, 7};
    WindowResizeCoalescer coordinator(primary);
    auto restored = SystemEvent(EventType::WindowRestored);
    restored.windowId = supplemental;

    coordinator.Observe(restored);

    EXPECT_FALSE(coordinator.NeedsFramebufferExtentReconciliation());
}

TEST(WindowResizeCoalescer, PrimaryDisplayScaleChangeRequestsLiveFramebufferReconciliation) {
    const duct::platform::WindowId primary{1, 4};
    WindowResizeCoalescer coordinator(primary);
    auto scaled = SystemEvent(EventType::WindowDisplayScaleChanged);
    scaled.windowId = primary;
    scaled.data.windowDisplayScale.scale = 1.5F;

    coordinator.Observe(scaled);

    EXPECT_TRUE(coordinator.NeedsFramebufferExtentReconciliation());
    coordinator.ConfirmFramebufferExtentReconciled();
    EXPECT_FALSE(coordinator.NeedsFramebufferExtentReconciliation());
}

TEST(WindowResizeCoalescer, SupplementalDisplayScaleChangeDoesNotRequestPrimaryReconciliation) {
    const duct::platform::WindowId primary{1, 4};
    const duct::platform::WindowId supplemental{2, 7};
    WindowResizeCoalescer coordinator(primary);
    auto scaled = SystemEvent(EventType::WindowDisplayScaleChanged);
    scaled.windowId = supplemental;
    scaled.data.windowDisplayScale.scale = 1.25F;

    coordinator.Observe(scaled);

    EXPECT_FALSE(coordinator.NeedsFramebufferExtentReconciliation());
}

TEST(WindowResizeCoalescer, NonZeroResizeSupersedesRestoreReconciliationRequest) {
    const duct::platform::WindowId primary{1, 4};
    WindowResizeCoalescer coordinator(primary);
    auto restored = SystemEvent(EventType::WindowRestored);
    restored.windowId = primary;
    auto resized = Resize(1280, 720);
    resized.windowId = primary;

    coordinator.Observe(restored);
    coordinator.Observe(resized);

    EXPECT_FALSE(coordinator.NeedsFramebufferExtentReconciliation());
    const auto extent = coordinator.TakeReadyExtent(WindowResizeCoalescer::Clock::time_point{});
    ASSERT_TRUE(extent.has_value());
    EXPECT_EQ(extent->width, 1280U);
    EXPECT_EQ(extent->height, 720U);
}

TEST(WindowResizeCoalescer, IgnoresSupplementalWindowEvents) {
    const duct::platform::WindowId primary{1, 4};
    const duct::platform::WindowId supplemental{2, 7};
    WindowResizeCoalescer coordinator(primary);
    auto auxiliaryResize = Resize(640, 480);
    auxiliaryResize.windowId = supplemental;
    coordinator.Observe(auxiliaryResize);

    EXPECT_FALSE(
        coordinator.TakeReadyExtent(WindowResizeCoalescer::Clock::time_point{}).has_value());
    EXPECT_FALSE(coordinator.IsInteractiveResize());

    auto primaryResize = Resize(1920, 1080);
    primaryResize.windowId = primary;
    coordinator.Observe(primaryResize);
    const auto extent = coordinator.TakeReadyExtent(WindowResizeCoalescer::Clock::time_point{});
    ASSERT_TRUE(extent.has_value());
    EXPECT_EQ(extent->width, 1920U);
    EXPECT_EQ(extent->height, 1080U);
}

} // namespace
