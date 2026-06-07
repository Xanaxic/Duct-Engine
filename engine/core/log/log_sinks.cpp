#include "log_sinks.h"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string_view>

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

std::string FormatEntry(const LogEntry& entry) {
    std::ostringstream stream;
    stream << '[' << FormatTime(entry.timestamp) << "] [" << ToString(entry.level) << "] ["
           << entry.category << "] " << entry.message;
    if (entry.file != nullptr && entry.file[0] != '\0') {
        stream << " (" << BaseName(entry.file) << ':' << entry.line << ')';
    }
    return stream.str();
}

} // namespace

void ConsoleSink::Write(const LogEntry& entry) {
    const std::string line = FormatEntry(entry);
    if (entry.level >= Level::Warn) {
        std::cerr << line << '\n';
    } else {
        std::cout << line << '\n';
    }
}

void ConsoleSink::Flush() {
    std::cout.flush();
    std::cerr.flush();
}

FileSink::FileSink(const std::string& path, bool truncate) {
    const auto mode =
        truncate ? (std::ios::out | std::ios::trunc) : (std::ios::out | std::ios::app);
    stream_.open(path, mode);
    if (!stream_.is_open()) {
        throw std::runtime_error("Failed to open log file sink");
    }
}

void FileSink::Write(const LogEntry& entry) {
    stream_ << FormatEntry(entry) << '\n';
}

void FileSink::Flush() {
    stream_.flush();
}

} // namespace duct::log
