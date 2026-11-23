#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"
#include "engine/core/log/log_sinks.h"
#include "engine/core/log/recent_log.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <utility>

TEST(Log, WritesStructuredErrorsToRecentEntriesAndFile) {
    using namespace duct;
    const std::string path = "duct_structured_error_test.log";
    ASSERT_TRUE(log::Shutdown().IsOk());
    ASSERT_TRUE(
        log::Init({.enableConsoleSink = false, .filePath = path.c_str(), .truncateFile = true})
            .IsOk());
    log::SetLevel(log::Level::Debug);
    const auto error = Error(ErrorCode::InvalidData, "Corrupt data", ErrorSubsystem::Resource)
                           .WithContext("Loading mesh");
    const auto line = __LINE__ + 1;
    log::WriteErrorAt(log::Level::Warn, {"LogTest"}, __FILE__, line, error);
    const auto snapshot = log::SnapshotRecentEntries();
    ASSERT_TRUE(log::Shutdown().IsOk());
    ASSERT_EQ(snapshot.entries.size(), 1U);
    const auto& entry = snapshot.entries.front().entry;
    EXPECT_EQ(entry.message, "Loading mesh: Corrupt data [Resource/InvalidData]");
    EXPECT_EQ(entry.detail, FormatErrorDetail(error));
    EXPECT_EQ(entry.line, line);
    EXPECT_EQ(entry.file, __FILE__);
    std::ifstream stream(path);
    ASSERT_TRUE(stream.is_open());
    const std::string text((std::istreambuf_iterator<char>(stream)), {});
    EXPECT_NE(text.find(entry.message), std::string::npos);
    EXPECT_NE(text.find(entry.detail), std::string::npos);
    stream.close();
    std::filesystem::remove(path);
}

TEST(Log, ExplicitVerboseDiagnosticsReachTheSinkWithoutConsumingRecentCapacity) {
    using namespace duct;
    const std::string path = "duct_verbose_test.log";
    ASSERT_TRUE(log::Shutdown().IsOk());
    ASSERT_TRUE(log::Init({.enableConsoleSink = false,
                           .filePath = path.c_str(),
                           .truncateFile = true,
                           .recentEntryCapacity = 2})
                    .IsOk());
    log::SetLevel(log::Level::Verbose);
    DUCT_LOG_WARN((log::Category{"Editor"}), "retained warning");
    const auto before = log::GetRecentRevision();
    for (int i = 0; i < 8; ++i)
        DUCT_LOG_VERBOSE((log::Category{"Vulkan"}), "Buffer created %d", i);
    EXPECT_EQ(log::GetRecentRevision().value, before.value);
    const auto snapshot = log::SnapshotRecentEntries();
    ASSERT_TRUE(log::Shutdown().IsOk());
    ASSERT_EQ(snapshot.entries.size(), 1U);
    EXPECT_EQ(snapshot.entries.front().entry.message, "retained warning");
    EXPECT_EQ(snapshot.evictedEntryCount, 0U);
    std::ifstream stream(path);
    ASSERT_TRUE(stream.is_open());
    const std::string text((std::istreambuf_iterator<char>(stream)), {});
    EXPECT_NE(text.find("[Verbose] [Vulkan] Buffer created 7"), std::string::npos);
    stream.close();
    std::filesystem::remove(path);
}

