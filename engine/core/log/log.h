#pragma once

#include <cstdint>
#include <memory>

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

class LogSink;

[[nodiscard]] const char* ToString(Level level) noexcept;

void Write(Level level, const Category& category, const char* format, ...);
// Location-aware variant: captures the call-site file/line. The DUCT_LOG_* macros
// route through this so each entry records where it was emitted.
void WriteAt(Level level, const Category& category, const char* file, int line, const char* format,
             ...);
void Init();
void Shutdown();
void SetLevel(Level level);
void SetCategoryLevel(const char* categoryName, Level level);
void AddSink(std::unique_ptr<LogSink> sink);
void Flush();

} // namespace duct::log

// NOLINTBEGIN(cppcoreguidelines-macro-usage) -- reason: logging macros are intentional; function wrappers cannot capture __FILE__/__LINE__ at call site
#define DUCT_LOG_VERBOSE(category, formatText, ...)                                                \
    ::duct::log::WriteAt(::duct::log::Level::Verbose, category, __FILE__, __LINE__,                 \
                         formatText __VA_OPT__(, ) __VA_ARGS__)

#define DUCT_LOG_DEBUG(category, formatText, ...)                                                  \
    ::duct::log::WriteAt(::duct::log::Level::Debug, category, __FILE__, __LINE__,                   \
                         formatText __VA_OPT__(, ) __VA_ARGS__)

#define DUCT_LOG_INFO(category, formatText, ...)                                                   \
    ::duct::log::WriteAt(::duct::log::Level::Info, category, __FILE__, __LINE__,                    \
                         formatText __VA_OPT__(, ) __VA_ARGS__)

#define DUCT_LOG_WARN(category, formatText, ...)                                                   \
    ::duct::log::WriteAt(::duct::log::Level::Warn, category, __FILE__, __LINE__,                    \
                         formatText __VA_OPT__(, ) __VA_ARGS__)

#define DUCT_LOG_ERROR(category, formatText, ...)                                                  \
    ::duct::log::WriteAt(::duct::log::Level::Error, category, __FILE__, __LINE__,                   \
                         formatText __VA_OPT__(, ) __VA_ARGS__)

#define DUCT_LOG_FATAL(category, formatText, ...)                                                  \
    ::duct::log::WriteAt(::duct::log::Level::Fatal, category, __FILE__, __LINE__,                   \
                         formatText __VA_OPT__(, ) __VA_ARGS__)
// NOLINTEND(cppcoreguidelines-macro-usage)
