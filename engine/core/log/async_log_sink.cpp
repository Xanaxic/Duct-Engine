#include "async_log_sink.h"

#include "engine/core/error/error_code.h"

#include <utility>

namespace duct::log {

Result<std::unique_ptr<AsyncSink>> AsyncSink::Create(std::unique_ptr<Sink> sink,
                                                           const AsyncSinkConfig& config) {
    if (sink == nullptr) {
        return Result<std::unique_ptr<AsyncSink>>::Err(ErrorCode::InvalidData,
                                                          "Async log sink requires a target sink",
                                                          duct::ErrorSubsystem::Core);
    }
    if (config.queueCapacity == 0U) {
        return Result<std::unique_ptr<AsyncSink>>::Err(ErrorCode::InvalidData,
                                                          "Async log sink queue capacity is zero",
                                                          duct::ErrorSubsystem::Core);
    }

    return Result<std::unique_ptr<AsyncSink>>::Ok(
        std::unique_ptr<AsyncSink>(new AsyncSink(std::move(sink), config)));
}

AsyncSink::AsyncSink(std::unique_ptr<Sink> sink, AsyncSinkConfig config)
    : sink_(std::move(sink)), config_(config), worker_(&AsyncSink::WorkerMain, this) {}

AsyncSink::~AsyncSink() {
    (void)Shutdown();
}

Result<void> AsyncSink::Write(const Entry& entry) {
    std::unique_lock lock(mutex_);
    if (stopping_ || stopped_) {
        ++lostCount_;
        lastFailureSource_ = SinkFailureSource::Write;
        return Result<void>::Err(ErrorCode::InvalidData, "Async log sink is stopping",
                                 duct::ErrorSubsystem::Core);
    }

    if (queue_.size() >= config_.queueCapacity) {
        if (config_.fullPolicy == AsyncQueueFullPolicy::DropNewest) {
            ++lostCount_;
            lastFailureSource_ = SinkFailureSource::Write;
            return Result<void>::Err(ErrorCode::InvalidData, "Async log sink queue is full",
                                     duct::ErrorSubsystem::Core);
        }

        notFull_.wait(lock, [this] {
            return queue_.size() < config_.queueCapacity || stopping_ || stopped_;
        });
        if (stopping_ || stopped_) {
            ++lostCount_;
            lastFailureSource_ = SinkFailureSource::Write;
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Async log sink stopped while waiting for queue space",
                                     duct::ErrorSubsystem::Core);
        }
    }

    queue_.push_back(OwnedEntry::From(entry));
    notEmpty_.notify_one();
    return Result<void>::Ok();
}

Result<void> AsyncSink::Flush() {
    std::unique_lock lock(mutex_);
    drained_.wait(lock, [this] { return queue_.empty() && !processing_; });
    lock.unlock();

    Result<void> flushResult = Result<void>::Ok();
    {
        std::scoped_lock sinkLock(sinkMutex_);
        flushResult = sink_->Flush();
    }

    lock.lock();
    RecordFailureLocked(flushResult, SinkFailureSource::Flush);
    auto pending = TakePendingFailureLocked();
    if (pending.IsErr()) {
        return pending;
    }
    return Result<void>::Ok();
}

Result<void> AsyncSink::EmergencyFlush() {
    std::deque<OwnedEntry> pending;
    {
        std::unique_lock lock(mutex_);
        drained_.wait(lock, [this] { return !processing_; });
        pending.swap(queue_);
        notFull_.notify_all();
    }

    std::optional<Error> failures;
    SinkFailureSource firstFailureSource = SinkFailureSource::Flush;
    const auto appendFailure = [&failures, &firstFailureSource](const Error& error,
                                                                SinkFailureSource source) {
        if (!failures.has_value()) {
            failures = error;
            firstFailureSource = source;
            return;
        }
        failures = std::move(*failures).WithRelated(error);
    };
    {
        std::scoped_lock sinkLock(sinkMutex_);
        for (const OwnedEntry& owned : pending) {
            auto entry = owned.AsEntry();
            auto writeResult = sink_->Write(entry);
            if (writeResult.IsErr()) {
                appendFailure(writeResult.GetError(), SinkFailureSource::Write);
            }
        }

        auto flushResult = sink_->Flush();
        if (flushResult.IsErr()) {
            appendFailure(flushResult.GetError(), SinkFailureSource::Flush);
        }
    }

    std::scoped_lock lock(mutex_);
    if (failures.has_value()) {
        const auto failureResult = Result<void>::Err(std::move(*failures));
        RecordFailureLocked(failureResult, firstFailureSource);
    }
    return TakePendingFailureLocked();
}

Result<void> AsyncSink::Shutdown() {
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

std::uint64_t AsyncSink::LostCount() const {
    std::scoped_lock lock(mutex_);
    return lostCount_;
}

SinkFailureSource AsyncSink::LastFailureSource() const {
    std::scoped_lock lock(mutex_);
    return lastFailureSource_;
}

void AsyncSink::WorkerMain() {
    for (;;) {
        OwnedEntry owned;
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
            RecordFailureLocked(writeResult, SinkFailureSource::Write);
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
    RecordFailureLocked(flushResult, SinkFailureSource::Flush);
    drained_.notify_all();
}

void AsyncSink::RecordFailureLocked(const Result<void>& result, SinkFailureSource source) {
    if (result.IsOk()) {
        return;
    }
    if (!pendingError_.has_value()) {
        pendingError_ = result.GetError();
        pendingFailureSource_ = source;
        return;
    }
    pendingError_ = std::move(*pendingError_).WithRelated(result.GetError());
}

Result<void> AsyncSink::TakePendingFailureLocked() {
    if (!pendingError_.has_value()) {
        return Result<void>::Ok();
    }

    lastFailureSource_ = pendingFailureSource_;
    auto error = std::move(*pendingError_);
    pendingError_.reset();
    return Result<void>::Err(std::move(error));
}

} // namespace duct::log
