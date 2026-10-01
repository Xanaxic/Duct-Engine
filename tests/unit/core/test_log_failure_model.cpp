#include "engine/core/log/log.h"
#include "engine/core/log/log_sinks.h"
#include "engine/core/log/recent_log.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <utility>

namespace {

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
