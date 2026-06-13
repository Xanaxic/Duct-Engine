#pragma once

#include "engine/core/error/result.h"
#include "log.h"

#include <chrono>
#include <cstdint>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>

namespace duct::log {

enum class LogSinkFailureSource : std::uint8_t {
    Write,
    Flush,
};

struct LogEntry {
    Level level = Level::Info;
    const char* category = "Default";
    std::string message{};
    std::chrono::system_clock::time_point timestamp{};
    const char* file = "";
    int line = 0;
};

struct OwnedLogEntry {
    Level level = Level::Info;
    std::string category = "Default";
    std::string message{};
    std::chrono::system_clock::time_point timestamp{};
    std::string file{};
    int line = 0;

    [[nodiscard]] static OwnedLogEntry From(const LogEntry& entry);
    [[nodiscard]] LogEntry AsEntry() const;
};

class LogSink {
  public:
    virtual ~LogSink() = default;

    [[nodiscard]] virtual Result<void> Write(const LogEntry& entry) = 0;
    [[nodiscard]] virtual Result<void> Flush() = 0;
    [[nodiscard]] virtual Result<void> EmergencyFlush();
    [[nodiscard]] virtual std::uint64_t LostCount() const;
    [[nodiscard]] virtual LogSinkFailureSource LastFailureSource() const;
};

class ConsoleSink final : public LogSink {
  public:
    [[nodiscard]] Result<void> Write(const LogEntry& entry) override;
    [[nodiscard]] Result<void> Flush() override;
};

class FileSink final : public LogSink {
  public:
    [[nodiscard]] static Result<std::unique_ptr<FileSink>>
    Create(std::string_view path = "duct_engine.log", bool truncate = false);

    [[nodiscard]] Result<void> Write(const LogEntry& entry) override;
    [[nodiscard]] Result<void> Flush() override;

  private:
    explicit FileSink(std::ofstream stream);

    std::ofstream stream_;
};

} // namespace duct::log
