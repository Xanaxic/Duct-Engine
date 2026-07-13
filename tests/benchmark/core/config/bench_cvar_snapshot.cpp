#include "engine/core/config/cvar.h"
#include "engine/core/config/cvar_snapshot.h"

#include "../../math/bench_utils.h"

#include <cstddef>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <vector>

static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

namespace {

template <typename T> using CVarPtr = std::unique_ptr<duct::config::CVar<T>>;

void PopulateIntCVars(std::string_view prefix, int count, std::vector<std::string>& names,
                      std::vector<CVarPtr<int>>& cvars) {
    names.reserve(static_cast<std::size_t>(count));
    cvars.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        names.push_back(std::string(prefix) + "." + std::to_string(i));
    }
    for (int i = 0; i < count; ++i) {
        cvars.push_back(std::make_unique<duct::config::CVar<int>>(names[i].c_str(), i));
    }
}

void PopulateStringCVars(std::string_view prefix, int count, std::vector<std::string>& names,
                         std::vector<std::string>& values,
                         std::vector<CVarPtr<std::string>>& cvars) {
    names.reserve(static_cast<std::size_t>(count));
    values.reserve(static_cast<std::size_t>(count));
    cvars.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        names.push_back(std::string(prefix) + "." + std::to_string(i));
        values.push_back("value-" + std::to_string(i) + "-with-owned-copy");
    }
    for (int i = 0; i < count; ++i) {
        cvars.push_back(
            std::make_unique<duct::config::CVar<std::string>>(names[i].c_str(), values[i]));
    }
}

template <std::size_t BatchCount>
void RecordPublishBenchmark(const char* label, const char* caseName, std::string_view prefix,
                            int cvarCount, int iterations) {
    std::vector<std::string> names;
    std::vector<CVarPtr<int>> cvars;
    PopulateIntCVars(prefix, cvarCount, names, cvars);

    duct::config::CVarSnapshotStore store;
    bool benchmarkFailed = false;
    const char* failureMessage = nullptr;
    const auto summary = duct::bench::Measure<BatchCount>(iterations, [&](int batchIterations) {
        double checksum = 0.0;
        for (int i = 0; i < batchIterations; ++i) {
            auto result = store.PublishFromRegistry(duct::config::CVarRegistry::Instance());
            if (result.IsErr()) {
                benchmarkFailed = true;
                failureMessage = "publish snapshot failed";
                break;
            }
            auto snapshot = store.Acquire();
            if (snapshot == nullptr) {
                benchmarkFailed = true;
                failureMessage = "snapshot acquire returned null";
                break;
            }
            checksum += static_cast<double>(snapshot->Count());
        }
        return checksum;
    });
    ASSERT_FALSE(benchmarkFailed) << failureMessage;
    duct::bench::PrintResult(label, summary);
    duct::bench::Record(caseName, "core-config", summary, iterations);
}

} // namespace

TEST(CoreConfigCVarSnapshotBenchmark, RecordsTiming) {
    constexpr std::size_t kBatches = 7;

    {
        constexpr int kCount = 1000;
        constexpr int kIterations = 50'000;
        std::vector<std::string> names;
        std::vector<CVarPtr<int>> cvars;
        PopulateIntCVars("bench.registry.lookup", kCount, names, cvars);
        const std::string& lookupName = names.back();

        bool benchmarkFailed = false;
        const char* failureMessage = nullptr;
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto result = duct::config::CVarRegistry::Instance().Get(lookupName);
                if (result.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "registry lookup failed";
                    break;
                }
                checksum += static_cast<double>(result.Unwrap().get().GetName()[0]);
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("registry lookup", summary);
        duct::bench::Record("registry lookup", "core-config", summary, kIterations);
    }

    {
        constexpr int kCount = 1000;
        constexpr int kIterations = 50'000;
        std::vector<std::string> names;
        std::vector<CVarPtr<int>> cvars;
        PopulateIntCVars("bench.snapshot.lookup", kCount, names, cvars);
        auto snapshotResult = duct::config::CVarRegistry::Instance().BuildSnapshot();
        ASSERT_TRUE(snapshotResult.IsOk()) << snapshotResult.GetError().Message();
        auto snapshot = std::move(snapshotResult).Unwrap();
        const std::string& lookupName = names.back();

        bool benchmarkFailed = false;
        const char* failureMessage = nullptr;
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const auto* entry = snapshot.Find(lookupName);
                if (entry == nullptr) {
                    benchmarkFailed = true;
                    failureMessage = "snapshot lookup failed";
                    break;
                }
                checksum += static_cast<double>(entry->name.size());
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("snapshot find", summary);
        duct::bench::Record("snapshot lookup by name", "core-config", summary, kIterations);
    }

    {
        constexpr int kCount = 1000;
        constexpr int kIterations = 50'000;
        std::vector<std::string> names;
        std::vector<CVarPtr<int>> cvars;
        PopulateIntCVars("bench.snapshot.typed", kCount, names, cvars);
        auto snapshotResult = duct::config::CVarRegistry::Instance().BuildSnapshot();
        ASSERT_TRUE(snapshotResult.IsOk()) << snapshotResult.GetError().Message();
        auto snapshot = std::move(snapshotResult).Unwrap();
        const std::string& lookupName = names.back();

        bool benchmarkFailed = false;
        const char* failureMessage = nullptr;
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto result = snapshot.GetAs<int>(lookupName);
                if (result.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "snapshot typed get failed";
                    break;
                }
                checksum += static_cast<double>(result.Unwrap());
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("snapshot get", summary);
        duct::bench::Record("snapshot typed get", "core-config", summary, kIterations);
    }

    RecordPublishBenchmark<kBatches>("publish 100", "publish 100 cvars", "bench.publish.100", 100,
                                     500);
    RecordPublishBenchmark<kBatches>("publish 1000", "publish 1000 cvars", "bench.publish.1000",
                                     1000, 100);
    RecordPublishBenchmark<kBatches>("publish 10000", "publish 10000 cvars", "bench.publish.10000",
                                     10000, 20);

    {
        constexpr int kCount = 1000;
        constexpr int kIterations = 100;
        std::vector<std::string> names;
        std::vector<std::string> values;
        std::vector<CVarPtr<std::string>> cvars;
        PopulateStringCVars("bench.publish.string", kCount, names, values, cvars);

        duct::config::CVarSnapshotStore store;
        bool benchmarkFailed = false;
        const char* failureMessage = nullptr;
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto result = store.PublishFromRegistry(duct::config::CVarRegistry::Instance());
                if (result.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "publish string snapshot failed";
                    break;
                }
                auto snapshot = store.Acquire();
                if (snapshot == nullptr) {
                    benchmarkFailed = true;
                    failureMessage = "string snapshot acquire returned null";
                    break;
                }
                checksum += static_cast<double>(snapshot->Count());
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("publish strings", summary);
        duct::bench::Record("publish 1000 string cvars", "core-config", summary, kIterations);
    }
}
