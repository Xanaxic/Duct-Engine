#include "engine/core/error/result.h"

#include "../../math/bench_utils.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <utility>

namespace {

const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

} // namespace

TEST(CoreErrorBenchmark, RecordsResultCosts) {
    constexpr int kIterations = 100'000;
    constexpr int kStructuredIterations = 1'000;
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

    const auto copiedPropagation =
        duct::bench::Measure<kBatches>(kStructuredIterations, [](int iterations) {
            double checksum = 0.0;
            for (int index = 0; index < iterations; ++index) {
                duct::Error root(duct::ErrorCode::BackendFailure, "benchmark backend failure",
                                 duct::ErrorSubsystem::Rendering);
                root = std::move(root)
                           .WithContext("building frame graph")
                           .WithContext("rendering product frame");
                auto source = duct::Result<int>::Err(std::move(root));
                duct::Error copied = source.GetError();
                auto propagated = duct::Result<void>::Err(std::move(copied));
                checksum += static_cast<double>(propagated.GetError().Contexts().size());
            }
            return checksum;
        });
    duct::bench::PrintResult("result copied propagation", copiedPropagation);
    duct::bench::Record("Result structured error copied propagation", "core-error",
                        copiedPropagation, kStructuredIterations);

    const auto movedPropagation =
        duct::bench::Measure<kBatches>(kStructuredIterations, [](int iterations) {
            double checksum = 0.0;
            for (int index = 0; index < iterations; ++index) {
                duct::Error root(duct::ErrorCode::BackendFailure, "benchmark backend failure",
                                 duct::ErrorSubsystem::Rendering);
                root = std::move(root)
                           .WithContext("building frame graph")
                           .WithContext("rendering product frame");
                auto source = duct::Result<int>::Err(std::move(root));
                auto propagated = duct::Result<void>::Err(std::move(source).TakeError());
                checksum += static_cast<double>(propagated.GetError().Contexts().size());
            }
            return checksum;
        });
    duct::bench::PrintResult("result moved propagation", movedPropagation);
    duct::bench::Record("Result structured error moved propagation", "core-error", movedPropagation,
                        kStructuredIterations);

    const auto deepTree = duct::bench::Measure<kBatches>(kStructuredIterations, [](int iterations) {
        double checksum = 0.0;
        for (int index = 0; index < iterations; ++index) {
            duct::Error root(duct::ErrorCode::DeviceLost, "benchmark submission failure",
                             duct::ErrorSubsystem::Rendering);
            for (int depth = 0; depth < 8; ++depth) {
                root = std::move(root).WithContext("benchmark context");
            }
            for (int related = 0; related < 4; ++related) {
                root = std::move(root).WithRelated(duct::Error(duct::ErrorCode::InvalidState,
                                                               "benchmark cleanup failure",
                                                               duct::ErrorSubsystem::Rendering));
            }
            const std::string formatted = duct::FormatError(root);
            checksum += static_cast<double>(formatted.size());
        }
        return checksum;
    });
    duct::bench::PrintResult("error deep tree format", deepTree);
    duct::bench::Record("structured Error deep context related format", "core-error", deepTree,
                        kStructuredIterations);
}
