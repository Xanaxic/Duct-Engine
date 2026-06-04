#include "engine/core/log/log.h"
#include "engine/core/log/log_sinks.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>

TEST(Log, MigratedCases) {
    const std::string testLogPath = "duct_engine_test.log";

    duct::log::Shutdown();
    duct::log::Init();
    duct::log::SetLevel(duct::log::Level::Verbose);
    duct::log::AddSink(std::make_unique<duct::log::FileSink>(testLogPath, true));

    const duct::log::Category coreCategory{"Core", duct::log::Level::Verbose};

    DUCT_LOG_INFO(coreCategory, "Hello %s", "Duct");
    duct::log::SetLevel(duct::log::Level::Warn);
    DUCT_LOG_INFO(coreCategory, "Hidden %d", 1);
    DUCT_LOG_WARN(coreCategory, "Visible %d", 2);

    duct::log::Flush();
    duct::log::Shutdown();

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
