#include "engine/core/memory/default_allocator.h"
#include "engine/core/memory/scratch_allocator.h"
#include "engine/jobs/jobs.h"

#include "../../math/bench_utils.h"

#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <vector>

static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

namespace {

[[nodiscard]] double PointerChecksum(void* pointer) {
    const auto value = reinterpret_cast<std::uintptr_t>(pointer);
    return static_cast<double>(value & 0xFFFFU);
}

} // namespace

TEST(CoreMemoryScratchAllocatorBenchmark, RecordsTiming) {
    constexpr int kIterations = 100'000;
    constexpr int kLargeIterations = 1'000;
    constexpr int kThreadedIterations = 10'000;
    constexpr int kParallelForIterations = 100;
    constexpr std::size_t kBatches = 7;

    {
        duct::memory::ScratchAllocator allocator(1024U * 1024U);
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                duct::memory::ScratchScope scope(allocator);
                void* allocation = allocator.Allocate(duct::memory::AllocationDesc{
                    64U,
                    16U,
                    duct::memory::AllocationDomain::Frame,
                    "bench-scratch-small",
                });
                checksum += PointerChecksum(allocation);
            }
            return checksum;
        });
        duct::bench::PrintResult("scratch small", summary);
        duct::bench::Record("scratch small scope reset", "core-memory", summary, kIterations);
    }

    {
        duct::memory::ScratchAllocator allocator(1024U * 1024U);
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                duct::memory::ScratchScope outer(allocator);
                void* outerAllocation = allocator.Allocate(duct::memory::AllocationDesc{
                    32U,
                    16U,
                    duct::memory::AllocationDomain::Frame,
                    "bench-scratch-outer",
                });
                {
                    duct::memory::ScratchScope inner(allocator);
                    void* innerAllocation = allocator.Allocate(duct::memory::AllocationDesc{
                        128U,
                        16U,
                        duct::memory::AllocationDomain::Frame,
                        "bench-scratch-inner",
                    });
                    checksum += PointerChecksum(innerAllocation);
                }
                checksum += PointerChecksum(outerAllocation);
            }
            return checksum;
        });
        duct::bench::PrintResult("scratch nested", summary);
        duct::bench::Record("scratch nested scope reset", "core-memory", summary, kIterations);
    }

    {
        duct::memory::ScratchAllocator allocator(2U * 1024U * 1024U);
        const auto summary = duct::bench::Measure<kBatches>(kLargeIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                duct::memory::ScratchScope scope(allocator);
                void* allocation = allocator.Allocate(duct::memory::AllocationDesc{
                    64U * 1024U,
                    64U,
                    duct::memory::AllocationDomain::Frame,
                    "bench-scratch-large",
                });
                checksum += PointerChecksum(allocation);
            }
            return checksum;
        });
        duct::bench::PrintResult("scratch large", summary);
        duct::bench::Record("scratch large transient", "core-memory", summary, kLargeIterations);
    }

    {
        duct::memory::DefaultAllocator allocator;
        const auto summary =
            duct::bench::Measure<kBatches>(kThreadedIterations, [&](int iterations) {
                std::atomic<std::uint64_t> checksum = 0;
                constexpr int kThreads = 4;
                const int perThreadIterations = iterations / kThreads;
                std::vector<std::thread> threads;
                threads.reserve(kThreads);
                for (int threadIndex = 0; threadIndex < kThreads; ++threadIndex) {
                    threads.emplace_back([&allocator, &checksum, perThreadIterations] {
                        std::uint64_t localChecksum = 0;
                        for (int i = 0; i < perThreadIterations; ++i) {
                            void* allocation = allocator.Allocate(duct::memory::AllocationDesc{
                                64U,
                                16U,
                                duct::memory::AllocationDomain::General,
                                "bench-default-contention",
                            });
                            localChecksum +=
                                static_cast<std::uint64_t>(PointerChecksum(allocation));
                            allocator.Free(allocation);
                        }
                        checksum.fetch_add(localChecksum, std::memory_order_relaxed);
                    });
                }
                for (std::thread& thread : threads) {
                    thread.join();
                }
                return static_cast<double>(checksum.load(std::memory_order_relaxed));
            });
        duct::bench::PrintResult("default cont", summary);
        duct::bench::Record("default allocator contention", "core-memory", summary,
                            kThreadedIterations);
    }

    {
        duct::jobs::JobSystem system;
        ASSERT_TRUE(system.Initialize(duct::jobs::JobSystemDesc{.workerCount = 4}).IsOk());

        bool benchmarkFailed = false;
        const char* failureMessage = nullptr;
        const auto summary =
            duct::bench::Measure<kBatches>(kParallelForIterations, [&](int iterations) {
                std::atomic<std::uint64_t> checksum = 0;
                for (int i = 0; i < iterations; ++i) {
                    if (benchmarkFailed) {
                        break;
                    }

                    auto submitResult = system.ParallelFor(duct::jobs::ParallelForDesc{
                        .count = 1024U,
                        .body =
                            [&](duct::jobs::JobContext& context, std::uint32_t begin,
                                std::uint32_t end) {
                                void* allocation =
                                    context.scratchAllocator->Allocate(duct::memory::AllocationDesc{
                                        256U,
                                        16U,
                                        duct::memory::AllocationDomain::Frame,
                                        "bench-parallel-scratch",
                                    });
                                checksum.fetch_add(
                                    static_cast<std::uint64_t>(PointerChecksum(allocation)) +
                                        static_cast<std::uint64_t>(end - begin),
                                    std::memory_order_relaxed);
                            },
                        .grainSize = 64U,
                        .debugName = "bench-parallel-scratch",
                    });
                    if (submitResult.IsErr()) {
                        benchmarkFailed = true;
                        failureMessage = "ParallelFor scratch benchmark submission failed";
                        break;
                    }
                    auto counter = std::move(submitResult).Unwrap();
                    auto waitResult = system.Wait(counter);
                    if (waitResult.IsErr()) {
                        benchmarkFailed = true;
                        failureMessage = "ParallelFor scratch benchmark wait failed";
                        break;
                    }
                }
                return static_cast<double>(checksum.load(std::memory_order_relaxed));
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("parallel scratch", summary);
        duct::bench::Record("ParallelFor scratch allocation", "core-memory", summary,
                            kParallelForIterations);

        EXPECT_TRUE(system.Shutdown().IsOk());
    }
}
