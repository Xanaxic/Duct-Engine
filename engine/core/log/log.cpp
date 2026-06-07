#include "log.h"

#include "log_sinks.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duct::log {

namespace {

std::mutex gLoggerMutex;
Level gGlobalLevel =
#if defined(DUCT_RELEASE)
    Level::Warn;
#elif defined(DUCT_DEVELOPMENT)
    Level::Info;
#else
    Level::Verbose;
#endif

std::unordered_map<std::string, Level> gCategoryLevels;
std::vector<std::unique_ptr<LogSink>> gSinks;
bool gInitialized = false;

std::string VFormatMessage(const char* format, va_list args) {
    va_list argsCopy;
    va_copy(argsCopy, args);
    const int required = std::vsnprintf(nullptr, 0, format, argsCopy);
    va_end(argsCopy);

    if (required < 0) {
        return {};
    }

    std::vector<char> buffer(static_cast<std::size_t>(required) + 1U, '\0');
    std::vsnprintf(buffer.data(), buffer.size(), format, args);
    return std::string(buffer.data(), static_cast<std::size_t>(required));
}

Level EffectiveCategoryLevel(const Category& category) {
    const auto found = gCategoryLevels.find(category.name);
    if (found != gCategoryLevels.end()) {
        return found->second;
    }
    return category.minLevel;
}

bool ShouldWrite(Level level, const Category& category) {
    const Level minLevel = std::max(gGlobalLevel, EffectiveCategoryLevel(category));
    return level >= minLevel;
}

void EnsureInitialized() {
    if (gInitialized) {
        return;
    }

    gSinks.emplace_back(std::make_unique<ConsoleSink>());
    gSinks.emplace_back(std::make_unique<FileSink>());
    gInitialized = true;
}

void WriteEntry(Level level, const Category& category, const char* file, int line,
                const char* format, va_list args) {
    const std::string message = VFormatMessage(format, args);

    std::scoped_lock lock(gLoggerMutex);
    EnsureInitialized();

    if (!ShouldWrite(level, category)) {
        return;
    }

    const LogEntry entry{
        .level = level,
        .category = category.name,
        .message = message,
        .timestamp = std::chrono::system_clock::now(),
        .file = file,
        .line = line,
    };
    for (const auto& sink : gSinks) {
        sink->Write(entry);
    }
}

} // namespace

const char* ToString(Level level) noexcept {
    switch (level) {
    case Level::Verbose:
        return "Verbose";
    case Level::Debug:
        return "Debug";
    case Level::Info:
        return "Info";
    case Level::Warn:
        return "Warn";
    case Level::Error:
        return "Error";
    case Level::Fatal:
        return "Fatal";
    }
    return "Unknown";
}

void Write(Level level, const Category& category, const char* format, ...) {
    va_list args;
    va_start(args, format);
    WriteEntry(level, category, "", 0, format, args);
    va_end(args);
}

void WriteAt(Level level, const Category& category, const char* file, int line, const char* format,
             ...) {
    va_list args;
    va_start(args, format);
    WriteEntry(level, category, file, line, format, args);
    va_end(args);
}

void Init() {
    std::scoped_lock lock(gLoggerMutex);
    EnsureInitialized();
}

void Shutdown() {
    std::scoped_lock lock(gLoggerMutex);
    for (const auto& sink : gSinks) {
        sink->Flush();
    }
    gSinks.clear();
    gCategoryLevels.clear();
    gInitialized = false;
}

void SetLevel(Level level) {
    std::scoped_lock lock(gLoggerMutex);
    gGlobalLevel = level;
}

void SetCategoryLevel(const char* categoryName, Level level) {
    std::scoped_lock lock(gLoggerMutex);
    gCategoryLevels[categoryName] = level;
}

void AddSink(std::unique_ptr<LogSink> sink) {
    std::scoped_lock lock(gLoggerMutex);
    EnsureInitialized();
    gSinks.emplace_back(std::move(sink));
}

void Flush() {
    std::scoped_lock lock(gLoggerMutex);
    for (const auto& sink : gSinks) {
        sink->Flush();
    }
}

} // namespace duct::log
