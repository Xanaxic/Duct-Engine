#include "log.h"

#include "engine/core/error/error_code.h"
#include "log_sinks.h"
#include "recent_log.h"

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <limits>
#include <mutex>
#include <optional>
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
    Level::Debug;
#endif

std::unordered_map<std::string, Level> gCategoryLevels;
std::vector<std::unique_ptr<Sink>> gSinks;
bool gInitialized = false;
bool gImplicitConsoleOnly = false;
Health gHealth;
std::optional<Error> gPendingFailure;
ConsoleSink gEmergencyConsoleSink;
std::deque<RecentEntry> gRecentEntries;
std::size_t gRecentEntryCapacity = Config{}.recentEntryCapacity;
std::uint64_t gRecentEvictedEntryCount = 0;
std::uint64_t gRecentNextSequence = 1;
std::atomic<std::uint64_t> gRecentRevision{0};

void BumpRecentRevision() noexcept {
    gRecentRevision.fetch_add(1, std::memory_order_release);
}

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

void ResetSessionHealth() {
    gHealth = Health{};
    gPendingFailure.reset();
}

void ResetRecentEntries(std::size_t capacity) {
    gRecentEntries.clear();
    gRecentEntryCapacity = capacity;
    gRecentEvictedEntryCount = 0;
    gRecentNextSequence = 1;
    BumpRecentRevision();
}

void RecordRecentEntry(const Entry& entry) {
    if (entry.level == Level::Verbose)
        return;
    if (gRecentEntryCapacity == 0U ||
        gRecentNextSequence == std::numeric_limits<std::uint64_t>::max()) {
        ++gRecentEvictedEntryCount;
        BumpRecentRevision();
        return;
    }
    if (gRecentEntries.size() == gRecentEntryCapacity) {
        gRecentEntries.pop_front();
        ++gRecentEvictedEntryCount;
    }
    gRecentEntries.push_back(
        RecentEntry{.sequence = gRecentNextSequence++, .entry = OwnedEntry::From(entry)});
    BumpRecentRevision();
}

void RecordError(Error error) {
    if (!gHealth.firstError.has_value()) {
        gHealth.firstError = error;
    }

    gHealth.lastError = error;
    if (!gPendingFailure.has_value()) {
        gPendingFailure = std::move(error);
        return;
    }
    gPendingFailure = std::move(*gPendingFailure).WithRelated(std::move(error));
}

void RecordFailure(const Result<void>& result, bool flushFailure) {
    if (result.IsOk()) {
        return;
    }

    if (flushFailure) {
        ++gHealth.sinkFlushFailureCount;
    } else {
        ++gHealth.sinkWriteFailureCount;
    }
    RecordError(result.GetError());
}

Result<void> TakePendingFailure() {
    if (!gPendingFailure.has_value()) {
        return Result<void>::Ok();
    }

    auto error = std::move(*gPendingFailure);
    gPendingFailure.reset();
    return Result<void>::Err(std::move(error));
}

void MarkImplicitConsoleOnly() {
    gImplicitConsoleOnly = true;
    gHealth.implicitConsoleOnly = true;
    ++gHealth.implicitConsoleOnlyWriteCount;
}

void SyncHealthState() {
    gHealth.initialized = gInitialized;
    gHealth.implicitConsoleOnly = gImplicitConsoleOnly;
    std::uint64_t lostCount = 0;
    for (const auto& sink : gSinks) {
        lostCount += sink->LostCount();
    }
    gHealth.lostEntryCount = lostCount;
}

Result<void> FlushSinks(bool emergency) {
    for (const auto& sink : gSinks) {
        auto result = emergency ? sink->EmergencyFlush() : sink->Flush();
        if (result.IsErr()) {
            const bool isFlushFailure = sink->LastFailureSource() == SinkFailureSource::Flush;
            RecordFailure(result, isFlushFailure);
        }
    }
    return TakePendingFailure();
}

// The caller holds the log lock and has applied the level filters.
void WriteAcceptedEntry(Level level, const Category& category, const char* file, int line,
                        std::string message, std::string detail = {}) {
    const Entry entry{
        .level = level,
        .category = category.name,
        .message = std::move(message),
        .timestamp = std::chrono::system_clock::now(),
        .file = file,
        .line = line,
        .detail = std::move(detail),
    };
    RecordRecentEntry(entry);

    if (!gInitialized) {
        MarkImplicitConsoleOnly();
        auto result = gEmergencyConsoleSink.Write(entry);
        if (result.IsErr()) {
            RecordFailure(result, false);
        }
        SyncHealthState();
        return;
    }

    for (const auto& sink : gSinks) {
        auto result = sink->Write(entry);
        if (result.IsErr()) {
            RecordFailure(result, false);
        }
    }
    SyncHealthState();
}

