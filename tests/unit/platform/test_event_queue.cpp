#include "engine/platform/event.h"

#include <cstddef>
#include <gtest/gtest.h>
#include <vector>

using namespace duct::platform;

// Helper: create a simple KeyDown event
static Event MakeKeyDownEvent(std::int32_t key) {
    Event e{};
    e.type = EventType::KeyDown;
    e.data.key.key = key;
    return e;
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
