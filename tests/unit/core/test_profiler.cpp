#include "engine/core/profiler/profiler.h"

#include <gtest/gtest.h>

TEST(Profiler, MigratedCases) {
    using namespace duct::profiler;

    // Init returns Ok and is safe to call
    {
        auto result = Init();
        EXPECT_TRUE(result.IsOk());
    }

    // Init is idempotent — calling again is safe
    {
        auto result = Init();
        EXPECT_TRUE(result.IsOk());
    }

    // IsEnabled returns false when DUCT_ENABLE_PROFILING is not defined
    {
        bool enabled = IsEnabled();
#ifdef DUCT_ENABLE_PROFILING
        EXPECT_TRUE(enabled == true);
#else
        EXPECT_TRUE(enabled == false);
#endif
    }

    // FrameMark does not crash
    {
        FrameMark();
    }

    // DUCT_PROFILE_SCOPE can be used in a function body
    {
        DUCT_PROFILE_SCOPE("test_scope");
    }

    // DUCT_PROFILE_FUNCTION can be used in a function body
    {
        DUCT_PROFILE_FUNCTION();
    }

    // DUCT_PROFILE_FRAME can be used
    {
        DUCT_PROFILE_FRAME();
    }

    // Shutdown is safe to call
    {
        Shutdown();
    }

    // Shutdown is idempotent — calling again is safe
    {
        Shutdown();
    }

    // Init can be called again after Shutdown
    {
        auto result = Init();
        EXPECT_TRUE(result.IsOk());
        Shutdown();
    }
}
