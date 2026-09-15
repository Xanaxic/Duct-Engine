#include "engine/core/log/async_log_sink.h"
#include "engine/core/log/log.h"
#include "engine/core/log/log_ring_buffer.h"
#include "engine/core/log/log_sinks.h"
#include "engine/core/log/recent_log.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

namespace {

class CountingSink final : public duct::log::Sink {
  public:
    [[nodiscard]] duct::Result<void> Write(const duct::log::Entry&) override {
        count_.fetch_add(1, std::memory_order_relaxed);
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] duct::Result<void> Flush() override { return duct::Result<void>::Ok(); }

    [[nodiscard]] int Count() const noexcept { return count_.load(std::memory_order_relaxed); }

  private:
    std::atomic<int> count_{0};
};

class FailingWriteSink final : public duct::log::Sink {
  public:
    [[nodiscard]] duct::Result<void> Write(const duct::log::Entry&) override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "write failed",
                                       duct::ErrorSubsystem::Core);
    }

    [[nodiscard]] duct::Result<void> Flush() override { return duct::Result<void>::Ok(); }
};

class FailingFlushSink final : public duct::log::Sink {
  public:
    [[nodiscard]] duct::Result<void> Write(const duct::log::Entry&) override {
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] duct::Result<void> Flush() override {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "flush failed",
                                       duct::ErrorSubsystem::Core);
    }
};

class CapturingSink final : public duct::log::Sink {
  public:
    [[nodiscard]] duct::Result<void> Write(const duct::log::Entry& entry) override {
        message = entry.message;
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] duct::Result<void> Flush() override { return duct::Result<void>::Ok(); }

    std::string message;
};

struct BlockingSinkState {
    std::mutex mutex;
    std::condition_variable entered;
    std::condition_variable release;
    bool enteredWrite = false;
    bool releaseWrite = false;
};

class BlockingSink final : public duct::log::Sink {
  public:
    explicit BlockingSink(std::shared_ptr<BlockingSinkState> state) : state_(std::move(state)) {}

