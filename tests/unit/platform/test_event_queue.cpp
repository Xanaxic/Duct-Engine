#include "engine/platform/event.h"

#include <array>
#include <cstddef>
#include <gtest/gtest.h>
#include <limits>
#include <string>
#include <vector>

using namespace duct::platform;

// Helper: create a simple KeyDown event
static Event MakeKeyDownEvent(std::int32_t key, WindowId windowId = {}) {
    Event e{};
    e.type = EventType::KeyDown;
    e.windowId = windowId;
    e.data.key.key = key;
    return e;
}

static Event MakeResizeEvent(WindowId windowId, std::uint32_t width, std::uint32_t height) {
    Event event{};
    event.type = EventType::WindowResize;
    event.windowId = windowId;
    event.data.windowResize = {.width = width, .height = height};
    return event;
}

static Event MakeMouseMoveEvent(WindowId windowId, float x, float y, float dx, float dy) {
    Event event{};
    event.type = EventType::MouseMove;
    event.windowId = windowId;
    event.data.mouseMove.position.local = {.x = x, .y = y};
    event.data.mouseMove.position.hasLocal = true;
    event.data.mouseMove.dx = dx;
    event.data.mouseMove.dy = dy;
    return event;
}

TEST(EventQueue, MigratedCases) {
    // Test 1: New queue is empty
    {
        EventQueue q(16);
        EXPECT_TRUE(q.IsEmpty());
        EXPECT_TRUE(q.GetCount() == 0);
        EXPECT_TRUE(q.GetCapacity() == 16);
    }

    // Test 2: Push event → Drain gets it
    {
        EventQueue q(16);
        Event e = MakeKeyDownEvent(65);
        auto ok = q.Push(e);
        EXPECT_TRUE(ok.IsOk());
        EXPECT_TRUE(!q.IsEmpty());
        EXPECT_TRUE(q.GetCount() == 1);
        auto events = q.Drain();
        EXPECT_TRUE(events.size() == 1);
        EXPECT_TRUE(events[0].type == EventType::KeyDown);
        EXPECT_TRUE(events[0].data.key.key == 65);
    }

    // Test 3: Push multiple → Drain returns all in order
    {
        EventQueue q(16);
        EXPECT_TRUE(q.Push(MakeKeyDownEvent(1)).IsOk());
        EXPECT_TRUE(q.Push(MakeKeyDownEvent(2)).IsOk());
        EXPECT_TRUE(q.Push(MakeKeyDownEvent(3)).IsOk());
        EXPECT_TRUE(q.GetCount() == 3);
        auto events = q.Drain();
        EXPECT_TRUE(events.size() == 3);
        EXPECT_TRUE(events[0].data.key.key == 1);
        EXPECT_TRUE(events[1].data.key.key == 2);
        EXPECT_TRUE(events[2].data.key.key == 3);
    }

    // Test 4: Drain clears queue
    {
        EventQueue q(16);
        EXPECT_TRUE(q.Push(MakeKeyDownEvent(1)).IsOk());
        auto first = q.Drain();
        EXPECT_TRUE(first.size() == 1);
        EXPECT_TRUE(q.IsEmpty());
        auto second = q.Drain();
        EXPECT_TRUE(second.empty());
    }

    // Test 5: Queue full behavior (overflow — reject new)
    {
        EventQueue q(4);
        EXPECT_TRUE(q.GetCapacity() == 4);
        EXPECT_TRUE(q.Push(MakeKeyDownEvent(1)).IsOk());
        EXPECT_TRUE(q.Push(MakeKeyDownEvent(2)).IsOk());
        EXPECT_TRUE(q.Push(MakeKeyDownEvent(3)).IsOk());
        EXPECT_TRUE(q.Push(MakeKeyDownEvent(4)).IsOk());
        EXPECT_TRUE(q.GetCount() == 4);
        // 5th push should fail (queue full, reject)
        auto ok = q.Push(MakeKeyDownEvent(5));
        EXPECT_TRUE(ok.IsErr());
        EXPECT_TRUE(q.GetCount() == 4);
        // Verify the 4 original events are intact
        auto events = q.Drain();
        EXPECT_TRUE(events.size() == 4);
        EXPECT_TRUE(events[0].data.key.key == 1);
        EXPECT_TRUE(events[3].data.key.key == 4);
    }

    // Test 6: Clear() empties queue
    {
        EventQueue q(16);
        EXPECT_TRUE(q.Push(MakeKeyDownEvent(1)).IsOk());
        EXPECT_TRUE(q.Push(MakeKeyDownEvent(2)).IsOk());
        EXPECT_TRUE(q.GetCount() == 2);
        q.Clear();
        EXPECT_TRUE(q.IsEmpty());
        EXPECT_TRUE(q.GetCount() == 0);
        auto events = q.Drain();
        EXPECT_TRUE(events.empty());
    }

    // Test 7: GetCount() / GetCapacity() correct
    {
        EventQueue q(32);
        EXPECT_TRUE(q.GetCapacity() == 32);
        EXPECT_TRUE(q.GetCount() == 0);
        EXPECT_TRUE(q.Push(MakeKeyDownEvent(1)).IsOk());
        EXPECT_TRUE(q.GetCount() == 1);
        EXPECT_TRUE(q.Push(MakeKeyDownEvent(2)).IsOk());
        EXPECT_TRUE(q.GetCount() == 2);
        (void)q.Drain();
        EXPECT_TRUE(q.GetCount() == 0);
        // Capacity unchanged after drain
        EXPECT_TRUE(q.GetCapacity() == 32);
    }

    // Test 8: Push with move semantics
    {
        EventQueue q(16);
        Event e = MakeKeyDownEvent(42);
        auto ok = q.Push(std::move(e));
        EXPECT_TRUE(ok.IsOk());
        EXPECT_TRUE(q.GetCount() == 1);
        auto events = q.Drain();
        EXPECT_TRUE(events.size() == 1);
        EXPECT_TRUE(events[0].data.key.key == 42);
    }

    // Test 9: Default capacity
    {
        EventQueue q; // default capacity
        EXPECT_TRUE(q.GetCapacity() == EventQueue::kDefaultCapacity);
        EXPECT_TRUE(q.IsEmpty());
    }

    // Test 10: Ring buffer wrap-around
    {
        EventQueue q(4);
        // Fill and drain multiple times to test wrap-around
        for (int cycle = 0; cycle < 5; ++cycle) {
            for (int i = 0; i < 4; ++i) {
                auto ok = q.Push(MakeKeyDownEvent(cycle * 10 + i));
                EXPECT_TRUE(ok.IsOk());
            }
            auto events = q.Drain();
            EXPECT_TRUE(events.size() == 4);
            for (int i = 0; i < 4; ++i) {
                EXPECT_TRUE(events[static_cast<std::size_t>(i)].data.key.key == cycle * 10 + i);
            }
        }
    }
}

