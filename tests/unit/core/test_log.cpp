#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"
#include "engine/core/log/log_sinks.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <utility>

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
