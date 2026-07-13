#include "engine/core/error/result.h"

#include "../../math/bench_utils.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <utility>

namespace {

const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

} // namespace

TEST(CoreErrorBenchmark, RecordsResultCosts) {
    constexpr int kIterations = 100'000;
    constexpr std::size_t kBatches = 7;

    const auto success = duct::bench::Measure<kBatches>(kIterations, [](int iterations) {
        double checksum = 0.0;
        for (int index = 0; index < iterations; ++index) {
            auto result = duct::Result<int>::Ok(index);
            checksum += static_cast<double>(result.Unwrap());
        }
        return checksum;
    });
    duct::bench::PrintResult("result success", success);
    duct::bench::Record("Result<int> success construction", "core-error", success, kIterations);

    const auto failure = duct::bench::Measure<kBatches>(kIterations, [](int iterations) {
        double checksum = 0.0;
        for (int index = 0; index < iterations; ++index) {
            auto result = duct::Result<int>::Err(duct::ErrorCode::InvalidData, "benchmark failure",
                                                 duct::ErrorSubsystem::Core);
            checksum += static_cast<double>(result.GetError().Code());
        }
        return checksum;
    });
    duct::bench::PrintResult("result failure", failure);
    duct::bench::Record("Result<int> structured failure construction", "core-error", failure,
                        kIterations);

    const auto context = duct::bench::Measure<kBatches>(kIterations, [](int iterations) {
        double checksum = 0.0;
        for (int index = 0; index < iterations; ++index) {
            duct::Error error(duct::ErrorCode::BackendFailure, "benchmark backend failure",
                              duct::ErrorSubsystem::Rendering);
            error = std::move(error).WithContext("benchmark propagation");
            checksum += static_cast<double>(error.Contexts().size());
        }
        return checksum;
    });
    duct::bench::PrintResult("error context", context);
    duct::bench::Record("structured Error context propagation", "core-error", context, kIterations);
}