TEST(EventQueue, CoalescingWhitelistIsExactAndTargetScoped) {
    constexpr WindowId kFirstWindow{.index = 1, .generation = 7};
    constexpr WindowId kSecondWindow{.index = 2, .generation = 7};
    constexpr std::array kCoalescibleTypes{
        EventType::WindowMoved,
        EventType::WindowResize,
        EventType::WindowFramebufferResize,
        EventType::WindowDisplayScaleChanged,
        EventType::MouseMove,
    };
    constexpr std::array kBarrierTypes{
        EventType::Quit,
        EventType::WindowClose,
        EventType::WindowInteractiveResizeBegin,
        EventType::WindowInteractiveResizeEnd,
        EventType::WindowFocus,
        EventType::KeyDown,
        EventType::KeyUp,
        EventType::MouseButtonDown,
        EventType::MouseButtonUp,
        EventType::MouseWheel,
        EventType::TextInput,
        EventType::WindowPointerEnter,
        EventType::WindowPointerLeave,
        EventType::WindowMinimized,
        EventType::WindowRestored,
    };

    for (const EventType type : kCoalescibleTypes) {
        EventQueue queue(2);
        Event first{};
        first.type = type;
        first.windowId = kFirstWindow;
        Event second = first;
        EXPECT_TRUE(queue.PushCoalescing(first).IsOk());
        EXPECT_TRUE(queue.PushCoalescing(second).IsOk());
        EXPECT_EQ(queue.GetCount(), 1U) << "event type=" << static_cast<int>(type);
    }

    for (const EventType type : kBarrierTypes) {
        EventQueue queue(2);
        Event first{};
        first.type = type;
        first.windowId = type == EventType::Quit ? WindowId{} : kFirstWindow;
        Event second = first;
        EXPECT_TRUE(queue.PushCoalescing(first).IsOk());
        EXPECT_TRUE(queue.PushCoalescing(second).IsOk());
        EXPECT_EQ(queue.GetCount(), 2U) << "event type=" << static_cast<int>(type);
    }

    EventQueue targetScoped(4);
    EXPECT_TRUE(targetScoped.PushCoalescing(MakeResizeEvent(kFirstWindow, 100, 100)).IsOk());
    EXPECT_TRUE(targetScoped.PushCoalescing(MakeResizeEvent(kSecondWindow, 200, 200)).IsOk());
    EXPECT_EQ(targetScoped.GetCount(), 2U);

    EventQueue invalidTarget(2);
    Event invalidMove{};
    invalidMove.type = EventType::WindowMoved;
    EXPECT_TRUE(invalidTarget.PushCoalescing(invalidMove).IsOk());
    EXPECT_TRUE(invalidTarget.PushCoalescing(invalidMove).IsOk());
    EXPECT_EQ(invalidTarget.GetCount(), 2U);
}

