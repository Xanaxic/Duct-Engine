#include "engine/jobs/jobs.h"

#include "engine/core/memory/scratch_allocator.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <numeric>
#include <stdexcept>
#include <string>
#include <thread>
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

TEST(JobSystemParallelFor, AutoGrainCoversEveryIndexExactlyOnce) {
    constexpr std::uint32_t kCount = 4096;

    duct::jobs::JobSystem system;
    ASSERT_TRUE(system.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());

    std::vector<std::atomic<std::uint32_t>> hits(kCount);
    for (auto& hit : hits) {
        hit.store(0, std::memory_order_relaxed);
    }

    auto submitResult = system.ParallelFor(duct::jobs::ParallelForDesc{
        .count = kCount,
        .body =
            [&](duct::jobs::JobContext&, std::uint32_t begin, std::uint32_t end) {
                for (std::uint32_t index = begin; index < end; ++index) {
                    hits[index].fetch_add(1, std::memory_order_relaxed);
                }
            },
        .grainSize = 0,
        .debugName = "auto-grain-coverage",
    });
    ASSERT_TRUE(submitResult.IsOk());

    auto counter = std::move(submitResult).Unwrap();
    ASSERT_TRUE(system.Wait(counter).IsOk());
    for (const auto& hit : hits) {
        EXPECT_TRUE(hit.load(std::memory_order_relaxed) == 1);
    }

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

TEST(JobSystemParallelFor, ParallelForChunksReceiveScratchAllocatorAndResetBetweenChunks) {
    duct::jobs::JobSystem system;
    ASSERT_TRUE(system.Initialize(duct::jobs::JobSystemDesc{.singleThread = true}).IsOk());

    std::atomic<std::uint32_t> chunksVisited = 0;
    auto submitResult = system.ParallelFor(duct::jobs::ParallelForDesc{
        .count = 4,
        .body =
            [&](duct::jobs::JobContext& context, std::uint32_t, std::uint32_t) {
                ASSERT_TRUE(context.scratchAllocator != nullptr);
                EXPECT_NE(dynamic_cast<duct::memory::ScratchAllocator*>(context.scratchAllocator),
                          nullptr);

                auto reportResult = context.scratchAllocator->ReportLeaks();
                ASSERT_TRUE(reportResult.IsOk());
                const duct::memory::AllocationReport report = reportResult.Unwrap();
                EXPECT_TRUE(report.totalLiveAllocationCount == 0U);

                void* allocation = context.scratchAllocator->Allocate(duct::memory::AllocationDesc{
                    64U, 16U, duct::memory::AllocationDomain::Frame, "parallel-scratch"});
                ASSERT_TRUE(allocation != nullptr);
                chunksVisited.fetch_add(1U, std::memory_order_relaxed);
            },
        .grainSize = 1,
        .debugName = "parallel-scratch-reset",
    });
    ASSERT_TRUE(submitResult.IsOk());

    auto counter = std::move(submitResult).Unwrap();
    EXPECT_TRUE(system.Wait(counter).IsOk());
    EXPECT_TRUE(chunksVisited.load(std::memory_order_relaxed) == 4U);

    EXPECT_TRUE(system.Shutdown().IsOk());
}

TEST(JobSystemParallelFor, ParallelForBodyExceptionPreservesRecordedFailure) {
    duct::jobs::JobSystem system;
    ASSERT_TRUE(system.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());

    std::atomic<bool> bothPartitionsStarted = false;
    std::atomic<std::uint32_t> startedPartitionCount = 0;

    auto submitResult = system.ParallelFor(duct::jobs::ParallelForDesc{
        .count = 2,
        .body =
            [&](duct::jobs::JobContext&, std::uint32_t begin, std::uint32_t) {
                if (startedPartitionCount.fetch_add(1U, std::memory_order_acq_rel) == 1U) {
                    bothPartitionsStarted.store(true, std::memory_order_release);
                }

                while (!bothPartitionsStarted.load(std::memory_order_acquire)) {
                    std::this_thread::yield();
                }
                throw std::runtime_error(begin == 0 ? "partition zero failed"
                                                    : "partition one failed");
            },
        .grainSize = 1,
        .debugName = "multi-throwing-parallel-for",
    });
    ASSERT_TRUE(submitResult.IsOk());

    auto counter = std::move(submitResult).Unwrap();
    auto waitResult = system.Wait(counter);
    ASSERT_TRUE(waitResult.IsErr());
    EXPECT_TRUE(waitResult.GetError().Code() == duct::ErrorCode::JobExecutionFailed);
    const std::string message(waitResult.GetError().Message());
    EXPECT_TRUE(message.find("partition zero failed") != std::string::npos ||
                message.find("partition one failed") != std::string::npos)
        << "Unexpected ParallelFor failure message: " << message;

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
    EXPECT_TRUE(waitResult.GetError().Code() == duct::ErrorCode::JobExecutionFailed);
    EXPECT_TRUE(system.Shutdown().IsOk());
}
