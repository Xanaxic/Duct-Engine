#include "engine/core/log/async_log_sink.h"
#include "engine/core/log/log.h"
#include "engine/core/log/log_ring_buffer.h"
#include "engine/core/log/log_sinks.h"
#include "engine/core/log/recent_log.h"

#include "../../math/bench_utils.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

static const bool kFlushEnvRegistered = [] {
    duct::bench::RegisterBenchmarkFlush();
    return true;
}();

namespace {

class NullSink final : public duct::log::LogSink {
  public:
    [[nodiscard]] duct::Result<void> Write(const duct::log::LogEntry&) override {
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] duct::Result<void> Flush() override { return duct::Result<void>::Ok(); }
};

class CountingSink final : public duct::log::LogSink {
  public:
    [[nodiscard]] duct::Result<void> Write(const duct::log::LogEntry&) override {
        count_.fetch_add(1, std::memory_order_relaxed);
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] duct::Result<void> Flush() override { return duct::Result<void>::Ok(); }

    [[nodiscard]] int Count() const noexcept { return count_.load(std::memory_order_relaxed); }

  private:
    std::atomic<int> count_{0};
};

struct BlockingSinkState {
    std::mutex mutex;
    std::condition_variable entered;
    std::condition_variable release;
    bool enteredWrite = false;
    bool releaseWrite = false;
};

class BlockingSink final : public duct::log::LogSink {
  public:
    explicit BlockingSink(std::shared_ptr<BlockingSinkState> state) : state_(std::move(state)) {}

    [[nodiscard]] duct::Result<void> Write(const duct::log::LogEntry&) override {
        std::unique_lock lock(state_->mutex);
        state_->enteredWrite = true;
        state_->entered.notify_all();
        state_->release.wait(lock, [this] { return state_->releaseWrite; });
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] duct::Result<void> Flush() override { return duct::Result<void>::Ok(); }

  private:
    std::shared_ptr<BlockingSinkState> state_;
};

[[nodiscard]] duct::log::LogEntry MakeEntry() {
    return duct::log::LogEntry{
        .level = duct::log::Level::Info,
        .category = "Benchmark",
        .message = "message",
        .timestamp = std::chrono::system_clock::now(),
        .file = "bench_log.cpp",
        .line = 1,
    };
}

} // namespace

TEST(CoreLogBenchmark, RecordsTiming) {
    constexpr int kIterations = 50'000;
    constexpr int kAsyncIterations = 20'000;
    constexpr int kDropIterations = 10'000;
    constexpr std::size_t kBatches = 7;

    {
        (void)duct::log::Shutdown();
        const duct::log::LogConfig config{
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
                checksum += static_cast<double>(duct::log::QueryRecentLogRevision().value);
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
                        static_cast<double>(duct::log::SnapshotRecentLogEntries().entries.size());
                }
                return checksum;
            });
        duct::bench::PrintResult("recent snapshot", snapshotSummary);
        duct::bench::Record("recent log snapshot copy", "core-log", snapshotSummary, kIterations);
        ASSERT_TRUE(duct::log::Shutdown().IsOk());
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kIterations, [&](int iterations) {
            duct::log::LogRingBuffer buffer(1024);
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto result = buffer.Push(MakeEntry());
                if (result.IsErr()) {
                    return -1.0;
                }
                checksum += static_cast<double>(buffer.Size());
            }
            return checksum;
        });
        duct::bench::PrintResult("ring push", summary);
        duct::bench::Record("ring buffer push", "core-log", summary, kIterations);
    }

    {
        auto countingSink = std::make_unique<CountingSink>();
        auto* rawCountingSink = countingSink.get();
        auto asyncResult = duct::log::AsyncLogSink::Create(
            std::move(countingSink),
            {.queueCapacity = 4096, .fullPolicy = duct::log::AsyncQueueFullPolicy::Block});
        ASSERT_TRUE(asyncResult.IsOk()) << asyncResult.GetError().Message();
        auto asyncSink = std::move(asyncResult).Unwrap();

        const auto summary = duct::bench::Measure<kBatches>(kAsyncIterations, [&](int iterations) {
            double checksum = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto result = asyncSink->Write(MakeEntry());
                if (result.IsErr()) {
                    return -1.0;
                }
                checksum += static_cast<double>(i & 0xFF);
            }
            auto flushResult = asyncSink->Flush();
            if (flushResult.IsErr()) {
                return -1.0;
            }
            return checksum;
        });
        EXPECT_GE(rawCountingSink->Count(), kAsyncIterations);
        duct::bench::PrintResult("async enqueue", summary);
        duct::bench::Record("async enqueue and flush", "core-log", summary, kAsyncIterations);
        EXPECT_TRUE(asyncSink->Shutdown().IsOk());
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kAsyncIterations, [&](int iterations) {
            auto countingSink = std::make_unique<CountingSink>();
            auto* rawCountingSink = countingSink.get();
            auto asyncResult = duct::log::AsyncLogSink::Create(
                std::move(countingSink),
                {.queueCapacity = 4096, .fullPolicy = duct::log::AsyncQueueFullPolicy::Block});
            if (asyncResult.IsErr()) {
                return -1.0;
            }
            auto asyncSink = std::move(asyncResult).Unwrap();

            for (int i = 0; i < iterations; ++i) {
                auto result = asyncSink->Write(MakeEntry());
                if (result.IsErr()) {
                    return -1.0;
                }
            }
            auto shutdownResult = asyncSink->Shutdown();
            if (shutdownResult.IsErr()) {
                return -1.0;
            }
            return static_cast<double>(rawCountingSink->Count());
        });
        duct::bench::PrintResult("async drain", summary);
        duct::bench::Record("async shutdown drain", "core-log", summary, kAsyncIterations);
    }

    {
        const auto summary = duct::bench::Measure<kBatches>(kDropIterations, [&](int iterations) {
            auto state = std::make_shared<BlockingSinkState>();
            auto asyncResult = duct::log::AsyncLogSink::Create(
                std::make_unique<BlockingSink>(state),
                {.queueCapacity = 1, .fullPolicy = duct::log::AsyncQueueFullPolicy::DropNewest});
            if (asyncResult.IsErr()) {
                return -1.0;
            }
            auto asyncSink = std::move(asyncResult).Unwrap();
            if (asyncSink->Write(MakeEntry()).IsErr()) {
                return -1.0;
            }
            {
                std::unique_lock lock(state->mutex);
                state->entered.wait(lock, [&state] { return state->enteredWrite; });
            }
            if (asyncSink->Write(MakeEntry()).IsErr()) {
                return -1.0;
            }

            double dropped = 0.0;
            for (int i = 0; i < iterations; ++i) {
                auto result = asyncSink->Write(MakeEntry());
                if (result.IsErr()) {
                    dropped += 1.0;
                }
            }

            {
                std::scoped_lock lock(state->mutex);
                state->releaseWrite = true;
            }
            state->release.notify_all();
            (void)asyncSink->Shutdown();
            return dropped;
        });
        duct::bench::PrintResult("drop newest", summary);
        duct::bench::Record("async drop newest full queue", "core-log", summary, kDropIterations);
    }
}
