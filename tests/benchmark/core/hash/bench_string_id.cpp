#include "engine/core/hash/string_interner.h"

#include "../../math/bench_utils.h"

#include <cstddef>
#include <gtest/gtest.h>
#include <string>
#include <string_view>
#include <vector>

static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

namespace {

[[nodiscard]] auto MakeStrings(std::size_t count, std::string_view prefix)
    -> std::vector<std::string> {
    std::vector<std::string> strings;
    strings.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        strings.push_back(std::string(prefix) + std::to_string(i));
    }
    return strings;
}

} // namespace

TEST(CoreHashStringIdBenchmark, RecordsTiming) {
    constexpr int kIterations = 50'000;
    constexpr int kNewInternIterations = 20'000;
    constexpr int kRebuildIterations = 1'000;
    constexpr std::size_t kBatches = 7;
    constexpr std::size_t kLookupSetSize = 1024;
    constexpr std::size_t kRebuildSetSize = 64;

    bool benchmarkFailed = false;
    const char* failureMessage = nullptr;

    const std::vector<std::string> newStrings =
        MakeStrings(static_cast<std::size_t>(kNewInternIterations), "bench.new.");
    const std::vector<std::string> lookupStrings = MakeStrings(kLookupSetSize, "bench.lookup.");
    const std::vector<std::string> rebuildStrings = MakeStrings(kRebuildSetSize, "bench.rebuild.");

    {
        const auto summary =
            duct::bench::Measure<kBatches>(kNewInternIterations, [&](int iterations) {
                duct::core::StringInterner interner;
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    auto id = interner.Intern(newStrings[static_cast<std::size_t>(i)]);
                    if (id.IsErr()) {
                        benchmarkFailed = true;
                        failureMessage = "intern new failed";
                        break;
                    }
                    checksum += static_cast<double>(id.Unwrap().value & 0xFFFFU);
                }
                return checksum;
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("intern new", summary);
        duct::bench::Record("intern new", "core-hash-string-id", summary, kNewInternIterations);
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            duct::core::StringInterner interner;
            auto original = interner.Intern("bench.repeated.symbol");
            if (original.IsErr()) {
                benchmarkFailed = true;
                failureMessage = "intern repeated setup failed";
                return 0.0;
            }

            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto id = interner.Intern("bench.repeated.symbol");
                if (id.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "intern repeated failed";
                    break;
                }
                checksum += static_cast<double>(id.Unwrap().value & 0xFFFFU);
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("intern repeat", summary);
        duct::bench::Record("intern repeated", "core-hash-string-id", summary, kIterations);
    }

    {
        duct::core::StringInterner interner;
        std::vector<duct::core::StringId> idsA;
        std::vector<duct::core::StringId> idsB;
        idsA.reserve(kLookupSetSize);
        idsB.reserve(kLookupSetSize);
        for (std::size_t i = 0; i < kLookupSetSize; ++i) {
            auto id = interner.Intern(lookupStrings[i]);
            ASSERT_TRUE(id.IsOk());
            idsA.push_back(id.Unwrap());
        }
        for (std::size_t i = 0; i < kLookupSetSize; ++i) {
            idsB.push_back((i & 1U) == 0U ? idsA[i] : idsA[(i + 1U) % idsA.size()]);
        }

        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const auto index = static_cast<std::size_t>(i) % idsA.size();
                const bool equal = idsA[index] == idsB[index];
                checksum += equal ? 1.0 : 2.0;
            }
            return checksum;
        });
        duct::bench::PrintResult("id compare", summary);
        duct::bench::Record("id compare", "core-hash-string-id", summary, kIterations);
    }

    {
        std::vector<std::string> stringsB;
        stringsB.reserve(kLookupSetSize);
        for (std::size_t i = 0; i < kLookupSetSize; ++i) {
            stringsB.push_back((i & 1U) == 0U ? lookupStrings[i]
                                              : lookupStrings[(i + 1U) % lookupStrings.size()]);
        }

        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const auto index = static_cast<std::size_t>(i) % lookupStrings.size();
                const bool equal = lookupStrings[index] == stringsB[index];
                checksum += equal ? 1.0 : 2.0;
            }
            return checksum;
        });
        duct::bench::PrintResult("string compare", summary);
        duct::bench::Record("string compare", "core-hash-string-id", summary, kIterations);
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            duct::core::StringInterner interner;
            std::vector<duct::core::StringId> ids;
            ids.reserve(kLookupSetSize);
            for (const std::string& text : lookupStrings) {
                auto id = interner.Intern(text);
                if (id.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "reverse lookup setup failed";
                    return 0.0;
                }
                ids.push_back(id.Unwrap());
            }

            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                const auto& id = ids[static_cast<std::size_t>(i) % ids.size()];
                auto text = interner.Find(id);
                if (text.IsErr()) {
                    benchmarkFailed = true;
                    failureMessage = "reverse lookup failed";
                    break;
                }
                checksum += static_cast<double>(text.Unwrap().size());
            }
            return checksum;
        });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("reverse lookup", summary);
        duct::bench::Record("reverse lookup", "core-hash-string-id", summary, kIterations);
    }

    {
        const auto summary =
            duct::bench::Measure<kBatches>(kRebuildIterations, [&](int iterations) {
                duct::core::StringInterner interner;
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    interner.Clear();
                    for (const std::string& text : rebuildStrings) {
                        auto id = interner.Intern(text);
                        if (id.IsErr()) {
                            benchmarkFailed = true;
                            failureMessage = "clear/rebuild failed";
                            break;
                        }
                        checksum += static_cast<double>(id.Unwrap().value & 0xFFU);
                    }
                    if (benchmarkFailed) {
                        break;
                    }
                }
                return checksum;
            });
        ASSERT_FALSE(benchmarkFailed) << failureMessage;
        duct::bench::PrintResult("clear rebuild", summary);
        duct::bench::Record("clear/rebuild", "core-hash-string-id", summary, kRebuildIterations);
    }
}
