#include "engine/core/log/log.h"
#include "engine/core/log/log_sinks.h"
#include "engine/core/log/recent_log.h"

#include "../../math/bench_utils.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <string>
#include <utility>

static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

namespace {

class NullSink final : public duct::log::Sink {
  public:
    [[nodiscard]] duct::Result<void> Write(const duct::log::Entry&) override {
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] duct::Result<void> Flush() override { return duct::Result<void>::Ok(); }
};

} // namespace

TEST(CoreLogBenchmark, RecordsTiming) {
    constexpr int kIterations = 50'000;
    constexpr std::size_t kBatches = 7;

    {
        (void)duct::log::Shutdown();
        const duct::log::Config config{
            .enableConsoleSink = false,
            .enableFileSink = false,
            .filePath = "",
            .truncateFile = false,
        };
        ASSERT_TRUE(duct::log::Init(config).IsOk());
        ASSERT_TRUE(duct::log::AddSink(std::make_unique<NullSink>()).IsOk());
        duct::log::SetLevel(duct::log::Level::Verbose);

        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            const duct::log::Category category{"Bench", duct::log::Level::Verbose};
            for (int i = 0; i < iterations; ++i) {
                duct::log::Write(duct::log::Level::Info, category, "log %d", i);
                checksum += static_cast<double>(i & 0xFF);
            }
            return checksum;
        });
        duct::bench::PrintResult("facade write", summary);
        duct::bench::Record("facade write null sink", "core-log", summary, kIterations);

        const duct::log::Category fillCategory{"Bench", duct::log::Level::Verbose};
        for (int i = 0; i < 512; ++i) {
            duct::log::Write(duct::log::Level::Info, fillCategory, "seed %d", i);
        }
        const auto querySummary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                checksum += static_cast<double>(duct::log::GetRecentRevision().value);
            }
            return checksum;
        });
        duct::bench::PrintResult("recent revision query", querySummary);
        duct::bench::Record("recent log revision query", "core-log", querySummary, kIterations);
        const auto snapshotSummary =
            duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
                double checksum = 0.0;
                for (int i = 0; i < iterations; ++i) {
                    checksum +=
                        static_cast<double>(duct::log::SnapshotRecentEntries().entries.size());
                }
                return checksum;
            });
        duct::bench::PrintResult("recent snapshot", snapshotSummary);
        duct::bench::Record("recent log snapshot copy", "core-log", snapshotSummary, kIterations);
        ASSERT_TRUE(duct::log::Shutdown().IsOk());
    }
}