TEST(Log, MigratedCases) {
    const std::string testLogPath = "duct_engine_test.log";

    (void)duct::log::Shutdown();
    ASSERT_TRUE(duct::log::Init({.enableConsoleSink = true,
                                 .enableFileSink = false,
                                 .filePath = "",
                                 .truncateFile = false})
                    .IsOk());
    duct::log::SetLevel(duct::log::Level::Verbose);
    auto fileSink = duct::log::FileSink::Create(testLogPath, true);
    ASSERT_TRUE(fileSink.IsOk()) << fileSink.GetError().Message();
    ASSERT_TRUE(duct::log::AddSink(std::move(fileSink).Unwrap()).IsOk());

    const duct::log::Category coreCategory{"Core", duct::log::Level::Verbose};

    DUCT_LOG_INFO(coreCategory, "Hello %s", "Duct");
    duct::log::SetLevel(duct::log::Level::Warn);
    DUCT_LOG_INFO(coreCategory, "Hidden %d", 1);
    DUCT_LOG_WARN(coreCategory, "Visible %d", 2);

    ASSERT_TRUE(duct::log::Flush().IsOk());
    ASSERT_TRUE(duct::log::Shutdown().IsOk());

    std::ifstream stream(testLogPath);
    EXPECT_TRUE(stream.is_open());
    const std::string content((std::istreambuf_iterator<char>(stream)),
                              std::istreambuf_iterator<char>());

    EXPECT_TRUE(content.find("Hello Duct") != std::string::npos);
    EXPECT_TRUE(content.find("Visible 2") != std::string::npos);
    EXPECT_TRUE(content.find("Hidden 1") == std::string::npos);
    stream.close();
    std::filesystem::remove(testLogPath);
}

TEST(Log, CapturesCallSiteLocation) {
    const std::string testLogPath = "duct_engine_test_location.log";

    (void)duct::log::Shutdown();
    ASSERT_TRUE(duct::log::Init({.enableConsoleSink = true,
                                 .enableFileSink = false,
                                 .filePath = "",
                                 .truncateFile = false})
                    .IsOk());
    duct::log::SetLevel(duct::log::Level::Verbose);
    auto fileSink = duct::log::FileSink::Create(testLogPath, true);
    ASSERT_TRUE(fileSink.IsOk()) << fileSink.GetError().Message();
    ASSERT_TRUE(duct::log::AddSink(std::move(fileSink).Unwrap()).IsOk());

    const duct::log::Category coreCategory{"Core", duct::log::Level::Verbose};

    // Macro path records this source file and line.
    DUCT_LOG_INFO(coreCategory, "WithLocation");
    // Direct Write path carries no location and must not emit a "(file:line)" suffix.
    duct::log::Write(duct::log::Level::Info, coreCategory, "WithoutLocation");

    ASSERT_TRUE(duct::log::Flush().IsOk());
    ASSERT_TRUE(duct::log::Shutdown().IsOk());

    std::ifstream stream(testLogPath);
    EXPECT_TRUE(stream.is_open());
    const std::string content((std::istreambuf_iterator<char>(stream)),
                              std::istreambuf_iterator<char>());
    stream.close();
    std::filesystem::remove(testLogPath);

    // The macro-emitted line names this test file.
    EXPECT_TRUE(content.find("test_log.cpp:") != std::string::npos);
    EXPECT_TRUE(content.find("WithLocation") != std::string::npos);

    // The direct Write line has no location suffix.
    const auto withoutPos = content.find("WithoutLocation");
    ASSERT_TRUE(withoutPos != std::string::npos);
    const auto lineEnd = content.find('\n', withoutPos);
    const std::string withoutLine = content.substr(withoutPos, lineEnd - withoutPos);
    EXPECT_TRUE(withoutLine.find("(") == std::string::npos);
}

TEST(Log, FatalWritesAndFlushesItsMessageBeforeAbort) {
    const std::string path = "duct_fatal_test.log";
    std::filesystem::remove(path);
    EXPECT_DEATH(
        {
            (void)duct::log::Shutdown();
            duct::log::Init({.enableConsoleSink = false,
                             .enableFileSink = true,
                             .filePath = path.c_str(),
                             .truncateFile = true})
                .Unwrap();
            duct::Fatal("LogTest", "fatal diagnostic persisted before abort");
        },
        "fatal diagnostic persisted before abort");
    std::ifstream stream(path);
    ASSERT_TRUE(stream.is_open());
    const std::string content((std::istreambuf_iterator<char>(stream)),
                              std::istreambuf_iterator<char>());
    EXPECT_NE(content.find("fatal diagnostic persisted before abort"), std::string::npos);
    EXPECT_NE(content.find("test_log.cpp"), std::string::npos);
    stream.close();
    std::filesystem::remove(path);
}
