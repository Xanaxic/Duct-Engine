#include "engine/core/memory/default_allocator.h"
#include "engine/core/memory/linear_allocator.h"
#include "engine/core/memory/pool_allocator.h"

#include "../../math/bench_utils.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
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

TEST(CoreMemoryAllocatorBenchmark, RecordsTiming) {
    constexpr int kIterations = 100'000;
    constexpr int kReportIterations = 1'000;
    constexpr int kLargeReportIterations = 100;
    constexpr std::size_t kBatches = 7;

    {
        duct::memory::DefaultAllocator allocator;
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                void* allocation = allocator.Allocate(duct::memory::AllocationDesc{
                    64U,
                    alignof(std::max_align_t),
                    duct::memory::AllocationDomain::General,
                    "bench-default",
                });
                checksum += PointerChecksum(allocation);
                allocator.Free(allocation);
            }
            return checksum;
        });
        duct::bench::PrintResult("default alloc", summary);
        duct::bench::Record("default alloc/free", "core-memory", summary, kIterations);
    }

    {
        duct::memory::DefaultAllocator allocator;
        const auto summary = duct::bench::Measure<kBatches>(kReportIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto reportResult = allocator.ReportLeaks();
                const duct::memory::AllocationReport& report = reportResult.Unwrap();
                checksum += static_cast<double>(report.totalLiveAllocationCount);
            }
            return checksum;
        });
        duct::bench::PrintResult("report empty", summary);
        duct::bench::Record("report empty", "core-memory", summary, kReportIterations);
    }

    {
        duct::memory::DefaultAllocator allocator;
        std::vector<void*> allocations;
        allocations.reserve(100U);
        for (std::size_t i = 0; i < 100U; ++i) {
            allocations.push_back(allocator.Allocate(duct::memory::AllocationDesc{
                32U,
                alignof(std::max_align_t),
                duct::memory::AllocationDomain::Resource,
                "bench-report-live",
            }));
        }

        const auto summary = duct::bench::Measure<kBatches>(kReportIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto reportResult = allocator.ReportLeaks();
                const duct::memory::AllocationReport& report = reportResult.Unwrap();
                checksum += static_cast<double>(report.liveAllocations.size());
            }
            return checksum;
        });
        duct::bench::PrintResult("report live", summary);
        duct::bench::Record("report 100 live", "core-memory", summary, kReportIterations);

        for (void* allocation : allocations) {
            allocator.Free(allocation);
        }
    }

    {
        duct::memory::DefaultAllocator allocator;
        std::vector<void*> allocations;
        allocations.reserve(10'000U);
        for (std::size_t i = 0; i < 10'000U; ++i) {
            allocations.push_back(allocator.Allocate(duct::memory::AllocationDesc{
                32U,
                alignof(std::max_align_t),
                duct::memory::AllocationDomain::Resource,
                "bench-report-live-10k",
            }));
        }

        const auto summary =
            duct::bench::Measure<kBatches>(kLargeReportIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    auto reportResult = allocator.ReportLeaks();
                    const duct::memory::AllocationReport& report = reportResult.Unwrap();
                    checksum += static_cast<double>(report.liveAllocations.size());
                }
                return checksum;
            });
        duct::bench::PrintResult("report 10k", summary);
        duct::bench::Record("report 10000 live", "core-memory", summary, kLargeReportIterations);

        for (void* allocation : allocations) {
            allocator.Free(allocation);
        }
    }

    {
        duct::memory::PoolAllocator allocator(64U, 1024U);
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                void* allocation = allocator.Allocate(duct::memory::AllocationDesc{
                    48U,
                    alignof(std::max_align_t),
                    duct::memory::AllocationDomain::Tool,
                    "bench-pool",
                });
                checksum += PointerChecksum(allocation);
                allocator.Free(allocation);
            }
            return checksum;
        });
        duct::bench::PrintResult("pool alloc", summary);
        duct::bench::Record("pool alloc/free", "core-memory", summary, kIterations);
    }

    {
        duct::memory::LinearAllocator allocator(1024U * 1024U);
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                void* allocation = allocator.Allocate(duct::memory::AllocationDesc{
                    64U,
                    16U,
                    duct::memory::AllocationDomain::Frame,
                    "bench-linear",
                });
                checksum += PointerChecksum(allocation);
                if ((i & 1023) == 1023) {
                    allocator.Reset();
                }
            }
            allocator.Reset();
            return checksum;
        });
        duct::bench::PrintResult("linear alloc", summary);
        duct::bench::Record("linear alloc/reset", "core-memory", summary, kIterations);
    }
}
