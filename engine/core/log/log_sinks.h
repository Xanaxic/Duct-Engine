#pragma once

#include "log.h"

#include <chrono>
#include <fstream>
#include <string>

namespace duct {
namespace log {

struct LogEntry {
    Level level = Level::Info;
    const char* category = "Default";
    std::string message{};
    std::chrono::system_clock::time_point timestamp{};
    const char* file = "";
    int line = 0;
};

class LogSink {
public:
    virtual ~LogSink() = default;

    virtual void Write(const LogEntry& entry) = 0;
    virtual void Flush() = 0;
};

class ConsoleSink final : public LogSink {
public:
    void Write(const LogEntry& entry) override;
    void Flush() override;
};

class FileSink final : public LogSink {
public:
    explicit FileSink(const std::string& path = "duct_engine.log", bool truncate = false);

    void Write(const LogEntry& entry) override;
    void Flush() override;

private:
    std::ofstream stream_;
};

} // namespace log
} // namespace duct
