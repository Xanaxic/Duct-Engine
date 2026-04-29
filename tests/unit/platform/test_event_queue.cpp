#include "engine/platform/event.h"

#include <cassert>
#include <cstddef>
#include <vector>

using namespace duct::platform;

// Helper: create a simple KeyDown event
static Event MakeKeyDownEvent(std::int32_t key) {
    Event e{};
    e.type = EventType::KeyDown;
    e.data.key.key = key;
    return e;
}

int main() {
    // Test 1: New queue is empty
    {
        EventQueue q(16);
        assert(q.IsEmpty());
        assert(q.GetCount() == 0);
        assert(q.GetCapacity() == 16);
    }

    // Test 2: Push event → Drain gets it
    {
        EventQueue q(16);
        Event e = MakeKeyDownEvent(65);
        auto ok = q.Push(e);
        assert(ok.IsOk());
        assert(!q.IsEmpty());
        assert(q.GetCount() == 1);

        auto events = q.Drain();
        assert(events.size() == 1);
        assert(events[0].type == EventType::KeyDown);
        assert(events[0].data.key.key == 65);
    }

    // Test 3: Push multiple → Drain returns all in order
    {
        EventQueue q(16);
        assert(q.Push(MakeKeyDownEvent(1)).IsOk());
        assert(q.Push(MakeKeyDownEvent(2)).IsOk());
        assert(q.Push(MakeKeyDownEvent(3)).IsOk());
        assert(q.GetCount() == 3);

        auto events = q.Drain();
        assert(events.size() == 3);
        assert(events[0].data.key.key == 1);
        assert(events[1].data.key.key == 2);
        assert(events[2].data.key.key == 3);
    }

    // Test 4: Drain clears queue
    {
        EventQueue q(16);
        assert(q.Push(MakeKeyDownEvent(1)).IsOk());
        auto first = q.Drain();
        assert(first.size() == 1);
        assert(q.IsEmpty());

        auto second = q.Drain();
        assert(second.empty());
    }

    // Test 5: Queue full behavior (overflow — reject new)
    {
        EventQueue q(4);
        assert(q.GetCapacity() == 4);

        assert(q.Push(MakeKeyDownEvent(1)).IsOk());
        assert(q.Push(MakeKeyDownEvent(2)).IsOk());
        assert(q.Push(MakeKeyDownEvent(3)).IsOk());
        assert(q.Push(MakeKeyDownEvent(4)).IsOk());
        assert(q.GetCount() == 4);

        // 5th push should fail (queue full, reject)
        auto ok = q.Push(MakeKeyDownEvent(5));
        assert(ok.IsErr());
        assert(q.GetCount() == 4);

        // Verify the 4 original events are intact
        auto events = q.Drain();
        assert(events.size() == 4);
        assert(events[0].data.key.key == 1);
        assert(events[3].data.key.key == 4);
    }

    // Test 6: Clear() empties queue
    {
        EventQueue q(16);
        assert(q.Push(MakeKeyDownEvent(1)).IsOk());
        assert(q.Push(MakeKeyDownEvent(2)).IsOk());
        assert(q.GetCount() == 2);

        q.Clear();
        assert(q.IsEmpty());
        assert(q.GetCount() == 0);

        auto events = q.Drain();
        assert(events.empty());
    }

    // Test 7: GetCount() / GetCapacity() correct
    {
        EventQueue q(32);
        assert(q.GetCapacity() == 32);
        assert(q.GetCount() == 0);

        assert(q.Push(MakeKeyDownEvent(1)).IsOk());
        assert(q.GetCount() == 1);

        assert(q.Push(MakeKeyDownEvent(2)).IsOk());
        assert(q.GetCount() == 2);

        (void)q.Drain();
        assert(q.GetCount() == 0);
        // Capacity unchanged after drain
        assert(q.GetCapacity() == 32);
    }

    // Test 8: Push with move semantics
    {
        EventQueue q(16);
        Event e = MakeKeyDownEvent(42);
        auto ok = q.Push(std::move(e));
        assert(ok.IsOk());
        assert(q.GetCount() == 1);

        auto events = q.Drain();
        assert(events.size() == 1);
        assert(events[0].data.key.key == 42);
    }

    // Test 9: Default capacity
    {
        EventQueue q; // default capacity
        assert(q.GetCapacity() == EventQueue::kDefaultCapacity);
        assert(q.IsEmpty());
    }

    // Test 10: Ring buffer wrap-around
    {
        EventQueue q(4);
        // Fill and drain multiple times to test wrap-around
        for (int cycle = 0; cycle < 5; ++cycle) {
            for (int i = 0; i < 4; ++i) {
                auto ok = q.Push(MakeKeyDownEvent(cycle * 10 + i));
                assert(ok.IsOk());
            }
            auto events = q.Drain();
            assert(events.size() == 4);
            for (int i = 0; i < 4; ++i) {
                assert(events[static_cast<std::size_t>(i)].data.key.key == cycle * 10 + i);
            }
        }
    }

    return 0;
}