void WriteEntry(Level level, const Category& category, const char* file, int line,
                const char* format, va_list args) {
    std::scoped_lock lock(gLoggerMutex);
    if (ShouldWrite(level, category))
        WriteAcceptedEntry(level, category, file, line, VFormatMessage(format, args));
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

void WriteError(Level level, const Category& category, const Error& error) {
    WriteErrorAt(level, category, "", 0, error);
}

void WriteErrorAt(Level level, const Category& category, const char* file, int line,
                  const Error& error) {
    std::scoped_lock lock(gLoggerMutex);
    if (ShouldWrite(level, category))
        WriteAcceptedEntry(level, category, file, line, FormatErrorSummary(error),
                           FormatErrorDetail(error));
}

Result<void> Init(const Config& config) {
    std::scoped_lock lock(gLoggerMutex);
    if (gInitialized) {
        SyncHealthState();
        return Result<void>::Ok();
    }

    ResetSessionHealth();
    ResetRecentEntries(config.recentEntryCapacity);
    gImplicitConsoleOnly = false;

    if (config.enableConsoleSink) {
        gSinks.emplace_back(std::make_unique<ConsoleSink>());
    }

    if (config.enableFileSink) {
        auto fileSink = FileSink::Create(config.filePath, config.truncateFile);
        if (fileSink.IsErr()) {
            gSinks.clear();
            RecordError(fileSink.GetError());
            SyncHealthState();
            return TakePendingFailure();
        }
        gSinks.emplace_back(std::move(fileSink).Unwrap());
    }

    gInitialized = true;
    gImplicitConsoleOnly = false;
    SyncHealthState();
    return Result<void>::Ok();
}

Result<void> Shutdown() {
    std::scoped_lock lock(gLoggerMutex);
    auto result = FlushSinks(false);
    if (!gInitialized && gImplicitConsoleOnly) {
        auto emergencyResult = gEmergencyConsoleSink.Flush();
        RecordFailure(emergencyResult, true);
        auto pendingResult = TakePendingFailure();
        if (result.IsOk()) {
            result = pendingResult;
        }
    }
    gSinks.clear();
    gCategoryLevels.clear();
    gInitialized = false;
    gImplicitConsoleOnly = false;
    ResetRecentEntries(Config{}.recentEntryCapacity);
    SyncHealthState();
    if (result.IsErr()) {
        return result;
    }
    return Result<void>::Ok();
}

void SetLevel(Level level) {
    std::scoped_lock lock(gLoggerMutex);
    gGlobalLevel = level;
}

auto GetLevel() -> Level {
    std::scoped_lock lock(gLoggerMutex);
    return gGlobalLevel;
}

void SetCategoryLevel(const char* categoryName, Level level) {
    std::scoped_lock lock(gLoggerMutex);
    gCategoryLevels[categoryName] = level;
}

Result<void> AddSink(std::unique_ptr<Sink> sink) {
    std::scoped_lock lock(gLoggerMutex);
    if (sink == nullptr) {
        RecordError(
            Error(ErrorCode::InvalidData, "Cannot add a null log sink", ErrorSubsystem::Core));
        SyncHealthState();
        return TakePendingFailure();
    }
    if (!gInitialized) {
        gInitialized = true;
        gImplicitConsoleOnly = false;
    }
    gSinks.emplace_back(std::move(sink));
    SyncHealthState();
    return Result<void>::Ok();
}

Result<void> Flush() {
    std::scoped_lock lock(gLoggerMutex);
    auto result = FlushSinks(false);
    SyncHealthState();
    return result;
}

Result<void> EmergencyFlush() {
    std::scoped_lock lock(gLoggerMutex);
    auto result = FlushSinks(true);
    if (!gInitialized && gImplicitConsoleOnly) {
        auto emergencyResult = gEmergencyConsoleSink.EmergencyFlush();
        RecordFailure(emergencyResult, true);
        auto pendingResult = TakePendingFailure();
        if (result.IsOk()) {
            result = pendingResult;
        }
    }
    SyncHealthState();
    return result;
}

Health GetHealth() {
    std::scoped_lock lock(gLoggerMutex);
    SyncHealthState();
    return gHealth;
}

RecentRevision GetRecentRevision() noexcept {
    return RecentRevision{.value = gRecentRevision.load(std::memory_order_acquire)};
}

RecentDelta ReadRecentDelta(std::uint64_t afterSequence) {
    std::scoped_lock lock(gLoggerMutex);
    RecentDelta delta{
        .firstSequence = gRecentEntries.empty() ? 0 : gRecentEntries.front().sequence,
        .nextSequence = gRecentNextSequence,
        .evictedEntryCount = gRecentEvictedEntryCount,
        .capacity = gRecentEntryCapacity,
    };
    const bool behindLiveWindow =
        afterSequence == 0U || gRecentEntries.empty() || afterSequence < delta.firstSequence;
    if (behindLiveWindow) {
        delta.resetRequired = true;
        delta.entries.assign(gRecentEntries.begin(), gRecentEntries.end());
        return delta;
    }
    for (const auto& entry : gRecentEntries) {
        if (entry.sequence > afterSequence) {
            delta.entries.push_back(entry);
        }
    }
    return delta;
}

RecentSnapshot SnapshotRecentEntries() {
    std::scoped_lock lock(gLoggerMutex);
    return RecentSnapshot{
        .entries = {gRecentEntries.begin(), gRecentEntries.end()},
        .capacity = gRecentEntryCapacity,
        .evictedEntryCount = gRecentEvictedEntryCount,
        .nextSequence = gRecentNextSequence,
    };
}

} // namespace duct::log