TEST(EventQueue, CoalescingKeepsLatestPayloadForEveryWindowFact) {
    constexpr WindowId kWindow{.index = 2, .generation = 9};
    EventQueue queue(4);

    Event moved{};
    moved.type = EventType::WindowMoved;
    moved.windowId = kWindow;
    moved.data.windowMoved = {.x = 10, .y = 20};
    EXPECT_TRUE(queue.PushCoalescing(moved).IsOk());
    moved.data.windowMoved = {.x = -30, .y = 40};
    EXPECT_TRUE(queue.PushCoalescing(moved).IsOk());

    Event framebuffer{};
    framebuffer.type = EventType::WindowFramebufferResize;
    framebuffer.windowId = kWindow;
    framebuffer.data.windowFramebufferResize = {.width = 100, .height = 200};
    EXPECT_TRUE(queue.PushCoalescing(framebuffer).IsOk());
    framebuffer.data.windowFramebufferResize = {.width = 300, .height = 400};
    EXPECT_TRUE(queue.PushCoalescing(framebuffer).IsOk());

    Event scale{};
    scale.type = EventType::WindowDisplayScaleChanged;
    scale.windowId = kWindow;
    scale.data.windowDisplayScale.scale = 1.0F;
    EXPECT_TRUE(queue.PushCoalescing(scale).IsOk());
    scale.data.windowDisplayScale.scale = 2.0F;
    EXPECT_TRUE(queue.PushCoalescing(scale).IsOk());

    const auto events = queue.Drain();
    ASSERT_EQ(events.size(), 3U);
    EXPECT_EQ(events[0].type, EventType::WindowMoved);
    EXPECT_EQ(events[0].data.windowMoved.x, -30);
    EXPECT_EQ(events[0].data.windowMoved.y, 40);
    EXPECT_EQ(events[1].type, EventType::WindowFramebufferResize);
    EXPECT_EQ(events[1].data.windowFramebufferResize.width, 300U);
    EXPECT_EQ(events[1].data.windowFramebufferResize.height, 400U);
    EXPECT_EQ(events[2].type, EventType::WindowDisplayScaleChanged);
    EXPECT_FLOAT_EQ(events[2].data.windowDisplayScale.scale, 2.0F);
}

TEST(EventQueue, CoalescingPreservesLastOccurrenceOrderAndSequenceBarriers) {
    constexpr WindowId kFirstWindow{.index = 3, .generation = 11};
    constexpr WindowId kSecondWindow{.index = 4, .generation = 11};

    EventQueue queue(4);
    EXPECT_TRUE(queue.Push(MakeKeyDownEvent(99, kFirstWindow)).IsOk());
    (void)queue.Drain(); // Leave the ring indices wrapped away from zero.

    EXPECT_TRUE(queue.PushCoalescing(MakeResizeEvent(kFirstWindow, 100, 100)).IsOk());
    EXPECT_TRUE(queue.PushCoalescing(MakeResizeEvent(kSecondWindow, 200, 200)).IsOk());
    EXPECT_TRUE(queue.PushCoalescing(MakeResizeEvent(kFirstWindow, 300, 300)).IsOk());

    auto events = queue.Drain();
    ASSERT_EQ(events.size(), 2U);
    EXPECT_EQ(events[0].windowId, kSecondWindow);
    EXPECT_EQ(events[0].data.windowResize.width, 200U);
    EXPECT_EQ(events[1].windowId, kFirstWindow);
    EXPECT_EQ(events[1].data.windowResize.width, 300U);

    EXPECT_TRUE(queue.PushCoalescing(MakeResizeEvent(kFirstWindow, 400, 400)).IsOk());
    EXPECT_TRUE(queue.PushCoalescing(MakeKeyDownEvent(1, kFirstWindow)).IsOk());
    EXPECT_TRUE(queue.PushCoalescing(MakeResizeEvent(kFirstWindow, 500, 500)).IsOk());
    events = queue.Drain();
    ASSERT_EQ(events.size(), 3U);
    EXPECT_EQ(events[0].data.windowResize.width, 400U);
    EXPECT_EQ(events[1].type, EventType::KeyDown);
    EXPECT_EQ(events[2].data.windowResize.width, 500U);
}