    [[nodiscard]] duct::Result<void> Write(const duct::log::Entry&) override {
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

struct ConcurrentDetectingSinkState {
    std::mutex mutex;
    std::condition_variable entered;
    std::condition_variable release;
    int activeWrites = 0;
    int enteredWrites = 0;
    bool releaseWrites = false;
    bool concurrentWrite = false;
};

class ConcurrentDetectingBlockingSink final : public duct::log::Sink {
  public:
    explicit ConcurrentDetectingBlockingSink(std::shared_ptr<ConcurrentDetectingSinkState> state)
        : state_(std::move(state)) {}

    [[nodiscard]] duct::Result<void> Write(const duct::log::Entry&) override {
        std::unique_lock lock(state_->mutex);
        if (state_->activeWrites > 0) {
            state_->concurrentWrite = true;
        }
        ++state_->activeWrites;
        ++state_->enteredWrites;
        state_->entered.notify_all();
        state_->release.wait(lock, [this] { return state_->releaseWrites; });
        --state_->activeWrites;
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] duct::Result<void> Flush() override { return duct::Result<void>::Ok(); }

  private:
    std::shared_ptr<ConcurrentDetectingSinkState> state_;
};

[[nodiscard]] duct::log::Entry MakeEntry(const char* category, const char* message) {
    return duct::log::Entry{
        .level = duct::log::Level::Info,
        .category = category,
        .message = message,
        .timestamp = std::chrono::system_clock::now(),
        .file = "test.cpp",
        .line = 1,
    };
}

} // namespace

TEST(LogFailureModel, FileSinkCreateFailureReturnsErr) {
    const auto directoryPath = std::filesystem::temp_directory_path().string();
    auto sink = duct::log::FileSink::Create(directoryPath, true);
    EXPECT_TRUE(sink.IsErr());
}

TEST(LogFailureModel, InitWithFileSinkFailureReturnsErr) {
    (void)duct::log::Shutdown();
    const auto directoryPath = std::filesystem::temp_directory_path().string();
    const duct::log::Config config{
        .enableConsoleSink = false,
        .enableFileSink = true,
        .filePath = directoryPath.c_str(),
        .truncateFile = true,
    };

    auto result = duct::log::Init(config);
    EXPECT_TRUE(result.IsErr());
    const auto health = duct::log::GetHealth();
    EXPECT_FALSE(health.initialized);
    ASSERT_TRUE(health.firstError.has_value());
    ASSERT_TRUE(health.lastError.has_value());
    EXPECT_EQ(health.firstError->Code(), result.GetError().Code());
}

TEST(LogFailureModel, ExplicitConsoleOnlyInitSucceedsWithInvalidFilePath) {
    (void)duct::log::Shutdown();
    const duct::log::Config config{
        .enableConsoleSink = true,
        .enableFileSink = false,
        .filePath = "",
        .truncateFile = false,
    };

    auto result = duct::log::Init(config);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(duct::log::GetHealth().initialized);
    EXPECT_TRUE(duct::log::Shutdown().IsOk());
}

TEST(LogFailureModel, RepeatedInitWhileInitializedKeepsOneSinkRegistration) {
    (void)duct::log::Shutdown();
    const std::string testLogPath = "duct_engine_repeated_init.log";
    const duct::log::Config config{
        .enableConsoleSink = false,
        .enableFileSink = true,
        .filePath = testLogPath.c_str(),
        .truncateFile = true,
    };
    ASSERT_TRUE(duct::log::Init(config).IsOk());
    ASSERT_TRUE(duct::log::Init(config).IsOk());

    duct::log::SetLevel(duct::log::Level::Verbose);
    duct::log::Write(duct::log::Level::Info, duct::log::Category{"RepeatedInit"}, "marker-line");
    ASSERT_TRUE(duct::log::Flush().IsOk());
    ASSERT_TRUE(duct::log::Shutdown().IsOk());

    std::ifstream stream(testLogPath);
    ASSERT_TRUE(stream.is_open());
    const std::string content((std::istreambuf_iterator<char>(stream)),
                              std::istreambuf_iterator<char>());
    stream.close();
    std::filesystem::remove(testLogPath);

    std::size_t occurrences = 0;
    for (std::size_t pos = content.find("marker-line"); pos != std::string::npos;
         pos = content.find("marker-line", pos + 1)) {
        ++occurrences;
    }
    EXPECT_EQ(occurrences, 1U) << "second Init must not register another file sink";
}

TEST(LogFailureModel, AddSinkRejectsNull) {
    (void)duct::log::Shutdown();
    auto result = duct::log::AddSink(nullptr);
    EXPECT_TRUE(result.IsErr());
    const auto health = duct::log::GetHealth();
    EXPECT_TRUE(health.firstError.has_value());
}

TEST(LogFailureModel, FlushPropagatesSinkFailure) {
    (void)duct::log::Shutdown();
    ASSERT_TRUE(duct::log::Init({.enableConsoleSink = true,
                                 .enableFileSink = false,
                                 .filePath = "",
                                 .truncateFile = false})
                    .IsOk());
    ASSERT_TRUE(duct::log::AddSink(std::make_unique<FailingFlushSink>()).IsOk());

    auto result = duct::log::Flush();
    EXPECT_TRUE(result.IsErr());
    const auto health = duct::log::GetHealth();
    EXPECT_EQ(health.sinkFlushFailureCount, 1U);
    (void)duct::log::Shutdown();
}

TEST(LogFailureModel, ShutdownReportsPendingWriteFailure) {
    (void)duct::log::Shutdown();
    ASSERT_TRUE(duct::log::Init({.enableConsoleSink = true,
                                 .enableFileSink = false,
                                 .filePath = "",
                                 .truncateFile = false})
                    .IsOk());
    ASSERT_TRUE(duct::log::AddSink(std::make_unique<FailingWriteSink>()).IsOk());

    duct::log::Write(duct::log::Level::Info, duct::log::Category{"Test"}, "message");
    auto result = duct::log::Shutdown();
    EXPECT_TRUE(result.IsErr());
    const auto health = duct::log::GetHealth();
    EXPECT_EQ(health.sinkWriteFailureCount, 1U);
}

TEST(LogFailureModel, MultipleSinkFailuresKeepFirstRootLastHealthAndRelatedOrder) {
    (void)duct::log::Shutdown();
    ASSERT_TRUE(duct::log::Init({.enableConsoleSink = false,
                                 .enableFileSink = false,
                                 .filePath = "",
                                 .truncateFile = false})
                    .IsOk());
    ASSERT_TRUE(duct::log::AddSink(std::make_unique<FailingWriteSink>()).IsOk());
    ASSERT_TRUE(duct::log::AddSink(std::make_unique<FailingWriteSink>()).IsOk());

    duct::log::Write(duct::log::Level::Info, duct::log::Category{"Test"}, "message");
    const auto health = duct::log::GetHealth();
    ASSERT_TRUE(health.firstError.has_value());
    ASSERT_TRUE(health.lastError.has_value());
    EXPECT_EQ(health.firstError->Message(), "write failed");
    EXPECT_EQ(health.lastError->Message(), "write failed");

    auto result = duct::log::Shutdown();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Message(), "write failed");
    ASSERT_EQ(result.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(result.GetError().RelatedErrors()[0].Message(), "write failed");
}

TEST(LogFailureModel, StructuredErrorLoggingUsesFullFormattedError) {
    (void)duct::log::Shutdown();
    ASSERT_TRUE(duct::log::Init({.enableConsoleSink = false,
                                 .enableFileSink = false,
                                 .filePath = "",
                                 .truncateFile = false})
                    .IsOk());
    auto capture = std::make_unique<CapturingSink>();
    auto* rawCapture = capture.get();
    ASSERT_TRUE(duct::log::AddSink(std::move(capture)).IsOk());

    auto error =
        duct::Error(duct::ErrorCode::BackendFailure, "structured failure",
                    duct::ErrorSubsystem::Rendering,
                    duct::NativeErrorCode{.domain = duct::NativeErrorDomain::Vulkan, .value = -4})
            .WithContext("during test operation")
            .WithRelated(duct::Error(duct::ErrorCode::InvalidState, "cleanup failed",
                                     duct::ErrorSubsystem::Rendering));
    DUCT_LOG_ERROR_OBJECT(duct::log::Category{"Structured"}, error);

    EXPECT_NE(rawCapture->message.find("structured failure"), std::string::npos);
    EXPECT_NE(rawCapture->message.find("during test operation"), std::string::npos);
    EXPECT_NE(rawCapture->message.find("Rendering"), std::string::npos);
    EXPECT_NE(rawCapture->message.find("native=VkResult:-4"), std::string::npos);
    EXPECT_NE(rawCapture->message.find("related"), std::string::npos);
    EXPECT_NE(rawCapture->message.find("cleanup failed"), std::string::npos);
    EXPECT_NE(rawCapture->message.find("test_log_failure_model.cpp"), std::string::npos);
    EXPECT_TRUE(duct::log::Shutdown().IsOk());
}

TEST(LogFailureModel, WriteBeforeInitUsesImplicitConsoleOnlyHealth) {
    (void)duct::log::Shutdown();

    duct::log::Write(duct::log::Level::Info, duct::log::Category{"PreInit"}, "message");

    const auto health = duct::log::GetHealth();
    EXPECT_FALSE(health.initialized);
    EXPECT_TRUE(health.implicitConsoleOnly);
    EXPECT_EQ(health.implicitConsoleOnlyWriteCount, 1U);
    EXPECT_EQ(health.sinkWriteFailureCount, 0U);
    EXPECT_EQ(health.sinkFlushFailureCount, 0U);
    EXPECT_TRUE(duct::log::EmergencyFlush().IsOk());
    EXPECT_TRUE(duct::log::Shutdown().IsOk());
}

TEST(LogFailureModel, RingBufferKeepsLastEntriesWithOwnedStrings) {
    duct::log::RingBuffer buffer(3);

    for (int i = 0; i < 5; ++i) {
        const std::string category = "Category" + std::to_string(i);
        const std::string message = "Message" + std::to_string(i);
        ASSERT_TRUE(buffer.Push(MakeEntry(category.c_str(), message.c_str())).IsOk());
    }

    const auto snapshot = buffer.Snapshot();
    ASSERT_EQ(snapshot.size(), 3U);
    EXPECT_EQ(snapshot[0].category, "Category2");
    EXPECT_EQ(snapshot[0].message, "Message2");
    EXPECT_EQ(snapshot[1].category, "Category3");
    EXPECT_EQ(snapshot[2].category, "Category4");
    EXPECT_EQ(buffer.LostCount(), 2U);
}

TEST(LogFailureModel, LoggerOwnsBoundedSequenceStableRecentHistory) {
    (void)duct::log::Shutdown();
    duct::log::SetLevel(duct::log::Level::Verbose);
    ASSERT_TRUE(duct::log::Init(
                    {.enableConsoleSink = false, .enableFileSink = false, .recentEntryCapacity = 2})
                    .IsOk());

    const duct::log::Category category{"Recent"};
    duct::log::Write(duct::log::Level::Info, category, "first");
    duct::log::Write(duct::log::Level::Warn, category, "second");
    duct::log::Write(duct::log::Level::Error, category, "third");

    const auto snapshot = duct::log::SnapshotRecentEntries();
    ASSERT_EQ(snapshot.entries.size(), 2U);
    EXPECT_EQ(snapshot.entries[0].sequence, 2U);
    EXPECT_EQ(snapshot.entries[0].entry.message, "second");
    EXPECT_EQ(snapshot.entries[1].sequence, 3U);
    EXPECT_EQ(snapshot.entries[1].entry.message, "third");
    EXPECT_EQ(snapshot.evictedEntryCount, 1U);
    EXPECT_EQ(snapshot.nextSequence, 4U);
    EXPECT_TRUE(duct::log::Shutdown().IsOk());
}

TEST(LogFailureModel, RecentHistoryRevisionAndDeltaSkipUnchangedCopies) {
    (void)duct::log::Shutdown();
    duct::log::SetLevel(duct::log::Level::Verbose);
    ASSERT_TRUE(duct::log::Init(
                    {.enableConsoleSink = false, .enableFileSink = false, .recentEntryCapacity = 2})
                    .IsOk());

    const auto initialRevision = duct::log::GetRecentRevision();
    const auto firstSync = duct::log::ReadRecentDelta(0);
    EXPECT_TRUE(firstSync.resetRequired);
    EXPECT_TRUE(firstSync.entries.empty());
    EXPECT_EQ(firstSync.nextSequence, 1U);

    const duct::log::Category category{"Recent"};
    duct::log::Write(duct::log::Level::Info, category, "first");
    const auto afterFirst = duct::log::GetRecentRevision();
    EXPECT_NE(afterFirst.value, initialRevision.value);

    const auto firstDelta = duct::log::ReadRecentDelta(0);
    ASSERT_EQ(firstDelta.entries.size(), 1U);
    EXPECT_TRUE(firstDelta.resetRequired);
    EXPECT_EQ(firstDelta.entries[0].sequence, 1U);
    EXPECT_EQ(firstDelta.firstSequence, 1U);

    duct::log::Write(duct::log::Level::Warn, category, "second");
    const auto append = duct::log::ReadRecentDelta(1);
    ASSERT_EQ(append.entries.size(), 1U);
    EXPECT_FALSE(append.resetRequired);
    EXPECT_EQ(append.entries[0].sequence, 2U);
    EXPECT_EQ(append.entries[0].entry.message, "second");

    const auto quietRevision = duct::log::GetRecentRevision();
    const auto quietDelta = duct::log::ReadRecentDelta(2);
    EXPECT_EQ(duct::log::GetRecentRevision().value, quietRevision.value);
    EXPECT_TRUE(quietDelta.entries.empty());
    EXPECT_FALSE(quietDelta.resetRequired);

    duct::log::Write(duct::log::Level::Error, category, "third");
    const auto evicted = duct::log::ReadRecentDelta(2);
    EXPECT_FALSE(evicted.resetRequired);
    ASSERT_EQ(evicted.entries.size(), 1U);
    EXPECT_EQ(evicted.firstSequence, 2U);
    EXPECT_EQ(evicted.entries[0].sequence, 3U);
    EXPECT_EQ(evicted.entries[0].entry.message, "third");
    EXPECT_EQ(evicted.evictedEntryCount, 1U);

    const auto behind = duct::log::ReadRecentDelta(1);
    EXPECT_TRUE(behind.resetRequired);
    ASSERT_EQ(behind.entries.size(), 2U);
    EXPECT_EQ(behind.entries.front().sequence, 2U);
    EXPECT_TRUE(duct::log::Shutdown().IsOk());
}

TEST(LogFailureModel, AsyncSinkDrainsOnShutdown) {
    auto countingSink = std::make_unique<CountingSink>();
    auto* rawCountingSink = countingSink.get();
    auto async = duct::log::AsyncSink::Create(
        std::move(countingSink),
        {.queueCapacity = 16, .fullPolicy = duct::log::AsyncQueueFullPolicy::DropNewest});
    ASSERT_TRUE(async.IsOk()) << async.GetError().Message();
    auto sink = std::move(async).Unwrap();

    for (int i = 0; i < 8; ++i) {
        ASSERT_TRUE(sink->Write(MakeEntry("Async", "message")).IsOk());
    }

    EXPECT_TRUE(sink->Shutdown().IsOk());
    EXPECT_EQ(rawCountingSink->Count(), 8);
}

TEST(LogFailureModel, AsyncSinkDropNewestReportsLostCount) {
    auto state = std::make_shared<BlockingSinkState>();
    auto async = duct::log::AsyncSink::Create(
        std::make_unique<BlockingSink>(state),
        {.queueCapacity = 1, .fullPolicy = duct::log::AsyncQueueFullPolicy::DropNewest});
    ASSERT_TRUE(async.IsOk()) << async.GetError().Message();
    auto sink = std::move(async).Unwrap();

    ASSERT_TRUE(sink->Write(MakeEntry("Async", "first")).IsOk());
    {
        std::unique_lock lock(state->mutex);
        state->entered.wait(lock, [&state] { return state->enteredWrite; });
    }

    ASSERT_TRUE(sink->Write(MakeEntry("Async", "queued")).IsOk());
    auto dropped = sink->Write(MakeEntry("Async", "dropped"));
    EXPECT_TRUE(dropped.IsErr());
    EXPECT_EQ(sink->LostCount(), 1U);

    {
        std::scoped_lock lock(state->mutex);
        state->releaseWrite = true;
    }
    state->release.notify_all();
    EXPECT_TRUE(sink->Shutdown().IsOk());
}

TEST(LogFailureModel, AsyncEmergencyFlushDoesNotWriteConcurrentlyWithWorker) {
    auto state = std::make_shared<ConcurrentDetectingSinkState>();
    auto async = duct::log::AsyncSink::Create(
        std::make_unique<ConcurrentDetectingBlockingSink>(state),
        {.queueCapacity = 4, .fullPolicy = duct::log::AsyncQueueFullPolicy::DropNewest});
    ASSERT_TRUE(async.IsOk()) << async.GetError().Message();
    auto sink = std::move(async).Unwrap();

    ASSERT_TRUE(sink->Write(MakeEntry("Async", "worker")).IsOk());
    {
        std::unique_lock lock(state->mutex);
        state->entered.wait(lock, [&state] { return state->enteredWrites == 1; });
    }

    ASSERT_TRUE(sink->Write(MakeEntry("Async", "emergency")).IsOk());

    std::atomic<bool> emergencyFinished{false};
    std::thread emergencyThread([&] {
        EXPECT_TRUE(sink->EmergencyFlush().IsOk());
        emergencyFinished.store(true, std::memory_order_release);
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_FALSE(emergencyFinished.load(std::memory_order_acquire));
    {
        std::scoped_lock lock(state->mutex);
        EXPECT_FALSE(state->concurrentWrite);
        state->releaseWrites = true;
    }
    state->release.notify_all();
    emergencyThread.join();

    EXPECT_TRUE(sink->Shutdown().IsOk());
    EXPECT_EQ(state->enteredWrites, 2);
    EXPECT_FALSE(state->concurrentWrite);
}

TEST(LogFailureModel, AsyncWorkerWriteFailureIsRecordedAsWriteFailure) {
    (void)duct::log::Shutdown();
    ASSERT_TRUE(duct::log::Init({.enableConsoleSink = false,
                                 .enableFileSink = false,
                                 .filePath = "",
                                 .truncateFile = false})
                    .IsOk());

    auto async = duct::log::AsyncSink::Create(
        std::make_unique<FailingWriteSink>(),
        {.queueCapacity = 4, .fullPolicy = duct::log::AsyncQueueFullPolicy::DropNewest});
    ASSERT_TRUE(async.IsOk()) << async.GetError().Message();
    ASSERT_TRUE(duct::log::AddSink(std::move(async).Unwrap()).IsOk());

    duct::log::Write(duct::log::Level::Info, duct::log::Category{"Async"}, "message 1");
    duct::log::Write(duct::log::Level::Info, duct::log::Category{"Async"}, "message 2");
    auto result = duct::log::Flush();
    ASSERT_TRUE(result.IsErr());
    ASSERT_EQ(result.GetError().RelatedErrors().size(), 1U);

    const auto health = duct::log::GetHealth();
    EXPECT_EQ(health.sinkWriteFailureCount, 1U);
    EXPECT_EQ(health.sinkFlushFailureCount, 0U);
    (void)duct::log::Shutdown();
}
