#include "engine/core/time/fixed_step_accumulator.h"
#include "engine/core/time/game_clock.h"

#include "../../math/bench_utils.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>

static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

TEST(CoreTimeBenchmark, RecordsTiming) {
    constexpr int kIterations = 100'000;
    constexpr std::size_t kBatches = 7;
    constexpr float kTickRate = 60.0F;
    constexpr float kDt60 = 1.0F / 60.0F;
    constexpr std::uint32_t kMaxSteps = 5;

    {
        duct::time::FixedStepAccumulator accumulator{kTickRate, kMaxSteps};
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                checksum += static_cast<double>(accumulator.Advance(kDt60 * 0.5F));
                checksum += static_cast<double>(accumulator.InterpolationAlpha());
            }
            return checksum;
        });
        duct::bench::PrintResult("fixed small", summary);
        duct::bench::Record("fixed small deltas", "core-time", summary, kIterations);
    }

    {
        duct::time::FixedStepAccumulator accumulator{kTickRate, kMaxSteps};
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                checksum += static_cast<double>(accumulator.Advance(kDt60 * 16.0F));
            }
            return checksum;
        });
        duct::bench::PrintResult("fixed catchup", summary);
        duct::bench::Record("fixed catch-up cap", "core-time", summary, kIterations);
    }

    {
        duct::time::GameClock clock;
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const auto frame = clock.Advance(kDt60);
                checksum += static_cast<double>(frame.scaledSeconds);
                checksum += frame.gameSeconds;
            }
            return checksum;
        });
        duct::bench::PrintResult("clock advance", summary);
        duct::bench::Record("game clock advance", "core-time", summary, kIterations);
    }

    {
        duct::time::GameClock clock;
        clock.SetPaused(true);
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const auto frame = clock.Advance(kDt60);
                checksum += static_cast<double>(frame.rawSeconds + frame.scaledSeconds);
            }
            return checksum;
        });
        duct::bench::PrintResult("clock paused", summary);
        duct::bench::Record("game clock paused", "core-time", summary, kIterations);
    }

    {
        duct::time::GameClock clock;
        duct::time::FixedStepAccumulator accumulator{kTickRate, kMaxSteps};
        clock.SetTimeScale(0.5F);
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const auto frame = clock.Advance(kDt60);
                checksum += static_cast<double>(accumulator.Advance(frame.scaledSeconds));
                checksum += static_cast<double>(accumulator.InterpolationAlpha());
            }
            return checksum;
        });
        duct::bench::PrintResult("clock+fixed", summary);
        duct::bench::Record("game clock plus fixed step", "core-time", summary, kIterations);
    }
}
