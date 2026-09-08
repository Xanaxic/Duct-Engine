#pragma once

#include "engine/core/error/result.h"
#include "engine/core/log/log_sinks.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace duct::log {

enum class AsyncQueueFullPolicy : std::uint8_t {
    DropNewest,
    Block,
};

struct AsyncSinkConfig {
    std::size_t queueCapacity = 1024;
    AsyncQueueFullPolicy fullPolicy = AsyncQueueFullPolicy::DropNewest;
};

class AsyncSink final : public Sink {
  public:
    [[nodiscard]] static Result<std::unique_ptr<AsyncSink>>
    Create(std::unique_ptr<Sink> sink, const AsyncSinkConfig& config = {});

    AsyncSink(const AsyncSink&) = delete;
    AsyncSink& operator=(const AsyncSink&) = delete;
    ~AsyncSink() override;

    [[nodiscard]] Result<void> Write(const Entry& entry) override;
    [[nodiscard]] Result<void> Flush() override;
    [[nodiscard]] Result<void> EmergencyFlush() override;
    [[nodiscard]] Result<void> Shutdown();

    [[nodiscard]] std::uint64_t LostCount() const override;
    [[nodiscard]] SinkFailureSource LastFailureSource() const override;

  private:
    AsyncSink(std::unique_ptr<Sink> sink, AsyncSinkConfig config);

    void WorkerMain();
    void RecordFailureLocked(const Result<void>& result, SinkFailureSource source);
    [[nodiscard]] Result<void> TakePendingFailureLocked();

    std::unique_ptr<Sink> sink_;
    AsyncSinkConfig config_{};
    mutable std::mutex mutex_;
    std::mutex sinkMutex_;
    std::condition_variable notEmpty_;
    std::condition_variable notFull_;
    std::condition_variable drained_;
    std::deque<OwnedEntry> queue_;
    std::thread worker_;
    bool stopping_ = false;
    bool stopped_ = false;
    bool processing_ = false;
    std::optional<Error> pendingError_;
    SinkFailureSource pendingFailureSource_ = SinkFailureSource::Flush;
    SinkFailureSource lastFailureSource_ = SinkFailureSource::Flush;
    std::uint64_t lostCount_ = 0;
};

} // namespace duct::log
