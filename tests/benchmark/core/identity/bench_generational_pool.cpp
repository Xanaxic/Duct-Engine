#include "engine/core/identity/generational_pool.h"

#include "../../math/bench_utils.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <vector>

static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

namespace {

struct Payload {
    std::uint64_t a = 0;
    std::uint64_t b = 0;
};

[[nodiscard]] auto MakePayload(int value) -> Payload {
    return Payload{
        static_cast<std::uint64_t>(value),
        static_cast<std::uint64_t>(value * 3),
    };
}

} // namespace

TEST(CoreIdentityGenerationalPoolBenchmark, RecordsTiming) {
    constexpr int kIterations = 100'000;
    constexpr int kFailureIterations = 50'000;
    constexpr int kReuseOuterIterations = 2'000;
    constexpr std::size_t kResolveSetSize = 4096;
    constexpr std::size_t kReuseSetSize = 128;
    constexpr std::size_t kBatches = 7;

    bool benchmarkFailed = false;
    const char* failureMessage = nullptr;

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            duct::core::GenerationalPool<Payload> pool;
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto handleResult = pool.Acquire(MakePayload(i));
                if (handleResult.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "acquire failed";
                    break;
                }

                const duct::core::GenerationalIndex handle = handleResult.Unwrap();
                checksum += static_cast<double>(handle.index + handle.generation);

                auto releaseResult = pool.Release(handle);
                if (releaseResult.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "release failed";
                    break;
                }
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("acquire/release", summary);
        duct::bench::Record("acquire/release", "core-identity-generational-pool", summary,
                            kIterations);
    }

    {
        duct::core::GenerationalPool<Payload> pool;
        std::vector<duct::core::GenerationalIndex> handles;
        handles.reserve(kResolveSetSize);
        for (std::size_t i = 0; i < kResolveSetSize; ++i) {
            auto handleResult = pool.Acquire(MakePayload(static_cast<int>(i)));
            ASSERT_TRUE(handleResult.IsOk()) << handleResult.GetError().Message();
            handles.push_back(handleResult.Unwrap());
        }

        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const auto handle = handles[static_cast<std::size_t>(i) % handles.size()];
                auto valueResult = pool.Resolve(handle);
                if (valueResult.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "resolve failed";
                    break;
                }
                const Payload& payload = valueResult.Unwrap().get();
                checksum += static_cast<double>((payload.a + payload.b) & 0xFFFFU);
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("resolve", summary);
        duct::bench::Record("resolve", "core-identity-generational-pool", summary, kIterations);
    }

    {
        duct::core::GenerationalPool<Payload> pool;
        auto handleResult = pool.Acquire(MakePayload(7));
        ASSERT_TRUE(handleResult.IsOk()) << handleResult.GetError().Message();
        const duct::core::GenerationalIndex staleHandle = handleResult.Unwrap();
        auto releaseResult = pool.Release(staleHandle);
        ASSERT_TRUE(releaseResult.IsOk()) << releaseResult.GetError().Message();
        auto reusedResult = pool.Acquire(MakePayload(8));
        ASSERT_TRUE(reusedResult.IsOk()) << reusedResult.GetError().Message();

        const auto summary =
            duct::bench::Measure<kBatches>(kFailureIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    auto valueResult = pool.Resolve(staleHandle);
                    if (valueResult.IsOk()) {
                        benchmarkFailed = true;
                        failureMessage = "stale resolve unexpectedly succeeded";
                        break;
                    }
                    checksum += static_cast<double>(
                        static_cast<std::uint32_t>(valueResult.GetError().Code()));
                }
                return checksum;
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("stale resolve", summary);
        duct::bench::Record("stale resolve failure", "core-identity-generational-pool", summary,
                            kFailureIterations);
    }

    {
        duct::core::GenerationalPool<Payload> pool;
        std::vector<duct::core::GenerationalIndex> handles;
        handles.reserve(kReuseSetSize);
        for (std::size_t i = 0; i < kReuseSetSize; ++i) {
            auto handleResult = pool.Acquire(MakePayload(static_cast<int>(i)));
            ASSERT_TRUE(handleResult.IsOk()) << handleResult.GetError().Message();
            handles.push_back(handleResult.Unwrap());
        }

        const auto summary =
            duct::bench::Measure<kBatches>(kReuseOuterIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    for (duct::core::GenerationalIndex handle : handles) {
                        auto releaseResult = pool.Release(handle);
                        if (releaseResult.IsErr()) {
                            benchmarkFailed = true;
                            failureMessage = "reuse release failed";
                            return checksum;
                        }
                    }
                    handles.clear();

                    for (std::size_t slot = 0; slot < kReuseSetSize; ++slot) {
                        auto handleResult = pool.Acquire(MakePayload(static_cast<int>(slot)));
                        if (handleResult.IsErr()) {
                            benchmarkFailed = true;
                            failureMessage = "reuse acquire failed";
                            return checksum;
                        }
                        const duct::core::GenerationalIndex handle = handleResult.Unwrap();
                        checksum += static_cast<double>(handle.generation & 0xFFFFU);
                        handles.push_back(handle);
                    }
                }
                return checksum;
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("reuse-heavy", summary);
        duct::bench::Record("reuse-heavy cycle", "core-identity-generational-pool", summary,
                            kReuseOuterIterations);
    }
}
