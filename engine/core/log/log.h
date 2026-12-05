#pragma once

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace duct::log {

enum class Level : std::uint8_t {
    Verbose,
    Debug,
    Info,
    Warn,
    Error,
    Fatal,
};

struct Category {
    const char* name = "Default";
    Level minLevel = Level::Verbose;
};

class Sink;

struct Config {
    bool enableConsoleSink = true;
    bool enableFileSink = true;
    const char* filePath = "duct_engine.log";
    bool truncateFile = false;
    std::size_t recentEntryCapacity = 2048;
};

struct Health {
    bool initialized = false;
    bool implicitConsoleOnly = false;
    std::uint64_t implicitConsoleOnlyWriteCount = 0;
    std::uint64_t sinkWriteFailureCount = 0;
    std::uint64_t sinkFlushFailureCount = 0;
    std::uint64_t lostEntryCount = 0;
    std::optional<Error> firstError;
    std::optional<Error> lastError;
};

[[nodiscard]] const char* ToString(Level level) noexcept;

void Write(Level level, const Category& category, const char* format, ...);
// Location-aware variant: captures the call-site file/line. The DUCT_LOG_* macros
// route through this so each entry records where it was emitted.
void WriteAt(Level level, const Category& category, const char* file, int line, const char* format,
             ...);
void WriteError(Level level, const Category& category, const Error& error);
void WriteErrorAt(Level level, const Category& category, const char* file, int line,
                  const Error& error);
[[nodiscard]] Result<void> Init(const Config& config = {});
[[nodiscard]] Result<void> Shutdown();
void SetLevel(Level level);
[[nodiscard]] auto GetLevel() -> Level;
void SetCategoryLevel(const char* categoryName, Level level);
[[nodiscard]] Result<void> AddSink(std::unique_ptr<Sink> sink);
[[nodiscard]] Result<void> Flush();
[[nodiscard]] Result<void> EmergencyFlush();
[[nodiscard]] Health GetHealth();

} // namespace duct::log

// NOLINTBEGIN(cppcoreguidelines-macro-usage) -- reason: logging macros are intentional; function
// wrappers cannot capture __FILE__/__LINE__ at call site
#define DUCT_LOG_VERBOSE(category, formatText, ...)                                                \
    ::duct::log::WriteAt(::duct::log::Level::Verbose, category, __FILE__, __LINE__,                \
                         formatText __VA_OPT__(, ) __VA_ARGS__)

#define DUCT_LOG_DEBUG(category, formatText, ...)                                                  \
    ::duct::log::WriteAt(::duct::log::Level::Debug, category, __FILE__, __LINE__,                  \
                         formatText __VA_OPT__(, ) __VA_ARGS__)

#define DUCT_LOG_INFO(category, formatText, ...)                                                   \
    ::duct::log::WriteAt(::duct::log::Level::Info, category, __FILE__, __LINE__,                   \
                         formatText __VA_OPT__(, ) __VA_ARGS__)

#define DUCT_LOG_WARN(category, formatText, ...)                                                   \
    ::duct::log::WriteAt(::duct::log::Level::Warn, category, __FILE__, __LINE__,                   \
                         formatText __VA_OPT__(, ) __VA_ARGS__)

#define DUCT_LOG_ERROR(category, formatText, ...)                                                  \
    ::duct::log::WriteAt(::duct::log::Level::Error, category, __FILE__, __LINE__,                  \
                         formatText __VA_OPT__(, ) __VA_ARGS__)

#define DUCT_LOG_FATAL(category, formatText, ...)                                                  \
    ::duct::log::WriteAt(::duct::log::Level::Fatal, category, __FILE__, __LINE__,                  \
                         formatText __VA_OPT__(, ) __VA_ARGS__)

#define DUCT_LOG_ERROR_OBJECT(category, errorValue)                                                \
    ::duct::log::WriteErrorAt(::duct::log::Level::Error, category, __FILE__, __LINE__, errorValue)
// NOLINTEND(cppcoreguidelines-macro-usage)
