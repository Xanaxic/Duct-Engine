#include "engine/core/memory/allocator_adapter.h"
#include "engine/core/memory/default_allocator.h"

#include "../../math/bench_utils.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <unordered_map>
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

[[nodiscard]] double VectorChecksum(const std::vector<int>& values) {
    double checksum = 0.0;
    for (int value : values) {
        checksum += static_cast<double>(value);
    }
    return checksum;
}

[[nodiscard]] double DomainVectorChecksum(const duct::memory::DomainVector<int>& values) {
    double checksum = 0.0;
    for (int value : values) {
        checksum += static_cast<double>(value);
    }
    return checksum;
}

} // namespace

TEST(CoreMemoryAllocatorAdapterBenchmark, RecordsTiming) {
    constexpr int kIterations = 20'000;
    constexpr int kMapIterations = 2'000;
    constexpr int kSmallAllocIterations = 100'000;
    constexpr int kDestructionIterations = 10'000;
    constexpr std::size_t kBatches = 7;

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                std::vector<int> values;
                values.reserve(64U);
                for (int value = 0; value < 64; ++value) {
                    values.push_back(value);
                }
                checksum += VectorChecksum(values);
                values.clear();
            }
            return checksum;
        });
        duct::bench::PrintResult("std vector", summary);
        duct::bench::Record("std vector reserve/push/clear", "core-memory-allocator-adapter",
                            summary, kIterations);
    }

    {
        duct::memory::DefaultAllocator allocator;
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto values = duct::memory::MakeDomainVector<int>(
                    allocator, duct::memory::AllocationDomain::Resource, "bench-adapter-vector");
                values.reserve(64U);
                for (int value = 0; value < 64; ++value) {
                    values.push_back(value);
                }
                checksum += DomainVectorChecksum(values);
                values.clear();
            }
            return checksum;
        });
        duct::bench::PrintResult("adapter vector", summary);
        duct::bench::Record("adapter vector reserve/push/clear", "core-memory-allocator-adapter",
                            summary, kIterations);
    }

    {
        duct::memory::DefaultAllocator allocator;
        const auto summary = duct::bench::Measure<kBatches>(kMapIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto values = duct::memory::MakeDomainUnorderedMap<int, int>(
                    allocator, duct::memory::AllocationDomain::Resource, "bench-adapter-map");
                values.reserve(128U);
                for (int value = 0; value < 128; ++value) {
                    values.emplace(value, value * 3);
                }
                for (int value = 0; value < 128; value += 2) {
                    checksum += static_cast<double>(values.erase(value));
                }
                checksum += static_cast<double>(values.size());
            }
            return checksum;
        });
        duct::bench::PrintResult("adapter map", summary);
        duct::bench::Record("adapter unordered_map insert/erase", "core-memory-allocator-adapter",
                            summary, kMapIterations);
    }

    {
        duct::memory::DefaultAllocator allocator;
        duct::memory::StlAllocatorAdapter<std::byte> adapter(
            allocator, duct::memory::AllocationDomain::General, "bench-adapter-small");
        const auto summary =
            duct::bench::Measure<kBatches>(kSmallAllocIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    std::byte* allocation = adapter.allocate(64U);
                    checksum += PointerChecksum(allocation);
                    adapter.deallocate(allocation, 64U);
                }
                return checksum;
            });
        duct::bench::PrintResult("adapter small", summary);
        duct::bench::Record("adapter allocate/free 64B", "core-memory-allocator-adapter", summary,
                            kSmallAllocIterations);
    }

    {
        duct::memory::DefaultAllocator allocator;
        duct::memory::StlAllocatorAdapter<std::byte> adapter(
            allocator, duct::memory::AllocationDomain::GpuAdjacent, "bench-adapter-medium");
        const auto summary =
            duct::bench::Measure<kBatches>(kSmallAllocIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    std::byte* allocation = adapter.allocate(4096U);
                    checksum += PointerChecksum(allocation);
                    adapter.deallocate(allocation, 4096U);
                }
                return checksum;
            });
        duct::bench::PrintResult("adapter medium", summary);
        duct::bench::Record("adapter allocate/free 4KiB", "core-memory-allocator-adapter", summary,
                            kSmallAllocIterations);
    }

    {
        duct::memory::DefaultAllocator allocator;
        const auto summary =
            duct::bench::Measure<kBatches>(kDestructionIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    auto values = duct::memory::MakeDomainVector<int>(
                        allocator, duct::memory::AllocationDomain::Frame, "bench-adapter-destroy");
                    values.reserve(256U);
                    for (int value = 0; value < 256; ++value) {
                        values.push_back(value);
                    }
                    checksum += static_cast<double>(values.capacity());
                }
                return checksum;
            });
        duct::bench::PrintResult("adapter destroy", summary);
        duct::bench::Record("adapter vector destruction/free", "core-memory-allocator-adapter",
                            summary, kDestructionIterations);
    }
}
