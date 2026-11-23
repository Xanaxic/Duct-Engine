#include "log_sinks.h"

#include "engine/core/error/error_code.h"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string_view>
#include <utility>

namespace duct::log {

namespace {

std::string FormatTime(std::chrono::system_clock::time_point timestamp) {
    const auto timeValue = std::chrono::system_clock::to_time_t(timestamp);
    std::tm localTime{};
#if defined(_WIN32)
    localtime_s(&localTime, &timeValue);
#else
    localtime_r(&timeValue, &localTime);
#endif

    const auto milliseconds =
        std::chrono::duration_cast<std::chrono::milliseconds>(timestamp.time_since_epoch()) % 1000;

    std::ostringstream stream;
    stream << std::put_time(&localTime, "%H:%M:%S") << '.' << std::setfill('0') << std::setw(3)
           << milliseconds.count();
    return stream.str();
}

std::string BaseName(const char* path) {
    if (path == nullptr) {
        return {};
    }
    std::string_view view{path};
    const auto slash = view.find_last_of("/\\");
    if (slash != std::string_view::npos) {
        view.remove_prefix(slash + 1);
    }
    return std::string{view};
}

std::string FormatEntry(const Entry& entry) {
    std::ostringstream stream;
    stream << '[' << FormatTime(entry.timestamp) << "] [" << ToString(entry.level) << "] ["
           << entry.category << "] " << entry.message;
    if (entry.file != nullptr && entry.file[0] != '\0') {
        stream << " (" << BaseName(entry.file) << ':' << entry.line << ')';
    }
    if (!entry.detail.empty())
        stream << '\n' << entry.detail;
    return stream.str();
}

} // namespace

OwnedEntry OwnedEntry::From(const Entry& entry) {
    return OwnedEntry{
        .level = entry.level,
        .category = entry.category != nullptr ? entry.category : "",
        .message = entry.message,
        .timestamp = entry.timestamp,
        .file = entry.file != nullptr ? entry.file : "",
        .line = entry.line,
        .detail = entry.detail,
    };
}

Entry OwnedEntry::AsEntry() const {
    return Entry{
        .level = level,
        .category = category.c_str(),
        .message = message,
        .timestamp = timestamp,
        .file = file.c_str(),
        .line = line,
        .detail = detail,
    };
}

Result<void> Sink::EmergencyFlush() {
    return Flush();
}

std::uint64_t Sink::LostCount() const {
    return 0;
}

SinkFailureSource Sink::LastFailureSource() const {
    return SinkFailureSource::Flush;
}

Result<void> ConsoleSink::Write(const Entry& entry) {
    const std::string line = FormatEntry(entry);
    if (entry.level >= Level::Warn) {
        std::cerr << line << '\n';
        if (!std::cerr.good()) {
            return Result<void>::Err(ErrorCode::FileCorrupted,
                                     "Console log sink failed to write stderr",
                                     duct::ErrorSubsystem::Core);
        }
    } else {
        std::cout << line << '\n';
        if (!std::cout.good()) {
            return Result<void>::Err(ErrorCode::FileCorrupted,
                                     "Console log sink failed to write stdout",
                                     duct::ErrorSubsystem::Core);
        }
    }
    return Result<void>::Ok();
}

Result<void> ConsoleSink::Flush() {
    std::cout.flush();
    std::cerr.flush();
    if (!std::cout.good() || !std::cerr.good()) {
        return Result<void>::Err(ErrorCode::FileCorrupted, "Console log sink flush failed",
                                 duct::ErrorSubsystem::Core);
    }
    return Result<void>::Ok();
}

Result<std::unique_ptr<FileSink>> FileSink::Create(std::string_view path, bool truncate) {
    if (path.empty()) {
        return Result<std::unique_ptr<FileSink>>::Err(
            ErrorCode::InvalidPath, "File log sink path is empty", duct::ErrorSubsystem::Core);
    }

    const auto mode =
        truncate ? (std::ios::out | std::ios::trunc) : (std::ios::out | std::ios::app);
    std::ofstream stream{std::string{path}, mode};
    if (!stream.is_open()) {
        return Result<std::unique_ptr<FileSink>>::Err(ErrorCode::PermissionDenied,
                                                      "Failed to open log file sink",
                                                      duct::ErrorSubsystem::Core);
    }
    return Result<std::unique_ptr<FileSink>>::Ok(
        std::unique_ptr<FileSink>(new FileSink(std::move(stream))));
}

FileSink::FileSink(std::ofstream stream) : stream_(std::move(stream)) {}

Result<void> FileSink::Write(const Entry& entry) {
    stream_ << FormatEntry(entry) << '\n';
    if (!stream_.good()) {
        return Result<void>::Err(ErrorCode::FileCorrupted, "File log sink write failed",
                                 duct::ErrorSubsystem::Core);
    }
    return Result<void>::Ok();
}

Result<void> FileSink::Flush() {
    stream_.flush();
    if (!stream_.good()) {
        return Result<void>::Err(ErrorCode::FileCorrupted, "File log sink flush failed",
                                 duct::ErrorSubsystem::Core);
    }
    return Result<void>::Ok();
}

} // namespace duct::log