TEST(EventQueue, MouseMoveKeepsLatestPositionAndAccumulatesOnlyFiniteRelativeDelta) {
    constexpr WindowId kWindow{.index = 5, .generation = 13};

    EventQueue queue(4);
    EXPECT_TRUE(
        queue.PushCoalescing(MakeMouseMoveEvent(kWindow, 10.0F, 20.0F, 1.5F, -2.0F)).IsOk());
    EXPECT_TRUE(queue.PushCoalescing(MakeMouseMoveEvent(kWindow, 30.0F, 40.0F, 2.0F, 3.0F)).IsOk());

    auto events = queue.Drain();
    ASSERT_EQ(events.size(), 1U);
    EXPECT_TRUE(events[0].data.mouseMove.position.hasLocal);
    EXPECT_FLOAT_EQ(events[0].data.mouseMove.position.local.x, 30.0F);
    EXPECT_FLOAT_EQ(events[0].data.mouseMove.position.local.y, 40.0F);
    EXPECT_FLOAT_EQ(events[0].data.mouseMove.dx, 3.5F);
    EXPECT_FLOAT_EQ(events[0].data.mouseMove.dy, 1.0F);

    const float maximum = std::numeric_limits<float>::max();
    EXPECT_TRUE(
        queue.PushCoalescing(MakeMouseMoveEvent(kWindow, 1.0F, 1.0F, maximum, 0.0F)).IsOk());
    EXPECT_TRUE(
        queue.PushCoalescing(MakeMouseMoveEvent(kWindow, 2.0F, 2.0F, maximum, 0.0F)).IsOk());
    EXPECT_EQ(queue.GetCount(), 2U);
}

TEST(EventQueue, FullQueueCoalescesMatchingSlotOrReturnsActionableBudgetError) {
    constexpr WindowId kFirstWindow{.index = 8, .generation = 21};
    constexpr WindowId kSecondWindow{.index = 9, .generation = 21};

    EventQueue queue(2);
    EXPECT_TRUE(queue.PushCoalescing(MakeResizeEvent(kFirstWindow, 100, 100)).IsOk());
    EXPECT_TRUE(queue.PushCoalescing(MakeResizeEvent(kSecondWindow, 200, 200)).IsOk());
    EXPECT_TRUE(queue.PushCoalescing(MakeResizeEvent(kFirstWindow, 300, 300)).IsOk());
    EXPECT_EQ(queue.GetCount(), 2U);

    auto overflow = queue.PushCoalescing(MakeKeyDownEvent(7, kFirstWindow));
    ASSERT_TRUE(overflow.IsErr());
    EXPECT_EQ(overflow.GetError().Code(), duct::ErrorCode::PoolExhausted);
    const std::string message{overflow.GetError().Message()};
    EXPECT_NE(message.find("type=KeyDown"), std::string::npos);
    EXPECT_NE(message.find("window={index=8,generation=21}"), std::string::npos);
    EXPECT_NE(message.find("count=2"), std::string::npos);
    EXPECT_NE(message.find("capacity=2"), std::string::npos);

    const auto events = queue.Drain();
    ASSERT_EQ(events.size(), 2U);
    EXPECT_EQ(events[0].windowId, kSecondWindow);
    EXPECT_EQ(events[1].windowId, kFirstWindow);
    EXPECT_EQ(events[1].data.windowResize.width, 300U);
}
