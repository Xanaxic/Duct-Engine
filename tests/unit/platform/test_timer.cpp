#include "engine/platform/timer.h"

#include <cassert>
#include <chrono>
#include <thread>

int main() {
    // Test 1: Default construction and initial state
    {
        duct::platform::Timer timer;
        assert(timer.GetFrameCount() == 0);
        assert(timer.GetDeltaTime() == 0.0f);
        assert(timer.GetSmoothDeltaTime() == 0.0f);
        assert(timer.GetTotalTime() == 0.0);
    }

    // Test 2: First Tick returns 0
    {
        duct::platform::Timer timer;
        float dt = timer.Tick();
        assert(dt == 0.0f);
        assert(timer.GetFrameCount() == 0);
    }

    // Test 3: Subsequent Ticks return positive delta
    {
        duct::platform::Timer timer;
        timer.Tick(); // first tick = 0
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        float dt = timer.Tick();
        assert(dt > 0.0f);
        assert(dt <= 0.25f); // clamped
        assert(timer.GetFrameCount() == 1);
        assert(timer.GetDeltaTime() == dt);
    }

    // Test 4: Frame count is monotonic
    {
        duct::platform::Timer timer;
        timer.Tick(); // frame 0
        std::uint64_t prev = timer.GetFrameCount();
        for (int i = 0; i < 5; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            timer.Tick();
            assert(timer.GetFrameCount() > prev);
            prev = timer.GetFrameCount();
        }
        assert(timer.GetFrameCount() == 5);
    }

    // Test 5: Total time accumulates
    {
        duct::platform::Timer timer;
        timer.Tick(); // first tick
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        timer.Tick();
        assert(timer.GetTotalTime() > 0.0);
        assert(timer.GetTotalTime() <= 0.25);
    }

    // Test 6: Reset clears state
    {
        duct::platform::Timer timer;
        timer.Tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        timer.Tick();
        assert(timer.GetFrameCount() > 0);

        timer.Reset();
        assert(timer.GetFrameCount() == 0);
        assert(timer.GetDeltaTime() == 0.0f);
        assert(timer.GetSmoothDeltaTime() == 0.0f);
        assert(timer.GetTotalTime() == 0.0);

        // After reset, first tick should return 0 again
        float dt = timer.Tick();
        assert(dt == 0.0f);
    }

    // Test 7: Smooth delta time converges
    {
        duct::platform::Timer timer;
        timer.Tick(); // first tick = 0
        float lastSmooth = 0.0f;
        for (int i = 0; i < 10; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            timer.Tick();
            // Smooth delta should be positive after first real tick
            if (timer.GetFrameCount() >= 2) {
                assert(timer.GetSmoothDeltaTime() > 0.0f);
            }
            lastSmooth = timer.GetSmoothDeltaTime();
        }
        assert(lastSmooth > 0.0f);
    }

    // Test 8: Delta clamped to 0.25s max
    {
        duct::platform::Timer timer;
        timer.Tick(); // first tick
        // Sleep long enough to exceed clamp (but not too long for test)
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        float dt = timer.Tick();
        assert(dt <= 0.25f);
    }

    return 0;
}
