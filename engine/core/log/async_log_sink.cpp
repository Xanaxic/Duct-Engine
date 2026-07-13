#include "async_log_sink.h"

#include "engine/core/error/error_code.h"

#include <utility>

namespace duct::log {

Result<std::unique_ptr<AsyncLogSink>> AsyncLogSink::Create(std::unique_ptr<LogSink> sink,
                                                           const AsyncLogSinkConfig& config) {
    if (sink == nullptr) {
        return Result<std::unique_ptr<AsyncLogSink>>::Err(ErrorCode::InvalidData,
                                                          "Async log sink requires a target sink",
                                                          duct::ErrorSubsystem::Core);
    }
    if (config.queueCapacity == 0U) {
        return Result<std::unique_ptr<AsyncLogSink>>::Err(ErrorCode::InvalidData,
                                                          "Async log sink queue capacity is zero",
                                                          duct::ErrorSubsystem::Core);
    }

    return Result<std::unique_ptr<AsyncLogSink>>::Ok(
        std::unique_ptr<AsyncLogSink>(new AsyncLogSink(std::move(sink), config)));
}

AsyncLogSink::AsyncLogSink(std::unique_ptr<LogSink> sink, AsyncLogSinkConfig config)
    : sink_(std::move(sink)), config_(config), worker_(&AsyncLogSink::WorkerMain, this) {}

AsyncLogSink::~AsyncLogSink() {
    (void)Shutdown();
}

Result<void> AsyncLogSink::Write(const LogEntry& entry) {
    std::unique_lock lock(mutex_);
    if (stopping_ || stopped_) {
        ++lostCount_;
        lastFailureSource_ = LogSinkFailureSource::Write;
        return Result<void>::Err(ErrorCode::InvalidData, "Async log sink is stopping",
                                 duct::ErrorSubsystem::Core);
    }

    if (queue_.size() >= config_.queueCapacity) {
        if (config_.fullPolicy == AsyncQueueFullPolicy::DropNewest) {
            ++lostCount_;
            lastFailureSource_ = LogSinkFailureSource::Write;
            return Result<void>::Err(ErrorCode::InvalidData, "Async log sink queue is full",
                                     duct::ErrorSubsystem::Core);
        }

        notFull_.wait(lock, [this] {
            return queue_.size() < config_.queueCapacity || stopping_ || stopped_;
        });
        if (stopping_ || stopped_) {
            ++lostCount_;
            lastFailureSource_ = LogSinkFailureSource::Write;
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Async log sink stopped while waiting for queue space",
                                     duct::ErrorSubsystem::Core);
        }
    }

    queue_.push_back(OwnedLogEntry::From(entry));
    notEmpty_.notify_one();
    return Result<void>::Ok();
}

Result<void> AsyncLogSink::Flush() {
    std::unique_lock lock(mutex_);
    drained_.wait(lock, [this] { return queue_.empty() && !processing_; });
    lock.unlock();

    Result<void> flushResult = Result<void>::Ok();
    {
        std::scoped_lock sinkLock(sinkMutex_);
        flushResult = sink_->Flush();
    }

    lock.lock();
    RecordFailureLocked(flushResult, LogSinkFailureSource::Flush);
    auto pending = TakePendingFailureLocked();
    if (pending.IsErr()) {
        return pending;
    }
    return Result<void>::Ok();
}

Result<void> AsyncLogSink::EmergencyFlush() {
    std::deque<OwnedLogEntry> pending;
    {
        std::unique_lock lock(mutex_);
        drained_.wait(lock, [this] { return !processing_; });
        pending.swap(queue_);
        notFull_.notify_all();
    }

    Result<void> firstFailure = Result<void>::Ok();
    LogSinkFailureSource firstFailureSource = LogSinkFailureSource::Flush;
    {
        std::scoped_lock sinkLock(sinkMutex_);
        for (const OwnedLogEntry& owned : pending) {
            auto entry = owned.AsEntry();
            auto writeResult = sink_->Write(entry);
            if (writeResult.IsErr() && firstFailure.IsOk()) {
                firstFailure = Result<void>::Err(writeResult.GetError());
                firstFailureSource = LogSinkFailureSource::Write;
            }
        }

        auto flushResult = sink_->Flush();
        if (flushResult.IsErr() && firstFailure.IsOk()) {
            firstFailure = Result<void>::Err(flushResult.GetError());
        }
    }

    std::scoped_lock lock(mutex_);
    if (firstFailure.IsErr()) {
        RecordFailureLocked(firstFailure, firstFailureSource);
    }
    return TakePendingFailureLocked();
}

Result<void> AsyncLogSink::Shutdown() {
    {
        std::scoped_lock lock(mutex_);
        if (stopped_) {
            return TakePendingFailureLocked();
        }
        stopping_ = true;
        notEmpty_.notify_all();
        notFull_.notify_all();
    }

    if (worker_.joinable()) {
        worker_.join();
    }

    std::scoped_lock lock(mutex_);
    stopped_ = true;
    stopping_ = false;
    return TakePendingFailureLocked();
}

std::uint64_t AsyncLogSink::LostCount() const {
    std::scoped_lock lock(mutex_);
    return lostCount_;
}

LogSinkFailureSource AsyncLogSink::LastFailureSource() const {
    std::scoped_lock lock(mutex_);
    return lastFailureSource_;
}

void AsyncLogSink::WorkerMain() {
    for (;;) {
        OwnedLogEntry owned;
        {
            std::unique_lock lock(mutex_);
            notEmpty_.wait(lock, [this] { return !queue_.empty() || stopping_; });
            if (queue_.empty() && stopping_) {
                break;
            }

            owned = std::move(queue_.front());
            queue_.pop_front();
            processing_ = true;
            notFull_.notify_one();
        }

        Result<void> writeResult = Result<void>::Ok();
        {
            std::scoped_lock sinkLock(sinkMutex_);
            auto entry = owned.AsEntry();
            writeResult = sink_->Write(entry);
        }

        {
            std::scoped_lock lock(mutex_);
            RecordFailureLocked(writeResult, LogSinkFailureSource::Write);
            processing_ = false;
            drained_.notify_all();
        }
    }

    Result<void> flushResult = Result<void>::Ok();
    {
        std::scoped_lock sinkLock(sinkMutex_);
        flushResult = sink_->Flush();
    }
    std::scoped_lock lock(mutex_);
    RecordFailureLocked(flushResult, LogSinkFailureSource::Flush);
    drained_.notify_all();
}

void AsyncLogSink::RecordFailureLocked(const Result<void>& result, LogSinkFailureSource source) {
    if (result.IsOk()) {
        return;
    }
    if (pendingError_.has_value()) {
        return;
    }
    pendingError_ = result.GetError();
    pendingFailureSource_ = source;
}

Result<void> AsyncLogSink::TakePendingFailureLocked() {
    if (!pendingError_.has_value()) {
        return Result<void>::Ok();
    }

    lastFailureSource_ = pendingFailureSource_;
    auto error = std::move(*pendingError_);
    pendingError_.reset();
    return Result<void>::Err(std::move(error));
}

} // namespace duct::log
