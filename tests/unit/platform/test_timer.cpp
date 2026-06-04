#include "engine/platform/timer.h"

#include <chrono>
#include <gtest/gtest.h>
#include <thread>

TEST(Timer, MigratedCases) {
    // Test 1: Default construction and initial state
    {
        duct::platform::Timer timer;
        EXPECT_TRUE(timer.GetFrameCount() == 0);
        EXPECT_TRUE(timer.GetDeltaTime() == 0.0f);
        EXPECT_TRUE(timer.GetSmoothDeltaTime() == 0.0f);
        EXPECT_TRUE(timer.GetTotalTime() == 0.0);
    }

    // Test 2: First Tick returns 0
    {
        duct::platform::Timer timer;
        float dt = timer.Tick();
        EXPECT_TRUE(dt == 0.0f);
        EXPECT_TRUE(timer.GetFrameCount() == 0);
    }

    // Test 3: Subsequent Ticks return positive delta
    {
        duct::platform::Timer timer;
        timer.Tick(); // first tick = 0
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        float dt = timer.Tick();
        EXPECT_TRUE(dt > 0.0f);
        EXPECT_TRUE(dt <= 0.25f); // clamped
        EXPECT_TRUE(timer.GetFrameCount() == 1);
        EXPECT_TRUE(timer.GetDeltaTime() == dt);
    }

    // Test 4: Frame count is monotonic
    {
        duct::platform::Timer timer;
        timer.Tick(); // frame 0
        std::uint64_t prev = timer.GetFrameCount();
        for (int i = 0; i < 5; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            timer.Tick();
            EXPECT_TRUE(timer.GetFrameCount() > prev);
            prev = timer.GetFrameCount();
        }
        EXPECT_TRUE(timer.GetFrameCount() == 5);
    }

    // Test 5: Total time accumulates
    {
        duct::platform::Timer timer;
        timer.Tick(); // first tick
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        timer.Tick();
        EXPECT_TRUE(timer.GetTotalTime() > 0.0);
        EXPECT_TRUE(timer.GetTotalTime() <= 0.25);
    }

    // Test 6: Reset clears state
    {
        duct::platform::Timer timer;
        timer.Tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        timer.Tick();
        EXPECT_TRUE(timer.GetFrameCount() > 0);
        timer.Reset();
        EXPECT_TRUE(timer.GetFrameCount() == 0);
        EXPECT_TRUE(timer.GetDeltaTime() == 0.0f);
        EXPECT_TRUE(timer.GetSmoothDeltaTime() == 0.0f);
        EXPECT_TRUE(timer.GetTotalTime() == 0.0);
        // After reset, first tick should return 0 again
        float dt = timer.Tick();
        EXPECT_TRUE(dt == 0.0f);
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
                EXPECT_TRUE(timer.GetSmoothDeltaTime() > 0.0f);
            }
            lastSmooth = timer.GetSmoothDeltaTime();
        }
        EXPECT_TRUE(lastSmooth > 0.0f);
    }

    // Test 8: Delta clamped to 0.25s max
    {
        duct::platform::Timer timer;
        timer.Tick(); // first tick
        // Sleep long enough to exceed clamp (but not too long for test)
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        float dt = timer.Tick();
        EXPECT_TRUE(dt <= 0.25f);
    }
}
