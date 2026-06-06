#include "engine/jobs/jobs.h"

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <numeric>
#include <stdexcept>
#include <vector>

namespace {

auto SumWithParallelFor(duct::jobs::JobSystem& system, const std::vector<std::uint32_t>& values,
                        std::uint32_t grainSize) -> std::uint64_t {
    std::atomic<std::uint64_t> total = 0;
    auto submitResult = system.ParallelFor(duct::jobs::ParallelForDesc{
        .count = static_cast<std::uint32_t>(values.size()),
        .body =
            [&](duct::jobs::JobContext&, std::uint32_t begin, std::uint32_t end) {
                std::uint64_t local = 0;
                for (std::uint32_t index = begin; index < end; ++index) {
                    local += values[index];
                }
                total.fetch_add(local, std::memory_order_relaxed);
            },
        .grainSize = grainSize,
        .debugName = "parallel-sum",
    });
    EXPECT_TRUE(submitResult.IsOk());
    if (submitResult.IsErr()) {
        return 0;
    }

    auto counter = std::move(submitResult).Unwrap();
    EXPECT_TRUE(system.Wait(counter).IsOk());
    EXPECT_TRUE(system.IsComplete(counter));
    return total.load(std::memory_order_relaxed);
}

} // namespace

TEST(JobSystemParallelFor, ParallelSumMatchesSequentialForAutoAndExplicitGrainSizes) {
    std::vector<std::uint32_t> values(100000);
    std::iota(values.begin(), values.end(), 1U);
    const auto expected = std::accumulate(values.begin(), values.end(), std::uint64_t{0});

    duct::jobs::JobSystem system;
    ASSERT_TRUE(system.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());

    EXPECT_TRUE(SumWithParallelFor(system, values, 0) == expected);
    EXPECT_TRUE(SumWithParallelFor(system, values, 1) == expected);
    EXPECT_TRUE(SumWithParallelFor(system, values, 64) == expected);
    EXPECT_TRUE(SumWithParallelFor(system, values, 2048) == expected);

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystemParallelFor, SingleThreadModeIsDeterministicAcrossRuns) {
    std::vector<std::uint32_t> values(100000);
    std::iota(values.begin(), values.end(), 1U);
    const auto expected = std::accumulate(values.begin(), values.end(), std::uint64_t{0});

    duct::jobs::JobSystem system;
    ASSERT_TRUE(system.Initialize(duct::jobs::JobSystemDesc{.singleThread = true}).IsOk());

    for (int iteration = 0; iteration < 10; ++iteration) {
        EXPECT_TRUE(SumWithParallelFor(system, values, 0) == expected);
        EXPECT_TRUE(SumWithParallelFor(system, values, 333) == expected);
    }

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystemParallelFor, ParallelForBodyExceptionReturnsExecutionFailure) {
    duct::jobs::JobSystem system;
    ASSERT_TRUE(system.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());

    auto submitResult = system.ParallelFor(duct::jobs::ParallelForDesc{
        .count = 4,
        .body = [](duct::jobs::JobContext&, std::uint32_t,
                   std::uint32_t) { throw std::runtime_error("parallel range failed"); },
        .grainSize = 4,
        .debugName = "throwing-parallel-for",
    });
    ASSERT_TRUE(submitResult.IsOk());

    auto counter = std::move(submitResult).Unwrap();
    auto waitResult = system.Wait(counter);
    ASSERT_TRUE(waitResult.IsErr());
    EXPECT_TRUE(waitResult.GetError() == duct::ErrorCode::JobExecutionFailed);
    EXPECT_TRUE(system.Shutdown().IsOk());
}
