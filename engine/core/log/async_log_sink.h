#pragma once

#include "engine/core/error/result.h"
#include "engine/core/log/log_sinks.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace duct::log {

enum class AsyncQueueFullPolicy : std::uint8_t {
    DropNewest,
    Block,
};

struct AsyncLogSinkConfig {
    std::size_t queueCapacity = 1024;
    AsyncQueueFullPolicy fullPolicy = AsyncQueueFullPolicy::DropNewest;
};

class AsyncLogSink final : public LogSink {
  public:
    [[nodiscard]] static Result<std::unique_ptr<AsyncLogSink>>
    Create(std::unique_ptr<LogSink> sink, const AsyncLogSinkConfig& config = {});

    AsyncLogSink(const AsyncLogSink&) = delete;
    AsyncLogSink& operator=(const AsyncLogSink&) = delete;
    ~AsyncLogSink() override;

    [[nodiscard]] Result<void> Write(const LogEntry& entry) override;
    [[nodiscard]] Result<void> Flush() override;
    [[nodiscard]] Result<void> EmergencyFlush() override;
    [[nodiscard]] Result<void> Shutdown();

    [[nodiscard]] std::uint64_t LostCount() const override;
    [[nodiscard]] LogSinkFailureSource LastFailureSource() const override;

  private:
    AsyncLogSink(std::unique_ptr<LogSink> sink, AsyncLogSinkConfig config);

    void WorkerMain();
    void RecordFailureLocked(const Result<void>& result, LogSinkFailureSource source);
    [[nodiscard]] Result<void> TakePendingFailureLocked();

    std::unique_ptr<LogSink> sink_;
    AsyncLogSinkConfig config_{};
    mutable std::mutex mutex_;
    std::mutex sinkMutex_;
    std::condition_variable notEmpty_;
    std::condition_variable notFull_;
    std::condition_variable drained_;
    std::deque<OwnedLogEntry> queue_;
    std::thread worker_;
    bool stopping_ = false;
    bool stopped_ = false;
    bool processing_ = false;
    bool hasPendingFailure_ = false;
    ErrorCode pendingErrorCode_ = ErrorCode::Unknown;
    std::string pendingErrorMessage_;
    LogSinkFailureSource pendingFailureSource_ = LogSinkFailureSource::Flush;
    LogSinkFailureSource lastFailureSource_ = LogSinkFailureSource::Flush;
    std::uint64_t lostCount_ = 0;
};

} // namespace duct::log
